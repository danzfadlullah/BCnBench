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
        assert(!o.dump_png);
        assert(o.dump_png_explicit == -1);
        assert(o.error == nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--quick";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.quick && o.verify && o.error == nullptr);
        assert(o.dump_png && o.dump_png_explicit == -1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--full";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.full && o.verify && o.error == nullptr);
        assert(o.dump_png && o.dump_png_explicit == -1);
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
        assert(o.error == nullptr && o.api == bcn::API_VK && !o.verify);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=vk";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.api == bcn::API_VK && !o.verify);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=opengl";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.api == bcn::API_GL && !o.verify);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=gl";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.api == bcn::API_GL && !o.verify);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=invalid";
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
    {
        bcn::Options def{};
        assert(def.scene == bcn::SCENE_CUBE);
        assert(def.present_interval == 0);
        assert(std::strcmp(bcn::SceneTag(bcn::SCENE_CUBE), "cube") == 0);
        assert(std::strcmp(bcn::SceneTag(bcn::SCENE_COURTYARD), "courtyard") == 0);

        char arg0[] = "BCnBench";
        char arg1[] = "--scene=courtyard";
        char arg2[] = "--vsync=1";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.scene == bcn::SCENE_COURTYARD && o.present_interval == 1);

        char arg3[] = "--present-interval=0";
        char arg4[] = "--scene=cube";
        char* argv2[] = { arg0, arg3, arg4 };
        bcn::Options o2 = bcn::ParseOptions(3, argv2);
        assert(o2.error == nullptr && o2.scene == bcn::SCENE_CUBE && o2.present_interval == 0);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--scene=dungeon";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error != nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--present-interval=2";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error != nullptr);
    }
    {
        bcn::Options def{};
        assert(!def.dx12_heavy);
        assert(def.sim.empty());
        assert(bcn::SimPhaseEnabled(def, 0));
        assert(bcn::SimPhaseEnabled(def, 8));

        char arg0[] = "BCnBench";
        char arg1[] = "--api=dx12";
        char arg2[] = "--dx12-heavy";
        char arg3[] = "--sim=phase1,phase7";
        char* argv[] = { arg0, arg1, arg2, arg3 };
        bcn::Options o = bcn::ParseOptions(4, argv);
        assert(o.error == nullptr && o.verify && o.dx12_heavy);
        assert(!bcn::SimPhaseEnabled(o, 0));
        assert(bcn::SimPhaseEnabled(o, 1));
        assert(!bcn::SimPhaseEnabled(o, 3));
        assert(bcn::SimPhaseEnabled(o, 7));
        assert(!bcn::SimPhaseEnabled(o, 8));
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--sim=all";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.verify);
        for (int p = 0; p <= 8; p++) assert(bcn::SimPhaseEnabled(o, p));
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--sim=phase9";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.verify);
        assert(bcn::SimPhaseEnabled(o, 9));
        assert(!bcn::SimPhaseEnabled(o, 8));
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--sim=phase10";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.verify);
        assert(bcn::SimPhaseEnabled(o, 10));
        assert(bcn::IsPanProbePhaseEnabled(o, bcn::API_DX12));
        assert(!bcn::IsPanProbePhaseEnabled(o, bcn::API_DX11));
        assert(!bcn::IsPanProbePhaseEnabled(o, bcn::API_DX9));
        assert(!bcn::SimPhaseEnabled(o, 9));
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--sim=d9_6";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.verify);
        assert(bcn::IsPanProbePhaseEnabled(o, bcn::API_DX9));
        assert(!bcn::IsPanProbePhaseEnabled(o, bcn::API_DX11));
        assert(!bcn::IsPanProbePhaseEnabled(o, bcn::API_DX12));
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--sim=d11_8";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.verify);
        assert(bcn::IsPanProbePhaseEnabled(o, bcn::API_DX11));
        assert(!bcn::IsPanProbePhaseEnabled(o, bcn::API_DX9));
        assert(!bcn::IsPanProbePhaseEnabled(o, bcn::API_DX12));
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--sim=panprobe";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.verify);
        assert(bcn::PanProbePhaseForApi(bcn::API_DX9) == 6);
        assert(bcn::PanProbePhaseForApi(bcn::API_DX11) == 8);
        assert(bcn::PanProbePhaseForApi(bcn::API_DX12) == 10);
        assert(bcn::IsPanProbePhaseEnabled(o, bcn::API_DX9));
        assert(bcn::IsPanProbePhaseEnabled(o, bcn::API_DX11));
        assert(bcn::IsPanProbePhaseEnabled(o, bcn::API_DX12));
        // --sim=panprobe must not enable unrelated phases
        assert(!bcn::SimPhaseEnabled(o, 0));
        assert(!bcn::SimPhaseEnabled(o, 9));
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--verify";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr);
        assert(bcn::IsPanProbePhaseEnabled(o, bcn::API_DX9));
        assert(bcn::IsPanProbePhaseEnabled(o, bcn::API_DX11));
        assert(bcn::IsPanProbePhaseEnabled(o, bcn::API_DX12));
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--quick";
        char arg2[] = "--sim=panprobe";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.quick);
        assert(!bcn::IsPanProbePhaseEnabled(o, bcn::API_DX9));
        assert(!bcn::IsPanProbePhaseEnabled(o, bcn::API_DX11));
        assert(!bcn::IsPanProbePhaseEnabled(o, bcn::API_DX12));
    }
    {
        const char* badSims[] = { "--sim=", "--sim=phase11", "--sim=d9_7", "--sim=d11_9" };
        for (const char* bad : badSims) {
            char arg0[] = "BCnBench";
            char* argv[] = { arg0, const_cast<char*>(bad) };
            bcn::Options o = bcn::ParseOptions(2, argv);
            assert(o.error != nullptr);
        }
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--verify";
        char arg2[] = "--api=all";
        char arg3[] = "--heavy";
        char* argv[] = { arg0, arg1, arg2, arg3 };
        bcn::Options o = bcn::ParseOptions(4, argv);
        assert(o.error == nullptr && o.verify && o.full && o.api_all && o.heavy && o.dx12_heavy);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dxvk-heavy";
        char arg2[] = "--sim=d9_4,d11_7";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.heavy && o.dx12_heavy && o.verify);
        assert(bcn::SimPhaseEnabled(o, 4));
        assert(bcn::SimPhaseEnabled(o, 7));
        assert(!bcn::SimPhaseEnabled(o, 0));
        assert(o.dump_png && o.dump_png_explicit == -1);
    }
    // Default dump_png behavior on verification modes
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--verify";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.verify);
        assert(o.dump_png && o.dump_png_explicit == -1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=all";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.api_all);
        assert(o.dump_png && o.dump_png_explicit == -1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--scene=cube";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && !o.verify);
        assert(!o.dump_png && o.dump_png_explicit == -1);
    }
    // Explicit opt-out on verification modes (--no-dump-png, --dump-png=0, --dump-png=false)
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--verify";
        char arg2[] = "--no-dump-png";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.verify);
        assert(!o.dump_png && o.dump_png_explicit == 0);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--no-dump-png";
        char arg2[] = "--verify";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.verify);
        assert(!o.dump_png && o.dump_png_explicit == 0);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=all";
        char arg2[] = "--no-dump-png";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.api_all);
        assert(!o.dump_png && o.dump_png_explicit == 0);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--no-dump-png";
        char arg2[] = "--api=all";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.api_all);
        assert(!o.dump_png && o.dump_png_explicit == 0);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--verify";
        char arg2[] = "--dump-png=0";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.verify);
        assert(!o.dump_png && o.dump_png_explicit == 0);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png=0";
        char arg2[] = "--api=all";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.api_all);
        assert(!o.dump_png && o.dump_png_explicit == 0);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--quick";
        char arg2[] = "--dump-png=false";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.quick);
        assert(!o.dump_png && o.dump_png_explicit == 0);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png=FALSE";
        char arg2[] = "--full";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.full);
        assert(!o.dump_png && o.dump_png_explicit == 0);
    }
    // Explicit opt-in on non-verification modes
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && !o.verify);
        assert(o.dump_png && o.dump_png_explicit == 1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png=1";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && !o.verify);
        assert(o.dump_png && o.dump_png_explicit == 1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png=true";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && !o.verify);
        assert(o.dump_png && o.dump_png_explicit == 1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--scene=cube";
        char arg2[] = "--dump-png=TRUE";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && !o.verify);
        assert(o.dump_png && o.dump_png_explicit == 1);
    }
    // Order invariance & flag overriding
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--no-dump-png";
        char arg2[] = "--dump-png";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr);
        assert(o.dump_png && o.dump_png_explicit == 1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png";
        char arg2[] = "--no-dump-png";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr);
        assert(!o.dump_png && o.dump_png_explicit == 0);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png=0";
        char arg2[] = "--dump-png=1";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr);
        assert(o.dump_png && o.dump_png_explicit == 1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png=1";
        char arg2[] = "--dump-png=0";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr);
        assert(!o.dump_png && o.dump_png_explicit == 0);
    }
    // Invalid suffix handling
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png=maybe";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error != nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png=abc";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error != nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png=";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error != nullptr);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--dump-png=2";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error != nullptr);
    }
    std::printf("PASS: bcn_options_test\n");
    return 0;
}
