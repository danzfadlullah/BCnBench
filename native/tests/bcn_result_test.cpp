// Host unit tests for bcn_result
#include "../bcn_result.hpp"

#include <cassert>
#include <cstdio>
#include <string>

int main() {
    {
        bcn::ResultRow r{};
        r.case_name = "BC5_SNORM_mips9";
        r.fmt = "BC5_SNORM";
        r.vke = "BC5_SNORM_BLOCK";
        r.mode = "shader";
        r.w = 256;
        r.h = 256;
        r.mips = 9;
        r.layers = 1;
        r.raw_min = 0.0f;
        r.raw_max = 1.0f;
        r.max_delta = 0.0118f;
        r.limit = 0.0157f;
        r.ms = 38;
        std::string s = bcn::FormatResult(r);
        assert(s == "RESULT case=BC5_SNORM_mips9 fmt=BC5_SNORM vke=BC5_SNORM_BLOCK size=256x256 mips=9 layers=1 mode=shader raw=0.000..1.000 ok=1 max_delta=0.0118 limit=0.0157 ms=38");
    }
    {
        bcn::ResultRow r{};
        r.case_name = "BC3_subrect";
        r.fmt = "BC3_UNORM";
        r.vke = "BC3_UNORM_BLOCK";
        r.mode = "shader";
        r.w = 64;
        r.h = 64;
        r.mips = 1;
        r.layers = 1;
        r.skipped = true;
        r.reason = "d3d11_no_subrect_update";
        std::string s = bcn::FormatResult(r);
        assert(s.find("skipped=1 reason=d3d11_no_subrect_update") != std::string::npos);
        assert(s.find("ok=") == std::string::npos);
    }
    {
        bcn::ResultRow r{};
        r.case_name = "BC3_array2";
        r.fmt = "BC3_UNORM";
        r.vke = "BC3_UNORM_BLOCK";
        r.mode = "shader";
        r.w = 64;
        r.h = 64;
        r.mips = 1;
        r.layers = 2;
        r.known_limitation = true;
        r.note = "layer0_ok=1";
        r.max_delta = 0.01f;
        r.limit = 0.02f;
        std::string s = bcn::FormatResult(r);
        assert(s.find("known_limitation=first_layer_only note=layer0_ok=1") != std::string::npos);
    }
    {
        bcn::ResultRow r{};
        r.case_name = "BC6H_UF16_1.0";
        r.fmt = "BC6H_UF16";
        r.vke = "BC6H_UFLOAT_BLOCK";
        r.mode = "blockconst";
        r.note = "block_average";
        r.w = 64;
        r.h = 64;
        r.max_delta = 0.0f;
        r.limit = 0.05f;
        std::string s = bcn::FormatResult(r);
        assert(s.find("note=block_average") != std::string::npos);
    }
    {
        std::string sum = bcn::FormatSummary(13, 0, 1, 3, 42);
        assert(sum == "SUMMARY pass=13 fail=0 skipped=1 limited=3 uploads=42 exit=0");
        assert(bcn::ExitCode(0, 0) == 0);
        assert(bcn::ExitCode(2, 0) == 1);
        assert(bcn::ExitCode(0, 1) == 2);
    }
    {
        bcn::ResultRow r{};
        r.case_name = "BC7_UNORM";
        r.fmt = "BC7_UNORM";
        r.vke = "BC7_UNORM_BLOCK";
        r.mode = "shader";
        r.w = 256; r.h = 256;
        r.forced = true;
        r.max_delta = 0.25f;
        r.limit = 0.0235f;
        r.reason = "forced_mismatch";
        std::string s = bcn::FormatResult(r);
        assert(s.find("ok=0") != std::string::npos);
        assert(s.find("forced=1") != std::string::npos);
        // Even with limited > 0, forced failure strictly yields exit=1, and limited alone keeps exit=0
        std::string sumFail = bcn::FormatSummary(5, 1, 0, 2, 10, 0);
        assert(sumFail == "SUMMARY pass=5 fail=1 skipped=0 limited=2 uploads=10 exit=1");
        std::string sumPassLim = bcn::FormatSummary(5, 0, 0, 2, 10, 0);
        assert(sumPassLim == "SUMMARY pass=5 fail=0 skipped=0 limited=2 uploads=10 exit=0");
    }
    {
        bcn::ResultRow r{};
        r.case_name = "aaa_sm65_bindless_cull";
        r.fmt = "SM65_BINDLESS_CULL";
        r.vke = "ExecuteIndirect_AsyncCompute";
        r.mode = "DX12";
        r.w = 256;
        r.h = 256;
        r.not_run = true;
        r.reason = "optional_feature_pending";
        r.note = "fallback_static_root";
        std::string s = bcn::FormatResult(r);
        assert(s.find("not_run=1 reason=optional_feature_pending") != std::string::npos);
        assert(s.find("skipped=") == std::string::npos);
        assert(s.find("ok=") == std::string::npos);
        // not_run rows do not set required_skipped so summary stays exit=0
        assert(bcn::ExitCode(0, 0) == 0);
    }
    std::printf("PASS: bcn_result_test\n");
    return 0;
}
