// bcn_bc6h.cpp — BC6H Mode 11 constant-block encoder
#include "bcn_bc6h.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bcn {

static uint16_t FloatToHalfBits(float value) {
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

} // namespace bcn
