// bcn_bc6h.cpp — BC6H Mode 11 constant-block & full-image unsigned HDR encoder
#include "bcn_bc6h.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bcn {

uint16_t FloatToHalfBits(float value) {
    uint32_t fbits = 0;
    std::memcpy(&fbits, &value, sizeof(fbits));
    uint32_t sign = (fbits >> 16) & 0x8000u;
    uint32_t exp = (fbits >> 23) & 0xFFu;
    uint32_t mant = fbits & 0x7FFFFFu;

    if (exp == 0xFFu) {
        return (uint16_t)(sign | 0x7BFFu);
    }
    int newExp = (int)exp - 127 + 15;
    if (newExp >= 31) {
        return (uint16_t)(sign | 0x7BFFu);
    }
    if (newExp <= 0) {
        if (newExp < -10) return (uint16_t)sign;
        mant |= 0x800000u;
        int shift = 14 - newExp;
        uint32_t sub = (mant >> shift);
        return (uint16_t)(sign | sub);
    }
    uint32_t rounded = mant + 0x1000u;
    if (rounded & 0x800000u) {
        rounded = 0;
        newExp++;
        if (newExp >= 31) return (uint16_t)(sign | 0x7BFFu);
    }
    return (uint16_t)(sign | ((uint32_t)newExp << 10) | (rounded >> 13));
}

std::array<uint8_t, 16> MakeConstantBc6hBlock(float value, bool is_signed) {
    std::array<uint8_t, 16> blk{};
    if (!is_signed && value < 0.0f) value = 0.0f;

    uint16_t h = FloatToHalfBits(value);
    bool neg = (h & 0x8000u) != 0;
    int mag = (int)(h & 0x7FFFu);

    int q10 = 0;
    if (!is_signed) {
        // Unsigned Mode 11: half ~= (q * 31) for 0..1023 (or 0x7BFF max at 1023)
        int q = (mag + 15) / 31;
        q10 = std::max(0, std::min(1023, q));
    } else {
        // Signed Mode 11: half_mag ~= (|q| * 62) for 0..511
        int q = (mag + 31) / 62;
        q = std::max(0, std::min(511, q));
        int sq = neg ? -q : q;
        q10 = sq & 0x3FF;
    }

    int bp = 0;
    auto writeBits = [&](int val, int cnt) {
        for (int i = 0; i < cnt; i++) {
            if ((val >> i) & 1) {
                blk[(size_t)(bp >> 3)] |= (uint8_t)(1u << (bp & 7));
            }
            bp++;
        }
    };

    // Mode 11 (bcdec mode 0b00011): 5-bit mode + 6x 10-bit endpoints + 63 index bits (= 0)
    writeBits(0b00011, 5);
    writeBits(q10, 10); // rw
    writeBits(q10, 10); // gw
    writeBits(q10, 10); // bw
    writeBits(q10, 10); // rx
    writeBits(q10, 10); // gx
    writeBits(q10, 10); // bx
    return blk;
}

static inline int UnquantizeMode11U(int q10) {
    if (q10 <= 0) return 0;
    if (q10 >= 1023) return 0x7BFF;
    return (((q10 << 6) + 32) * 31) >> 6;
}

static void EncodeBC6HUFloatBlock(const float* blkRgba, uint8_t* out) {
    static const int kWeights4[16] = {
        0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64
    };

    int hTexel[16][3]{};
    int mn[3] = { 0x7BFF, 0x7BFF, 0x7BFF };
    int mx[3] = { 0, 0, 0 };

    for (int i = 0; i < 16; i++) {
        for (int c = 0; c < 3; c++) {
            float v = blkRgba[i * 4 + c];
            if (!(v > 0.0f)) v = 0.0f;
            int h = (int)(FloatToHalfBits(v) & 0x7FFFu);
            hTexel[i][c] = h;
            if (h < mn[c]) mn[c] = h;
            if (h > mx[c]) mx[c] = h;
        }
    }

    int q0[3], q1[3], u0[3], u1[3];
    for (int c = 0; c < 3; c++) {
        q0[c] = std::max(0, std::min(1023, (mn[c] + 15) / 31));
        q1[c] = std::max(0, std::min(1023, (mx[c] + 15) / 31));
        u0[c] = UnquantizeMode11U(q0[c]);
        u1[c] = UnquantizeMode11U(q1[c]);
    }

    uint8_t idx[16]{};
    for (int i = 0; i < 16; i++) {
        int bestW = 0;
        int64_t bestErr = 1LL << 60;
        for (int w = 0; w < 16; w++) {
            int iw = 64 - kWeights4[w];
            int64_t err = 0;
            for (int c = 0; c < 3; c++) {
                int interp = (iw * u0[c] + kWeights4[w] * u1[c] + 32) >> 6;
                int d = hTexel[i][c] - interp;
                err += (int64_t)d * (int64_t)d;
            }
            if (err < bestErr) {
                bestErr = err;
                bestW = w;
            }
        }
        idx[i] = (uint8_t)bestW;
    }

    if (idx[0] >= 8) {
        for (int c = 0; c < 3; c++) std::swap(q0[c], q1[c]);
        for (int i = 0; i < 16; i++) idx[i] = (uint8_t)(15 - idx[i]);
    }

    std::memset(out, 0, 16);
    int bp = 0;
    auto writeBits = [&](int val, int cnt) {
        for (int i = 0; i < cnt; i++) {
            if ((val >> i) & 1) {
                out[(size_t)(bp >> 3)] |= (uint8_t)(1u << (bp & 7));
            }
            bp++;
        }
    };

    writeBits(0b00011, 5);
    writeBits(q0[0], 10);
    writeBits(q0[1], 10);
    writeBits(q0[2], 10);
    writeBits(q1[0], 10);
    writeBits(q1[1], 10);
    writeBits(q1[2], 10);
    writeBits(idx[0], 3);
    for (int i = 1; i < 16; i++) {
        writeBits(idx[i], 4);
    }
}

std::vector<uint8_t> EncodeImageBC6HUFloat(const std::vector<float>& rgbaFloat, int w, int h) {
    int bxCount = std::max(1, (w + 3) / 4);
    int byCount = std::max(1, (h + 3) / 4);
    std::vector<uint8_t> out((size_t)bxCount * (size_t)byCount * 16u, 0u);
    if (w <= 0 || h <= 0 || rgbaFloat.size() < (size_t)w * (size_t)h * 4u) return out;

    float blk[64]{};
    size_t off = 0;
    for (int by = 0; by < byCount; by++) {
        for (int bx = 0; bx < bxCount; bx++) {
            for (int y = 0; y < 4; y++) {
                int sy = std::min(by * 4 + y, h - 1);
                for (int x = 0; x < 4; x++) {
                    int sx = std::min(bx * 4 + x, w - 1);
                    std::memcpy(&blk[(y * 4 + x) * 4], &rgbaFloat[((size_t)sy * w + sx) * 4], 16);
                }
            }
            EncodeBC6HUFloatBlock(blk, &out[off]);
            off += 16;
        }
    }
    return out;
}

std::vector<uint16_t> FloatRgbaToHalfRgba(const std::vector<float>& rgbaFloat, int w, int h) {
    size_t n = (size_t)std::max(1, w) * (size_t)std::max(1, h);
    std::vector<uint16_t> out(n * 4u, 0u);
    if (w <= 0 || h <= 0 || rgbaFloat.size() < n * 4u) return out;
    for (size_t i = 0; i < n * 4u; i++) {
        out[i] = FloatToHalfBits(rgbaFloat[i]);
    }
    return out;
}

} // namespace bcn
