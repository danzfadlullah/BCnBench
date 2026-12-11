// Host unit tests for bcn_panprobe.hpp (PanProbe reference builders, converters, fallback detection, BC encoders)
#include "../bcn_panprobe.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

static bool ApproxEq(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

int main() {
    std::printf("[test:panprobe] Running PanProbe helper unit tests...\n");

    // 1. Verify bcn_panprobe.hpp has no Windows/Direct3D headers
    {
        std::ifstream f("native/bcn_panprobe.hpp");
        assert(f.good());
        std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        assert(content.find("<windows.h>") == std::string::npos);
        assert(content.find("<d3d9.h>") == std::string::npos);
        assert(content.find("<d3d11.h>") == std::string::npos);
        assert(content.find("<d3d12.h>") == std::string::npos);
    }

    // 2. Rgba8ToFloatRgba & Bgra8ToFloatRgba (incl. BGRA <-> RGBA channel swizzle and invalid bounds)
    {
        const uint8_t rgbaPx[8] = { 255, 128, 0, 255,  0, 64, 255, 127 };
        auto fRgba = bcn::panprobe::Rgba8ToFloatRgba(rgbaPx, 2, 1);
        assert(fRgba.size() == 8u);
        assert(ApproxEq(fRgba[0], 1.0f) && ApproxEq(fRgba[1], 128.0f / 255.0f) && ApproxEq(fRgba[2], 0.0f) && ApproxEq(fRgba[3], 1.0f));
        assert(ApproxEq(fRgba[4], 0.0f) && ApproxEq(fRgba[5], 64.0f / 255.0f) && ApproxEq(fRgba[6], 1.0f) && ApproxEq(fRgba[7], 127.0f / 255.0f));

        // BGRA byte layout: [B=10, G=150, R=220, A=255]
        const uint8_t bgraPx[4] = { 10, 150, 220, 255 };
        auto fBgra = bcn::panprobe::Bgra8ToFloatRgba(bgraPx, 1, 1);
        assert(fBgra.size() == 4u);
        assert(ApproxEq(fBgra[0], 220.0f / 255.0f));
        assert(ApproxEq(fBgra[1], 150.0f / 255.0f));
        assert(ApproxEq(fBgra[2], 10.0f / 255.0f));
        assert(ApproxEq(fBgra[3], 1.0f));

        assert(bcn::panprobe::Rgba8ToFloatRgba(nullptr, 4, 4).empty());
        assert(bcn::panprobe::Bgra8ToFloatRgba(bgraPx, 0, 4).empty());
    }

    // 3. SampleDeltaRgb / SampleDeltaRgba + out-of-bounds guard
    {
        const uint8_t px[4] = { 51, 102, 204, 128 };
        auto f = bcn::panprobe::Rgba8ToFloatRgba(px, 1, 1);
        const float expMatch[4] = { 0.2f, 0.4f, 0.8f, 128.0f / 255.0f };
        assert(bcn::panprobe::SampleDeltaRgb(f, 1, 1, 0, 0, expMatch) < 0.005f);
        assert(bcn::panprobe::SampleDeltaRgba(f, 1, 1, 0, 0, expMatch) < 0.005f);

        const float expAlphaDiff[4] = { 0.2f, 0.4f, 0.8f, 1.0f };
        assert(bcn::panprobe::SampleDeltaRgb(f, 1, 1, 0, 0, expAlphaDiff) < 0.005f);
        assert(bcn::panprobe::SampleDeltaRgba(f, 1, 1, 0, 0, expAlphaDiff) > 0.45f);

        assert(ApproxEq(bcn::panprobe::SampleDeltaRgb(f, 1, 1, 1, 0, expMatch), 1.0f));
        assert(ApproxEq(bcn::panprobe::SampleDeltaRgba(f, 1, 1, -1, 0, expMatch), 1.0f));
    }

    // 4. MatchesBorderFallback (detects driver fallbacks without misclassifying custom or garbage colors)
    {
        std::vector<float> img(5u * 4u, 0.0f);
        // Pixel 0: transparent black (0,0,0,0)
        // Pixel 1: opaque black (0,0,0,1)
        img[1 * 4 + 3] = 1.0f;
        // Pixel 2: opaque white (1,1,1,1)
        img[2 * 4 + 0] = 1.0f; img[2 * 4 + 1] = 1.0f; img[2 * 4 + 2] = 1.0f; img[2 * 4 + 3] = 1.0f;
        // Pixel 3: clamp-to-edge (kBorderInside)
        for (int c = 0; c < 4; c++) img[3 * 4 + c] = bcn::panprobe::kBorderInside[c];
        // Pixel 4: genuine custom border (kBorderCustom) -> NOT a fallback!
        for (int c = 0; c < 4; c++) img[4 * 4 + c] = bcn::panprobe::kBorderCustom[c];

        assert(bcn::panprobe::MatchesBorderFallback(img, 5, 1, 0, 0, bcn::panprobe::kBorderInside));
        assert(bcn::panprobe::MatchesBorderFallback(img, 5, 1, 1, 0, bcn::panprobe::kBorderInside));
        assert(bcn::panprobe::MatchesBorderFallback(img, 5, 1, 2, 0, bcn::panprobe::kBorderInside));
        assert(bcn::panprobe::MatchesBorderFallback(img, 5, 1, 3, 0, bcn::panprobe::kBorderInside));
        assert(!bcn::panprobe::MatchesBorderFallback(img, 5, 1, 4, 0, bcn::panprobe::kBorderInside));
    }

    // 5. BuildQuadrantRefRgba (with & without Q3)
    {
        auto qWith3 = bcn::panprobe::BuildQuadrantRefRgba(64, 64, true);
        assert(qWith3.size() == 64u * 64u * 4u);
        assert(bcn::panprobe::SampleDeltaRgba(qWith3, 64, 64, 16, 16, bcn::panprobe::kDrawQ0) < 1e-4f);
        assert(bcn::panprobe::SampleDeltaRgba(qWith3, 64, 64, 48, 16, bcn::panprobe::kDrawQ1) < 1e-4f);
        assert(bcn::panprobe::SampleDeltaRgba(qWith3, 64, 64, 16, 48, bcn::panprobe::kDrawQ2) < 1e-4f);
        assert(bcn::panprobe::SampleDeltaRgba(qWith3, 64, 64, 48, 48, bcn::panprobe::kDrawQ3) < 1e-4f);

        auto qNo3 = bcn::panprobe::BuildQuadrantRefRgba(64, 64, false);
        assert(bcn::panprobe::SampleDeltaRgba(qNo3, 64, 64, 48, 48, bcn::panprobe::kStripClear) < 1e-4f);
    }

    // 6. BuildStripIsolationRefRgba
    {
        auto strip = bcn::panprobe::BuildStripIsolationRefRgba(64, 64);
        assert(bcn::panprobe::SampleDeltaRgba(strip, 64, 64, 14, 32, bcn::panprobe::kStripLeft) < 1e-4f);
        assert(bcn::panprobe::SampleDeltaRgba(strip, 64, 64, 50, 32, bcn::panprobe::kStripRight) < 1e-4f);
        assert(bcn::panprobe::SampleDeltaRgba(strip, 64, 64, 32, 32, bcn::panprobe::kStripClear) < 1e-4f);
        assert(bcn::panprobe::SampleDeltaRgba(strip, 64, 64, 14, 8,  bcn::panprobe::kStripClear) < 1e-4f);
    }

    // 7. BuildBorderTestRefRgba & BuildSolidRefRgba
    {
        auto bdr = bcn::panprobe::BuildBorderTestRefRgba(64, 64);
        assert(bcn::panprobe::SampleDeltaRgba(bdr, 64, 64, 32, 32, bcn::panprobe::kBorderInside) < 1e-4f);
        assert(bcn::panprobe::SampleDeltaRgba(bdr, 64, 64, 4,  4,  bcn::panprobe::kBorderCustom) < 1e-4f);
        assert(bcn::panprobe::SampleDeltaRgba(bdr, 64, 64, 60, 60, bcn::panprobe::kBorderCustom) < 1e-4f);

        auto solid = bcn::panprobe::BuildSolidRefRgba(64, 64, bcn::panprobe::kLargeDrawColor);
        assert(bcn::panprobe::SampleDeltaRgba(solid, 64, 64, 0,  0,  bcn::panprobe::kLargeDrawColor) < 1e-4f);
        assert(bcn::panprobe::SampleDeltaRgba(solid, 64, 64, 63, 63, bcn::panprobe::kLargeDrawColor) < 1e-4f);
    }

    // 8. EncodePanProbeBcLevel across full 7-mip chain for BC1, BC3, BC7
    {
        auto mips = bcn::BuildMipChainFromMip0RGBA(64, 64, 7);
        assert(mips.size() == 7u);
        assert(mips[0].w == 64 && mips[0].h == 64);
        assert(mips[6].w == 1 && mips[6].h == 1);

        auto bc1M0 = bcn::panprobe::EncodePanProbeBcLevel(bcn::FMT_BC1, mips[0]);
        auto bc3M0 = bcn::panprobe::EncodePanProbeBcLevel(bcn::FMT_BC3, mips[0]);
        auto bc7M0 = bcn::panprobe::EncodePanProbeBcLevel(bcn::FMT_BC7, mips[0]);
        assert(bc1M0.size() == 16u * 16u * 8u);
        assert(bc3M0.size() == 16u * 16u * 16u);
        assert(bc7M0.size() == 16u * 16u * 16u);

        auto bc1M6 = bcn::panprobe::EncodePanProbeBcLevel(bcn::FMT_BC1, mips[6]);
        auto bc7M6 = bcn::panprobe::EncodePanProbeBcLevel(bcn::FMT_BC7, mips[6]);
        assert(bc1M6.size() == 8u);
        assert(bc7M6.size() == 16u);
    }

    std::printf("[test:panprobe] All PanProbe helper tests PASSED.\n");
    return 0;
}
