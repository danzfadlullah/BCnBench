import {
  BenchmarkRunResult,
  FormatBenchmarkMetric,
  GpuCapabilities,
  WinlatorVerdict,
} from './types';

export function detectDriverHint(rendererString: string): GpuCapabilities['driverHint'] {
  const s = rendererString.toLowerCase();
  if (/swiftshader|llvmpipe|softpipe|basic render|software/.test(s)) return 'software';
  if (/turnip|freedreno|adreno/.test(s)) return 'turnip';
  if (/virgl/.test(s)) return 'virgl';
  if (/zink/.test(s)) return 'zink';
  if (/nvidia|geforce|radeon|amd|intel|apple|mali|immortalis|xclipse/.test(s)) return 'desktop_gpu';
  return 'unknown';
}

export function probeGpuCapabilities(): GpuCapabilities {
  if (typeof document === 'undefined') {
    return {
      webgl2Supported: false,
      vendor: 'Unavailable',
      renderer: 'Unavailable',
      unmaskedVendor: 'Unavailable',
      unmaskedRenderer: 'Unavailable',
      isSoftwareGl: true,
      driverHint: 'software',
      maxTextureSize: 0,
      maxAnisotropy: 1,
      maxCombinedTextureImageUnits: 0,
      extensions: {
        s3tc: false,
        s3tcSrgb: false,
        rgtc: false,
        bptc: false,
        astc: false,
        etc2: false,
      },
    };
  }

  const canvas = document.createElement('canvas');
  const gl = canvas.getContext('webgl2', { powerPreference: 'high-performance' });
  if (!gl) {
    return {
      webgl2Supported: false,
      vendor: 'Unsupported',
      renderer: 'WebGL2 Unavailable',
      unmaskedVendor: 'Unsupported',
      unmaskedRenderer: 'WebGL2 Unavailable',
      isSoftwareGl: true,
      driverHint: 'software',
      maxTextureSize: 0,
      maxAnisotropy: 1,
      maxCombinedTextureImageUnits: 0,
      extensions: {
        s3tc: false,
        s3tcSrgb: false,
        rgtc: false,
        bptc: false,
        astc: false,
        etc2: false,
      },
    };
  }

  const debugExt = gl.getExtension('WEBGL_debug_renderer_info');
  const vendor = String(gl.getParameter(gl.VENDOR) || 'Unknown');
  const renderer = String(gl.getParameter(gl.RENDERER) || 'Unknown');
  const unmaskedVendor = debugExt ? String(gl.getParameter(debugExt.UNMASKED_VENDOR_WEBGL) || vendor) : vendor;
  const unmaskedRenderer = debugExt ? String(gl.getParameter(debugExt.UNMASKED_RENDERER_WEBGL) || renderer) : renderer;

  const isSoftwareGl = /SwiftShader|llvmpipe|softpipe|Software|Basic Render/i.test(unmaskedRenderer);
  const driverHint = detectDriverHint(unmaskedRenderer);

  const anisoExt =
    gl.getExtension('EXT_texture_filter_anisotropic') ||
    gl.getExtension('MOZ_EXT_texture_filter_anisotropic') ||
    gl.getExtension('WEBKIT_EXT_texture_filter_anisotropic');

  const maxAnisotropy = anisoExt
    ? Number(gl.getParameter(anisoExt.MAX_TEXTURE_MAX_ANISOTROPY_EXT) || 1)
    : 1;

  const caps: GpuCapabilities = {
    webgl2Supported: true,
    vendor,
    renderer,
    unmaskedVendor,
    unmaskedRenderer,
    isSoftwareGl,
    driverHint,
    maxTextureSize: Number(gl.getParameter(gl.MAX_TEXTURE_SIZE) || 2048),
    maxAnisotropy,
    maxCombinedTextureImageUnits: Number(gl.getParameter(gl.MAX_COMBINED_TEXTURE_IMAGE_UNITS) || 16),
    extensions: {
      s3tc: Boolean(gl.getExtension('WEBGL_compressed_texture_s3tc')),
      s3tcSrgb: Boolean(gl.getExtension('WEBGL_compressed_texture_s3tc_srgb')),
      rgtc: Boolean(gl.getExtension('EXT_texture_compression_rgtc')),
      bptc: Boolean(gl.getExtension('EXT_texture_compression_bptc')),
      astc: Boolean(gl.getExtension('WEBGL_compressed_texture_astc')),
      etc2: Boolean(gl.getExtension('WEBGL_compressed_texture_etc')),
    },
  };

  gl.getExtension('WEBGL_lose_context')?.loseContext();
  return caps;
}

export function evaluateWinlatorReadiness(
  caps: GpuCapabilities,
  metrics: FormatBenchmarkMetric[]
): WinlatorVerdict {
  const bc1 = metrics.find((m) => m.format === 'BC1');
  const bc3 = metrics.find((m) => m.format === 'BC3');
  const bc7 = metrics.find((m) => m.format === 'BC7');

  const bestCompressedFps = Math.max(bc7?.avgFps ?? 0, bc3?.avgFps ?? 0, bc1?.avgFps ?? 0);
  const hasFullBcn = caps.extensions.s3tc && caps.extensions.rgtc && caps.extensions.bptc;
  const hasBasicBcn = caps.extensions.s3tc;

  if (caps.isSoftwareGl || !hasBasicBcn || bestCompressedFps < 25) {
    const recommendations: string[] = [];
    if (caps.isSoftwareGl) {
      recommendations.push(
        'Renderer is currently a CPU software fallback. In Winlator, configure Graphics Driver to Turnip (Adreno) or VirGL instead of LLVMpipe/SwiftShader.'
      );
    }
    if (!caps.extensions.bptc) {
      recommendations.push(
        'BC7/BPTC is not hardware-exposed in this context. In Winlator, pair DXVK 2.x with Turnip so DirectX 11 games using BC7 textures do not stutter.'
      );
    }
    recommendations.push(
      'Cap in-game texture resolution to 512–1024px and use 1x–4x anisotropic filtering to keep frame times stable.'
    );

    return {
      tier: 'limited',
      headline: 'Limited / Winlator Driver Tuning Required',
      summary:
        'Full hardware BCn acceleration was not detected or FPS fell below the comfortable threshold. Run the standalone BCnBench.exe from the Windows App tab inside your Winlator container (Turnip + DXVK) to verify native Direct3D 11 performance.',
      recommendedFormat: hasBasicBcn ? 'BC1' : 'RAW_RGBA8',
      recommendedResolution: 512,
      recommendedAnisotropy: 1,
      recommendations,
    };
  }

  if (hasFullBcn && bestCompressedFps >= 50) {
    return {
      tier: 'optimal',
      headline: 'Optimal for BC1–BC7 Games in Winlator',
      summary:
        'Your GPU and driver support the full BCn compression pipeline (S3TC BC1–3, RGTC BC4–5, BPTC BC7) in hardware with stable frame rates and 4x–8x VRAM savings.',
      recommendedFormat: 'BC7',
      recommendedResolution: caps.maxTextureSize >= 8192 ? 2048 : 1024,
      recommendedAnisotropy: caps.maxAnisotropy >= 8 ? 8 : 4,
      recommendations: [
        'Use DXVK (v2.3 or newer) with Turnip in Winlator to sustain high-throughput BC7 and BC5 normal-map sampling.',
        'Use BC7 for high-detail albedo/UI and BC5 for tangent-space normal maps to cut memory bandwidth by up to 75%.',
        `Anisotropic Filtering at ${caps.maxAnisotropy >= 8 ? '8x' : '4x'} is safe to enable without frame-time spikes.`,
      ],
    };
  }

  return {
    tier: 'playable',
    headline: 'Playable with Adjustments (30–59 FPS)',
    summary:
      'Basic BC1/BC3 compression works well, though heavy BC7/RGTC shader loads benefit from tuned texture budgets to eliminate micro-stutter in Winlator.',
    recommendedFormat: caps.extensions.bptc ? 'BC7' : 'BC3',
    recommendedResolution: 1024,
    recommendedAnisotropy: 4,
    recommendations: [
      !caps.extensions.bptc
        ? 'BC7 is not hardware-exposed here; prioritize BC1/BC3 texture packs where available.'
        : 'Use BC1 for opaque surfaces and reserve BC3/BC7 for smooth alpha and gradients.',
      'In Winlator, set the Box64 preset to Performance and enable DXVK async shader compilation to reduce hitching.',
      'Lock Anisotropic Filtering to 4x and render resolution to 720p for thermal and frame-time balance.',
    ],
  };
}

export function formatBytes(bytes: number): string {
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`;
  return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
}

export function summarizeBenchmarkCsv(run: BenchmarkRunResult): string {
  const header = 'Format,HardwareSupported,FallbackDecode,AvgFPS,P1LowFPS,FrameTimeMs,VRAMBytes,PSNR_dB';
  const rows = run.metrics.map(
    (m) =>
      `${m.format},${m.hardwareSupported},${m.usedFallbackDecode},${m.avgFps.toFixed(1)},${m.p1LowFps.toFixed(1)},${m.avgFrameTimeMs.toFixed(2)},${m.vramBytes},${m.psnrDb.toFixed(2)}`
  );
  return [header, ...rows].join('\n');
}
