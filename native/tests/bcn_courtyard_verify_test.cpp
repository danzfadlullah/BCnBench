// native/tests/bcn_courtyard_verify_test.cpp — Host unit tests for Temple Courtyard final validation logic
#include "../bcn_courtyard_verify.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <direct.h>
#else
#include <unistd.h>
#endif

static bool IsPureAscii(const std::string& s) {
    for (unsigned char c : s) {
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

int main() {
    std::printf("[test:courtyard_verify] Running Courtyard validation engine tests...\n");

    // 1. Verify exact 4 Courtyard specs & limits
    {
        const auto& specs = bcn::CourtyardVerifySpecs();
        assert(specs.size() == 4);
        assert(std::string(specs[0].caseName) == "courtyard_bc1" && std::fabs(specs[0].limit - 0.06f) < 1e-6f);
        assert(std::string(specs[1].caseName) == "courtyard_bc3" && std::fabs(specs[1].limit - 0.06f) < 1e-6f);
        assert(std::string(specs[2].caseName) == "courtyard_bc5" && std::fabs(specs[2].limit - 0.09f) < 1e-6f);
        assert(std::string(specs[3].caseName) == "courtyard_bc7" && std::fabs(specs[3].limit - 0.05f) < 1e-6f);
    }

    // 2. Verify activation gates: --quick, --sim=..., BCNBENCH_NO_COURTYARD=1, --formats=...
    {
        bcn::Options opt{};
        opt.verify = true;
        unsetenv("BCNBENCH_NO_COURTYARD");
        assert(bcn::IsCourtyardVerifyEnabled(opt));
        assert(bcn::CountEnabledCourtyardCases(opt) == 4);

        bcn::Options qOpt = opt;
        qOpt.quick = true;
        assert(!bcn::IsCourtyardVerifyEnabled(qOpt));
        assert(bcn::CountEnabledCourtyardCases(qOpt) == 0);

        bcn::Options sOpt = opt;
        sOpt.sim = "phase7";
        assert(!bcn::IsCourtyardVerifyEnabled(sOpt));

        setenv("BCNBENCH_NO_COURTYARD", "1", 1);
        assert(!bcn::IsCourtyardVerifyEnabled(opt));
        unsetenv("BCNBENCH_NO_COURTYARD");
        assert(bcn::IsCourtyardVerifyEnabled(opt));

        bcn::Options fmtOne{};
        fmtOne.formats = "courtyard_bc5";
        assert(!bcn::IsCourtyardCaseEnabled(fmtOne, "courtyard_bc1"));
        assert(bcn::IsCourtyardCaseEnabled(fmtOne, "courtyard_bc5"));
        assert(bcn::CountEnabledCourtyardCases(fmtOne) == 1);

        bcn::Options fmtAllCourt{};
        fmtAllCourt.formats = "courtyard";
        assert(bcn::CountEnabledCourtyardCases(fmtAllCourt) == 4);
    }

    // 3. FlipRgba8Vertical, Rgba8BytesToFloatRgba, Bgra8BytesToFloatRgba
    {
        const uint8_t bottomUp[2 * 2 * 4] = {
            // row 0 (bottom): red, green
            255, 0, 0, 255,   0, 255, 0, 255,
            // row 1 (top): blue, white
            0, 0, 255, 255,   255, 255, 255, 255,
        };
        auto flipped = bcn::FlipRgba8Vertical(bottomUp, 2, 2);
        assert(flipped.size() == 16);
        assert(flipped[0] == 0 && flipped[1] == 0 && flipped[2] == 255);     // top-left is blue
        assert(flipped[8] == 255 && flipped[9] == 0 && flipped[10] == 0);    // bottom-left is red

        auto fRgba = bcn::Rgba8BytesToFloatRgba(flipped.data(), 2, 2);
        assert(std::fabs(fRgba[2] - 1.0f) < 1e-5f);

        const uint8_t bgra[4] = { 10, 20, 200, 255 };
        auto fBgra = bcn::Bgra8BytesToFloatRgba(bgra, 1, 1);
        assert(std::fabs(fBgra[0] - (200.0f / 255.0f)) < 1e-5f);
        assert(std::fabs(fBgra[1] - (20.0f / 255.0f)) < 1e-5f);
        assert(std::fabs(fBgra[2] - (10.0f / 255.0f)) < 1e-5f);
    }

    // 4. Blank-frame guard -> courtyard_blank_frame
    {
        const auto& specs = bcn::CourtyardVerifySpecs();
        std::vector<float> blankRef(8 * 8 * 4, 0.25f);
        std::vector<float> validGpu(8 * 8 * 4, 0.50f);
        bcn::ResultRow r = bcn::EvaluateCourtyardComparison(
            specs[0], blankRef.data(), validGpu.data(), 8, 8, 7, "vk", "x64", false);
        assert(r.reason == "courtyard_blank_frame");
        assert(r.max_delta == 1.0f);
        assert(r.ms == 7);
        std::string line = bcn::FormatResult(r);
        assert(IsPureAscii(line));
        assert(line.find("ok=0") != std::string::npos);
        assert(line.find("reason=courtyard_blank_frame") != std::string::npos);
    }

    // 5. Pass & fail comparison + PNG dump pair creation & cleanup
    {
        const auto& specs = bcn::CourtyardVerifySpecs();
        const int w = 8, h = 8;
        std::vector<float> refImg((size_t)w * h * 4, 0.0f);
        std::vector<float> closeImg((size_t)w * h * 4, 0.0f);
        std::vector<float> farImg((size_t)w * h * 4, 0.0f);
        for (int i = 0; i < w * h; i++) {
            float v = (i % 2 == 0) ? 0.10f : 0.85f;
            for (int c = 0; c < 3; c++) {
                refImg[i * 4 + c] = v;
                closeImg[i * 4 + c] = v + 0.02f;
                farImg[i * 4 + c] = (c == 0 && i == 0) ? (v + 0.25f) : v;
            }
            refImg[i * 4 + 3] = closeImg[i * 4 + 3] = farImg[i * 4 + 3] = 1.0f;
        }

        bcn::ResultRow passRow = bcn::EvaluateCourtyardComparison(
            specs[0], refImg.data(), closeImg.data(), w, h, 11, "gl", "x64", true);
        assert(passRow.reason.empty());
        assert(passRow.max_delta <= specs[0].limit);
        assert(passRow.ms == 11);
        std::string passLine = bcn::FormatResult(passRow);
        assert(IsPureAscii(passLine));
        assert(passLine.find("ok=1") != std::string::npos);
        assert(passLine.find("dump=") == std::string::npos);

        bcn::ResultRow failRow = bcn::EvaluateCourtyardComparison(
            specs[3], refImg.data(), farImg.data(), w, h, 15, "vk", "linux_x64", true);
        assert(failRow.reason == "courtyard_delta_exceeded");
        assert(failRow.max_delta > specs[3].limit);
        assert(failRow.ms == 15);
        assert(failRow.note.find("dump=") != std::string::npos);
        std::string failLine = bcn::FormatResult(failRow);
        assert(IsPureAscii(failLine));
        assert(failLine.find("ok=0") != std::string::npos);

        size_t dp = failRow.note.find("dump=");
        assert(dp != std::string::npos);
        std::string prefix = failRow.note.substr(dp + 5);
        std::string gpuPng = prefix + "_gpu.png";
        std::string refPng = prefix + "_ref.png";
        std::FILE* fGpu = std::fopen(gpuPng.c_str(), "rb");
        std::FILE* fRef = std::fopen(refPng.c_str(), "rb");
        assert(fGpu != nullptr && fRef != nullptr);
        if (fGpu) std::fclose(fGpu);
        if (fRef) std::fclose(fRef);
        std::remove(gpuPng.c_str());
        std::remove(refPng.c_str());
#if defined(_WIN32)
        _rmdir("BCnBench_Dumps");
#else
        rmdir("BCnBench_Dumps");
#endif
    }

    // 6. Percentile judging: a few outlier pixels pass, widespread error fails
    {
        const auto& specs = bcn::CourtyardVerifySpecs();
        const int w = 256, h = 256;
        std::vector<float> refImg((size_t)w * h * 4, 0.0f);
        std::vector<float> img((size_t)w * h * 4, 0.0f);
        for (int i = 0; i < w * h; i++) {
            const float v = (i % 2 == 0) ? 0.10f : 0.85f;
            for (int c = 0; c < 3; c++) {
                refImg[i * 4 + c] = v;
                img[i * 4 + c] = v + 0.02f;
            }
            img[i * 4 + 3] = refImg[i * 4 + 3] = 1.0f;
        }

        // 10 outlier pixels at +0.5 over the reference: judged delta stays at
        // the common +0.02, and the true worst pixel is still reported.
        std::vector<float> outlierImg = img;
        for (int i = 0; i < 10; i++) outlierImg[i * 4 + 0] = refImg[i * 4 + 0] + 0.50f;
        bcn::ResultRow outRow = bcn::EvaluateCourtyardComparison(
            specs[3], refImg.data(), outlierImg.data(), w, h, 5, "vk", "x64", false);
        assert(outRow.reason.empty());
        assert(outRow.max_delta <= specs[3].limit);
        assert(outRow.note.find("worst=0.5000") != std::string::npos);

        // Widespread +0.20 error still fails the judged percentile.
        std::vector<float> wideImg = img;
        for (int i = 0; i < w * h; i++)
            for (int c = 0; c < 3; c++)
                wideImg[i * 4 + c] = refImg[i * 4 + c] + 0.20f;
        bcn::ResultRow wideRow = bcn::EvaluateCourtyardComparison(
            specs[3], refImg.data(), wideImg.data(), w, h, 5, "vk", "x64", false);
        assert(wideRow.reason == "courtyard_delta_exceeded");
        assert(wideRow.max_delta > specs[3].limit);
    }

    // 7. Skipped & Failed row helpers
    {
        const auto& specs = bcn::CourtyardVerifySpecs();
        bcn::ResultRow sk = bcn::MakeCourtyardSkippedRow(specs[3], "dx9_unsupported_format");
        assert(sk.skipped && sk.reason == "dx9_unsupported_format");
        std::string skLine = bcn::FormatResult(sk);
        assert(skLine.find("skipped=1 reason=dx9_unsupported_format") != std::string::npos);

        bcn::ResultRow fl = bcn::MakeCourtyardFailedRow(specs[0], "required_format_unsupported", 3);
        assert(fl.reason == "required_format_unsupported" && fl.ms == 3 && fl.max_delta == 1.0f);
        std::string flLine = bcn::FormatResult(fl);
        assert(flLine.find("ok=0") != std::string::npos && flLine.find("reason=required_format_unsupported") != std::string::npos);
    }

    std::printf("[test:courtyard_verify] All Courtyard validation tests PASSED.\n");
    return 0;
}
