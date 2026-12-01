import { useEffect, useState } from 'react';
import { Cpu, Download, Layers, Wrench } from 'lucide-react';
import { BcnFormatId, BenchmarkRunResult, GpuCapabilities, TexturePresetId } from './bcn/types';
import { probeGpuCapabilities } from './bcn/winlatorDiagnostics';
import { AppTab, TopBar } from './components/TopBar';
import { SceneViewport3D } from './components/SceneViewport3D';
import { BlockInspectorView } from './components/BlockInspectorView';
import { WinlatorDiagnosticsView } from './components/WinlatorDiagnosticsView';
import { WindowsExportView } from './components/WindowsExportView';

const MOBILE_TABS: Array<{ id: AppTab; label: string; icon: typeof Cpu }> = [
  { id: 'viewport', label: '3D', icon: Cpu },
  { id: 'inspector', label: 'Blocks', icon: Layers },
  { id: 'diagnostics', label: 'Winlator', icon: Wrench },
  { id: 'windows_export', label: 'Win .EXE', icon: Download },
];

export default function App() {
  const [activeTab, setActiveTab] = useState<AppTab>('viewport');
  const [capabilities, setCapabilities] = useState<GpuCapabilities>(() => probeGpuCapabilities());
  const [activeFormat, setActiveFormat] = useState<BcnFormatId>('BC7');
  const [activePreset, setActivePreset] = useState<TexturePresetId>('stone_masonry');
  const [textureSize, setTextureSize] = useState<256 | 512 | 1024>(256);
  const [anisotropy, setAnisotropy] = useState<1 | 4 | 16>(4);
  const [isBenchmarkRunning, setIsBenchmarkRunning] = useState(false);
  const [lastBenchmark, setLastBenchmark] = useState<BenchmarkRunResult | null>(null);

  useEffect(() => {
    const probed = probeGpuCapabilities();
    setCapabilities(probed);
    // Default to best hardware-supported format on initial load
    if (!probed.extensions.bptc && probed.extensions.s3tc) {
      setActiveFormat('BC3');
    } else if (!probed.extensions.s3tc) {
      setActiveFormat('BC1');
    }
  }, []);

  const handleToggleBenchmark = () => {
    if (isBenchmarkRunning) {
      setIsBenchmarkRunning(false);
    } else {
      setActiveTab('viewport');
      setIsBenchmarkRunning(true);
    }
  };

  const handleBenchmarkComplete = (result: BenchmarkRunResult) => {
    setIsBenchmarkRunning(false);
    setLastBenchmark(result);
  };

  return (
    <div className="min-h-screen flex flex-col bg-[#0B0E14] text-slate-100">
      <TopBar
        activeTab={activeTab}
        onSelectTab={setActiveTab}
        isBenchmarkRunning={isBenchmarkRunning}
        onToggleBenchmark={handleToggleBenchmark}
      />

      {/* Mobile Secondary Navigation Strip (hidden on md+) */}
      <nav
        aria-label="Mobile navigation"
        className="md:hidden grid grid-cols-4 border-b border-white/10 bg-[#0F131C]"
      >
        {MOBILE_TABS.map((tab) => {
          const Icon = tab.icon;
          const active = activeTab === tab.id;
          return (
            <button
              key={tab.id}
              type="button"
              onClick={() => setActiveTab(tab.id)}
              className={`flex items-center justify-center gap-1.5 py-2.5 text-xs font-medium transition-colors ${
                active ? 'text-amber-400 border-b-2 border-amber-400' : 'text-slate-400 hover:text-slate-200'
              }`}
            >
              <Icon className="w-3.5 h-3.5 shrink-0" aria-hidden="true" />
              <span className="truncate">{tab.label}</span>
            </button>
          );
        })}
      </nav>

      <main className="flex-1 flex flex-col min-h-0">
        {activeTab === 'viewport' && (
          <SceneViewport3D
            capabilities={capabilities}
            activeFormat={activeFormat}
            onChangeFormat={setActiveFormat}
            activePreset={activePreset}
            onChangePreset={setActivePreset}
            textureSize={textureSize}
            onChangeTextureSize={setTextureSize}
            anisotropy={anisotropy}
            onChangeAnisotropy={setAnisotropy}
            isBenchmarkRunning={isBenchmarkRunning}
            onBenchmarkComplete={handleBenchmarkComplete}
            lastBenchmark={lastBenchmark}
            onOpenDiagnostics={() => setActiveTab('diagnostics')}
          />
        )}

        {activeTab === 'inspector' && (
          <BlockInspectorView
            activePreset={activePreset}
            onChangePreset={setActivePreset}
            activeFormat={activeFormat}
            onChangeFormat={setActiveFormat}
          />
        )}

        {activeTab === 'diagnostics' && (
          <WinlatorDiagnosticsView
            capabilities={capabilities}
            lastBenchmark={lastBenchmark}
            onStartBenchmark={handleToggleBenchmark}
            onGoToWindowsExport={() => setActiveTab('windows_export')}
          />
        )}

        {activeTab === 'windows_export' && (
          <WindowsExportView
            activePreset={activePreset}
            onChangePreset={setActivePreset}
          />
        )}
      </main>
    </div>
  );
}
