// Host unit tests for bcn_unified_report: engage parser, incremental writer, unified aggregator, and DX9/DX11 offline schemas
#include "../bcn_unified_report.hpp"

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

    // 2. Engage log parser: GPL not supported (DXVM/Mali path)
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
            w.WriteLine("BCn Bench x64 1.0.0 api=dx11 adapter=TestGPU");
            w.WriteLine("RESULT case=sim_d11_phase1_deferred_ctx fmt=DEFERRED_CMDLIST vke=FinishCommandList size=64x64 mips=1 layers=1 mode=dxvk raw=0.000..1.000 ok=1 max_delta=0.0000 limit=0.0200 ms=2");

            // Read while writer is still open to verify incremental flush!
            std::ifstream ifs(tmpPath, std::ios::binary);
            assert(ifs.is_open());
            std::ostringstream oss;
            oss << ifs.rdbuf();
            std::string partial = oss.str();
            assert(partial.find("sim_d11_phase1_deferred_ctx") != std::string::npos);
        }
        std::remove(tmpPath);
    }

    // 5. ParseApiResultText: crashed subprocess mid-run preserves incremental rows
    {
        const std::string partialCrash =
            "BCn Bench x64 1.0.0 api=dx9 adapter=Mali-G615\r\n"
            "RESULT case=sim_d9_phase1_ffp_sm3 fmt=DX9_FFP_SM3 vke=VS30 size=64x64 mips=1 layers=1 mode=dxvk raw=0.000..1.000 ok=1 max_delta=0.0000 limit=0.0200 ms=4\r\n"
            "RESULT case=sim_d9_phase4_dx9ex_intz fmt=DX9EX_INTZ vke=FOURCC_INTZ size=64x64 mips=1 layers=1 mode=dxvk skipped=1 reason=dx9_vendor_format_unsupported\r\n";

        bcn::ParsedApiResult rDx9 = bcn::ParseApiResultText("DX9", partialCrash, true, true, -1073741819);
        assert(rDx9.processDied);
        assert(!rDx9.hasSummary);
        assert(rDx9.pass == 1);
        assert(rDx9.skipped == 1);
        assert(rDx9.adapterName == "Mali-G615");

        const std::string okDx11 =
            "BCn Bench x64 1.0.0 api=dx11 adapter=Mali-G615\r\n"
            "ENGAGE api=dx11 log=1 dxvk_ver=v2.4.1 gpl=not_supported desc_buf=0 config_env=1 dev=Mali-G615\r\n"
            "RESULT case=sim_d11_phase7_pipeline_burst fmt=D3D11_PIPE_BURST vke=ColdWarm size=64x64 mips=1 layers=1 mode=dxvk raw=0.000..1.000 ok=1 max_delta=0.0000 limit=0.0200 note=cold_ms=145,warm_ms=12 ms=158\r\n"
            "SUMMARY pass=15 fail=0 skipped=1 limited=0 uploads=16 exit=0\r\n";
        bcn::ParsedApiResult rDx11 = bcn::ParseApiResultText("DX11", okDx11, true, true, 0);
        assert(!rDx11.processDied);
        assert(rDx11.hasSummary);
        assert(rDx11.pass == 15);

        const std::string okDx12 =
            "BCn Bench x64 1.0.0 api=dx12 adapter=Mali-G615\r\n"
            "RESULT case=sim_phase8_raytracing fmt=RAYTRACING_TIER vke=RaytracingTier size=1x1 mips=1 layers=1 mode=probe skipped=1 reason=raytracing_not_supported\r\n"
            "RESULT case=sim_phase9_wave_ops fmt=WAVE_OPS_SM65 vke=WaveActiveSum size=64x1 mips=1 layers=1 mode=compute not_run=1 reason=dx12_prereq_pending\r\n"
            "SUMMARY pass=70 fail=0 skipped=8 limited=0 uploads=20 exit=0\r\n";
        bcn::ParsedApiResult rDx12 = bcn::ParseApiResultText("DX12", okDx12, true, true, 0);
        assert(!rDx12.processDied);
        assert(rDx12.notRun == 1);

        std::string unified = bcn::FormatUnifiedSuiteReport({ rDx9, rDx11, rDx12 }, "x64", true);
        assert(IsPure7BitAscii(unified));
        assert(unified.find("[DXVK-DX9]") != std::string::npos);
        assert(unified.find("[DXVK-DX11]") != std::string::npos);
        assert(unified.find("[VKD3D-DX12]") != std::string::npos);
        assert(unified.find("FAIL_PROCESS_DIED") != std::string::npos);
        assert(unified.find("PARTIAL_PROCESS_DIED") != std::string::npos);
        assert(unified.find("apis_died=1") != std::string::npos);
        assert(unified.find("exit=1") != std::string::npos);
    }

    // 6. All-passing Unified Report yields ALL_OK / PASS_WITH_INFO_SKIPS and exit=0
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

    // 7. DX9 & DX11 device_unavailable offline schema emitters + --sim filter
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--full";
        char* argv[] = { arg0, arg1 };
        bcn::Options opt = bcn::ParseOptions(2, argv);

        int d9ReqSkip = 0, d9Total = 0;
        bcn::AppendDx9DeviceUnavailableRows(opt, [&](const bcn::ResultRow& r, bool req) {
            d9Total++;
            if (req) d9ReqSkip++;
            assert(r.skipped && r.reason == "device_unavailable");
            assert(IsPure7BitAscii(bcn::FormatResult(r)));
        });
        assert(d9Total == 17);
        assert(d9ReqSkip == 6); // D9-0, D9-1, D9-2 + Courtyard BC1/BC3/BC5 mandatory; D9-3..D9-6 + Courtyard BC7 optional

        int d11ReqSkip = 0, d11Total = 0;
        bcn::AppendDx11DeviceUnavailableRows(opt, [&](const bcn::ResultRow& r, bool req) {
            d11Total++;
            if (req) d11ReqSkip++;
            assert(r.skipped && r.reason == "device_unavailable");
            assert(IsPure7BitAscii(bcn::FormatResult(r)));
        });
        assert(d11Total == 24);
        assert(d11ReqSkip == 9); // D11-0, D11-1, D11-2, D11-3 indirect, D11-6 dynmap + 4 Courtyard rows mandatory

        int glTotal = 0, glCourt = 0, vkTotal = 0, vkCourt = 0;
        bcn::AppendGlDeviceUnavailableRows(opt, [&](const bcn::ResultRow& r, bool req) {
            glTotal++;
            if (r.case_name.rfind("courtyard_bc", 0) == 0) {
                glCourt++;
                assert(!req);
                assert(r.mode == "courtyard");
            }
            assert(r.skipped && r.reason == "device_unavailable");
        });
        bcn::AppendVkDeviceUnavailableRows(opt, [&](const bcn::ResultRow& r, bool req) {
            vkTotal++;
            if (r.case_name.rfind("courtyard_bc", 0) == 0) {
                vkCourt++;
                assert(!req);
                assert(r.mode == "courtyard");
            }
            assert(r.skipped && r.reason == "device_unavailable");
        });
        assert(glTotal == 12 && glCourt == 4);
        assert(vkTotal == 12 && vkCourt == 4);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--sim=d9_4";
        char* argv[] = { arg0, arg1 };
        bcn::Options opt = bcn::ParseOptions(2, argv);
        int cnt = 0;
        bcn::AppendDx9DeviceUnavailableRows(opt, [&](const bcn::ResultRow& r, bool req) {
            cnt++;
            assert(!req); // D9-4 is informational
            assert(r.case_name.find("phase4") != std::string::npos);
        });
        assert(cnt == 3);
    }
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--sim=panprobe";
        char* argv[] = { arg0, arg1 };
        bcn::Options opt = bcn::ParseOptions(2, argv);
        int d9Cnt = 0, d11Cnt = 0;
        bcn::AppendDx9DeviceUnavailableRows(opt, [&](const bcn::ResultRow& r, bool req) {
            d9Cnt++;
            assert(!req);
            assert(r.case_name.rfind("sim_d9_panprobe_", 0) == 0);
        });
        bcn::AppendDx11DeviceUnavailableRows(opt, [&](const bcn::ResultRow& r, bool req) {
            d11Cnt++;
            assert(!req);
            assert(r.case_name.rfind("sim_d11_panprobe_", 0) == 0);
        });
        assert(d9Cnt == 5 && d11Cnt == 7);

        char qArg1[] = "--quick";
        char* qArgv[] = { arg0, qArg1 };
        bcn::Options qOpt = bcn::ParseOptions(2, qArgv);
        int qPp9 = 0, qPp11 = 0;
        bcn::AppendDx9DeviceUnavailableRows(qOpt, [&](const bcn::ResultRow& r, bool) {
            if (r.case_name.find("panprobe") != std::string::npos) qPp9++;
        });
        bcn::AppendDx11DeviceUnavailableRows(qOpt, [&](const bcn::ResultRow& r, bool) {
            if (r.case_name.find("panprobe") != std::string::npos) qPp11++;
        });
        assert(qPp9 == 0 && qPp11 == 0);

        const std::string ppResult =
            "BCn Bench x64 1.0.0 api=dx11 arch=x64 adapter=Mali-G615 mode=full rt=auto\r\n"
            "RESULT case=sim_d11_panprobe_draw_params fmt=PP_DRAW_PARAMS vke=BaseVertex_StartInst w=64 h=64 mips=1 layers=1 mode=dxvk raw_min=0.0000 raw_max=1.0000 max_delta=0.0000 limit=0.0400 ok=1 ms=2 note=inst_base\r\n"
            "RESULT case=sim_d11_panprobe_bc_perf fmt=PP_BC_PERF vke=MipChain_ColdWarmBC w=64 h=64 mips=7 layers=1 mode=dxvk raw_min=0.0000 raw_max=1.0000 max_delta=0.0110 limit=0.0400 ok=1 ms=5 note=cold_3ms_warm_1ms\r\n"
            "SUMMARY pass=2 fail=0 skipped=0 limited=0 uploads=2 exit=0\r\n";
        bcn::ParsedApiResult p11 = bcn::ParseApiResultText("DX11", ppResult, true, true, 0);
        assert(p11.panprobeNote.find("draw_params=PASS(2ms)") != std::string::npos);
        assert(p11.panprobeNote.find("bc_perf=PASS(5ms)") != std::string::npos);
        std::string unifiedPp = bcn::FormatUnifiedSuiteReport({ p11 }, "x64", false);
        assert(IsPure7BitAscii(unifiedPp));
        assert(unifiedPp.find("PanProbe  : draw_params=PASS(2ms) bc_perf=PASS(5ms)\r\n") != std::string::npos);

        const std::string courtResult =
            "BCn Bench x64 1.0.0 api=dx9 arch=x64 adapter=Mali-G615 mode=full rt=auto\r\n"
            "RESULT case=courtyard_bc1 fmt=BC1_UNORM vke=BC1_RGBA_UNORM_BLOCK size=256x256 mips=1 layers=1 mode=courtyard raw=0.020..0.960 ok=1 max_delta=0.0190 limit=0.0600 ms=14\r\n"
            "RESULT case=courtyard_bc3 fmt=BC3_UNORM vke=BC3_UNORM_BLOCK size=256x256 mips=1 layers=1 mode=courtyard raw=0.020..0.960 ok=0 max_delta=0.1200 limit=0.0600 reason=courtyard_delta_exceeded ms=18\r\n"
            "RESULT case=courtyard_bc7 fmt=BC7_UNORM vke=BC7_UNORM_BLOCK size=256x256 mips=1 layers=1 mode=courtyard skipped=1 reason=dx9_unsupported_format\r\n"
            "SUMMARY pass=1 fail=1 skipped=1 limited=0 uploads=3 exit=1\r\n";
        bcn::ParsedApiResult pCourt = bcn::ParseApiResultText("DX9", courtResult, true, true, 1);
        assert(pCourt.courtyardNote.find("bc1=PASS(14ms,0.0190)") != std::string::npos);
        assert(pCourt.courtyardNote.find("bc3=FAIL(courtyard_delta_exceeded,18ms,0.1200)") != std::string::npos);
        assert(pCourt.courtyardNote.find("bc7=SKIP(dx9_unsupported_format)") != std::string::npos);
        std::string unifiedCourt = bcn::FormatUnifiedSuiteReport({ pCourt }, "x64", false);
        assert(IsPure7BitAscii(unifiedCourt));
        assert(unifiedCourt.find("Courtyard : bc1=PASS(14ms,0.0190) bc3=FAIL(courtyard_delta_exceeded,18ms,0.1200) bc7=SKIP(dx9_unsupported_format)\r\n") != std::string::npos);
    }

    // 8. Bug 1 regression: multi-word adapter names are preserved intact in RESULT -> Unified Report
    {
        const std::string multiWordDx12 =
            "BCn Bench x64 1.0.0 api=dx12 arch=x64 adapter=DXVM(Mali-G615 MC2) 0.5.10 mode=full rt=auto heavy=1\r\n"
            "SUMMARY pass=20 fail=0 skipped=4 limited=0 uploads=10 exit=0\r\n";
        bcn::ParsedApiResult r12 = bcn::ParseApiResultText("DX12", multiWordDx12, true, true, 0);
        assert(r12.adapterName == "DXVM(Mali-G615 MC2) 0.5.10");

        const std::string multiWordNv =
            "BCn Bench x64 1.0.0 api=dx11 arch=x64 adapter=NVIDIA GeForce RTX 4090 mode=quick rt=auto\r\n"
            "SUMMARY pass=4 fail=0 skipped=0 limited=0 uploads=4 exit=0\r\n";
        bcn::ParsedApiResult r11 = bcn::ParseApiResultText("DX11", multiWordNv, true, true, 0);
        assert(r11.adapterName == "NVIDIA GeForce RTX 4090");

        const std::string quotedAdapter =
            "BCn Bench x64 1.0.0 api=dx9 arch=x64 adapter=\"AMD Radeon RX 7900 XTX\" mode=full rt=auto\r\n"
            "SUMMARY pass=10 fail=0 skipped=0 limited=0 uploads=10 exit=0\r\n";
        bcn::ParsedApiResult r9 = bcn::ParseApiResultText("DX9", quotedAdapter, true, true, 0);
        assert(r9.adapterName == "AMD Radeon RX 7900 XTX");

        std::string unified = bcn::FormatUnifiedSuiteReport({ r9, r11, r12 }, "x64", true);
        assert(IsPure7BitAscii(unified));
        assert(unified.find("Adapter   : DXVM(Mali-G615 MC2) 0.5.10\r\n") != std::string::npos);
        assert(unified.find("Adapter   : NVIDIA GeForce RTX 4090\r\n") != std::string::npos);
        assert(unified.find("Adapter   : AMD Radeon RX 7900 XTX\r\n") != std::string::npos);
    }

    // 9. Bug 2 regression: strict "DXVK: v<digit>" match ignores "dxvk: Using ..." and prioritizes dxgi.log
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
        // Prioritize dxgi.log before d3d11.log and verify merged fields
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

    // 10. Bug 3 regression: DX9 non-4px-aligned BCn CreateTexture rejection is informational skip, never FAIL
    {
        const int oddDims[5][2] = { {1, 1}, {2, 2}, {7, 3}, {15, 17}, {130, 66} };
        for (const auto& d : oddDims) {
            bcn::ResultRow r{};
            r.case_name = "BC1_odd";
            r.fmt = "BC1_UNORM";
            r.vke = "BC1_RGBA_UNORM_BLOCK";
            r.w = d[0];
            r.h = d[1];
            r.mode = "shader";
            bool classified = bcn::TryClassifyDx9Non4pxBcSkip(d[0], d[1], r);
            assert(classified);
            assert(r.skipped);
            assert(!r.known_limitation);
            assert(r.reason == "dx9_non_4px_bcn_unsupported");
            std::string formatted = bcn::FormatResult(r);
            assert(IsPure7BitAscii(formatted));
            assert(formatted.find("skipped=1 reason=dx9_non_4px_bcn_unsupported") != std::string::npos);
            assert(formatted.find("ok=0") == std::string::npos);
        }

        // Multiple-of-4 failure must NOT be classified as non-4px skip
        bcn::ResultRow aligned{};
        assert(!bcn::TryClassifyDx9Non4pxBcSkip(256, 256, aligned));
        assert(!aligned.skipped);
    }

    std::printf("PASS: bcn_unified_report_test\n");
    return 0;
}
