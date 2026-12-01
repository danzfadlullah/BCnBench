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

    return 0;
}
