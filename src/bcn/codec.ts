import { BCN_FORMATS, BcnFormatId, ImageQualityMetrics } from './types';

const BC7_WEIGHTS4 = [0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64] as const;

export interface MipLevelData {
  width: number;
  height: number;
  data: Uint8Array;
}

export interface EncodedBcnTexture {
  format: BcnFormatId;
  width: number;
  height: number;
  mipLevels: MipLevelData[];
  totalCompressedBytes: number;
  encodeTimeMs: number;
}

function clampByte(v: number): number {
  return v < 0 ? 0 : v > 255 ? 255 : v | 0;
}

function packRgb565(r: number, g: number, b: number): number {
  const r5 = Math.round((clampByte(r) * 31) / 255) & 0x1f;
  const g6 = Math.round((clampByte(g) * 63) / 255) & 0x3f;
  const b5 = Math.round((clampByte(b) * 31) / 255) & 0x1f;
  return (r5 << 11) | (g6 << 5) | b5;
}

function unpackRgb565(c: number): [number, number, number] {
  const r5 = (c >> 11) & 0x1f;
  const g6 = (c >> 5) & 0x3f;
  const b5 = c & 0x1f;
  return [
    (r5 << 3) | (r5 >> 2),
    (g6 << 2) | (g6 >> 4),
    (b5 << 3) | (b5 >> 2),
  ];
}

function sampleBlockRgba(
  rgba: Uint8Array,
  width: number,
  height: number,
  bx: number,
  by: number,
  out: Uint8Array
): void {
  const baseX = bx * 4;
  const baseY = by * 4;
  for (let y = 0; y < 4; y++) {
    const sy = Math.min(baseY + y, height - 1);
    for (let x = 0; x < 4; x++) {
      const sx = Math.min(baseX + x, width - 1);
      const srcIdx = (sy * width + sx) * 4;
      const dstIdx = (y * 4 + x) * 4;
      out[dstIdx] = rgba[srcIdx];
      out[dstIdx + 1] = rgba[srcIdx + 1];
      out[dstIdx + 2] = rgba[srcIdx + 2];
      out[dstIdx + 3] = rgba[srcIdx + 3];
    }
  }
}

function encodeBc1Block(block: Uint8Array, out: Uint8Array, offset: number, allowPunchThroughAlpha: boolean): void {
  let hasAlphaZero = false;
  let minR = 255, minG = 255, minB = 255;
  let maxR = 0, maxG = 0, maxB = 0;

  for (let i = 0; i < 16; i++) {
    const o = i * 4;
    const a = block[o + 3];
    if (allowPunchThroughAlpha && a < 128) {
      hasAlphaZero = true;
      continue;
    }
    const r = block[o];
    const g = block[o + 1];
    const b = block[o + 2];
    if (r < minR) minR = r;
    if (g < minG) minG = g;
    if (b < minB) minB = b;
    if (r > maxR) maxR = r;
    if (g > maxG) maxG = g;
    if (b > maxB) maxB = b;
  }

  if (maxR < minR) {
    // All transparent texels
    out[offset] = 0;
    out[offset + 1] = 0;
    out[offset + 2] = 0;
    out[offset + 3] = 0;
    out[offset + 4] = 0xff;
    out[offset + 5] = 0xff;
    out[offset + 6] = 0xff;
    out[offset + 7] = 0xff;
    return;
  }

  // Inset bounding box slightly (~6%) for lower MSE on gradients
  const insetR = (maxR - minR) >> 4;
  const insetG = (maxG - minG) >> 4;
  const insetB = (maxB - minB) >> 4;
  minR = clampByte(minR + insetR);
  minG = clampByte(minG + insetG);
  minB = clampByte(minB + insetB);
  maxR = clampByte(maxR - insetR);
  maxG = clampByte(maxG - insetG);
  maxB = clampByte(maxB - insetB);

  // Determine principal axis endpoints via covariance-like diagonal check
  let c0 = packRgb565(maxR, maxG, maxB);
  let c1 = packRgb565(minR, minG, minB);

  // Check if diagonal with flipped G or B reduces error
  let bestErr = Infinity;
  const corners: Array<[number, number]> = [
    [packRgb565(maxR, maxG, maxB), packRgb565(minR, minG, minB)],
    [packRgb565(maxR, minG, maxB), packRgb565(minR, maxG, minB)],
    [packRgb565(maxR, maxG, minB), packRgb565(minR, minG, maxB)],
    [packRgb565(minR, maxG, maxB), packRgb565(maxR, minG, minB)],
  ];

  for (let k = 0; k < corners.length; k++) {
    const [a, b] = corners[k];
    const [r0, g0, b0] = unpackRgb565(a);
    const [r1, g1, b1] = unpackRgb565(b);
    let err = 0;
    for (let i = 0; i < 16; i++) {
      const o = i * 4;
      if (hasAlphaZero && block[o + 3] < 128) continue;
      const pr = block[o];
      const pg = block[o + 1];
      const pb = block[o + 2];
      // Distance to segment [0, 1]
      const dx = r1 - r0, dy = g1 - g0, dz = b1 - b0;
      const lenSq = dx * dx + dy * dy + dz * dz;
      const t = lenSq > 0 ? Math.max(0, Math.min(1, ((pr - r0) * dx + (pg - g0) * dy + (pb - b0) * dz) / lenSq)) : 0;
      const qr = r0 + dx * t;
      const qg = g0 + dy * t;
      const qb = b0 + dz * t;
      err += (pr - qr) * (pr - qr) + (pg - qg) * (pg - qg) + (pb - qb) * (pb - qb);
    }
    if (err < bestErr) {
      bestErr = err;
      c0 = a;
      c1 = b;
    }
  }

  if (hasAlphaZero) {
    if (c0 > c1) {
      const tmp = c0;
      c0 = c1;
      c1 = tmp;
    }
  } else {
    if (c0 < c1) {
      const tmp = c0;
      c0 = c1;
      c1 = tmp;
    } else if (c0 === c1) {
      // Ensure opaque mode c0 > c1 if possible, otherwise keep indices 0
      if (c0 < 0xffff) c0 = c0 + 1;
      else c1 = c1 - 1;
    }
  }

  const [r0, g0, b0] = unpackRgb565(c0);
  const [r1, g1, b1] = unpackRgb565(c1);

  const palR = new Int32Array(4);
  const palG = new Int32Array(4);
  const palB = new Int32Array(4);

  palR[0] = r0; palG[0] = g0; palB[0] = b0;
  palR[1] = r1; palG[1] = g1; palB[1] = b1;

  if (c0 > c1) {
    palR[2] = Math.round((2 * r0 + r1) / 3);
    palG[2] = Math.round((2 * g0 + g1) / 3);
    palB[2] = Math.round((2 * b0 + b1) / 3);
    palR[3] = Math.round((r0 + 2 * r1) / 3);
    palG[3] = Math.round((g0 + 2 * g1) / 3);
    palB[3] = Math.round((b0 + 2 * b1) / 3);
  } else {
    palR[2] = (r0 + r1) >> 1;
    palG[2] = (g0 + g1) >> 1;
    palB[2] = (b0 + b1) >> 1;
    palR[3] = 0; palG[3] = 0; palB[3] = 0;
  }

  const maxPaletteCount = c0 > c1 ? 4 : 3;
  let indices = 0;
  for (let i = 0; i < 16; i++) {
    const o = i * 4;
    if (hasAlphaZero && block[o + 3] < 128) {
      indices |= 3 << (i * 2);
      continue;
    }
    const pr = block[o];
    const pg = block[o + 1];
    const pb = block[o + 2];
    let bestIdx = 0;
    let bestDist = Infinity;
    for (let p = 0; p < maxPaletteCount; p++) {
      const dr = pr - palR[p];
      const dg = pg - palG[p];
      const db = pb - palB[p];
      const dist = dr * dr + dg * dg + db * db;
      if (dist < bestDist) {
        bestDist = dist;
        bestIdx = p;
      }
    }
    indices |= (bestIdx & 3) << (i * 2);
  }

  out[offset] = c0 & 0xff;
  out[offset + 1] = (c0 >> 8) & 0xff;
  out[offset + 2] = c1 & 0xff;
  out[offset + 3] = (c1 >> 8) & 0xff;
  out[offset + 4] = indices & 0xff;
  out[offset + 5] = (indices >>> 8) & 0xff;
  out[offset + 6] = (indices >>> 16) & 0xff;
  out[offset + 7] = (indices >>> 24) & 0xff;
}

function encodeBc4ChannelBlock(
  block: Uint8Array,
  channelOffset: number,
  out: Uint8Array,
  offset: number
): void {
  let minV = 255;
  let maxV = 0;
  for (let i = 0; i < 16; i++) {
    const v = block[i * 4 + channelOffset];
    if (v < minV) minV = v;
    if (v > maxV) maxV = v;
  }

  if (maxV === minV) {
    out[offset] = maxV;
    out[offset + 1] = minV;
    out[offset + 2] = 0;
    out[offset + 3] = 0;
    out[offset + 4] = 0;
    out[offset + 5] = 0;
    out[offset + 6] = 0;
    out[offset + 7] = 0;
    return;
  }

  const a0 = maxV;
  const a1 = minV;
  const palette = new Uint8Array(8);
  palette[0] = a0;
  palette[1] = a1;
  for (let k = 1; k <= 6; k++) {
    palette[k + 1] = Math.round(((7 - k) * a0 + k * a1) / 7);
  }

  out[offset] = a0;
  out[offset + 1] = a1;

  // Pack 16 x 3-bit indices = 48 bits into 6 bytes (LSB first)
  let bitBuf = 0;
  let bitCount = 0;
  let bytePos = offset + 2;

  for (let i = 0; i < 16; i++) {
    const v = block[i * 4 + channelOffset];
    let bestIdx = 0;
    let bestDiff = 256;
    for (let p = 0; p < 8; p++) {
      const d = Math.abs(v - palette[p]);
      if (d < bestDiff) {
        bestDiff = d;
        bestIdx = p;
      }
    }
    bitBuf |= bestIdx << bitCount;
    bitCount += 3;
    while (bitCount >= 8) {
      out[bytePos++] = bitBuf & 0xff;
      bitBuf >>>= 8;
      bitCount -= 8;
    }
  }
}

function encodeBc7Mode6Block(block: Uint8Array, out: Uint8Array, offset: number): void {
  // Compute mean and dominant axis across RGBA
  let meanR = 0, meanG = 0, meanB = 0, meanA = 0;
  let minR = 255, minG = 255, minB = 255, minA = 255;
  let maxR = 0, maxG = 0, maxB = 0, maxA = 0;

  for (let i = 0; i < 16; i++) {
    const o = i * 4;
    const r = block[o], g = block[o + 1], b = block[o + 2], a = block[o + 3];
    meanR += r; meanG += g; meanB += b; meanA += a;
    if (r < minR) minR = r; if (r > maxR) maxR = r;
    if (g < minG) minG = g; if (g > maxG) maxG = g;
    if (b < minB) minB = b; if (b > maxB) maxB = b;
    if (a < minA) minA = a; if (a > maxA) maxA = a;
  }
  meanR /= 16; meanG /= 16; meanB /= 16; meanA /= 16;

  // Dominant direction via covariance sign relative to max-spread channel
  const spanR = maxR - minR;
  const spanG = maxG - minG;
  const spanB = maxB - minB;
  const spanA = maxA - minA;
  let refIdx = 0;
  let bestSpan = spanR;
  if (spanG > bestSpan) { bestSpan = spanG; refIdx = 1; }
  if (spanB > bestSpan) { bestSpan = spanB; refIdx = 2; }
  if (spanA > bestSpan) { refIdx = 3; }

  const means = [meanR, meanG, meanB, meanA];
  let covR = 0, covG = 0, covB = 0, covA = 0;
  for (let i = 0; i < 16; i++) {
    const o = i * 4;
    const dRef = block[o + refIdx] - means[refIdx];
    covR += (block[o] - meanR) * dRef;
    covG += (block[o + 1] - meanG) * dRef;
    covB += (block[o + 2] - meanB) * dRef;
    covA += (block[o + 3] - meanA) * dRef;
  }

  let e0R = covR >= 0 ? minR : maxR;
  let e1R = covR >= 0 ? maxR : minR;
  let e0G = covG >= 0 ? minG : maxG;
  let e1G = covG >= 0 ? maxG : minG;
  let e0B = covB >= 0 ? minB : maxB;
  let e1B = covB >= 0 ? maxB : minB;
  let e0A = covA >= 0 ? minA : maxA;
  let e1A = covA >= 0 ? maxA : minA;

  // Quantize to 7-bit + 1 shared p-bit per endpoint (choose p-bit minimizing rounding error)
  const quant7p = (val: number, pbit: number): number => {
    const v7 = clampByte(Math.round((val - pbit) / 2)) >> 0;
    return Math.min(127, Math.max(0, v7));
  };

  let bestP0 = 0;
  let bestP0Err = Infinity;
  for (let p = 0; p <= 1; p++) {
    const qR = (quant7p(e0R, p) << 1) | p;
    const qG = (quant7p(e0G, p) << 1) | p;
    const qB = (quant7p(e0B, p) << 1) | p;
    const qA = (quant7p(e0A, p) << 1) | p;
    const err = (qR - e0R) ** 2 + (qG - e0G) ** 2 + (qB - e0B) ** 2 + (qA - e0A) ** 2;
    if (err < bestP0Err) {
      bestP0Err = err;
      bestP0 = p;
    }
  }

  let bestP1 = 0;
  let bestP1Err = Infinity;
  for (let p = 0; p <= 1; p++) {
    const qR = (quant7p(e1R, p) << 1) | p;
    const qG = (quant7p(e1G, p) << 1) | p;
    const qB = (quant7p(e1B, p) << 1) | p;
    const qA = (quant7p(e1A, p) << 1) | p;
    const err = (qR - e1R) ** 2 + (qG - e1G) ** 2 + (qB - e1B) ** 2 + (qA - e1A) ** 2;
    if (err < bestP1Err) {
      bestP1Err = err;
      bestP1 = p;
    }
  }

  let r0_7 = quant7p(e0R, bestP0);
  let g0_7 = quant7p(e0G, bestP0);
  let b0_7 = quant7p(e0B, bestP0);
  let a0_7 = quant7p(e0A, bestP0);

  let r1_7 = quant7p(e1R, bestP1);
  let g1_7 = quant7p(e1G, bestP1);
  let b1_7 = quant7p(e1B, bestP1);
  let a1_7 = quant7p(e1A, bestP1);

  let ep0R = (r0_7 << 1) | bestP0;
  let ep0G = (g0_7 << 1) | bestP0;
  let ep0B = (b0_7 << 1) | bestP0;
  let ep0A = (a0_7 << 1) | bestP0;

  let ep1R = (r1_7 << 1) | bestP1;
  let ep1G = (g1_7 << 1) | bestP1;
  let ep1B = (b1_7 << 1) | bestP1;
  let ep1A = (a1_7 << 1) | bestP1;

  const indices = new Uint8Array(16);
  for (let i = 0; i < 16; i++) {
    const o = i * 4;
    const pr = block[o], pg = block[o + 1], pb = block[o + 2], pa = block[o + 3];
    let bestIdx = 0;
    let bestDist = Infinity;
    for (let wIdx = 0; wIdx < 16; wIdx++) {
      const w = BC7_WEIGHTS4[wIdx];
      const iw = 64 - w;
      const ir = (iw * ep0R + w * ep1R + 32) >> 6;
      const ig = (iw * ep0G + w * ep1G + 32) >> 6;
      const ib = (iw * ep0B + w * ep1B + 32) >> 6;
      const ia = (iw * ep0A + w * ep1A + 32) >> 6;
      const dist = (pr - ir) ** 2 + (pg - ig) ** 2 + (pb - ib) ** 2 + (pa - ia) ** 2;
      if (dist < bestDist) {
        bestDist = dist;
        bestIdx = wIdx;
      }
    }
    indices[i] = bestIdx;
  }

  // Enforce anchor index 0 MSB == 0
  if (indices[0] >= 8) {
    let t = r0_7; r0_7 = r1_7; r1_7 = t;
    t = g0_7; g0_7 = g1_7; g1_7 = t;
    t = b0_7; b0_7 = b1_7; b1_7 = t;
    t = a0_7; a0_7 = a1_7; a1_7 = t;
    t = bestP0; bestP0 = bestP1; bestP1 = t;
    for (let i = 0; i < 16; i++) {
      indices[i] = 15 - indices[i];
    }
  }

  // Write 128-bit BC7 Mode 6 block LSB-first
  for (let b = 0; b < 16; b++) out[offset + b] = 0;
  let bitPos = 0;
  const writeBits = (val: number, count: number) => {
    for (let i = 0; i < count; i++) {
      if ((val >> i) & 1) {
        const byteIdx = offset + (bitPos >> 3);
        out[byteIdx] |= 1 << (bitPos & 7);
      }
      bitPos++;
    }
  };

  writeBits(0b1000000, 7); // Mode 6
  writeBits(r0_7, 7);
  writeBits(r1_7, 7);
  writeBits(g0_7, 7);
  writeBits(g1_7, 7);
  writeBits(b0_7, 7);
  writeBits(b1_7, 7);
  writeBits(a0_7, 7);
  writeBits(a1_7, 7);
  writeBits(bestP0, 1);
  writeBits(bestP1, 1);
  writeBits(indices[0], 3);
  for (let i = 1; i < 16; i++) {
    writeBits(indices[i], 4);
  }
}

export function encodeBcnLevel(
  format: BcnFormatId,
  rgba: Uint8Array,
  width: number,
  height: number
): Uint8Array {
  if (format === 'RAW_RGBA8') {
    return new Uint8Array(rgba);
  }

  const blocksX = Math.max(1, Math.ceil(width / 4));
  const blocksY = Math.max(1, Math.ceil(height / 4));
  const bytesPerBlock = BCN_FORMATS[format].bytesPerBlock;
  const out = new Uint8Array(blocksX * blocksY * bytesPerBlock);
  const blockBuf = new Uint8Array(64);

  let writeOffset = 0;
  for (let by = 0; by < blocksY; by++) {
    for (let bx = 0; bx < blocksX; bx++) {
      sampleBlockRgba(rgba, width, height, bx, by, blockBuf);
      if (format === 'BC1') {
        encodeBc1Block(blockBuf, out, writeOffset, true);
      } else if (format === 'BC3') {
        encodeBc4ChannelBlock(blockBuf, 3, out, writeOffset);
        encodeBc1Block(blockBuf, out, writeOffset + 8, false);
      } else if (format === 'BC4') {
        encodeBc4ChannelBlock(blockBuf, 0, out, writeOffset);
      } else if (format === 'BC5') {
        encodeBc4ChannelBlock(blockBuf, 0, out, writeOffset);
        encodeBc4ChannelBlock(blockBuf, 1, out, writeOffset + 8);
      } else if (format === 'BC7') {
        encodeBc7Mode6Block(blockBuf, out, writeOffset);
      }
      writeOffset += bytesPerBlock;
    }
  }

  return out;
}

export function generateMipmapsRGBA(
  baseRgba: Uint8Array,
  width: number,
  height: number,
  minSize = 1
): MipLevelData[] {
  const levels: MipLevelData[] = [{ width, height, data: new Uint8Array(baseRgba) }];
  let curW = width;
  let curH = height;
  let curData = baseRgba;

  while (curW > minSize || curH > minSize) {
    const nextW = Math.max(1, curW >> 1);
    const nextH = Math.max(1, curH >> 1);
    const nextData = new Uint8Array(nextW * nextH * 4);

    for (let y = 0; y < nextH; y++) {
      const sy0 = Math.min(y * 2, curH - 1);
      const sy1 = Math.min(y * 2 + 1, curH - 1);
      for (let x = 0; x < nextW; x++) {
        const sx0 = Math.min(x * 2, curW - 1);
        const sx1 = Math.min(x * 2 + 1, curW - 1);
        const i00 = (sy0 * curW + sx0) * 4;
        const i10 = (sy0 * curW + sx1) * 4;
        const i01 = (sy1 * curW + sx0) * 4;
        const i11 = (sy1 * curW + sx1) * 4;
        const dst = (y * nextW + x) * 4;
        nextData[dst] = (curData[i00] + curData[i10] + curData[i01] + curData[i11] + 2) >> 2;
        nextData[dst + 1] = (curData[i00 + 1] + curData[i10 + 1] + curData[i01 + 1] + curData[i11 + 1] + 2) >> 2;
        nextData[dst + 2] = (curData[i00 + 2] + curData[i10 + 2] + curData[i01 + 2] + curData[i11 + 2] + 2) >> 2;
        nextData[dst + 3] = (curData[i00 + 3] + curData[i10 + 3] + curData[i01 + 3] + curData[i11 + 3] + 2) >> 2;
      }
    }

    levels.push({ width: nextW, height: nextH, data: nextData });
    curW = nextW;
    curH = nextH;
    curData = nextData;
  }

  return levels;
}

export function encodeBcnTextureWithMipmaps(
  format: BcnFormatId,
  rgba: Uint8Array,
  width: number,
  height: number,
  includeMipmaps = true
): EncodedBcnTexture {
  const start = performance.now();
  const rgbaMips = includeMipmaps
    ? generateMipmapsRGBA(rgba, width, height, 1)
    : [{ width, height, data: rgba }];

  let totalCompressedBytes = 0;
  const mipLevels: MipLevelData[] = rgbaMips.map((mip) => {
    const encoded = encodeBcnLevel(format, mip.data, mip.width, mip.height);
    totalCompressedBytes += encoded.byteLength;
    return { width: mip.width, height: mip.height, data: encoded };
  });

  return {
    format,
    width,
    height,
    mipLevels,
    totalCompressedBytes,
    encodeTimeMs: performance.now() - start,
  };
}

function decodeBc1BlockToRgba(
  src: Uint8Array,
  srcOffset: number,
  dst: Uint8Array,
  width: number,
  height: number,
  bx: number,
  by: number,
  forceOpaque: boolean
): void {
  const c0 = src[srcOffset] | (src[srcOffset + 1] << 8);
  const c1 = src[srcOffset + 2] | (src[srcOffset + 3] << 8);
  const indices =
    src[srcOffset + 4] |
    (src[srcOffset + 5] << 8) |
    (src[srcOffset + 6] << 16) |
    (src[srcOffset + 7] << 24);

  const [r0, g0, b0] = unpackRgb565(c0);
  const [r1, g1, b1] = unpackRgb565(c1);

  const palR = [r0, r1, 0, 0];
  const palG = [g0, g1, 0, 0];
  const palB = [b0, b1, 0, 0];
  const palA = [255, 255, 255, 255];

  if (c0 > c1 || forceOpaque) {
    palR[2] = Math.round((2 * r0 + r1) / 3);
    palG[2] = Math.round((2 * g0 + g1) / 3);
    palB[2] = Math.round((2 * b0 + b1) / 3);
    palR[3] = Math.round((r0 + 2 * r1) / 3);
    palG[3] = Math.round((g0 + 2 * g1) / 3);
    palB[3] = Math.round((b0 + 2 * b1) / 3);
  } else {
    palR[2] = (r0 + r1) >> 1;
    palG[2] = (g0 + g1) >> 1;
    palB[2] = (b0 + b1) >> 1;
    palR[3] = 0; palG[3] = 0; palB[3] = 0; palA[3] = 0;
  }

  for (let y = 0; y < 4; y++) {
    const py = by * 4 + y;
    if (py >= height) continue;
    for (let x = 0; x < 4; x++) {
      const px = bx * 4 + x;
      if (px >= width) continue;
      const idx = (indices >>> ((y * 4 + x) * 2)) & 3;
      const o = (py * width + px) * 4;
      dst[o] = palR[idx];
      dst[o + 1] = palG[idx];
      dst[o + 2] = palB[idx];
      dst[o + 3] = palA[idx];
    }
  }
}

function decodeBc4BlockValues(src: Uint8Array, srcOffset: number, out16: Uint8Array): void {
  const a0 = src[srcOffset];
  const a1 = src[srcOffset + 1];
  const palette = new Uint8Array(8);
  palette[0] = a0;
  palette[1] = a1;

  if (a0 > a1) {
    for (let k = 1; k <= 6; k++) {
      palette[k + 1] = Math.round(((7 - k) * a0 + k * a1) / 7);
    }
  } else {
    for (let k = 1; k <= 4; k++) {
      palette[k + 1] = Math.round(((5 - k) * a0 + k * a1) / 5);
    }
    palette[6] = 0;
    palette[7] = 255;
  }

  let bitBuf = 0;
  let bitCount = 0;
  let bytePos = srcOffset + 2;
  for (let i = 0; i < 16; i++) {
    while (bitCount < 3) {
      bitBuf |= src[bytePos++] << bitCount;
      bitCount += 8;
    }
    out16[i] = palette[bitBuf & 7];
    bitBuf >>>= 3;
    bitCount -= 3;
  }
}

function decodeBc7Mode6BlockToRgba(
  src: Uint8Array,
  srcOffset: number,
  dst: Uint8Array,
  width: number,
  height: number,
  bx: number,
  by: number
): void {
  let bitPos = 0;
  const readBits = (count: number): number => {
    let val = 0;
    for (let i = 0; i < count; i++) {
      const byteIdx = srcOffset + (bitPos >> 3);
      const bit = (src[byteIdx] >> (bitPos & 7)) & 1;
      val |= bit << i;
      bitPos++;
    }
    return val;
  };

  const mode = readBits(7);
  if (mode !== 0b1000000) {
    // Fallback neutral gray if unknown mode encountered
    for (let y = 0; y < 4; y++) {
      const py = by * 4 + y;
      if (py >= height) continue;
      for (let x = 0; x < 4; x++) {
        const px = bx * 4 + x;
        if (px >= width) continue;
        const o = (py * width + px) * 4;
        dst[o] = 128; dst[o + 1] = 128; dst[o + 2] = 128; dst[o + 3] = 255;
      }
    }
    return;
  }

  const r0_7 = readBits(7);
  const r1_7 = readBits(7);
  const g0_7 = readBits(7);
  const g1_7 = readBits(7);
  const b0_7 = readBits(7);
  const b1_7 = readBits(7);
  const a0_7 = readBits(7);
  const a1_7 = readBits(7);
  const p0 = readBits(1);
  const p1 = readBits(1);

  const ep0R = (r0_7 << 1) | p0;
  const ep0G = (g0_7 << 1) | p0;
  const ep0B = (b0_7 << 1) | p0;
  const ep0A = (a0_7 << 1) | p0;
  const ep1R = (r1_7 << 1) | p1;
  const ep1G = (g1_7 << 1) | p1;
  const ep1B = (b1_7 << 1) | p1;
  const ep1A = (a1_7 << 1) | p1;

  for (let i = 0; i < 16; i++) {
    const idx = i === 0 ? readBits(3) : readBits(4);
    const w = BC7_WEIGHTS4[idx];
    const iw = 64 - w;
    const x = i & 3;
    const y = i >> 2;
    const px = bx * 4 + x;
    const py = by * 4 + y;
    if (px >= width || py >= height) continue;
    const o = (py * width + px) * 4;
    dst[o] = (iw * ep0R + w * ep1R + 32) >> 6;
    dst[o + 1] = (iw * ep0G + w * ep1G + 32) >> 6;
    dst[o + 2] = (iw * ep0B + w * ep1B + 32) >> 6;
    dst[o + 3] = (iw * ep0A + w * ep1A + 32) >> 6;
  }
}

export function decodeBcnToRgba(
  format: BcnFormatId,
  compressed: Uint8Array,
  width: number,
  height: number
): Uint8Array {
  if (format === 'RAW_RGBA8') {
    return new Uint8Array(compressed);
  }

  const out = new Uint8Array(width * height * 4);
  const blocksX = Math.max(1, Math.ceil(width / 4));
  const blocksY = Math.max(1, Math.ceil(height / 4));
  const bytesPerBlock = BCN_FORMATS[format].bytesPerBlock;
  const chanA = new Uint8Array(16);
  const chanB = new Uint8Array(16);

  let readOffset = 0;
  for (let by = 0; by < blocksY; by++) {
    for (let bx = 0; bx < blocksX; bx++) {
      if (format === 'BC1') {
        decodeBc1BlockToRgba(compressed, readOffset, out, width, height, bx, by, false);
      } else if (format === 'BC3') {
        decodeBc4BlockValues(compressed, readOffset, chanA);
        decodeBc1BlockToRgba(compressed, readOffset + 8, out, width, height, bx, by, true);
        for (let y = 0; y < 4; y++) {
          const py = by * 4 + y;
          if (py >= height) continue;
          for (let x = 0; x < 4; x++) {
            const px = bx * 4 + x;
            if (px >= width) continue;
            out[(py * width + px) * 4 + 3] = chanA[y * 4 + x];
          }
        }
      } else if (format === 'BC4') {
        decodeBc4BlockValues(compressed, readOffset, chanA);
        for (let y = 0; y < 4; y++) {
          const py = by * 4 + y;
          if (py >= height) continue;
          for (let x = 0; x < 4; x++) {
            const px = bx * 4 + x;
            if (px >= width) continue;
            const v = chanA[y * 4 + x];
            const o = (py * width + px) * 4;
            out[o] = v; out[o + 1] = v; out[o + 2] = v; out[o + 3] = 255;
          }
        }
      } else if (format === 'BC5') {
        decodeBc4BlockValues(compressed, readOffset, chanA);
        decodeBc4BlockValues(compressed, readOffset + 8, chanB);
        for (let y = 0; y < 4; y++) {
          const py = by * 4 + y;
          if (py >= height) continue;
          for (let x = 0; x < 4; x++) {
            const px = bx * 4 + x;
            if (px >= width) continue;
            const r = chanA[y * 4 + x];
            const g = chanB[y * 4 + x];
            const nx = (r / 127.5) - 1;
            const ny = (g / 127.5) - 1;
            const nz = Math.sqrt(Math.max(0, 1 - nx * nx - ny * ny));
            const b = Math.round((nz * 0.5 + 0.5) * 255);
            const o = (py * width + px) * 4;
            out[o] = r; out[o + 1] = g; out[o + 2] = b; out[o + 3] = 255;
          }
        }
      } else if (format === 'BC7') {
        decodeBc7Mode6BlockToRgba(compressed, readOffset, out, width, height, bx, by);
      }
      readOffset += bytesPerBlock;
    }
  }

  return out;
}

export function computeImageMetrics(origRgba: Uint8Array, decodedRgba: Uint8Array): ImageQualityMetrics {
  const len = Math.min(origRgba.length, decodedRgba.length);
  if (len === 0) {
    return { mse: 0, psnrDb: 99.9, maxChannelError: 0, ssimPercent: 100 };
  }

  let sumSq = 0;
  let maxErr = 0;
  let meanOrig = 0;
  let meanDec = 0;
  const pixelCount = len / 4;

  for (let i = 0; i < len; i++) {
    const diff = origRgba[i] - decodedRgba[i];
    const absDiff = diff < 0 ? -diff : diff;
    if (absDiff > maxErr) maxErr = absDiff;
    sumSq += diff * diff;
    meanOrig += origRgba[i];
    meanDec += decodedRgba[i];
  }

  const mse = sumSq / len;
  const psnrDb = mse <= 1e-6 ? 99.9 : 10 * Math.log10((255 * 255) / mse);

  meanOrig /= len;
  meanDec /= len;
  let varOrig = 0;
  let varDec = 0;
  let cov = 0;
  for (let i = 0; i < len; i += 4) {
    const lo = origRgba[i] * 0.299 + origRgba[i + 1] * 0.587 + origRgba[i + 2] * 0.114;
    const ld = decodedRgba[i] * 0.299 + decodedRgba[i + 1] * 0.587 + decodedRgba[i + 2] * 0.114;
    const mo = meanOrig;
    const md = meanDec;
    varOrig += (lo - mo) * (lo - mo);
    varDec += (ld - md) * (ld - md);
    cov += (lo - mo) * (ld - md);
  }
  varOrig /= pixelCount;
  varDec /= pixelCount;
  cov /= pixelCount;

  const c1 = (0.01 * 255) ** 2;
  const c2 = (0.03 * 255) ** 2;
  const num = (2 * meanOrig * meanDec + c1) * (2 * cov + c2);
  const den = (meanOrig * meanOrig + meanDec * meanDec + c1) * (varOrig + varDec + c2);
  const ssim = den > 0 ? Math.max(0, Math.min(1, num / den)) : 1;

  return {
    mse,
    psnrDb,
    maxChannelError: maxErr,
    ssimPercent: ssim * 100,
  };
}

export function buildDDSFile(encoded: EncodedBcnTexture): Uint8Array {
  const meta = BCN_FORMATS[encoded.format];
  const headerSize = 4 + 124 + 20; // 'DDS ' + DDS_HEADER + DDS_HEADER_DXT10
  const buffer = new Uint8Array(headerSize + encoded.totalCompressedBytes);
  const view = new DataView(buffer.buffer);

  // Magic 'DDS '
  view.setUint32(0, 0x20534444, true);

  // DDS_HEADER (starts at byte 4)
  view.setUint32(4, 124, true); // dwSize
  // dwFlags: CAPS | HEIGHT | WIDTH | PIXELFORMAT | MIPMAPCOUNT | LINEARSIZE
  view.setUint32(8, 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000, true);
  view.setUint32(12, encoded.height, true); // dwHeight
  view.setUint32(16, encoded.width, true); // dwWidth
  view.setUint32(20, encoded.mipLevels[0]?.data.byteLength ?? 0, true); // dwPitchOrLinearSize
  view.setUint32(24, 1, true); // dwDepth
  view.setUint32(28, encoded.mipLevels.length, true); // dwMipMapCount

  // DDS_PIXELFORMAT (starts at byte 4 + 72 = 76)
  view.setUint32(76, 32, true); // dwSize
  view.setUint32(80, 0x4, true); // DDPF_FOURCC
  // 'DX10' FourCC
  view.setUint32(84, 0x30315844, true);

  // dwCaps (starts at byte 4 + 104 = 108)
  view.setUint32(108, 0x1000 | 0x400000 | 0x8, true); // TEXTURE | MIPMAP | COMPLEX

  // DDS_HEADER_DXT10 (starts at byte 128)
  view.setUint32(128, meta.dxgiFormatCode, true); // dxgiFormat
  view.setUint32(132, 3, true); // D3D10_RESOURCE_DIMENSION_TEXTURE2D
  view.setUint32(136, 0, true); // miscFlag
  view.setUint32(140, 1, true); // arraySize
  view.setUint32(144, 0, true); // miscFlags2

  let offset = headerSize;
  for (const mip of encoded.mipLevels) {
    buffer.set(mip.data, offset);
    offset += mip.data.byteLength;
  }

  return buffer;
}
