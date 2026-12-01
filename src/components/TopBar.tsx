import React from 'react';
import { Cpu, Download, Layers, Play, Square, Wrench } from 'lucide-react';

export type AppTab = 'viewport' | 'inspector' | 'diagnostics' | 'windows_export';

interface TopBarProps {
  activeTab: AppTab;
  onSelectTab: (tab: AppTab) => void;
  isBenchmarkRunning: boolean;
  onToggleBenchmark: () => void;
}

const NAV_ITEMS: Array<{ id: AppTab; label: string; icon: React.ComponentType<{ className?: string }> }> = [
  { id: 'viewport', label: '3D Viewport', icon: Cpu },
  { id: 'inspector', label: 'BCn Block Inspector', icon: Layers },
  { id: 'diagnostics', label: 'Winlator Diagnostics', icon: Wrench },
  { id: 'windows_export', label: 'Windows .EXE', icon: Download },
];

export const TopBar: React.FC<TopBarProps> = ({
  activeTab,
  onSelectTab,
  isBenchmarkRunning,
  onToggleBenchmark,
}) => {
  return (
    <header className="h-14 shrink-0 border-b border-white/10 bg-[#0F131C] px-4 lg:px-6 flex items-center justify-between gap-8">
      {/* Zone 1: Single-line brand wordmark */}
      <a
        href="#viewport"
        onClick={(e) => {
          e.preventDefault();
          onSelectTab('viewport');
        }}
        className="font-display text-lg font-bold tracking-tight text-slate-100 whitespace-nowrap shrink-0 hover:text-amber-400 transition-colors"
      >
        BCn Bench
      </a>

      {/* Zone 2: Clean single-line navigation links */}
      <nav aria-label="Primary navigation" className="hidden md:flex items-center gap-6">
        {NAV_ITEMS.map((item) => {
          const Icon = item.icon;
          const active = activeTab === item.id;
          return (
            <button
              key={item.id}
              type="button"
              onClick={() => onSelectTab(item.id)}
              aria-current={active ? 'page' : undefined}
              className={`relative flex items-center gap-2 py-1.5 text-sm font-medium whitespace-nowrap shrink-0 transition-colors focus-visible:outline-2 focus-visible:outline-offset-4 focus-visible:outline-amber-400 ${
                active
                  ? 'text-amber-400'
                  : 'text-slate-400 hover:text-slate-100'
              }`}
            >
              <Icon className="w-4 h-4 shrink-0" aria-hidden="true" />
              <span>{item.label}</span>
              {active && (
                <span className="absolute inset-x-0 -bottom-[15px] h-0.5 bg-amber-400" aria-hidden="true" />
              )}
            </button>
          );
        })}
      </nav>

      {/* Zone 3: Single primary action button */}
      <div className="flex items-center shrink-0">
        <button
          type="button"
          onClick={onToggleBenchmark}
          className={`flex items-center gap-2 px-4 py-2 rounded-lg text-xs font-semibold whitespace-nowrap shrink-0 transition-colors focus-visible:outline-2 focus-visible:outline-offset-2 focus-visible:outline-amber-400 ${
            isBenchmarkRunning
              ? 'bg-red-600 hover:bg-red-500 text-white'
              : 'bg-amber-500 hover:bg-amber-400 text-slate-950'
          }`}
        >
          {isBenchmarkRunning ? (
            <>
              <Square className="w-3.5 h-3.5 fill-current" aria-hidden="true" />
              <span>Stop Benchmark</span>
            </>
          ) : (
            <>
              <Play className="w-3.5 h-3.5 fill-current" aria-hidden="true" />
              <span>Run Benchmark</span>
            </>
          )}
        </button>
      </div>
    </header>
  );
};
