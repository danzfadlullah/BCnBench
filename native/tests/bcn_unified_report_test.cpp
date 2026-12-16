// Host unit tests for bcn_unified_report: engage parser, incremental writer, unified aggregator, and real-game unavailable schemas
#include "../bcn_unified_report.hpp"
#include "../bcn_bench_verify.hpp"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static bool IsPure7BitAscii(const std::string& s) {
    for (unsigned char c : s) {
        if (c < 0x20 && c != '\r' && c != '\n' && c != '\t') return false;
        if (c > 0x7E) return false;
    }
    return true;
}

int main() {
    // 1. Engage log parser: GPL supported + config env + descriptorBuffer=1
    {
        const std::string logGpl =
            "info:  DXVK: v2.4.1\n"
            "info:  Found config env: dxvk.enableGraphicsPipelineLibrary=True\n"
            "info:  Adapter: NVIDIA GeForce RTX 4090\n"
            "info:  Graphics pipeline libraries supported\n"
            "info:  VK_EXT_descriptor_buffer: 1\n";
        bcn::DxvkEngageInfo info = bcn::ParseDxvkEngageLogText(logGpl, true);
        assert(info.logFound);
        assert(info.dxvkVersion == "v2.4.1");
        assert(info.foundConfigEnv);
        assert(info.gplStatus == "supported");
        assert(info.descriptorBufferStatus == "1");
        assert(info.deviceName == "NVIDIA_GeForce_RTX_4090");
        std::string line = bcn::FormatEngageResultComment("dx11", info);
        assert(IsPure7BitAscii(line));
        assert(line.find("gpl=supported") != std::string::npos);
        assert(line.find("config_env=1") != std::string::npos);
    }

    // 2. Engage log parser: GPL not supported
    {
        const std::string logNoGpl =
            "info:  DXVK: v2.3.1\n"
            "info:  Device Name: Mali-G615\n"
            "info:  Graphics pipeline libraries not supported\n"
            "info:  descriptorBuffer: 0\n";
        bcn::DxvkEngageInfo info = bcn::ParseDxvkEngageLogText(logNoGpl, true);
        assert(info.dxvkVersion == "v2.3.1");
        assert(info.gplStatus == "not_supported");
        assert(info.descriptorBufferStatus == "0");
        assert(!info.foundConfigEnv);
        assert(info.deviceName == "Mali-G615");
    }

    // 3. Engage log parser: missing log
    {
        bcn::DxvkEngageInfo info = bcn::ParseDxvkEngageLogFile("/tmp/nonexistent_dxvk_log_xyz.log");
        assert(!info.logFound);
        assert(info.dxvkVersion == "unknown");
        assert(info.gplStatus == "unknown");
        assert(info.descriptorBufferStatus == "unknown");
        std::string line = bcn::FormatEngageResultComment("dx9", info);
        assert(IsPure7BitAscii(line));
        assert(line.find("log=0") != std::string::npos);
    }

    // 4. IncrementalResultWriter flushes immediately before Close()
    {
        const char* tmpPath = "/tmp/bcn_inc_test_result.txt";
        {
            bcn::IncrementalResultWriter w;
            assert(w.Open(tmpPath));
            w.WriteLine("BCnBench x64 api=dx11 adapter=TestGPU");
            w.WriteLine("RESULT case=naruto_celramp_bc7 fmt=BC7_UNORM vke=BC7_CelRampLUT_HeroToon size=256x256 mips=1 layers=1 mode=DX11 raw=0.040..0.980 ok=1 max_delta=0.0110 limit=0.0500 ms=14");

            std::ifstream ifs(tmpPath, std::ios::binary);
            assert(ifs.is_open());
            std::ostringstream oss;
            oss << ifs.rdbuf();
            std::string partial = oss.str();
            assert(partial.find("naruto_celramp_bc7") != std::string::npos);
        }
        std::remove(tmpPath);
    }

    // 5. ParseApiResultText across all 5 game engines + crashed subprocess handling
    {
        const std::string partialCrash =
            "BCnBench x64 api=dx9 adapter=Mali-G615\r\n"
            "RESULT case=nfsmw_carpaint_bc1 fmt=BC1_UNORM vke=DXT1_CarPaint_Cubemap size=256x256 mips=1 layers=1 mode=DX9 raw=0.020..0.950 ok=1 max_delta=0.0180 limit=0.0600 ms=12\r\n"
            "RESULT case=nfsmw_livery_bc7 fmt=BC7_UNORM vke=DX9_NO_BC7_STRUCTURAL size=256x256 mips=1 layers=1 mode=DX9 skipped=1 reason=dx9_no_bc7\r\n";

        bcn::ParsedApiResult rDx9 = bcn::ParseApiResultText("DX9", partialCrash, true, true, -1073741819);
        assert(rDx9.processDied);
        assert(!rDx9.hasSummary);
        assert(rDx9.pass == 1);
        assert(rDx9.skipped == 1);
        assert(rDx9.adapterName == "Mali-G615");
        assert(rDx9.gameTitle.find("NFS: Most Wanted") != std::string::npos);

        const std::string okDx11 =
            "BCnBench x64 api=dx11 adapter=Mali-G615\r\n"
            "ENGAGE api=dx11 log=1 dxvk_ver=v2.4.1 gpl=not_supported desc_buf=0 config_env=1 dev=Mali-G615\r\n"
            "RESULT case=naruto_fl11_1_outline fmt=FL11_1_OUTLINE vke=InvertedHull_PCFShadow size=256x256 mips=1 layers=1 mode=DX11 raw=0.000..1.000 ok=1 max_delta=0.0000 limit=0.0500 ms=6\r\n"
            "RESULT case=naruto_celramp_bc7 fmt=BC7_UNORM vke=BC7_CelRampLUT_HeroToon size=256x256 mips=1 layers=1 mode=DX11 raw=0.040..0.980 ok=1 max_delta=0.0110 limit=0.0500 ms=15\r\n"
            "SUMMARY pass=2 fail=0 skipped=0 limited=0 uploads=2 exit=0\r\n";
        bcn::ParsedApiResult rDx11 = bcn::ParseApiResultText("DX11", okDx11, true, true, 0);
        assert(!rDx11.processDied);
        assert(rDx11.hasSummary);
        assert(rDx11.pass == 2);
        assert(rDx11.featuresNote.find("naruto_fl11_1_outline=PASS(6ms)") != std::string::npos);
        assert(rDx11.gameDigestNote.find("naruto_celramp_bc7=PASS(15ms,0.0110)") != std::string::npos);

        const std::string okVk =
            "BCnBench x64 api=vk adapter=RADV POLARIS10\r\n"
            "RESULT case=doom_et_dynamic_rendering fmt=VK_DYNAMIC_RENDERING vke=KHR_DynamicRendering size=256x256 mips=1 layers=1 mode=VK skipped=1 reason=fallback_vk_renderpass\r\n"
            "RESULT case=doom_et_plasma_bc6h fmt=BC6H_UF16 vke=BC6H_ArgentPlasma_HDR size=256x256 mips=1 layers=1 mode=VK raw=0.010..0.990 ok=0 max_delta=0.1400 limit=0.0800 reason=game_delta_exceeded ms=21\r\n"
            "SUMMARY pass=0 fail=1 skipped=1 limited=0 uploads=1 exit=1\r\n";
        bcn::ParsedApiResult rVk = bcn::ParseApiResultText("VK", okVk, true, true, 1);
        assert(!rVk.processDied);
        assert(rVk.layerName == "Native-VK");
        assert(rVk.gameTitle.find("DOOM Eternal") != std::string::npos);
        assert(rVk.featuresNote.find("doom_et_dynamic_rendering=SKIP(fallback_vk_renderpass)") != std::string::npos);
        assert(rVk.gameDigestNote.find("doom_et_plasma_bc6h=FAIL(game_delta_exceeded,21ms,0.1400)") != std::string::npos);

        const std::string okGl =
            "BCnBench x64 api=gl adapter=Mesa_GL45\r\n"
            "RESULT case=doom16_azdo_dsa_mdi fmt=GL45_AZDO_DSA_MDI vke=DSA_PersistentMap_MDI size=256x256 mips=1 layers=1 mode=GL raw=0.000..1.000 ok=1 max_delta=0.0000 limit=0.0500 ms=9\r\n"
            "RESULT case=doom16_uac_pbr_bc7 fmt=BC7_UNORM vke=BPTC_UNORM_MegaTex_PBR size=256x256 mips=1 layers=1 mode=GL raw=0.030..0.960 ok=1 max_delta=0.0130 limit=0.0500 ms=11\r\n"
            "SUMMARY pass=2 fail=0 skipped=0 limited=0 uploads=2 exit=0\r\n";
        bcn::ParsedApiResult rGl = bcn::ParseApiResultText("GL", okGl, true, true, 0);
        assert(rGl.layerName == "Native-GL");
        assert(rGl.gameTitle.find("DOOM (2016)") != std::string::npos);
        assert(rGl.featuresNote.find("doom16_azdo_dsa_mdi=PASS(9ms)") != std::string::npos);
        assert(rGl.gameDigestNote.find("doom16_uac_pbr_bc7=PASS(11ms,0.0130)") != std::string::npos);

        std::string unified = bcn::FormatUnifiedSuiteReport({ rDx9, rDx11, rVk, rGl }, "x64", false);
        assert(IsPure7BitAscii(unified));
        assert(unified.find("[DXVK-DX9]") != std::string::npos);
        assert(unified.find("[DXVK-DX11]") != std::string::npos);
        assert(unified.find("[Native-VK]") != std::string::npos);
        assert(unified.find("[Native-GL]") != std::string::npos);
        assert(unified.find("Features  :") != std::string::npos);
        assert(unified.find("GamePasses:") != std::string::npos);
        assert(unified.find("FAIL_PROCESS_DIED") != std::string::npos);
        assert(unified.find("PARTIAL_PROCESS_DIED") != std::string::npos);
        assert(unified.find("apis_died=1") != std::string::npos);
        assert(unified.find("exit=1") != std::string::npos);
    }

    // 6. All-passing Unified Report yields PASS_WITH_INFO_SKIPS / exit=0
    {
        const std::string okRow = "SUMMARY pass=10 fail=0 skipped=2 limited=0 uploads=8 exit=0\r\n";
        bcn::ParsedApiResult a = bcn::ParseApiResultText("DX9", okRow, true, true, 0);
        bcn::ParsedApiResult b = bcn::ParseApiResultText("DX11", okRow, true, true, 0);
        bcn::ParsedApiResult c = bcn::ParseApiResultText("DX12", okRow, true, true, 0);
        std::string unified = bcn::FormatUnifiedSuiteReport({ a, b, c }, "x64", false);
        assert(IsPure7BitAscii(unified));
        assert(unified.find("PASS_WITH_INFO_SKIPS") != std::string::npos);
        assert(unified.find("UNIFIED_SUMMARY pass=30 fail=0 skipped=6 not_run=0 apis_run=3 apis_died=0 exit=0") != std::string::npos);
    }

    // 7. AppendGameUnavailableRows across all 5 APIs (--full, --quick, --formats=)
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--full";
        char* argv[] = { arg0, arg1 };
        bcn::Options opt = bcn::ParseOptions(2, argv);

        struct ExpectCounts { bcn::GraphicsApi api; int total; int required; };
        const ExpectCounts kFullExpect[] = {
            { bcn::API_DX9,  5, 2 }, // BC1 & BC3 required; SM3, BC5, BC7 optional/informational
            { bcn::API_DX11, 5, 4 }, // BC1/3/5/7 required; FL11_1 optional
            { bcn::API_DX12, 7, 5 }, // BC1/3/5/6H/7 required; SM65 & EnhancedBarriers optional
            { bcn::API_GL,   6, 0 }, // Optional info skips when GL unavailable
            { bcn::API_VK,   7, 0 }, // Optional info skips when VK unavailable
        };
        for (const auto& exp : kFullExpect) {
            int tot = 0, reqCnt = 0;
            bcn::AppendGameUnavailableRows(exp.api, opt, [&](const bcn::ResultRow& r, bool req) {
                tot++;
                if (req) reqCnt++;
                assert(r.skipped && r.reason == "device_unavailable");
                assert(IsPure7BitAscii(bcn::FormatResult(r)));
            });
            assert(tot == exp.total);
            assert(reqCnt == exp.required);
        }

        char qArg1[] = "--quick";
        char* qArgv[] = { arg0, qArg1 };
        bcn::Options qOpt = bcn::ParseOptions(2, qArgv);
        int q12Tot = 0;
        bcn::AppendGameUnavailableRows(bcn::API_DX12, qOpt, [&](const bcn::ResultRow& r, bool) {
            q12Tot++;
            assert(r.skipped);
        });
        assert(q12Tot == 4); // BC1, BC3, BC5, BC7 (no BC6H or optional features in quick mode)

        char fArg1[] = "--formats=BC1_UNORM,BC7_UNORM";
        char* fArgv[] = { arg0, fArg1 };
        bcn::Options fOpt = bcn::ParseOptions(2, fArgv);
        int f11Tot = 0;
        bcn::AppendGameUnavailableRows(bcn::API_DX11, fOpt, [&](const bcn::ResultRow& r, bool) {
            f11Tot++;
            assert(r.fmt == "BC1_UNORM" || r.fmt == "BC7_UNORM");
        });
        assert(f11Tot == 2);
    }

    // 8. Multi-word adapter name preservation in RESULT -> Unified Report
    {
        const std::string multiWordDx12 =
            "BCnBench x64 api=dx12 arch=x64 adapter=DXVM(Mali-G615 MC2) 0.5.10 mode=full\r\n"
            "SUMMARY pass=7 fail=0 skipped=0 limited=0 uploads=5 exit=0\r\n";
        bcn::ParsedApiResult r12 = bcn::ParseApiResultText("DX12", multiWordDx12, true, true, 0);
        assert(r12.adapterName == "DXVM(Mali-G615 MC2) 0.5.10");

        const std::string multiWordNv =
            "BCnBench x64 api=dx11 arch=x64 adapter=NVIDIA GeForce RTX 4090 mode=quick\r\n"
            "SUMMARY pass=4 fail=0 skipped=0 limited=0 uploads=4 exit=0\r\n";
        bcn::ParsedApiResult r11 = bcn::ParseApiResultText("DX11", multiWordNv, true, true, 0);
        assert(r11.adapterName == "NVIDIA GeForce RTX 4090");

        const std::string quotedAdapter =
            "BCnBench x64 api=dx9 arch=x64 adapter=\"AMD Radeon RX 7900 XTX\" mode=full\r\n"
            "SUMMARY pass=4 fail=0 skipped=1 limited=0 uploads=4 exit=0\r\n";
        bcn::ParsedApiResult r9 = bcn::ParseApiResultText("DX9", quotedAdapter, true, true, 0);
        assert(r9.adapterName == "AMD Radeon RX 7900 XTX");

        std::string unified = bcn::FormatUnifiedSuiteReport({ r9, r11, r12 }, "x64", true);
        assert(IsPure7BitAscii(unified));
        assert(unified.find("Adapter   : DXVM(Mali-G615 MC2) 0.5.10\r\n") != std::string::npos);
        assert(unified.find("Adapter   : NVIDIA GeForce RTX 4090\r\n") != std::string::npos);
        assert(unified.find("Adapter   : AMD Radeon RX 7900 XTX\r\n") != std::string::npos);
    }

    // 9. Strict "DXVK: v<digit>" match & prioritized dxgi.log + d3d11.log merge
    {
        const std::string noisyLog =
            "info:  dxvk: Using DXVK_CONFIG environment variable\n"
            "info:  DXVK: Using built-in defaults\n"
            "info:  DXVK: v2.4.1-32-gdeadbeef\n"
            "info:  Found device: DXVM(Mali-G615 MC2) 0.5.10\n";
        bcn::DxvkEngageInfo info = bcn::ParseDxvkEngageLogText(noisyLog, true);
        assert(info.logFound);
        assert(info.dxvkVersion == "v2.4.1-32-gdeadbeef");
        assert(info.deviceName == "DXVM(Mali-G615_MC2)_0.5.10");

        const char* dxgiPath = "/tmp/bcn_test_dxgi.log";
        const char* d3d11Path = "/tmp/bcn_test_d3d11.log";
        {
            std::ofstream f1(dxgiPath, std::ios::binary);
            f1 << "info:  DXVK: v2.5.1\ninfo:  Found device: DXVM(Mali-G615 MC2) 0.5.10\n";
            std::ofstream f2(d3d11Path, std::ios::binary);
            f2 << "info:  DXVK: Using DXVK_CONFIG\n"
               << "info:  Effective configuration:\n"
               << "info:  Graphics pipeline libraries not supported\n"
               << "info:  VK_EXT_descriptor_buffer: 0\n";
        }
        bcn::DxvkEngageInfo merged = bcn::CollectDxvkEngageInfoFromPaths({ dxgiPath, d3d11Path });
        assert(merged.logFound);
        assert(merged.dxvkVersion == "v2.5.1");
        assert(merged.deviceName == "DXVM(Mali-G615_MC2)_0.5.10");
        assert(merged.gplStatus == "not_supported");
        assert(merged.descriptorBufferStatus == "0");
        assert(merged.foundConfigEnv);
        std::remove(dxgiPath);
        std::remove(d3d11Path);
    }

    std::printf("PASS: bcn_unified_report_test\n");
    return 0;
}
