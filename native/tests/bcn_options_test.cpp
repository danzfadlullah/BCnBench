// Host unit tests for bcn_options
#include "../bcn_options.hpp"

#include <cassert>
#include <cstdio>

int main() {
    {
        char arg0[] = "BCnBench";
        char* argv[] = { arg0 };
        bcn::Options o = bcn::ParseOptions(1, argv);
        assert(!o.verify);
        assert(!o.quick);
        assert(!o.full);
        assert(!o.legacy);
        assert(o.error == nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--quick";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.quick && o.verify && o.error == nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--full";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.full && o.verify && o.error == nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--formats=BC1_UNORM,BC7_SRGB";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr);
        assert(bcn::FormatEnabled(o, "BC1_UNORM"));
        assert(bcn::FormatEnabled(o, "BC7_SRGB"));
        assert(!bcn::FormatEnabled(o, "BC3_UNORM"));
        assert(!bcn::FormatEnabled(o, "BC1"));
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--legacy";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.legacy && o.error == nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--bogus";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error != nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--formats=BC1";
        char arg2[] = "--full";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.full && o.verify);
        assert(bcn::FormatEnabled(o, "BC1"));
        assert(!bcn::FormatEnabled(o, "BC3"));
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=dx9";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.api == bcn::API_DX9 && !o.verify);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=DX12";
        char arg2[] = "--full";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.api == bcn::API_DX12 && o.full && o.verify);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=vulkan";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error != nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error != nullptr);
    }
    {
        bcn::Options def{};
        assert(!def.force_bc);
        assert(!def.dump_png);
        assert(def.rt_pref == bcn::RT_AUTO);
        assert(std::strcmp(bcn::RtPrefName(def.rt_pref), "auto") == 0);
        char arg0[] = "BCnBench";
        char arg1[] = "--force-bc";
        char arg2[] = "--rt=f16";
        char arg3[] = "--dump-png";
        char* argv[] = { arg0, arg1, arg2, arg3 };
        bcn::Options o = bcn::ParseOptions(4, argv);
        assert(o.error == nullptr && o.force_bc && o.dump_png && o.rt_pref == bcn::RT_F16);
        assert(std::strcmp(bcn::RtPrefName(o.rt_pref), "f16") == 0);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--rt=invalid";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error != nullptr);
    }
    std::printf("PASS: bcn_options_test\n");
    return 0;
}
