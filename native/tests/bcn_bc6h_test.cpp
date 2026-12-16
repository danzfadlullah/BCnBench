// Host unit tests for BC6H Mode 11 constant-block packing & decoding
#include "../bcn_bc6h.hpp"
#include "../bcn_verify.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>

int main() {
    const float kValues[] = { 0.0f, 0.05f, 0.25f, 1.0f, 4.0f, 16.0f, 64.0f, 256.0f, 1024.0f };
    for (int s = 0; s < 2; s++) {
        bool isSigned = (s == 1);
        bcn::Fmt fmt = isSigned ? bcn::FMT_BC6HS : bcn::FMT_BC6HU;
        for (float v : kValues) {
            auto blk = bcn::MakeConstantBc6hBlock(v, isSigned);
            bcn::RefImage ref;
            assert(bcn::DecodeReference(fmt, blk.data(), blk.size(), 4, 4, 16, &ref));
            float tol = std::max(1.0f / 1024.0f, 0.05f * v);
            for (int i = 0; i < 16; i++) {
                for (int c = 0; c < 3; c++) {
                    float d = ref.rgba[i * 4 + c];
                    assert(std::isfinite(d));
                    assert(std::fabs(d - v) <= tol);
                }
                assert(std::fabs(ref.rgba[i * 4 + 3] - 1.0f) <= 1e-5f);
            }
        }
    }

    const float kNegValues[] = { -1.0f, -16.0f, -256.0f };
    for (float v : kNegValues) {
        auto blk = bcn::MakeConstantBc6hBlock(v, true);
        bcn::RefImage ref;
        assert(bcn::DecodeReference(bcn::FMT_BC6HS, blk.data(), blk.size(), 4, 4, 16, &ref));
        float tol = std::max(1.0f / 1024.0f, 0.05f * std::fabs(v));
        for (int i = 0; i < 16; i++) {
            for (int c = 0; c < 3; c++) {
                float d = ref.rgba[i * 4 + c];
                assert(std::isfinite(d));
                assert(std::fabs(d - v) <= tol);
            }
        }
    }

    // Test FloatToHalfBits & FloatRgbaToHalfRgba
    {
        assert(bcn::FloatToHalfBits(0.0f) == 0x0000u);
        assert(bcn::FloatToHalfBits(1.0f) == 0x3C00u);
        assert(bcn::FloatToHalfBits(-2.0f) == 0xC000u);
        assert(bcn::FloatToHalfBits(65504.0f) == 0x7BFFu);

        const std::vector<float> f32 = { 0.0f, 1.0f, 4.0f, 1.0f, 0.5f, 2.0f, 8.0f, 1.0f };
        auto f16 = bcn::FloatRgbaToHalfRgba(f32, 2, 1);
        assert(f16.size() == 8);
        assert(f16[0] == 0x0000u && f16[1] == 0x3C00u && f16[2] == 0x4400u && f16[3] == 0x3C00u);
        assert(f16[4] == 0x3800u && f16[5] == 0x4000u && f16[6] == 0x4800u && f16[7] == 0x3C00u);
    }

    // Test full-image EncodeImageBC6HUFloat with non-constant HDR gradient (8x8 -> 2x2 blocks = 64 bytes)
    {
        const int W = 8, H = 8;
        std::vector<float> hdr((size_t)W * H * 4, 1.0f);
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                float t = (float)((y % 4) * 4 + (x % 4)) / 15.0f;
                size_t o = ((size_t)y * W + x) * 4;
                hdr[o + 0] = 0.25f + t * 2.5f;
                hdr[o + 1] = 0.125f + t * 1.25f;
                hdr[o + 2] = 0.50f + t * 3.0f;
                hdr[o + 3] = 1.0f;
            }
        }
        auto blocks = bcn::EncodeImageBC6HUFloat(hdr, W, H);
        assert(blocks.size() == 4u * 16u);
        bcn::RefImage ref;
        assert(bcn::DecodeReference(bcn::FMT_BC6HU, blocks.data(), blocks.size(), W, H, 2 * 16, &ref));
        for (int i = 0; i < W * H; i++) {
            for (int c = 0; c < 3; c++) {
                float orig = hdr[(size_t)i * 4 + c];
                float dec = ref.rgba[(size_t)i * 4 + c];
                assert(std::isfinite(dec));
                assert(std::fabs(dec - orig) <= std::max(0.12f, 0.20f * orig));
            }
            assert(std::fabs(ref.rgba[(size_t)i * 4 + 3] - 1.0f) <= 1e-5f);
        }
    }

    std::printf("PASS: bcn_bc6h_test\n");
    return 0;
}
