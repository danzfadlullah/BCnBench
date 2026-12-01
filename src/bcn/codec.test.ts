import test from 'node:test';
import assert from 'node:assert/strict';
import {
  buildDDSFile,
  computeImageMetrics,
  decodeBcnToRgba,
  encodeBcnLevel,
  encodeBcnTextureWithMipmaps,
} from './codec';
import { generateProceduralTextureSet } from './proceduralTextures';

test('BC1, BC3, BC4, BC5, BC7 encode and decode produce valid block sizes and high PSNR', () => {
  const texSet = generateProceduralTextureSet('stone_masonry', 64);
  const formats = ['BC1', 'BC3', 'BC4', 'BC5', 'BC7'] as const;

  for (const fmt of formats) {
    const src =
      fmt === 'BC5'
        ? texSet.normalRgba
        : fmt === 'BC4'
          ? texSet.roughnessRgba
          : texSet.albedoRgba;
    const encoded = encodeBcnLevel(fmt, src, 64, 64);
    const expectedBlocks = (64 / 4) * (64 / 4);
    const bytesPerBlock = fmt === 'BC1' || fmt === 'BC4' ? 8 : 16;
    assert.equal(encoded.byteLength, expectedBlocks * bytesPerBlock, `${fmt} byte length mismatch`);

    const decoded = decodeBcnToRgba(fmt, encoded, 64, 64);
    assert.equal(decoded.byteLength, 64 * 64 * 4);

    const metrics = computeImageMetrics(src, decoded);
    assert.ok(metrics.psnrDb > 24, `${fmt} PSNR unexpectedly low: ${metrics.psnrDb}`);
  }
});

test('BC7 Mode 6 outperforms BC1 on smooth gradient runic texture', () => {
  const texSet = generateProceduralTextureSet('runic_emissive', 64);
  const bc1Enc = encodeBcnLevel('BC1', texSet.albedoRgba, 64, 64);
  const bc7Enc = encodeBcnLevel('BC7', texSet.albedoRgba, 64, 64);

  const bc1Dec = decodeBcnToRgba('BC1', bc1Enc, 64, 64);
  const bc7Dec = decodeBcnToRgba('BC7', bc7Enc, 64, 64);

  const bc1Metrics = computeImageMetrics(texSet.albedoRgba, bc1Dec);
  const bc7Metrics = computeImageMetrics(texSet.albedoRgba, bc7Dec);

  assert.ok(
    bc7Metrics.psnrDb >= bc1Metrics.psnrDb,
    `Expected BC7 (${bc7Metrics.psnrDb.toFixed(2)} dB) >= BC1 (${bc1Metrics.psnrDb.toFixed(2)} dB)`
  );
});

test('DDS file builder writes valid DDS magic, DX10 FourCC, and DXGI format codes', () => {
  const texSet = generateProceduralTextureSet('armored_alloy', 32);
  const enc = encodeBcnTextureWithMipmaps('BC7', texSet.albedoRgba, 32, 32, true);
  const dds = buildDDSFile(enc);
  const view = new DataView(dds.buffer);

  assert.equal(view.getUint32(0, true), 0x20534444); // 'DDS '
  assert.equal(view.getUint32(4, true), 124); // DDS_HEADER size
  assert.equal(view.getUint32(12, true), 32); // height
  assert.equal(view.getUint32(16, true), 32); // width
  assert.equal(view.getUint32(84, true), 0x30315844); // 'DX10'
  assert.equal(view.getUint32(128, true), 98); // DXGI_FORMAT_BC7_UNORM
  assert.equal(dds.byteLength, 148 + enc.totalCompressedBytes);
});
