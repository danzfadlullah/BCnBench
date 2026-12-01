import React, { useMemo, useState } from 'react';
import { Download, FileCode2, FolderArchive, Terminal } from 'lucide-react';
import { TEXTURE_PRESET_META } from '../bcn/proceduralTextures';
import { TexturePresetId } from '../bcn/types';
import {
  buildWindowsBenchmarkKitZip,
  generateCppD3D11Benchmark,
  generateWindowsBatchLauncher,
  generateWindowsCSharpBenchmark,
} from '../bcn/windowsAppGenerator';

interface WindowsExportViewProps {
  activePreset: TexturePresetId;
  onChangePreset: (preset: TexturePresetId) => void;
}

type CodePreviewKey = 'cpp' | 'bat' | 'cs';

export const WindowsExportView: React.FC<WindowsExportViewProps> = ({
  activePreset,
  onChangePreset,
}) => {
  const [ddsResolution, setDdsResolution] = useState<256 | 512>(256);
  const [previewKey, setPreviewKey] = useState<CodePreviewKey>('cpp');
  const [downloadingZip, setDownloadingZip] = useState(false);

  const codePreview = useMemo(() => {
    if (previewKey === 'bat') return generateWindowsBatchLauncher();
    if (previewKey === 'cs') return generateWindowsCSharpBenchmark();
    return generateCppD3D11Benchmark();
  }, [previewKey]);

  const handleDownloadKit = async () => {
    setDownloadingZip(true);
    try {
      const fetchBin = async (path: string): Promise<Uint8Array | undefined> => {
        try {
          const res = await fetch(path);
          if (res.ok) return new Uint8Array(await res.arrayBuffer());
        } catch {
          // Graceful fallback if binary is unavailable
        }
        return undefined;
      };

      const [x64, x32] = await Promise.all([
        fetchBin('/BCnBench_x64.exe'),
        fetchBin('/BCnBench_x32.exe'),
      ]);

      const zipData = buildWindowsBenchmarkKitZip(activePreset, ddsResolution, { x64, x32 });
      const blob = new Blob([zipData.buffer as ArrayBuffer], { type: 'application/zip' });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = `BCnBench_Kit_${activePreset}_${ddsResolution}.zip`;
      a.click();
      URL.revokeObjectURL(url);
    } finally {
      setDownloadingZip(false);
    }
  };

  return (
    <div className="max-w-[1280px] mx-auto px-4 lg:px-8 py-6 space-y-6">
      <div className="flex flex-col lg:flex-row lg:items-end justify-between gap-4 border-b border-white/10 pb-5">
        <div>
          <h1 className="font-display text-2xl font-bold text-slate-100">
            BCn Bench Native Windows Executables (.EXE)
          </h1>
          <p className="mt-1 text-sm text-slate-400 max-w-3xl">
            Download ready-to-run Direct3D 11 (DXVK / WineD3D) launcher executables in both <span className="font-mono text-slate-200">x64</span> and <span className="font-mono text-slate-200">x32</span> variants—inspect GPU BC1–BC7 support and configure test options before running the 3D benchmark inside Winlator.
          </p>
        </div>

        <div className="flex flex-wrap items-center gap-2.5 shrink-0">
          <a
            href="/BCnBench_x64.exe"
            download="BCnBench_x64.exe"
            data-testid="download-exe-x64-btn"
            className="flex items-center gap-2 px-4 py-2.5 rounded-lg bg-amber-500 hover:bg-amber-400 text-xs font-semibold text-slate-950 whitespace-nowrap transition-colors"
          >
            <Download className="w-4 h-4" aria-hidden="true" />
            <span>Download x64 (.exe)</span>
          </a>

          <a
            href="/BCnBench_x32.exe"
            download="BCnBench_x32.exe"
            data-testid="download-exe-x32-btn"
            className="flex items-center gap-2 px-4 py-2.5 rounded-lg bg-sky-500 hover:bg-sky-400 text-xs font-semibold text-slate-950 whitespace-nowrap transition-colors"
          >
            <Download className="w-4 h-4" aria-hidden="true" />
            <span>Download x32 (.exe)</span>
          </a>

          <button
            type="button"
            onClick={handleDownloadKit}
            disabled={downloadingZip}
            data-testid="download-winlator-zip-btn"
            className="flex items-center gap-2 px-4 py-2.5 rounded-lg border border-white/15 bg-slate-800 hover:bg-slate-700 text-xs font-medium text-slate-100 whitespace-nowrap transition-colors disabled:opacity-60"
          >
            <FolderArchive className="w-4 h-4 text-sky-400" aria-hidden="true" />
            <span>{downloadingZip ? 'Building ZIP Kit...' : 'Download Full Kit (.zip)'}</span>
          </button>
        </div>
      </div>

      <div className="grid grid-cols-1 lg:grid-cols-12 gap-6">
        {/* Left column: DDS Kit Configuration & Step-by-step Winlator guide */}
        <div className="lg:col-span-5 space-y-5">
          <div className="rounded-xl border border-white/10 bg-[#131822] p-5 space-y-4">
            <div className="flex items-center gap-2 text-sm font-semibold text-slate-100">
              <FolderArchive className="w-4 h-4 text-amber-400" aria-hidden="true" />
              <span>Winlator Kit &amp; DDS Asset Settings</span>
            </div>

            <div className="space-y-3">
              <label className="block text-xs text-slate-400">
                <span className="block mb-1.5">Test Game Texture (.DDS Full Mipmap Chain)</span>
                <select
                  value={activePreset}
                  onChange={(e) => onChangePreset(e.target.value as TexturePresetId)}
                  className="w-full rounded-md border border-white/10 bg-[#0B0E14] px-3 py-2 text-xs text-slate-100 focus:outline-none focus:border-amber-400"
                >
                  {(Object.keys(TEXTURE_PRESET_META) as TexturePresetId[]).map((pid) => (
                    <option key={pid} value={pid}>
                      {TEXTURE_PRESET_META[pid].label}
                    </option>
                  ))}
                </select>
              </label>

              <div className="text-xs text-slate-400">
                <span className="block mb-1.5">DDS Texture Resolution (in ZIP Kit)</span>
                <div className="grid grid-cols-2 gap-2">
                  {([256, 512] as const).map((res) => (
                    <button
                      key={res}
                      type="button"
                      onClick={() => setDdsResolution(res)}
                      className={`py-2 px-3 rounded-md font-mono text-xs border transition-colors ${
                        ddsResolution === res
                          ? 'border-amber-500 bg-amber-500/15 text-amber-300 font-semibold'
                          : 'border-white/10 bg-[#0B0E14] text-slate-300 hover:text-white'
                      }`}
                    >
                      {res} × {res} px
                    </button>
                  ))}
                </div>
              </div>
            </div>

            <div className="border-t border-white/10 pt-4 text-xs text-slate-400 space-y-1.5">
              <div className="font-semibold text-slate-200">Included in Full ZIP Kit:</div>
              <div className="font-mono text-[11px] text-amber-300">· BCnBench_x64.exe (64-bit Direct3D 11)</div>
              <div className="font-mono text-[11px] text-sky-300">· BCnBench_x32.exe (32-bit Direct3D 11)</div>
              <div className="font-mono text-[11px]">· BCnBench_GL.bat &amp; BCnBench_GL.cs (OpenGL WGL)</div>
              <div className="font-mono text-[11px]">· native_cpp/BCnBench_DDSProbe.cpp</div>
              <div className="font-mono text-[11px]">· textures/test_bc1.dds, bc3, bc5, bc7.dds</div>
              <div className="font-mono text-[11px]">· README_WINLATOR.txt</div>
            </div>
          </div>

          <div className="rounded-xl border border-white/10 bg-[#131822] p-5 space-y-3">
            <div className="flex items-center gap-2 text-sm font-semibold text-slate-100">
              <Terminal className="w-4 h-4 text-sky-400" aria-hidden="true" />
              <span>How to Run in Winlator</span>
            </div>
            <ol className="space-y-2.5 text-xs text-slate-400 leading-relaxed list-decimal list-inside">
              <li>
                Download <span className="font-mono text-amber-300">BCnBench_x64.exe</span> (for standard Box64 containers) or <span className="font-mono text-sky-300">BCnBench_x32.exe</span> (for 32-bit WoW64/Box86 containers) into Android <span className="font-mono text-slate-200">Downloads</span> (Drive <span className="font-mono text-slate-200">D:\</span> in Winlator).
              </li>
              <li>
                Launch your Winlator container configured with <span className="text-slate-200 font-medium">Turnip + DXVK</span> (or <span className="text-slate-200 font-medium">VirGL + WineD3D</span> for non-Adreno GPUs).
              </li>
              <li>
                Double-click the executable to open the <span className="text-slate-200 font-medium">Launcher</span>—review your GPU adapter and BC1–BC7 flags, pick resolution and preset, then click <span className="text-amber-300 font-medium">Run Benchmark</span> or <span className="text-sky-300 font-medium">Run Verification</span> (or run with <span className="font-mono text-slate-200">--full</span> / <span className="font-mono text-slate-200">--quick</span> CLI flags).
              </li>
              <li>
                Press <span className="font-mono text-slate-200">1–5</span> to switch formats, <span className="font-mono text-slate-200">B</span> to re-run the sweep, and <span className="font-mono text-slate-200">S</span> to export <span className="font-mono text-slate-200">BCnBench_Report.txt</span> (verification writes <span className="font-mono text-slate-200">BCnBench_RESULT.txt</span>).
              </li>
            </ol>
          </div>
        </div>

        {/* Right column: Native Windows Source Code Preview */}
        <div className="lg:col-span-7 rounded-xl border border-white/10 bg-[#131822] overflow-hidden flex flex-col">
          <div className="px-4 py-3 border-b border-white/10 flex flex-wrap items-center justify-between gap-3 bg-[#0F131C]">
            <div className="flex items-center gap-2 text-xs font-medium text-slate-200">
              <FileCode2 className="w-4 h-4 text-amber-400" aria-hidden="true" />
              <span>Native Windows Source Preview</span>
            </div>
            <div className="flex items-center gap-1 rounded-md border border-white/10 bg-[#131822] p-1">
              <button
                type="button"
                onClick={() => setPreviewKey('cpp')}
                className={`px-2.5 py-1 rounded text-[11px] font-mono transition-colors ${
                  previewKey === 'cpp' ? 'bg-amber-500 text-slate-950 font-semibold' : 'text-slate-400 hover:text-white'
                }`}
              >
                BCnBench_DDSProbe.cpp
              </button>
              <button
                type="button"
                onClick={() => setPreviewKey('bat')}
                className={`px-2.5 py-1 rounded text-[11px] font-mono transition-colors ${
                  previewKey === 'bat' ? 'bg-amber-500 text-slate-950 font-semibold' : 'text-slate-400 hover:text-white'
                }`}
              >
                BCnBench_GL.bat
              </button>
              <button
                type="button"
                onClick={() => setPreviewKey('cs')}
                className={`px-2.5 py-1 rounded text-[11px] font-mono transition-colors ${
                  previewKey === 'cs' ? 'bg-amber-500 text-slate-950 font-semibold' : 'text-slate-400 hover:text-white'
                }`}
              >
                BCnBench_GL.cs
              </button>
            </div>
          </div>
          <pre className="p-4 text-[11px] leading-relaxed font-mono text-slate-300 overflow-auto max-h-[520px] bg-[#0B0E14]">
            <code>{codePreview}</code>
          </pre>
        </div>
      </div>
    </div>
  );
};
