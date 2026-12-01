import React, { useEffect, useMemo, useRef, useState } from 'react';
import { Download, Grid } from 'lucide-react';
import {
  buildDDSFile,
  computeImageMetrics,
  decodeBcnToRgba,
  encodeBcnTextureWithMipmaps,
} from '../bcn/codec';
import { generateProceduralTextureSet, TEXTURE_PRESET_META } from '../bcn/proceduralTextures';
import { BCN_FORMATS, BcnFormatId, TexturePresetId } from '../bcn/types';
import { formatBytes } from '../bcn/winlatorDiagnostics';

interface BlockInspectorViewProps {
  activePreset: TexturePresetId;
  onChangePreset: (preset: TexturePresetId) => void;
  activeFormat: BcnFormatId;
  onChangeFormat: (fmt: BcnFormatId) => void;
}

const INSPECT_FORMATS: BcnFormatId[] = ['BC1', 'BC3', 'BC4', 'BC5', 'BC7'];

function drawRgbaToCanvas(
  canvas: HTMLCanvasElement | null,
  rgba: Uint8Array,
  size: number,
  zoom: number,
  showBlockGrid: boolean
): void {
  if (!canvas) return;
  const offscreen = document.createElement('canvas');
  offscreen.width = size;
  offscreen.height = size;
  const octx = offscreen.getContext('2d');
  if (!octx) return;
  const imgData = new ImageData(new Uint8ClampedArray(rgba), size, size);
  octx.putImageData(imgData, 0, 0);

  const displaySize = 256;
  canvas.width = displaySize;
  canvas.height = displaySize;
  const ctx = canvas.getContext('2d');
  if (!ctx) return;

  // Checkerboard background for alpha visibility
  for (let y = 0; y < displaySize; y += 16) {
    for (let x = 0; x < displaySize; x += 16) {
      ctx.fillStyle = ((x + y) / 16) % 2 === 0 ? '#1a202c' : '#252d3d';
      ctx.fillRect(x, y, 16, 16);
    }
  }

  ctx.imageSmoothingEnabled = false;
  const cropSize = Math.max(16, Math.round(size / zoom));
  const offset = Math.floor((size - cropSize) / 2);
  ctx.drawImage(offscreen, offset, offset, cropSize, cropSize, 0, 0, displaySize, displaySize);

  if (showBlockGrid && zoom >= 2) {
    const pxPerTexel = displaySize / cropSize;
    const step = pxPerTexel * 4;
    if (step >= 6) {
      ctx.strokeStyle = 'rgba(245, 158, 11, 0.45)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      for (let p = 0; p <= displaySize; p += step) {
        ctx.moveTo(p + 0.5, 0);
        ctx.lineTo(p + 0.5, displaySize);
        ctx.moveTo(0, p + 0.5);
        ctx.lineTo(displaySize, p + 0.5);
      }
      ctx.stroke();
    }
  }
}

export const BlockInspectorView: React.FC<BlockInspectorViewProps> = ({
  activePreset,
  onChangePreset,
  activeFormat,
  onChangeFormat,
}) => {
  const effectiveFormat: BcnFormatId = activeFormat === 'RAW_RGBA8' ? 'BC1' : activeFormat;
  const [zoom, setZoom] = useState<1 | 2 | 4 | 8>(2);
  const [showBlockGrid, setShowBlockGrid] = useState(false);

  const origCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const bcnCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const diffCanvasRef = useRef<HTMLCanvasElement | null>(null);

  const size = 256;

  const analysis = useMemo(() => {
    const texSet = generateProceduralTextureSet(activePreset, size);
    const results = INSPECT_FORMATS.map((fmt) => {
      const srcRgba =
        fmt === 'BC5'
          ? texSet.normalRgba
          : fmt === 'BC4'
            ? texSet.roughnessRgba
            : texSet.albedoRgba;
      const encoded = encodeBcnTextureWithMipmaps(fmt, srcRgba, size, size, true);
      const decoded = decodeBcnToRgba(fmt, encoded.mipLevels[0].data, size, size);
      const metrics = computeImageMetrics(srcRgba, decoded);
      return {
        format: fmt,
        srcRgba,
        encoded,
        decoded,
        metrics,
      };
    });
    return { texSet, results };
  }, [activePreset]);

  const currentItem =
    analysis.results.find((r) => r.format === effectiveFormat) || analysis.results[0];

  const diffRgba = useMemo(() => {
    const out = new Uint8Array(size * size * 4);
    const a = currentItem.srcRgba;
    const b = currentItem.decoded;
    for (let i = 0; i < out.length; i += 4) {
      const dr = Math.abs(a[i] - b[i]) * 6;
      const dg = Math.abs(a[i + 1] - b[i + 1]) * 6;
      const db = Math.abs(a[i + 2] - b[i + 2]) * 6;
      const da = Math.abs(a[i + 3] - b[i + 3]) * 6;
      const mag = Math.min(255, Math.round((dr + dg + db + da) / 3));
      out[i] = Math.min(255, mag * 1.3);
      out[i + 1] = Math.min(255, Math.round(mag * 0.45));
      out[i + 2] = 32;
      out[i + 3] = 255;
    }
    return out;
  }, [currentItem]);

  useEffect(() => {
    drawRgbaToCanvas(origCanvasRef.current, currentItem.srcRgba, size, zoom, showBlockGrid);
    drawRgbaToCanvas(bcnCanvasRef.current, currentItem.decoded, size, zoom, showBlockGrid);
    drawRgbaToCanvas(diffCanvasRef.current, diffRgba, size, zoom, showBlockGrid);
  }, [currentItem, diffRgba, zoom, showBlockGrid]);

  const handleDownloadDds = () => {
    const dds = buildDDSFile(currentItem.encoded);
    const blob = new Blob([dds.buffer as ArrayBuffer], { type: 'application/octet-stream' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `${activePreset}_${currentItem.format.toLowerCase()}.dds`;
    a.click();
    URL.revokeObjectURL(url);
  };

  return (
    <div className="max-w-[1280px] mx-auto px-4 lg:px-8 py-6 space-y-6">
      {/* Header & Controls */}
      <div className="space-y-4 border-b border-white/10 pb-5">
        <div className="flex flex-col sm:flex-row sm:items-end justify-between gap-4">
          <div>
            <h1 className="font-display text-2xl font-bold text-slate-100">
              BCn Block & Compression Quality Inspector
            </h1>
            <p className="mt-1 text-sm text-slate-400">
              Compare raw RGBA8 source textures against decoded 4×4 BC1–BC7 blocks and amplified pixel error maps.
            </p>
          </div>
          <button
            type="button"
            onClick={handleDownloadDds}
            className="flex items-center gap-1.5 px-3.5 py-2 rounded-md bg-slate-800 hover:bg-slate-700 text-xs font-medium text-slate-100 whitespace-nowrap shrink-0 transition-colors"
          >
            <Download className="w-3.5 h-3.5" aria-hidden="true" />
            <span>Export .DDS</span>
          </button>
        </div>

        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex flex-wrap items-center gap-3">
            <label className="flex items-center gap-2 text-xs text-slate-400">
              <span>Texture</span>
              <select
                value={activePreset}
                onChange={(e) => onChangePreset(e.target.value as TexturePresetId)}
                className="rounded-md border border-white/10 bg-[#131822] px-3 py-1.5 text-xs text-slate-100 focus:outline-none focus:border-amber-400"
              >
                {(Object.keys(TEXTURE_PRESET_META) as TexturePresetId[]).map((pid) => (
                  <option key={pid} value={pid}>
                    {TEXTURE_PRESET_META[pid].label}
                  </option>
                ))}
              </select>
            </label>

            <div className="flex items-center gap-1 rounded-md border border-white/10 bg-[#131822] p-1">
              {INSPECT_FORMATS.map((fmt) => (
                <button
                  key={fmt}
                  type="button"
                  onClick={() => onChangeFormat(fmt)}
                  className={`px-2.5 py-1 rounded text-xs font-mono font-medium transition-colors ${
                    effectiveFormat === fmt
                      ? 'bg-amber-500 text-slate-950 font-semibold'
                      : 'text-slate-300 hover:text-white'
                  }`}
                >
                  {fmt}
                </button>
              ))}
            </div>
          </div>

          <div className="flex items-center gap-2.5">
            <div className="flex items-center gap-1 rounded-md border border-white/10 bg-[#131822] p-1">
              {([1, 2, 4, 8] as const).map((z) => (
                <button
                  key={z}
                  type="button"
                  onClick={() => {
                    setZoom(z);
                    if (z >= 4) setShowBlockGrid(true);
                  }}
                  className={`px-2 py-1 rounded text-xs font-mono transition-colors ${
                    zoom === z ? 'bg-sky-500 text-slate-950 font-semibold' : 'text-slate-300 hover:text-white'
                  }`}
                >
                  {z}×
                </button>
              ))}
            </div>

            <button
              type="button"
              onClick={() => setShowBlockGrid((v) => !v)}
              className={`flex items-center gap-1.5 px-3 py-1.5 rounded-md border text-xs font-medium whitespace-nowrap transition-colors ${
                showBlockGrid
                  ? 'border-amber-500/50 bg-amber-500/10 text-amber-300'
                  : 'border-white/10 bg-[#131822] text-slate-400 hover:text-slate-200'
              }`}
            >
              <Grid className="w-3.5 h-3.5" aria-hidden="true" />
              <span>4×4 Block Grid</span>
            </button>
          </div>
        </div>
      </div>

      {/* 3-Panel Visual Comparison */}
      <div className="grid grid-cols-1 md:grid-cols-3 gap-5">
        <div className="rounded-xl border border-white/10 bg-[#131822] p-4">
          <div className="flex items-center justify-between text-xs mb-3">
            <span className="font-semibold text-slate-100">Original Source (RGBA8)</span>
            <span className="font-mono text-slate-400">32 bpp · Reference</span>
          </div>
          <div className="flex justify-center">
            <canvas
              ref={origCanvasRef}
              data-testid="inspector-canvas-orig"
              className="w-full max-w-[256px] aspect-square rounded-lg border border-white/10"
            />
          </div>
        </div>

        <div className="rounded-xl border border-white/10 bg-[#131822] p-4">
          <div className="flex items-center justify-between text-xs mb-3">
            <span className="font-semibold text-amber-400">{effectiveFormat} Decoded Output</span>
            <span className="font-mono text-slate-400">
              {BCN_FORMATS[effectiveFormat].bitsPerTexel} bpp · {BCN_FORMATS[effectiveFormat].compressionRatio}:1
            </span>
          </div>
          <div className="flex justify-center">
            <canvas
              ref={bcnCanvasRef}
              data-testid="inspector-canvas-bcn"
              className="w-full max-w-[256px] aspect-square rounded-lg border border-white/10"
            />
          </div>
        </div>

        <div className="rounded-xl border border-white/10 bg-[#131822] p-4">
          <div className="flex items-center justify-between text-xs mb-3">
            <span className="font-semibold text-sky-400">Error Heatmap (6× Amplified)</span>
            <span className="font-mono text-slate-400 tabular-nums">
              PSNR {currentItem.metrics.psnrDb.toFixed(2)} dB
            </span>
          </div>
          <div className="flex justify-center">
            <canvas
              ref={diffCanvasRef}
              data-testid="inspector-canvas-diff"
              className="w-full max-w-[256px] aspect-square rounded-lg border border-white/10"
            />
          </div>
        </div>
      </div>

      {/* Quantitative Comparison Table */}
      <div className="rounded-xl border border-white/10 bg-[#131822] overflow-hidden">
        <div className="px-5 py-3.5 border-b border-white/10 flex items-center justify-between">
          <h2 className="font-display text-base font-semibold text-slate-100">
            BCn Format Comparison Matrix (256×256 + Mipmaps)
          </h2>
          <span className="text-xs text-slate-400">
            Raw RGBA8 size: {formatBytes(Math.round(size * size * 4 * 1.333))}
          </span>
        </div>
        <div className="overflow-x-auto">
          <table className="w-full text-left text-xs">
            <thead className="border-b border-white/10 bg-[#0F131C] text-slate-400">
              <tr>
                <th className="py-3 px-5 font-medium">Format</th>
                <th className="py-3 px-4 font-medium">DXGI Code</th>
                <th className="py-3 px-4 font-medium text-right">Bits/Texel</th>
                <th className="py-3 px-4 font-medium text-right">DDS Size</th>
                <th className="py-3 px-4 font-medium text-right">PSNR</th>
                <th className="py-3 px-4 font-medium text-right">SSIM</th>
                <th className="py-3 px-5 font-medium">Typical Game Usage</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-white/5">
              {analysis.results.map((item) => {
                const meta = BCN_FORMATS[item.format];
                const isSelected = item.format === effectiveFormat;
                return (
                  <tr
                    key={item.format}
                    onClick={() => onChangeFormat(item.format)}
                    className={`cursor-pointer transition-colors ${
                      isSelected ? 'bg-amber-500/10' : 'hover:bg-white/[0.03]'
                    }`}
                  >
                    <td className="py-3 px-5 font-mono font-semibold text-slate-100">{meta.shortName}</td>
                    <td className="py-3 px-4 font-mono text-slate-400">{meta.dxgiFormatName}</td>
                    <td className="py-3 px-4 font-mono text-right text-slate-200 tabular-nums">
                      {meta.bitsPerTexel} bpp
                    </td>
                    <td className="py-3 px-4 font-mono text-right text-slate-200 tabular-nums">
                      {formatBytes(item.encoded.totalCompressedBytes + 148)}
                    </td>
                    <td className="py-3 px-4 font-mono text-right text-amber-400 tabular-nums">
                      {item.metrics.psnrDb.toFixed(2)} dB
                    </td>
                    <td className="py-3 px-4 font-mono text-right text-emerald-400 tabular-nums">
                      {item.metrics.ssimPercent.toFixed(2)}%
                    </td>
                    <td className="py-3 px-5 text-slate-400">{meta.targetUsage}</td>
                  </tr>
                );
              })}
            </tbody>
          </table>
        </div>
      </div>
    </div>
  );
};
