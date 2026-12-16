// Host unit test for the BC reference decode helpers: DecodeBcBytesToRgba8 and
// DecodeBcBytesToFloatRgba must match the existing DecodeReference path.
#include "../bcn_bc6h.hpp"
#include "../bcn_core.hpp"
#include "../bcn_verify.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

static void CheckUnormRoundTrip(bcn::TexMode mode, bcn::Fmt fmt, int w, int h) {
    std::vector<uint8_t> src = bcn::MakeTestImageRGBA(w, h);
    std::vector<uint8_t> enc = bcn::EncodeImageBCn(mode, src, w, h);
    std::vector<uint8_t> dec = bcn::DecodeBcBytesToRgba8(mode, enc.data(), w, h);
    assert(dec.size() == (size_t)w * (size_t)h * 4u);

    bcn::RefImage ref;
    assert(bcn::DecodeReference(fmt, enc.data(), enc.size(), w, h, 0, &ref));
    assert(ref.rgba.size() == dec.size());

    for (size_t i = 0; i < dec.size(); i++) {
        float expected = ref.rgba[i] * 255.0f;
        assert(std::fabs((float)dec[i] - expected) <= 0.501f);
    }
}

int main() {
    std::printf("[test:decode-ref] Running BC reference decode helper tests...\n");

    // 1. UNORM BC formats round-trip through the helper against DecodeReference
    CheckUnormRoundTrip(bcn::MODE_BC1, bcn::FMT_BC1, 32, 32);
    CheckUnormRoundTrip(bcn::MODE_BC2, bcn::FMT_BC2, 32, 32);
    CheckUnormRoundTrip(bcn::MODE_BC3, bcn::FMT_BC3, 32, 32);
    CheckUnormRoundTrip(bcn::MODE_BC4, bcn::FMT_BC4U, 32, 32);
    CheckUnormRoundTrip(bcn::MODE_BC5, bcn::FMT_BC5U, 32, 32);
    CheckUnormRoundTrip(bcn::MODE_BC7, bcn::FMT_BC7, 32, 32);
    // Odd size exercises partial edge blocks
    CheckUnormRoundTrip(bcn::MODE_BC1, bcn::FMT_BC1, 17, 17);
    CheckUnormRoundTrip(bcn::MODE_BC3, bcn::FMT_BC3, 17, 17);
    CheckUnormRoundTrip(bcn::MODE_BC5, bcn::FMT_BC5U, 17, 17);
    std::printf("  - BC1/BC2/BC3/BC4/BC5/BC7 helper output matches DecodeReference (32x32 and 17x17).\n");

    // 2. BC5 helper output carries R/G with B=0 and A=255
    {
        std::vector<uint8_t> src = bcn::MakeTestImageRGBA(16, 16);
        std::vector<uint8_t> enc = bcn::EncodeImageBCn(bcn::MODE_BC5, src, 16, 16);
        std::vector<uint8_t> dec = bcn::DecodeBcBytesToRgba8(bcn::MODE_BC5, enc.data(), 16, 16);
        assert(dec.size() == 16u * 16u * 4u);
        for (size_t p = 0; p < 16u * 16u; p++) {
            assert(dec[p * 4 + 2] == 0);
            assert(dec[p * 4 + 3] == 255);
        }
        std::printf("  - BC5 decode maps to R/G channels with B=0, A=255.\n");
    }

    // 3. BC6H float helper matches DecodeReference on an HDR image
    {
        const int w = 16, h = 16;
        std::vector<float> hdr((size_t)w * h * 4u, 0.0f);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                size_t o = ((size_t)y * w + x) * 4u;
                float u = (float)x / (float)(w - 1);
                float v = (float)y / (float)(h - 1);
                hdr[o + 0] = 0.25f + 4.0f * u;
                hdr[o + 1] = 0.10f + 2.0f * v;
                hdr[o + 2] = 0.05f + 1.5f * u * v;
                hdr[o + 3] = 1.0f;
            }
        }
        std::vector<uint8_t> enc = bcn::EncodeImageBC6HUFloat(hdr, w, h);
        std::vector<float> dec = bcn::DecodeBcBytesToFloatRgba(bcn::MODE_BC6H, enc.data(), w, h);
        assert(dec.size() == (size_t)w * h * 4u);

        bcn::RefImage ref;
        assert(bcn::DecodeReference(bcn::FMT_BC6HU, enc.data(), enc.size(), w, h, 0, &ref));
        assert(ref.rgba.size() == dec.size());
        for (size_t i = 0; i < dec.size(); i++) {
            assert(std::fabs(dec[i] - ref.rgba[i]) <= 1e-4f);
        }
        // HDR values above 1 survive the float path (no RGBA8 clamp)
        float maxDec = 0.0f;
        for (float v : dec) maxDec = std::max(maxDec, v);
        assert(maxDec > 1.5f);
        std::printf("  - BC6H float decode matches DecodeReference and keeps HDR range.\n");
    }

    // 4. Invalid input and mode rejection
    {
        std::vector<uint8_t> src = bcn::MakeTestImageRGBA(8, 8);
        std::vector<uint8_t> enc = bcn::EncodeImageBCn(bcn::MODE_BC1, src, 8, 8);
        assert(bcn::DecodeBcBytesToRgba8(bcn::MODE_RAW, enc.data(), 8, 8).empty());
        assert(bcn::DecodeBcBytesToRgba8(bcn::MODE_BC6H, enc.data(), 8, 8).empty());
        assert(bcn::DecodeBcBytesToRgba8(bcn::MODE_BC4_SNORM, enc.data(), 8, 8).empty());
        assert(bcn::DecodeBcBytesToRgba8(bcn::MODE_BC5_SNORM, enc.data(), 8, 8).empty());
        assert(bcn::DecodeBcBytesToRgba8(bcn::MODE_BC1, nullptr, 8, 8).empty());
        assert(bcn::DecodeBcBytesToRgba8(bcn::MODE_BC1, enc.data(), 0, 8).empty());
        assert(bcn::DecodeBcBytesToFloatRgba(bcn::MODE_BC5, enc.data(), 8, 8).empty());
        assert(bcn::DecodeBcBytesToFloatRgba(bcn::MODE_RAW, enc.data(), 8, 8).empty());
        assert(bcn::DecodeBcBytesToFloatRgba(bcn::MODE_BC6H, nullptr, 8, 8).empty());
        std::printf("  - Invalid input and unsupported modes return empty results.\n");
    }

    std::printf("[test:decode-ref] All BC reference decode helper tests PASSED.\n");
    return 0;
}