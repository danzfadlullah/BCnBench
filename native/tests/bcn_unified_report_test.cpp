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
        assert(d9Total == 8);
        assert(d9ReqSkip == 3); // D9-0, D9-1, D9-2 mandatory; D9-3/D9-4/D9-5 optional/info

        int d11ReqSkip = 0, d11Total = 0;
        bcn::AppendDx11DeviceUnavailableRows(opt, [&](const bcn::ResultRow& r, bool req) {
            d11Total++;
            if (req) d11ReqSkip++;
            assert(r.skipped && r.reason == "device_unavailable");
            assert(IsPure7BitAscii(bcn::FormatResult(r)));
        });
        assert(d11Total == 10);
        assert(d11ReqSkip == 5); // D11-0, D11-1, D11-2, D11-3 indirect, D11-6 dynmap mandatory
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

    std::printf("PASS: bcn_unified_report_test\n");
    return 0;
}
