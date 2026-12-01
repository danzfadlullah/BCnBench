import * as THREE from 'three';
import {
  computeImageMetrics,
  decodeBcnToRgba,
  encodeBcnTextureWithMipmaps,
  EncodedBcnTexture,
} from '../bcn/codec';
import { generateProceduralTextureSet, ProceduralTextureSet } from '../bcn/proceduralTextures';
import { BcnFormatId, GpuCapabilities, TexturePresetId } from '../bcn/types';

export interface BuiltThreeTextureBundle {
  albedoTex: THREE.Texture;
  normalTex: THREE.Texture;
  roughnessTex: THREE.Texture;
  hardwareCompressedActive: boolean;
  encodeDurationMs: number;
  vramBytes: number;
  psnrDb: number;
}

const textureSetCache = new Map<string, ProceduralTextureSet>();
const encodedCache = new Map<string, EncodedBcnTexture>();

export function getCachedTextureSet(preset: TexturePresetId, size: number): ProceduralTextureSet {
  const key = `${preset}_${size}`;
  let hit = textureSetCache.get(key);
  if (!hit) {
    hit = generateProceduralTextureSet(preset, size);
    textureSetCache.set(key, hit);
  }
  return hit;
}

export function getCachedEncoded(
  format: BcnFormatId,
  channelKey: string,
  rgba: Uint8Array,
  width: number,
  height: number
): EncodedBcnTexture {
  const key = `${format}_${channelKey}_${width}x${height}`;
  let hit = encodedCache.get(key);
  if (!hit) {
    hit = encodeBcnTextureWithMipmaps(format, rgba, width, height, true);
    encodedCache.set(key, hit);
  }
  return hit;
}

export function isFormatHardwareSupported(format: BcnFormatId, caps: GpuCapabilities): boolean {
  if (format === 'RAW_RGBA8') return true;
  if (format === 'BC1' || format === 'BC3') return caps.extensions.s3tc;
  if (format === 'BC4' || format === 'BC5') return caps.extensions.rgtc;
  if (format === 'BC7') return caps.extensions.bptc;
  return false;
}

function getThreeCompressedFormat(format: BcnFormatId): THREE.CompressedPixelFormat | null {
  switch (format) {
    case 'BC1':
      return THREE.RGBA_S3TC_DXT1_Format;
    case 'BC3':
      return THREE.RGBA_S3TC_DXT5_Format;
    case 'BC4':
      return THREE.RED_RGTC1_Format;
    case 'BC5':
      return THREE.RED_GREEN_RGTC2_Format;
    case 'BC7':
      return THREE.RGBA_BPTC_Format;
    default:
      return null;
  }
}

function createTextureFromEncoded(
  encoded: EncodedBcnTexture,
  rawRgba: Uint8Array,
  caps: GpuCapabilities,
  isColorMap: boolean,
  anisotropy: number
): { texture: THREE.Texture; hardwareUsed: boolean; vramBytes: number } {
  const hwSupported = isFormatHardwareSupported(encoded.format, caps);
  const threeFmt = getThreeCompressedFormat(encoded.format);

  if (encoded.format !== 'RAW_RGBA8' && hwSupported && threeFmt !== null) {
    const mips = encoded.mipLevels.map((m) => ({
      data: m.data as unknown as Uint8Array,
      width: m.width,
      height: m.height,
    }));
    const tex = new THREE.CompressedTexture(
      mips as unknown as ImageData[],
      encoded.width,
      encoded.height,
      threeFmt
    );
    tex.wrapS = THREE.RepeatWrapping;
    tex.wrapT = THREE.RepeatWrapping;
    tex.anisotropy = Math.min(anisotropy, caps.maxAnisotropy || 1);
    tex.minFilter = mips.length > 1 ? THREE.LinearMipmapLinearFilter : THREE.LinearFilter;
    tex.magFilter = THREE.LinearFilter;
    tex.generateMipmaps = false;
    tex.colorSpace = isColorMap ? THREE.SRGBColorSpace : THREE.NoColorSpace;
    tex.needsUpdate = true;
    return { texture: tex, hardwareUsed: true, vramBytes: encoded.totalCompressedBytes };
  }

  // Fallback or RAW_RGBA8: decode BCn blocks back to RGBA8 so visual artifacts still render accurately
  const displayRgba =
    encoded.format === 'RAW_RGBA8'
      ? rawRgba
      : decodeBcnToRgba(encoded.format, encoded.mipLevels[0].data, encoded.width, encoded.height);

  const dataTex = new THREE.DataTexture(displayRgba, encoded.width, encoded.height, THREE.RGBAFormat);
  dataTex.wrapS = THREE.RepeatWrapping;
  dataTex.wrapT = THREE.RepeatWrapping;
  dataTex.anisotropy = Math.min(anisotropy, caps.maxAnisotropy || 1);
  dataTex.minFilter = THREE.LinearMipmapLinearFilter;
  dataTex.magFilter = THREE.LinearFilter;
  dataTex.generateMipmaps = true;
  dataTex.colorSpace = isColorMap ? THREE.SRGBColorSpace : THREE.NoColorSpace;
  dataTex.needsUpdate = true;

  const rawVramWithMips = Math.round(encoded.width * encoded.height * 4 * 1.333);
  return { texture: dataTex, hardwareUsed: encoded.format === 'RAW_RGBA8', vramBytes: rawVramWithMips };
}

export function buildThreeTextureBundle(
  preset: TexturePresetId,
  format: BcnFormatId,
  size: number,
  caps: GpuCapabilities,
  anisotropy: number
): BuiltThreeTextureBundle {
  const texSet = getCachedTextureSet(preset, size);

  const albedoEnc = getCachedEncoded(format, `${preset}_albedo`, texSet.albedoRgba, size, size);

  // Use BC5 for normal map when testing BC5/BC7/BC3/BC1 (or RAW_RGBA8 for RAW)
  const normalFormat: BcnFormatId = format === 'RAW_RGBA8' ? 'RAW_RGBA8' : 'BC5';
  const normalEnc = getCachedEncoded(normalFormat, `${preset}_normal`, texSet.normalRgba, size, size);

  // Use BC4 for roughness map when testing compressed formats
  const roughFormat: BcnFormatId = format === 'RAW_RGBA8' ? 'RAW_RGBA8' : 'BC4';
  const roughEnc = getCachedEncoded(roughFormat, `${preset}_rough`, texSet.roughnessRgba, size, size);

  const albedoOut = createTextureFromEncoded(albedoEnc, texSet.albedoRgba, caps, true, anisotropy);
  const normalOut = createTextureFromEncoded(normalEnc, texSet.normalRgba, caps, false, anisotropy);
  const roughOut = createTextureFromEncoded(roughEnc, texSet.roughnessRgba, caps, false, anisotropy);

  // Compute PSNR for the selected format against its source map
  const primarySrc =
    format === 'BC5' ? texSet.normalRgba : format === 'BC4' ? texSet.roughnessRgba : texSet.albedoRgba;
  const primaryEnc = format === 'BC5' ? normalEnc : format === 'BC4' ? roughEnc : albedoEnc;
  const decodedBase =
    format === 'RAW_RGBA8'
      ? primarySrc
      : decodeBcnToRgba(format, primaryEnc.mipLevels[0].data, size, size);
  const quality = computeImageMetrics(primarySrc, decodedBase);

  return {
    albedoTex: albedoOut.texture,
    normalTex: normalOut.texture,
    roughnessTex: roughOut.texture,
    hardwareCompressedActive: albedoOut.hardwareUsed,
    encodeDurationMs: albedoEnc.encodeTimeMs,
    vramBytes: albedoOut.vramBytes + normalOut.vramBytes + roughOut.vramBytes,
    psnrDb: quality.psnrDb,
  };
}
