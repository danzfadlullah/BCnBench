// Host unit tests for bcn_options (Real-Game Single-Button Suite CLI & API Mapping)
#include "../bcn_options.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

int main() {
    // 1. Default invocation (no args)
    {
        char arg0[] = "BCnBench";
        char* argv[] = { arg0 };
        bcn::Options o = bcn::ParseOptions(1, argv);
        assert(!o.verify);
        assert(!o.quick);
        assert(!o.full);
        assert(!o.gui);
        assert(!o.api_explicit);
        assert(!o.api_all);
        assert(o.api == bcn::API_DX11);
        assert(!o.force_bc);
        assert(!o.dump_png);
        assert(o.dump_png_explicit == -1);
        assert(o.clean_cache);
        assert(o.error == nullptr);
    }

    // 2. --quick, --full, --verify, and --gui overrides
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--quick";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.quick && o.verify && !o.full && o.error == nullptr);
        assert(o.dump_png && o.dump_png_explicit == -1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--full";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.full && o.verify && !o.quick && o.error == nullptr);
        assert(o.dump_png && o.dump_png_explicit == -1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--verify";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.full && o.verify && !o.quick && o.error == nullptr);
        assert(o.dump_png && o.dump_png_explicit == -1);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=dx12";
        char arg2[] = "--gui";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.gui && !o.verify && o.api == bcn::API_DX12 && o.api_explicit);
        assert(!o.dump_png);
    }

    // 3. API parsing & display/game metadata helpers
    {
        assert(std::string(bcn::ApiTag(bcn::API_DX9))  == "DX9");
        assert(std::string(bcn::ApiTag(bcn::API_DX11)) == "DX11");
        assert(std::string(bcn::ApiTag(bcn::API_DX12)) == "DX12");
        assert(std::string(bcn::ApiTag(bcn::API_GL))   == "GL");
        assert(std::string(bcn::ApiTag(bcn::API_VK))   == "VK");

        assert(std::string(bcn::ApiDisplayName(bcn::API_DX9))  == "Direct3D 9");
        assert(std::string(bcn::ApiDisplayName(bcn::API_DX11)) == "Direct3D 11");
        assert(std::string(bcn::ApiDisplayName(bcn::API_DX12)) == "Direct3D 12");
        assert(std::string(bcn::ApiDisplayName(bcn::API_GL))   == "OpenGL");
        assert(std::string(bcn::ApiDisplayName(bcn::API_VK))   == "Vulkan");

        assert(std::string(bcn::GameTitleForApi(bcn::API_DX9)).find("NFS") != std::string::npos);
        assert(std::string(bcn::GameTitleForApi(bcn::API_DX11)).find("Naruto") != std::string::npos);
        assert(std::string(bcn::GameTitleForApi(bcn::API_DX12)).find("AAA") != std::string::npos);
        assert(std::string(bcn::GameTitleForApi(bcn::API_GL)).find("DOOM (2016)") != std::string::npos);
        assert(std::string(bcn::GameTitleForApi(bcn::API_VK)).find("DOOM Eternal") != std::string::npos);

        assert(std::string(bcn::GameTagForApi(bcn::API_DX9))  == "nfsmw");
        assert(std::string(bcn::GameTagForApi(bcn::API_DX11)) == "naruto");
        assert(std::string(bcn::GameTagForApi(bcn::API_DX12)) == "aaa_dx12");
        assert(std::string(bcn::GameTagForApi(bcn::API_GL))   == "doom2016");
        assert(std::string(bcn::GameTagForApi(bcn::API_VK))   == "doom_eternal");

        const struct { const char* flag; bcn::GraphicsApi exp; } kCases[] = {
            { "--api=dx9",      bcn::API_DX9  },
            { "--api=d3d9",     bcn::API_DX9  },
            { "--api=dx11",     bcn::API_DX11 },
            { "--api=d3d11",    bcn::API_DX11 },
            { "--api=DX12",     bcn::API_DX12 },
            { "--api=d3d12",    bcn::API_DX12 },
            { "--api=gl",       bcn::API_GL   },
            { "--api=opengl",   bcn::API_GL   },
            { "--api=opengl32", bcn::API_GL   },
            { "--api=vk",       bcn::API_VK   },
            { "--api=vulkan",   bcn::API_VK   },
        };
        for (const auto& c : kCases) {
            char arg0[] = "BCnBench";
            char* argv[] = { arg0, const_cast<char*>(c.flag) };
            bcn::Options o = bcn::ParseOptions(2, argv);
            assert(o.error == nullptr);
            assert(o.api == c.exp && o.api_explicit && !o.api_all);
            assert(o.verify && o.full);
        }

        char arg0[] = "BCnBench";
        char arg1[] = "--api=all";
        char* argv[] = { arg0, arg1 };
        bcn::Options o = bcn::ParseOptions(2, argv);
        assert(o.error == nullptr && o.api_all && o.api_explicit && o.verify && o.full && o.dump_png);
    }

    // 4. --formats= filtering & --force-bc
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--formats=BC1_UNORM, naruto_celramp_bc7 ";
        char arg2[] = "--force-bc";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.verify && o.full && o.force_bc);
        assert(bcn::FormatEnabled(o, "bc1_unorm"));
        assert(bcn::FormatEnabled(o, "naruto_celramp_bc7"));
        assert(!bcn::FormatEnabled(o, "BC3_UNORM"));
        assert(!bcn::FormatEnabled(o, "BC1"));
    }

    // 5. --clean-cache options
    {
        char arg0[] = "BCnBench";
        const char* offFlags[] = { "--clean-cache=off", "--clean-cache=0", "--clean-cache=false", "--clean-cache=no" };
        for (const char* f : offFlags) {
            char* argv[] = { arg0, const_cast<char*>(f) };
            bcn::Options o = bcn::ParseOptions(2, argv);
            assert(o.error == nullptr && !o.clean_cache);
        }
        char arg1[] = "--clean-cache=off";
        char arg2[] = "--clean-cache";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options o = bcn::ParseOptions(3, argv);
        assert(o.error == nullptr && o.clean_cache);
    }

    // 6. --dump-png / --no-dump-png order invariance and explicit overrides
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--verify";
        char arg2[] = "--no-dump-png";
        char* argv1[] = { arg0, arg1, arg2 };
        bcn::Options o1 = bcn::ParseOptions(3, argv1);
        assert(o1.error == nullptr && !o1.dump_png && o1.dump_png_explicit == 0);

        char arg3[] = "--dump-png=1";
        char* argv2[] = { arg0, arg3 };
        bcn::Options o2 = bcn::ParseOptions(2, argv2);
        assert(o2.error == nullptr && !o2.verify && o2.dump_png && o2.dump_png_explicit == 1);

        char arg4[] = "--dump-png=0";
        char* argv3[] = { arg0, arg3, arg4 };
        bcn::Options o3 = bcn::ParseOptions(3, argv3);
        assert(o3.error == nullptr && !o3.dump_png && o3.dump_png_explicit == 0);
    }

    // 7. Invalid / retired flags must strictly report an error
    {
        const char* badFlags[] = {
            "--bogus",
            "--api=invalid",
            "--api=",
            "--formats=",
            "--dump-png=maybe",
            "--dump-png=",
            "--legacy",
            "--scene=courtyard",
            "--sim=panprobe",
            "--heavy"
        };
        for (const char* bad : badFlags) {
            char arg0[] = "BCnBench";
            char* argv[] = { arg0, const_cast<char*>(bad) };
            bcn::Options o = bcn::ParseOptions(2, argv);
            assert(o.error != nullptr);
        }
    }

    std::printf("PASS: bcn_options_test\n");
    return 0;
}
