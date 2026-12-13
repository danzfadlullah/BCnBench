// Host unit tests for DX12 simulation Caps, DXIL bytecode blobs, device_unavailable schema,
// --sim x --formats intersection, and 7-bit ASCII log invariant
#include "../bcn_dx12_dxil.hpp"
#include "../bcn_dx12_sim.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

static void AssertAsciiOnly(const std::string& text) {
    for (unsigned char ch : text) {
        bool allowed = (ch == '\r' || ch == '\n' || ch == '\t' || (ch >= 0x20 && ch <= 0x7E));
        assert(allowed && "RESULT and Caps output must stay strictly 7-bit ASCII");
    }
}

int main() {
    // 1. Validate precompiled SM 6.5 DXIL container bytecode blobs
    {
        assert(bcn::ValidateDxilContainer(bcn::kDxilBindlessCs65, sizeof(bcn::kDxilBindlessCs65), 0x50065u));
        assert(bcn::ValidateDxilContainer(bcn::kDxilMeshMs65, sizeof(bcn::kDxilMeshMs65), 0xD0065u));
        assert(bcn::ValidateDxilContainer(bcn::kDxilMeshPs65, sizeof(bcn::kDxilMeshPs65), 0x00065u));
        assert(bcn::ValidateDxilContainer(bcn::kDxilWaveOpsCs65, sizeof(bcn::kDxilWaveOpsCs65), 0x50065u));
        assert(bcn::ValidateDxilContainer(bcn::kDxilInt64Cs65, sizeof(bcn::kDxilInt64Cs65), 0x50065u));

        auto readSfi0 = [](const uint8_t* data, size_t size) -> uint32_t {
            uint32_t parts = bcn::ReadLe32(data + 28);
            for (uint32_t i = 0; i < parts; i++) {
                uint32_t off = bcn::ReadLe32(data + 32 + i * 4);
                if (off + 16 <= size && std::memcmp(data + off, "SFI0", 4) == 0) {
                    return bcn::ReadLe32(data + off + 8);
                }
            }
            return 0u;
        };
        assert(readSfi0(bcn::kDxilWaveOpsCs65, sizeof(bcn::kDxilWaveOpsCs65)) == 0x80010u);
        assert(readSfi0(bcn::kDxilInt64Cs65, sizeof(bcn::kDxilInt64Cs65)) == 0x20010u);

        // Wrong shader version / truncated buffer must fail validation
        assert(!bcn::ValidateDxilContainer(bcn::kDxilBindlessCs65, sizeof(bcn::kDxilBindlessCs65), 0x50060u));
        assert(!bcn::ValidateDxilContainer(bcn::kDxilBindlessCs65, 16, 0x50065u));
    }

    // 2. Validate Phase 0 Caps dump formatting + vkd3d-proton hard list + ASCII invariant
    {
        bcn::Dx12ProbeReport rep{};
        rep.d3d12DllLoaded = true;
        rep.adapterFound = true;
        rep.deviceCreated = true;
        rep.fl12_0RequestedSucceeded = true;
        rep.fl12_0Hresult = 0u;
        rep.negotiatedFeatureLevel = 0xC000u;
        rep.adapterName = "Mocked Mali-G710 (vkd3d-proton)";
        rep.driverVersion = "2.13.0.1";
        rep.vendorId = 0x13B5u;
        rep.deviceId = 0xB8A2u;
        rep.vramMB = 4096ull;
        rep.optionsQueried = true;
        rep.resourceBindingTier = 3;
        rep.conservativeRasterTier = 1;
        rep.tiledResourcesTier = 2;
        rep.typedUavLoadAdditionalFormats = true;
        rep.typedUavLoadSupportedCount = 6;
        rep.typedUavLoadTotalChecked = 11;
        rep.rootSigQueried = true;
        rep.maxRootSigVersion = 2;
        rep.maxRootSigDwords = 64;
        rep.smQueried = true;
        rep.highestShaderModel = 0x66u;
        rep.smSupported[0] = rep.smSupported[1] = rep.smSupported[2] = rep.smSupported[3] = true;
        rep.options6Queried = true;
        rep.vrsTier = 0;
        rep.options7Queried = true;
        rep.meshShaderTier = 0;
        rep.samplerFeedbackTier = 90;
        rep.dgcProbed = true;
        rep.indirectDrawSigSupported = false;
        rep.deviceGeneratedCommandsSupported = false;

        std::string caps = bcn::FormatDx12CapsReport(rep, "BCn Bench x64");
        AssertAsciiOnly(caps);
        assert(caps.find("apiVersion") != std::string::npos);
        assert(caps.find("DescriptorIndexingFeatures") != std::string::npos);
        assert(caps.find("UpdateAfterBindLimits") != std::string::npos);
        assert(caps.find("samplerMirrorClampToEdge") != std::string::npos);
        assert(caps.find("shaderDrawParameters") != std::string::npos);
        assert(caps.find("robustness2Trio") != std::string::npos);
        assert(caps.find("pushDescriptor") != std::string::npos);
        assert(caps.find("maintenance5") != std::string::npos);
        assert(caps.find("maintenance6") != std::string::npos);
        assert(caps.find("vertexAttributeDivisor") != std::string::npos);
        assert(caps.find("transformFeedbackQueries") != std::string::npos);
        assert(caps.find("texelBufferSingleTexelAlign") != std::string::npos);
        assert(caps.find("ResourceBindingTier") != std::string::npos);
        assert(caps.find("MaxRootSignatureDwords") != std::string::npos);
        assert(caps.find("TypedUAVLoadAdditionalFormats") != std::string::npos);
        assert(caps.find("ConservativeRasterTier") != std::string::npos);
        assert(caps.find("TiledResourcesTier") != std::string::npos);
        assert(caps.find("SM_6_0") != std::string::npos);
        assert(caps.find("SM_6_7") != std::string::npos);
        assert(caps.find("MeshShaderTier") != std::string::npos);
        // BUG-4: SamplerFeedbackTier enum decoded cleanly
        assert(bcn::SamplerFeedbackTierLabel(0) == "NOT_SUPPORTED");
        assert(bcn::SamplerFeedbackTierLabel(90) == "TIER_0_9");
        assert(bcn::SamplerFeedbackTierLabel(100) == "TIER_1_0");
        assert(bcn::SamplerFeedbackTierLabel(77) == "UNKNOWN(77)");
        assert(caps.find("TIER_0_9 (90)") != std::string::npos);
        // BUG-2: DeviceGeneratedCommands Phase 8 caps row
        assert(caps.find("DeviceGeneratedCommands") != std::string::npos);
        assert(caps.find("NOT_SUPPORTED (DrawSig=NO MdiSig=NO)") != std::string::npos);

        // Verify TIER_1_0 and DRAW_ONLY / SUPPORTED DGC variants
        rep.samplerFeedbackTier = 100;
        rep.indirectDrawSigSupported = true;
        std::string capsDrawOnly = bcn::FormatDx12CapsReport(rep, "BCn Bench x64");
        AssertAsciiOnly(capsDrawOnly);
        assert(capsDrawOnly.find("TIER_1_0 (100)") != std::string::npos);
        assert(capsDrawOnly.find("DRAW_ONLY (DrawSig=YES MdiSig=NO)") != std::string::npos);

        rep.samplerFeedbackTier = 0;
        rep.deviceGeneratedCommandsSupported = true;
        std::string capsFullDgc = bcn::FormatDx12CapsReport(rep, "BCn Bench x64");
        AssertAsciiOnly(capsFullDgc);
        assert(capsFullDgc.find("NOT_SUPPORTED (0)") != std::string::npos);
        assert(capsFullDgc.find("SUPPORTED (DrawSig=YES MdiSig=YES)") != std::string::npos);
    }

    // 3. Validate partial Caps + full Phases 0-8 RESULT schema on device_unavailable
    {
        bcn::Dx12ProbeReport failProbe{};
        failProbe.d3d12DllLoaded = true;
        failProbe.fl12_0Hresult = 0x887A0004u; // DXGI_ERROR_UNSUPPORTED

        std::string partialCaps = bcn::FormatDx12CapsReport(failProbe, "BCn Bench x64");
        AssertAsciiOnly(partialCaps);
        assert(partialCaps.find("unsupported") != std::string::npos);

        bcn::Options opt{};
        opt.api = bcn::API_DX12;
        opt.full = true;
        opt.verify = true;
        opt.dx12_heavy = false;

        int reqSkipped = 0;
        int optSkipped = 0;
        int notRunCount = 0;
        std::vector<std::string> lines;
        bcn::AppendDeviceUnavailableSimRows(opt, failProbe, [&](const bcn::ResultRow& r, bool req) {
            std::string line = bcn::FormatResult(r);
            AssertAsciiOnly(line);
            lines.push_back(line);
            if (r.not_run) { notRunCount++; return; }
            if (r.skipped) {
                if (req) reqSkipped++;
                else optSkipped++;
            }
        });

        assert(notRunCount == 1);      // 1M rung emitted as not_run=1 without --dx12-heavy
        assert(reqSkipped > 10);       // Phases 0..7 skipped as required
        assert(optSkipped == 22);      // Phase 5 typed_uav + Phase 8 (9) + Phase 9 (5) + Phase 10 (7) = 22 optional
        assert(bcn::ExitCode(0, reqSkipped) == 2);

        bool sawPhase0 = false, saw1MNotRun = false, sawPhase7 = false, sawPhase8 = false, sawPhase8Dgc = false;
        bool sawPhase8VrsDraw = false, sawPhase9Pso = false, sawPhase10Bc = false, sawCourtyardBc7 = false;
        for (const auto& l : lines) {
            if (l.find("case=sim_phase0_device ") != std::string::npos && l.find("skipped=1 reason=device_unavailable") != std::string::npos) sawPhase0 = true;
            if (l.find("case=sim_phase1_heap_1m ") != std::string::npos && l.find("not_run=1") != std::string::npos) saw1MNotRun = true;
            if (l.find("case=sim_phase7_BC7_UNORM ") != std::string::npos && l.find("skipped=1 reason=device_unavailable") != std::string::npos) sawPhase7 = true;
            if (l.find("case=sim_phase8_mesh_shader ") != std::string::npos && l.find("skipped=1 reason=device_unavailable") != std::string::npos) sawPhase8 = true;
            if (l.find("case=sim_phase8_device_generated_commands ") != std::string::npos && l.find("skipped=1 reason=device_unavailable") != std::string::npos) sawPhase8Dgc = true;
            if (l.find("case=sim_phase8_vrs_draw ") != std::string::npos && l.find("skipped=1 reason=device_unavailable") != std::string::npos) sawPhase8VrsDraw = true;
            if (l.find("case=sim_phase9_pso_cache_burst ") != std::string::npos && l.find("skipped=1 reason=device_unavailable") != std::string::npos) sawPhase9Pso = true;
            if (l.find("case=sim_phase10_panprobe_bc_perf ") != std::string::npos && l.find("skipped=1 reason=device_unavailable") != std::string::npos) sawPhase10Bc = true;
            if (l.find("case=courtyard_bc7 ") != std::string::npos && l.find("skipped=1 reason=device_unavailable") != std::string::npos) sawCourtyardBc7 = true;
        }
        assert(sawPhase0 && saw1MNotRun && sawPhase7 && sawPhase8 && sawPhase8Dgc && sawPhase8VrsDraw && sawPhase9Pso && sawPhase10Bc && sawCourtyardBc7);
    }

    // 4. Validate --sim= x --formats= intersection filtering
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=dx12";
        char arg2[] = "--sim=phase7";
        char arg3[] = "--formats=BC1_UNORM,BC5_SNORM";
        char* argv[] = { arg0, arg1, arg2, arg3 };
        bcn::Options opt = bcn::ParseOptions(4, argv);
        assert(opt.error == nullptr);

        bcn::Dx12ProbeReport failProbe{};
        std::vector<std::string> lines;
        bcn::AppendDeviceUnavailableSimRows(opt, failProbe, [&](const bcn::ResultRow& r, bool) {
            lines.push_back(bcn::FormatResult(r));
        });
        assert(lines.size() == 2);
        assert(lines[0].find("sim_phase7_BC1_UNORM") != std::string::npos);
        assert(lines[1].find("sim_phase7_BC5_SNORM") != std::string::npos);
    }

    // 5. Validate --sim=phase9 filter emits exactly 5 optional Phase 9 rows in pure ASCII
    {
        char arg0[] = "BCnBench";
        char arg1[] = "--api=dx12";
        char arg2[] = "--sim=phase9";
        char* argv[] = { arg0, arg1, arg2 };
        bcn::Options opt = bcn::ParseOptions(3, argv);
        assert(opt.error == nullptr);

        bcn::Dx12ProbeReport failProbe{};
        std::vector<std::string> lines;
        int reqCount = 0;
        bcn::AppendDeviceUnavailableSimRows(opt, failProbe, [&](const bcn::ResultRow& r, bool req) {
            std::string line = bcn::FormatResult(r);
            AssertAsciiOnly(line);
            lines.push_back(line);
            if (req) reqCount++;
        });
        assert(lines.size() == 5);
        assert(reqCount == 0);
        assert(lines[0].find("sim_phase9_wave_int64") != std::string::npos);
        assert(lines[1].find("sim_phase9_rs11_dynamic_res") != std::string::npos);
        assert(lines[2].find("sim_phase9_enhanced_barriers") != std::string::npos);
        assert(lines[3].find("sim_phase9_tiled_sparse") != std::string::npos);
        assert(lines[4].find("sim_phase9_pso_cache_burst") != std::string::npos);
    }

    // 6. Validate --sim=phase10 and --sim=panprobe emit exactly 7 optional Phase 10 rows in pure ASCII
    {
        const char* simFlags[2] = { "--sim=phase10", "--sim=panprobe" };
        for (const char* simFlag : simFlags) {
            char arg0[] = "BCnBench";
            char arg1[] = "--api=dx12";
            char* argv[] = { arg0, arg1, const_cast<char*>(simFlag) };
            bcn::Options opt = bcn::ParseOptions(3, argv);
            assert(opt.error == nullptr);

            bcn::Dx12ProbeReport failProbe{};
            std::vector<std::string> lines;
            int reqCount = 0;
            bcn::AppendDeviceUnavailableSimRows(opt, failProbe, [&](const bcn::ResultRow& r, bool req) {
                std::string line = bcn::FormatResult(r);
                AssertAsciiOnly(line);
                lines.push_back(line);
                if (req) reqCount++;
            });
            assert(lines.size() == 7);
            assert(reqCount == 0);
            assert(lines[0].find("sim_phase10_panprobe_draw_params") != std::string::npos);
            assert(lines[1].find("sim_phase10_panprobe_strip_restart") != std::string::npos);
            assert(lines[2].find("sim_phase10_panprobe_border_color") != std::string::npos);
            assert(lines[3].find("sim_phase10_panprobe_gs_layers_queries") != std::string::npos);
            assert(lines[4].find("sim_phase10_panprobe_large_draw") != std::string::npos);
            assert(lines[5].find("sim_phase10_panprobe_tess_perf") != std::string::npos);
            assert(lines[6].find("sim_phase10_panprobe_bc_perf") != std::string::npos);
        }
    }

    std::printf("PASS: bcn_dx12_sim_test\n");
    return 0;
}
