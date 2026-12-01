export type BcnFormatId = 'RAW_RGBA8' | 'BC1' | 'BC3' | 'BC4' | 'BC5' | 'BC7';

export type TexturePresetId = 'stone_masonry' | 'armored_alloy' | 'foliage_alpha' | 'runic_emissive';

export type CameraPresetId = 'orbit' | 'closeup' | 'overview';

export interface BcnFormatMeta {
  id: BcnFormatId;
  label: string;
  shortName: string;
  dxgiFormatName: string;
  dxgiFormatCode: number;
  bytesPerBlock: number;
  bitsPerTexel: number;
  compressionRatio: number;
  targetUsage: string;
  webglExtension: string | null;
}

export const BCN_FORMATS: Record<BcnFormatId, BcnFormatMeta> = {
  RAW_RGBA8: {
    id: 'RAW_RGBA8',
    label: 'RAW RGBA8 (Uncompressed)',
    shortName: 'RGBA8',
    dxgiFormatName: 'DXGI_FORMAT_R8G8B8A8_UNORM',
    dxgiFormatCode: 28,
    bytesPerBlock: 64,
    bitsPerTexel: 32,
    compressionRatio: 1,
    targetUsage: 'Uncompressed baseline reference (max VRAM usage)',
    webglExtension: null,
  },
  BC1: {
    id: 'BC1',
    label: 'BC1 / DXT1 (RGB + 1-bit Alpha)',
    shortName: 'BC1',
    dxgiFormatName: 'DXGI_FORMAT_BC1_UNORM',
    dxgiFormatCode: 71,
    bytesPerBlock: 8,
    bitsPerTexel: 4,
    compressionRatio: 8,
    targetUsage: 'Opaque albedo & sharp 1-bit cutout textures',
    webglExtension: 'WEBGL_compressed_texture_s3tc',
  },
  BC3: {
    id: 'BC3',
    label: 'BC3 / DXT5 (RGBA Interpolated)',
    shortName: 'BC3',
    dxgiFormatName: 'DXGI_FORMAT_BC3_UNORM',
    dxgiFormatCode: 77,
    bytesPerBlock: 16,
    bitsPerTexel: 8,
    compressionRatio: 4,
    targetUsage: 'Sprites, smooth alpha foliage, and game UI',
    webglExtension: 'WEBGL_compressed_texture_s3tc',
  },
  BC4: {
    id: 'BC4',
    label: 'BC4 / RGTC1 (Single-Channel Gray)',
    shortName: 'BC4',
    dxgiFormatName: 'DXGI_FORMAT_BC4_UNORM',
    dxgiFormatCode: 80,
    bytesPerBlock: 8,
    bitsPerTexel: 4,
    compressionRatio: 8,
    targetUsage: 'Roughness, Ambient Occlusion, and Height maps',
    webglExtension: 'EXT_texture_compression_rgtc',
  },
  BC5: {
    id: 'BC5',
    label: 'BC5 / RGTC2 (Normal Map RG)',
    shortName: 'BC5',
    dxgiFormatName: 'DXGI_FORMAT_BC5_UNORM',
    dxgiFormatCode: 83,
    bytesPerBlock: 16,
    bitsPerTexel: 8,
    compressionRatio: 4,
    targetUsage: 'High-precision tangent-space Normal Maps',
    webglExtension: 'EXT_texture_compression_rgtc',
  },
  BC7: {
    id: 'BC7',
    label: 'BC7 / BPTC (High-Quality RGBA)',
    shortName: 'BC7',
    dxgiFormatName: 'DXGI_FORMAT_BC7_UNORM',
    dxgiFormatCode: 98,
    bytesPerBlock: 16,
    bitsPerTexel: 8,
    compressionRatio: 4,
    targetUsage: 'Modern DX11/DX12 games (near-lossless quality)',
    webglExtension: 'EXT_texture_compression_bptc',
  },
};

export interface ImageQualityMetrics {
  mse: number;
  psnrDb: number;
  maxChannelError: number;
  ssimPercent: number;
}

export interface GpuExtensionSupport {
  s3tc: boolean;
  s3tcSrgb: boolean;
  rgtc: boolean;
  bptc: boolean;
  astc: boolean;
  etc2: boolean;
}

export interface GpuCapabilities {
  webgl2Supported: boolean;
  vendor: string;
  renderer: string;
  unmaskedVendor: string;
  unmaskedRenderer: string;
  isSoftwareGl: boolean;
  driverHint: 'turnip' | 'virgl' | 'zink' | 'desktop_gpu' | 'software' | 'unknown';
  maxTextureSize: number;
  maxAnisotropy: number;
  maxCombinedTextureImageUnits: number;
  extensions: GpuExtensionSupport;
}

export interface FormatBenchmarkMetric {
  format: BcnFormatId;
  hardwareSupported: boolean;
  usedFallbackDecode: boolean;
  encodeTimeMs: number;
  uploadTimeMs: number;
  avgFps: number;
  p1LowFps: number;
  avgFrameTimeMs: number;
  vramBytes: number;
  psnrDb: number;
}

export interface WinlatorVerdict {
  tier: 'optimal' | 'playable' | 'limited';
  headline: string;
  summary: string;
  recommendedFormat: BcnFormatId;
  recommendedResolution: 512 | 1024 | 2048;
  recommendedAnisotropy: 1 | 4 | 8 | 16;
  recommendations: string[];
}

export interface BenchmarkRunResult {
  timestamp: string;
  resolution: number;
  preset: TexturePresetId;
  metrics: FormatBenchmarkMetric[];
  verdict: WinlatorVerdict;
}

export interface LiveTelemetry {
  fps: number;
  frameTimeMs: number;
  drawCalls: number;
  triangles: number;
  vramTexturesBytes: number;
  activeFormat: BcnFormatId;
  hardwareCompressedActive: boolean;
  encodeDurationMs: number;
  psnrDb: number;
}
