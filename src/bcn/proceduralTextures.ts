import { TexturePresetId } from './types';

export interface ProceduralTextureSet {
  preset: TexturePresetId;
  label: string;
  description: string;
  width: number;
  height: number;
  albedoRgba: Uint8Array;
  normalRgba: Uint8Array;
  roughnessRgba: Uint8Array;
}

export const TEXTURE_PRESET_META: Record<
  TexturePresetId,
  { label: string; shortLabel: string; description: string }
> = {
  stone_masonry: {
    label: 'Temple Masonry & Moss (PBR)',
    shortLabel: 'Stone Masonry',
    description: 'Carved dungeon stone blocks with mortar joints, surface moss, and tangent normal map.',
  },
  armored_alloy: {
    label: 'Armored Alloy Plating (Metal)',
    shortLabel: 'Alloy Plating',
    description: 'Brushed titanium panels with rivets, hazard stripes, seams, and sharp relief.',
  },
  foliage_alpha: {
    label: 'Foliage Cluster (Alpha Cutout)',
    shortLabel: 'Foliage Alpha',
    description: 'Leaf cluster with smooth/sharp alpha edges to compare BC1 1-bit vs BC3/BC7 alpha.',
  },
  runic_emissive: {
    label: 'Runic Gradient Slate (BC7 Stress)',
    shortLabel: 'Runic Gradient',
    description: 'Smooth diagonal light gradients and glowing runes that expose BC1 banding vs BC7.',
  },
};

function hash2d(x: number, y: number, seed: number): number {
  let n = Math.imul(x, 374761393) + Math.imul(y, 668265263) + Math.imul(seed, 1442695041);
  n = (n ^ (n >>> 13)) * 1274126177;
  return ((n ^ (n >>> 16)) >>> 0) / 4294967295;
}

function valueNoise(x: number, y: number, seed: number): number {
  const xi = Math.floor(x);
  const yi = Math.floor(y);
  const xf = x - xi;
  const yf = y - yi;
  const u = xf * xf * (3 - 2 * xf);
  const v = yf * yf * (3 - 2 * yf);
  const n00 = hash2d(xi, yi, seed);
  const n10 = hash2d(xi + 1, yi, seed);
  const n01 = hash2d(xi, yi + 1, seed);
  const n11 = hash2d(xi + 1, yi + 1, seed);
  return (n00 * (1 - u) + n10 * u) * (1 - v) + (n01 * (1 - u) + n11 * u) * v;
}

function fbm(x: number, y: number, seed: number, octaves = 4): number {
  let sum = 0;
  let amp = 0.5;
  let freq = 1;
  let norm = 0;
  for (let o = 0; o < octaves; o++) {
    sum += amp * valueNoise(x * freq, y * freq, seed + o * 17);
    norm += amp;
    amp *= 0.5;
    freq *= 2.02;
  }
  return sum / norm;
}

function clampByte(v: number): number {
  return v < 0 ? 0 : v > 255 ? 255 : Math.round(v);
}

function heightFieldToNormalRgba(heightField: Float32Array, width: number, height: number, strength: number): Uint8Array {
  const normalRgba = new Uint8Array(width * height * 4);
  for (let y = 0; y < height; y++) {
    const ym = (y - 1 + height) % height;
    const yp = (y + 1) % height;
    for (let x = 0; x < width; x++) {
      const xm = (x - 1 + width) % width;
      const xp = (x + 1) % width;
      const dx = (heightField[y * width + xp] - heightField[y * width + xm]) * strength;
      const dy = (heightField[yp * width + x] - heightField[ym * width + x]) * strength;
      let nx = -dx;
      let ny = -dy;
      let nz = 1.0;
      const invLen = 1 / Math.sqrt(nx * nx + ny * ny + nz * nz);
      nx *= invLen;
      ny *= invLen;
      nz *= invLen;
      const o = (y * width + x) * 4;
      normalRgba[o] = clampByte((nx * 0.5 + 0.5) * 255);
      normalRgba[o + 1] = clampByte((ny * 0.5 + 0.5) * 255);
      normalRgba[o + 2] = clampByte((nz * 0.5 + 0.5) * 255);
      normalRgba[o + 3] = 255;
    }
  }
  return normalRgba;
}

export function generateProceduralTextureSet(
  preset: TexturePresetId,
  size = 256
): ProceduralTextureSet {
  const width = size;
  const height = size;
  const albedoRgba = new Uint8Array(width * height * 4);
  const roughnessRgba = new Uint8Array(width * height * 4);
  const heightField = new Float32Array(width * height);

  for (let y = 0; y < height; y++) {
    const v = y / height;
    for (let x = 0; x < width; x++) {
      const u = x / width;
      const idx = y * width + x;
      const o = idx * 4;

      if (preset === 'stone_masonry') {
        const rows = 4;
        const cols = 2;
        const row = Math.floor(v * rows);
        const offsetU = (row % 2) * 0.5;
        const bu = ((u * cols + offsetU) % 1 + 1) % 1;
        const bv = (v * rows) % 1;

        const mortarX = Math.min(bu, 1 - bu);
        const mortarY = Math.min(bv, 1 - bv);
        const mortarDist = Math.min(mortarX * 2, mortarY);
        const isMortar = mortarDist < 0.065;

        const brickSeed = row * 13 + Math.floor((u * cols + offsetU) % cols) * 7;
        const grain = fbm(u * 14, v * 14, 11 + brickSeed, 4);
        const micro = fbm(u * 42, v * 42, 91, 3);
        const mossMask = Math.max(0, fbm(u * 6, v * 6, 303, 3) - 0.52) * 2.4;

        let h = isMortar ? 0.18 + micro * 0.1 : 0.65 + grain * 0.25 + micro * 0.08;
        if (!isMortar && mortarDist < 0.12) {
          h *= 0.65 + (mortarDist - 0.065) * 5.0;
        }
        heightField[idx] = h;

        const toneShift = (hash2d(row, brickSeed, 5) - 0.5) * 26;
        let r = isMortar ? 74 + micro * 20 : 126 + grain * 42 + toneShift;
        let g = isMortar ? 70 + micro * 18 : 118 + grain * 38 + toneShift * 0.9;
        let b = isMortar ? 64 + micro * 16 : 104 + grain * 32 + toneShift * 0.7;

        if (mossMask > 0) {
          const m = Math.min(0.85, mossMask);
          r = r * (1 - m) + (48 + micro * 25) * m;
          g = g * (1 - m) + (96 + micro * 35) * m;
          b = b * (1 - m) + (42 + micro * 18) * m;
        }

        albedoRgba[o] = clampByte(r);
        albedoRgba[o + 1] = clampByte(g);
        albedoRgba[o + 2] = clampByte(b);
        albedoRgba[o + 3] = 255;

        const rough = isMortar ? 235 : clampByte(165 + (1 - grain) * 65 - mossMask * 25);
        roughnessRgba[o] = rough;
        roughnessRgba[o + 1] = rough;
        roughnessRgba[o + 2] = rough;
        roughnessRgba[o + 3] = 255;
      } else if (preset === 'armored_alloy') {
        const pu = (u * 2) % 1;
        const pv = (v * 2) % 1;
        const seam = Math.min(Math.min(pu, 1 - pu), Math.min(pv, 1 - pv)) < 0.03;

        // Corner rivets
        const rx = Math.min(Math.abs(pu - 0.1), Math.abs(pu - 0.9));
        const ry = Math.min(Math.abs(pv - 0.1), Math.abs(pv - 0.9));
        const rivetDist = Math.sqrt(rx * rx + ry * ry);
        const isRivet = rivetDist < 0.042;

        // Hazard stripe band at bottom of panel
        const isHazardBand = pv > 0.82 && pv < 0.92 && pu > 0.12 && pu < 0.88;
        const stripe = ((u * 16 + v * 16) % 1) < 0.5;

        const brushed = valueNoise(u * 90, v * 10, 44) * 0.6 + valueNoise(u * 180, v * 18, 77) * 0.4;
        const wear = fbm(u * 10, v * 10, 211, 3);

        let h = 0.6 + brushed * 0.08;
        if (seam) h = 0.12;
        else if (isRivet) h = 0.95 - (rivetDist / 0.042) * 0.3;
        heightField[idx] = h;

        let r = 104 + brushed * 34 - wear * 18;
        let g = 116 + brushed * 36 - wear * 16;
        let b = 132 + brushed * 38 - wear * 14;

        if (seam) {
          r = 34; g = 38; b = 46;
        } else if (isRivet) {
          r = 168 + brushed * 25; g = 176 + brushed * 25; b = 186 + brushed * 25;
        } else if (isHazardBand) {
          if (stripe) {
            r = 224; g = 158; b = 28;
          } else {
            r = 32; g = 36; b = 42;
          }
        }

        albedoRgba[o] = clampByte(r);
        albedoRgba[o + 1] = clampByte(g);
        albedoRgba[o + 2] = clampByte(b);
        albedoRgba[o + 3] = 255;

        const rough = seam ? 225 : isRivet ? 70 : isHazardBand ? 140 : clampByte(82 + wear * 95);
        roughnessRgba[o] = rough;
        roughnessRgba[o + 1] = rough;
        roughnessRgba[o + 2] = rough;
        roughnessRgba[o + 3] = 255;
      } else if (preset === 'foliage_alpha') {
        // Stylized dense leaf cluster with smooth/crisp alpha boundary
        const cx = u - 0.5;
        const cy = v - 0.5;
        const angle = Math.atan2(cy, cx);
        const rad = Math.sqrt(cx * cx + cy * cy);
        const lobe = 0.24 + 0.12 * Math.cos(angle * 6) + 0.04 * Math.sin(angle * 12);
        const noise = fbm(u * 12, v * 12, 505, 4);
        const vein = Math.exp(-Math.abs(Math.sin(angle * 6)) * 18) * (1 - rad * 1.5);

        const dist = rad - (lobe + (noise - 0.5) * 0.07);
        const alphaFloat = Math.max(0, Math.min(1, 1 - dist * 28));
        const alpha = clampByte(alphaFloat * 255);

        heightField[idx] = alphaFloat * (0.5 + vein * 0.35 + noise * 0.15);

        const r = 44 + noise * 48 + vein * 36;
        const g = 112 + noise * 78 + vein * 42;
        const b = 42 + noise * 28;

        albedoRgba[o] = clampByte(r);
        albedoRgba[o + 1] = clampByte(g);
        albedoRgba[o + 2] = clampByte(b);
        albedoRgba[o + 3] = alpha;

        const rough = clampByte(115 + noise * 70);
        roughnessRgba[o] = rough;
        roughnessRgba[o + 1] = rough;
        roughnessRgba[o + 2] = rough;
        roughnessRgba[o + 3] = 255;
      } else {
        // runic_emissive: Smooth diagonal gradient + crisp geometric rune ring (exposes BC1 color banding vs BC7)
        const cx = u - 0.5;
        const cy = v - 0.5;
        const rad = Math.sqrt(cx * cx + cy * cy);
        const angle = Math.atan2(cy, cx);

        const ringOuter = Math.exp(-Math.pow((rad - 0.34) * 32, 2));
        const ringInner = Math.exp(-Math.pow((rad - 0.19) * 36, 2));
        const spoke = Math.exp(-Math.pow(Math.sin(angle * 4) * 14, 2)) * (rad > 0.18 && rad < 0.36 ? 1 : 0);
        const runeGlow = Math.min(1, ringOuter + ringInner * 0.9 + spoke * 0.85);

        const slateNoise = fbm(u * 8, v * 8, 707, 4);
        const grad = u * 0.55 + v * 0.45;

        heightField[idx] = 0.55 + slateNoise * 0.2 - runeGlow * 0.3;

        // Smooth slate-to-indigo background gradient + warm amber/cyan rune glow
        const baseR = 24 + grad * 48 + slateNoise * 22;
        const baseG = 32 + grad * 54 + slateNoise * 22;
        const baseB = 46 + grad * 74 + slateNoise * 26;

        const r = baseR * (1 - runeGlow) + (245 * runeGlow);
        const g = baseG * (1 - runeGlow) + (168 * runeGlow);
        const b = baseB * (1 - runeGlow) + (52 * runeGlow);

        albedoRgba[o] = clampByte(r);
        albedoRgba[o + 1] = clampByte(g);
        albedoRgba[o + 2] = clampByte(b);
        albedoRgba[o + 3] = 255;

        const rough = clampByte(175 - runeGlow * 120 + slateNoise * 35);
        roughnessRgba[o] = rough;
        roughnessRgba[o + 1] = rough;
        roughnessRgba[o + 2] = rough;
        roughnessRgba[o + 3] = 255;
      }
    }
  }

  const strength = preset === 'armored_alloy' ? 4.2 : preset === 'stone_masonry' ? 5.0 : 3.0;
  const normalRgba = heightFieldToNormalRgba(heightField, width, height, strength);
  const meta = TEXTURE_PRESET_META[preset];

  return {
    preset,
    label: meta.label,
    description: meta.description,
    width,
    height,
    albedoRgba,
    normalRgba,
    roughnessRgba,
  };
}
