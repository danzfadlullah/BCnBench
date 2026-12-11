// bcn_core.hpp — Shared BC1/BC2/BC3/BC4/BC5/BC7 Encoders, Procedural PBR Textures & Matrix Math
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace bcn {

enum TexMode {
    MODE_RAW = 0,
    MODE_BC1 = 1,
    MODE_BC3 = 2,
    MODE_BC5 = 3,
    MODE_BC7 = 4,
    MODE_INTERACTIVE_COUNT = 5,
    MODE_BC2 = 5,
    MODE_BC4 = 6,
    MODE_BC4_SNORM = 7,
    MODE_BC5_SNORM = 8,
    MODE_COUNT = 9
};

enum TexPreset {
    PRESET_MASONRY = 0,
    PRESET_ALLOY   = 1,
    PRESET_RUNIC   = 2,
    PRESET_COUNT   = 3
};

static const char* kModeNames[MODE_COUNT] = {
    "RAW RGBA8",
    "BC1 (DXT1)",
    "BC3 (DXT5)",
    "BC5 (Normal)",
    "BC7 (BPTC)",
    "BC2 (DXT3)",
    "BC4 (RGTC1 UNORM)",
    "BC4 (RGTC1 SNORM)",
    "BC5 (RGTC2 SNORM)"
};

static const char* kPresetNames[PRESET_COUNT] = {
    "Stone Masonry (PBR)",
    "Armored Alloy (Sci-Fi)",
    "Runic Gradient (BPTC Test)"
};

static const int kResolutions[3] = { 256, 512, 1024 };

// --- Minimal Matrix Math ---
inline void MatMul(const float* a, const float* b, float* out) {
    float tmp[16];
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[r * 4 + k] * b[k * 4 + c];
            tmp[r * 4 + c] = s;
        }
    }
    std::memcpy(out, tmp, sizeof(tmp));
}

inline void MatTranspose(const float* m, float* out) {
    float t[16];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            t[c * 4 + r] = m[r * 4 + c];
    std::memcpy(out, t, sizeof(t));
}

inline void MatRotY(float ang, float* out) {
    std::memset(out, 0, 64);
    float c = std::cos(ang), s = std::sin(ang);
    out[0] = c;  out[2] = s;
    out[5] = 1.0f;
    out[8] = -s; out[10] = c;
    out[15] = 1.0f;
}

inline void MatRotX(float ang, float* out) {
    std::memset(out, 0, 64);
    float c = std::cos(ang), s = std::sin(ang);
    out[0] = 1.0f;
    out[5] = c; out[6] = -s;
    out[9] = s; out[10] = c;
    out[15] = 1.0f;
}

inline void MatTrans(float x, float y, float z, float* out) {
    std::memset(out, 0, 64);
    out[0] = out[5] = out[10] = out[15] = 1.0f;
    out[12] = x; out[13] = y; out[14] = z;
}

inline void MatPerspLH(float fovY, float aspect, float zn, float zf, float* out) {
    std::memset(out, 0, 64);
    float ys = 1.0f / std::tan(fovY * 0.5f);
    float xs = ys / aspect;
    out[0] = xs;
    out[5] = ys;
    out[10] = zf / (zf - zn);
    out[11] = 1.0f;
    out[14] = (-zn * zf) / (zf - zn);
}

// --- BC1 / BC2 / BC3 / BC4 / BC5 / BC7 Block Encoders ---
inline uint8_t ClampB(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

inline uint16_t Pack565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

inline void Unpack565(uint16_t c, int& r, int& g, int& b) {
    int r5 = (c >> 11) & 0x1F, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
    r = (r5 << 3) | (r5 >> 2);
    g = (g6 << 2) | (g6 >> 4);
    b = (b5 << 3) | (b5 >> 2);
}

inline void EncodeBC1Block(const uint8_t* blk, uint8_t* out) {
    int minR = 255, minG = 255, minB = 255, maxR = 0, maxG = 0, maxB = 0;
    for (int i = 0; i < 16; i++) {
        minR = std::min(minR, (int)blk[i * 4 + 0]);
        minG = std::min(minG, (int)blk[i * 4 + 1]);
        minB = std::min(minB, (int)blk[i * 4 + 2]);
        maxR = std::max(maxR, (int)blk[i * 4 + 0]);
        maxG = std::max(maxG, (int)blk[i * 4 + 1]);
        maxB = std::max(maxB, (int)blk[i * 4 + 2]);
    }
    uint16_t c0 = Pack565((uint8_t)maxR, (uint8_t)maxG, (uint8_t)maxB);
    uint16_t c1 = Pack565((uint8_t)minR, (uint8_t)minG, (uint8_t)minB);
    if (c0 < c1) std::swap(c0, c1);
    else if (c0 == c1) { if (c0 < 0xFFFF) c0++; else c1--; }

    int r0, g0, b0, r1, g1, b1;
    Unpack565(c0, r0, g0, b0);
    Unpack565(c1, r1, g1, b1);
    int pr[4] = { r0, r1, (2 * r0 + r1 + 1) / 3, (r0 + 2 * r1 + 1) / 3 };
    int pg[4] = { g0, g1, (2 * g0 + g1 + 1) / 3, (g0 + 2 * g1 + 1) / 3 };
    int pb[4] = { b0, b1, (2 * b0 + b1 + 1) / 3, (b0 + 2 * b1 + 1) / 3 };

    uint32_t idx = 0;
    for (int i = 0; i < 16; i++) {
        int best = 0, bestD = 1 << 30;
        for (int p = 0; p < 4; p++) {
            int dr = blk[i * 4 + 0] - pr[p];
            int dg = blk[i * 4 + 1] - pg[p];
            int db = blk[i * 4 + 2] - pb[p];
            int d = dr * dr + dg * dg + db * db;
            if (d < bestD) { bestD = d; best = p; }
        }
        idx |= ((uint32_t)best) << (i * 2);
    }
    out[0] = c0 & 0xFF; out[1] = c0 >> 8;
    out[2] = c1 & 0xFF; out[3] = c1 >> 8;
    std::memcpy(out + 4, &idx, 4);
}

inline void EncodeBC2Block(const uint8_t* blk, uint8_t* out) {
    for (int row = 0; row < 4; row++) {
        uint16_t packed = 0;
        for (int col = 0; col < 4; col++) {
            uint8_t a4 = (uint8_t)((blk[(row * 4 + col) * 4 + 3] * 15 + 127) / 255);
            packed |= (uint16_t)(a4 << (col * 4));
        }
        out[row * 2 + 0] = (uint8_t)(packed & 0xFF);
        out[row * 2 + 1] = (uint8_t)(packed >> 8);
    }
    EncodeBC1Block(blk, out + 8);
}

inline void EncodeBC4ChannelBlock(const uint8_t* blk, int ch, uint8_t* out) {
    int mn = 255, mx = 0;
    for (int i = 0; i < 16; i++) {
        mn = std::min(mn, (int)blk[i * 4 + ch]);
        mx = std::max(mx, (int)blk[i * 4 + ch]);
    }
    out[0] = (uint8_t)mx;
    out[1] = (uint8_t)mn;
    if (mx == mn) { std::memset(out + 2, 0, 6); return; }
    int pal[8];
    pal[0] = mx; pal[1] = mn;
    for (int k = 1; k <= 6; k++) pal[k + 1] = ((7 - k) * mx + k * mn + 3) / 7;
    uint64_t bits = 0;
    for (int i = 0; i < 16; i++) {
        int v = blk[i * 4 + ch], best = 0, bestD = 999;
        for (int p = 0; p < 8; p++) {
            int d = std::abs(v - pal[p]);
            if (d < bestD) { bestD = d; best = p; }
        }
        bits |= ((uint64_t)best) << (i * 3);
    }
    for (int b = 0; b < 6; b++) out[2 + b] = (uint8_t)((bits >> (b * 8)) & 0xFF);
}

inline void EncodeBC4ChannelBlockSignedStrided(const int8_t* blk, int ch, int stride, uint8_t* out) {
    int mn = 127, mx = -127;
    for (int i = 0; i < 16; i++) {
        int v = std::max(-127, (int)blk[i * stride + ch]);
        mn = std::min(mn, v);
        mx = std::max(mx, v);
    }
    out[0] = (uint8_t)(int8_t)mx;
    out[1] = (uint8_t)(int8_t)mn;
    if (mx == mn) {
        std::memset(out + 2, 0, 6);
        return;
    }
    // mx > mn in signed order -> 8-value interpolation mode
    float pal[8];
    pal[0] = (float)mx;
    pal[1] = (float)mn;
    for (int k = 1; k <= 6; k++) {
        pal[k + 1] = ((float)(7 - k) * (float)mx + (float)k * (float)mn) / 7.0f;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 16; i++) {
        float v = (float)std::max(-127, (int)blk[i * stride + ch]);
        int best = 0;
        float bestD = 1e9f;
        for (int p = 0; p < 8; p++) {
            float d = std::fabs(v - pal[p]);
            if (d < bestD) { bestD = d; best = p; }
        }
        bits |= ((uint64_t)best) << (i * 3);
    }
    for (int b = 0; b < 6; b++) out[2 + b] = (uint8_t)((bits >> (b * 8)) & 0xFF);
}

inline void EncodeBC4ChannelBlockSigned(const int8_t* blk, int ch, uint8_t* out) {
    EncodeBC4ChannelBlockSignedStrided(blk, ch, 4, out);
}

inline std::vector<uint8_t> EncodeBC4SignedImage(const std::vector<int8_t>& channel,
                                                 int w, int h, int stride) {
    int bxCount = std::max(1, (w + 3) / 4);
    int byCount = std::max(1, (h + 3) / 4);
    std::vector<uint8_t> out((size_t)bxCount * byCount * 8);
    int8_t blk[16];
    size_t off = 0;
    for (int by = 0; by < byCount; by++) {
        for (int bx = 0; bx < bxCount; bx++) {
            for (int y = 0; y < 4; y++) {
                int sy = std::min(by * 4 + y, h - 1);
                for (int x = 0; x < 4; x++) {
                    int sx = std::min(bx * 4 + x, w - 1);
                    blk[y * 4 + x] = channel[((size_t)sy * w + sx) * (size_t)stride];
                }
            }
            EncodeBC4ChannelBlockSignedStrided(blk, 0, 1, &out[off]);
            off += 8;
        }
    }
    return out;
}

inline std::vector<uint8_t> EncodeBC5SignedImage(const std::vector<int8_t>& chR,
                                                 const std::vector<int8_t>& chG,
                                                 int w, int h) {
    int bxCount = std::max(1, (w + 3) / 4);
    int byCount = std::max(1, (h + 3) / 4);
    std::vector<uint8_t> out((size_t)bxCount * byCount * 16);
    int8_t blkR[16], blkG[16];
    size_t off = 0;
    for (int by = 0; by < byCount; by++) {
        for (int bx = 0; bx < bxCount; bx++) {
            for (int y = 0; y < 4; y++) {
                int sy = std::min(by * 4 + y, h - 1);
                for (int x = 0; x < 4; x++) {
                    int sx = std::min(bx * 4 + x, w - 1);
                    size_t idx = (size_t)sy * w + sx;
                    blkR[y * 4 + x] = chR[idx];
                    blkG[y * 4 + x] = chG[idx];
                }
            }
            EncodeBC4ChannelBlockSignedStrided(blkR, 0, 1, &out[off]);
            EncodeBC4ChannelBlockSignedStrided(blkG, 0, 1, &out[off + 8]);
            off += 16;
        }
    }
    return out;
}

inline void EncodeBC7Mode6Block(const uint8_t* blk, uint8_t* out) {
    static const int W[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };
    int mn[4] = { 255, 255, 255, 255 }, mx[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < 16; i++) {
        for (int c = 0; c < 4; c++) {
            mn[c] = std::min(mn[c], (int)blk[i * 4 + c]);
            mx[c] = std::max(mx[c], (int)blk[i * 4 + c]);
        }
    }
    int r0 = mn[0] >> 1, g0 = mn[1] >> 1, b0 = mn[2] >> 1, a0 = mn[3] >> 1;
    int r1 = mx[0] >> 1, g1 = mx[1] >> 1, b1 = mx[2] >> 1, a1 = mx[3] >> 1;
    int p0 = 0, p1 = 1;
    int e0[4] = { (r0 << 1) | p0, (g0 << 1) | p0, (b0 << 1) | p0, (a0 << 1) | p0 };
    int e1[4] = { (r1 << 1) | p1, (g1 << 1) | p1, (b1 << 1) | p1, (a1 << 1) | p1 };

    uint8_t idx[16];
    for (int i = 0; i < 16; i++) {
        int best = 0, bestD = 1 << 30;
        for (int w = 0; w < 16; w++) {
            int iw = 64 - W[w];
            int d = 0;
            for (int c = 0; c < 4; c++) {
                int iv = (iw * e0[c] + W[w] * e1[c] + 32) >> 6;
                int diff = (int)blk[i * 4 + c] - iv;
                d += diff * diff;
            }
            if (d < bestD) { bestD = d; best = w; }
        }
        idx[i] = (uint8_t)best;
    }
    if (idx[0] >= 8) {
        std::swap(r0, r1); std::swap(g0, g1); std::swap(b0, b1); std::swap(a0, a1);
        std::swap(p0, p1);
        for (int i = 0; i < 16; i++) idx[i] = (uint8_t)(15 - idx[i]);
    }

    std::memset(out, 0, 16);
    int bp = 0;
    auto writeBits = [&](int val, int cnt) {
        for (int i = 0; i < cnt; i++) {
            if ((val >> i) & 1) out[bp >> 3] |= (uint8_t)(1 << (bp & 7));
            bp++;
        }
    };
    writeBits(0x40, 7);
    writeBits(r0, 7); writeBits(r1, 7);
    writeBits(g0, 7); writeBits(g1, 7);
    writeBits(b0, 7); writeBits(b1, 7);
    writeBits(a0, 7); writeBits(a1, 7);
    writeBits(p0, 1); writeBits(p1, 1);
    writeBits(idx[0], 3);
    for (int i = 1; i < 16; i++) writeBits(idx[i], 4);
}

inline std::vector<uint8_t> EncodeImageBCn(TexMode mode, const std::vector<uint8_t>& rgba, int w, int h) {
    if (mode == MODE_RAW) return rgba;
    int bxCount = std::max(1, (w + 3) / 4);
    int byCount = std::max(1, (h + 3) / 4);
    int bpb = (mode == MODE_BC1 || mode == MODE_BC4 || mode == MODE_BC4_SNORM) ? 8 : 16;
    std::vector<uint8_t> out((size_t)bxCount * byCount * bpb);
    uint8_t blk[64];
    size_t off = 0;
    for (int by = 0; by < byCount; by++) {
        for (int bx = 0; bx < bxCount; bx++) {
            for (int y = 0; y < 4; y++) {
                int sy = std::min(by * 4 + y, h - 1);
                for (int x = 0; x < 4; x++) {
                    int sx = std::min(bx * 4 + x, w - 1);
                    std::memcpy(&blk[(y * 4 + x) * 4], &rgba[((size_t)sy * w + sx) * 4], 4);
                }
            }
            if (mode == MODE_BC1) EncodeBC1Block(blk, &out[off]);
            else if (mode == MODE_BC2) EncodeBC2Block(blk, &out[off]);
            else if (mode == MODE_BC3) { EncodeBC4ChannelBlock(blk, 3, &out[off]); EncodeBC1Block(blk, &out[off + 8]); }
            else if (mode == MODE_BC4) EncodeBC4ChannelBlock(blk, 0, &out[off]);
            else if (mode == MODE_BC4_SNORM) EncodeBC4ChannelBlockSigned(reinterpret_cast<const int8_t*>(blk), 0, &out[off]);
            else if (mode == MODE_BC5) { EncodeBC4ChannelBlock(blk, 0, &out[off]); EncodeBC4ChannelBlock(blk, 1, &out[off + 8]); }
            else if (mode == MODE_BC5_SNORM) {
                const int8_t* sblk = reinterpret_cast<const int8_t*>(blk);
                EncodeBC4ChannelBlockSigned(sblk, 0, &out[off]);
                EncodeBC4ChannelBlockSigned(sblk, 1, &out[off + 8]);
            }
            else if (mode == MODE_BC7) EncodeBC7Mode6Block(blk, &out[off]);
            off += bpb;
        }
    }
    return out;
}

inline std::vector<uint8_t> EncodeBC2Image(const std::vector<uint8_t>& rgba, int w, int h) {
    return EncodeImageBCn(MODE_BC2, rgba, w, h);
}

// --- Deterministic Verification Test Image Generators ---
inline std::vector<uint8_t> MakeTestImageRGBA(int w, int h) {
    std::vector<uint8_t> rgba((size_t)w * h * 4, 255);
    for (int y = 0; y < h; y++) {
        int band = (y / 8) % 32;
        uint8_t r = (uint8_t)(band * 8);
        uint8_t g = (uint8_t)(255 - r);
        uint8_t b = (uint8_t)((r * 7) & 0xFF);
        for (int x = 0; x < w; x++) {
            size_t o = ((size_t)y * w + x) * 4;
            rgba[o + 0] = r;
            rgba[o + 1] = g;
            rgba[o + 2] = b;
            rgba[o + 3] = (uint8_t)(255 - ((x + y) & 0x3F));
        }
    }
    // Replace bottom-right quadrant with a horizontal 0..255 gradient
    int qx = w / 2;
    int qy = h / 2;
    int span = std::max(1, w - 1 - qx);
    for (int y = qy; y < h; y++) {
        for (int x = qx; x < w; x++) {
            uint8_t v = (uint8_t)(((x - qx) * 255) / span);
            size_t o = ((size_t)y * w + x) * 4;
            rgba[o + 0] = v;
            rgba[o + 1] = v;
            rgba[o + 2] = v;
            rgba[o + 3] = v;
        }
    }
    // Distinct 4-value 4x4 pattern block at top-right (preserves (0, band*8) band rows)
    if (w >= 8 && h >= 4) {
        const uint8_t pat[4][3] = { {255, 0, 0}, {170, 85, 0}, {85, 170, 0}, {0, 255, 0} };
        for (int y = 0; y < 4; y++) {
            for (int c = 0; c < 4; c++) {
                int x = w - 4 + c;
                size_t o = ((size_t)y * w + x) * 4;
                rgba[o + 0] = pat[c][0];
                rgba[o + 1] = pat[c][1];
                rgba[o + 2] = pat[c][2];
                rgba[o + 3] = 255;
            }
        }
    }
    return rgba;
}

struct RgbaMipLevel {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> rgba;
};

inline std::vector<uint8_t> DownsampleRgba2x2(const std::vector<uint8_t>& src, int sw, int sh,
                                              int* outW = nullptr, int* outH = nullptr) {
    int dw = std::max(1, sw >> 1);
    int dh = std::max(1, sh >> 1);
    if (outW) *outW = dw;
    if (outH) *outH = dh;
    std::vector<uint8_t> dst((size_t)dw * (size_t)dh * 4u, 0u);
    if (sw <= 0 || sh <= 0 || src.size() < (size_t)sw * (size_t)sh * 4u) return dst;
    for (int y = 0; y < dh; y++) {
        int y0 = std::min(sh - 1, y * 2);
        int y1 = std::min(sh - 1, y * 2 + 1);
        for (int x = 0; x < dw; x++) {
            int x0 = std::min(sw - 1, x * 2);
            int x1 = std::min(sw - 1, x * 2 + 1);
            const size_t i00 = ((size_t)y0 * (size_t)sw + (size_t)x0) * 4u;
            const size_t i10 = ((size_t)y0 * (size_t)sw + (size_t)x1) * 4u;
            const size_t i01 = ((size_t)y1 * (size_t)sw + (size_t)x0) * 4u;
            const size_t i11 = ((size_t)y1 * (size_t)sw + (size_t)x1) * 4u;
            const size_t o = ((size_t)y * (size_t)dw + (size_t)x) * 4u;
            for (int c = 0; c < 4; c++) {
                int sum = (int)src[i00 + c] + (int)src[i10 + c] + (int)src[i01 + c] + (int)src[i11 + c];
                dst[o + c] = (uint8_t)((sum + 2) / 4);
            }
        }
    }
    return dst;
}

inline std::vector<RgbaMipLevel> BuildMipChainFromMip0RGBA(int w, int h, int mips) {
    std::vector<RgbaMipLevel> chain;
    if (w <= 0 || h <= 0 || mips <= 0) return chain;
    chain.reserve((size_t)mips);
    RgbaMipLevel lvl0;
    lvl0.w = w;
    lvl0.h = h;
    lvl0.rgba = MakeTestImageRGBA(w, h);
    chain.push_back(std::move(lvl0));
    for (int m = 1; m < mips; m++) {
        const RgbaMipLevel& prev = chain.back();
        RgbaMipLevel next;
        next.rgba = DownsampleRgba2x2(prev.rgba, prev.w, prev.h, &next.w, &next.h);
        chain.push_back(std::move(next));
    }
    return chain;
}

inline std::vector<int8_t> MakeTestImageSNORM(int w, int h) {
    static const int8_t kBands[9] = { -127, -96, -64, -32, 0, 32, 64, 96, 127 };
    std::vector<int8_t> ch((size_t)w * h, 0);
    for (int y = 0; y < h; y++) {
        int band = std::min(8, (y * 9) / std::max(1, h));
        int8_t val = kBands[band];
        for (int x = 0; x < w; x++) {
            ch[(size_t)y * w + x] = val;
        }
    }
    // Bottom-right quadrant horizontal -127..+127 gradient
    int qx = w / 2;
    int qy = h / 2;
    int span = std::max(1, w - 1 - qx);
    for (int y = qy; y < h; y++) {
        for (int x = qx; x < w; x++) {
            int v = -127 + ((x - qx) * 254) / span;
            ch[(size_t)y * w + x] = (int8_t)std::max(-127, std::min(127, v));
        }
    }
    // 4x4 interpolation block at top-right
    if (w >= 8 && h >= 4) {
        static const int8_t kPat[4] = { -127, -42, 42, 127 };
        for (int y = 0; y < 4; y++) {
            for (int c = 0; c < 4; c++) {
                ch[(size_t)y * w + (w - 4 + c)] = kPat[c];
            }
        }
    }
    return ch;
}

inline void BuildProceduralGameTextures(TexPreset preset, int size, std::vector<uint8_t>& albedo, std::vector<uint8_t>& normal) {
    albedo.resize((size_t)size * size * 4);
    normal.resize((size_t)size * size * 4);
    std::vector<float> hf((size_t)size * size);

    for (int y = 0; y < size; y++) {
        float v = (float)y / size;
        for (int x = 0; x < size; x++) {
            float u = (float)x / size;
            float r = 128.0f, g = 128.0f, b = 128.0f, hVal = 0.5f;

            if (preset == PRESET_MASONRY) {
                int row = (int)(v * 4.0f);
                float bu = std::fmod(u * 2.0f + (row % 2) * 0.5f, 1.0f);
                float bv = std::fmod(v * 4.0f, 1.0f);
                float mortar = std::min(std::min(bu, 1.0f - bu) * 2.0f, std::min(bv, 1.0f - bv));
                bool isM = mortar < 0.065f;
                float grain = 0.5f + 0.5f * std::sin(u * 42.0f + std::cos(v * 31.0f)) * std::cos(v * 37.0f);
                float moss = std::max(0.0f, std::sin(u * 12.56f) * std::cos(v * 12.56f) * 0.6f + 0.25f);
                hVal = isM ? 0.18f : (0.65f + grain * 0.25f);
                r = isM ? 76.0f : (124.0f + grain * 42.0f);
                g = isM ? 72.0f : (116.0f + grain * 38.0f);
                b = isM ? 66.0f : (102.0f + grain * 32.0f);
                if (!isM && moss > 0.35f) {
                    float m = std::min(0.65f, moss - 0.25f);
                    r = r * (1.0f - m) + 52.0f * m;
                    g = g * (1.0f - m) + 114.0f * m;
                    b = b * (1.0f - m) + 46.0f * m;
                }
            } else if (preset == PRESET_ALLOY) {
                float px = std::fmod(u * 4.0f, 1.0f);
                float py = std::fmod(v * 4.0f, 1.0f);
                float seam = std::min(std::min(px, 1.0f - px), std::min(py, 1.0f - py));
                bool isSeam = seam < 0.045f;
                float brushed = 0.5f + 0.5f * std::sin(u * 140.0f + v * 10.0f);
                float dx = px - 0.5f, dy = py - 0.5f;
                bool rivet = (dx * dx + dy * dy) < 0.008f;
                bool hazard = (v > 0.44f && v < 0.56f) && (std::fmod(u * 8.0f + v * 8.0f, 1.0f) < 0.5f);
                hVal = isSeam ? 0.15f : (rivet ? 0.95f : (0.55f + brushed * 0.12f));
                r = isSeam ? 32.0f : (hazard ? 224.0f : (102.0f + brushed * 28.0f));
                g = isSeam ? 38.0f : (hazard ? 168.0f : (114.0f + brushed * 28.0f));
                b = isSeam ? 48.0f : (hazard ? 28.0f  : (132.0f + brushed * 32.0f));
                if (rivet) { r = 188.0f; g = 196.0f; b = 210.0f; }
            } else { // PRESET_RUNIC
                float cx = u - 0.5f, cy = v - 0.5f;
                float rad = std::sqrt(cx * cx + cy * cy);
                float ang = std::atan2(cy, cx);
                float ring = std::abs(rad - 0.30f) < 0.032f ? 1.0f : 0.0f;
                float glow = std::exp(-rad * 4.2f);
                float runes = std::sin(ang * 8.0f) * 0.5f + 0.5f;
                hVal = 0.3f + ring * 0.55f + glow * 0.25f;
                r = 22.0f + glow * 95.0f + ring * 185.0f * runes;
                g = 28.0f + glow * 140.0f + ring * 130.0f;
                b = 46.0f + glow * 210.0f + ring * 60.0f;
            }

            hf[(size_t)y * size + x] = hVal;
            size_t o = ((size_t)y * size + x) * 4;
            albedo[o + 0] = ClampB((int)r);
            albedo[o + 1] = ClampB((int)g);
            albedo[o + 2] = ClampB((int)b);
            albedo[o + 3] = 255;
        }
    }

    for (int y = 0; y < size; y++) {
        int ym = (y - 1 + size) % size, yp = (y + 1) % size;
        for (int x = 0; x < size; x++) {
            int xm = (x - 1 + size) % size, xp = (x + 1) % size;
            float dx = (hf[(size_t)y * size + xp] - hf[(size_t)y * size + xm]) * 4.5f;
            float dy = (hf[(size_t)yp * size + x] - hf[(size_t)ym * size + x]) * 4.5f;
            float nx = -dx, ny = -dy, nz = 1.0f;
            float inv = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
            size_t o = ((size_t)y * size + x) * 4;
            normal[o + 0] = ClampB((int)((nx * inv * 0.5f + 0.5f) * 255.0f));
            normal[o + 1] = ClampB((int)((ny * inv * 0.5f + 0.5f) * 255.0f));
            normal[o + 2] = ClampB((int)((nz * inv * 0.5f + 0.5f) * 255.0f));
            normal[o + 3] = 255;
        }
    }
}

struct FormatTelemetrySummary {
    bool valid = false;
    double avgFps = 0.0;
    double avgMs = 0.0;
    double onePercentLowFps = 0.0;
    double p99Ms = 0.0;
    double minMs = 0.0;
    double maxMs = 0.0;
    int measuredFrames = 0;
    int warmupFrames = 0;
    int seamFrames = 0;
    size_t diffuseVramBytes = 0;
    size_t normalVramBytes = 0;
    size_t totalVramBytes = 0;
    std::string diffuseFmtLabel;
    std::string normalFmtLabel;
};

struct ReportInfo {
    std::string platformLabel;
    std::string gpuName;
    std::string driverDetail;
    std::string driverVersion;
    std::string sceneName = "Classic Cube (PBR Test)";
    std::string shaderModel;
    int presentInterval = 0;
    uint32_t textureSeed = 0xBC702026u;
    std::string warmupRule = "First 1000 ms per format pass discarded (first format pass may include initial shader/PSO/DXVK compile if >1000 ms); camera loop seam frames included consistently";
    std::string sceneChecksum;
    bool supBC1 = false;
    bool supBC3 = false;
    bool supBC4 = false;
    bool supBC5 = false;
    bool supBC6H = false;
    bool supBC7 = false;
    TexPreset preset = PRESET_MASONRY;
    int resolution = 256;
    TexMode activeMode = MODE_BC7;
    double liveFps = 0.0;
    double liveOnePercentLowFps = 0.0;
    bool benchDone = false;
    double benchFps[MODE_INTERACTIVE_COUNT] = {};
    FormatTelemetrySummary benchTelemetry[MODE_INTERACTIVE_COUNT]{};
    std::string diagError;
    std::vector<std::string> diagLines;
};

inline bool WriteBenchmarkReport(const char* filePath, const ReportInfo& info) {
    std::ofstream f(filePath);
    if (!f) return false;
    f << "=== BCn Bench Report (" << info.platformLabel << ") ===\n";
    f << "Scene         : " << info.sceneName << "\n";
    f << "GPU Adapter   : " << info.gpuName << "\n";
    f << "Driver/API    : " << info.driverDetail << "\n";
    if (!info.driverVersion.empty()) {
        f << "Driver Ver    : " << info.driverVersion << "\n";
    }
    if (!info.shaderModel.empty()) {
        f << "Shader Model  : " << info.shaderModel << "\n";
    }
    f << "Resolution    : " << info.resolution << "x" << info.resolution << "\n";
    f << "Present Int   : " << info.presentInterval << (info.presentInterval ? " (VSync On)" : " (Immediate/Uncapped)") << "\n";
    char seedBuf[32];
    std::snprintf(seedBuf, sizeof(seedBuf), "0x%08X", (unsigned)info.textureSeed);
    f << "Texture Seed  : " << seedBuf << "\n";
    f << "Warmup Rule   : " << info.warmupRule << "\n";
    if (!info.sceneChecksum.empty()) {
        f << "Scene Checksum: " << info.sceneChecksum << "\n";
    }
    f << "BC1 (DXT1)    : " << (info.supBC1 ? "SUPPORTED" : "UNAVAILABLE") << "\n";
    f << "BC3 (DXT5)    : " << (info.supBC3 ? "SUPPORTED" : "UNAVAILABLE") << "\n";
    f << "BC4 (RGTC1)   : " << (info.supBC4 ? "SUPPORTED" : "UNAVAILABLE") << "\n";
    f << "BC5 (RGTC2)   : " << (info.supBC5 ? "SUPPORTED" : "UNAVAILABLE") << "\n";
    f << "BC6H (HDR)    : " << (info.supBC6H ? "SUPPORTED" : "UNAVAILABLE") << "\n";
    f << "BC7 (BPTC)    : " << (info.supBC7 ? "SUPPORTED" : "UNAVAILABLE") << "\n";
    f << "Cube Preset   : " << kPresetNames[info.preset] << "\n";
    if (info.liveFps > 0.0) {
        f << "Active Mode   : " << kModeNames[info.activeMode] << "\n";
        f << "Live FPS      : " << info.liveFps;
        if (info.liveOnePercentLowFps > 0.0) {
            f << " (1% Low: " << info.liveOnePercentLowFps << " FPS)";
        }
        f << "\n";
    }
    if (info.benchDone) {
        f << "\n--- Automated Benchmark Results (No Score) ---\n";
        for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
            const FormatTelemetrySummary& t = info.benchTelemetry[i];
            if (t.valid) {
                char rowBuf[384];
                std::snprintf(rowBuf, sizeof(rowBuf),
                    "%-14s : Avg %.1f FPS (%.2f ms) | 1%% Low %.1f FPS (P99 %.2f ms) | Min/Max %.2f/%.2f ms | Frames %d (warmup %d, seam %d) | VRAM %.1f KB [Diff: %s %.1f KB + Norm: %s %.1f KB]\n",
                    kModeNames[i], t.avgFps, t.avgMs, t.onePercentLowFps, t.p99Ms,
                    t.minMs, t.maxMs, t.measuredFrames, t.warmupFrames, t.seamFrames,
                    (double)t.totalVramBytes / 1024.0,
                    t.diffuseFmtLabel.empty() ? "N/A" : t.diffuseFmtLabel.c_str(),
                    (double)t.diffuseVramBytes / 1024.0,
                    t.normalFmtLabel.empty() ? "N/A" : t.normalFmtLabel.c_str(),
                    (double)t.normalVramBytes / 1024.0);
                f << rowBuf;
            } else if (info.benchFps[i] > 0.0) {
                f << kModeNames[i] << " : " << info.benchFps[i] << " FPS\n";
            }
        }
    }
    if (!info.diagError.empty() || !info.diagLines.empty()) {
        f << "\n--- Shader & Device Diagnostics ---\n";
        if (!info.diagError.empty()) {
            f << "Init Error    : " << info.diagError << "\n";
        }
        for (const auto& dl : info.diagLines) {
            f << dl << "\n";
        }
    }
    f.close();
    return true;
}

} // namespace bcn
