// Host unit tests for BC4/BC5 SNORM encoding & reference decoding
#include "../bcn_core.hpp"
#include "../bcn_verify.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

static bool Near(float a, float b, float eps) {
    return std::fabs(a - b) <= eps;
}

int main() {
    // 1. Constant +127, -127, 0 blocks
    const int8_t vals[3] = { 127, -127, 0 };
    const float expF[3] = { 1.0f, -1.0f, 0.0f };
    for (int t = 0; t < 3; t++) {
        int8_t blk[64] = {};
        for (int i = 0; i < 16; i++) blk[i * 4 + 0] = vals[t];
        uint8_t enc[8];
        bcn::EncodeBC4ChannelBlockSigned(blk, 0, enc);
        bcn::RefImage ref;
        assert(bcn::DecodeReference(bcn::FMT_BC4S, enc, 8, 4, 4, 8, &ref));
        assert(ref.snorm);
        for (int i = 0; i < 16; i++) {
            assert(Near(ref.rgba[i * 4 + 0], expF[t], 1e-4f));
        }
    }
    std::printf("PASS: BC4_SNORM constant blocks\n");

    // 2. Ramp -127..+127 across 128x4 pixels round-trips within 2/127
    const int rw = 128, rh = 4;
    std::vector<int8_t> rampImg((size_t)rw * rh);
    for (int y = 0; y < rh; y++) {
        for (int x = 0; x < rw; x++) {
            rampImg[(size_t)y * rw + x] = (int8_t)(-127 + (x * 254) / (rw - 1));
        }
    }
    std::vector<uint8_t> encRamp = bcn::EncodeBC4SignedImage(rampImg, rw, rh, 1);
    assert((int8_t)encRamp[0] > (int8_t)encRamp[1]); // 8-value signed mode
    bcn::RefImage ref;
    assert(bcn::DecodeReference(bcn::FMT_BC4S, encRamp.data(), encRamp.size(), rw, rh, (rw / 4) * 8, &ref));
    for (int i = 0; i < rw * rh; i++) {
        float target = (float)rampImg[i] / 127.0f;
        assert(Near(ref.rgba[i * 4 + 0], target, 2.0f / 127.0f + 1e-4f));
    }
    std::printf("PASS: BC4_SNORM ramp & signed mode\n");

    // 3. BC5_SNORM independent R and G channels, B=0, A=1
    const int sw = 256, sh = 32;
    std::vector<int8_t> chR = bcn::MakeTestImageSNORM(sw, sh);
    std::vector<int8_t> chG = bcn::MakeTestImageSNORM(sw, sh);
    for (size_t i = 0; i < chG.size(); i++) {
        chG[i] = (int8_t)(-chG[i]);
    }
    std::vector<uint8_t> bc5s = bcn::EncodeBC5SignedImage(chR, chG, sw, sh);
    assert(bc5s.size() == (size_t)(sw / 4) * (sh / 4) * 16);
    assert(bcn::DecodeReference(bcn::FMT_BC5S, bc5s.data(), bc5s.size(), sw, sh, (sw / 4) * 16, &ref));
    assert(ref.snorm);
    for (int i = 0; i < sw * sh; i++) {
        assert(Near(ref.rgba[i * 4 + 2], 0.0f, 1e-5f));
        assert(Near(ref.rgba[i * 4 + 3], 1.0f, 1e-5f));
    }
    // Verify bands (rows 0..15, col 0) and gradient (rows 16..31, cols 128..251) stay within 2/127
    for (int y = sh / 2; y < sh; y++) {
        for (int x = sw / 2; x < sw - 4; x++) {
            int i = y * sw + x;
            assert(Near(ref.rgba[i * 4 + 0], (float)chR[i] / 127.0f, 2.0f / 127.0f + 1e-3f));
            assert(Near(ref.rgba[i * 4 + 1], (float)chG[i] / 127.0f, 2.0f / 127.0f + 1e-3f));
        }
    }
    std::printf("PASS: BC5_SNORM independent R/G decode\n");

    // 4. EncodeBC4SignedImage size check
    std::vector<uint8_t> bc4sImg = bcn::EncodeBC4SignedImage(chR, sw, sh, 1);
    assert(bc4sImg.size() == (size_t)(sw / 4) * (sh / 4) * 8);
    std::printf("PASS: EncodeBC4SignedImage\n");

    return 0;
}
