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

    std::printf("PASS: bcn_bc6h_test\n");
    return 0;
}
