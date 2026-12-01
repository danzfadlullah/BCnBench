import React from 'react';
import { CheckCircle2, AlertTriangle, Download, Play } from 'lucide-react';
import { BCN_FORMATS, BenchmarkRunResult, GpuCapabilities } from '../bcn/types';
import { formatBytes, summarizeBenchmarkCsv } from '../bcn/winlatorDiagnostics';

interface WinlatorDiagnosticsViewProps {
  capabilities: GpuCapabilities;
  lastBenchmark: BenchmarkRunResult | null;
  onStartBenchmark: () => void;
  onGoToWindowsExport: () => void;
}

export const WinlatorDiagnosticsView: React.FC<WinlatorDiagnosticsViewProps> = ({
  capabilities,
  lastBenchmark,
  onStartBenchmark,
  onGoToWindowsExport,
}) => {
  const extensionRows = [
    {
      name: 'S3TC / DXT (BC1, BC2, BC3)',
      extKey: 'WEBGL_compressed_texture_s3tc',
      supported: capabilities.extensions.s3tc,
      role: 'Standard albedo and alpha textures across DirectX 9–11 games.',
    },
    {
      name: 'S3TC sRGB (BC1–BC3 sRGB)',
      extKey: 'WEBGL_compressed_texture_s3tc_srgb',
      supported: capabilities.extensions.s3tcSrgb,
      role: 'Hardware sRGB gamma decoding when sampling BC1/BC3 textures.',
    },
    {
      name: 'RGTC (BC4, BC5)',
      extKey: 'EXT_texture_compression_rgtc',
      supported: capabilities.extensions.rgtc,
      role: 'High-precision normal maps (BC5) and roughness/AO maps (BC4).',
    },
    {
      name: 'BPTC (BC6H, BC7)',
      extKey: 'EXT_texture_compression_bptc',
      supported: capabilities.extensions.bptc,
      role: 'Modern DX11/DX12 game textures and HDR lightmaps.',
    },
    {
      name: 'ASTC (Mobile Native)',
      extKey: 'WEBGL_compressed_texture_astc',
      supported: capabilities.extensions.astc,
      role: 'Native mobile GPU compression (Adreno/Mali) for driver reference.',
    },
  ];

  const handleExportCsv = () => {
    if (!lastBenchmark) return;
    const csv = summarizeBenchmarkCsv(lastBenchmark);
    const blob = new Blob([csv], { type: 'text/csv;charset=utf-8;' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `bcnbench_winlator_${new Date().toISOString().slice(0, 10)}.csv`;
    a.click();
    URL.revokeObjectURL(url);
  };

  return (
    <div className="max-w-[1280px] mx-auto px-4 lg:px-8 py-6 space-y-6">
      <div className="flex flex-col md:flex-row md:items-end justify-between gap-4 border-b border-white/10 pb-5">
        <div>
          <h1 className="font-display text-2xl font-bold text-slate-100">
            GPU Diagnostics & Winlator Readiness Profile
          </h1>
          <p className="mt-1 text-sm text-slate-400">
            Hardware inspection for BC1–BC7 block compression extensions and Winlator driver tuning guidelines.
          </p>
        </div>
        <div className="flex items-center gap-3">
          {lastBenchmark && (
            <button
              type="button"
              onClick={handleExportCsv}
              className="flex items-center gap-2 px-3.5 py-2 rounded-lg border border-white/10 bg-[#131822] hover:bg-slate-800 text-xs font-medium text-slate-200 transition-colors"
            >
              <Download className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Export CSV</span>
            </button>
          )}
          <button
            type="button"
            onClick={onStartBenchmark}
            className="flex items-center gap-2 px-4 py-2 rounded-lg bg-amber-500 hover:bg-amber-400 text-xs font-semibold text-slate-950 transition-colors"
          >
            <Play className="w-3.5 h-3.5 fill-current" aria-hidden="true" />
            <span>Re-run 3D Benchmark</span>
          </button>
        </div>
      </div>

      {/* Hardware Spec Grid */}
      <div className="grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-4 gap-4">
        <div className="rounded-xl border border-white/10 bg-[#131822] p-4">
          <div className="text-xs text-slate-400">Active GPU Renderer</div>
          <div className="mt-1.5 font-mono text-sm font-semibold text-slate-100 break-words">
            {capabilities.unmaskedRenderer}
          </div>
          <div className="mt-1 text-xs text-slate-500">Vendor: {capabilities.unmaskedVendor}</div>
        </div>

        <div className="rounded-xl border border-white/10 bg-[#131822] p-4">
          <div className="text-xs text-slate-400">Detected Driver Path</div>
          <div className="mt-1.5 font-display text-lg font-bold text-sky-400">
            {capabilities.driverHint === 'turnip'
              ? 'Turnip / Adreno'
              : capabilities.driverHint === 'virgl'
                ? 'VirGL'
                : capabilities.driverHint === 'zink'
                  ? 'Mesa Zink'
                  : capabilities.driverHint === 'software'
                    ? 'Software Fallback'
                    : 'Hardware GPU'}
          </div>
          <div className="mt-1 text-xs text-slate-500">
            {capabilities.isSoftwareGl ? 'CPU emulation (non-hardware)' : 'Hardware GPU acceleration active'}
          </div>
        </div>

        <div className="rounded-xl border border-white/10 bg-[#131822] p-4">
          <div className="text-xs text-slate-400">Max Texture Dimension</div>
          <div className="mt-1.5 font-mono text-lg font-bold text-slate-100 tabular-nums">
            {capabilities.maxTextureSize} × {capabilities.maxTextureSize} px
          </div>
          <div className="mt-1 text-xs text-slate-500">
            Texture Units: {capabilities.maxCombinedTextureImageUnits}
          </div>
        </div>

        <div className="rounded-xl border border-white/10 bg-[#131822] p-4">
          <div className="text-xs text-slate-400">Max Anisotropic Filtering</div>
          <div className="mt-1.5 font-mono text-lg font-bold text-slate-100 tabular-nums">
            {capabilities.maxAnisotropy}×
          </div>
          <div className="mt-1 text-xs text-slate-500">Grazing-angle texture sharpness</div>
        </div>
      </div>

      {/* BCn Extension Support Table */}
      <div className="rounded-xl border border-white/10 bg-[#131822] overflow-hidden">
        <div className="px-5 py-3.5 border-b border-white/10">
          <h2 className="font-display text-base font-semibold text-slate-100">
            GPU Compressed Texture Extension Support
          </h2>
        </div>
        <div className="divide-y divide-white/5">
          {extensionRows.map((row) => (
            <div
              key={row.extKey}
              className="px-5 py-3.5 flex flex-col sm:flex-row sm:items-center justify-between gap-2"
            >
              <div>
                <div className="text-sm font-medium text-slate-100">{row.name}</div>
                <div className="text-xs text-slate-400 mt-0.5">
                  <span className="font-mono text-slate-500">{row.extKey}</span>
                  <span className="mx-2" aria-hidden="true">·</span>
                  <span>{row.role}</span>
                </div>
              </div>
              <div className="flex items-center gap-1.5 shrink-0 text-xs font-medium">
                {row.supported && !capabilities.isSoftwareGl ? (
                  <>
                    <CheckCircle2 className="w-4 h-4 text-emerald-400" aria-hidden="true" />
                    <span className="text-emerald-400">Hardware Supported</span>
                  </>
                ) : row.supported && capabilities.isSoftwareGl ? (
                  <>
                    <AlertTriangle className="w-4 h-4 text-amber-400" aria-hidden="true" />
                    <span className="text-amber-300">Exposed (Software Emulation)</span>
                  </>
                ) : (
                  <>
                    <AlertTriangle className="w-4 h-4 text-red-400" aria-hidden="true" />
                    <span className="text-red-400">Not Exposed</span>
                  </>
                )}
              </div>
            </div>
          ))}
        </div>
      </div>

      {/* Benchmark Results & Winlator Verdict */}
      {lastBenchmark ? (
        <div className="grid grid-cols-1 lg:grid-cols-3 gap-5">
          <div className="lg:col-span-2 rounded-xl border border-white/10 bg-[#131822] overflow-hidden">
            <div className="px-5 py-3.5 border-b border-white/10 flex items-center justify-between">
              <h2 className="font-display text-base font-semibold text-slate-100">
                Latest Benchmark Run ({lastBenchmark.resolution}×{lastBenchmark.resolution})
              </h2>
              <span className="font-mono text-xs text-slate-400">
                {new Date(lastBenchmark.timestamp).toLocaleTimeString('en-US')}
              </span>
            </div>
            <div className="overflow-x-auto">
              <table className="w-full text-left text-xs">
                <thead className="border-b border-white/10 bg-[#0F131C] text-slate-400">
                  <tr>
                    <th className="py-3 px-4 font-medium">Format</th>
                    <th className="py-3 px-4 font-medium">Decode Mode</th>
                    <th className="py-3 px-4 font-medium text-right">Avg FPS</th>
                    <th className="py-3 px-4 font-medium text-right">1% Low</th>
                    <th className="py-3 px-4 font-medium text-right">Frame Time</th>
                    <th className="py-3 px-4 font-medium text-right">VRAM</th>
                  </tr>
                </thead>
                <tbody className="divide-y divide-white/5">
                  {lastBenchmark.metrics.map((m) => (
                    <tr key={m.format}>
                      <td className="py-3 px-4 font-mono font-semibold text-slate-100">
                        {BCN_FORMATS[m.format].shortName}
                      </td>
                      <td className="py-3 px-4 text-slate-300">
                        {m.format === 'RAW_RGBA8'
                          ? 'Raw RGBA8'
                          : m.hardwareSupported
                            ? 'Hardware BCn'
                            : 'Software Decode'}
                      </td>
                      <td className="py-3 px-4 font-mono text-right text-amber-400 tabular-nums">
                        {m.avgFps.toFixed(1)}
                      </td>
                      <td className="py-3 px-4 font-mono text-right text-slate-200 tabular-nums">
                        {m.p1LowFps.toFixed(1)}
                      </td>
                      <td className="py-3 px-4 font-mono text-right text-slate-300 tabular-nums">
                        {m.avgFrameTimeMs.toFixed(1)} ms
                      </td>
                      <td className="py-3 px-4 font-mono text-right text-emerald-400 tabular-nums">
                        {formatBytes(m.vramBytes)}
                      </td>
                    </tr>
                  ))}
                </tbody>
              </table>
            </div>
          </div>

          <div className="rounded-xl border border-white/10 bg-[#131822] p-5 flex flex-col justify-between">
            <div>
              <h2 className="font-display text-base font-semibold text-slate-100">
                Winlator Optimization Advice
              </h2>
              <p className="mt-2 text-xs text-slate-300 leading-relaxed">
                {lastBenchmark.verdict.summary}
              </p>
              <ul className="mt-4 space-y-2.5 text-xs text-slate-400">
                {lastBenchmark.verdict.recommendations.map((rec, idx) => (
                  <li key={idx} className="leading-relaxed">
                    {idx + 1}. {rec}
                  </li>
                ))}
              </ul>
            </div>
            <button
              type="button"
              onClick={onGoToWindowsExport}
              className="mt-5 w-full py-2 px-4 rounded-lg bg-sky-500 hover:bg-sky-400 text-xs font-semibold text-slate-950 transition-colors"
            >
              Download Native Windows .EXE for Winlator
            </button>
          </div>
        </div>
      ) : (
        <div className="rounded-xl border border-white/10 bg-[#131822] p-6 flex flex-col sm:flex-row sm:items-center justify-between gap-4">
          <div>
            <h2 className="font-display text-base font-semibold text-slate-100">
              No Benchmark Data Recorded Yet
            </h2>
            <p className="mt-1 text-xs text-slate-400">
              Run the automated 3D benchmark to measure actual FPS, 1% Low, and VRAM per BCn format, or download the standalone Windows .EXE to test directly inside your Winlator container.
            </p>
          </div>
          <button
            type="button"
            onClick={onGoToWindowsExport}
            className="px-4 py-2 rounded-lg border border-white/10 bg-slate-800 hover:bg-slate-700 text-xs font-medium text-slate-100 whitespace-nowrap shrink-0 transition-colors"
          >
            Open Windows .EXE Download
          </button>
        </div>
      )}
    </div>
  );
};
