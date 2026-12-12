// Host unit tests for bcn_bench_verify header, case table, and HLSL shader invariants
#include "../bcn_bench_verify.hpp"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

static const bcn::VerifyCase* FindCase(const std::vector<bcn::VerifyCase>& cases, const char* name) {
    for (const auto& c : cases) {
        if (std::string(c.name) == name) return &c;
    }
    return nullptr;
}

int main() {
    // 1. Verify bcn_bench_verify.hpp is free of Windows/D3D11 headers
    {
        std::ifstream f("native/bcn_bench_verify.hpp");
        assert(f.good());
        std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        assert(content.find("<windows.h>") == std::string::npos);
        assert(content.find("<d3d11.h>") == std::string::npos);
        assert(content.find("DXGI_FORMAT") == std::string::npos);
    }
    std::printf("PASS: Header free of Windows/D3D11 types\n");

    // 2. Shader source invariants
    {
        std::string ps = bcn::PsSource();
        assert(ps.find("SampleLevel") != std::string::npos);
        assert(ps.find("nointerpolation") != std::string::npos);
        assert(ps.find("/ size") != std::string::npos);
        assert(ps.find("Texture2DArray") != std::string::npos);
        assert(ps.find("Texture3D") != std::string::npos);
    }
    std::printf("PASS: HLSL shader source invariants\n");

    // 3. VerificationCases baseline, format filter, and Task 6 cases
    {
        auto cases = bcn::VerificationCases(bcn::Options{});
        const auto* bc1 = FindCase(cases, "BC1_UNORM");
        assert(bc1 != nullptr && bc1->fmt == bcn::FMT_BC1 && !bc1->srgb);
        assert(bc1->w == 256 && bc1->h == 256 && bc1->mips == 1 && bc1->layers == 1 && bc1->depth == 1);

        const char* expected[] = {
            "BC1_UNORM", "BC1_SRGB", "BC2_UNORM", "BC2_SRGB",
            "BC3_UNORM", "BC3_SRGB", "BC7_UNORM", "BC7_SRGB",
            "BC4_UNORM", "BC4_SNORM", "BC5_UNORM", "BC5_SNORM",
            "BC1_mips9", "BC1_1x1", "BC1_2x2", "BC1_7x3", "BC1_15x17",
            "BC1_130x66", "BC1_2048", "BC3_array2", "BC1_3d2",
            "BC3_padded_pitch", "BC3_subrect"
        };
        for (const char* name : expected) {
            assert(FindCase(cases, name) != nullptr);
        }

        const auto* mips9 = FindCase(cases, "BC1_mips9");
        assert(mips9->w == 256 && mips9->h == 256 && mips9->mips == 9);
        const auto* arr2 = FindCase(cases, "BC3_array2");
        assert(arr2->w == 64 && arr2->h == 64 && arr2->layers == 2);
        const auto* d3 = FindCase(cases, "BC1_3d2");
        assert(d3->w == 64 && d3->h == 64 && d3->depth == 2);
        const auto* pad = FindCase(cases, "BC3_padded_pitch");
        assert(pad->w == 64 && pad->h == 64 && pad->src_row_pitch_pad == 64);
        const auto* sub = FindCase(cases, "BC3_subrect");
        assert(sub->subrect_skipped);
        assert(std::string(cases.back().name) == "BC1_2048");

        for (const auto& c : cases) {
            assert(c.mips >= 1 && c.mips <= bcn::CalcMaxMips(c.w, c.h));
            if (std::string(c.name).rfind("BC1_", 0) == 0) {
                assert(c.fmt == bcn::FMT_BC1);
                if (std::string(c.name) != "BC1_SRGB") assert(!c.srgb);
            }
        }

        bcn::Options filt{};
        filt.formats = "BC7_UNORM";
        auto fcases = bcn::VerificationCases(filt);
        assert(fcases.size() == 1 && std::string(fcases[0].name) == "BC7_UNORM");

        bcn::Options emptyFilt{};
        emptyFilt.formats = "NO_SUCH_FORMAT";
        assert(bcn::VerificationCases(emptyFilt).empty());

        bcn::Options quick{};
        quick.quick = true;
        auto qcases = bcn::VerificationCases(quick);
        assert(qcases.size() == 4);
    }
    std::printf("PASS: VerificationCases table & filters\n");

    // 4. Relaxed ASTC transcode thresholds & variant naming
    {
        auto nearF = [](float a, float b) { return std::fabs(a - b) < 1e-6f; };
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC4U, 256, 256), 0.02f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC5U, 256, 256), 0.045f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC4S, 256, 256), 0.04f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC5S, 256, 256), 0.085f));

        // Block-aligned BC1 keeps baseline 6/255 (~0.0235); max-composed tiered rules:
        // odd = 0.11 (transcode spikes at pattern discontinuities, non-SNORM), <=64x64 = 10/255, sRGB = 12/255, <=64x64 + sRGB = 16/255, BC4S/SNORM >= 0.04, BC5U = 0.045, BC5S = 0.085
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC1, 256, 256), 6.0f / 255.0f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC1, 256, 256, true), 12.0f / 255.0f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC2, 256, 256, true), 12.0f / 255.0f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC3, 256, 256, true), 12.0f / 255.0f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC7, 256, 256), 6.0f / 255.0f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC7, 256, 256, true), 12.0f / 255.0f));

        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC3, 64, 64, false), 10.0f / 255.0f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC1, 64, 64, false), 10.0f / 255.0f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC1, 64, 64, true), 16.0f / 255.0f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC4S, 64, 64, false), 0.04f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC5S, 64, 64, false), 0.085f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC4S, 7, 3, false), 0.04f));

        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC1, 1, 1), 0.11f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC1, 2, 2), 0.11f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC1, 7, 3), 0.11f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC1, 15, 17), 0.11f));
        assert(nearF(bcn::CaseThreshold(bcn::FMT_BC1, 130, 66), 0.11f));

        assert(nearF(bcn::OddEdgeRingThreshold(bcn::FMT_BC1, 7, 3, false), 0.14f));
        assert(nearF(bcn::OddEdgeRingThreshold(bcn::FMT_BC1, 130, 66, false), 0.14f));

        std::string title = bcn::VariantAppTitle();
        assert(title == "BCn Bench x64" || title == "BCn Bench x32");

        std::string r9   = bcn::VariantResultFilename(bcn::API_DX9);
        std::string r11  = bcn::VariantResultFilename(bcn::API_DX11);
        std::string r12  = bcn::VariantResultFilename(bcn::API_DX12);
        assert(r9 != r11 && r11 != r12 && r9 != r12);
        assert(r9  == "BCnBench_DX9_x64_RESULT.txt"  || r9  == "BCnBench_DX9_x32_RESULT.txt");
        assert(r11 == "BCnBench_DX11_x64_RESULT.txt" || r11 == "BCnBench_DX11_x32_RESULT.txt");
        assert(r12 == "BCnBench_DX12_x64_RESULT.txt" || r12 == "BCnBench_DX12_x32_RESULT.txt");

        std::string rep9  = bcn::VariantReportFilename(bcn::API_DX9);
        std::string rep11 = bcn::VariantReportFilename(bcn::API_DX11);
        std::string rep12 = bcn::VariantReportFilename(bcn::API_DX12);
        assert(rep9 != rep11 && rep11 != rep12 && rep9 != rep12);

        std::string cap9  = bcn::VariantCapsFilename(bcn::API_DX9);
        std::string cap11 = bcn::VariantCapsFilename(bcn::API_DX11);
        std::string cap12 = bcn::VariantCapsFilename(bcn::API_DX12);
        assert(cap9 != cap11 && cap11 != cap12 && cap9 != cap12);

        std::string wt9  = bcn::VariantWindowTitle(bcn::API_DX9);
        std::string wt11 = bcn::VariantWindowTitle(bcn::API_DX11);
        std::string wt12 = bcn::VariantWindowTitle(bcn::API_DX12);
        assert(wt9.find("Direct3D 9") != std::string::npos);
        assert(wt11.find("Direct3D 11") != std::string::npos);
        assert(wt12.find("Direct3D 12") != std::string::npos);
    }
    std::printf("PASS: ASTC thresholds & variant naming\n");

    return 0;
}
