// bcn_dx12_sim.cpp — DX12 Phase 0-10 real-game workload simulation & vkd3d-proton capability probe
#include "bcn_dx12_sim.hpp"
#include <chrono>
#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_dx12_dxil.hpp"
#include "bcn_panprobe.hpp"
#include "bcn_verify.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace bcn {

// =========================================================================
// Pure Host-Testable Formatters & Device-Unavailable Schema Emitter
// =========================================================================

std::string FeatureLevelLabel(uint32_t fl) {
    switch (fl) {
        case 0xC200u: return "12.2";
        case 0xC100u: return "12.1";
        case 0xC000u: return "12.0";
        case 0xB100u: return "11.1";
        case 0xB000u: return "11.0";
        case 0u:      return "none";
        default: {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "0x%X", (unsigned)fl);
            return buf;
        }
    }
}

std::string ShaderModelLabel(uint32_t sm) {
    switch (sm) {
        case 0x67u: return "6.7";
        case 0x66u: return "6.6";
        case 0x65u: return "6.5";
        case 0x64u: return "6.4";
        case 0x63u: return "6.3";
        case 0x62u: return "6.2";
        case 0x61u: return "6.1";
        case 0x60u: return "6.0";
        case 0x51u: return "5.1";
        case 0u:    return "unsupported";
        default: {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "0x%X", (unsigned)sm);
            return buf;
        }
    }
}

std::string SamplerFeedbackTierLabel(int tier) {
    switch (tier) {
        case 0:   return "NOT_SUPPORTED";
        case 90:  return "TIER_0_9";
        case 100: return "TIER_1_0";
        default: {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "UNKNOWN(%d)", tier);
            return buf;
        }
    }
}

std::string FormatDx12CapsReport(const Dx12ProbeReport& rep, const char* appTitle) {
    std::string out;
    char hdr[768];
    std::snprintf(hdr, sizeof(hdr),
        "=== %s Hardware Capability Dump ===\r\n"
        "API        : Direct3D 12 (FL %s, VRAM %llu MB)\r\n"
        "Adapter    : %s\r\n"
        "Driver Ver : %s\r\n"
        "Vendor/Dev : 0x%04X / 0x%04X\r\n"
        "DeviceInit : FL12_0=%s (hr=0x%08X) | Fallback11_0=%s\r\n"
        "RT Support : R32G32B32A32F=%s | R16G16B16A16F=%s | R8G8B8A8=%s\r\n\r\n",
        appTitle ? appTitle : "BCnBench (DX12)",
        FeatureLevelLabel(rep.negotiatedFeatureLevel).c_str(),
        (unsigned long long)rep.vramMB,
        rep.adapterName.c_str(),
        rep.driverVersion.c_str(),
        (unsigned)rep.vendorId,
        (unsigned)rep.deviceId,
        rep.fl12_0RequestedSucceeded ? "YES" : "NO",
        (unsigned)rep.fl12_0Hresult,
        rep.fl11_0FallbackSucceeded ? "YES" : "NO",
        rep.rtF32 ? "YES" : "NO",
        rep.rtF16 ? "YES" : "NO",
        rep.rtRgba8 ? "YES" : "NO");
    out += hdr;

    out += "--- Phase 0: vkd3d-proton Hard List & Static Vulkan Mapping ---\r\n";

    auto addLine = [&](const char* key, const std::string& val, const char* vkCause) {
        char line[512];
        std::snprintf(line, sizeof(line), "%-30s : %-22s [VK: %s]\r\n",
                      key, val.c_str(), vkCause);
        out += line;
    };

    const char* apiVerStatus = rep.fl12_0RequestedSucceeded
        ? "FL>=12_0 (VK>=1.1/1.3)"
        : (rep.deviceCreated ? "FL11_0_ONLY (VK<1.1_GAP)" : "unsupported");
    addLine("apiVersion", apiVerStatus,
            "VkApplicationInfo::apiVersion >= 1.1 (1.3 preferred)");

    if (rep.optionsQueried) {
        char tierBuf[64];
        std::snprintf(tierBuf, sizeof(tierBuf), "Tier %d (%s)",
                      rep.resourceBindingTier,
                      rep.resourceBindingTier >= 3 ? "full_bindless" :
                      (rep.resourceBindingTier == 2 ? "srv_uav_limited" : "strict_table"));
        addLine("DescriptorIndexingFeatures", tierBuf,
                "descriptorBindingUpdateAfterBind + PartiallyBound + VariableDescriptorCount + RuntimeArray + NonUniformIndexing");
    } else {
        addLine("DescriptorIndexingFeatures", "unsupported",
                "descriptorBindingUpdateAfterBind + PartiallyBound + VariableDescriptorCount + RuntimeArray + NonUniformIndexing");
    }

    if (rep.deviceCreated) {
        char uabBuf[128];
        std::snprintf(uabBuf, sizeof(uabBuf), "View=%u Samp=%u",
                      (unsigned)rep.EffectiveCbvSrvUavHeapLimit(),
                      (unsigned)rep.EffectiveSamplerHeapLimit());
        addLine("UpdateAfterBindLimits", uabBuf,
                "maxPerStageDescriptorUpdateAfterBind(Sampler/SampledImage/StorageImage/UniformBuffer/StorageBuffer)");
    } else {
        addLine("UpdateAfterBindLimits", "unsupported",
                "maxPerStageDescriptorUpdateAfterBind(Sampler/SampledImage/StorageImage/UniformBuffer/StorageBuffer)");
    }

    addLine("samplerMirrorClampToEdge",
            rep.deviceCreated ? "required_by_d3d12" : "unsupported",
            "VK_KHR_sampler_mirror_clamp_to_edge / Vulkan12Features::samplerMirrorClampToEdge");
    addLine("shaderDrawParameters",
            rep.deviceCreated ? "required_by_d3d12" : "unsupported",
            "Vulkan11Features::shaderDrawParameters (SV_InstanceID / DrawIndex)");
    addLine("robustness2Trio",
            rep.deviceCreated ? "null_oob_contract" : "unsupported",
            "VK_EXT_robustness2 (robustBufferAccess2 + robustImageAccess2 + nullDescriptor)");
    addLine("pushDescriptor",
            rep.rootSigQueried ? (rep.maxRootSigVersion >= 2 ? "RS1_1_inline_capable" : "RS1_0_capable") : "unsupported",
            "VK_KHR_push_descriptor (inline Root CBV/SRV/UAV parameters)");
    addLine("maintenance5",
            rep.options12Queried ? (rep.relaxedFormatCastingSupported ? "enhanced_casting" : "baseline") : "unsupported",
            "VK_KHR_maintenance5 (dynamic states + vertex/buffer properties)");
    addLine("maintenance6",
            rep.rootSigQueried ? "root_layout_active" : "unsupported",
            "VK_KHR_maintenance6 (vkCmdBindDescriptorSets2 / push constants)");
    addLine("vertexAttributeDivisor",
            rep.deviceCreated ? "required_by_d3d12" : "unsupported",
            "VK_EXT_vertex_attribute_divisor (D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA)");
    addLine("transformFeedbackQueries",
            rep.deviceCreated ? "required_by_d3d12" : "unsupported",
            "VK_EXT_transform_feedback (Stream Output + SO_STATISTICS queries)");
    addLine("texelBufferSingleTexelAlign",
            rep.deviceCreated ? "required_by_d3d12" : "unsupported",
            "VK_EXT_texel_buffer_alignment (uniformTexelBufferOffsetSingleTexelAlignment)");

    out += "\r\n--- D3D12-Side Tiers & Shader Models ---\r\n";
    if (rep.optionsQueried) {
        char b[64];
        std::snprintf(b, sizeof(b), "Tier %d", rep.resourceBindingTier);
        addLine("ResourceBindingTier", b, "Tier 3 comes from Vulkan descriptor indexing + >=1M update-after-bind limits");
        std::snprintf(b, sizeof(b), "%u dwords (%u bytes)", (unsigned)rep.maxRootSigDwords, (unsigned)(rep.maxRootSigDwords * 4u));
        addLine("MaxRootSignatureDwords", b, "Vulkan pushConstants / root parameter ABI ceiling");
        std::snprintf(b, sizeof(b), "%s (probed %d/%d)",
                      rep.typedUavLoadAdditionalFormats ? "YES" : "NO",
                      rep.typedUavLoadSupportedCount, rep.typedUavLoadTotalChecked);
        addLine("TypedUAVLoadAdditionalFormats", b, "shaderStorageImageReadWithoutFormat");
        std::snprintf(b, sizeof(b), "Tier %d", rep.conservativeRasterTier);
        addLine("ConservativeRasterTier", b, "VK_EXT_conservative_rasterization");
        std::snprintf(b, sizeof(b), "Tier %d", rep.tiledResourcesTier);
        addLine("TiledResourcesTier", b, "sparseBinding + sparseResidencyImage2D");
    } else {
        addLine("ResourceBindingTier", "unsupported", "D3D12_FEATURE_D3D12_OPTIONS failed");
        addLine("MaxRootSignatureDwords", "unsupported", "D3D12_FEATURE_ROOT_SIGNATURE failed");
        addLine("TypedUAVLoadAdditionalFormats", "unsupported", "D3D12_FEATURE_D3D12_OPTIONS failed");
        addLine("ConservativeRasterTier", "unsupported", "D3D12_FEATURE_D3D12_OPTIONS failed");
        addLine("TiledResourcesTier", "unsupported", "D3D12_FEATURE_D3D12_OPTIONS failed");
    }

    if (rep.smQueried) {
        const char* smNames[5] = { "SM_6_0", "SM_6_2", "SM_6_5", "SM_6_6", "SM_6_7" };
        for (int i = 0; i < 5; i++) {
            addLine(smNames[i], rep.smSupported[i] ? "SUPPORTED" : "unsupported",
                    "HighestShaderModel / Vulkan SPIR-V capabilities");
        }
    } else {
        addLine("ShaderModelTable", "unsupported", "D3D12_FEATURE_SHADER_MODEL failed");
    }

    if (rep.options1Queried) {
        char wb[64];
        std::snprintf(wb, sizeof(wb), "WaveOps=%s (%u..%u) Int64=%s",
                      rep.waveOps ? "YES" : "NO",
                      (unsigned)rep.waveLaneMin, (unsigned)rep.waveLaneMax,
                      rep.int64ShaderOps ? "YES" : "NO");
        addLine("WaveAndInt64Ops", wb, "Vulkan subgroup operations + shaderInt64");
    } else {
        addLine("WaveAndInt64Ops", "unsupported", "D3D12_FEATURE_D3D12_OPTIONS1 failed");
    }

    out += "\r\n--- Phase 8: Probe-Only Feature Tiers (Absent = Info Only) ---\r\n";
    if (rep.options7Queried) {
        char b[64];
        std::snprintf(b, sizeof(b), "%s (%d)", rep.meshShaderTier >= 10 ? "TIER_1" : "NOT_SUPPORTED", rep.meshShaderTier);
        addLine("MeshShaderTier", b, "VK_EXT_mesh_shader");
        std::string sfLabel = SamplerFeedbackTierLabel(rep.samplerFeedbackTier);
        if (rep.samplerFeedbackTier == 0 || rep.samplerFeedbackTier == 90 || rep.samplerFeedbackTier == 100) {
            std::snprintf(b, sizeof(b), "%s (%d)", sfLabel.c_str(), rep.samplerFeedbackTier);
        } else {
            std::snprintf(b, sizeof(b), "%s", sfLabel.c_str());
        }
        addLine("SamplerFeedbackTier", b, "VK_EXT_descriptor_buffer / sampler feedback");
    } else {
        addLine("MeshShaderTier", "unsupported", "D3D12_FEATURE_D3D12_OPTIONS7 failed");
        addLine("SamplerFeedbackTier", "unsupported", "D3D12_FEATURE_D3D12_OPTIONS7 failed");
    }
    if (rep.options6Queried) {
        char b[64];
        std::snprintf(b, sizeof(b), "Tier %d (AddRates=%s Tile=%u)",
                      rep.vrsTier, rep.vrsAdditionalRates ? "YES" : "NO", (unsigned)rep.vrsTileSize);
        addLine("VariableShadingRateTier", b, "VK_KHR_fragment_shading_rate");
    } else {
        addLine("VariableShadingRateTier", "unsupported", "D3D12_FEATURE_D3D12_OPTIONS6 failed");
    }
    if (rep.options5Queried) {
        char b[64];
        std::snprintf(b, sizeof(b), "Tier %d (RenderPasses=%d)", rep.raytracingTier, rep.renderPassesTier);
        addLine("RaytracingTier", b, "VK_KHR_acceleration_structure + VK_KHR_ray_tracing_pipeline");
    } else {
        addLine("RaytracingTier", "unsupported", "D3D12_FEATURE_D3D12_OPTIONS5 failed");
    }
    if (rep.dgcProbed) {
        const char* status = "NOT_SUPPORTED";
        if (rep.deviceGeneratedCommandsSupported && rep.indirectDrawSigSupported) {
            status = "SUPPORTED";
        } else if (rep.indirectDrawSigSupported) {
            status = "DRAW_ONLY";
        }
        char b[96];
        std::snprintf(b, sizeof(b), "%s (DrawSig=%s MdiSig=%s)",
                      status,
                      rep.indirectDrawSigSupported ? "YES" : "NO",
                      rep.deviceGeneratedCommandsSupported ? "YES" : "NO");
        addLine("DeviceGeneratedCommands", b, "VK_EXT_device_generated_commands (Phase 4 ExecuteIndirect)");
    } else {
        addLine("DeviceGeneratedCommands", "unsupported", "VK_EXT_device_generated_commands (probe not run)");
    }

    out += "\r\nDXGI Format    | Support1   | Flags\r\n"
           "---------------+------------+-------------------------------\r\n";
    for (const auto& f : rep.bcnFormats) {
        char lineBuf[256];
        std::snprintf(lineBuf, sizeof(lineBuf),
            "%-14s | 0x%08X | TEX2D=%d UAVLOAD=%d SAMPLE=%d SUP=%d\r\n",
            f.name.c_str(),
            (unsigned)f.support1,
            (f.support1 & 0x00000020u) ? 1 : 0, // D3D12_FORMAT_SUPPORT1_TEXTURE2D
            (f.support2 & 0x00000040u) ? 1 : 0, // D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD
            (f.support1 & 0x00000080u) ? 1 : 0, // D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE
            f.tex2dSample ? 1 : 0);
        out += lineBuf;
    }
    return out;
}

void AppendDeviceUnavailableSimRows(const Options& opt,
                                    const Dx12ProbeReport& probe,
                                    const SimRowCallback& recordRow) {
    auto emitSkip = [&](int phase, const char* name, const char* fmt, const char* vke,
                        int w, int h, const char* mode, bool req, const std::string& note) {
        if (!SimPhaseEnabled(opt, phase)) return;
        ResultRow r{};
        r.case_name = name;
        r.fmt = fmt;
        r.vke = vke;
        r.w = w; r.h = h; r.mips = 1; r.layers = 1;
        r.mode = mode;
        r.skipped = true;
        r.reason = "device_unavailable";
        r.note = note;
        recordRow(r, req);
    };

    char p0Note[96];
    std::snprintf(p0Note, sizeof(p0Note), "hr=0x%08X,dll=%d",
                  (unsigned)probe.fl12_0Hresult, probe.d3d12DllLoaded ? 1 : 0);
    emitSkip(0, "sim_phase0_device", "D3D12_FL12_0", "D3D12CreateDevice", 1, 1, "probe", true, p0Note);

    if (SimPhaseEnabled(opt, 1)) {
        emitSkip(1, "sim_phase1_heap_caps", "HEAP_LIMITS", "GetCapability", 1, 1, "probe", true, "");
        emitSkip(1, "sim_phase1_heap_1k", "CBV_SRV_UAV_1K", "DescriptorHeap", 1024, 1, "compute", true, "");
        emitSkip(1, "sim_phase1_heap_64k", "CBV_SRV_UAV_64K", "DescriptorHeap", 65536, 1, "compute", true, "");
        if (!opt.dx12_heavy) {
            ResultRow r1m{};
            r1m.case_name = "sim_phase1_heap_1m";
            r1m.fmt = "CBV_SRV_UAV_1M";
            r1m.vke = "DescriptorHeap";
            r1m.w = 1000000; r1m.h = 1; r1m.mips = 1; r1m.layers = 1;
            r1m.mode = "compute";
            r1m.not_run = true;
            r1m.reason = "dx12_heavy_not_enabled";
            recordRow(r1m, false);
        } else {
            emitSkip(1, "sim_phase1_heap_1m", "CBV_SRV_UAV_1M", "DescriptorHeap", 1000000, 1, "compute", true, "");
        }
        emitSkip(1, "sim_phase1_partially_bound", "BINDLESS_ARRAY", "VariableDescriptor", 64, 1, "compute", true, "");
    }

    emitSkip(2, "sim_phase2_rootsig_tables_64dw", "ROOTSIG_V1_64DW", "DescriptorTable+Const61", 64, 64, "shader", true, "");
    emitSkip(2, "sim_phase2_rootsig_inline_desc", "ROOTSIG_V1_INLINE", "RootCBV_SRV_UAV", 64, 64, "shader", true, "");

    emitSkip(3, "sim_phase3_fence_monotonic", "DIRECT_FENCE", "SignalWait", 1, 1, "queue", true, "");
    emitSkip(3, "sim_phase3_cross_queue", "COMPUTE_TO_DIRECT", "CrossQueueFence", 64, 1, "queue", true, "");
    emitSkip(3, "sim_phase3_async_compute", "ASYNC_COMPUTE", "ComputeBarrierDirect", 64, 1, "queue", true, "");

    emitSkip(4, "sim_phase4_indirect_basic", "EXECUTE_INDIRECT", "DrawIndirect", 64, 64, "indirect", true, "");
    emitSkip(4, "sim_phase4_indirect_predicated", "EXECUTE_INDIRECT_PRED", "CountBuffer+Predication", 64, 64, "indirect", true, "");
    emitSkip(4, "sim_phase4_indirect_multidraw", "MULTI_DRAW_INDIRECT", "MultiCommandSig", 64, 64, "indirect", true, "");

    emitSkip(5, "sim_phase5_clear_uav_buf", "R32_UINT_BUF", "ClearUAVUint", 64, 1, "uav", true, "");
    emitSkip(5, "sim_phase5_clear_uav_tex", "R8G8B8A8_TYPELESS", "ClearUAVFloat", 64, 64, "uav", true, "");
    emitSkip(5, "sim_phase5_typed_uav_load", "TYPED_UAV_SWEEP", "ReadWithoutFormat", 1, 1, "uav", false, "");
    emitSkip(5, "sim_phase5_append_consume", "APPEND_CONSUME", "StructuredCounter", 16, 1, "compute", true, "");

    emitSkip(6, "sim_phase6_typeless_d24s8", "R24G8_TYPELESS", "DepthStencilSRV", 64, 64, "depth", true, "");
    emitSkip(6, "sim_phase6_depth_rowpitch", "D24_UNORM_S8_UINT", "CopyTextureRegion", 64, 64, "depth", true, "");

    if (SimPhaseEnabled(opt, 7)) {
        const char* p7Fmts[7] = {
            "BC1_UNORM", "BC2_UNORM", "BC3_UNORM", "BC5_UNORM", "BC7_UNORM", "BC4_SNORM", "BC5_SNORM"
        };
        const char* p7Vkes[7] = {
            "BC1_RGBA_UNORM_BLOCK", "BC2_UNORM_BLOCK", "BC3_UNORM_BLOCK", "BC5_UNORM_BLOCK",
            "BC7_UNORM_BLOCK", "BC4_SNORM_BLOCK", "BC5_SNORM_BLOCK"
        };
        for (int i = 0; i < 7; i++) {
            if (!FormatEnabled(opt, p7Fmts[i])) continue;
            std::string cname = std::string("sim_phase7_") + p7Fmts[i];
            emitSkip(7, cname.c_str(), p7Fmts[i], p7Vkes[i], 64, 64, "copyqueue", true, "");
        }
    }

    // Phase 8 probes & active tests are informational/capability-gated (requiredIfSkipped = false)
    emitSkip(8, "sim_phase8_mesh_shader", "MESH_SHADER", "MeshShaderTier", 64, 64, "probe", false, "");
    emitSkip(8, "sim_phase8_vrs", "VRS_TIERS", "VariableShadingRate", 1, 1, "probe", false, "");
    emitSkip(8, "sim_phase8_sampler_feedback", "SAMPLER_FEEDBACK", "SamplerFeedbackTier", 1, 1, "probe", false, "");
    emitSkip(8, "sim_phase8_raytracing", "RAYTRACING_TIER", "RaytracingTier", 1, 1, "probe", false, "");
    emitSkip(8, "sim_phase8_device_generated_commands", "DEVICE_GEN_CMDS", "ExecuteIndirectSig", 1, 1, "probe", false, "");
    emitSkip(8, "sim_phase8_vrs_draw", "VRS_DRAW", "RSSetShadingRate", 64, 64, "vkd3d", false, "");
    emitSkip(8, "sim_phase8_rayquery_cs", "RAYQUERY_TIER11", "RaytracingPrebuild", 64, 64, "vkd3d", false, "");
    emitSkip(8, "sim_phase8_mesh_draw", "MESH_DRAW_SM65", "DispatchMeshReadback", 64, 64, "vkd3d", false, "");
    emitSkip(8, "sim_phase8_sampler_feedback_probe", "SAMPLER_FEEDBACK_DEV8", "Format189+Dev8", 64, 64, "vkd3d", false, "");

    // Phase 9 modern vkd3d-proton tests (requiredIfSkipped = false)
    emitSkip(9, "sim_phase9_wave_int64", "WAVE_INT64_SM65", "WaveOps+Int64CS", 64, 1, "compute", false, "");
    emitSkip(9, "sim_phase9_rs11_dynamic_res", "ROOTSIG_V1_1_VOLATILE", "DescriptorsVolatile", 64, 64, "vkd3d", false, "");
    emitSkip(9, "sim_phase9_enhanced_barriers", "ENHANCED_BARRIERS", "CmdList7Barrier", 64, 64, "vkd3d", false, "");
    emitSkip(9, "sim_phase9_tiled_sparse", "TILED_SPARSE_2D", "ReservedRes+TileMap", 128, 128, "vkd3d", false, "");
    emitSkip(9, "sim_phase9_pso_cache_burst", "D3D12_PSO_CACHE", "ColdWarm+PipeLib", 64, 64, "vkd3d", false, "");

    // Phase 10: PanProbe-adapted DX12 patterns (excluded in --quick)
    if (IsPanProbePhaseEnabled(opt, API_DX12)) {
        auto emitPp = [&](const char* cname, const char* fmt, const char* vke) {
            ResultRow r{};
            r.case_name = cname;
            r.fmt = fmt;
            r.vke = vke;
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "vkd3d";
            r.skipped = true;
            r.reason = "device_unavailable";
            recordRow(r, false);
        };
        emitPp("sim_phase10_panprobe_draw_params", "PP_DRAW_PARAMS", "BaseVertex_StartInst");
        emitPp("sim_phase10_panprobe_strip_restart", "PP_STRIP_RESTART", "IBStripCutValue_16_32");
        emitPp("sim_phase10_panprobe_border_color", "PP_BORDER_COLOR", "CustomBorderRGBA");
        emitPp("sim_phase10_panprobe_gs_layers_queries", "PP_GS_LAYERS_QUERY", "RTArray_PipeStats");
        emitPp("sim_phase10_panprobe_large_draw", "PP_LARGE_DRAW", "Index32_MultiDraw");
        emitPp("sim_phase10_panprobe_tess_perf", "PP_TESS_PERF", "QuadFracEven_LowHigh");
        emitPp("sim_phase10_panprobe_bc_perf", "PP_BC_PERF", "MipChain_ColdWarmBC");
    }
}

// =========================================================================
// Windows D3D12 Simulation Runtime (#ifdef _WIN32)
// =========================================================================
#ifdef _WIN32

namespace {

// Self-contained ABI-exact D3D12 feature structs (zero dependency on newer MinGW SDK headers)
struct BcnD3D12ShaderModel {
    UINT HighestShaderModel;
};

struct BcnD3D12Options1 {
    BOOL WaveOps;
    UINT WaveLaneCountMin;
    UINT WaveLaneCountMax;
    UINT TotalLaneCount;
    BOOL ExpandedComputeResourceStates;
    BOOL Int64ShaderOps;
};

struct BcnD3D12RootSig {
    UINT HighestVersion;
};

struct BcnD3D12Options5 {
    BOOL SRVOnlyTiledResourceTier3;
    UINT RenderPassesTier;
    UINT RaytracingTier;
};

struct BcnD3D12Options6 {
    BOOL AdditionalShadingRatesSupported;
    BOOL PerPrimitiveShadingRateSupportedWithViewportIndexing;
    UINT VariableShadingRateTier;
    UINT ShadingRateImageTileSize;
    BOOL BackgroundProcessingSupported;
};

struct BcnD3D12Options7 {
    UINT MeshShaderTier;
    UINT SamplerFeedbackTier;
};

struct BcnD3D12Options12 {
    UINT MSPrimitivesPipelineStatisticIncludesCulledPrimitives;
    BOOL EnhancedBarriersSupported;
    BOOL RelaxedFormatCastingSupported;
};

struct BcnD3D12Options19 {
    BOOL MismatchingOutputDimensionsSupported;
    UINT SupportedSampleCountsWithNoOutputs;
    BOOL PointSamplingAddressesNeverRoundUp;
    BOOL RasterizerDesc2Supported;
    BOOL NarrowQuadrilateralLinesSupported;
    BOOL AnisoFilterWithPointMipSupported;
    UINT MaxSamplerDescriptorHeapSize;
    UINT MaxSamplerDescriptorHeapSizeWithStaticSamplers;
    UINT MaxViewDescriptorHeapSize;
    BOOL ComputeOnlyCustomHeapSupported;
};

// Versioned RootSignature 1.1 ABI structs for D3D12SerializeVersionedRootSignature
struct BcnDescriptorRange1 {
    D3D12_DESCRIPTOR_RANGE_TYPE RangeType;
    UINT NumDescriptors;
    UINT BaseShaderRegister;
    UINT RegisterSpace;
    UINT Flags; // D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE = 0x2
    UINT OffsetInDescriptorsFromTableStart;
};

struct BcnRootDescriptorTable1 {
    UINT NumDescriptorRanges;
    const BcnDescriptorRange1* pDescriptorRanges;
};

struct BcnRootParameter1 {
    D3D12_ROOT_PARAMETER_TYPE ParameterType;
    union {
        BcnRootDescriptorTable1 DescriptorTable;
        D3D12_ROOT_CONSTANTS Constants;
        struct {
            UINT ShaderRegister;
            UINT RegisterSpace;
            UINT Flags;
        } Descriptor;
    };
    D3D12_SHADER_VISIBILITY ShaderVisibility;
};

struct BcnRootSignatureDesc1 {
    UINT NumParameters;
    const BcnRootParameter1* pParameters;
    UINT NumStaticSamplers;
    const D3D12_STATIC_SAMPLER_DESC* pStaticSamplers;
    D3D12_ROOT_SIGNATURE_FLAGS Flags;
};

struct BcnVersionedRootSignatureDesc {
    UINT Version; // 2 = D3D_ROOT_SIGNATURE_VERSION_1_1
    union {
        D3D12_ROOT_SIGNATURE_DESC Desc_1_0;
        BcnRootSignatureDesc1 Desc_1_1;
    };
};

typedef HRESULT (WINAPI* PFN_D3D12SerializeVersionedRootSig)(
    const BcnVersionedRootSignatureDesc*, ID3DBlob**, ID3DBlob**);

// Optional newer D3D12 interfaces (Mesh Shader in Phase 8)
inline int TryMeshPsoAndDraw(ID3D12Device* dev, ID3D12GraphicsCommandList* cl,
                             ID3D12RootSignature* rs, DXGI_FORMAT rtFmt, int) {
#if defined(__ID3D12Device2_INTERFACE_DEFINED__) && defined(__ID3D12GraphicsCommandList6_INTERFACE_DEFINED__)
    ID3D12Device2* dev2 = nullptr;
    ID3D12GraphicsCommandList6* cl6 = nullptr;
    if (FAILED(dev->QueryInterface(__uuidof(ID3D12Device2), (void**)&dev2)) || !dev2) return -1;
    if (FAILED(cl->QueryInterface(__uuidof(ID3D12GraphicsCommandList6), (void**)&cl6)) || !cl6) {
        dev2->Release();
        return -1;
    }

    struct alignas(void*) SubobjRS  { D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE; ID3D12RootSignature* v; };
    struct alignas(void*) SubobjMS  { D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS; D3D12_SHADER_BYTECODE v; };
    struct alignas(void*) SubobjPS  { D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS; D3D12_SHADER_BYTECODE v; };
    struct alignas(void*) SubobjRTF { D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS; D3D12_RT_FORMAT_ARRAY v; };

    struct MeshStream {
        SubobjRS rs;
        SubobjMS ms;
        SubobjPS ps;
        SubobjRTF rtf;
    } stream{};
    stream.rs.v = rs;
    stream.ms.v = { kDxilMeshMs65, sizeof(kDxilMeshMs65) };
    stream.ps.v = { kDxilMeshPs65, sizeof(kDxilMeshPs65) };
    stream.rtf.v.NumRenderTargets = 1;
    stream.rtf.v.RTFormats[0] = rtFmt;

    D3D12_PIPELINE_STATE_STREAM_DESC sdesc{};
    sdesc.SizeInBytes = sizeof(stream);
    sdesc.pPipelineStateSubobjectStream = &stream;

    ID3D12PipelineState* pso = nullptr;
    HRESULT hr = dev2->CreatePipelineState(&sdesc, __uuidof(ID3D12PipelineState), (void**)&pso);
    if (FAILED(hr) || !pso) {
        cl6->Release();
        dev2->Release();
        return -2;
    }
    cl6->SetPipelineState(pso);
    cl6->DispatchMesh(1, 1, 1);
    pso->Release();
    cl6->Release();
    dev2->Release();
    return 1;
#else
    (void)dev; (void)cl; (void)rs; (void)rtFmt;
    return -3; // SDK header lacks ID3D12Device2 / ID3D12GraphicsCommandList6
#endif
}

// Self-contained COM ABI wrappers & SFINAE helpers for Phase 8/9 D3D12 interfaces
static const GUID kIidID3D12Device1 =
    { 0x77ACCE80u, 0x638Eu, 0x4E65u, { 0x88u, 0x95u, 0xC1u, 0xF2u, 0x33u, 0x86u, 0x86u, 0x3Eu } };
static const GUID kIidID3D12PipelineLibrary =
    { 0xC64226A8u, 0x9201u, 0x46AFu, { 0xB4u, 0xCCu, 0x53u, 0xFBu, 0x9Fu, 0xF7u, 0x41u, 0x4Fu } };
static const GUID kIidID3D12Device5 =
    { 0x8B4F173Bu, 0x2FEAu, 0x4B80u, { 0x8Fu, 0x58u, 0x43u, 0x07u, 0x19u, 0x1Au, 0xB9u, 0x5Du } };
static const GUID kIidID3D12Device8 =
    { 0x9218E6BBu, 0xF944u, 0x4F7Eu, { 0xA7u, 0x5Cu, 0xB1u, 0xB2u, 0xC7u, 0xB7u, 0x01u, 0xF3u } };
static const GUID kIidID3D12GraphicsCommandList5 =
    { 0x55050859u, 0x4024u, 0x474Cu, { 0x87u, 0xEAu, 0xF6u, 0xFFu, 0xFFu, 0x87u, 0x57u, 0x50u } };
static const GUID kIidID3D12GraphicsCommandList7 =
    { 0xDD171223u, 0x8B61u, 0x4769u, { 0x90u, 0xE3u, 0x16u, 0x0Cu, 0xCDu, 0xE4u, 0xE2u, 0xC1u } };

struct BcnID3D12PipelineLibrary : public ID3D12DeviceChild {
    virtual HRESULT STDMETHODCALLTYPE StorePipeline(LPCWSTR pName, ID3D12PipelineState* pPipeline) = 0;
    virtual HRESULT STDMETHODCALLTYPE LoadGraphicsPipeline(
        LPCWSTR pName, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* pDesc, REFIID riid, void** ppPipelineState) = 0;
    virtual HRESULT STDMETHODCALLTYPE LoadComputePipeline(
        LPCWSTR pName, const D3D12_COMPUTE_PIPELINE_STATE_DESC* pDesc, REFIID riid, void** ppPipelineState) = 0;
    virtual SIZE_T STDMETHODCALLTYPE GetSerializedSize(void) = 0;
    virtual HRESULT STDMETHODCALLTYPE Serialize(void* pData, SIZE_T DataSizeInBytes) = 0;
};

struct BcnID3D12Device1 : public ID3D12Device {
    virtual HRESULT STDMETHODCALLTYPE CreatePipelineLibrary(
        const void* pLibraryBlob, SIZE_T BlobLength, REFIID riid, void** ppPipelineLibrary) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEventOnMultipleFenceCompletion(
        ID3D12Fence* const* ppFences, const UINT64* pFenceValues, UINT NumFences, UINT Flags, HANDLE hEvent) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetResidencyPriority(
        UINT NumObjects, ID3D12Pageable* const* ppObjects, const UINT* pPriorities) = 0;
};

// Local vtable wrapper for ID3D12GraphicsCommandList5 (inherits ID3D12GraphicsCommandList + 17 slots from List1..List4)
struct BcnID3D12GraphicsCommandList5 : public ID3D12GraphicsCommandList {
    virtual void STDMETHODCALLTYPE BcnSlot_L1_0(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L1_1(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L1_2(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L1_3(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L1_4(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L1_5(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L2_0(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L3_0(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L4_0(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L4_1(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L4_2(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L4_3(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L4_4(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L4_5(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L4_6(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L4_7(void) = 0;
    virtual void STDMETHODCALLTYPE BcnSlot_L4_8(void) = 0;
    virtual void STDMETHODCALLTYPE RSSetShadingRate(UINT baseShadingRate, const UINT* combiners) = 0;
    virtual void STDMETHODCALLTYPE RSSetShadingRateImage(ID3D12Resource* shadingRateImage) = 0;
};

struct BcnGlobalBarrier {
    UINT SyncBefore;
    UINT SyncAfter;
    UINT AccessBefore;
    UINT AccessAfter;
};

struct BcnBarrierGroup {
    UINT Type; // 0 = GLOBAL
    UINT NumBarriers;
    const BcnGlobalBarrier* pGlobalBarriers;
};

// Local vtable wrapper for ID3D12GraphicsCommandList7 (inherits List5 + List6 DispatchMesh + Barrier)
struct BcnID3D12GraphicsCommandList7 : public BcnID3D12GraphicsCommandList5 {
    virtual void STDMETHODCALLTYPE BcnSlot_L6_0(UINT, UINT, UINT) = 0; // DispatchMesh
    virtual void STDMETHODCALLTYPE Barrier(UINT32 NumBarrierGroups, const BcnBarrierGroup* pBarrierGroups) = 0;
};

inline bool TrySetShadingRate(ID3D12GraphicsCommandList* cl, UINT rate, int) {
    BcnID3D12GraphicsCommandList5* cl5 = nullptr;
    if (FAILED(cl->QueryInterface(kIidID3D12GraphicsCommandList5, (void**)&cl5)) || !cl5) return false;
    cl5->RSSetShadingRate(rate, nullptr);
    cl5->Release();
    return true;
}

inline bool TryEnhancedGlobalBarrier(ID3D12GraphicsCommandList* cl, int) {
    BcnID3D12GraphicsCommandList7* cl7 = nullptr;
    if (FAILED(cl->QueryInterface(kIidID3D12GraphicsCommandList7, (void**)&cl7)) || !cl7) return false;
    BcnGlobalBarrier gb{ 1u /*SYNC_ALL*/, 1u /*SYNC_ALL*/, 0u /*ACCESS_COMMON*/, 0u /*ACCESS_COMMON*/ };
    BcnBarrierGroup bg{ 0u /*GLOBAL*/, 1u, &gb };
    cl7->Barrier(1u, &bg);
    cl7->Release();
    return true;
}

inline bool TryRaytracingPrebuild(ID3D12Device* dev, UINT64* outResultBytes, UINT64* outScratchBytes, bool* outUsedPrebuild, int) {
    *outResultBytes = 0;
    *outScratchBytes = 0;
    *outUsedPrebuild = false;
#ifdef __ID3D12Device5_INTERFACE_DEFINED__
    ID3D12Device5* dev5 = nullptr;
    if (FAILED(dev->QueryInterface(__uuidof(ID3D12Device5), (void**)&dev5)) || !dev5) return false;
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
    inputs.NumDescs = 1;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
    dev5->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
    *outResultBytes = info.ResultDataMaxSizeInBytes;
    *outScratchBytes = info.ScratchDataSizeInBytes;
    *outUsedPrebuild = true;
    dev5->Release();
    return info.ResultDataMaxSizeInBytes > 0;
#else
    IUnknown* dev5 = nullptr;
    if (FAILED(dev->QueryInterface(kIidID3D12Device5, (void**)&dev5)) || !dev5) return false;
    dev5->Release();
    return true;
#endif
}

static const char* SimFlString(D3D_FEATURE_LEVEL fl) {
    return (fl == D3D_FEATURE_LEVEL_12_1) ? "12.1" :
           (fl == D3D_FEATURE_LEVEL_12_0) ? "12.0" :
           (fl == D3D_FEATURE_LEVEL_11_1) ? "11.1" : "11.0";
}

static D3D12_HEAP_PROPERTIES SimHeap(D3D12_HEAP_TYPE type) {
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = type;
    hp.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    hp.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    return hp;
}

static D3D12_RESOURCE_DESC SimBuf(UINT64 bytes, D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE) {
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = bytes;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_UNKNOWN;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags = flags;
    return rd;
}

static D3D12_RESOURCE_DESC SimTex2D(UINT w, UINT h, DXGI_FORMAT fmt,
                                    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE,
                                    UINT16 mips = 1) {
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = w;
    rd.Height = h;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = mips;
    rd.Format = fmt;
    rd.SampleDesc.Count = 1;
    rd.Flags = flags;
    return rd;
}

static void SimBarrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* res,
                       D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    if (before == after) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    cl->ResourceBarrier(1, &b);
}

static void SimUavBarrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* res) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    b.UAV.pResource = res;
    cl->ResourceBarrier(1, &b);
}

static double SimNowMs() {
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

constexpr DWORD kSimTimeoutMs = 5000;

struct SimWaitResult {
    bool ok = false;
    bool timedOut = false;
    std::string errReason;
};

static SimWaitResult SimWaitFence(ID3D12Fence* fence, HANDLE ev, UINT64 val,
                                  const char* phaseQueueTag, DWORD timeoutMs = kSimTimeoutMs) {
    SimWaitResult res{};
    if (!fence || !ev) {
        res.errReason = "fence_null";
        return res;
    }
    if (fence->GetCompletedValue() >= val) {
        res.ok = true;
        return res;
    }
    if (FAILED(fence->SetEventOnCompletion(val, ev))) {
        res.errReason = "fence_event_failed";
        return res;
    }
    DWORD wr = WaitForSingleObject(ev, timeoutMs);
    if (wr == WAIT_TIMEOUT) {
        res.timedOut = true;
        res.errReason = std::string("timeout_") + phaseQueueTag;
        return res;
    }
    if (wr != WAIT_OBJECT_0) {
        res.errReason = std::string("wait_error_") + phaseQueueTag;
        return res;
    }
    res.ok = true;
    return res;
}

struct SimCtx {
    ID3D12Device* dev = nullptr;
    PFN_D3D12SerializeRootSignatureFn serializeRs = nullptr;
    PFN_D3D12SerializeVersionedRootSig serializeVersionedRs = nullptr;
    PFN_D3DCompileFn compile = nullptr;

    ID3D12CommandQueue* directQ = nullptr;
    ID3D12CommandAllocator* directAlloc = nullptr;
    ID3D12GraphicsCommandList* directCl = nullptr;
    ID3D12Fence* directFence = nullptr;
    HANDLE directEv = nullptr;
    UINT64 directVal = 0;

    ~SimCtx() {
        if (directEv) CloseHandle(directEv);
        if (directFence) directFence->Release();
        if (directCl) directCl->Release();
        if (directAlloc) directAlloc->Release();
        if (directQ) directQ->Release();
    }

    bool Init(ID3D12Device* d, PFN_D3D12SerializeRootSignatureFn s, PFN_D3DCompileFn c, HMODULE hD3d12) {
        dev = d;
        serializeRs = s;
        compile = c;
        if (hD3d12) {
            serializeVersionedRs = reinterpret_cast<PFN_D3D12SerializeVersionedRootSig>(
                GetProcAddress(hD3d12, "D3D12SerializeVersionedRootSignature"));
        }
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (FAILED(dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&directQ))) return false;
        if (FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                               __uuidof(ID3D12CommandAllocator), (void**)&directAlloc))) return false;
        if (FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, directAlloc, nullptr,
                                          __uuidof(ID3D12GraphicsCommandList), (void**)&directCl))) return false;
        directCl->Close();
        if (FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&directFence))) return false;
        directEv = CreateEventA(nullptr, FALSE, FALSE, nullptr);
        return directEv != nullptr;
    }

    bool BeginDirect() {
        if (FAILED(directAlloc->Reset())) return false;
        return SUCCEEDED(directCl->Reset(directAlloc, nullptr));
    }

    SimWaitResult FlushDirect(const char* phaseQueueTag) {
        directCl->Close();
        ID3D12CommandList* cls[] = { directCl };
        directQ->ExecuteCommandLists(1, cls);
        directVal++;
        if (FAILED(directQ->Signal(directFence, directVal))) {
            return { false, false, "signal_failed" };
        }
        return SimWaitFence(directFence, directEv, directVal, phaseQueueTag);
    }

    ID3D12Resource* CreateUploadBuffer(const void* data, UINT64 size) {
        D3D12_HEAP_PROPERTIES up = SimHeap(D3D12_HEAP_TYPE_UPLOAD);
        D3D12_RESOURCE_DESC bd = SimBuf(size);
        ID3D12Resource* res = nullptr;
        if (FAILED(dev->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &bd,
                                                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                __uuidof(ID3D12Resource), (void**)&res))) return nullptr;
        if (data) {
            void* p = nullptr;
            if (SUCCEEDED(res->Map(0, nullptr, &p)) && p) {
                std::memcpy(p, data, (size_t)size);
                res->Unmap(0, nullptr);
            }
        }
        return res;
    }

    ID3D12Resource* CreateReadbackBuffer(UINT64 size) {
        D3D12_HEAP_PROPERTIES rb = SimHeap(D3D12_HEAP_TYPE_READBACK);
        D3D12_RESOURCE_DESC bd = SimBuf(size);
        ID3D12Resource* res = nullptr;
        if (FAILED(dev->CreateCommittedResource(&rb, D3D12_HEAP_FLAG_NONE, &bd,
                                                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                __uuidof(ID3D12Resource), (void**)&res))) return nullptr;
        return res;
    }

    ID3D12Resource* CreateDefaultBuffer(UINT64 size, D3D12_RESOURCE_FLAGS flags,
                                        D3D12_RESOURCE_STATES initState = D3D12_RESOURCE_STATE_COMMON) {
        D3D12_HEAP_PROPERTIES def = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
        D3D12_RESOURCE_DESC bd = SimBuf(size, flags);
        ID3D12Resource* res = nullptr;
        if (FAILED(dev->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &bd,
                                                initState, nullptr,
                                                __uuidof(ID3D12Resource), (void**)&res))) return nullptr;
        return res;
    }

    bool ReadbackBytes(ID3D12Resource* srcBuf, UINT64 size, void* dstOut,
                       D3D12_RESOURCE_STATES curState, const char* phaseQueueTag, std::string* errOut) {
        ID3D12Resource* rb = CreateReadbackBuffer(size);
        if (!rb) {
            if (errOut) *errOut = "readback_alloc_failed";
            return false;
        }
        if (!BeginDirect()) {
            rb->Release();
            if (errOut) *errOut = "cmd_reset_failed";
            return false;
        }
        SimBarrier(directCl, srcBuf, curState, D3D12_RESOURCE_STATE_COPY_SOURCE);
        directCl->CopyBufferRegion(rb, 0, srcBuf, 0, size);
        SimBarrier(directCl, srcBuf, D3D12_RESOURCE_STATE_COPY_SOURCE, curState);
        SimWaitResult wr = FlushDirect(phaseQueueTag);
        if (!wr.ok) {
            rb->Release();
            if (errOut) *errOut = wr.errReason;
            return false;
        }
        void* p = nullptr;
        D3D12_RANGE rng{ 0, (SIZE_T)size };
        bool ok = false;
        if (SUCCEEDED(rb->Map(0, &rng, &p)) && p) {
            std::memcpy(dstOut, p, (size_t)size);
            D3D12_RANGE empty{ 0, 0 };
            rb->Unmap(0, &empty);
            ok = true;
        } else if (errOut) {
            *errOut = "readback_map_failed";
        }
        rb->Release();
        return ok;
    }
};

// Compact, strictly 7-bit ASCII, whitespace-free note sanitizer for D3DCompile error blobs
static std::string SanitizeCompileErr(ID3DBlob* err, size_t maxLen = 120) {
    if (!err || !err->GetBufferPointer() || err->GetBufferSize() == 0) return "";
    const char* raw = static_cast<const char*>(err->GetBufferPointer());
    size_t len = err->GetBufferSize();
    std::string out;
    out.reserve(std::min(len, maxLen));
    bool prevSep = false;
    for (size_t i = 0; i < len && out.size() < maxLen; i++) {
        unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c == '\0') break;
        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
            if (!out.empty() && !prevSep) {
                out.push_back('_');
                prevSep = true;
            }
        } else if (c >= 0x21 && c <= 0x7E) {
            out.push_back(static_cast<char>(c));
            prevSep = false;
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out;
}

// SM 5.0 (vs_5_0 / ps_5_0) shared draw shader for Phase 2 & Phase 4.
// Note: in ps_5_0, UAVs share output register namespace with SV_TARGET0 (slot 0),
// so outUav MUST bind to register(u1) to avoid FXC/vkd3d-shader error X4509.
// Note: CBBig packs 61 32-bit root constants as uint4[15] + uint (244 bytes exact)
// because HLSL scalar cbuffer arrays pad each element to a 16-byte register boundary.
static const char* kSimDrawHlsl = R"(
cbuffer CB0 : register(b0) {
    float4 cbTint;
    uint4 cbParams;
};
cbuffer CBBig : register(b1) {
    uint4 cbVec[15];
    uint cbTail;
};
Texture2D<float4> tex0 : register(t0);
RWStructuredBuffer<uint> outUav : register(u1);
SamplerState samp0 : register(s0);

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID) {
    float2 pos[3] = { float2(-1,-1), float2(-1,3), float2(3,-1) };
    float2 uv[3]  = { float2(0,1),   float2(0,-1), float2(2,1) };
    VSOut o;
    o.pos = float4(pos[vid], 0.0f, 1.0f);
    o.uv  = uv[vid];
    return o;
}

float4 PSMainTables(VSOut input) : SV_TARGET0 {
    float4 t = tex0.SampleLevel(samp0, saturate(input.uv), 0);
    uint sum = cbTail;
    for (uint i = 0; i < 15; i++) {
        uint4 v = cbVec[i];
        sum += v.x + v.y + v.z + v.w;
    }
    if (cbParams.x == 1) outUav[0] = sum ^ 0x42A1u;
    float bias = (sum == cbParams.y) ? 0.1f : -1.0f;
    return float4(saturate(t.rgb * cbTint.rgb + bias), 1.0f);
}

float4 PSMainSolid(VSOut input) : SV_TARGET0 {
    outUav[0] = cbParams.x + (uint)(input.uv.x * 0.0f);
    return cbTint;
}
)";

static const char* kSimDepthHlsl = R"(
Texture2D<float> depthTex   : register(t0);
Texture2D<uint2> stencilTex : register(t1);

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut VSDepthGeo(uint vid : SV_VertexID) {
    float2 pos[3] = { float2(-0.5f,-0.5f), float2(0.0f,0.75f), float2(0.75f,-0.5f) };
    VSOut o;
    o.pos = float4(pos[vid], 0.25f, 1.0f);
    o.uv = float2(0, 0);
    return o;
}

float4 PSDepthGeo(VSOut input) : SV_TARGET {
    return float4(input.uv.x * 0.0f, 0, 0, 1);
}

VSOut VSSampleFS(uint vid : SV_VertexID) {
    float2 pos[3] = { float2(-1,-1), float2(-1,3), float2(3,-1) };
    float2 uv[3]  = { float2(0,1),   float2(0,-1), float2(2,1) };
    VSOut o;
    o.pos = float4(pos[vid], 0.0f, 1.0f);
    o.uv  = uv[vid];
    return o;
}

float4 PSSampleDS(VSOut input) : SV_TARGET {
    int3 coord = int3((int)(saturate(input.uv.x) * 63.0f), (int)(saturate(input.uv.y) * 63.0f), 0);
    float d = depthTex.Load(coord);
    uint st = stencilTex.Load(coord).g;
    return float4(d, (float)st / 255.0f, 0.0f, 1.0f);
}
)";

static const char* kSimComputeHlsl = R"(
RWStructuredBuffer<uint> bufOut : register(u0);
[numthreads(64, 1, 1)]
void CSAsyncMix(uint3 tid : SV_DispatchThreadID) {
    uint x = tid.x * 2654435761u + 0x12345678u;
    for (uint i = 0; i < 64; i++) {
        x = (x ^ (x >> 13)) * 16777619u + i;
    }
    bufOut[tid.x] = x;
}

StructuredBuffer<uint> bufIn : register(t0);
[numthreads(64, 1, 1)]
void CSCrossCheck(uint3 tid : SV_DispatchThreadID) {
    bufOut[tid.x] = bufIn[tid.x] ^ 0xA55A5AA5u;
}
)";

static const char* kSimAppendHlsl = R"(
ConsumeStructuredBuffer<uint> inQueue : register(u0);
AppendStructuredBuffer<uint> outQueue : register(u1);
[numthreads(16, 1, 1)]
void CSAppendConsume(uint3 tid : SV_DispatchThreadID) {
    uint v = inQueue.Consume();
    if ((v & 1u) == 0u && tid.x < 16u) {
        outQueue.Append(v + 100u);
    }
}
)";

static const char* kSimTypedUavHlsl = R"(
RWTexture2D<uint> rwU32 : register(u0);
[numthreads(8, 8, 1)]
void CSTypedUavLoad(uint3 tid : SV_DispatchThreadID) {
    uint cur = rwU32[tid.xy];
    rwU32[tid.xy] = cur + 0x10u;
}
)";

} // namespace

Dx12ProbeReport ProbeDx12CapabilitiesFull(PFN_D3D12CreateDeviceFn createDeviceFn,
                                          ID3D12Device** outDevice,
                                          IDXGIFactory4** outFactory) {
    Dx12ProbeReport rep{};
    rep.d3d12DllLoaded = (createDeviceFn != nullptr);
    if (!createDeviceFn) return rep;

    IDXGIFactory4* fac4 = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), (void**)&fac4)) || !fac4) {
        return rep;
    }

    IDXGIAdapter1* chosen = nullptr;
    DXGI_ADAPTER_DESC1 chosenDesc{};
    for (UINT i = 0; ; i++) {
        IDXGIAdapter1* ad = nullptr;
        if (fac4->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        ad->GetDesc1(&desc);
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            ad->Release();
            continue;
        }
        chosen = ad;
        chosenDesc = desc;
        break;
    }

    if (!chosen) {
        fac4->Release();
        return rep;
    }
    rep.adapterFound = true;

    {
        char buf[128];
        WideCharToMultiByte(CP_UTF8, 0, chosenDesc.Description, -1, buf, sizeof(buf), nullptr, nullptr);
        rep.adapterName = buf;
    }
    rep.vendorId = chosenDesc.VendorId;
    rep.deviceId = chosenDesc.DeviceId;
    rep.vramMB = (uint64_t)(chosenDesc.DedicatedVideoMemory / (1024ULL * 1024ULL));
    {
        LARGE_INTEGER umdVer{};
        if (SUCCEEDED(chosen->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umdVer))) {
            char dv[64];
            std::snprintf(dv, sizeof(dv), "%u.%u.%u.%u",
                          (unsigned)HIWORD(umdVer.HighPart),
                          (unsigned)LOWORD(umdVer.HighPart),
                          (unsigned)HIWORD(umdVer.LowPart),
                          (unsigned)LOWORD(umdVer.LowPart));
            rep.driverVersion = dv;
        }
    }

    // Request D3D_FEATURE_LEVEL_12_0 first as mandated by Phase 0
    ID3D12Device* dev = nullptr;
    HRESULT hr12 = createDeviceFn(chosen, D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), (void**)&dev);
    rep.fl12_0Hresult = (uint32_t)hr12;
    if (SUCCEEDED(hr12) && dev) {
        rep.fl12_0RequestedSucceeded = true;
        rep.deviceCreated = true;
    } else {
        // Fallback probe at 11_0 solely to extract partial Caps if 12_0 rejected
        HRESULT hr11 = createDeviceFn(chosen, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&dev);
        if (SUCCEEDED(hr11) && dev) {
            rep.fl11_0FallbackSucceeded = true;
            rep.deviceCreated = true;
        }
    }
    chosen->Release();

    if (!rep.deviceCreated || !dev) {
        fac4->Release();
        return rep;
    }

    // Query negotiated feature level
    static const D3D_FEATURE_LEVEL flList[] = {
        D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0
    };
    D3D12_FEATURE_DATA_FEATURE_LEVELS flData{};
    flData.NumFeatureLevels = 4;
    flData.pFeatureLevelsRequested = flList;
    if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &flData, sizeof(flData)))) {
        rep.negotiatedFeatureLevel = (uint32_t)flData.MaxSupportedFeatureLevel;
    } else {
        rep.negotiatedFeatureLevel = rep.fl12_0RequestedSucceeded ? (uint32_t)D3D_FEATURE_LEVEL_12_0
                                                                  : (uint32_t)D3D_FEATURE_LEVEL_11_0;
    }

    // Version-safe CheckFeatureSupport queries (FAILED per struct = unsupported)
    {
        D3D12_FEATURE_DATA_D3D12_OPTIONS opts{};
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &opts, sizeof(opts)))) {
            rep.optionsQueried = true;
            rep.resourceBindingTier = (int)opts.ResourceBindingTier;
            rep.conservativeRasterTier = (int)opts.ConservativeRasterizationTier;
            rep.tiledResourcesTier = (int)opts.TiledResourcesTier;
            rep.typedUavLoadAdditionalFormats = (opts.TypedUAVLoadAdditionalFormats != FALSE);
            rep.rovsSupported = (opts.ROVsSupported != FALSE);
            rep.standardSwizzle64KBSupported = (opts.StandardSwizzle64KBSupported != FALSE);
        }
    }
    {
        BcnD3D12RootSig rs{};
        rs.HighestVersion = 0x2; // D3D_ROOT_SIGNATURE_VERSION_1_1
        if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)12, &rs, sizeof(rs)))) {
            rep.rootSigQueried = true;
            rep.maxRootSigVersion = rs.HighestVersion;
            rep.maxRootSigDwords = 64u;
        } else {
            BcnD3D12RootSig rs10{};
            rs10.HighestVersion = 0x1;
            if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)12, &rs10, sizeof(rs10)))) {
                rep.rootSigQueried = true;
                rep.maxRootSigVersion = rs10.HighestVersion;
                rep.maxRootSigDwords = 64u;
            }
        }
    }
    {
        static const UINT kSmTargets[5] = { 0x67u, 0x66u, 0x65u, 0x62u, 0x60u };
        for (UINT smTgt : kSmTargets) {
            BcnD3D12ShaderModel sm{};
            sm.HighestShaderModel = smTgt;
            if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)7, &sm, sizeof(sm)))) {
                rep.smQueried = true;
                rep.highestShaderModel = sm.HighestShaderModel;
                rep.smSupported[0] = (sm.HighestShaderModel >= 0x60u);
                rep.smSupported[1] = (sm.HighestShaderModel >= 0x62u);
                rep.smSupported[2] = (sm.HighestShaderModel >= 0x65u);
                rep.smSupported[3] = (sm.HighestShaderModel >= 0x66u);
                rep.smSupported[4] = (sm.HighestShaderModel >= 0x67u);
                break;
            }
        }
    }
    {
        BcnD3D12Options1 o1{};
        if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)8, &o1, sizeof(o1)))) {
            rep.options1Queried = true;
            rep.waveOps = (o1.WaveOps != FALSE);
            rep.waveLaneMin = o1.WaveLaneCountMin;
            rep.waveLaneMax = o1.WaveLaneCountMax;
            rep.int64ShaderOps = (o1.Int64ShaderOps != FALSE);
        }
    }
    {
        BcnD3D12Options5 o5{};
        if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)27, &o5, sizeof(o5)))) {
            rep.options5Queried = true;
            rep.renderPassesTier = (int)o5.RenderPassesTier;
            rep.raytracingTier = (int)o5.RaytracingTier;
        }
    }
    {
        BcnD3D12Options6 o6{};
        if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)30, &o6, sizeof(o6)))) {
            rep.options6Queried = true;
            rep.vrsAdditionalRates = (o6.AdditionalShadingRatesSupported != FALSE);
            rep.vrsTier = (int)o6.VariableShadingRateTier;
            rep.vrsTileSize = o6.ShadingRateImageTileSize;
        }
    }
    {
        BcnD3D12Options7 o7{};
        if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)32, &o7, sizeof(o7)))) {
            rep.options7Queried = true;
            rep.meshShaderTier = (int)o7.MeshShaderTier;
            rep.samplerFeedbackTier = (int)o7.SamplerFeedbackTier;
        }
    }
    {
        BcnD3D12Options12 o12{};
        if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)40, &o12, sizeof(o12)))) {
            rep.options12Queried = true;
            rep.enhancedBarriersSupported = (o12.EnhancedBarriersSupported != FALSE);
            rep.relaxedFormatCastingSupported = (o12.RelaxedFormatCastingSupported != FALSE);
        }
    }
    {
        BcnD3D12Options19 o19{};
        if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)47, &o19, sizeof(o19)))) {
            rep.options19Queried = true;
            rep.maxViewDescriptorHeapSize = o19.MaxViewDescriptorHeapSize;
            rep.maxSamplerDescriptorHeapSize = o19.MaxSamplerDescriptorHeapSize;
            rep.maxSamplerHeapWithStatic = o19.MaxSamplerDescriptorHeapSizeWithStaticSamplers;
        }
    }

    auto rtSup = [&](DXGI_FORMAT rtf) -> bool {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{};
        fs.Format = rtf;
        return SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs))) &&
               ((fs.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) != 0);
    };
    rep.rtF32 = rtSup(DXGI_FORMAT_R32G32B32A32_FLOAT);
    rep.rtF16 = rtSup(DXGI_FORMAT_R16G16B16A16_FLOAT);
    rep.rtRgba8 = rtSup(DXGI_FORMAT_R8G8B8A8_UNORM);

    // Typed UAV Load count across standard vkd3d-proton format probe set
    static const DXGI_FORMAT kUavSet[] = {
        DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32B32A32_UINT,
        DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_UNORM,
        DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UINT,
        DXGI_FORMAT_R11G11B10_FLOAT, DXGI_FORMAT_R10G10B10A2_UNORM,
        DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R32_UINT
    };
    for (DXGI_FORMAT uf : kUavSet) {
        rep.typedUavLoadTotalChecked++;
        D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{};
        fs.Format = uf;
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs))) &&
            (fs.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD)) {
            rep.typedUavLoadSupportedCount++;
        }
    }

    struct Fmt14 { const char* name; DXGI_FORMAT fmt; };
    static const Fmt14 k14[14] = {
        { "BC1_UNORM",  DXGI_FORMAT_BC1_UNORM },
        { "BC1_SRGB",   DXGI_FORMAT_BC1_UNORM_SRGB },
        { "BC2_UNORM",  DXGI_FORMAT_BC2_UNORM },
        { "BC2_SRGB",   DXGI_FORMAT_BC2_UNORM_SRGB },
        { "BC3_UNORM",  DXGI_FORMAT_BC3_UNORM },
        { "BC3_SRGB",   DXGI_FORMAT_BC3_UNORM_SRGB },
        { "BC4_UNORM",  DXGI_FORMAT_BC4_UNORM },
        { "BC4_SNORM",  DXGI_FORMAT_BC4_SNORM },
        { "BC5_UNORM",  DXGI_FORMAT_BC5_UNORM },
        { "BC5_SNORM",  DXGI_FORMAT_BC5_SNORM },
        { "BC6H_UF16",  DXGI_FORMAT_BC6H_UF16 },
        { "BC6H_SF16",  DXGI_FORMAT_BC6H_SF16 },
        { "BC7_UNORM",  DXGI_FORMAT_BC7_UNORM },
        { "BC7_SRGB",   DXGI_FORMAT_BC7_UNORM_SRGB },
    };
    for (const auto& f : k14) {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{};
        fs.Format = f.fmt;
        bool ok = SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs)));
        Dx12ProbeReport::FormatRow fr{};
        fr.name = f.name;
        if (ok) {
            fr.support1 = (uint32_t)fs.Support1;
            fr.support2 = (uint32_t)fs.Support2;
            fr.tex2dSample = (fs.Support1 & D3D12_FORMAT_SUPPORT1_TEXTURE2D) &&
                             (fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE);
        }
        rep.bcnFormats.push_back(std::move(fr));
    }

    // Probe ExecuteIndirect / Device Generated Commands (VK_EXT_device_generated_commands)
    // so GUI Caps and Phase 8 explain why Phase 4 indirect tests skip when unsupported.
    {
        rep.dgcProbed = true;
        D3D12_INDIRECT_ARGUMENT_DESC argDraw{};
        argDraw.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
        D3D12_COMMAND_SIGNATURE_DESC csDrawDesc{ sizeof(D3D12_DRAW_ARGUMENTS), 1, &argDraw, 0 };
        ID3D12CommandSignature* sigDraw = nullptr;
        if (SUCCEEDED(dev->CreateCommandSignature(&csDrawDesc, nullptr,
                __uuidof(ID3D12CommandSignature), (void**)&sigDraw)) && sigDraw) {
            rep.indirectDrawSigSupported = true;
            sigDraw->Release();
        }

        HMODULE hD3d = GetModuleHandleA("d3d12.dll");
        auto serFn = hD3d ? reinterpret_cast<PFN_D3D12SerializeRootSignatureFn>(
            GetProcAddress(hD3d, "D3D12SerializeRootSignature")) : nullptr;
        if (serFn) {
            D3D12_ROOT_PARAMETER rp{};
            rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            rp.Constants = { 0, 0, 8 };
            D3D12_ROOT_SIGNATURE_DESC rsd{ 1, &rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
            ID3DBlob* rsBlob = nullptr;
            ID3D12RootSignature* rs = nullptr;
            if (SUCCEEDED(serFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, nullptr)) && rsBlob) {
                if (SUCCEEDED(dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                        __uuidof(ID3D12RootSignature), (void**)&rs)) && rs) {
                    struct ProbeMdiCmd { UINT paramVal; D3D12_DRAW_ARGUMENTS draw; };
                    D3D12_INDIRECT_ARGUMENT_DESC argMdi[2]{};
                    argMdi[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
                    argMdi[0].Constant.RootParameterIndex = 0;
                    argMdi[0].Constant.DestOffsetIn32BitValues = 4;
                    argMdi[0].Constant.Num32BitValuesToSet = 1;
                    argMdi[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
                    D3D12_COMMAND_SIGNATURE_DESC csMdiDesc{ sizeof(ProbeMdiCmd), 2, argMdi, 0 };
                    ID3D12CommandSignature* sigMdi = nullptr;
                    if (SUCCEEDED(dev->CreateCommandSignature(&csMdiDesc, rs,
                            __uuidof(ID3D12CommandSignature), (void**)&sigMdi)) && sigMdi) {
                        rep.deviceGeneratedCommandsSupported = true;
                        sigMdi->Release();
                    }
                    rs->Release();
                }
                rsBlob->Release();
            }
        }
    }

    if (outDevice) *outDevice = dev;
    else dev->Release();
    if (outFactory) *outFactory = fac4;
    else fac4->Release();
    return rep;
}

int RunDx12SimulationPhases(ID3D12Device* dev,
                            PFN_D3D12SerializeRootSignatureFn serializeRsFn,
                            PFN_D3DCompileFn compileFn,
                            HMODULE hD3d12,
                            const Options& opt,
                            const Dx12ProbeReport& probe,
                            const SimRowCallback& recordRow,
                            bool runPhase0Row,
                            bool runPhases1To7,
                            bool runPhase8Probes,
                            VerifyProgressTracker* progress,
                            const SimCommentCallback& emitComment) {
    int totalUploads = 0;

    // -----------------------------------------------------------------
    // Phase 0: Device Probe Row
    // -----------------------------------------------------------------
    if (runPhase0Row && SimPhaseEnabled(opt, 0)) {
        ResultRow r{};
        r.case_name = "sim_phase0_device";
        r.fmt = std::string("D3D12_FL") + FeatureLevelLabel(probe.negotiatedFeatureLevel);
        r.vke = "D3D12CreateDevice_FL12_0";
        r.w = 1; r.h = 1; r.mips = 1; r.layers = 1;
        r.mode = "probe";
        char nbuf[128];
        std::snprintf(nbuf, sizeof(nbuf), "fl=%s,hr=0x%08X,tier=%d,sm=%s",
                      FeatureLevelLabel(probe.negotiatedFeatureLevel).c_str(),
                      (unsigned)probe.fl12_0Hresult,
                      probe.resourceBindingTier,
                      ShaderModelLabel(probe.highestShaderModel).c_str());
        r.note = nbuf;
        if (!probe.fl12_0RequestedSucceeded) {
            r.skipped = true;
            r.reason = "fl12_0_unsupported";
            recordRow(r, true);
        } else {
            r.limit = 0.0f;
            recordRow(r, false);
        }
    }

    SimCtx ctx;
    if (!dev || !serializeRsFn || !ctx.Init(dev, serializeRsFn, compileFn, hD3d12)) {
        return totalUploads;
    }

    auto makeSimRow = [&](const char* name, const char* fmt, const char* vke,
                          int w, int h, const char* mode, float limit = 0.0f) {
        ResultRow r{};
        r.case_name = name;
        r.fmt = fmt;
        r.vke = vke;
        r.w = w; r.h = h; r.mips = 1; r.layers = 1;
        r.mode = mode;
        r.limit = limit;
        return r;
    };

    bool dx12PrereqHeapReady = false;
    bool phase1Ran1k = false;

    // -----------------------------------------------------------------
    // Phases 1–7 (Run when runPhases1To7 && SimPhaseEnabled)
    // -----------------------------------------------------------------
    if (runPhases1To7 && SimPhaseEnabled(opt, 1)) {
        // Heap capability query
        {
            ResultRow r = makeSimRow("sim_phase1_heap_caps", "HEAP_LIMITS", "GetCapability", 1, 1, "probe");
            char nbuf[128];
            std::snprintf(nbuf, sizeof(nbuf), "cbv_srv_uav=%u,sampler=%u,tier=%d",
                          (unsigned)probe.EffectiveCbvSrvUavHeapLimit(),
                          (unsigned)probe.EffectiveSamplerHeapLimit(),
                          probe.resourceBindingTier);
            r.note = nbuf;
            if (probe.EffectiveCbvSrvUavHeapLimit() == 0) {
                r.skipped = true; r.reason = "heap_limit_zero";
                recordRow(r, true);
            } else {
                recordRow(r, false);
            }
        }

        // Validate bundled SM 6.5 DXIL container
        bool csDxilOk = ValidateDxilContainer(kDxilBindlessCs65, sizeof(kDxilBindlessCs65), 0x50065u);
        UINT viewLimit = probe.EffectiveCbvSrvUavHeapLimit();
        bool sm65Ok = probe.smSupported[2]; // 6.5+

        auto buildBindlessRs = [&](bool variableCount) -> ID3D12RootSignature* {
            ID3DBlob* rsBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            ID3D12RootSignature* rs = nullptr;
            if (ctx.serializeVersionedRs && probe.maxRootSigVersion >= 2) {
                BcnDescriptorRange1 rCbv{ D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 0, 0, 0x2u /*VOLATILE*/, 0 };
                BcnDescriptorRange1 rSrvTex{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, variableCount ? UINT_MAX : 1024u, 0, 0, 0x2u, 0 };
                BcnDescriptorRange1 rSrvBuf{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, variableCount ? UINT_MAX : 1024u, 0, 1, 0x2u, 0 };
                BcnDescriptorRange1 rUav{ D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0x2u, 0 };

                BcnRootParameter1 params[4]{};
                for (int k = 0; k < 4; k++) {
                    params[k].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                    params[k].DescriptorTable.NumDescriptorRanges = 1;
                    params[k].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                }
                params[0].DescriptorTable.pDescriptorRanges = &rCbv;
                params[1].DescriptorTable.pDescriptorRanges = &rSrvTex;
                params[2].DescriptorTable.pDescriptorRanges = &rSrvBuf;
                params[3].DescriptorTable.pDescriptorRanges = &rUav;

                BcnVersionedRootSignatureDesc vdesc{};
                vdesc.Version = 2; // 1.1
                vdesc.Desc_1_1.NumParameters = 4;
                vdesc.Desc_1_1.pParameters = params;
                if (SUCCEEDED(ctx.serializeVersionedRs(&vdesc, &rsBlob, &errBlob)) && rsBlob) {
                    dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                                             __uuidof(ID3D12RootSignature), (void**)&rs);
                }
                if (errBlob) { errBlob->Release(); errBlob = nullptr; }
                if (rsBlob) { rsBlob->Release(); rsBlob = nullptr; }
            }
            if (!rs) {
                D3D12_DESCRIPTOR_RANGE r0{ D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 0, 0, 0 };
                D3D12_DESCRIPTOR_RANGE r1{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, variableCount ? UINT_MAX : 1024u, 0, 0, 0 };
                D3D12_DESCRIPTOR_RANGE r2{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, variableCount ? UINT_MAX : 1024u, 0, 1, 0 };
                D3D12_DESCRIPTOR_RANGE r3{ D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0 };
                D3D12_ROOT_PARAMETER p[4]{};
                for (int k = 0; k < 4; k++) {
                    p[k].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                    p[k].DescriptorTable.NumDescriptorRanges = 1;
                    p[k].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                }
                p[0].DescriptorTable.pDescriptorRanges = &r0;
                p[1].DescriptorTable.pDescriptorRanges = &r1;
                p[2].DescriptorTable.pDescriptorRanges = &r2;
                p[3].DescriptorTable.pDescriptorRanges = &r3;
                D3D12_ROOT_SIGNATURE_DESC rsd{ 4, p, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errBlob)) && rsBlob) {
                    dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                                             __uuidof(ID3D12RootSignature), (void**)&rs);
                }
                if (errBlob) errBlob->Release();
                if (rsBlob) rsBlob->Release();
            }
            return rs;
        };

        auto runHeapRung = [&](const char* caseName, const char* fmtLabel, UINT rungSize, bool partialTest) {
            ResultRow r = makeSimRow(caseName, fmtLabel, "DescriptorHeap", (int)rungSize, 1, "compute");
            double t0 = SimNowMs();
            if (rungSize == 1000000u && !opt.dx12_heavy) {
                r.not_run = true;
                r.reason = "dx12_heavy_not_enabled";
                char nb[64];
                std::snprintf(nb, sizeof(nb), "phase0_uab_limit=%u", (unsigned)viewLimit);
                r.note = nb;
                recordRow(r, false);
                return;
            }
            if (rungSize > viewLimit) {
                r.skipped = true;
                char rb[64];
                std::snprintf(rb, sizeof(rb), "exceeds_phase0_uab_limit_%u", (unsigned)viewLimit);
                r.reason = rb;
                recordRow(r, rungSize <= 65536u);
                return;
            }
            if (!sm65Ok || !csDxilOk) {
                r.skipped = true;
                r.reason = !sm65Ok ? "sm6_5_unsupported" : "dxil_blob_invalid";
                recordRow(r, true);
                return;
            }

            D3D12_DESCRIPTOR_HEAP_DESC hd{};
            hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            hd.NumDescriptors = rungSize;
            hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            ID3D12DescriptorHeap* heap = nullptr;
            HRESULT hrHeap = dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&heap);
            if (FAILED(hrHeap) || !heap) {
                r.skipped = true;
                char rb[64];
                std::snprintf(rb, sizeof(rb), "heap_alloc_limit_0x%08X", (unsigned)hrHeap);
                r.reason = rb;
                recordRow(r, rungSize <= 65536u);
                return;
            }

            ID3D12RootSignature* rs = buildBindlessRs(partialTest);
            if (!rs) {
                heap->Release();
                r.reason = "bindless_rootsig_failed";
                r.max_delta = 1.0f;
                r.ms = (int)(SimNowMs() - t0);
                recordRow(r, false);
                return;
            }

            D3D12_COMPUTE_PIPELINE_STATE_DESC cpd{};
            cpd.pRootSignature = rs;
            cpd.CS = { kDxilBindlessCs65, sizeof(kDxilBindlessCs65) };
            ID3D12PipelineState* pso = nullptr;
            HRESULT hrPso = dev->CreateComputePipelineState(&cpd, __uuidof(ID3D12PipelineState), (void**)&pso);
            if (FAILED(hrPso) || !pso) {
                rs->Release();
                heap->Release();
                r.skipped = true;
                char rb[64];
                std::snprintf(rb, sizeof(rb), "dxil_cs65_pso_0x%08X", (unsigned)hrPso);
                r.reason = rb;
                recordRow(r, false);
                return;
            }

            UINT inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            // Slot layout: [0]=CBV b0, [1]=UAV u0, [texSlot]=Texture2D, [bufSlot]=StructuredBuffer
            UINT texSlot = partialTest ? 19u : std::min(rungSize - 2u, 513u);
            UINT bufSlot = partialTest ? 37u : std::min(rungSize - 1u, 777u);
            const uint32_t kTexVal = 0xA55A1234u;
            const uint32_t kBufVal = 0x5A0F4321u;
            const uint32_t kExpectedXor = kTexVal ^ kBufVal;

            struct CBData { uint32_t texIdx, bufIdx, elemIdx, outSlot; } cbData{ texSlot, bufSlot, 3u, 0u };
            uint32_t cbPadded[64]{};
            std::memcpy(cbPadded, &cbData, sizeof(cbData));
            ID3D12Resource* cbRes = ctx.CreateUploadBuffer(cbPadded, 256);

            uint32_t sbufData[8] = { 0, 1, 2, kBufVal, 4, 5, 6, 7 };
            ID3D12Resource* sbufUp = ctx.CreateUploadBuffer(sbufData, sizeof(sbufData));
            ID3D12Resource* sbuf = ctx.CreateDefaultBuffer(sizeof(sbufData), D3D12_RESOURCE_FLAG_NONE);
            ID3D12Resource* uavBuf = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);

            D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
            D3D12_RESOURCE_DESC td = SimTex2D(4, 4, DXGI_FORMAT_R32G32B32A32_UINT);
            ID3D12Resource* tex = nullptr;
            dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &td,
                                         D3D12_RESOURCE_STATE_COMMON, nullptr,
                                         __uuidof(ID3D12Resource), (void**)&tex);
            std::vector<uint32_t> texUpData(64, 0);
            texUpData[0] = kTexVal; texUpData[1] = 1u; texUpData[2] = 2u; texUpData[3] = 3u;
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
            UINT64 texUpBytes = 0;
            if (tex) dev->GetCopyableFootprints(&td, 0, 1, 0, &fp, nullptr, nullptr, &texUpBytes);
            ID3D12Resource* texUp = tex ? ctx.CreateUploadBuffer(nullptr, std::max<UINT64>(texUpBytes, 256)) : nullptr;

            if (!cbRes || !sbufUp || !sbuf || !uavBuf || !tex || !texUp) {
                if (texUp) texUp->Release();
                if (tex) tex->Release();
                if (uavBuf) uavBuf->Release();
                if (sbuf) sbuf->Release();
                if (sbufUp) sbufUp->Release();
                if (cbRes) cbRes->Release();
                pso->Release(); rs->Release(); heap->Release();
                r.reason = "resource_alloc_failed";
                r.max_delta = 1.0f;
                recordRow(r, false);
                return;
            }

            {
                void* p = nullptr;
                if (SUCCEEDED(texUp->Map(0, nullptr, &p)) && p) {
                    std::memcpy(static_cast<uint8_t*>(p) + fp.Offset, texUpData.data(), 16 * 4);
                    texUp->Unmap(0, nullptr);
                }
            }

            D3D12_CPU_DESCRIPTOR_HANDLE cpu0 = heap->GetCPUDescriptorHandleForHeapStart();
            D3D12_CPU_DESCRIPTOR_HANDLE hCbv = { cpu0.ptr };
            D3D12_CPU_DESCRIPTOR_HANDLE hUav = { cpu0.ptr + inc };
            D3D12_CPU_DESCRIPTOR_HANDLE hTex = { cpu0.ptr + (SIZE_T)texSlot * inc };
            D3D12_CPU_DESCRIPTOR_HANDLE hBuf = { cpu0.ptr + (SIZE_T)bufSlot * inc };

            D3D12_CONSTANT_BUFFER_VIEW_DESC cbvd{ cbRes->GetGPUVirtualAddress(), 256 };
            dev->CreateConstantBufferView(&cbvd, hCbv);

            D3D12_UNORDERED_ACCESS_VIEW_DESC uavd{};
            uavd.Format = DXGI_FORMAT_UNKNOWN;
            uavd.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            uavd.Buffer.NumElements = 16;
            uavd.Buffer.StructureByteStride = 4;
            dev->CreateUnorderedAccessView(uavBuf, nullptr, &uavd, hUav);

            D3D12_SHADER_RESOURCE_VIEW_DESC srvTex{};
            srvTex.Format = DXGI_FORMAT_R32G32B32A32_UINT;
            srvTex.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvTex.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvTex.Texture2D.MipLevels = 1;
            dev->CreateShaderResourceView(tex, &srvTex, hTex);

            D3D12_SHADER_RESOURCE_VIEW_DESC srvBuf{};
            srvBuf.Format = DXGI_FORMAT_UNKNOWN;
            srvBuf.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            srvBuf.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvBuf.Buffer.NumElements = 8;
            srvBuf.Buffer.StructureByteStride = 4;
            dev->CreateShaderResourceView(sbuf, &srvBuf, hBuf);

            ctx.BeginDirect();
            SimBarrier(ctx.directCl, sbuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            ctx.directCl->CopyBufferRegion(sbuf, 0, sbufUp, 0, sizeof(sbufData));
            SimBarrier(ctx.directCl, sbuf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

            SimBarrier(ctx.directCl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            D3D12_TEXTURE_COPY_LOCATION dstL{ tex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
            D3D12_TEXTURE_COPY_LOCATION srcL{};
            srcL.pResource = texUp;
            srcL.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            srcL.PlacedFootprint = fp;
            ctx.directCl->CopyTextureRegion(&dstL, 0, 0, 0, &srcL, nullptr);
            SimBarrier(ctx.directCl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            SimBarrier(ctx.directCl, uavBuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

            ID3D12DescriptorHeap* heaps[] = { heap };
            ctx.directCl->SetDescriptorHeaps(1, heaps);
            ctx.directCl->SetComputeRootSignature(rs);
            ctx.directCl->SetPipelineState(pso);
            D3D12_GPU_DESCRIPTOR_HANDLE gpu0 = heap->GetGPUDescriptorHandleForHeapStart();
            ctx.directCl->SetComputeRootDescriptorTable(0, gpu0);
            ctx.directCl->SetComputeRootDescriptorTable(1, gpu0);
            ctx.directCl->SetComputeRootDescriptorTable(2, gpu0);
            ctx.directCl->SetComputeRootDescriptorTable(3, { gpu0.ptr + inc });
            ctx.directCl->Dispatch(1, 1, 1);
            totalUploads += 2;

            SimWaitResult wr = ctx.FlushDirect("phase1_direct");
            if (!wr.ok) {
                r.reason = wr.errReason;
                r.max_delta = 1.0f;
            } else {
                uint32_t rbOut[16]{};
                std::string rbErr;
                if (!ctx.ReadbackBytes(uavBuf, sizeof(rbOut), rbOut,
                                       D3D12_RESOURCE_STATE_UNORDERED_ACCESS, "phase1_direct", &rbErr)) {
                    r.reason = rbErr;
                    r.max_delta = 1.0f;
                } else {
                    char nb[128];
                    std::snprintf(nb, sizeof(nb), "heap=%u,got=0x%08X,exp=0x%08X",
                                  (unsigned)rungSize, rbOut[0], kExpectedXor);
                    r.note = nb;
                    if (rbOut[0] != kExpectedXor) {
                        r.reason = "bindless_readback_mismatch";
                        r.max_delta = 1.0f;
                    } else {
                        r.raw_min = 1.0f; r.raw_max = 1.0f;
                    }
                }
            }

            texUp->Release(); tex->Release(); uavBuf->Release();
            sbuf->Release(); sbufUp->Release(); cbRes->Release();
            pso->Release(); rs->Release(); heap->Release();
            r.ms = (int)(SimNowMs() - t0);
            if (rungSize == 1024u) {
                phase1Ran1k = true;
                dx12PrereqHeapReady = (!r.skipped && !r.not_run && r.reason.empty());
            }
            recordRow(r, false);
        };

        runHeapRung("sim_phase1_heap_1k", "CBV_SRV_UAV_1K", 1024u, false);
        runHeapRung("sim_phase1_heap_64k", "CBV_SRV_UAV_64K", 65536u, false);
        runHeapRung("sim_phase1_heap_1m", "CBV_SRV_UAV_1M", 1000000u, false);
        runHeapRung("sim_phase1_partially_bound", "BINDLESS_ARRAY", 2048u, true);
    }

    // If Phase 1 did not run (e.g. --sim=phase8 / --sim=phase9), probe 1K SHADER_VISIBLE heap + RS readiness once
    if (!phase1Ran1k && ((runPhase8Probes && SimPhaseEnabled(opt, 8)) || (runPhases1To7 && SimPhaseEnabled(opt, 9)))) {
        D3D12_DESCRIPTOR_HEAP_DESC hd{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1024u, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
        ID3D12DescriptorHeap* probeHeap = nullptr;
        if (SUCCEEDED(dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&probeHeap)) && probeHeap) {
            D3D12_ROOT_SIGNATURE_DESC rsd{ 0, nullptr, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
            ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
            if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                if (SUCCEEDED(dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(),
                                                       __uuidof(ID3D12RootSignature), (void**)&rs)) && rs) {
                    dx12PrereqHeapReady = true;
                    rs->Release();
                }
                rsB->Release();
            }
            probeHeap->Release();
        }
    }

    // -----------------------------------------------------------------
    // Phase 2: Root Signatures Like Games Write Them
    // -----------------------------------------------------------------
    if (runPhases1To7 && SimPhaseEnabled(opt, 2)) {
        ResultRow rTbl = makeSimRow("sim_phase2_rootsig_tables_64dw", "ROOTSIG_V1_64DW", "DescriptorTable+Const61", 64, 64, "shader");
        ResultRow rInl = makeSimRow("sim_phase2_rootsig_inline_desc", "ROOTSIG_V1_INLINE", "RootCBV_SRV_UAV", 64, 64, "shader");

        if (probe.maxRootSigDwords < 64u) {
            rTbl.skipped = true;
            rTbl.reason = "max_root_dwords_below_64";
            recordRow(rTbl, true);
            rInl.skipped = true;
            rInl.reason = "max_root_dwords_below_64";
            recordRow(rInl, true);
        } else if (!compileFn) {
            rTbl.skipped = true; rTbl.reason = "d3dcompiler_unavailable"; recordRow(rTbl, true);
            rInl.skipped = true; rInl.reason = "d3dcompiler_unavailable"; recordRow(rInl, true);
        } else {
            ID3DBlob* vs = nullptr; ID3DBlob* psT = nullptr; ID3DBlob* psS = nullptr; ID3DBlob* err = nullptr;
            std::string errNote;
            HRESULT hrVs = compileFn(kSimDrawHlsl, std::strlen(kSimDrawHlsl), nullptr, nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs, &err);
            if (FAILED(hrVs) || !vs) {
                errNote = "vs:" + SanitizeCompileErr(err);
            }
            if (err) { err->Release(); err = nullptr; }
            HRESULT hrPsT = compileFn(kSimDrawHlsl, std::strlen(kSimDrawHlsl), nullptr, nullptr, nullptr, "PSMainTables", "ps_5_0", 0, 0, &psT, &err);
            if ((FAILED(hrPsT) || !psT) && errNote.empty()) {
                errNote = "psT:" + SanitizeCompileErr(err);
            }
            if (err) { err->Release(); err = nullptr; }
            HRESULT hrPsS = compileFn(kSimDrawHlsl, std::strlen(kSimDrawHlsl), nullptr, nullptr, nullptr, "PSMainSolid", "ps_5_0", 0, 0, &psS, &err);
            if ((FAILED(hrPsS) || !psS) && errNote.empty()) {
                errNote = "psS:" + SanitizeCompileErr(err);
            }
            if (err) { err->Release(); err = nullptr; }

            if (!vs || !psT || !psS) {
                if (vs) vs->Release();
                if (psT) psT->Release();
                if (psS) psS->Release();
                rTbl.note = errNote;
                rInl.note = errNote;
                rTbl.reason = "compile_failed"; rTbl.max_delta = 1.0f; recordRow(rTbl, false);
                rInl.reason = "compile_failed"; rInl.max_delta = 1.0f; recordRow(rInl, false);
            } else {
                // Subcase A: 3 tables (1+1+1 dwords) + 61 32-bit root constants = 64-dword ABI ceiling + static sampler
                double t0 = SimNowMs();
                D3D12_DESCRIPTOR_RANGE rCbv{ D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 0, 0, 0 };
                D3D12_DESCRIPTOR_RANGE rSrv{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 };
                D3D12_DESCRIPTOR_RANGE rUav{ D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 1, 0, 0 }; // u1 (avoids ps_5_0 SV_TARGET0 clash)
                D3D12_ROOT_PARAMETER rpA[4]{};
                rpA[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                rpA[0].DescriptorTable = { 1, &rCbv };
                rpA[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                rpA[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                rpA[1].DescriptorTable = { 1, &rSrv };
                rpA[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                rpA[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                rpA[2].DescriptorTable = { 1, &rUav };
                rpA[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                rpA[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                rpA[3].Constants = { 1, 0, 61 }; // b1, 61 dwords -> total 64 dwords!
                rpA[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                D3D12_STATIC_SAMPLER_DESC samp{};
                samp.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
                samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                samp.MaxLOD = D3D12_FLOAT32_MAX;
                samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                D3D12_ROOT_SIGNATURE_DESC rsdA{ 4, rpA, 1, &samp, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                ID3DBlob* rsBlob = nullptr;
                ID3D12RootSignature* rsA = nullptr;
                if (SUCCEEDED(serializeRsFn(&rsdA, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, nullptr)) && rsBlob) {
                    dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                                             __uuidof(ID3D12RootSignature), (void**)&rsA);
                    rsBlob->Release();
                }

                D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
                psoDesc.pRootSignature = rsA;
                psoDesc.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
                psoDesc.PS = { psT->GetBufferPointer(), psT->GetBufferSize() };
                psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                psoDesc.SampleMask = UINT_MAX;
                psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                psoDesc.NumRenderTargets = 1;
                psoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
                psoDesc.SampleDesc.Count = 1;

                ID3D12PipelineState* psoA = nullptr;
                if (rsA) dev->CreateGraphicsPipelineState(&psoDesc, __uuidof(ID3D12PipelineState), (void**)&psoA);

                D3D12_DESCRIPTOR_HEAP_DESC hdSrv{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hSrv = nullptr; ID3D12DescriptorHeap* hRtv = nullptr;
                dev->CreateDescriptorHeap(&hdSrv, __uuidof(ID3D12DescriptorHeap), (void**)&hSrv);
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);

                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC rtDesc = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                D3D12_RESOURCE_DESC txDesc = SimTex2D(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM);
                ID3D12Resource* rtTex = nullptr; ID3D12Resource* srTex = nullptr;
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtDesc, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                             __uuidof(ID3D12Resource), (void**)&rtTex);
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &txDesc, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                             __uuidof(ID3D12Resource), (void**)&srTex);

                uint32_t expectedSum = 0;
                uint32_t cVals[61]{};
                for (uint32_t i = 0; i < 61; i++) { cVals[i] = i + 1u; expectedSum += cVals[i]; }
                struct CB0Data { float tint[4]; uint32_t p[4]; uint32_t pad[56]; } cb0{ { 0.5f, 0.8f, 0.2f, 1.0f }, { 1u, expectedSum, 0u, 0u }, {} };
                ID3D12Resource* cbRes = ctx.CreateUploadBuffer(&cb0, sizeof(cb0));
                ID3D12Resource* uavRes = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);

                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpTx{}, fpRt{};
                UINT64 txUpBytes = 0, rtRbBytes = 0;
                if (srTex) dev->GetCopyableFootprints(&txDesc, 0, 1, 0, &fpTx, nullptr, nullptr, &txUpBytes);
                if (rtTex) dev->GetCopyableFootprints(&rtDesc, 0, 1, 0, &fpRt, nullptr, nullptr, &rtRbBytes);
                std::vector<uint8_t> txPixels(std::max<size_t>((size_t)txUpBytes, 256), 0);
                for (UINT y = 0; y < 4; y++) {
                    for (UINT x = 0; x < 4; x++) {
                        size_t off = (size_t)fpTx.Offset + y * fpTx.Footprint.RowPitch + x * 4;
                        txPixels[off + 0] = 200; txPixels[off + 1] = 100; txPixels[off + 2] = 50; txPixels[off + 3] = 255;
                    }
                }
                ID3D12Resource* txUp = ctx.CreateUploadBuffer(txPixels.data(), std::max<UINT64>(txUpBytes, 256));
                ID3D12Resource* rbRt = ctx.CreateReadbackBuffer(std::max<UINT64>(rtRbBytes, 256));

                if (rsA && psoA && hSrv && hRtv && rtTex && srTex && cbRes && uavRes && txUp && rbRt) {
                    UINT inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                    D3D12_CPU_DESCRIPTOR_HANDLE c0 = hSrv->GetCPUDescriptorHandleForHeapStart();
                    D3D12_CONSTANT_BUFFER_VIEW_DESC cbvd{ cbRes->GetGPUVirtualAddress(), 256 };
                    dev->CreateConstantBufferView(&cbvd, { c0.ptr });
                    D3D12_SHADER_RESOURCE_VIEW_DESC srvd{};
                    srvd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; srvd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    srvd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; srvd.Texture2D.MipLevels = 1;
                    dev->CreateShaderResourceView(srTex, &srvd, { c0.ptr + inc });
                    D3D12_UNORDERED_ACCESS_VIEW_DESC uavd{};
                    uavd.Format = DXGI_FORMAT_UNKNOWN; uavd.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                    uavd.Buffer.NumElements = 16; uavd.Buffer.StructureByteStride = 4;
                    dev->CreateUnorderedAccessView(uavRes, nullptr, &uavd, { c0.ptr + inc * 2 });

                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(rtTex, nullptr, rtvH);

                    ctx.BeginDirect();
                    SimBarrier(ctx.directCl, srTex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                    D3D12_TEXTURE_COPY_LOCATION dLoc{ srTex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    D3D12_TEXTURE_COPY_LOCATION sLoc{};
                    sLoc.pResource = txUp; sLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; sLoc.PlacedFootprint = fpTx;
                    ctx.directCl->CopyTextureRegion(&dLoc, 0, 0, 0, &sLoc, nullptr);
                    SimBarrier(ctx.directCl, srTex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    SimBarrier(ctx.directCl, uavRes, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

                    D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                    D3D12_RECT sc{ 0, 0, 64, 64 };
                    ctx.directCl->RSSetViewports(1, &vp);
                    ctx.directCl->RSSetScissorRects(1, &sc);
                    ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                    ID3D12DescriptorHeap* hs[] = { hSrv };
                    ctx.directCl->SetDescriptorHeaps(1, hs);
                    ctx.directCl->SetGraphicsRootSignature(rsA);
                    ctx.directCl->SetPipelineState(psoA);
                    D3D12_GPU_DESCRIPTOR_HANDLE g0 = hSrv->GetGPUDescriptorHandleForHeapStart();
                    ctx.directCl->SetGraphicsRootDescriptorTable(0, { g0.ptr });
                    ctx.directCl->SetGraphicsRootDescriptorTable(1, { g0.ptr + inc });
                    ctx.directCl->SetGraphicsRootDescriptorTable(2, { g0.ptr + inc * 2 });
                    ctx.directCl->SetGraphicsRoot32BitConstants(3, 61, cVals, 0);
                    ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    ctx.directCl->DrawInstanced(3, 1, 0, 0);

                    SimBarrier(ctx.directCl, rtTex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION rDst{}; rDst.pResource = rbRt; rDst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; rDst.PlacedFootprint = fpRt;
                    D3D12_TEXTURE_COPY_LOCATION rSrc{ rtTex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    ctx.directCl->CopyTextureRegion(&rDst, 0, 0, 0, &rSrc, nullptr);
                    totalUploads++;

                    SimWaitResult wr = ctx.FlushDirect("phase2_tables");
                    if (!wr.ok) {
                        rTbl.reason = wr.errReason; rTbl.max_delta = 1.0f;
                    } else {
                        uint8_t pix[4]{};
                        void* p = nullptr;
                        D3D12_RANGE readRng{ 0, (SIZE_T)std::max<UINT64>(rtRbBytes, 256) };
                        D3D12_RANGE emptyRng{ 0, 0 };
                        if (SUCCEEDED(rbRt->Map(0, &readRng, &p)) && p) {
                            std::memcpy(pix, static_cast<uint8_t*>(p) + fpRt.Offset, 4);
                            rbRt->Unmap(0, &emptyRng);
                        }
                        uint32_t uavOut[16]{};
                        std::string uErr;
                        ctx.ReadbackBytes(uavRes, sizeof(uavOut), uavOut, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, "phase2_tables", &uErr);
                        // Expected pixel: (200/255*0.5+0.1, 100/255*0.8+0.1, 50/255*0.2+0.1) = (~125, ~105, ~35)
                        bool pixOk = (pix[0] >= 115 && pix[0] <= 135 && pix[1] >= 95 && pix[1] <= 115 && uavOut[0] == (expectedSum ^ 0x42A1u));
                        char nb[128];
                        std::snprintf(nb, sizeof(nb), "dwords=64,rgb=%u/%u/%u,uav=0x%X", pix[0], pix[1], pix[2], uavOut[0]);
                        rTbl.note = nb;
                        if (!pixOk) { rTbl.reason = "rootsig_tables_mismatch"; rTbl.max_delta = 1.0f; }
                        else { rTbl.raw_min = 1.0f; rTbl.raw_max = 1.0f; }
                    }
                } else {
                    rTbl.reason = "rootsig_tables_setup_failed"; rTbl.max_delta = 1.0f;
                }
                rTbl.ms = (int)(SimNowMs() - t0);
                recordRow(rTbl, false);

                if (psoA) psoA->Release();
                if (rsA) rsA->Release();

                // Subcase B: Inline Root Descriptors (CBV, SRV, UAV — no descriptor table)
                double t1 = SimNowMs();
                D3D12_ROOT_PARAMETER rpB[3]{};
                rpB[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
                rpB[0].Descriptor = { 0, 0 };
                rpB[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                rpB[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
                rpB[1].Descriptor = { 0, 0 };
                rpB[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                rpB[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
                rpB[2].Descriptor = { 1, 0 }; // u1 (avoids ps_5_0 SV_TARGET0 clash)
                rpB[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_ROOT_SIGNATURE_DESC rsdB{ 3, rpB, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                ID3D12RootSignature* rsB = nullptr;
                ID3DBlob* rsBBlob = nullptr;
                if (SUCCEEDED(serializeRsFn(&rsdB, D3D_ROOT_SIGNATURE_VERSION_1, &rsBBlob, nullptr)) && rsBBlob) {
                    dev->CreateRootSignature(0, rsBBlob->GetBufferPointer(), rsBBlob->GetBufferSize(),
                                             __uuidof(ID3D12RootSignature), (void**)&rsB);
                    rsBBlob->Release();
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDescB = psoDesc;
                psoDescB.pRootSignature = rsB;
                psoDescB.PS = { psS->GetBufferPointer(), psS->GetBufferSize() };
                ID3D12PipelineState* psoB = nullptr;
                if (rsB) dev->CreateGraphicsPipelineState(&psoDescB, __uuidof(ID3D12PipelineState), (void**)&psoB);

                if (rsB && psoB && rtTex && hRtv && cbRes && uavRes && rbRt) {
                    cb0.tint[0] = 0.25f; cb0.tint[1] = 0.75f; cb0.tint[2] = 0.5f; cb0.tint[3] = 1.0f;
                    cb0.p[0] = 0xCAFEBEEFu;
                    void* pm = nullptr;
                    if (SUCCEEDED(cbRes->Map(0, nullptr, &pm)) && pm) {
                        std::memcpy(pm, &cb0, sizeof(cb0));
                        cbRes->Unmap(0, nullptr);
                    }
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    ctx.BeginDirect();
                    SimBarrier(ctx.directCl, rtTex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                    D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                    D3D12_RECT sc{ 0, 0, 64, 64 };
                    ctx.directCl->RSSetViewports(1, &vp);
                    ctx.directCl->RSSetScissorRects(1, &sc);
                    ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                    ctx.directCl->SetGraphicsRootSignature(rsB);
                    ctx.directCl->SetPipelineState(psoB);
                    ctx.directCl->SetGraphicsRootConstantBufferView(0, cbRes->GetGPUVirtualAddress());
                    ctx.directCl->SetGraphicsRootShaderResourceView(1, cbRes->GetGPUVirtualAddress());
                    ctx.directCl->SetGraphicsRootUnorderedAccessView(2, uavRes->GetGPUVirtualAddress());
                    ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    ctx.directCl->DrawInstanced(3, 1, 0, 0);

                    SimBarrier(ctx.directCl, rtTex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION rDst{}; rDst.pResource = rbRt; rDst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; rDst.PlacedFootprint = fpRt;
                    D3D12_TEXTURE_COPY_LOCATION rSrc{ rtTex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    ctx.directCl->CopyTextureRegion(&rDst, 0, 0, 0, &rSrc, nullptr);
                    SimWaitResult wr = ctx.FlushDirect("phase2_inline");
                    if (!wr.ok) {
                        rInl.reason = wr.errReason; rInl.max_delta = 1.0f;
                    } else {
                        uint8_t pix[4]{};
                        void* p = nullptr;
                        D3D12_RANGE readRng{ 0, (SIZE_T)std::max<UINT64>(rtRbBytes, 256) };
                        D3D12_RANGE emptyRng{ 0, 0 };
                        if (SUCCEEDED(rbRt->Map(0, &readRng, &p)) && p) {
                            std::memcpy(pix, static_cast<uint8_t*>(p) + fpRt.Offset, 4);
                            rbRt->Unmap(0, &emptyRng);
                        }
                        uint32_t uavOut[16]{};
                        std::string uErr;
                        ctx.ReadbackBytes(uavRes, sizeof(uavOut), uavOut, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, "phase2_inline", &uErr);
                        bool okInl = (std::abs((int)pix[0] - 64) <= 3 && std::abs((int)pix[1] - 191) <= 3 && uavOut[0] == 0xCAFEBEEFu);
                        char nb[128];
                        std::snprintf(nb, sizeof(nb), "rgb=%u/%u/%u,uav=0x%X", pix[0], pix[1], pix[2], uavOut[0]);
                        rInl.note = nb;
                        if (!okInl) { rInl.reason = "rootsig_inline_mismatch"; rInl.max_delta = 1.0f; }
                        else { rInl.raw_min = 1.0f; rInl.raw_max = 1.0f; }
                    }
                } else {
                    rInl.reason = "rootsig_inline_setup_failed"; rInl.max_delta = 1.0f;
                }
                rInl.ms = (int)(SimNowMs() - t1);
                recordRow(rInl, false);

                if (psoB) psoB->Release();
                if (rsB) rsB->Release();
                if (rbRt) rbRt->Release();
                if (txUp) txUp->Release();
                if (uavRes) uavRes->Release();
                if (cbRes) cbRes->Release();
                if (srTex) srTex->Release();
                if (rtTex) rtTex->Release();
                if (hRtv) hRtv->Release();
                if (hSrv) hSrv->Release();
                vs->Release(); psT->Release(); psS->Release();
            }
        }
    }

    // -----------------------------------------------------------------
    // Phase 3: Fences, Timelines, Cross-Queue & Async Compute
    // -----------------------------------------------------------------
    if (runPhases1To7 && SimPhaseEnabled(opt, 3)) {
        // 3a: Monotonic fence progression with bounded 5,000 ms timeout guard
        {
            ResultRow r = makeSimRow("sim_phase3_fence_monotonic", "DIRECT_FENCE", "SignalWait", 1, 1, "queue");
            double t0 = SimNowMs();
            ID3D12Fence* f = nullptr;
            HANDLE ev = CreateEventA(nullptr, FALSE, FALSE, nullptr);
            if (FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&f)) || !f || !ev) {
                if (ev) CloseHandle(ev);
                if (f) f->Release();
                r.reason = "fence_create_failed"; r.max_delta = 1.0f;
            } else {
                UINT64 prevObs = 0;
                bool okMono = true;
                for (UINT64 step = 1; step <= 8; step++) {
                    if (FAILED(ctx.directQ->Signal(f, step * 100ull))) {
                        r.reason = "fence_signal_failed"; okMono = false; break;
                    }
                    SimWaitResult wr = SimWaitFence(f, ev, step * 100ull, "phase3_direct");
                    if (!wr.ok) {
                        r.reason = wr.errReason; okMono = false; break;
                    }
                    UINT64 obs = f->GetCompletedValue();
                    if (obs < step * 100ull || obs <= prevObs) {
                        r.reason = "fence_non_monotonic"; okMono = false; break;
                    }
                    prevObs = obs;
                }
                CloseHandle(ev);
                f->Release();
                if (!okMono) r.max_delta = 1.0f;
                else { r.raw_min = 1.0f; r.raw_max = 1.0f; r.note = "8_steps_monotonic,timeout_guard=5000ms"; }
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 3b + 3c: Compute Queue -> Fence -> Direct Queue + Async Compute Heavy-Safe Work
        {
            ResultRow rCross = makeSimRow("sim_phase3_cross_queue", "COMPUTE_TO_DIRECT", "CrossQueueFence", 64, 1, "queue");
            ResultRow rAsync = makeSimRow("sim_phase3_async_compute", "ASYNC_COMPUTE", "ComputeBarrierDirect", 2048, 1, "queue");
            double t0 = SimNowMs();

            bool queueFallbackDirect = false;
            ID3D12CommandQueue* compQ = nullptr;
            D3D12_COMMAND_LIST_TYPE compType = D3D12_COMMAND_LIST_TYPE_COMPUTE;
            D3D12_COMMAND_QUEUE_DESC cqd{}; cqd.Type = compType;
            if (FAILED(dev->CreateCommandQueue(&cqd, __uuidof(ID3D12CommandQueue), (void**)&compQ)) || !compQ) {
                queueFallbackDirect = true;
                compType = D3D12_COMMAND_LIST_TYPE_DIRECT;
                cqd.Type = compType;
                dev->CreateCommandQueue(&cqd, __uuidof(ID3D12CommandQueue), (void**)&compQ);
            }
            ID3D12CommandAllocator* compAlloc = nullptr;
            ID3D12GraphicsCommandList* compCl = nullptr;
            ID3D12Fence* crossFence = nullptr;
            HANDLE crossEv = CreateEventA(nullptr, FALSE, FALSE, nullptr);
            if (compQ) {
                dev->CreateCommandAllocator(compType, __uuidof(ID3D12CommandAllocator), (void**)&compAlloc);
                if (compAlloc) dev->CreateCommandList(0, compType, compAlloc, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&compCl);
                dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&crossFence);
            }

            ID3DBlob* csAsync = nullptr; ID3DBlob* csCheck = nullptr;
            if (compileFn) {
                compileFn(kSimComputeHlsl, std::strlen(kSimComputeHlsl), nullptr, nullptr, nullptr, "CSAsyncMix", "cs_5_0", 0, 0, &csAsync, nullptr);
                compileFn(kSimComputeHlsl, std::strlen(kSimComputeHlsl), nullptr, nullptr, nullptr, "CSCrossCheck", "cs_5_0", 0, 0, &csCheck, nullptr);
            }

            if (!compQ || !compAlloc || !compCl || !crossFence || !crossEv || !csAsync || !csCheck) {
                if (csAsync) csAsync->Release();
                if (csCheck) csCheck->Release();
                if (crossEv) CloseHandle(crossEv);
                if (crossFence) crossFence->Release();
                if (compCl) compCl->Release();
                if (compAlloc) compAlloc->Release();
                if (compQ) compQ->Release();
                rCross.skipped = true; rCross.reason = "compute_queue_unavailable"; recordRow(rCross, true);
                rAsync.skipped = true; rAsync.reason = "compute_queue_unavailable"; recordRow(rAsync, true);
            } else {
                // Root sig: t0 (SRV table), u0 (UAV table)
                D3D12_DESCRIPTOR_RANGE rSrv{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 };
                D3D12_DESCRIPTOR_RANGE rUav{ D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0 };
                D3D12_ROOT_PARAMETER rp[2]{};
                rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[0].DescriptorTable = { 1, &rSrv };
                rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable = { 1, &rUav };
                D3D12_ROOT_SIGNATURE_DESC rsd{ 2, rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                ID3DBlob* rsBlob = nullptr;
                ID3D12RootSignature* rs = nullptr;
                if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, nullptr)) && rsBlob) {
                    dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                                             __uuidof(ID3D12RootSignature), (void**)&rs);
                    rsBlob->Release();
                }
                ID3D12PipelineState* psoAsync = nullptr; ID3D12PipelineState* psoCheck = nullptr;
                if (rs) {
                    D3D12_COMPUTE_PIPELINE_STATE_DESC cpd1{ rs, { csAsync->GetBufferPointer(), csAsync->GetBufferSize() }, 0, {}, D3D12_PIPELINE_STATE_FLAG_NONE };
                    D3D12_COMPUTE_PIPELINE_STATE_DESC cpd2{ rs, { csCheck->GetBufferPointer(), csCheck->GetBufferSize() }, 0, {}, D3D12_PIPELINE_STATE_FLAG_NONE };
                    dev->CreateComputePipelineState(&cpd1, __uuidof(ID3D12PipelineState), (void**)&psoAsync);
                    dev->CreateComputePipelineState(&cpd2, __uuidof(ID3D12PipelineState), (void**)&psoCheck);
                }

                const UINT kCount = 2048; // 32 groups x 64 threads -> fast on Mali, exercises async wave
                const UINT64 kBytes = (UINT64)kCount * 4ull;
                ID3D12Resource* asyncBuf = ctx.CreateDefaultBuffer(kBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                ID3D12Resource* finalBuf = ctx.CreateDefaultBuffer(kBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                D3D12_DESCRIPTOR_HEAP_DESC hd{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                ID3D12DescriptorHeap* heap = nullptr;
                dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&heap);

                if (rs && psoAsync && psoCheck && asyncBuf && finalBuf && heap) {
                    UINT inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                    D3D12_CPU_DESCRIPTOR_HANDLE c0 = heap->GetCPUDescriptorHandleForHeapStart();
                    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
                    sd.Format = DXGI_FORMAT_UNKNOWN; sd.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    sd.Buffer.NumElements = kCount; sd.Buffer.StructureByteStride = 4;
                    dev->CreateShaderResourceView(asyncBuf, &sd, c0);
                    D3D12_UNORDERED_ACCESS_VIEW_DESC ud{};
                    ud.Format = DXGI_FORMAT_UNKNOWN; ud.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                    ud.Buffer.NumElements = kCount; ud.Buffer.StructureByteStride = 4;
                    // Step 1 on compute queue writes asyncBuf; step 2 on direct queue reads asyncBuf -> writes finalBuf
                    D3D12_DESCRIPTOR_HEAP_DESC hdComp{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                    ID3D12DescriptorHeap* heapComp = nullptr;
                    dev->CreateDescriptorHeap(&hdComp, __uuidof(ID3D12DescriptorHeap), (void**)&heapComp);
                    dev->CreateUnorderedAccessView(asyncBuf, nullptr, &ud, heapComp->GetCPUDescriptorHandleForHeapStart());
                    dev->CreateUnorderedAccessView(finalBuf, nullptr, &ud, { c0.ptr + inc });

                    // Execute on COMPUTE queue
                    compCl->SetDescriptorHeaps(1, &heapComp);
                    compCl->SetComputeRootSignature(rs);
                    compCl->SetPipelineState(psoAsync);
                    compCl->SetComputeRootDescriptorTable(1, heapComp->GetGPUDescriptorHandleForHeapStart());
                    compCl->Dispatch(kCount / 64u, 1, 1);
                    SimUavBarrier(compCl, asyncBuf);
                    compCl->Close();
                    ID3D12CommandList* cList[] = { compCl };
                    compQ->ExecuteCommandLists(1, cList);
                    compQ->Signal(crossFence, 1ull);

                    // Wait cleanly on DIRECT queue + CPU guard check on compute fence
                    ctx.directQ->Wait(crossFence, 1ull);
                    ctx.BeginDirect();
                    SimBarrier(ctx.directCl, asyncBuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    SimBarrier(ctx.directCl, finalBuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    ctx.directCl->SetDescriptorHeaps(1, &heap);
                    ctx.directCl->SetComputeRootSignature(rs);
                    ctx.directCl->SetPipelineState(psoCheck);
                    D3D12_GPU_DESCRIPTOR_HANDLE g0 = heap->GetGPUDescriptorHandleForHeapStart();
                    ctx.directCl->SetComputeRootDescriptorTable(0, g0);
                    ctx.directCl->SetComputeRootDescriptorTable(1, { g0.ptr + inc });
                    ctx.directCl->Dispatch(kCount / 64u, 1, 1);

                    SimWaitResult wrC = SimWaitFence(crossFence, crossEv, 1ull, "phase3_compute");
                    SimWaitResult wrD = ctx.FlushDirect("phase3_direct");
                    if (!wrC.ok) {
                        rCross.reason = wrC.errReason; rCross.max_delta = 1.0f;
                        rAsync.reason = wrC.errReason; rAsync.max_delta = 1.0f;
                    } else if (!wrD.ok) {
                        rCross.reason = wrD.errReason; rCross.max_delta = 1.0f;
                        rAsync.reason = wrD.errReason; rAsync.max_delta = 1.0f;
                    } else {
                        std::vector<uint32_t> rb(kCount, 0);
                        std::string errStr;
                        if (!ctx.ReadbackBytes(finalBuf, kBytes, rb.data(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, "phase3_direct", &errStr)) {
                            rCross.reason = errStr; rCross.max_delta = 1.0f;
                            rAsync.reason = errStr; rAsync.max_delta = 1.0f;
                        } else {
                            int bad = 0;
                            for (UINT tid = 0; tid < kCount; tid++) {
                                uint32_t x = tid * 2654435761u + 0x12345678u;
                                for (uint32_t i = 0; i < 64u; i++) x = (x ^ (x >> 13)) * 16777619u + i;
                                uint32_t expVal = x ^ 0xA55A5AA5u;
                                if (rb[tid] != expVal) bad++;
                            }
                            char nb[128];
                            std::snprintf(nb, sizeof(nb), "queue_fallback=%s,mismatches=%d",
                                          queueFallbackDirect ? "direct" : "none", bad);
                            rCross.note = nb;
                            rAsync.note = nb;
                            if (bad > 0) {
                                rCross.reason = "cross_queue_mismatch"; rCross.max_delta = 1.0f;
                                rAsync.reason = "async_compute_mismatch"; rAsync.max_delta = 1.0f;
                            } else {
                                rCross.raw_min = 1.0f; rCross.raw_max = 1.0f;
                                rAsync.raw_min = 1.0f; rAsync.raw_max = 1.0f;
                            }
                        }
                    }
                    if (heapComp) heapComp->Release();
                } else {
                    rCross.reason = "async_setup_failed"; rCross.max_delta = 1.0f;
                    rAsync.reason = "async_setup_failed"; rAsync.max_delta = 1.0f;
                }

                if (heap) heap->Release();
                if (finalBuf) finalBuf->Release();
                if (asyncBuf) asyncBuf->Release();
                if (psoCheck) psoCheck->Release();
                if (psoAsync) psoAsync->Release();
                if (rs) rs->Release();
                csAsync->Release();
                csCheck->Release();
                CloseHandle(crossEv);
                crossFence->Release();
                compCl->Release();
                compAlloc->Release();
                compQ->Release();
                int msElapsed = (int)(SimNowMs() - t0);
                rCross.ms = msElapsed; rAsync.ms = msElapsed;
                recordRow(rCross, false);
                recordRow(rAsync, false);
            }
        }
    }

    // -----------------------------------------------------------------
    // Phase 4: GPU-Driven Work (ExecuteIndirect + CountBuffer + Predication)
    // -----------------------------------------------------------------
    if (runPhases1To7 && SimPhaseEnabled(opt, 4)) {
        ResultRow rBas = makeSimRow("sim_phase4_indirect_basic", "EXECUTE_INDIRECT", "DrawIndirect", 64, 64, "indirect");
        ResultRow rPrd = makeSimRow("sim_phase4_indirect_predicated", "EXECUTE_INDIRECT_PRED", "CountBuffer+Predication", 64, 64, "indirect");
        ResultRow rMdi = makeSimRow("sim_phase4_indirect_multidraw", "MULTI_DRAW_INDIRECT", "MultiCommandSig", 64, 64, "indirect");

        ID3DBlob* vs = nullptr; ID3DBlob* ps = nullptr; ID3DBlob* err = nullptr;
        std::string compErr;
        if (compileFn) {
            HRESULT hrVs = compileFn(kSimDrawHlsl, std::strlen(kSimDrawHlsl), nullptr, nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs, &err);
            if (FAILED(hrVs) || !vs) compErr = "vs:" + SanitizeCompileErr(err);
            if (err) { err->Release(); err = nullptr; }
            HRESULT hrPs = compileFn(kSimDrawHlsl, std::strlen(kSimDrawHlsl), nullptr, nullptr, nullptr, "PSMainSolid", "ps_5_0", 0, 0, &ps, &err);
            if ((FAILED(hrPs) || !ps) && compErr.empty()) compErr = "ps:" + SanitizeCompileErr(err);
            if (err) { err->Release(); err = nullptr; }
        }
        // Root sig: [0]=8 Root Constants (b0), [1]=Root UAV (u1, avoids ps_5_0 SV_TARGET0 clash)
        D3D12_ROOT_PARAMETER rp[2]{};
        rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        rp[0].Constants = { 0, 0, 8 };
        rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        rp[1].Descriptor = { 1, 0 };
        D3D12_ROOT_SIGNATURE_DESC rsd{ 2, rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
        ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
        if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
            dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(),
                                     __uuidof(ID3D12RootSignature), (void**)&rs);
            rsB->Release();
        }

        // Command Signature 1: DrawInstanced only
        D3D12_INDIRECT_ARGUMENT_DESC argDraw{};
        argDraw.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
        D3D12_COMMAND_SIGNATURE_DESC csDrawDesc{ sizeof(D3D12_DRAW_ARGUMENTS), 1, &argDraw, 0 };
        ID3D12CommandSignature* sigDraw = nullptr;
        HRESULT hrSigDraw = dev->CreateCommandSignature(&csDrawDesc, nullptr, __uuidof(ID3D12CommandSignature), (void**)&sigDraw);

        // Command Signature 2: 1 Root Constant + DrawInstanced (Multi-Draw Indirect)
        struct MdiCmd { UINT paramVal; D3D12_DRAW_ARGUMENTS draw; };
        D3D12_INDIRECT_ARGUMENT_DESC argMdi[2]{};
        argMdi[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
        argMdi[0].Constant.RootParameterIndex = 0;
        argMdi[0].Constant.DestOffsetIn32BitValues = 4; // cbParams.x
        argMdi[0].Constant.Num32BitValuesToSet = 1;
        argMdi[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
        D3D12_COMMAND_SIGNATURE_DESC csMdiDesc{ sizeof(MdiCmd), 2, argMdi, 0 };
        ID3D12CommandSignature* sigMdi = nullptr;
        HRESULT hrSigMdi = E_FAIL;
        if (rs) {
            hrSigMdi = dev->CreateCommandSignature(&csMdiDesc, rs, __uuidof(ID3D12CommandSignature), (void**)&sigMdi);
        }

        ID3D12PipelineState* pso = nullptr;
        if (rs && vs && ps) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = rs;
            pd.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
            pd.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
            pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            pd.SampleDesc.Count = 1;
            dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso);
        }

        D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
        D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        ID3D12DescriptorHeap* hRtv = nullptr; ID3D12Resource* rtTex = nullptr;
        dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
        dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                     __uuidof(ID3D12Resource), (void**)&rtTex);
        ID3D12Resource* uavBuf = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);

        auto emitDgcSkip = [&](ResultRow& r, HRESULT hr) {
            char nb[48];
            std::snprintf(nb, sizeof(nb), "hr=0x%08X", (unsigned)hr);
            r.skipped = true;
            r.reason = "device_generated_commands_unsupported";
            r.note = nb;
            // Informational skip (same class as Phase 8): do NOT count in required_skipped
            recordRow(r, false);
        };

        if (!compileFn) {
            rBas.skipped = true; rBas.reason = "d3dcompiler_unavailable"; recordRow(rBas, true);
            rPrd.skipped = true; rPrd.reason = "d3dcompiler_unavailable"; recordRow(rPrd, true);
            rMdi.skipped = true; rMdi.reason = "d3dcompiler_unavailable"; recordRow(rMdi, true);
        } else if (!vs || !ps) {
            rBas.reason = "compile_failed"; rBas.note = compErr; rBas.max_delta = 1.0f; recordRow(rBas, false);
            rPrd.reason = "compile_failed"; rPrd.note = compErr; rPrd.max_delta = 1.0f; recordRow(rPrd, false);
            rMdi.reason = "compile_failed"; rMdi.note = compErr; rMdi.max_delta = 1.0f; recordRow(rMdi, false);
        } else if (!rs || !pso || !hRtv || !rtTex || !uavBuf) {
            rBas.reason = "indirect_setup_failed"; rBas.max_delta = 1.0f; recordRow(rBas, false);
            rPrd.reason = "indirect_setup_failed"; rPrd.max_delta = 1.0f; recordRow(rPrd, false);
            rMdi.reason = "indirect_setup_failed"; rMdi.max_delta = 1.0f; recordRow(rMdi, false);
        } else if (!sigDraw && !sigMdi) {
            // Neither command signature supported (e.g. vkd3d-proton without VK_EXT_device_generated_commands)
            emitDgcSkip(rBas, hrSigDraw);
            emitDgcSkip(rPrd, hrSigDraw);
            emitDgcSkip(rMdi, hrSigMdi);
        } else {
            D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
            dev->CreateRenderTargetView(rtTex, nullptr, rtvH);

            // Upload argument, count (1), predication (val=0 and val=1), zero buffers
            D3D12_DRAW_ARGUMENTS drawArgs{ 3, 1, 0, 0 };
            uint32_t cntVal = 1u;
            uint64_t predVals[2] = { 0ull, 1ull };
            uint32_t zeros[16]{};
            ID3D12Resource* argUp = ctx.CreateUploadBuffer(&drawArgs, sizeof(drawArgs));
            ID3D12Resource* cntUp = ctx.CreateUploadBuffer(&cntVal, sizeof(cntVal));
            ID3D12Resource* prdUp = ctx.CreateUploadBuffer(predVals, sizeof(predVals));
            ID3D12Resource* zUp = ctx.CreateUploadBuffer(zeros, sizeof(zeros));
            MdiCmd mdiCmds[4]{
                { 0x101u, { 3, 1, 0, 0 } },
                { 0x202u, { 3, 1, 0, 0 } },
                { 0x303u, { 3, 1, 0, 0 } },
                { 0x404u, { 3, 1, 0, 0 } },
            };
            ID3D12Resource* mdiUp = ctx.CreateUploadBuffer(mdiCmds, sizeof(mdiCmds));
            ID3D12Resource* argDef = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_NONE);
            ID3D12Resource* cntDef = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_NONE);
            ID3D12Resource* prdDef = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_NONE);
            ID3D12Resource* mdiDef = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_NONE);

            if (!argUp || !cntUp || !prdUp || !zUp || !mdiUp || !argDef || !cntDef || !prdDef || !mdiDef) {
                if (!sigDraw) { emitDgcSkip(rBas, hrSigDraw); emitDgcSkip(rPrd, hrSigDraw); }
                else {
                    rBas.reason = "indirect_setup_failed"; rBas.max_delta = 1.0f; recordRow(rBas, false);
                    rPrd.reason = "indirect_setup_failed"; rPrd.max_delta = 1.0f; recordRow(rPrd, false);
                }
                if (!sigMdi) { emitDgcSkip(rMdi, hrSigMdi); }
                else {
                    rMdi.reason = "indirect_setup_failed"; rMdi.max_delta = 1.0f; recordRow(rMdi, false);
                }
            } else {
                auto copyAllArgs = [&]() {
                    ctx.BeginDirect();
                    SimBarrier(ctx.directCl, argDef, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                    SimBarrier(ctx.directCl, cntDef, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                    SimBarrier(ctx.directCl, prdDef, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                    SimBarrier(ctx.directCl, mdiDef, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                    ctx.directCl->CopyBufferRegion(argDef, 0, argUp, 0, sizeof(drawArgs));
                    ctx.directCl->CopyBufferRegion(cntDef, 0, cntUp, 0, sizeof(cntVal));
                    ctx.directCl->CopyBufferRegion(prdDef, 0, prdUp, 0, sizeof(predVals));
                    ctx.directCl->CopyBufferRegion(mdiDef, 0, mdiUp, 0, sizeof(mdiCmds));
                    SimBarrier(ctx.directCl, argDef, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
                    SimBarrier(ctx.directCl, cntDef, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
                    SimBarrier(ctx.directCl, prdDef, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PREDICATION);
                    SimBarrier(ctx.directCl, mdiDef, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
                    ctx.FlushDirect("phase4_upload");
                };
                copyAllArgs();

                auto runIndirectSub = [&](ResultRow& r, UINT maxCmd, ID3D12CommandSignature* sig, ID3D12Resource* argBuf,
                                          ID3D12Resource* countBuf, bool usePred, UINT64 predOffset,
                                          uint32_t markerConst, uint32_t expectedOut) -> bool {
                    ctx.BeginDirect();
                    SimBarrier(ctx.directCl, uavBuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                    ctx.directCl->CopyBufferRegion(uavBuf, 0, zUp, 0, sizeof(zeros));
                    SimBarrier(ctx.directCl, uavBuf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

                    D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                    D3D12_RECT sc{ 0, 0, 64, 64 };
                    ctx.directCl->RSSetViewports(1, &vp);
                    ctx.directCl->RSSetScissorRects(1, &sc);
                    ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                    ctx.directCl->SetGraphicsRootSignature(rs);
                    ctx.directCl->SetPipelineState(pso);
                    uint32_t rc[8]{ 0, 0, 0, 0x3F800000u, markerConst, 0, 0, 0 };
                    ctx.directCl->SetGraphicsRoot32BitConstants(0, 8, rc, 0);
                    ctx.directCl->SetGraphicsRootUnorderedAccessView(1, uavBuf->GetGPUVirtualAddress());
                    ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    if (usePred) ctx.directCl->SetPredication(prdDef, predOffset, D3D12_PREDICATION_OP_EQUAL_ZERO);
                    ctx.directCl->ExecuteIndirect(sig, maxCmd, argBuf, 0, countBuf, 0);
                    if (usePred) ctx.directCl->SetPredication(nullptr, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
                    SimBarrier(ctx.directCl, uavBuf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
                    SimWaitResult wr = ctx.FlushDirect("phase4_direct");
                    if (!wr.ok) { r.reason = wr.errReason; r.max_delta = 1.0f; return false; }

                    uint32_t rb[16]{}; std::string errS;
                    if (!ctx.ReadbackBytes(uavBuf, sizeof(rb), rb, D3D12_RESOURCE_STATE_COMMON, "phase4_direct", &errS)) {
                        r.reason = errS; r.max_delta = 1.0f; return false;
                    }
                    if (rb[0] != expectedOut) {
                        char nb[96];
                        std::snprintf(nb, sizeof(nb), "got=0x%X,exp=0x%X", rb[0], expectedOut);
                        r.note = nb;
                        r.reason = "indirect_value_mismatch"; r.max_delta = 1.0f;
                        return false;
                    }
                    return true;
                };

                // 4a & 4b: Basic ExecuteIndirect + Predication/CountBuffer (uses sigDraw)
                if (!sigDraw) {
                    emitDgcSkip(rBas, hrSigDraw);
                    emitDgcSkip(rPrd, hrSigDraw);
                } else {
                    double t0 = SimNowMs();
                    if (runIndirectSub(rBas, 1u, sigDraw, argDef, nullptr, false, 0ull, 0x777u, 0x777u)) {
                        rBas.raw_min = 1.0f; rBas.raw_max = 1.0f; rBas.note = "marker=0x777";
                    }
                    rBas.ms = (int)(SimNowMs() - t0);
                    recordRow(rBas, false);

                    double t1 = SimNowMs();
                    bool skipOk = runIndirectSub(rPrd, 1u, sigDraw, argDef, cntDef, true, 0ull, 0x888u, 0u);
                    bool drawOk = skipOk && runIndirectSub(rPrd, 1u, sigDraw, argDef, cntDef, true, 8ull, 0x888u, 0x888u);
                    if (drawOk) {
                        rPrd.raw_min = 1.0f; rPrd.raw_max = 1.0f; rPrd.note = "pred0_skipped=1,pred1_drawn=1";
                    }
                    rPrd.ms = (int)(SimNowMs() - t1);
                    recordRow(rPrd, false);
                }

                // 4c: Multi-draw indirect with root constant (uses sigMdi — requires VK_EXT_device_generated_commands)
                if (!sigMdi) {
                    emitDgcSkip(rMdi, hrSigMdi);
                } else {
                    double t2 = SimNowMs();
                    if (runIndirectSub(rMdi, 4u, sigMdi, mdiDef, nullptr, false, 0ull, 0u, 0x404u)) {
                        rMdi.raw_min = 1.0f; rMdi.raw_max = 1.0f; rMdi.note = "draws=4,final=0x404";
                    }
                    rMdi.ms = (int)(SimNowMs() - t2);
                    recordRow(rMdi, false);
                }
            }

            if (argUp) argUp->Release(); if (cntUp) cntUp->Release();
            if (prdUp) prdUp->Release(); if (zUp) zUp->Release(); if (mdiUp) mdiUp->Release();
            if (argDef) argDef->Release(); if (cntDef) cntDef->Release();
            if (prdDef) prdDef->Release(); if (mdiDef) mdiDef->Release();
        }
        if (uavBuf) uavBuf->Release();
        if (rtTex) rtTex->Release();
        if (hRtv) hRtv->Release();
        if (pso) pso->Release();
        if (sigMdi) sigMdi->Release();
        if (sigDraw) sigDraw->Release();
        if (rs) rs->Release();
        if (vs) vs->Release();
        if (ps) ps->Release();
    }

    // -----------------------------------------------------------------
    // Phase 5: UAV Clear, Typeless UAV, Typed UAV Load Sweep & Append/Consume
    // -----------------------------------------------------------------
    if (runPhases1To7 && SimPhaseEnabled(opt, 5)) {
        // 5a: ClearUnorderedAccessViewUint on R32_UINT Buffer
        {
            ResultRow r = makeSimRow("sim_phase5_clear_uav_buf", "R32_UINT_BUF", "ClearUAVUint", 64, 1, "uav");
            double t0 = SimNowMs();
            ID3D12Resource* buf = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            D3D12_DESCRIPTOR_HEAP_DESC hdGpu{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
            D3D12_DESCRIPTOR_HEAP_DESC hdCpu{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
            ID3D12DescriptorHeap* hGpu = nullptr; ID3D12DescriptorHeap* hCpu = nullptr;
            dev->CreateDescriptorHeap(&hdGpu, __uuidof(ID3D12DescriptorHeap), (void**)&hGpu);
            dev->CreateDescriptorHeap(&hdCpu, __uuidof(ID3D12DescriptorHeap), (void**)&hCpu);
            if (buf && hGpu && hCpu) {
                D3D12_UNORDERED_ACCESS_VIEW_DESC ud{};
                ud.Format = DXGI_FORMAT_R32_UINT; ud.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                ud.Buffer.NumElements = 64;
                dev->CreateUnorderedAccessView(buf, nullptr, &ud, hGpu->GetCPUDescriptorHandleForHeapStart());
                dev->CreateUnorderedAccessView(buf, nullptr, &ud, hCpu->GetCPUDescriptorHandleForHeapStart());

                ctx.BeginDirect();
                ctx.directCl->SetDescriptorHeaps(1, &hGpu);
                UINT vals[4] = { 0x13572468u, 0x13572468u, 0x13572468u, 0x13572468u };
                ctx.directCl->ClearUnorderedAccessViewUint(
                    hGpu->GetGPUDescriptorHandleForHeapStart(),
                    hCpu->GetCPUDescriptorHandleForHeapStart(),
                    buf, vals, 0, nullptr);
                SimWaitResult wr = ctx.FlushDirect("phase5_clearbuf");
                if (!wr.ok) { r.reason = wr.errReason; r.max_delta = 1.0f; }
                else {
                    uint32_t rb[64]{}; std::string e;
                    if (!ctx.ReadbackBytes(buf, 256, rb, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, "phase5_clearbuf", &e)) {
                        r.reason = e; r.max_delta = 1.0f;
                    } else if (rb[0] != 0x13572468u || rb[63] != 0x13572468u) {
                        r.reason = "clear_uav_buf_mismatch"; r.max_delta = 1.0f;
                    } else { r.raw_min = 1.0f; r.raw_max = 1.0f; }
                }
            } else { r.reason = "clear_uav_buf_alloc_failed"; r.max_delta = 1.0f; }
            if (hCpu) hCpu->Release(); if (hGpu) hGpu->Release(); if (buf) buf->Release();
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 5b: ClearUnorderedAccessViewFloat on R8G8B8A8_TYPELESS texture viewed as UNORM UAV
        {
            ResultRow r = makeSimRow("sim_phase5_clear_uav_tex", "R8G8B8A8_TYPELESS", "ClearUAVFloat", 64, 64, "uav");
            double t0 = SimNowMs();
            D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
            D3D12_RESOURCE_DESC td = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_TYPELESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            ID3D12Resource* tex = nullptr;
            dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                         __uuidof(ID3D12Resource), (void**)&tex);
            D3D12_DESCRIPTOR_HEAP_DESC hdGpu{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
            D3D12_DESCRIPTOR_HEAP_DESC hdCpu{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
            ID3D12DescriptorHeap* hGpu = nullptr; ID3D12DescriptorHeap* hCpu = nullptr;
            dev->CreateDescriptorHeap(&hdGpu, __uuidof(ID3D12DescriptorHeap), (void**)&hGpu);
            dev->CreateDescriptorHeap(&hdCpu, __uuidof(ID3D12DescriptorHeap), (void**)&hCpu);
            // Compute placed footprint with concrete UNORM format (avoids TYPELESS CopyTextureRegion format issues)
            D3D12_RESOURCE_DESC tdCopy = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{}; UINT64 rbSize = 0;
            if (tex) dev->GetCopyableFootprints(&tdCopy, 0, 1, 0, &fp, nullptr, nullptr, &rbSize);
            ID3D12Resource* rbBuf = (tex && rbSize > 0) ? ctx.CreateReadbackBuffer(rbSize) : nullptr;
            if (tex && hGpu && hCpu && rbBuf) {
                D3D12_UNORDERED_ACCESS_VIEW_DESC ud{};
                ud.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                ud.Texture2D.MipSlice = 0;
                ud.Texture2D.PlaneSlice = 0;
                dev->CreateUnorderedAccessView(tex, nullptr, &ud, hGpu->GetCPUDescriptorHandleForHeapStart());
                dev->CreateUnorderedAccessView(tex, nullptr, &ud, hCpu->GetCPUDescriptorHandleForHeapStart());

                // Command list 1: transition COMMON->UAV, ClearUAVFloat, UAV barrier, signal + wait fence
                ctx.BeginDirect();
                SimBarrier(ctx.directCl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                ctx.directCl->SetDescriptorHeaps(1, &hGpu);
                float col[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
                ctx.directCl->ClearUnorderedAccessViewFloat(
                    hGpu->GetGPUDescriptorHandleForHeapStart(),
                    hCpu->GetCPUDescriptorHandleForHeapStart(),
                    tex, col, 0, nullptr);
                SimUavBarrier(ctx.directCl, tex);
                SimWaitResult wrClear = ctx.FlushDirect("phase5_cleartex_clear");
                if (!wrClear.ok) {
                    r.reason = wrClear.errReason; r.max_delta = 1.0f;
                } else {
                    // Command list 2: transition UAV->COPY_SOURCE, CopyTextureRegion, signal + wait fence
                    ctx.BeginDirect();
                    SimBarrier(ctx.directCl, tex, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION dL{};
                    dL.pResource = rbBuf;
                    dL.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                    dL.PlacedFootprint = fp;
                    D3D12_TEXTURE_COPY_LOCATION sL{};
                    sL.pResource = tex;
                    sL.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    sL.SubresourceIndex = 0;
                    ctx.directCl->CopyTextureRegion(&dL, 0, 0, 0, &sL, nullptr);
                    SimWaitResult wrCopy = ctx.FlushDirect("phase5_cleartex_copy");
                    if (!wrCopy.ok) {
                        r.reason = wrCopy.errReason; r.max_delta = 1.0f;
                    } else {
                        uint8_t px[4]{};
                        bool mapOk = false;
                        UINT64 firstNz = UINT64_MAX;
                        uint8_t firstNzVal = 0;
                        D3D12_RANGE readRng{ 0, (SIZE_T)rbSize };
                        D3D12_RANGE emptyRng{ 0, 0 };
                        void* p = nullptr;
                        if (SUCCEEDED(rbBuf->Map(0, &readRng, &p)) && p) {
                            mapOk = true;
                            const uint8_t* bytes = static_cast<const uint8_t*>(p);
                            if (fp.Offset + 4 <= rbSize) {
                                std::memcpy(px, bytes + fp.Offset, 4);
                            }
                            for (UINT64 i = 0; i < rbSize; i++) {
                                if (bytes[i] != 0) {
                                    firstNz = i;
                                    firstNzVal = bytes[i];
                                    break;
                                }
                            }
                            rbBuf->Unmap(0, &emptyRng);
                        }
                        if (!mapOk) {
                            r.reason = "readback_map_failed"; r.max_delta = 1.0f;
                        } else {
                            bool ok = (std::abs((int)px[0] - 64) <= 2 &&
                                       std::abs((int)px[1] - 128) <= 2 &&
                                       std::abs((int)px[2] - 191) <= 2 &&
                                       px[3] >= 253);
                            if (ok) {
                                char nb[64];
                                std::snprintf(nb, sizeof(nb), "rgba=%u/%u/%u/%u", px[0], px[1], px[2], px[3]);
                                r.note = nb;
                                r.raw_min = 1.0f; r.raw_max = 1.0f;
                            } else {
                                char nb[192];
                                if (firstNz == UINT64_MAX) {
                                    std::snprintf(nb, sizeof(nb),
                                        "rgba=%u/%u/%u/%u,exp=64/128/191/255,pitch=%u,first_nz=all_zero",
                                        px[0], px[1], px[2], px[3], (unsigned)fp.Footprint.RowPitch);
                                } else {
                                    std::snprintf(nb, sizeof(nb),
                                        "rgba=%u/%u/%u/%u,exp=64/128/191/255,pitch=%u,first_nz=0x%llX(val=0x%02X)",
                                        px[0], px[1], px[2], px[3], (unsigned)fp.Footprint.RowPitch,
                                        (unsigned long long)firstNz, (unsigned)firstNzVal);
                                }
                                r.note = nb;
                                r.reason = "clear_uav_tex_mismatch"; r.max_delta = 1.0f;
                            }
                        }
                    }
                }
            } else { r.reason = "clear_uav_tex_alloc_failed"; r.max_delta = 1.0f; }
            if (rbBuf) rbBuf->Release(); if (hCpu) hCpu->Release(); if (hGpu) hGpu->Release(); if (tex) tex->Release();
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 5c: Typed UAV Load sweep across vkd3d-proton format set including BCn
        {
            struct UavFmt { const char* name; DXGI_FORMAT fmt; const char* vke; };
            static const UavFmt kSweeps[] = {
                { "R32_UINT",         DXGI_FORMAT_R32_UINT,         "R32_UINT" },
                { "R32G32B32A32_FLOAT", DXGI_FORMAT_R32G32B32A32_FLOAT, "R32G32B32A32_SFLOAT" },
                { "R16G16B16A16_FLOAT", DXGI_FORMAT_R16G16B16A16_FLOAT, "R16G16B16A16_SFLOAT" },
                { "R8G8B8A8_UNORM",   DXGI_FORMAT_R8G8B8A8_UNORM,   "R8G8B8A8_UNORM" },
                { "R11G11B10_FLOAT",  DXGI_FORMAT_R11G11B10_FLOAT,  "B10G11R11_UFLOAT_PACK32" },
                { "R10G10B10A2_UNORM",DXGI_FORMAT_R10G10B10A2_UNORM,"A2B10G10R10_UNORM_PACK32" },
                { "BC1_UNORM",        DXGI_FORMAT_BC1_UNORM,        "BC1_RGBA_UNORM_BLOCK" },
                { "BC3_UNORM",        DXGI_FORMAT_BC3_UNORM,        "BC3_UNORM_BLOCK" },
                { "BC7_UNORM",        DXGI_FORMAT_BC7_UNORM,        "BC7_UNORM_BLOCK" },
            };
            for (const auto& uf : kSweeps) {
                if (!opt.formats.empty() && !FormatEnabled(opt, uf.name)) continue;
                std::string cname = std::string("sim_phase5_typed_uav_") + uf.name;
                ResultRow r = makeSimRow(cname.c_str(), uf.name, uf.vke, 8, 8, "uav");
                D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{}; fs.Format = uf.fmt;
                bool loadSup = SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs))) &&
                               ((fs.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD) != 0);
                if (!loadSup) {
                    r.skipped = true; r.reason = "uav_typed_load_unsupported";
                    recordRow(r, false);
                    continue;
                }
                if (uf.fmt == DXGI_FORMAT_R32_UINT && compileFn) {
                    // Actually execute typed RWTexture2D<uint> read-modify-write dispatch on R32_UINT!
                    ID3DBlob* cs = nullptr;
                    compileFn(kSimTypedUavHlsl, std::strlen(kSimTypedUavHlsl), nullptr, nullptr, nullptr, "CSTypedUavLoad", "cs_5_0", 0, 0, &cs, nullptr);
                    D3D12_DESCRIPTOR_RANGE rng{ D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0 };
                    D3D12_ROOT_PARAMETER rp{}; rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp.DescriptorTable = { 1, &rng };
                    D3D12_ROOT_SIGNATURE_DESC rsd{ 1, &rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                    ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
                    if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                        dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                        rsB->Release();
                    }
                    ID3D12PipelineState* pso = nullptr;
                    if (rs && cs) {
                        D3D12_COMPUTE_PIPELINE_STATE_DESC cpd{ rs, { cs->GetBufferPointer(), cs->GetBufferSize() }, 0, {}, D3D12_PIPELINE_STATE_FLAG_NONE };
                        dev->CreateComputePipelineState(&cpd, __uuidof(ID3D12PipelineState), (void**)&pso);
                    }
                    D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                    D3D12_RESOURCE_DESC td = SimTex2D(8, 8, DXGI_FORMAT_R32_UINT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                    ID3D12Resource* tex = nullptr;
                    dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                                                 __uuidof(ID3D12Resource), (void**)&tex);
                    D3D12_DESCRIPTOR_HEAP_DESC hdGpu{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                    D3D12_DESCRIPTOR_HEAP_DESC hdCpu{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                    ID3D12DescriptorHeap* hGpu = nullptr; ID3D12DescriptorHeap* hCpu = nullptr;
                    dev->CreateDescriptorHeap(&hdGpu, __uuidof(ID3D12DescriptorHeap), (void**)&hGpu);
                    dev->CreateDescriptorHeap(&hdCpu, __uuidof(ID3D12DescriptorHeap), (void**)&hCpu);
                    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{}; UINT64 rbSz = 0;
                    if (tex) dev->GetCopyableFootprints(&td, 0, 1, 0, &fp, nullptr, nullptr, &rbSz);
                    ID3D12Resource* rb = tex ? ctx.CreateReadbackBuffer(rbSz) : nullptr;
                    if (pso && tex && hGpu && hCpu && rb) {
                        D3D12_UNORDERED_ACCESS_VIEW_DESC ud{}; ud.Format = DXGI_FORMAT_R32_UINT; ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                        dev->CreateUnorderedAccessView(tex, nullptr, &ud, hGpu->GetCPUDescriptorHandleForHeapStart());
                        dev->CreateUnorderedAccessView(tex, nullptr, &ud, hCpu->GetCPUDescriptorHandleForHeapStart());
                        ctx.BeginDirect();
                        ctx.directCl->SetDescriptorHeaps(1, &hGpu);
                        UINT initV[4] = { 0x20u, 0x20u, 0x20u, 0x20u };
                        ctx.directCl->ClearUnorderedAccessViewUint(hGpu->GetGPUDescriptorHandleForHeapStart(),
                                                                   hCpu->GetCPUDescriptorHandleForHeapStart(),
                                                                   tex, initV, 0, nullptr);
                        SimUavBarrier(ctx.directCl, tex);
                        ctx.directCl->SetComputeRootSignature(rs);
                        ctx.directCl->SetPipelineState(pso);
                        ctx.directCl->SetComputeRootDescriptorTable(0, hGpu->GetGPUDescriptorHandleForHeapStart());
                        ctx.directCl->Dispatch(1, 1, 1);
                        SimBarrier(ctx.directCl, tex, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
                        D3D12_TEXTURE_COPY_LOCATION dL{}; dL.pResource = rb; dL.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dL.PlacedFootprint = fp;
                        D3D12_TEXTURE_COPY_LOCATION sL{ tex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                        ctx.directCl->CopyTextureRegion(&dL, 0, 0, 0, &sL, nullptr);
                        if (ctx.FlushDirect("phase5_typeduav").ok) {
                            uint32_t got = 0; void* p = nullptr;
                            if (SUCCEEDED(rb->Map(0, nullptr, &p)) && p) {
                                std::memcpy(&got, static_cast<uint8_t*>(p) + fp.Offset, 4);
                                rb->Unmap(0, nullptr);
                            }
                            if (got != 0x30u) { r.reason = "typed_uav_rmw_mismatch"; r.max_delta = 1.0f; }
                            else { r.raw_min = 1.0f; r.raw_max = 1.0f; r.note = "rmw=0x30"; }
                        } else { r.reason = "timeout_phase5_typeduav"; r.max_delta = 1.0f; }
                    }
                    if (rb) rb->Release(); if (hCpu) hCpu->Release(); if (hGpu) hGpu->Release();
                    if (tex) tex->Release(); if (pso) pso->Release(); if (rs) rs->Release(); if (cs) cs->Release();
                } else {
                    r.raw_min = 1.0f; r.raw_max = 1.0f; r.note = "format_support2_uav_typed_load=1";
                }
                recordRow(r, false);
            }
        }

        // 5d: Append/Consume structured buffer round-trip in compute shader
        {
            ResultRow r = makeSimRow("sim_phase5_append_consume", "APPEND_CONSUME", "StructuredCounter", 16, 1, "compute");
            double t0 = SimNowMs();
            ID3DBlob* cs = nullptr;
            if (compileFn) compileFn(kSimAppendHlsl, std::strlen(kSimAppendHlsl), nullptr, nullptr, nullptr, "CSAppendConsume", "cs_5_0", 0, 0, &cs, nullptr);
            D3D12_DESCRIPTOR_RANGE rng{ D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 2, 0, 0, 0 };
            D3D12_ROOT_PARAMETER rp{}; rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp.DescriptorTable = { 1, &rng };
            D3D12_ROOT_SIGNATURE_DESC rsd{ 1, &rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
            ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
            if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                rsB->Release();
            }
            ID3D12PipelineState* pso = nullptr;
            if (rs && cs) {
                D3D12_COMPUTE_PIPELINE_STATE_DESC cpd{ rs, { cs->GetBufferPointer(), cs->GetBufferSize() }, 0, {}, D3D12_PIPELINE_STATE_FLAG_NONE };
                dev->CreateComputePipelineState(&cpd, __uuidof(ID3D12PipelineState), (void**)&pso);
            }

            uint32_t inVals[16]{};
            for (uint32_t i = 0; i < 16; i++) inVals[i] = i + 1u; // 8 even values -> append 8 values
            uint32_t cntInit[2] = { 16u, 0u }; // in counter=16, out counter=0
            ID3D12Resource* inDataUp = ctx.CreateUploadBuffer(inVals, sizeof(inVals));
            ID3D12Resource* inCntUp = ctx.CreateUploadBuffer(&cntInit[0], 4);
            ID3D12Resource* outCntUp = ctx.CreateUploadBuffer(&cntInit[1], 4);
            ID3D12Resource* inBuf = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            ID3D12Resource* outBuf = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            ID3D12Resource* inCnt = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            ID3D12Resource* outCnt = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            D3D12_DESCRIPTOR_HEAP_DESC hd{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
            ID3D12DescriptorHeap* heap = nullptr;
            dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&heap);

            if (pso && inDataUp && inCntUp && outCntUp && inBuf && outBuf && inCnt && outCnt && heap) {
                UINT inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                D3D12_CPU_DESCRIPTOR_HANDLE c0 = heap->GetCPUDescriptorHandleForHeapStart();
                D3D12_UNORDERED_ACCESS_VIEW_DESC ud{};
                ud.Format = DXGI_FORMAT_UNKNOWN; ud.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                ud.Buffer.NumElements = 16; ud.Buffer.StructureByteStride = 4;
                dev->CreateUnorderedAccessView(inBuf, inCnt, &ud, c0);
                dev->CreateUnorderedAccessView(outBuf, outCnt, &ud, { c0.ptr + inc });

                ctx.BeginDirect();
                SimBarrier(ctx.directCl, inBuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                SimBarrier(ctx.directCl, inCnt, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                SimBarrier(ctx.directCl, outCnt, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                ctx.directCl->CopyBufferRegion(inBuf, 0, inDataUp, 0, sizeof(inVals));
                ctx.directCl->CopyBufferRegion(inCnt, 0, inCntUp, 0, 4);
                ctx.directCl->CopyBufferRegion(outCnt, 0, outCntUp, 0, 4);
                SimBarrier(ctx.directCl, inBuf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                SimBarrier(ctx.directCl, inCnt, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                SimBarrier(ctx.directCl, outCnt, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                SimBarrier(ctx.directCl, outBuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

                ctx.directCl->SetDescriptorHeaps(1, &heap);
                ctx.directCl->SetComputeRootSignature(rs);
                ctx.directCl->SetPipelineState(pso);
                ctx.directCl->SetComputeRootDescriptorTable(0, heap->GetGPUDescriptorHandleForHeapStart());
                ctx.directCl->Dispatch(1, 1, 1);

                SimWaitResult wr = ctx.FlushDirect("phase5_append");
                if (!wr.ok) { r.reason = wr.errReason; r.max_delta = 1.0f; }
                else {
                    uint32_t outCounterVal = 999u; uint32_t outData[16]{}; std::string e;
                    ctx.ReadbackBytes(outCnt, 4, &outCounterVal, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, "phase5_append", &e);
                    ctx.ReadbackBytes(outBuf, sizeof(outData), outData, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, "phase5_append", &e);
                    uint32_t sum = 0;
                    for (uint32_t i = 0; i < 8u && i < outCounterVal; i++) sum += outData[i];
                    // Even values {2,4,6,8,10,12,14,16} + 100 each => 872
                    char nb[64]; std::snprintf(nb, sizeof(nb), "out_cnt=%u,sum=%u", outCounterVal, sum); r.note = nb;
                    if (outCounterVal != 8u || sum != 872u) { r.reason = "append_consume_mismatch"; r.max_delta = 1.0f; }
                    else { r.raw_min = 1.0f; r.raw_max = 1.0f; }
                }
            } else { r.reason = "append_consume_setup_failed"; r.max_delta = 1.0f; }

            if (heap) heap->Release();
            if (outCnt) outCnt->Release(); if (inCnt) inCnt->Release();
            if (outBuf) outBuf->Release(); if (inBuf) inBuf->Release();
            if (outCntUp) outCntUp->Release(); if (inCntUp) inCntUp->Release(); if (inDataUp) inDataUp->Release();
            if (pso) pso->Release(); if (rs) rs->Release(); if (cs) cs->Release();
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }
    }

    // -----------------------------------------------------------------
    // Phase 6: Typeless Depth-Stencil + Depth/Stencil SRVs + RowPitch Readback
    // -----------------------------------------------------------------
    if (runPhases1To7 && SimPhaseEnabled(opt, 6)) {
        ResultRow rSrv = makeSimRow("sim_phase6_typeless_d24s8", "R24G8_TYPELESS", "DepthStencilSRV", 64, 64, "depth", 0.02f);
        ResultRow rCpy = makeSimRow("sim_phase6_depth_rowpitch", "D24_UNORM_S8_UINT", "CopyTextureRegion", 64, 64, "depth", 0.02f);
        double t0 = SimNowMs();

        ID3DBlob* vsG = nullptr; ID3DBlob* psG = nullptr; ID3DBlob* vsS = nullptr; ID3DBlob* psS = nullptr;
        if (compileFn) {
            compileFn(kSimDepthHlsl, std::strlen(kSimDepthHlsl), nullptr, nullptr, nullptr, "VSDepthGeo", "vs_5_0", 0, 0, &vsG, nullptr);
            compileFn(kSimDepthHlsl, std::strlen(kSimDepthHlsl), nullptr, nullptr, nullptr, "PSDepthGeo", "ps_5_0", 0, 0, &psG, nullptr);
            compileFn(kSimDepthHlsl, std::strlen(kSimDepthHlsl), nullptr, nullptr, nullptr, "VSSampleFS", "vs_5_0", 0, 0, &vsS, nullptr);
            compileFn(kSimDepthHlsl, std::strlen(kSimDepthHlsl), nullptr, nullptr, nullptr, "PSSampleDS", "ps_5_0", 0, 0, &psS, nullptr);
        }
        D3D12_DESCRIPTOR_RANGE rng{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, 0, 0 };
        D3D12_ROOT_PARAMETER rp{}; rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp.DescriptorTable = { 1, &rng };
        rp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rsd{ 1, &rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
        ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
        if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
            dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
            rsB->Release();
        }
        ID3D12PipelineState* psoGeo = nullptr; ID3D12PipelineState* psoSam = nullptr;
        if (rs && vsG && psG && vsS && psS) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = rs;
            pd.VS = { vsG->GetBufferPointer(), vsG->GetBufferSize() };
            pd.PS = { psG->GetBufferPointer(), psG->GetBufferSize() };
            pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.DepthStencilState.DepthEnable = TRUE;
            pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
            pd.DepthStencilState.StencilEnable = TRUE;
            pd.DepthStencilState.StencilReadMask = 0xFF;
            pd.DepthStencilState.StencilWriteMask = 0xFF;
            pd.DepthStencilState.FrontFace = { D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_REPLACE, D3D12_COMPARISON_FUNC_ALWAYS };
            pd.DepthStencilState.BackFace = pd.DepthStencilState.FrontFace;
            pd.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
            pd.NumRenderTargets = 1; pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; pd.SampleDesc.Count = 1;
            dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&psoGeo);

            D3D12_GRAPHICS_PIPELINE_STATE_DESC psD{};
            psD.pRootSignature = rs;
            psD.VS = { vsS->GetBufferPointer(), vsS->GetBufferSize() };
            psD.PS = { psS->GetBufferPointer(), psS->GetBufferSize() };
            psD.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            psD.SampleMask = UINT_MAX;
            psD.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; psD.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            psD.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            psD.NumRenderTargets = 1; psD.RTVFormats[0] = DXGI_FORMAT_R32G32B32A32_FLOAT; psD.SampleDesc.Count = 1;
            dev->CreateGraphicsPipelineState(&psD, __uuidof(ID3D12PipelineState), (void**)&psoSam);
        }

        D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
        D3D12_RESOURCE_DESC dsD = SimTex2D(64, 64, DXGI_FORMAT_R24G8_TYPELESS, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        D3D12_CLEAR_VALUE dsCv{}; dsCv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dsCv.DepthStencil = { 0.5f, 0x5A };
        ID3D12Resource* dsTex = nullptr;
        dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &dsD, D3D12_RESOURCE_STATE_DEPTH_WRITE, &dsCv,
                                     __uuidof(ID3D12Resource), (void**)&dsTex);
        D3D12_RESOURCE_DESC rtDummyD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        D3D12_RESOURCE_DESC rtOutD = SimTex2D(64, 64, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        ID3D12Resource* rtDummy = nullptr; ID3D12Resource* rtOut = nullptr;
        dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtDummyD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                     __uuidof(ID3D12Resource), (void**)&rtDummy);
        dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtOutD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                     __uuidof(ID3D12Resource), (void**)&rtOut);

        D3D12_DESCRIPTOR_HEAP_DESC hdDsv{ D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        D3D12_DESCRIPTOR_HEAP_DESC hdSrv{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
        ID3D12DescriptorHeap* hDsv = nullptr; ID3D12DescriptorHeap* hRtv = nullptr; ID3D12DescriptorHeap* hSrv = nullptr;
        dev->CreateDescriptorHeap(&hdDsv, __uuidof(ID3D12DescriptorHeap), (void**)&hDsv);
        dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
        dev->CreateDescriptorHeap(&hdSrv, __uuidof(ID3D12DescriptorHeap), (void**)&hSrv);

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpRt{}, fpDs{}; UINT64 rbRtSz = 0, rbDsSz = 0;
        if (rtOut) dev->GetCopyableFootprints(&rtOutD, 0, 1, 0, &fpRt, nullptr, nullptr, &rbRtSz);
        if (dsTex) dev->GetCopyableFootprints(&dsD, 0, 1, 0, &fpDs, nullptr, nullptr, &rbDsSz);
        ID3D12Resource* rbRt = rtOut ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbRtSz, 256)) : nullptr;
        ID3D12Resource* rbDs = dsTex ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbDsSz, 256)) : nullptr;

        if (!psoGeo || !psoSam || !dsTex || !rtDummy || !rtOut || !hDsv || !hRtv || !hSrv || !rbRt || !rbDs) {
            rSrv.reason = "d24s8_setup_failed"; rSrv.max_delta = 1.0f;
            rCpy.reason = "d24s8_setup_failed"; rCpy.max_delta = 1.0f;
        } else {
            D3D12_DEPTH_STENCIL_VIEW_DESC dsvd{}; dsvd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dsvd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            dev->CreateDepthStencilView(dsTex, &dsvd, hDsv->GetCPUDescriptorHandleForHeapStart());

            UINT rtvInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            D3D12_CPU_DESCRIPTOR_HANDLE rtv0 = hRtv->GetCPUDescriptorHandleForHeapStart();
            D3D12_CPU_DESCRIPTOR_HANDLE rtv1{ rtv0.ptr + rtvInc };
            dev->CreateRenderTargetView(rtDummy, nullptr, rtv0);
            dev->CreateRenderTargetView(rtOut, nullptr, rtv1);

            UINT srvInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            D3D12_CPU_DESCRIPTOR_HANDLE srv0 = hSrv->GetCPUDescriptorHandleForHeapStart();
            D3D12_SHADER_RESOURCE_VIEW_DESC sdDepth{};
            sdDepth.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; sdDepth.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sdDepth.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sdDepth.Texture2D.MipLevels = 1;
            dev->CreateShaderResourceView(dsTex, &sdDepth, srv0);

            D3D12_SHADER_RESOURCE_VIEW_DESC sdSten{};
            sdSten.Format = DXGI_FORMAT_X24_TYPELESS_G8_UINT; sdSten.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sdSten.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sdSten.Texture2D.MipLevels = 1;
            sdSten.Texture2D.PlaneSlice = 1;
            dev->CreateShaderResourceView(dsTex, &sdSten, { srv0.ptr + srvInc });

            ctx.BeginDirect();
            D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
            D3D12_RECT sc{ 0, 0, 64, 64 };
            ctx.directCl->RSSetViewports(1, &vp);
            ctx.directCl->RSSetScissorRects(1, &sc);
            D3D12_CPU_DESCRIPTOR_HANDLE dsvH = hDsv->GetCPUDescriptorHandleForHeapStart();
            ctx.directCl->ClearDepthStencilView(dsvH, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 0.5f, 0x5A, 0, nullptr);
            ctx.directCl->OMSetRenderTargets(1, &rtv0, FALSE, &dsvH);
            ctx.directCl->OMSetStencilRef(0xA5);
            ctx.directCl->SetGraphicsRootSignature(rs);
            ctx.directCl->SetPipelineState(psoGeo);
            ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx.directCl->DrawInstanced(3, 1, 0, 0);

            // Transition to SRV to sample depth & stencil
            SimBarrier(ctx.directCl, dsTex, D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            ctx.directCl->OMSetRenderTargets(1, &rtv1, FALSE, nullptr);
            ID3D12DescriptorHeap* hs[] = { hSrv };
            ctx.directCl->SetDescriptorHeaps(1, hs);
            ctx.directCl->SetPipelineState(psoSam);
            ctx.directCl->SetGraphicsRootDescriptorTable(0, hSrv->GetGPUDescriptorHandleForHeapStart());
            ctx.directCl->DrawInstanced(3, 1, 0, 0);

            SimBarrier(ctx.directCl, rtOut, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_TEXTURE_COPY_LOCATION dRt{}; dRt.pResource = rbRt; dRt.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dRt.PlacedFootprint = fpRt;
            D3D12_TEXTURE_COPY_LOCATION sRt{ rtOut, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
            ctx.directCl->CopyTextureRegion(&dRt, 0, 0, 0, &sRt, nullptr);

            // Also copy depth plane (subresource 0) directly to readback buffer respecting RowPitch
            SimBarrier(ctx.directCl, dsTex, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_TEXTURE_COPY_LOCATION dDs{}; dDs.pResource = rbDs; dDs.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dDs.PlacedFootprint = fpDs;
            D3D12_TEXTURE_COPY_LOCATION sDs{ dsTex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
            ctx.directCl->CopyTextureRegion(&dDs, 0, 0, 0, &sDs, nullptr);

            SimWaitResult wr = ctx.FlushDirect("phase6_depth");
            if (!wr.ok) {
                rSrv.reason = wr.errReason; rSrv.max_delta = 1.0f;
                rCpy.reason = wr.errReason; rCpy.max_delta = 1.0f;
            } else {
                void* pRt = nullptr;
                if (SUCCEEDED(rbRt->Map(0, nullptr, &pRt)) && pRt) {
                    const uint8_t* base = static_cast<const uint8_t*>(pRt) + fpRt.Offset;
                    const float* center = reinterpret_cast<const float*>(base + 32 * fpRt.Footprint.RowPitch + 32 * 16);
                    const float* corner = reinterpret_cast<const float*>(base);
                    float dTri = center[0], dBg = corner[0];
                    float sTri = center[1], sBg = corner[1];
                    char nb[128];
                    std::snprintf(nb, sizeof(nb), "srv_d=%.2f/%.2f,srv_s=%.2f/%.2f", dTri, dBg, sTri, sBg);
                    rSrv.note = nb;
                    float err = std::max(std::fabs(dTri - 0.25f), std::fabs(dBg - 0.50f));
                    err = std::max(err, std::max(std::fabs(sTri - (float)0xA5 / 255.0f), std::fabs(sBg - (float)0x5A / 255.0f)));
                    rSrv.max_delta = err;
                    rSrv.raw_min = dTri; rSrv.raw_max = dBg;
                    if (err > rSrv.limit) rSrv.reason = "d24s8_srv_mismatch";
                    rbRt->Unmap(0, nullptr);
                } else { rSrv.reason = "map_rt_failed"; rSrv.max_delta = 1.0f; }

                void* pDs = nullptr;
                if (SUCCEEDED(rbDs->Map(0, nullptr, &pDs)) && pDs) {
                    const uint8_t* base = static_cast<const uint8_t*>(pDs) + fpDs.Offset;
                    const uint32_t* rowCenter = reinterpret_cast<const uint32_t*>(base + 32 * fpDs.Footprint.RowPitch);
                    const uint32_t* rowCorner = reinterpret_cast<const uint32_t*>(base);
                    float dTri = (float)(rowCenter[32] & 0xFFFFFFu) / 16777215.0f;
                    float dBg = (float)(rowCorner[0] & 0xFFFFFFu) / 16777215.0f;
                    char nb[128];
                    std::snprintf(nb, sizeof(nb), "rowpitch=%u,d=%.3f/%.3f", (unsigned)fpDs.Footprint.RowPitch, dTri, dBg);
                    rCpy.note = nb;
                    float err = std::max(std::fabs(dTri - 0.25f), std::fabs(dBg - 0.50f));
                    rCpy.max_delta = err;
                    rCpy.raw_min = dTri; rCpy.raw_max = dBg;
                    if (err > rCpy.limit) rCpy.reason = "depth_rowpitch_mismatch";
                    rbDs->Unmap(0, nullptr);
                } else { rCpy.reason = "map_ds_failed"; rCpy.max_delta = 1.0f; }
            }
        }
        int elapsed = (int)(SimNowMs() - t0);
        rSrv.ms = elapsed; rCpy.ms = elapsed;
        recordRow(rSrv, false);
        recordRow(rCpy, false);

        if (rbDs) rbDs->Release(); if (rbRt) rbRt->Release();
        if (hSrv) hSrv->Release(); if (hRtv) hRtv->Release(); if (hDsv) hDsv->Release();
        if (rtOut) rtOut->Release(); if (rtDummy) rtDummy->Release(); if (dsTex) dsTex->Release();
        if (psoSam) psoSam->Release(); if (psoGeo) psoGeo->Release(); if (rs) rs->Release();
        if (vsG) vsG->Release(); if (psG) psG->Release(); if (vsS) vsS->Release(); if (psS) psS->Release();
    }

    // -----------------------------------------------------------------
    // Phase 7: BCn via COPY Queue + Separate BC4/BC5 SNORM Rows
    // -----------------------------------------------------------------
    if (runPhases1To7 && SimPhaseEnabled(opt, 7)) {
        struct P7Case {
            const char* name;
            Fmt fmt;
            DXGI_FORMAT dx;
            const char* vke;
            TexMode mode;
            bool isSnorm;
        };
        static const P7Case kP7Cases[7] = {
            { "BC1_UNORM", FMT_BC1,  DXGI_FORMAT_BC1_UNORM, "BC1_RGBA_UNORM_BLOCK", MODE_BC1, false },
            { "BC2_UNORM", FMT_BC2,  DXGI_FORMAT_BC2_UNORM, "BC2_UNORM_BLOCK",      MODE_BC2, false },
            { "BC3_UNORM", FMT_BC3,  DXGI_FORMAT_BC3_UNORM, "BC3_UNORM_BLOCK",      MODE_BC3, false },
            { "BC5_UNORM", FMT_BC5U, DXGI_FORMAT_BC5_UNORM, "BC5_UNORM_BLOCK",      MODE_BC5, false },
            { "BC7_UNORM", FMT_BC7,  DXGI_FORMAT_BC7_UNORM, "BC7_UNORM_BLOCK",      MODE_BC7, false },
            { "BC4_SNORM", FMT_BC4S, DXGI_FORMAT_BC4_SNORM, "BC4_SNORM_BLOCK",      MODE_BC4_SNORM, true },
            { "BC5_SNORM", FMT_BC5S, DXGI_FORMAT_BC5_SNORM, "BC5_SNORM_BLOCK",      MODE_BC5_SNORM, true },
        };

        // Dedicated COPY queue + allocator + list + fence
        ID3D12CommandQueue* copyQ = nullptr;
        ID3D12CommandAllocator* copyAlloc = nullptr;
        ID3D12GraphicsCommandList* copyCl = nullptr;
        ID3D12Fence* copyFence = nullptr;
        HANDLE copyEv = CreateEventA(nullptr, FALSE, FALSE, nullptr);
        D3D12_COMMAND_QUEUE_DESC cqd{ D3D12_COMMAND_LIST_TYPE_COPY, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0 };
        dev->CreateCommandQueue(&cqd, __uuidof(ID3D12CommandQueue), (void**)&copyQ);
        if (copyQ) {
            dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY, __uuidof(ID3D12CommandAllocator), (void**)&copyAlloc);
            if (copyAlloc) dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COPY, copyAlloc, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&copyCl);
            if (copyCl) copyCl->Close();
            dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&copyFence);
        }

        // Sample & readback shader (reuses kSimDrawHlsl VSMain + simple point-sample PS compiled inline)
        static const char* kP7Hlsl = R"(
Texture2D<float4> tex0 : register(t0);
SamplerState samp0 : register(s0);
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut VSMain(uint vid : SV_VertexID) {
    float2 pos[3] = { float2(-1,-1), float2(-1,3), float2(3,-1) };
    float2 uv[3]  = { float2(0,1),   float2(0,-1), float2(2,1) };
    VSOut o; o.pos = float4(pos[vid], 0.0f, 1.0f); o.uv = uv[vid]; return o;
}
float4 PSMain(VSOut i) : SV_TARGET {
    uint2 sz; tex0.GetDimensions(sz.x, sz.y);
    int2 px = clamp(int2(i.uv * float2(sz)), int2(0, 0), int2(sz) - 1);
    return tex0.Load(int3(px, 0));
}
)";
        ID3DBlob* vs7 = nullptr; ID3DBlob* ps7 = nullptr;
        if (compileFn) {
            compileFn(kP7Hlsl, std::strlen(kP7Hlsl), nullptr, nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs7, nullptr);
            compileFn(kP7Hlsl, std::strlen(kP7Hlsl), nullptr, nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &ps7, nullptr);
        }
        D3D12_DESCRIPTOR_RANGE rng7{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 };
        D3D12_ROOT_PARAMETER rp7{}; rp7.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        rp7.DescriptorTable = { 1, &rng7 }; rp7.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC s7{}; s7.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        s7.AddressU = s7.AddressV = s7.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; s7.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rsd7{ 1, &rp7, 1, &s7, D3D12_ROOT_SIGNATURE_FLAG_NONE };
        ID3DBlob* rs7B = nullptr; ID3D12RootSignature* rs7 = nullptr;
        if (SUCCEEDED(serializeRsFn(&rsd7, D3D_ROOT_SIGNATURE_VERSION_1, &rs7B, nullptr)) && rs7B) {
            dev->CreateRootSignature(0, rs7B->GetBufferPointer(), rs7B->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs7);
            rs7B->Release();
        }
        DXGI_FORMAT rtFmt7 = probe.rtF32 ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT;
        ID3D12PipelineState* pso7 = nullptr;
        if (rs7 && vs7 && ps7) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = rs7;
            pd.VS = { vs7->GetBufferPointer(), vs7->GetBufferSize() };
            pd.PS = { ps7->GetBufferPointer(), ps7->GetBufferSize() };
            pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1; pd.RTVFormats[0] = rtFmt7; pd.SampleDesc.Count = 1;
            dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso7);
        }

        D3D12_DESCRIPTOR_HEAP_DESC hdSrv7{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
        D3D12_DESCRIPTOR_HEAP_DESC hdRtv7{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        ID3D12DescriptorHeap* hSrv7 = nullptr; ID3D12DescriptorHeap* hRtv7 = nullptr;
        dev->CreateDescriptorHeap(&hdSrv7, __uuidof(ID3D12DescriptorHeap), (void**)&hSrv7);
        dev->CreateDescriptorHeap(&hdRtv7, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv7);
        D3D12_HEAP_PROPERTIES defH7 = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
        D3D12_RESOURCE_DESC rtD7 = SimTex2D(64, 64, rtFmt7, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        ID3D12Resource* rtTex7 = nullptr;
        dev->CreateCommittedResource(&defH7, D3D12_HEAP_FLAG_NONE, &rtD7, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                     __uuidof(ID3D12Resource), (void**)&rtTex7);
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpRt7{}; UINT64 rbSz7 = 0;
        if (rtTex7) dev->GetCopyableFootprints(&rtD7, 0, 1, 0, &fpRt7, nullptr, nullptr, &rbSz7);
        ID3D12Resource* rbBuf7 = rtTex7 ? ctx.CreateReadbackBuffer(rbSz7) : nullptr;
        UINT64 copyVal = 0;

        for (const auto& c : kP7Cases) {
            if (!FormatEnabled(opt, c.name)) continue;
            std::string cname = std::string("sim_phase7_") + c.name;
            ResultRow r = makeSimRow(cname.c_str(), c.name, c.vke, 64, 64, "copyqueue", CaseThreshold(c.fmt, 64, 64));
            double t0 = SimNowMs();

            D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{}; fs.Format = c.dx;
            bool capOk = SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs))) &&
                         (fs.Support1 & D3D12_FORMAT_SUPPORT1_TEXTURE2D) &&
                         (fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE);
            if (!capOk && !opt.force_bc) {
                r.skipped = true; r.reason = "format_unsupported";
                recordRow(r, true);
                continue;
            }
            if (!capOk) r.forced = true;

            if (!copyQ || !copyAlloc || !copyCl || !copyFence || !copyEv || !pso7 || !rtTex7 || !rbBuf7 || !hSrv7 || !hRtv7) {
                r.reason = "copyqueue_setup_failed"; r.max_delta = 1.0f;
                recordRow(r, false);
                continue;
            }

            std::vector<uint8_t> blocks;
            if (c.fmt == FMT_BC4S) {
                blocks = EncodeBC4SignedImage(MakeTestImageSNORM(64, 64), 64, 64, 1);
            } else if (c.fmt == FMT_BC5S) {
                auto cr = MakeTestImageSNORM(64, 64);
                auto cg = MakeTestImageSNORM(64, 64);
                for (size_t k = 0; k < cg.size(); k++) cg[k] = (int8_t)(-cg[k]);
                blocks = EncodeBC5SignedImage(cr, cg, 64, 64);
            } else {
                blocks = EncodeImageBCn(c.mode, MakeTestImageRGBA(64, 64), 64, 64);
            }
            int blkBytes = FmtBlockBytes(c.fmt);
            int tightPitch = 16 * blkBytes;

            D3D12_RESOURCE_DESC txD = SimTex2D(64, 64, c.dx);
            ID3D12Resource* tex = nullptr;
            if (FAILED(dev->CreateCommittedResource(&defH7, D3D12_HEAP_FLAG_NONE, &txD, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                    __uuidof(ID3D12Resource), (void**)&tex)) || !tex) {
                r.reason = "create_tex_failed"; r.max_delta = 1.0f;
                recordRow(r, false);
                continue;
            }
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpTx{}; UINT64 txUpSz = 0;
            dev->GetCopyableFootprints(&txD, 0, 1, 0, &fpTx, nullptr, nullptr, &txUpSz);
            ID3D12Resource* upBuf = ctx.CreateUploadBuffer(nullptr, txUpSz);
            if (!upBuf) { tex->Release(); r.reason = "upload_alloc_failed"; r.max_delta = 1.0f; recordRow(r, false); continue; }
            {
                void* p = nullptr;
                if (SUCCEEDED(upBuf->Map(0, nullptr, &p)) && p) {
                    uint8_t* dst = static_cast<uint8_t*>(p) + fpTx.Offset;
                    for (int row = 0; row < 16; row++) {
                        std::memcpy(dst + (size_t)row * fpTx.Footprint.RowPitch,
                                    blocks.data() + (size_t)row * tightPitch, (size_t)tightPitch);
                    }
                    upBuf->Unmap(0, nullptr);
                }
            }

            // Copy Queue Upload
            copyAlloc->Reset();
            copyCl->Reset(copyAlloc, nullptr);
            D3D12_TEXTURE_COPY_LOCATION dstL{ tex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
            D3D12_TEXTURE_COPY_LOCATION srcL{}; srcL.pResource = upBuf; srcL.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; srcL.PlacedFootprint = fpTx;
            copyCl->CopyTextureRegion(&dstL, 0, 0, 0, &srcL, nullptr);
            copyCl->Close();
            ID3D12CommandList* cLst[] = { copyCl };
            copyQ->ExecuteCommandLists(1, cLst);
            copyVal++;
            copyQ->Signal(copyFence, copyVal);
            totalUploads++;

            // Direct Queue Waits on Copy Fence & Samples
            ctx.directQ->Wait(copyFence, copyVal);
            D3D12_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format = c.dx; srvd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; srvd.Texture2D.MipLevels = 1;
            dev->CreateShaderResourceView(tex, &srvd, hSrv7->GetCPUDescriptorHandleForHeapStart());
            D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv7->GetCPUDescriptorHandleForHeapStart();
            dev->CreateRenderTargetView(rtTex7, nullptr, rtvH);

            ctx.BeginDirect();
            SimBarrier(ctx.directCl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
            ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
            ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
            ID3D12DescriptorHeap* hs[] = { hSrv7 };
            ctx.directCl->SetDescriptorHeaps(1, hs);
            ctx.directCl->SetGraphicsRootSignature(rs7);
            ctx.directCl->SetPipelineState(pso7);
            ctx.directCl->SetGraphicsRootDescriptorTable(0, hSrv7->GetGPUDescriptorHandleForHeapStart());
            ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx.directCl->DrawInstanced(3, 1, 0, 0);
            SimBarrier(ctx.directCl, rtTex7, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_TEXTURE_COPY_LOCATION rD{}; rD.pResource = rbBuf7; rD.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; rD.PlacedFootprint = fpRt7;
            D3D12_TEXTURE_COPY_LOCATION rS{ rtTex7, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
            ctx.directCl->CopyTextureRegion(&rD, 0, 0, 0, &rS, nullptr);
            SimBarrier(ctx.directCl, rtTex7, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);

            SimWaitResult wrC = SimWaitFence(copyFence, copyEv, copyVal, "phase7_copy");
            SimWaitResult wrD = ctx.FlushDirect("phase7_direct");
            if (!wrC.ok) { r.reason = wrC.errReason; r.max_delta = 1.0f; }
            else if (!wrD.ok) { r.reason = wrD.errReason; r.max_delta = 1.0f; }
            else {
                std::vector<float> gpu(64u * 64u * 4u, 0.0f);
                void* p = nullptr;
                if (SUCCEEDED(rbBuf7->Map(0, nullptr, &p)) && p) {
                    const uint8_t* srcBase = static_cast<const uint8_t*>(p) + fpRt7.Offset;
                    if (rtFmt7 == DXGI_FORMAT_R32G32B32A32_FLOAT) {
                        for (int y = 0; y < 64; y++) {
                            std::memcpy(gpu.data() + (size_t)y * 256u, srcBase + (size_t)y * fpRt7.Footprint.RowPitch, 64u * 16u);
                        }
                    } else {
                        for (int y = 0; y < 64; y++) {
                            const uint16_t* row = reinterpret_cast<const uint16_t*>(srcBase + (size_t)y * fpRt7.Footprint.RowPitch);
                            for (int x = 0; x < 256; x++) {
                                uint16_t h = row[x];
                                uint32_t s = ((uint32_t)(h & 0x8000u)) << 16;
                                uint32_t e = (h >> 10) & 0x1Fu, m = h & 0x3FFu;
                                uint32_t fv = (e == 0) ? (m == 0 ? s : s) : ((e == 31) ? (s | 0x7F800000u | (m << 13)) : (s | ((e + 112) << 23) | (m << 13)));
                                std::memcpy(&gpu[(size_t)y * 256u + x], &fv, 4);
                            }
                        }
                    }
                    rbBuf7->Unmap(0, nullptr);

                    RefImage ref;
                    DecodeReference(c.fmt, blocks.data(), blocks.size(), 64, 64, tightPitch, &ref);
                    unsigned chans = (c.fmt == FMT_BC4S) ? ChannelsR() :
                                     ((c.fmt == FMT_BC5U || c.fmt == FMT_BC5S) ? ChannelsRG() :
                                     ((c.fmt == FMT_BC2 || c.fmt == FMT_BC3 || c.fmt == FMT_BC7) ? ChannelsRGBA() : ChannelsRGB()));
                    float mn = 1e30f, mx = -1e30f;
                    for (int i = 0; i < 64 * 64; i++) {
                        for (int ch = 0; ch < 4; ch++) if (chans & (1u << ch)) {
                            mn = std::min(mn, gpu[(size_t)i * 4 + ch]);
                            mx = std::max(mx, gpu[(size_t)i * 4 + ch]);
                        }
                    }
                    r.raw_min = mn; r.raw_max = mx;
                    SnormMode sn = SNORM_NONE;
                    if (c.isSnorm) {
                        if (mn >= -1e-4f && mx <= 1.0f + 1e-4f) { sn = SNORM_REMAP_2U_MINUS_1; r.note = "snorm_path=remap"; }
                        else if (mn >= -1.0f - 1e-4f && mx <= 1.0f + 1e-4f) { sn = SNORM_NONE; r.note = "snorm_path=native"; }
                        else { r.reason = "snorm_range"; r.max_delta = 9.9f; }
                    }
                    if (r.reason.empty()) {
                        Delta d = ComputeDelta(gpu.data(), 64, 64, 256, ref, chans, sn);
                        float md = 0.0f;
                        for (int ch = 0; ch < 4; ch++) if (chans & (1u << ch)) md = std::max(md, d.max_v[ch]);
                        r.max_delta = md;
                    }
                } else { r.reason = "map_failed"; r.max_delta = 1.0f; }
            }
            upBuf->Release(); tex->Release();
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        if (rbBuf7) rbBuf7->Release(); if (rtTex7) rtTex7->Release();
        if (hRtv7) hRtv7->Release(); if (hSrv7) hSrv7->Release();
        if (pso7) pso7->Release(); if (rs7) rs7->Release(); if (vs7) vs7->Release(); if (ps7) ps7->Release();
        if (copyEv) CloseHandle(copyEv); if (copyFence) copyFence->Release();
        if (copyCl) copyCl->Release(); if (copyAlloc) copyAlloc->Release(); if (copyQ) copyQ->Release();
    }

    // -----------------------------------------------------------------
    // Phase 8: Probe-Only Tiers (Absent = Info Only, Never Fail)
    // -----------------------------------------------------------------
    if (runPhase8Probes && SimPhaseEnabled(opt, 8)) {
        // Mesh Shader: NEVER submit DXIL mesh blob unless MeshShaderTier >= 10!
        {
            ResultRow r = makeSimRow("sim_phase8_mesh_shader", "MESH_SHADER", "MeshShaderTier", 64, 64, "probe");
            bool msValid = ValidateDxilContainer(kDxilMeshMs65, sizeof(kDxilMeshMs65), 0xD0065u) &&
                           ValidateDxilContainer(kDxilMeshPs65, sizeof(kDxilMeshPs65), 0x00065u);
            if (!probe.options7Queried || probe.meshShaderTier < 10) {
                r.skipped = true;
                r.reason = "mesh_shader_not_supported";
                r.note = msValid ? "dxil_blob_not_submitted" : "dxil_invalid";
                recordRow(r, false); // Probe-only -> NEVER triggers exit 2
            } else {
                // Create minimal empty RootSignature & attempt DispatchMesh via SFINAE
                D3D12_ROOT_SIGNATURE_DESC rsd{ 0, nullptr, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
                if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                    dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(),
                                             __uuidof(ID3D12RootSignature), (void**)&rs);
                    rsB->Release();
                }
                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                ID3D12Resource* rt = nullptr;
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                             __uuidof(ID3D12Resource), (void**)&rt);
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hRtv = nullptr;
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                if (rs && rt && hRtv) {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(rt, nullptr, rtvH);
                    ctx.BeginDirect();
                    D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                    ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                    ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                    ctx.directCl->SetGraphicsRootSignature(rs);
                    int mr = TryMeshPsoAndDraw(dev, ctx.directCl, rs, DXGI_FORMAT_R8G8B8A8_UNORM, 0);
                    ctx.FlushDirect("phase8_mesh");
                    if (mr > 0) {
                        r.raw_min = 1.0f; r.raw_max = 1.0f; r.note = "mesh_dispatch_ok";
                    } else {
                        r.skipped = true;
                        r.reason = (mr == -3) ? "sdk_header_missing_mesh_dispatch" : "mesh_pso_unsupported";
                    }
                } else {
                    r.skipped = true; r.reason = "mesh_probe_setup_failed";
                }
                if (hRtv) hRtv->Release(); if (rt) rt->Release(); if (rs) rs->Release();
                recordRow(r, false);
            }
        }
        // VRS probe
        {
            ResultRow r = makeSimRow("sim_phase8_vrs", "VRS_TIERS", "VariableShadingRate", 1, 1, "probe");
            if (!probe.options6Queried || probe.vrsTier == 0) {
                r.skipped = true; r.reason = "vrs_not_supported";
            } else {
                r.raw_min = 1.0f; r.raw_max = 1.0f;
                char nb[64]; std::snprintf(nb, sizeof(nb), "tier=%d,tile=%u", probe.vrsTier, (unsigned)probe.vrsTileSize);
                r.note = nb;
            }
            recordRow(r, false);
        }
        // Sampler Feedback probe
        {
            ResultRow r = makeSimRow("sim_phase8_sampler_feedback", "SAMPLER_FEEDBACK", "SamplerFeedbackTier", 1, 1, "probe");
            if (!probe.options7Queried || probe.samplerFeedbackTier == 0) {
                r.skipped = true; r.reason = "sampler_feedback_not_supported";
            } else {
                r.raw_min = 1.0f; r.raw_max = 1.0f;
                r.note = std::string("tier=") + SamplerFeedbackTierLabel(probe.samplerFeedbackTier);
            }
            recordRow(r, false);
        }
        // Raytracing probe
        {
            ResultRow r = makeSimRow("sim_phase8_raytracing", "RAYTRACING_TIER", "RaytracingTier", 1, 1, "probe");
            if (!probe.options5Queried || probe.raytracingTier == 0) {
                r.skipped = true; r.reason = "raytracing_not_supported";
            } else {
                r.raw_min = 1.0f; r.raw_max = 1.0f;
                char nb[64]; std::snprintf(nb, sizeof(nb), "tier=%d", probe.raytracingTier);
                r.note = nb;
            }
            recordRow(r, false);
        }
        // Device Generated Commands (ExecuteIndirect CommandSignature) probe
        {
            ResultRow r = makeSimRow("sim_phase8_device_generated_commands", "DEVICE_GEN_CMDS", "ExecuteIndirectSig", 1, 1, "probe");
            char nb[64];
            std::snprintf(nb, sizeof(nb), "draw_sig=%d,mdi_sig=%d",
                          probe.indirectDrawSigSupported ? 1 : 0,
                          probe.deviceGeneratedCommandsSupported ? 1 : 0);
            r.note = nb;
            if (!probe.dgcProbed || !probe.deviceGeneratedCommandsSupported) {
                r.skipped = true;
                r.reason = "device_generated_commands_unsupported";
            } else {
                r.raw_min = 1.0f; r.raw_max = 1.0f;
            }
            recordRow(r, false);
        }

        // Phase 8 Active Tests (Capability + dx12PrereqHeapReady Gated, Never FAIL on Missing Tier/Prereq)
        // 8a: VRS 2x2 Draw + Readback
        {
            ResultRow r = makeSimRow("sim_phase8_vrs_draw", "VRS_DRAW", "RSSetShadingRate", 64, 64, "vkd3d");
            double t0 = SimNowMs();
            if (!probe.options6Queried || probe.vrsTier == 0) {
                r.skipped = true; r.reason = "vrs_not_supported";
            } else if (!dx12PrereqHeapReady) {
                r.not_run = true; r.reason = "dx12_prereq_dxvm_heap_pending";
            } else if (!compileFn) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                ID3DBlob* vs = nullptr; ID3DBlob* ps = nullptr;
                compileFn(kSimDrawHlsl, std::strlen(kSimDrawHlsl), nullptr, nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs, nullptr);
                compileFn(kSimDrawHlsl, std::strlen(kSimDrawHlsl), nullptr, nullptr, nullptr, "PSMainSolid", "ps_5_0", 0, 0, &ps, nullptr);
                D3D12_ROOT_PARAMETER rp[2]{};
                rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                rp[0].Constants = { 0, 0, 8 };
                rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
                rp[1].Descriptor = { 1, 0 };
                D3D12_ROOT_SIGNATURE_DESC rsd{ 2, rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
                if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                    dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                    rsB->Release();
                }
                ID3D12PipelineState* pso = nullptr;
                if (rs && vs && ps) {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                    pd.pRootSignature = rs;
                    pd.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
                    pd.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
                    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                    pd.SampleMask = UINT_MAX;
                    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                    pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                    pd.NumRenderTargets = 1;
                    pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
                    pd.SampleDesc.Count = 1;
                    dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso);
                }
                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hRtv = nullptr; ID3D12Resource* rt = nullptr;
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), (void**)&rt);
                ID3D12Resource* uavBuf = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpRt{}; UINT64 rbSz = 0;
                if (rt) dev->GetCopyableFootprints(&rtD, 0, 1, 0, &fpRt, nullptr, nullptr, &rbSz);
                ID3D12Resource* rbRt = rt ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbSz, 256)) : nullptr;

                if (!pso || !hRtv || !rt || !uavBuf || !rbRt) {
                    r.reason = "vrs_setup_failed"; r.max_delta = 1.0f;
                } else {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(rt, nullptr, rtvH);
                    ctx.BeginDirect();
                    if (!TrySetShadingRate(ctx.directCl, 5u /*2X2*/, 0)) {
                        ctx.directCl->Close();
                        r.skipped = true; r.reason = "cmdlist5_interface_unavailable";
                    } else {
                        D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                        D3D12_RECT sc{ 0, 0, 64, 64 };
                        ctx.directCl->RSSetViewports(1, &vp);
                        ctx.directCl->RSSetScissorRects(1, &sc);
                        ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                        ctx.directCl->SetGraphicsRootSignature(rs);
                        ctx.directCl->SetPipelineState(pso);
                        float rc[8]{ 0.25f, 0.75f, 0.50f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };
                        ctx.directCl->SetGraphicsRoot32BitConstants(0, 8, rc, 0);
                        ctx.directCl->SetGraphicsRootUnorderedAccessView(1, uavBuf->GetGPUVirtualAddress());
                        ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        ctx.directCl->DrawInstanced(3, 1, 0, 0);
                        TrySetShadingRate(ctx.directCl, 0u /*1X1*/, 0);
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                        D3D12_TEXTURE_COPY_LOCATION dL{}; dL.pResource = rbRt; dL.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dL.PlacedFootprint = fpRt;
                        D3D12_TEXTURE_COPY_LOCATION sL{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                        ctx.directCl->CopyTextureRegion(&dL, 0, 0, 0, &sL, nullptr);
                        SimWaitResult wr = ctx.FlushDirect("phase8_vrs");
                        if (!wr.ok) { r.reason = wr.errReason; r.max_delta = 1.0f; }
                        else {
                            uint8_t px[4]{}; void* p = nullptr;
                            if (SUCCEEDED(rbRt->Map(0, nullptr, &p)) && p) {
                                std::memcpy(px, static_cast<uint8_t*>(p) + fpRt.Offset + 32 * fpRt.Footprint.RowPitch + 32 * 4, 4);
                                rbRt->Unmap(0, nullptr);
                            }
                            bool ok = (std::abs((int)px[0] - 64) <= 3 && std::abs((int)px[1] - 191) <= 3 && std::abs((int)px[2] - 128) <= 3);
                            char nb[64]; std::snprintf(nb, sizeof(nb), "tier=%d,rgba=%u/%u/%u/%u", probe.vrsTier, px[0], px[1], px[2], px[3]);
                            r.note = nb;
                            if (!ok) { r.reason = "vrs_draw_mismatch"; r.max_delta = 1.0f; }
                            else { r.raw_min = 1.0f; r.raw_max = 1.0f; }
                        }
                    }
                }
                if (rbRt) rbRt->Release(); if (uavBuf) uavBuf->Release();
                if (rt) rt->Release(); if (hRtv) hRtv->Release();
                if (pso) pso->Release(); if (rs) rs->Release();
                if (vs) vs->Release(); if (ps) ps->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 8b: Raytracing Tier 1.1 Prebuild / ID3D12Device5 Probe
        {
            ResultRow r = makeSimRow("sim_phase8_rayquery_cs", "RAYQUERY_TIER11", "RaytracingPrebuild", 64, 64, "vkd3d");
            double t0 = SimNowMs();
            if (!probe.options5Queried || probe.raytracingTier < 11) {
                r.skipped = true; r.reason = "raytracing_tier11_not_supported";
            } else if (!dx12PrereqHeapReady) {
                r.not_run = true; r.reason = "dx12_prereq_dxvm_heap_pending";
            } else {
                UINT64 resBytes = 0, scratchBytes = 0;
                bool usedPrebuild = false;
                bool ok = TryRaytracingPrebuild(dev, &resBytes, &scratchBytes, &usedPrebuild, 0);
                if (!ok) {
                    r.skipped = true; r.reason = "dev5_raytracing_unavailable";
                } else {
                    char nb[96];
                    std::snprintf(nb, sizeof(nb), "tier=%d,prebuild=%d,res=%llu,scr=%llu",
                                  probe.raytracingTier, usedPrebuild ? 1 : 0,
                                  (unsigned long long)resBytes, (unsigned long long)scratchBytes);
                    r.note = nb;
                    r.raw_min = 1.0f; r.raw_max = 1.0f;
                }
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 8c: Mesh Shader Active Draw + Readback (SM 6.5)
        {
            ResultRow r = makeSimRow("sim_phase8_mesh_draw", "MESH_DRAW_SM65", "DispatchMeshReadback", 64, 64, "vkd3d");
            double t0 = SimNowMs();
            bool msValid = ValidateDxilContainer(kDxilMeshMs65, sizeof(kDxilMeshMs65), 0xD0065u) &&
                           ValidateDxilContainer(kDxilMeshPs65, sizeof(kDxilMeshPs65), 0x00065u);
            if (!probe.options7Queried || probe.meshShaderTier < 10) {
                r.skipped = true; r.reason = "mesh_shader_not_supported";
            } else if (!dx12PrereqHeapReady) {
                r.not_run = true; r.reason = "dx12_prereq_dxvm_heap_pending";
            } else if (!msValid) {
                r.skipped = true; r.reason = "dxil_mesh_blob_invalid";
            } else {
                D3D12_ROOT_SIGNATURE_DESC rsd{ 0, nullptr, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
                if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                    dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                    rsB->Release();
                }
                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                ID3D12Resource* rt = nullptr;
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                             __uuidof(ID3D12Resource), (void**)&rt);
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hRtv = nullptr;
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpRt{}; UINT64 rbSz = 0;
                if (rt) dev->GetCopyableFootprints(&rtD, 0, 1, 0, &fpRt, nullptr, nullptr, &rbSz);
                ID3D12Resource* rbRt = rt ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbSz, 256)) : nullptr;

                if (rs && rt && hRtv && rbRt) {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(rt, nullptr, rtvH);
                    ctx.BeginDirect();
                    const float clr[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
                    ctx.directCl->ClearRenderTargetView(rtvH, clr, 0, nullptr);
                    D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                    ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                    ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                    ctx.directCl->SetGraphicsRootSignature(rs);
                    int mr = TryMeshPsoAndDraw(dev, ctx.directCl, rs, DXGI_FORMAT_R8G8B8A8_UNORM, 0);
                    SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION dL{}; dL.pResource = rbRt; dL.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dL.PlacedFootprint = fpRt;
                    D3D12_TEXTURE_COPY_LOCATION sL{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    ctx.directCl->CopyTextureRegion(&dL, 0, 0, 0, &sL, nullptr);
                    SimWaitResult wr = ctx.FlushDirect("phase8_mesh_draw");
                    if (mr <= 0) {
                        r.skipped = true;
                        r.reason = (mr == -3) ? "sdk_header_missing_mesh_dispatch" : "mesh_pso_unsupported";
                    } else if (!wr.ok) {
                        r.reason = wr.errReason; r.max_delta = 1.0f;
                    } else {
                        uint8_t px[4]{}; void* p = nullptr;
                        if (SUCCEEDED(rbRt->Map(0, nullptr, &p)) && p) {
                            std::memcpy(px, static_cast<uint8_t*>(p) + fpRt.Offset + 32 * fpRt.Footprint.RowPitch + 32 * 4, 4);
                            rbRt->Unmap(0, nullptr);
                        }
                        bool ok = (std::abs((int)px[0] - 64) <= 3 && std::abs((int)px[1] - 191) <= 3 && std::abs((int)px[2] - 128) <= 3);
                        char nb[64]; std::snprintf(nb, sizeof(nb), "rgba=%u/%u/%u/%u", px[0], px[1], px[2], px[3]);
                        r.note = nb;
                        if (!ok) { r.reason = "mesh_draw_mismatch"; r.max_delta = 1.0f; }
                        else { r.raw_min = 1.0f; r.raw_max = 1.0f; }
                    }
                } else {
                    r.skipped = true; r.reason = "mesh_draw_setup_failed";
                }
                if (rbRt) rbRt->Release(); if (hRtv) hRtv->Release(); if (rt) rt->Release(); if (rs) rs->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 8d: Sampler Feedback Format 189 + ID3D12Device8 QI Probe
        {
            ResultRow r = makeSimRow("sim_phase8_sampler_feedback_probe", "SAMPLER_FEEDBACK_DEV8", "Format189+Dev8", 64, 64, "vkd3d");
            double t0 = SimNowMs();
            if (!probe.options7Queried || probe.samplerFeedbackTier == 0) {
                r.skipped = true; r.reason = "sampler_feedback_not_supported";
            } else if (!dx12PrereqHeapReady) {
                r.not_run = true; r.reason = "dx12_prereq_dxvm_heap_pending";
            } else {
                D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{};
                fs.Format = static_cast<DXGI_FORMAT>(189); // DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE
                HRESULT hrFs = dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs));
                bool fmtSup = SUCCEEDED(hrFs) && ((fs.Support1 & D3D12_FORMAT_SUPPORT1_TEXTURE2D) != 0);
                IUnknown* dev8 = nullptr;
                bool dev8Ok = SUCCEEDED(dev->QueryInterface(kIidID3D12Device8, (void**)&dev8)) && dev8;
                if (dev8) dev8->Release();
                char nb[96];
                std::snprintf(nb, sizeof(nb), "fmt189_sup=%d,sup1=0x%X,dev8_qi=%d",
                              fmtSup ? 1 : 0, (unsigned)fs.Support1, dev8Ok ? 1 : 0);
                r.note = nb;
                if (!fmtSup && !dev8Ok) {
                    r.skipped = true; r.reason = "sampler_feedback_fmt_unavailable";
                } else {
                    r.raw_min = 1.0f; r.raw_max = 1.0f;
                }
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }
    }

    // -----------------------------------------------------------------
    // Phase 10: PanProbe-Adapted DX12 Suite (7 cases, excluded in --quick)
    //           (Executed BEFORE Phase 9 so 9d tiled_sparse crash cannot block it)
    // -----------------------------------------------------------------
    if (IsPanProbePhaseEnabled(opt, API_DX12)) {
        auto comp12 = [&](const char* src, const char* entry, const char* target, ID3DBlob** outB) -> bool {
            if (!compileFn || !src || !outB) return false;
            ID3DBlob* err = nullptr;
            HRESULT hr = compileFn(src, std::strlen(src), nullptr, nullptr, nullptr, entry, target, 0, 0, outB, &err);
            if (err) err->Release();
            return SUCCEEDED(hr) && *outB != nullptr;
        };
        auto maybeDump12 = [&](ResultRow& r, const std::vector<float>& gpu, const std::vector<float>& ref, int dw, int dh) {
            if (!opt.dump_png || gpu.empty() || ref.empty()) return;
            CreateDirectoryA("BCnBench_Dumps", nullptr);
            std::string prefix = panprobe::MaybeWritePanProbeFailPng("dx12", VariantArchTag(), r.case_name, gpu, ref, dw, dh);
            if (!prefix.empty()) {
                if (!r.note.empty()) r.note += ",";
                r.note += "dump=" + prefix;
            }
        };
        auto extractReadbackRgba = [](ID3D12Resource* rb, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& fp,
                                      int w, int h, std::vector<float>* out) -> bool {
            void* p = nullptr;
            if (!rb || !out || FAILED(rb->Map(0, nullptr, &p)) || !p) return false;
            std::vector<uint8_t> tmp((size_t)w * (size_t)h * 4u);
            const uint8_t* src = static_cast<const uint8_t*>(p) + fp.Offset;
            for (int y = 0; y < h; y++) {
                std::memcpy(tmp.data() + (size_t)y * (size_t)w * 4u,
                            src + (size_t)y * fp.Footprint.RowPitch, (size_t)w * 4u);
            }
            rb->Unmap(0, nullptr);
            *out = panprobe::Rgba8ToFloatRgba(tmp.data(), w, h);
            return true;
        };

        // 10a. draw_params (StartIndex, BaseVertex, StartInstance, Negative BaseVertex)
        {
            double t0 = SimNowMs();
            ResultRow r = makeSimRow("sim_phase10_panprobe_draw_params", "PP_DRAW_PARAMS", "BaseVertex_StartInst", 64, 64, "vkd3d", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "quadrants");
            if (!compileFn) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                static const char* kDp12Hlsl = R"(
cbuffer CB0 : register(b0) { float useInst; float3 _pad; };
struct VSIn {
    float2 pos : POSITION;
    float4 col : COLOR0;
    float4 instCol : COLOR1;
};
struct VSOut {
    float4 pos : SV_POSITION;
    float4 col : COLOR0;
};
VSOut VSMain(VSIn input) {
    VSOut o;
    o.pos = float4(input.pos, 0.5f, 1.0f);
    o.col = (useInst > 0.5f) ? input.instCol : input.col;
    return o;
}
float4 PSMain(VSOut i) : SV_TARGET { return i.col; }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D12RootSignature* rs = nullptr;
                ID3D12PipelineState* pso = nullptr;
                if (comp12(kDp12Hlsl, "VSMain", "vs_5_0", &vsB) && comp12(kDp12Hlsl, "PSMain", "ps_5_0", &psB)) {
                    D3D12_ROOT_PARAMETER rp{};
                    rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                    rp.Constants = { 0, 0, 4 };
                    rp.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
                    D3D12_ROOT_SIGNATURE_DESC rsd{ 1, &rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT };
                    ID3DBlob* rsB = nullptr;
                    if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                        dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                        rsB->Release();
                    }
                    if (rs) {
                        D3D12_INPUT_ELEMENT_DESC elems[3] = {
                            { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,   0 },
                            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,   0 },
                            { "COLOR",    1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
                        };
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                        pd.pRootSignature = rs;
                        pd.VS = { vsB->GetBufferPointer(), vsB->GetBufferSize() };
                        pd.PS = { psB->GetBufferPointer(), psB->GetBufferSize() };
                        pd.InputLayout = { elems, 3 };
                        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                        pd.SampleMask = UINT_MAX;
                        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                        pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                        pd.NumRenderTargets = 1;
                        pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
                        pd.SampleDesc.Count = 1;
                        dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso);
                    }
                }
                if (vsB) vsB->Release(); if (psB) psB->Release();

                struct PVert12 { float x, y; float c[4]; };
                auto pushQuad12 = [](std::vector<PVert12>& v, float x0, float y0, float x1, float y1, const float c[4]) {
                    v.push_back({ x0, y1, { c[0], c[1], c[2], c[3] } });
                    v.push_back({ x1, y1, { c[0], c[1], c[2], c[3] } });
                    v.push_back({ x1, y0, { c[0], c[1], c[2], c[3] } });
                    v.push_back({ x0, y0, { c[0], c[1], c[2], c[3] } });
                };
                std::vector<PVert12> verts;
                pushQuad12(verts, -1.0f,  0.0f, 0.0f,  1.0f, panprobe::kDrawQ0);
                pushQuad12(verts,  0.0f, -1.0f, 1.0f,  0.0f, panprobe::kDrawQ3);
                pushQuad12(verts,  0.0f, -1.0f, 1.0f,  0.0f, panprobe::kDrawSentinelMagenta);
                pushQuad12(verts,  0.0f,  0.0f, 1.0f,  1.0f, panprobe::kDrawQ1);
                pushQuad12(verts, -1.0f, -1.0f, 0.0f,  0.0f, panprobe::kStripClear);

                struct PInst12 { float c[4]; };
                PInst12 insts[4] = {
                    { { panprobe::kDrawSentinelMagenta[0], panprobe::kDrawSentinelMagenta[1], panprobe::kDrawSentinelMagenta[2], 1.0f } },
                    { { panprobe::kDrawSentinelMagenta[0], panprobe::kDrawSentinelMagenta[1], panprobe::kDrawSentinelMagenta[2], 1.0f } },
                    { { panprobe::kDrawQ2[0], panprobe::kDrawQ2[1], panprobe::kDrawQ2[2], panprobe::kDrawQ2[3] } },
                    { { panprobe::kDrawSentinelMagenta[0], panprobe::kDrawSentinelMagenta[1], panprobe::kDrawSentinelMagenta[2], 1.0f } },
                };
                const uint16_t indices[24] = {
                    0, 1, 2, 0, 2, 3,
                    0, 1, 2, 0, 2, 3,
                    0, 1, 2, 0, 2, 3,
                    8, 9, 10, 8, 10, 11
                };
                ID3D12Resource* vb = ctx.CreateUploadBuffer(verts.data(), verts.size() * sizeof(PVert12));
                ID3D12Resource* vbInst = ctx.CreateUploadBuffer(insts, sizeof(insts));
                ID3D12Resource* ib = ctx.CreateUploadBuffer(indices, sizeof(indices));
                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                ID3D12Resource* rt = nullptr;
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), (void**)&rt);
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hRtv = nullptr;
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpRt{}; UINT64 rbSz = 0;
                if (rt) dev->GetCopyableFootprints(&rtD, 0, 1, 0, &fpRt, nullptr, nullptr, &rbSz);
                ID3D12Resource* rbRt = rt ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbSz, 256)) : nullptr;

                if (!rs || !pso || !vb || !vbInst || !ib || !rt || !hRtv || !rbRt) {
                    r.reason = "draw_params_setup_failed"; r.max_delta = 1.0f;
                } else {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(rt, nullptr, rtvH);
                    ctx.BeginDirect();
                    const float clr[4] = { 0, 0, 0, 1 };
                    ctx.directCl->ClearRenderTargetView(rtvH, clr, 0, nullptr);
                    D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                    ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                    ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                    ctx.directCl->SetGraphicsRootSignature(rs);
                    ctx.directCl->SetPipelineState(pso);
                    D3D12_VERTEX_BUFFER_VIEW vbvs[2] = {
                        { vb->GetGPUVirtualAddress(), (UINT)(verts.size() * sizeof(PVert12)), (UINT)sizeof(PVert12) },
                        { vbInst->GetGPUVirtualAddress(), (UINT)sizeof(insts), (UINT)sizeof(PInst12) },
                    };
                    D3D12_INDEX_BUFFER_VIEW ibv{ ib->GetGPUVirtualAddress(), (UINT)sizeof(indices), DXGI_FORMAT_R16_UINT };
                    ctx.directCl->IASetVertexBuffers(0, 2, vbvs);
                    ctx.directCl->IASetIndexBuffer(&ibv);
                    ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

                    const float cOff[4] = { 0.0f, 0, 0, 0 };
                    const float cOn[4]  = { 1.0f, 0, 0, 0 };
                    ctx.directCl->SetGraphicsRoot32BitConstants(0, 4, cOff, 0);
                    ctx.directCl->DrawIndexedInstanced(6, 1, 0, 0, 0);
                    ctx.directCl->DrawIndexedInstanced(6, 1, 6, 12, 0);
                    ctx.directCl->SetGraphicsRoot32BitConstants(0, 4, cOn, 0);
                    ctx.directCl->DrawIndexedInstanced(6, 1, 12, 16, 2);
                    if (probe.fl12_0RequestedSucceeded) {
                        ctx.directCl->SetGraphicsRoot32BitConstants(0, 4, cOff, 0);
                        ctx.directCl->DrawIndexedInstanced(6, 1, 18, -4, 0);
                    }
                    totalUploads += 4;

                    SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION dL{}; dL.pResource = rbRt; dL.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dL.PlacedFootprint = fpRt;
                    D3D12_TEXTURE_COPY_LOCATION sL{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    ctx.directCl->CopyTextureRegion(&dL, 0, 0, 0, &sL, nullptr);
                    SimWaitResult wr = ctx.FlushDirect("phase10_draw_params");
                    std::vector<float> fgpu;
                    if (!wr.ok) {
                        r.reason = wr.errReason; r.max_delta = 1.0f;
                    } else if (!extractReadbackRgba(rbRt, fpRt, 64, 64, &fgpu)) {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    } else {
                        float d0 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 16, 16, panprobe::kDrawQ0);
                        float d1 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 48, 16, panprobe::kDrawQ1);
                        float d2 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 16, 48, panprobe::kDrawQ2);
                        float d3 = probe.fl12_0RequestedSucceeded ? panprobe::SampleDeltaRgb(fgpu, 64, 64, 48, 48, panprobe::kDrawQ3) : 0.0f;
                        float coreMax = std::max(d0, std::max(d1, d2));
                        r.raw_min = std::min(std::min(d0, d1), std::min(d2, d3));
                        r.raw_max = std::max(coreMax, d3);
                        r.max_delta = r.raw_max;
                        char nb[128];
                        std::snprintf(nb, sizeof(nb), "q0=%.3f,q1=%.3f,q2=%.3f,q3=%.3f,neg_bv=%d",
                                      d0, d1, d2, d3, probe.fl12_0RequestedSucceeded ? 1 : 0);
                        r.note = nb;
                        if (coreMax > r.limit) {
                            r.reason = "draw_params_core_mismatch";
                            maybeDump12(r, fgpu, panprobe::BuildQuadrantRefRgba(64, 64, probe.fl12_0RequestedSucceeded), 64, 64);
                        } else if (probe.fl12_0RequestedSucceeded && d3 > r.limit) {
                            r.reason = "neg_base_vertex_mismatch";
                            maybeDump12(r, fgpu, panprobe::BuildQuadrantRefRgba(64, 64, true), 64, 64);
                        }
                    }
                }
                if (rbRt) rbRt->Release(); if (hRtv) hRtv->Release(); if (rt) rt->Release();
                if (ib) ib->Release(); if (vbInst) vbInst->Release(); if (vb) vb->Release();
                if (pso) pso->Release(); if (rs) rs->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 10b. strip_restart (TRUE D3D12 PSO IBStripCutValue 0xFFFF & 0xFFFFFFFF)
        {
            double t0 = SimNowMs();
            ResultRow r = makeSimRow("sim_phase10_panprobe_strip_restart", "PP_STRIP_RESTART", "IBStripCutValue_16_32", 64, 64, "vkd3d", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "ib_strip_cut");
            if (!compileFn) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                static const char* kStrip12Hlsl = R"(
struct VSIn { float2 pos : POSITION; float4 col : COLOR0; };
struct VSOut { float4 pos : SV_POSITION; float4 col : COLOR0; };
VSOut VSMain(VSIn input) { VSOut o; o.pos = float4(input.pos, 0.5f, 1.0f); o.col = input.col; return o; }
float4 PSMain(VSOut i) : SV_TARGET { return i.col; }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D12RootSignature* rs = nullptr;
                ID3D12PipelineState* pso16 = nullptr;
                ID3D12PipelineState* pso32 = nullptr;
                if (comp12(kStrip12Hlsl, "VSMain", "vs_5_0", &vsB) && comp12(kStrip12Hlsl, "PSMain", "ps_5_0", &psB)) {
                    D3D12_ROOT_SIGNATURE_DESC rsd{ 0, nullptr, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT };
                    ID3DBlob* rsB = nullptr;
                    if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                        dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                        rsB->Release();
                    }
                    if (rs) {
                        D3D12_INPUT_ELEMENT_DESC elems[2] = {
                            { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                        };
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                        pd.pRootSignature = rs;
                        pd.VS = { vsB->GetBufferPointer(), vsB->GetBufferSize() };
                        pd.PS = { psB->GetBufferPointer(), psB->GetBufferSize() };
                        pd.InputLayout = { elems, 2 };
                        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                        pd.SampleMask = UINT_MAX;
                        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                        pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                        pd.NumRenderTargets = 1;
                        pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
                        pd.SampleDesc.Count = 1;
                        pd.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFF;
                        dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso16);
                        pd.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFFFFFF;
                        dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso32);
                    }
                }
                if (vsB) vsB->Release(); if (psB) psB->Release();

                struct SVert12 { float x, y; float c[4]; };
                const float* cL = panprobe::kStripLeft;
                const float* cR = panprobe::kStripRight;
                SVert12 verts[8] = {
                    { -0.875f,  0.5f, { cL[0], cL[1], cL[2], cL[3] } },
                    { -0.875f, -0.5f, { cL[0], cL[1], cL[2], cL[3] } },
                    { -0.250f,  0.5f, { cL[0], cL[1], cL[2], cL[3] } },
                    { -0.250f, -0.5f, { cL[0], cL[1], cL[2], cL[3] } },
                    {  0.250f,  0.5f, { cR[0], cR[1], cR[2], cR[3] } },
                    {  0.250f, -0.5f, { cR[0], cR[1], cR[2], cR[3] } },
                    {  0.875f,  0.5f, { cR[0], cR[1], cR[2], cR[3] } },
                    {  0.875f, -0.5f, { cR[0], cR[1], cR[2], cR[3] } },
                };
                const uint16_t idx16[9] = { 0, 1, 2, 3, 0xFFFFu, 4, 5, 6, 7 };
                const uint32_t idx32[9] = { 0, 1, 2, 3, 0xFFFFFFFFu, 4, 5, 6, 7 };

                ID3D12Resource* vb = ctx.CreateUploadBuffer(verts, sizeof(verts));
                ID3D12Resource* ib16 = ctx.CreateUploadBuffer(idx16, sizeof(idx16));
                ID3D12Resource* ib32 = ctx.CreateUploadBuffer(idx32, sizeof(idx32));
                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                ID3D12Resource* rt = nullptr;
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), (void**)&rt);
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hRtv = nullptr;
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpRt{}; UINT64 rbSz = 0;
                if (rt) dev->GetCopyableFootprints(&rtD, 0, 1, 0, &fpRt, nullptr, nullptr, &rbSz);
                ID3D12Resource* rbRt = rt ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbSz, 256)) : nullptr;

                if (!rs || !pso16 || !pso32 || !vb || !ib16 || !ib32 || !rt || !hRtv || !rbRt) {
                    r.reason = "strip_restart_setup_failed"; r.max_delta = 1.0f;
                } else {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(rt, nullptr, rtvH);

                    auto runCutPass = [&](ID3D12PipelineState* pso, ID3D12Resource* ib, UINT ibBytes, DXGI_FORMAT fmt,
                                          std::vector<float>* out, const char* tag) -> bool {
                        ctx.BeginDirect();
                        const float clr[4] = { 0, 0, 0, 1 };
                        ctx.directCl->ClearRenderTargetView(rtvH, clr, 0, nullptr);
                        D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                        ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                        ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                        ctx.directCl->SetGraphicsRootSignature(rs);
                        ctx.directCl->SetPipelineState(pso);
                        D3D12_VERTEX_BUFFER_VIEW vbv{ vb->GetGPUVirtualAddress(), (UINT)sizeof(verts), (UINT)sizeof(SVert12) };
                        D3D12_INDEX_BUFFER_VIEW ibv{ ib->GetGPUVirtualAddress(), ibBytes, fmt };
                        ctx.directCl->IASetVertexBuffers(0, 1, &vbv);
                        ctx.directCl->IASetIndexBuffer(&ibv);
                        ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
                        ctx.directCl->DrawIndexedInstanced(9, 1, 0, 0, 0);
                        totalUploads++;
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                        D3D12_TEXTURE_COPY_LOCATION dL{}; dL.pResource = rbRt; dL.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dL.PlacedFootprint = fpRt;
                        D3D12_TEXTURE_COPY_LOCATION sL{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                        ctx.directCl->CopyTextureRegion(&dL, 0, 0, 0, &sL, nullptr);
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                        if (!ctx.FlushDirect(tag).ok) return false;
                        return extractReadbackRgba(rbRt, fpRt, 64, 64, out);
                    };

                    std::vector<float> f16, f32;
                    if (!runCutPass(pso16, ib16, sizeof(idx16), DXGI_FORMAT_R16_UINT, &f16, "phase10_cut16") ||
                        !runCutPass(pso32, ib32, sizeof(idx32), DXGI_FORMAT_R32_UINT, &f32, "phase10_cut32")) {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    } else {
                        auto evalCut = [](const std::vector<float>& f, float* dGapOut) -> float {
                            float dL = panprobe::SampleDeltaRgb(f, 64, 64, 14, 32, panprobe::kStripLeft);
                            float dR = panprobe::SampleDeltaRgb(f, 64, 64, 50, 32, panprobe::kStripRight);
                            float dGap = 0.0f;
                            for (int gy = 20; gy <= 44; gy += 4) {
                                for (int gx = 27; gx <= 37; gx += 2) {
                                    dGap = std::max(dGap, panprobe::SampleDeltaRgb(f, 64, 64, gx, gy, panprobe::kStripClear));
                                }
                            }
                            *dGapOut = dGap;
                            return std::max(std::max(dL, dR), dGap);
                        };
                        float gap16 = 0.0f, gap32 = 0.0f;
                        float m16 = evalCut(f16, &gap16);
                        float m32 = evalCut(f32, &gap32);
                        r.raw_min = std::min(m16, m32);
                        r.raw_max = std::max(m16, m32);
                        r.max_delta = r.raw_max;
                        char nb[96];
                        std::snprintf(nb, sizeof(nb), "cut16=%.3f,cut32=%.3f,gap=%.3f", m16, m32, std::max(gap16, gap32));
                        r.note = nb;
                        if (r.max_delta > r.limit) {
                            r.reason = (std::max(gap16, gap32) > r.limit) ? "strip_cut_bridge_leak" : "strip_cut_mismatch";
                            const std::vector<float>& bad = (m16 >= m32) ? f16 : f32;
                            maybeDump12(r, bad, panprobe::BuildStripIsolationRefRgba(64, 64), 64, 64);
                        }
                    }
                }
                if (rbRt) rbRt->Release(); if (hRtv) hRtv->Release(); if (rt) rt->Release();
                if (ib32) ib32->Release(); if (ib16) ib16->Release(); if (vb) vb->Release();
                if (pso32) pso32->Release(); if (pso16) pso16->Release(); if (rs) rs->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 10c. border_color (Custom non-black/non-white Border RGBA, capability-gated)
        {
            double t0 = SimNowMs();
            ResultRow r = makeSimRow("sim_phase10_panprobe_border_color", "PP_BORDER_COLOR", "CustomBorderRGBA", 64, 64, "vkd3d", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "custom_border");
            if (!compileFn) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                static const char* kBorder12Hlsl = R"(
Texture2D<float4> tex : register(t0);
SamplerState samp : register(s0);
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.5f, 1.0f);
    o.uv = uv * 2.0f - 0.5f;
    return o;
}
float4 PSMain(VSOut i) : SV_TARGET { return tex.SampleLevel(samp, i.uv, 0.0f); }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D12RootSignature* rs = nullptr;
                ID3D12PipelineState* pso = nullptr;
                if (comp12(kBorder12Hlsl, "VSMain", "vs_5_0", &vsB) && comp12(kBorder12Hlsl, "PSMain", "ps_5_0", &psB)) {
                    D3D12_DESCRIPTOR_RANGE rngSrv{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 };
                    D3D12_DESCRIPTOR_RANGE rngSamp{ D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, 0, 0, 0 };
                    D3D12_ROOT_PARAMETER rps[2]{};
                    rps[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                    rps[0].DescriptorTable = { 1, &rngSrv };
                    rps[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                    rps[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                    rps[1].DescriptorTable = { 1, &rngSamp };
                    rps[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                    D3D12_ROOT_SIGNATURE_DESC rsd{ 2, rps, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                    ID3DBlob* rsB = nullptr;
                    if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                        dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                        rsB->Release();
                    }
                    if (rs) {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                        pd.pRootSignature = rs;
                        pd.VS = { vsB->GetBufferPointer(), vsB->GetBufferSize() };
                        pd.PS = { psB->GetBufferPointer(), psB->GetBufferSize() };
                        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                        pd.SampleMask = UINT_MAX;
                        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                        pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                        pd.NumRenderTargets = 1;
                        pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
                        pd.SampleDesc.Count = 1;
                        dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso);
                    }
                }
                if (vsB) vsB->Release(); if (psB) psB->Release();

                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC txD = SimTex2D(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM);
                D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                ID3D12Resource* srcTex = nullptr; ID3D12Resource* rt = nullptr;
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &txD, D3D12_RESOURCE_STATE_COMMON, nullptr, __uuidof(ID3D12Resource), (void**)&srcTex);
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), (void**)&rt);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpTx{}, fpRt{}; UINT64 txSz = 0, rbSz = 0;
                if (srcTex) dev->GetCopyableFootprints(&txD, 0, 1, 0, &fpTx, nullptr, nullptr, &txSz);
                if (rt) dev->GetCopyableFootprints(&rtD, 0, 1, 0, &fpRt, nullptr, nullptr, &rbSz);
                std::vector<uint8_t> upPx(std::max<size_t>((size_t)txSz, 256), 0);
                for (int y = 0; y < 4; y++) {
                    for (int x = 0; x < 4; x++) {
                        size_t off = fpTx.Offset + (size_t)y * fpTx.Footprint.RowPitch + (size_t)x * 4u;
                        upPx[off + 0] = (uint8_t)(panprobe::kBorderInside[0] * 255.0f + 0.5f);
                        upPx[off + 1] = (uint8_t)(panprobe::kBorderInside[1] * 255.0f + 0.5f);
                        upPx[off + 2] = (uint8_t)(panprobe::kBorderInside[2] * 255.0f + 0.5f);
                        upPx[off + 3] = 255;
                    }
                }
                ID3D12Resource* upTex = ctx.CreateUploadBuffer(upPx.data(), std::max<UINT64>(txSz, 256));
                ID3D12Resource* rbRt = rt ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbSz, 256)) : nullptr;
                D3D12_DESCRIPTOR_HEAP_DESC hdSrv{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                D3D12_DESCRIPTOR_HEAP_DESC hdSamp{ D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hSrv = nullptr; ID3D12DescriptorHeap* hSamp = nullptr; ID3D12DescriptorHeap* hRtv = nullptr;
                dev->CreateDescriptorHeap(&hdSrv, __uuidof(ID3D12DescriptorHeap), (void**)&hSrv);
                dev->CreateDescriptorHeap(&hdSamp, __uuidof(ID3D12DescriptorHeap), (void**)&hSamp);
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);

                if (!rs || !pso || !srcTex || !rt || !upTex || !rbRt || !hSrv || !hSamp || !hRtv) {
                    r.skipped = true; r.reason = "border_setup_unsupported";
                } else {
                    D3D12_SHADER_RESOURCE_VIEW_DESC srvD{};
                    srvD.Format = DXGI_FORMAT_R8G8B8A8_UNORM; srvD.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    srvD.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; srvD.Texture2D.MipLevels = 1;
                    dev->CreateShaderResourceView(srcTex, &srvD, hSrv->GetCPUDescriptorHandleForHeapStart());

                    UINT sampInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
                    D3D12_CPU_DESCRIPTOR_HANDLE sCpu = hSamp->GetCPUDescriptorHandleForHeapStart();
                    D3D12_SAMPLER_DESC sd{};
                    sd.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
                    sd.AddressU = sd.AddressV = sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
                    sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
                    sd.MaxLOD = D3D12_FLOAT32_MAX;
                    for (int c = 0; c < 4; c++) sd.BorderColor[c] = panprobe::kBorderWhite[c];
                    dev->CreateSampler(&sd, sCpu);
                    for (int c = 0; c < 4; c++) sd.BorderColor[c] = panprobe::kBorderCustom[c];
                    dev->CreateSampler(&sd, { sCpu.ptr + sampInc });

                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(rt, nullptr, rtvH);

                    ctx.BeginDirect();
                    SimBarrier(ctx.directCl, srcTex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                    D3D12_TEXTURE_COPY_LOCATION dTx{ srcTex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    D3D12_TEXTURE_COPY_LOCATION sTx{}; sTx.pResource = upTex; sTx.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; sTx.PlacedFootprint = fpTx;
                    ctx.directCl->CopyTextureRegion(&dTx, 0, 0, 0, &sTx, nullptr);
                    SimBarrier(ctx.directCl, srcTex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    bool initOk = ctx.FlushDirect("phase10_border_up").ok;

                    auto drawBorderAndRead = [&](UINT sampIdx, std::vector<float>* out, const char* tag) -> bool {
                        ctx.BeginDirect();
                        const float clr[4] = { 0, 0, 0, 1 };
                        ctx.directCl->ClearRenderTargetView(rtvH, clr, 0, nullptr);
                        D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                        ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                        ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                        ID3D12DescriptorHeap* hs[2] = { hSrv, hSamp };
                        ctx.directCl->SetDescriptorHeaps(2, hs);
                        ctx.directCl->SetGraphicsRootSignature(rs);
                        ctx.directCl->SetPipelineState(pso);
                        ctx.directCl->SetGraphicsRootDescriptorTable(0, hSrv->GetGPUDescriptorHandleForHeapStart());
                        D3D12_GPU_DESCRIPTOR_HANDLE sGpu = hSamp->GetGPUDescriptorHandleForHeapStart();
                        sGpu.ptr += (UINT64)sampIdx * sampInc;
                        ctx.directCl->SetGraphicsRootDescriptorTable(1, sGpu);
                        ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        ctx.directCl->DrawInstanced(3, 1, 0, 0);
                        totalUploads++;
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                        D3D12_TEXTURE_COPY_LOCATION dR{}; dR.pResource = rbRt; dR.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dR.PlacedFootprint = fpRt;
                        D3D12_TEXTURE_COPY_LOCATION sR{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                        ctx.directCl->CopyTextureRegion(&dR, 0, 0, 0, &sR, nullptr);
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                        if (!ctx.FlushDirect(tag).ok) return false;
                        return extractReadbackRgba(rbRt, fpRt, 64, 64, out);
                    };

                    std::vector<float> fWhite, fCustom;
                    if (!initOk ||
                        !drawBorderAndRead(0, &fWhite, "phase10_bdr_w") ||
                        !drawBorderAndRead(1, &fCustom, "phase10_bdr_c")) {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    } else {
                        float dInStd = panprobe::SampleDeltaRgba(fWhite, 64, 64, 32, 32, panprobe::kBorderInside);
                        float dOutStd = panprobe::SampleDeltaRgba(fWhite, 64, 64, 4, 4, panprobe::kBorderWhite);
                        float dIn = panprobe::SampleDeltaRgba(fCustom, 64, 64, 32, 32, panprobe::kBorderInside);
                        float dOut = std::max(
                            std::max(panprobe::SampleDeltaRgba(fCustom, 64, 64, 4, 4, panprobe::kBorderCustom),
                                     panprobe::SampleDeltaRgba(fCustom, 64, 64, 60, 4, panprobe::kBorderCustom)),
                            std::max(panprobe::SampleDeltaRgba(fCustom, 64, 64, 4, 60, panprobe::kBorderCustom),
                                     panprobe::SampleDeltaRgba(fCustom, 64, 64, 60, 60, panprobe::kBorderCustom)));
                        bool stdOk = (dInStd <= r.limit && dOutStd <= r.limit);
                        char nb[96];
                        std::snprintf(nb, sizeof(nb), "in=%.3f,out=%.3f,std_ok=%d", dIn, dOut, stdOk ? 1 : 0);
                        r.note = nb;
                        r.raw_min = dIn; r.raw_max = dOut;

                        if (!stdOk || dIn > r.limit) {
                            r.max_delta = std::max(dIn, std::max(dInStd, dOutStd));
                            r.reason = "border_interior_or_std_mismatch";
                            maybeDump12(r, fCustom, panprobe::BuildBorderTestRefRgba(64, 64), 64, 64);
                        } else if (dOut <= r.limit) {
                            r.max_delta = std::max(dIn, dOut);
                        } else if (panprobe::MatchesBorderFallback(fCustom, 64, 64, 4, 4, panprobe::kBorderInside, 0.06f)) {
                            r.skipped = true;
                            r.reason = "custom_border_color_unsupported";
                        } else {
                            r.max_delta = dOut;
                            r.reason = "border_color_mismatch";
                            maybeDump12(r, fCustom, panprobe::BuildBorderTestRefRgba(64, 64), 64, 64);
                        }
                    }
                }
                if (hRtv) hRtv->Release(); if (hSamp) hSamp->Release(); if (hSrv) hSrv->Release();
                if (rbRt) rbRt->Release(); if (upTex) upTex->Release(); if (rt) rt->Release(); if (srcTex) srcTex->Release();
                if (pso) pso->Release(); if (rs) rs->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 10d. gs_layers_queries (SV_RenderTargetArrayIndex 4-slice + PIPELINE_STATISTICS)
        {
            double t0 = SimNowMs();
            ResultRow r = makeSimRow("sim_phase10_panprobe_gs_layers_queries", "PP_GS_LAYERS_QUERY", "RTArray_PipeStats", 64, 64, "vkd3d", 0.03f);
            r.layers = 4;
            if (progress) progress->BeginCase(r.case_name, -1, "rtarray_queries");
            if (!compileFn) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                static const char* kGs12Hlsl = R"(
struct VSOut { float4 pos : SV_POSITION; uint layer : TEXCOORD0; };
struct GSOut { float4 pos : SV_POSITION; float4 col : COLOR0; uint rtIdx : SV_RenderTargetArrayIndex; };
VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    o.pos = float4(0, 0, 0.5f, 1.0f);
    o.layer = vid;
    return o;
}
[maxvertexcount(3)]
void GSMain(point VSOut inp[1], inout TriangleStream<GSOut> stream) {
    uint l = inp[0].layer;
    float4 pal[4] = {
        float4(0.90f, 0.15f, 0.15f, 1.0f),
        float4(0.15f, 0.85f, 0.20f, 1.0f),
        float4(0.15f, 0.35f, 0.92f, 1.0f),
        float4(0.92f, 0.78f, 0.15f, 1.0f)
    };
    float2 p[3] = { float2(-1, -1), float2(-1, 3), float2(3, -1) };
    [unroll] for (uint k = 0; k < 3; k++) {
        GSOut g;
        g.pos = float4(p[k], 0.5f, 1.0f);
        g.col = pal[l & 3u];
        g.rtIdx = l & 3u;
        stream.Append(g);
    }
    stream.RestartStrip();
}
float4 PSMain(GSOut i) : SV_TARGET { return i.col; }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* gsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D12RootSignature* rs = nullptr;
                ID3D12PipelineState* pso = nullptr;
                if (comp12(kGs12Hlsl, "VSMain", "vs_5_0", &vsB) &&
                    comp12(kGs12Hlsl, "GSMain", "gs_5_0", &gsB) &&
                    comp12(kGs12Hlsl, "PSMain", "ps_5_0", &psB)) {
                    D3D12_ROOT_SIGNATURE_DESC rsd{ 0, nullptr, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                    ID3DBlob* rsB = nullptr;
                    if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                        dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                        rsB->Release();
                    }
                    if (rs) {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                        pd.pRootSignature = rs;
                        pd.VS = { vsB->GetBufferPointer(), vsB->GetBufferSize() };
                        pd.GS = { gsB->GetBufferPointer(), gsB->GetBufferSize() };
                        pd.PS = { psB->GetBufferPointer(), psB->GetBufferSize() };
                        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                        pd.SampleMask = UINT_MAX;
                        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                        pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
                        pd.NumRenderTargets = 1;
                        pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
                        pd.SampleDesc.Count = 1;
                        dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso);
                    }
                }
                if (vsB) vsB->Release(); if (gsB) gsB->Release(); if (psB) psB->Release();

                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC arrD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                arrD.DepthOrArraySize = 4;
                ID3D12Resource* arrTex = nullptr;
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &arrD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), (void**)&arrTex);
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hRtv = nullptr;
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                D3D12_QUERY_HEAP_DESC qhd{ D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS, 1, 0 };
                ID3D12QueryHeap* qHeap = nullptr;
                dev->CreateQueryHeap(&qhd, __uuidof(ID3D12QueryHeap), (void**)&qHeap);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpSlice{}; UINT64 slSz = 0;
                if (arrTex) dev->GetCopyableFootprints(&arrD, 0, 1, 0, &fpSlice, nullptr, nullptr, &slSz);
                ID3D12Resource* rbS0 = arrTex ? ctx.CreateReadbackBuffer(std::max<UINT64>(slSz, 256)) : nullptr;
                ID3D12Resource* rbS3 = arrTex ? ctx.CreateReadbackBuffer(std::max<UINT64>(slSz, 256)) : nullptr;
                ID3D12Resource* rbQ  = ctx.CreateReadbackBuffer(std::max<UINT64>(sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS), 256));

                if (!rs || !pso || !arrTex || !hRtv || !qHeap || !rbS0 || !rbS3 || !rbQ) {
                    r.skipped = true; r.reason = "gs_layers_setup_unsupported";
                } else {
                    D3D12_RENDER_TARGET_VIEW_DESC rtvd{};
                    rtvd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    rtvd.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
                    rtvd.Texture2DArray.MipSlice = 0; rtvd.Texture2DArray.FirstArraySlice = 0; rtvd.Texture2DArray.ArraySize = 4;
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(arrTex, &rtvd, rtvH);

                    ctx.BeginDirect();
                    const float clr[4] = { 0, 0, 0, 1 };
                    ctx.directCl->ClearRenderTargetView(rtvH, clr, 0, nullptr);
                    D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                    ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                    ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                    ctx.directCl->SetGraphicsRootSignature(rs);
                    ctx.directCl->SetPipelineState(pso);
                    ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
                    ctx.directCl->BeginQuery(qHeap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
                    ctx.directCl->DrawInstanced(4, 1, 0, 0);
                    ctx.directCl->EndQuery(qHeap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
                    ctx.directCl->ResolveQueryData(qHeap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0, 1, rbQ, 0);
                    totalUploads++;

                    SimBarrier(ctx.directCl, arrTex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION d0{}; d0.pResource = rbS0; d0.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; d0.PlacedFootprint = fpSlice;
                    D3D12_TEXTURE_COPY_LOCATION s0L{ arrTex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    ctx.directCl->CopyTextureRegion(&d0, 0, 0, 0, &s0L, nullptr);
                    D3D12_TEXTURE_COPY_LOCATION d3L{}; d3L.pResource = rbS3; d3L.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; d3L.PlacedFootprint = fpSlice;
                    D3D12_TEXTURE_COPY_LOCATION s3L{ arrTex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 3 } };
                    ctx.directCl->CopyTextureRegion(&d3L, 0, 0, 0, &s3L, nullptr);

                    SimWaitResult wr = ctx.FlushDirect("phase10_gs_layers");
                    std::vector<float> s0, s3;
                    D3D12_QUERY_DATA_PIPELINE_STATISTICS pStats{};
                    bool qOk = false;
                    void* pq = nullptr;
                    if (wr.ok && SUCCEEDED(rbQ->Map(0, nullptr, &pq)) && pq) {
                        std::memcpy(&pStats, pq, sizeof(pStats));
                        rbQ->Unmap(0, nullptr);
                        qOk = true;
                    }
                    if (!wr.ok || !qOk || !extractReadbackRgba(rbS0, fpSlice, 64, 64, &s0) || !extractReadbackRgba(rbS3, fpSlice, 64, 64, &s3)) {
                        r.reason = !wr.ok ? wr.errReason : "readback_failed";
                        r.max_delta = 1.0f;
                    } else {
                        float dL0 = panprobe::SampleDeltaRgb(s0, 64, 64, 32, 32, panprobe::kLayerColors[0]);
                        float dL3 = panprobe::SampleDeltaRgb(s3, 64, 64, 32, 32, panprobe::kLayerColors[3]);
                        r.raw_min = std::min(dL0, dL3);
                        r.raw_max = std::max(dL0, dL3);
                        r.max_delta = r.raw_max;
                        char nb[128];
                        std::snprintf(nb, sizeof(nb), "l0=%.3f,l3=%.3f,gs_prims=%llu",
                                      dL0, dL3, (unsigned long long)pStats.GSPrimitives);
                        r.note = nb;
                        if (pStats.GSPrimitives < 4) {
                            r.max_delta = 1.0f; r.reason = "gs_pipe_stats_mismatch";
                        } else if (r.max_delta > r.limit) {
                            r.reason = "rt_array_layer_mismatch";
                            maybeDump12(r, s3, panprobe::BuildSolidRefRgba(64, 64, panprobe::kLayerColors[3]), 64, 64);
                        }
                    }
                }
                if (rbQ) rbQ->Release(); if (rbS3) rbS3->Release(); if (rbS0) rbS0->Release();
                if (qHeap) qHeap->Release(); if (hRtv) hRtv->Release(); if (arrTex) arrTex->Release();
                if (pso) pso->Release(); if (rs) rs->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 10e. large_draw (High-Vertex >= 65536 32-bit Index Buffer + Multi-Draw Loop)
        {
            double t0 = SimNowMs();
            ResultRow r = makeSimRow("sim_phase10_panprobe_large_draw", "PP_LARGE_DRAW", "Index32_MultiDraw", 64, 64, "vkd3d", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "index32_loop");
            if (!compileFn) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                const bool isHeavy = (opt.heavy || opt.dx12_heavy);
                const int gridN = isHeavy ? 180 : 108;
                const int drawLoops = isHeavy ? 8 : 4;
                struct LVert12 { float x, y; };
                std::vector<LVert12> verts((size_t)(gridN + 1) * (size_t)(gridN + 1));
                for (int y = 0; y <= gridN; y++) {
                    float ny = 1.0f - 2.0f * ((float)y / (float)gridN);
                    for (int x = 0; x <= gridN; x++) {
                        float nx = -1.0f + 2.0f * ((float)x / (float)gridN);
                        verts[(size_t)y * (size_t)(gridN + 1) + (size_t)x] = { nx, ny };
                    }
                }
                std::vector<uint32_t> indices;
                indices.reserve((size_t)gridN * (size_t)gridN * 6u);
                for (int y = 0; y < gridN; y++) {
                    for (int x = 0; x < gridN; x++) {
                        uint32_t i00 = (uint32_t)(y * (gridN + 1) + x);
                        uint32_t i10 = i00 + 1u;
                        uint32_t i01 = i00 + (uint32_t)(gridN + 1);
                        uint32_t i11 = i01 + 1u;
                        indices.push_back(i00); indices.push_back(i10); indices.push_back(i11);
                        indices.push_back(i00); indices.push_back(i11); indices.push_back(i01);
                    }
                }
                static const char* kLd12Hlsl = R"(
cbuffer CB0 : register(b0) { float4 uColor; };
struct VSIn { float2 pos : POSITION; };
float4 VSMain(VSIn i) : SV_POSITION { return float4(i.pos, 0.5f, 1.0f); }
float4 PSMain() : SV_TARGET { return uColor; }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D12RootSignature* rs = nullptr;
                ID3D12PipelineState* pso = nullptr;
                if (comp12(kLd12Hlsl, "VSMain", "vs_5_0", &vsB) && comp12(kLd12Hlsl, "PSMain", "ps_5_0", &psB)) {
                    D3D12_ROOT_PARAMETER rp{};
                    rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                    rp.Constants = { 0, 0, 4 };
                    rp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                    D3D12_ROOT_SIGNATURE_DESC rsd{ 1, &rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT };
                    ID3DBlob* rsB = nullptr;
                    if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                        dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                        rsB->Release();
                    }
                    if (rs) {
                        D3D12_INPUT_ELEMENT_DESC elem{ "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                        pd.pRootSignature = rs;
                        pd.VS = { vsB->GetBufferPointer(), vsB->GetBufferSize() };
                        pd.PS = { psB->GetBufferPointer(), psB->GetBufferSize() };
                        pd.InputLayout = { &elem, 1 };
                        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                        pd.SampleMask = UINT_MAX;
                        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                        pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                        pd.NumRenderTargets = 1;
                        pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
                        pd.SampleDesc.Count = 1;
                        dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso);
                    }
                }
                if (vsB) vsB->Release(); if (psB) psB->Release();

                ID3D12Resource* vb = ctx.CreateUploadBuffer(verts.data(), verts.size() * sizeof(LVert12));
                ID3D12Resource* ib = ctx.CreateUploadBuffer(indices.data(), indices.size() * sizeof(uint32_t));
                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                ID3D12Resource* rt = nullptr;
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), (void**)&rt);
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hRtv = nullptr;
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpRt{}; UINT64 rbSz = 0;
                if (rt) dev->GetCopyableFootprints(&rtD, 0, 1, 0, &fpRt, nullptr, nullptr, &rbSz);
                ID3D12Resource* rbRt = rt ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbSz, 256)) : nullptr;

                if (!rs || !pso || !vb || !ib || !rt || !hRtv || !rbRt) {
                    r.reason = "large_draw_setup_failed"; r.max_delta = 1.0f;
                } else {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(rt, nullptr, rtvH);
                    ctx.BeginDirect();
                    const float clr[4] = { 0, 0, 0, 1 };
                    ctx.directCl->ClearRenderTargetView(rtvH, clr, 0, nullptr);
                    D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                    ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                    ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                    ctx.directCl->SetGraphicsRootSignature(rs);
                    ctx.directCl->SetPipelineState(pso);
                    ctx.directCl->SetGraphicsRoot32BitConstants(0, 4, panprobe::kLargeDrawColor, 0);
                    D3D12_VERTEX_BUFFER_VIEW vbv{ vb->GetGPUVirtualAddress(), (UINT)(verts.size() * sizeof(LVert12)), (UINT)sizeof(LVert12) };
                    D3D12_INDEX_BUFFER_VIEW ibv{ ib->GetGPUVirtualAddress(), (UINT)(indices.size() * sizeof(uint32_t)), DXGI_FORMAT_R32_UINT };
                    ctx.directCl->IASetVertexBuffers(0, 1, &vbv);
                    ctx.directCl->IASetIndexBuffer(&ibv);
                    ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    for (int d = 0; d < drawLoops; d++) {
                        if (progress) {
                            char sb[32]; std::snprintf(sb, sizeof(sb), "draw %d/%d", d + 1, drawLoops);
                            progress->Heartbeat(sb);
                        }
                        ctx.directCl->DrawIndexedInstanced((UINT)indices.size(), 1, 0, 0, 0);
                        totalUploads++;
                    }
                    SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION dL{}; dL.pResource = rbRt; dL.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dL.PlacedFootprint = fpRt;
                    D3D12_TEXTURE_COPY_LOCATION sL{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    ctx.directCl->CopyTextureRegion(&dL, 0, 0, 0, &sL, nullptr);
                    SimWaitResult wr = ctx.FlushDirect("phase10_large_draw");
                    std::vector<float> fgpu;
                    if (!wr.ok || !extractReadbackRgba(rbRt, fpRt, 64, 64, &fgpu)) {
                        r.reason = !wr.ok ? wr.errReason : "readback_failed"; r.max_delta = 1.0f;
                    } else {
                        float dC = panprobe::SampleDeltaRgb(fgpu, 64, 64, 32, 32, panprobe::kLargeDrawColor);
                        float dA = panprobe::SampleDeltaRgb(fgpu, 64, 64, 8, 8, panprobe::kLargeDrawColor);
                        float dB = panprobe::SampleDeltaRgb(fgpu, 64, 64, 56, 56, panprobe::kLargeDrawColor);
                        r.raw_min = std::min(dC, std::min(dA, dB));
                        r.raw_max = std::max(dC, std::max(dA, dB));
                        r.max_delta = r.raw_max;
                        if (r.max_delta > r.limit) {
                            r.reason = "large_draw_mismatch";
                            maybeDump12(r, fgpu, panprobe::BuildSolidRefRgba(64, 64, panprobe::kLargeDrawColor), 64, 64);
                        }
                    }
                    char nb[96];
                    std::snprintf(nb, sizeof(nb), "draws=%d,idx=%u,ms=%d", drawLoops, (unsigned)indices.size(), (int)(SimNowMs() - t0));
                    r.note = nb;
                }
                if (rbRt) rbRt->Release(); if (hRtv) hRtv->Release(); if (rt) rt->Release();
                if (ib) ib->Release(); if (vb) vb->Release();
                if (pso) pso->Release(); if (rs) rs->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 10f. tess_perf (Quad-Domain fractional_even Tessellation Low vs High, capability-gated)
        {
            double t0 = SimNowMs();
            ResultRow r = makeSimRow("sim_phase10_panprobe_tess_perf", "PP_TESS_PERF", "QuadFracEven_LowHigh", 64, 64, "vkd3d", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "quad_frac_even");
            if (!compileFn) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                static const char* kQuadTess12Hlsl = R"(
cbuffer CB0 : register(b0) { float tessFactor; float3 _pad; };
struct VSOut { float3 pos : POSITION; };
VSOut VSMain(uint vid : SV_VertexID) {
    float2 p[4] = { float2(-1, 1), float2(1, 1), float2(-1, -1), float2(1, -1) };
    VSOut o; o.pos = float3(p[vid & 3u], 0.5f); return o;
}
struct HSConst { float edges[4] : SV_TessFactor; float inside[2] : SV_InsideTessFactor; };
HSConst HSConstFn() {
    HSConst c;
    c.edges[0] = tessFactor; c.edges[1] = tessFactor; c.edges[2] = tessFactor; c.edges[3] = tessFactor;
    c.inside[0] = tessFactor; c.inside[1] = tessFactor;
    return c;
}
[domain("quad")]
[partitioning("fractional_even")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(4)]
[patchconstantfunc("HSConstFn")]
VSOut HSMain(InputPatch<VSOut, 4> patch, uint pid : SV_OutputControlPointID) {
    return patch[pid];
}
struct DSOut { float4 pos : SV_POSITION; };
[domain("quad")]
DSOut DSMain(HSConst c, float2 uv : SV_DomainLocation, const OutputPatch<VSOut, 4> p) {
    float3 top = lerp(p[0].pos, p[1].pos, uv.x);
    float3 bot = lerp(p[2].pos, p[3].pos, uv.x);
    DSOut o; o.pos = float4(lerp(top, bot, uv.y), 1.0f); return o;
}
float4 PSMain(DSOut i) : SV_TARGET { return float4(0.30f, 0.62f, 0.92f, 1.0f); }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* hsB = nullptr; ID3DBlob* dsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D12RootSignature* rs = nullptr;
                ID3D12PipelineState* pso = nullptr;
                if (comp12(kQuadTess12Hlsl, "VSMain", "vs_5_0", &vsB) &&
                    comp12(kQuadTess12Hlsl, "HSMain", "hs_5_0", &hsB) &&
                    comp12(kQuadTess12Hlsl, "DSMain", "ds_5_0", &dsB) &&
                    comp12(kQuadTess12Hlsl, "PSMain", "ps_5_0", &psB)) {
                    D3D12_ROOT_PARAMETER rp{};
                    rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                    rp.Constants = { 0, 0, 4 };
                    rp.ShaderVisibility = D3D12_SHADER_VISIBILITY_HULL;
                    D3D12_ROOT_SIGNATURE_DESC rsd{ 1, &rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                    ID3DBlob* rsB = nullptr;
                    if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                        dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                        rsB->Release();
                    }
                    if (rs) {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                        pd.pRootSignature = rs;
                        pd.VS = { vsB->GetBufferPointer(), vsB->GetBufferSize() };
                        pd.HS = { hsB->GetBufferPointer(), hsB->GetBufferSize() };
                        pd.DS = { dsB->GetBufferPointer(), dsB->GetBufferSize() };
                        pd.PS = { psB->GetBufferPointer(), psB->GetBufferSize() };
                        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                        pd.SampleMask = UINT_MAX;
                        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                        pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH;
                        pd.NumRenderTargets = 1;
                        pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
                        pd.SampleDesc.Count = 1;
                        dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso);
                    }
                }
                if (vsB) vsB->Release(); if (hsB) hsB->Release(); if (dsB) dsB->Release(); if (psB) psB->Release();

                if (!rs || !pso) {
                    r.skipped = true; r.reason = "quad_tessellation_unsupported";
                } else {
                    D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                    D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                    ID3D12Resource* rt = nullptr;
                    dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), (void**)&rt);
                    D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                    ID3D12DescriptorHeap* hRtv = nullptr;
                    dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpRt{}; UINT64 rbSz = 0;
                    if (rt) dev->GetCopyableFootprints(&rtD, 0, 1, 0, &fpRt, nullptr, nullptr, &rbSz);
                    ID3D12Resource* rbRt = rt ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbSz, 256)) : nullptr;

                    if (!rt || !hRtv || !rbRt) {
                        r.reason = "tess_perf_setup_failed"; r.max_delta = 1.0f;
                    } else {
                        D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                        dev->CreateRenderTargetView(rt, nullptr, rtvH);
                        auto runTess12 = [&](float factor, int draws, std::vector<float>* out, double* elapsedMs, const char* tag) -> bool {
                            double ts = SimNowMs();
                            ctx.BeginDirect();
                            const float clr[4] = { 0, 0, 0, 1 };
                            ctx.directCl->ClearRenderTargetView(rtvH, clr, 0, nullptr);
                            D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                            ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                            ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                            ctx.directCl->SetGraphicsRootSignature(rs);
                            ctx.directCl->SetPipelineState(pso);
                            const float fConst[4] = { factor, 0, 0, 0 };
                            ctx.directCl->SetGraphicsRoot32BitConstants(0, 4, fConst, 0);
                            ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
                            for (int d = 0; d < draws; d++) {
                                ctx.directCl->DrawInstanced(4, 1, 0, 0);
                                totalUploads++;
                            }
                            SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                            D3D12_TEXTURE_COPY_LOCATION dL{}; dL.pResource = rbRt; dL.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dL.PlacedFootprint = fpRt;
                            D3D12_TEXTURE_COPY_LOCATION sL{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                            ctx.directCl->CopyTextureRegion(&dL, 0, 0, 0, &sL, nullptr);
                            SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                            bool ok = ctx.FlushDirect(tag).ok && extractReadbackRgba(rbRt, fpRt, 64, 64, out);
                            *elapsedMs = SimNowMs() - ts;
                            return ok;
                        };
                        std::vector<float> fLow, fHigh;
                        double lowMs = 0.0, highMs = 0.0;
                        float highFactor = (opt.heavy || opt.dx12_heavy) ? 32.0f : 16.0f;
                        if (progress) progress->Heartbeat("tess_low");
                        bool okA = runTess12(2.0f, 4, &fLow, &lowMs, "phase10_tess_lo");
                        if (progress) progress->Heartbeat("tess_high");
                        bool okB = runTess12(highFactor, 4, &fHigh, &highMs, "phase10_tess_hi");
                        if (!okA || !okB) {
                            r.reason = "readback_failed"; r.max_delta = 1.0f;
                        } else {
                            float dL = panprobe::SampleDeltaRgb(fLow, 64, 64, 32, 32, panprobe::kTessQuadColor);
                            float dH = panprobe::SampleDeltaRgb(fHigh, 64, 64, 32, 32, panprobe::kTessQuadColor);
                            r.raw_min = std::min(dL, dH);
                            r.raw_max = std::max(dL, dH);
                            r.max_delta = r.raw_max;
                            char nb[96];
                            std::snprintf(nb, sizeof(nb), "low_ms=%.2f,high_ms=%.2f,f=%.0f", lowMs, highMs, highFactor);
                            r.note = nb;
                            if (r.max_delta > r.limit) {
                                r.reason = "tess_quad_mismatch";
                                maybeDump12(r, fHigh, panprobe::BuildSolidRefRgba(64, 64, panprobe::kTessQuadColor), 64, 64);
                            }
                        }
                    }
                    if (rbRt) rbRt->Release(); if (hRtv) hRtv->Release(); if (rt) rt->Release();
                }
                if (pso) pso->Release(); if (rs) rs->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 10g. bc_perf (Cold Mipmapped BC Upload vs Warm Sampling Burst + CaseThreshold Check)
        {
            double t0 = SimNowMs();
            ResultRow r = makeSimRow("sim_phase10_panprobe_bc_perf", "PP_BC_PERF", "MipChain_ColdWarmBC", 64, 64, "vkd3d", 0.04f);
            r.mips = 7;
            if (progress) progress->BeginCase(r.case_name, -1, "mipchain");
            if (!compileFn) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                static const char* kBcPerf12Hlsl = R"(
cbuffer CB0 : register(b0) { float mipLod; float3 _pad; };
Texture2D<float4> tex : register(t0);
SamplerState samp : register(s0);
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.5f, 1.0f);
    o.uv = uv;
    return o;
}
float4 PSMain(VSOut i) : SV_TARGET { return tex.SampleLevel(samp, i.uv, mipLod); }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D12RootSignature* rs = nullptr;
                ID3D12PipelineState* pso = nullptr;
                if (comp12(kBcPerf12Hlsl, "VSMain", "vs_5_0", &vsB) && comp12(kBcPerf12Hlsl, "PSMain", "ps_5_0", &psB)) {
                    D3D12_DESCRIPTOR_RANGE rngSrv{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 };
                    D3D12_ROOT_PARAMETER rps[2]{};
                    rps[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                    rps[0].Constants = { 0, 0, 4 };
                    rps[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                    rps[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                    rps[1].DescriptorTable = { 1, &rngSrv };
                    rps[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                    D3D12_STATIC_SAMPLER_DESC samp{};
                    samp.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
                    samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                    samp.MaxLOD = D3D12_FLOAT32_MAX;
                    samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                    D3D12_ROOT_SIGNATURE_DESC rsd{ 2, rps, 1, &samp, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                    ID3DBlob* rsB = nullptr;
                    if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                        dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                        rsB->Release();
                    }
                    if (rs) {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                        pd.pRootSignature = rs;
                        pd.VS = { vsB->GetBufferPointer(), vsB->GetBufferSize() };
                        pd.PS = { psB->GetBufferPointer(), psB->GetBufferSize() };
                        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                        pd.SampleMask = UINT_MAX;
                        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                        pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                        pd.NumRenderTargets = 1;
                        pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
                        pd.SampleDesc.Count = 1;
                        dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso);
                    }
                }
                if (vsB) vsB->Release(); if (psB) psB->Release();

                auto chkSup12 = [&](DXGI_FORMAT fmt) -> bool {
                    D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{};
                    fs.Format = fmt;
                    return SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs))) &&
                           (fs.Support1 & D3D12_FORMAT_SUPPORT1_TEXTURE2D) &&
                           (fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE);
                };
                struct Bc12Cand { Fmt fmt; DXGI_FORMAT dx; const char* name; };
                const Bc12Cand kCands[3] = {
                    { FMT_BC1, DXGI_FORMAT_BC1_UNORM, "BC1_UNORM" },
                    { FMT_BC3, DXGI_FORMAT_BC3_UNORM, "BC3_UNORM" },
                    { FMT_BC7, DXGI_FORMAT_BC7_UNORM, "BC7_UNORM" },
                };
                std::vector<Bc12Cand> active;
                for (const auto& c : kCands) {
                    if (FormatEnabled(opt, c.name) && chkSup12(c.dx)) active.push_back(c);
                }
                if (active.empty()) {
                    for (const auto& c : kCands) {
                        if (chkSup12(c.dx)) active.push_back(c);
                    }
                }

                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                ID3D12Resource* rt = nullptr;
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), (void**)&rt);
                D3D12_DESCRIPTOR_HEAP_DESC hdSrv{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hSrv = nullptr; ID3D12DescriptorHeap* hRtv = nullptr;
                dev->CreateDescriptorHeap(&hdSrv, __uuidof(ID3D12DescriptorHeap), (void**)&hSrv);
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpRt{}; UINT64 rbSz = 0;
                if (rt) dev->GetCopyableFootprints(&rtD, 0, 1, 0, &fpRt, nullptr, nullptr, &rbSz);
                ID3D12Resource* rbRt = rt ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbSz, 256)) : nullptr;

                if (!rs || !pso || !rt || !hSrv || !hRtv || !rbRt || active.empty()) {
                    r.skipped = active.empty();
                    r.reason = active.empty() ? "bc_perf_formats_unsupported" : "bc_perf_setup_failed";
                    if (!r.skipped) r.max_delta = 1.0f;
                } else {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(rt, nullptr, rtvH);

                    const auto mipChain = BuildMipChainFromMip0RGBA(64, 64, 7);
                    const int warmDraws = (opt.heavy || opt.dx12_heavy) ? 24 : 12;
                    double coldMs = 0.0, warmMs = 0.0;
                    float worstDelta = 0.0f;
                    float worstLimit = CaseThreshold(FMT_BC1, 64, 64, false);
                    bool dumped = false;

                    for (size_t fi = 0; fi < active.size(); fi++) {
                        const auto& c = active[fi];
                        if (progress) progress->Heartbeat(c.name);
                        const int bpb = FmtBlockBytes(c.fmt);
                        std::vector<std::vector<uint8_t>> encodedMips(mipChain.size());
                        for (size_t m = 0; m < mipChain.size(); m++) {
                            encodedMips[m] = panprobe::EncodePanProbeBcLevel(c.fmt, mipChain[m]);
                        }

                        double tCold = SimNowMs();
                        D3D12_RESOURCE_DESC td = SimTex2D(64, 64, c.dx, D3D12_RESOURCE_FLAG_NONE, 7);
                        ID3D12Resource* bcTex = nullptr;
                        dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COMMON, nullptr, __uuidof(ID3D12Resource), (void**)&bcTex);
                        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fps[7]{};
                        UINT numRows[7]{};
                        UINT64 rowSz[7]{};
                        UINT64 upTotal = 0;
                        if (bcTex) dev->GetCopyableFootprints(&td, 0, 7, 0, fps, numRows, rowSz, &upTotal);

                        std::vector<uint8_t> upBytes(std::max<size_t>((size_t)upTotal, 256), 0);
                        for (size_t m = 0; m < 7; m++) {
                            int bx = std::max(1, (mipChain[m].w + 3) / 4);
                            int by = std::max(1, (mipChain[m].h + 3) / 4);
                            size_t srcRowBytes = (size_t)bx * (size_t)bpb;
                            for (int row = 0; row < by; row++) {
                                std::memcpy(upBytes.data() + fps[m].Offset + (size_t)row * fps[m].Footprint.RowPitch,
                                            encodedMips[m].data() + (size_t)row * srcRowBytes,
                                            srcRowBytes);
                            }
                        }
                        ID3D12Resource* upBuf = bcTex ? ctx.CreateUploadBuffer(upBytes.data(), std::max<UINT64>(upTotal, 256)) : nullptr;
                        if (!bcTex || !upBuf) {
                            worstDelta = 1.0f; r.reason = "bc_perf_tex_failed";
                            if (upBuf) upBuf->Release(); if (bcTex) bcTex->Release();
                            break;
                        }

                        D3D12_SHADER_RESOURCE_VIEW_DESC srvD{};
                        srvD.Format = c.dx; srvD.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                        srvD.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                        srvD.Texture2D.MipLevels = 7;
                        dev->CreateShaderResourceView(bcTex, &srvD, hSrv->GetCPUDescriptorHandleForHeapStart());

                        // Upload + draw mip 0 (Cold)
                        ctx.BeginDirect();
                        SimBarrier(ctx.directCl, bcTex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                        for (UINT m = 0; m < 7; m++) {
                            D3D12_TEXTURE_COPY_LOCATION dst{ bcTex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { m } };
                            D3D12_TEXTURE_COPY_LOCATION src{}; src.pResource = upBuf; src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; src.PlacedFootprint = fps[m];
                            ctx.directCl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
                            totalUploads++;
                        }
                        SimBarrier(ctx.directCl, bcTex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                        D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                        ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                        ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                        ctx.directCl->SetDescriptorHeaps(1, &hSrv);
                        ctx.directCl->SetGraphicsRootSignature(rs);
                        ctx.directCl->SetPipelineState(pso);
                        const float lod0[4] = { 0.0f, 0, 0, 0 };
                        ctx.directCl->SetGraphicsRoot32BitConstants(0, 4, lod0, 0);
                        ctx.directCl->SetGraphicsRootDescriptorTable(1, hSrv->GetGPUDescriptorHandleForHeapStart());
                        ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        ctx.directCl->DrawInstanced(3, 1, 0, 0);
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                        D3D12_TEXTURE_COPY_LOCATION dR0{}; dR0.pResource = rbRt; dR0.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dR0.PlacedFootprint = fpRt;
                        D3D12_TEXTURE_COPY_LOCATION sR0{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                        ctx.directCl->CopyTextureRegion(&dR0, 0, 0, 0, &sR0, nullptr);
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                        std::vector<float> fMip0, fMipLast;
                        bool coldOk = ctx.FlushDirect("phase10_bc_cold").ok && extractReadbackRgba(rbRt, fpRt, 64, 64, &fMip0);
                        coldMs += (SimNowMs() - tCold);

                        // Warm sampling burst at mip 6
                        double tWarm = SimNowMs();
                        ctx.BeginDirect();
                        ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                        ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                        ctx.directCl->SetDescriptorHeaps(1, &hSrv);
                        ctx.directCl->SetGraphicsRootSignature(rs);
                        ctx.directCl->SetPipelineState(pso);
                        const float lod6[4] = { 6.0f, 0, 0, 0 };
                        ctx.directCl->SetGraphicsRoot32BitConstants(0, 4, lod6, 0);
                        ctx.directCl->SetGraphicsRootDescriptorTable(1, hSrv->GetGPUDescriptorHandleForHeapStart());
                        ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        for (int rep = 0; rep < warmDraws; rep++) ctx.directCl->DrawInstanced(3, 1, 0, 0);
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                        ctx.directCl->CopyTextureRegion(&dR0, 0, 0, 0, &sR0, nullptr);
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                        bool warmOk = ctx.FlushDirect("phase10_bc_warm").ok && extractReadbackRgba(rbRt, fpRt, 64, 64, &fMipLast);
                        warmMs += (SimNowMs() - tWarm);

                        upBuf->Release();
                        bcTex->Release();

                        if (!coldOk || !warmOk) {
                            worstDelta = 1.0f; r.reason = "readback_failed"; break;
                        }

                        RefImage ref0;
                        int bx0 = std::max(1, (64 + 3) / 4);
                        DecodeReference(c.fmt, encodedMips[0].data(), encodedMips[0].size(),
                                        64, 64, bx0 * bpb, &ref0);
                        unsigned chans = (c.fmt == FMT_BC1) ? ChannelsRGB() : ChannelsRGBA();
                        Delta d0 = ComputeDelta(fMip0.data(), 64, 64, 256, ref0, chans, SNORM_NONE);
                        float m0Delta = std::max(d0.max_v[0], std::max(d0.max_v[1], d0.max_v[2]));
                        if (chans & 8u) m0Delta = std::max(m0Delta, d0.max_v[3]);
                        float m0Lim = CaseThreshold(c.fmt, 64, 64, false);

                        RefImage refLast;
                        DecodeReference(c.fmt, encodedMips.back().data(), encodedMips.back().size(),
                                        1, 1, bpb, &refLast);
                        float mLastDelta = panprobe::SampleDeltaRgb(fMipLast, 64, 64, 32, 32, refLast.rgba.data());
                        float mLastLim = OddEdgeRingThreshold(c.fmt, 1, 1, false);

                        float caseDelta = (mLastDelta > mLastLim) ? std::max(m0Delta, mLastDelta) : m0Delta;
                        float caseLim = (mLastDelta > mLastLim) ? mLastLim : m0Lim;
                        if (caseDelta > worstDelta) {
                            worstDelta = caseDelta;
                            worstLimit = caseLim;
                        }
                        if (m0Delta > m0Lim && !dumped) {
                            dumped = true;
                            maybeDump12(r, fMip0, ref0.rgba, 64, 64);
                        }
                    }

                    r.limit = worstLimit;
                    r.raw_min = 0.0f;
                    r.raw_max = worstDelta;
                    r.max_delta = worstDelta;
                    if (r.max_delta > r.limit && r.reason.empty()) r.reason = "bc_perf_mip_mismatch";
                    char nb[128];
                    std::snprintf(nb, sizeof(nb), "cold_ms=%.2f,warm_ms=%.2f,fmts=%u",
                                  coldMs, warmMs, (unsigned)active.size());
                    if (!r.note.empty()) r.note += ",";
                    r.note += nb;
                }
                if (hRtv) hRtv->Release(); if (hSrv) hSrv->Release();
                if (rbRt) rbRt->Release(); if (rt) rt->Release();
                if (pso) pso->Release(); if (rs) rs->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }
    }

    // -----------------------------------------------------------------
    // Phase 9: Modern vkd3d-proton Suite (Wave/Int64, RS 1.1, Barriers, Tiled, PSO Cache)
    // -----------------------------------------------------------------
    if (runPhases1To7 && SimPhaseEnabled(opt, 9)) {
        // 9a: SM 6.5 Wave Ops + Int64 Shader Ops Compute Dispatch & Readback
        {
            ResultRow r = makeSimRow("sim_phase9_wave_int64", "WAVE_INT64_SM65", "WaveOps+Int64CS", 64, 1, "compute");
            double t0 = SimNowMs();
            bool waveValid = ValidateDxilContainer(kDxilWaveOpsCs65, sizeof(kDxilWaveOpsCs65), 0x50065u);
            bool i64Valid = ValidateDxilContainer(kDxilInt64Cs65, sizeof(kDxilInt64Cs65), 0x50065u);
            if (!probe.options1Queried || (!probe.waveOps && !probe.int64ShaderOps) || !probe.smSupported[2]) {
                r.skipped = true; r.reason = "wave_int64_sm65_unsupported";
            } else if (!dx12PrereqHeapReady) {
                r.not_run = true; r.reason = "dx12_prereq_dxvm_heap_pending";
            } else if (!waveValid || !i64Valid) {
                r.skipped = true; r.reason = "dxil_wave_int64_invalid";
            } else {
                D3D12_DESCRIPTOR_RANGE rng{ D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0 };
                D3D12_ROOT_PARAMETER rp{};
                rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                rp.DescriptorTable = { 1, &rng };
                D3D12_ROOT_SIGNATURE_DESC rsd{ 1, &rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
                if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                    dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                    rsB->Release();
                }
                D3D12_DESCRIPTOR_HEAP_DESC hd{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                ID3D12DescriptorHeap* heap = nullptr;
                dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&heap);
                ID3D12Resource* uavBuf = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

                if (!rs || !heap || !uavBuf) {
                    r.reason = "wave_int64_setup_failed"; r.max_delta = 1.0f;
                } else {
                    D3D12_UNORDERED_ACCESS_VIEW_DESC ud{};
                    ud.Format = DXGI_FORMAT_UNKNOWN; ud.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                    ud.Buffer.NumElements = 16; ud.Buffer.StructureByteStride = 4;
                    dev->CreateUnorderedAccessView(uavBuf, nullptr, &ud, heap->GetCPUDescriptorHandleForHeapStart());

                    auto runSubCs = [&](const uint8_t* blob, size_t sz, uint32_t out[4], HRESULT* hrOut) -> bool {
                        D3D12_COMPUTE_PIPELINE_STATE_DESC cpd{};
                        cpd.pRootSignature = rs;
                        cpd.CS = { blob, sz };
                        ID3D12PipelineState* pso = nullptr;
                        *hrOut = dev->CreateComputePipelineState(&cpd, __uuidof(ID3D12PipelineState), (void**)&pso);
                        if (FAILED(*hrOut) || !pso) return false;
                        ctx.BeginDirect();
                        ID3D12DescriptorHeap* hs[] = { heap };
                        ctx.directCl->SetDescriptorHeaps(1, hs);
                        ctx.directCl->SetComputeRootSignature(rs);
                        ctx.directCl->SetPipelineState(pso);
                        ctx.directCl->SetComputeRootDescriptorTable(0, heap->GetGPUDescriptorHandleForHeapStart());
                        ctx.directCl->Dispatch(1, 1, 1);
                        SimWaitResult wr = ctx.FlushDirect("phase9_wave_int64");
                        pso->Release();
                        if (!wr.ok) return false;
                        std::string errS;
                        return ctx.ReadbackBytes(uavBuf, 16, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, "phase9_wave_int64", &errS);
                    };

                    bool ranAny = false, psoRejected = false;
                    HRESULT lastHr = S_OK;
                    uint32_t wOut[4]{}, iOut[4]{};
                    bool wOk = true, iOk = true;
                    if (probe.waveOps) {
                        if (runSubCs(kDxilWaveOpsCs65, sizeof(kDxilWaveOpsCs65), wOut, &lastHr)) {
                            ranAny = true;
                            wOk = (wOut[0] == 1u && wOut[1] >= 1u);
                        } else if (FAILED(lastHr)) {
                            psoRejected = true;
                        } else {
                            wOk = false;
                        }
                    }
                    if (probe.int64ShaderOps) {
                        if (runSubCs(kDxilInt64Cs65, sizeof(kDxilInt64Cs65), iOut, &lastHr)) {
                            ranAny = true;
                            iOk = (iOut[0] == 0x22222213u && iOut[1] == 0x22222223u);
                        } else if (FAILED(lastHr)) {
                            psoRejected = true;
                        } else {
                            iOk = false;
                        }
                    }

                    char nb[128];
                    std::snprintf(nb, sizeof(nb), "w=%u/%u,i64=0x%X/0x%X", wOut[0], wOut[1], iOut[0], iOut[1]);
                    r.note = nb;
                    if (!ranAny && psoRejected) {
                        r.skipped = true;
                        char rb[64]; std::snprintf(rb, sizeof(rb), "dxil_cs65_pso_0x%08X", (unsigned)lastHr);
                        r.reason = rb;
                    } else if (!wOk || !iOk) {
                        r.reason = "wave_int64_mismatch"; r.max_delta = 1.0f;
                    } else {
                        r.raw_min = 1.0f; r.raw_max = 1.0f;
                    }
                }
                if (uavBuf) uavBuf->Release();
                if (heap) heap->Release();
                if (rs) rs->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 9b: Root Signature 1.1 DESCRIPTORS_VOLATILE Dynamic Descriptor Update
        {
            ResultRow r = makeSimRow("sim_phase9_rs11_dynamic_res", "ROOTSIG_V1_1_VOLATILE", "DescriptorsVolatile", 64, 64, "vkd3d");
            double t0 = SimNowMs();
            if (!probe.rootSigQueried || probe.maxRootSigVersion < 2 || !ctx.serializeVersionedRs) {
                r.skipped = true; r.reason = "rootsig_1_1_unsupported";
            } else if (!dx12PrereqHeapReady) {
                r.not_run = true; r.reason = "dx12_prereq_dxvm_heap_pending";
            } else if (!compileFn) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                static const char* kRs11Hlsl = R"(
Texture2D<float4> tex0 : register(t0);
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut VSMain(uint vid : SV_VertexID) {
    float2 pos[3] = { float2(-1,-1), float2(-1,3), float2(3,-1) };
    VSOut o; o.pos = float4(pos[vid], 0.0f, 1.0f); o.uv = float2(0.0f, 0.0f); return o;
}
float4 PSMain(VSOut i) : SV_TARGET { return tex0.Load(int3(0, 0, 0)); }
)";
                ID3DBlob* vs = nullptr; ID3DBlob* ps = nullptr;
                compileFn(kRs11Hlsl, std::strlen(kRs11Hlsl), nullptr, nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs, nullptr);
                compileFn(kRs11Hlsl, std::strlen(kRs11Hlsl), nullptr, nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &ps, nullptr);

                BcnDescriptorRange1 rng1{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0x2u /*DESCRIPTORS_VOLATILE*/, 0 };
                BcnRootParameter1 rp1{};
                rp1.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                rp1.DescriptorTable = { 1, &rng1 };
                rp1.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                BcnVersionedRootSignatureDesc vdesc{};
                vdesc.Version = 2;
                vdesc.Desc_1_1 = { 1, &rp1, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
                if (SUCCEEDED(ctx.serializeVersionedRs(&vdesc, &rsB, nullptr)) && rsB) {
                    dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                    rsB->Release();
                }
                ID3D12PipelineState* pso = nullptr;
                if (rs && vs && ps) {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                    pd.pRootSignature = rs;
                    pd.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
                    pd.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
                    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                    pd.SampleMask = UINT_MAX;
                    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                    pd.NumRenderTargets = 1; pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; pd.SampleDesc.Count = 1;
                    dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso);
                }

                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                D3D12_RESOURCE_DESC txD = SimTex2D(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM);
                ID3D12Resource* rt = nullptr; ID3D12Resource* txA = nullptr; ID3D12Resource* txB = nullptr;
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), (void**)&rt);
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &txD, D3D12_RESOURCE_STATE_COMMON, nullptr, __uuidof(ID3D12Resource), (void**)&txA);
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &txD, D3D12_RESOURCE_STATE_COMMON, nullptr, __uuidof(ID3D12Resource), (void**)&txB);
                D3D12_DESCRIPTOR_HEAP_DESC hdSrv{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 64, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hSrv = nullptr; ID3D12DescriptorHeap* hRtv = nullptr;
                dev->CreateDescriptorHeap(&hdSrv, __uuidof(ID3D12DescriptorHeap), (void**)&hSrv);
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpTx{}, fpRt{}; UINT64 txSz = 0, rtSz = 0;
                if (txA) dev->GetCopyableFootprints(&txD, 0, 1, 0, &fpTx, nullptr, nullptr, &txSz);
                if (rt) dev->GetCopyableFootprints(&rtD, 0, 1, 0, &fpRt, nullptr, nullptr, &rtSz);
                std::vector<uint8_t> pxA(std::max<size_t>((size_t)txSz, 256), 0), pxB(std::max<size_t>((size_t)txSz, 256), 0);
                pxA[fpTx.Offset + 0] = 200; pxA[fpTx.Offset + 1] = 20;  pxA[fpTx.Offset + 2] = 20;  pxA[fpTx.Offset + 3] = 255;
                pxB[fpTx.Offset + 0] = 64;  pxB[fpTx.Offset + 1] = 191; pxB[fpTx.Offset + 2] = 128; pxB[fpTx.Offset + 3] = 255;
                ID3D12Resource* upA = ctx.CreateUploadBuffer(pxA.data(), std::max<UINT64>(txSz, 256));
                ID3D12Resource* upB = ctx.CreateUploadBuffer(pxB.data(), std::max<UINT64>(txSz, 256));
                ID3D12Resource* rbRt = rt ? ctx.CreateReadbackBuffer(std::max<UINT64>(rtSz, 256)) : nullptr;

                if (!pso || !rt || !txA || !txB || !hSrv || !hRtv || !upA || !upB || !rbRt) {
                    r.reason = "rs11_setup_failed"; r.max_delta = 1.0f;
                } else {
                    UINT inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
                    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sd.Texture2D.MipLevels = 1;
                    D3D12_CPU_DESCRIPTOR_HANDLE cpu0 = hSrv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateShaderResourceView(txA, &sd, cpu0);
                    dev->CreateRenderTargetView(rt, nullptr, hRtv->GetCPUDescriptorHandleForHeapStart());

                    ctx.BeginDirect();
                    SimBarrier(ctx.directCl, txA, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                    SimBarrier(ctx.directCl, txB, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                    D3D12_TEXTURE_COPY_LOCATION dA{ txA, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    D3D12_TEXTURE_COPY_LOCATION dB{ txB, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    D3D12_TEXTURE_COPY_LOCATION sA{}; sA.pResource = upA; sA.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; sA.PlacedFootprint = fpTx;
                    D3D12_TEXTURE_COPY_LOCATION sB{}; sB.pResource = upB; sB.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; sB.PlacedFootprint = fpTx;
                    ctx.directCl->CopyTextureRegion(&dA, 0, 0, 0, &sA, nullptr);
                    ctx.directCl->CopyTextureRegion(&dB, 0, 0, 0, &sB, nullptr);
                    SimBarrier(ctx.directCl, txA, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    SimBarrier(ctx.directCl, txB, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

                    D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                    ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                    ID3D12DescriptorHeap* hs[] = { hSrv };
                    ctx.directCl->SetDescriptorHeaps(1, hs);
                    ctx.directCl->SetGraphicsRootSignature(rs);
                    ctx.directCl->SetPipelineState(pso);
                    D3D12_GPU_DESCRIPTOR_HANDLE gpu0 = hSrv->GetGPUDescriptorHandleForHeapStart();
                    ctx.directCl->SetGraphicsRootDescriptorTable(0, gpu0);
                    ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    ctx.directCl->DrawInstanced(3, 1, 0, 0);

                    // Write volatile slot 7 dynamically after recording draw 1, then rebind to slot 7 for draw 2
                    dev->CreateShaderResourceView(txB, &sd, { cpu0.ptr + (SIZE_T)7 * inc });
                    ctx.directCl->SetGraphicsRootDescriptorTable(0, { gpu0.ptr + (UINT64)7 * inc });
                    ctx.directCl->DrawInstanced(3, 1, 0, 0);
                    totalUploads += 2;

                    SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION rD{}; rD.pResource = rbRt; rD.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; rD.PlacedFootprint = fpRt;
                    D3D12_TEXTURE_COPY_LOCATION rS{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    ctx.directCl->CopyTextureRegion(&rD, 0, 0, 0, &rS, nullptr);

                    SimWaitResult wr = ctx.FlushDirect("phase9_rs11");
                    if (!wr.ok) { r.reason = wr.errReason; r.max_delta = 1.0f; }
                    else {
                        uint8_t px[4]{}; void* p = nullptr;
                        if (SUCCEEDED(rbRt->Map(0, nullptr, &p)) && p) {
                            std::memcpy(px, static_cast<uint8_t*>(p) + fpRt.Offset, 4);
                            rbRt->Unmap(0, nullptr);
                        }
                        char nb[64]; std::snprintf(nb, sizeof(nb), "rgba=%u/%u/%u/%u", px[0], px[1], px[2], px[3]);
                        r.note = nb;
                        if (px[0] != 64 || px[1] != 191 || px[2] != 128) {
                            r.reason = "rs11_volatile_mismatch"; r.max_delta = 1.0f;
                        } else {
                            r.raw_min = 1.0f; r.raw_max = 1.0f;
                        }
                    }
                }
                if (rbRt) rbRt->Release(); if (upB) upB->Release(); if (upA) upA->Release();
                if (hRtv) hRtv->Release(); if (hSrv) hSrv->Release();
                if (txB) txB->Release(); if (txA) txA->Release(); if (rt) rt->Release();
                if (pso) pso->Release(); if (rs) rs->Release();
                if (vs) vs->Release(); if (ps) ps->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 9c: Enhanced Barriers (ID3D12GraphicsCommandList7::Barrier)
        {
            ResultRow r = makeSimRow("sim_phase9_enhanced_barriers", "ENHANCED_BARRIERS", "CmdList7Barrier", 64, 64, "vkd3d");
            double t0 = SimNowMs();
            if (!probe.options12Queried || !probe.enhancedBarriersSupported) {
                r.skipped = true; r.reason = "enhanced_barriers_unsupported";
            } else if (!dx12PrereqHeapReady) {
                r.not_run = true; r.reason = "dx12_prereq_dxvm_heap_pending";
            } else {
                ID3D12Resource* buf = ctx.CreateDefaultBuffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                D3D12_DESCRIPTOR_HEAP_DESC hdGpu{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                D3D12_DESCRIPTOR_HEAP_DESC hdCpu{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hGpu = nullptr; ID3D12DescriptorHeap* hCpu = nullptr;
                dev->CreateDescriptorHeap(&hdGpu, __uuidof(ID3D12DescriptorHeap), (void**)&hGpu);
                dev->CreateDescriptorHeap(&hdCpu, __uuidof(ID3D12DescriptorHeap), (void**)&hCpu);
                if (!buf || !hGpu || !hCpu) {
                    r.reason = "enhanced_barrier_alloc_failed"; r.max_delta = 1.0f;
                } else {
                    D3D12_UNORDERED_ACCESS_VIEW_DESC ud{};
                    ud.Format = DXGI_FORMAT_R32_UINT; ud.ViewDimension = D3D12_UAV_DIMENSION_BUFFER; ud.Buffer.NumElements = 64;
                    dev->CreateUnorderedAccessView(buf, nullptr, &ud, hGpu->GetCPUDescriptorHandleForHeapStart());
                    dev->CreateUnorderedAccessView(buf, nullptr, &ud, hCpu->GetCPUDescriptorHandleForHeapStart());
                    ctx.BeginDirect();
                    ctx.directCl->SetDescriptorHeaps(1, &hGpu);
                    UINT vals[4] = { 0x2468ACE0u, 0x2468ACE0u, 0x2468ACE0u, 0x2468ACE0u };
                    ctx.directCl->ClearUnorderedAccessViewUint(hGpu->GetGPUDescriptorHandleForHeapStart(),
                                                               hCpu->GetCPUDescriptorHandleForHeapStart(), buf, vals, 0, nullptr);
                    if (!TryEnhancedGlobalBarrier(ctx.directCl, 0)) {
                        ctx.directCl->Close();
                        r.skipped = true; r.reason = "cmdlist7_interface_unavailable";
                    } else {
                        SimWaitResult wr = ctx.FlushDirect("phase9_enh_barrier");
                        if (!wr.ok) { r.reason = wr.errReason; r.max_delta = 1.0f; }
                        else {
                            uint32_t rb[64]{}; std::string errS;
                            if (!ctx.ReadbackBytes(buf, sizeof(rb), rb, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, "phase9_enh_barrier", &errS)) {
                                r.reason = errS; r.max_delta = 1.0f;
                            } else if (rb[0] != 0x2468ACE0u) {
                                r.reason = "enhanced_barrier_mismatch"; r.max_delta = 1.0f;
                            } else {
                                r.raw_min = 1.0f; r.raw_max = 1.0f; r.note = "global_barrier=ok,val=0x2468ACE0";
                            }
                        }
                    }
                }
                if (hCpu) hCpu->Release(); if (hGpu) hGpu->Release(); if (buf) buf->Release();
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 9d: Tiled / Sparse Reserved Resource + UpdateTileMappings + Round-Trip
        {
            ResultRow r = makeSimRow("sim_phase9_tiled_sparse", "TILED_SPARSE_2D", "ReservedRes+TileMap", 128, 128, "vkd3d");
            double t0 = SimNowMs();
            if (!probe.optionsQueried || probe.tiledResourcesTier < 1) {
                r.skipped = true; r.reason = "tiled_resources_unsupported";
            } else if (!dx12PrereqHeapReady) {
                r.not_run = true; r.reason = "dx12_prereq_dxvm_heap_pending";
            } else {
                D3D12_RESOURCE_DESC resD = SimTex2D(128, 128, DXGI_FORMAT_R8G8B8A8_UNORM);
                resD.Layout = D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE;
                ID3D12Resource* resTex = nullptr;
                HRESULT hrRes = dev->CreateReservedResource(&resD, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                            __uuidof(ID3D12Resource), (void**)&resTex);
                if (FAILED(hrRes) || !resTex) {
                    r.skipped = true; r.reason = "reserved_resource_unsupported";
                } else {
                    UINT numTiles = 1;
                    D3D12_PACKED_MIP_INFO mipInfo{};
                    D3D12_TILE_SHAPE tileShape{};
                    UINT numSub = 1;
                    D3D12_SUBRESOURCE_TILING subTiling{};
                    dev->GetResourceTiling(resTex, &numTiles, &mipInfo, &tileShape, &numSub, 0, &subTiling);
                    numTiles = std::max<UINT>(1u, numTiles);

                    D3D12_HEAP_DESC heapD{};
                    heapD.SizeInBytes = (UINT64)numTiles * 65536ull;
                    heapD.Properties = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                    heapD.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
                    heapD.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
                    ID3D12Heap* tileHeap = nullptr;
                    HRESULT hrHeap = dev->CreateHeap(&heapD, __uuidof(ID3D12Heap), (void**)&tileHeap);
                    if (FAILED(hrHeap) || !tileHeap) {
                        r.skipped = true; r.reason = "tile_heap_alloc_unsupported";
                    } else {
                        D3D12_TILED_RESOURCE_COORDINATE coord{ 0, 0, 0, 0 };
                        D3D12_TILE_REGION_SIZE region{ numTiles, FALSE, 0, 0, 0 };
                        D3D12_TILE_RANGE_FLAGS rangeFlag = static_cast<D3D12_TILE_RANGE_FLAGS>(0);
                        UINT heapOffset = 0;
                        UINT rangeCount = numTiles;
                        ctx.directQ->UpdateTileMappings(resTex, 1, &coord, &region, tileHeap, 1,
                                                        &rangeFlag, &heapOffset, &rangeCount, D3D12_TILE_MAPPING_FLAG_NONE);

                        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{}; UINT64 copySz = 0;
                        dev->GetCopyableFootprints(&resD, 0, 1, 0, &fp, nullptr, nullptr, &copySz);
                        std::vector<uint8_t> srcBytes(std::max<size_t>((size_t)copySz, 256), 0);
                        srcBytes[fp.Offset + 0] = 0x4Au; srcBytes[fp.Offset + 1] = 0x7Bu;
                        srcBytes[fp.Offset + 2] = 0xC1u; srcBytes[fp.Offset + 3] = 0xFFu;
                        ID3D12Resource* up = ctx.CreateUploadBuffer(srcBytes.data(), std::max<UINT64>(copySz, 256));
                        ID3D12Resource* rb = ctx.CreateReadbackBuffer(std::max<UINT64>(copySz, 256));

                        if (!up || !rb) {
                            r.reason = "tiled_buf_alloc_failed"; r.max_delta = 1.0f;
                        } else {
                            ctx.BeginDirect();
                            SimBarrier(ctx.directCl, resTex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                            D3D12_TEXTURE_COPY_LOCATION dU{ resTex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                            D3D12_TEXTURE_COPY_LOCATION sU{}; sU.pResource = up; sU.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; sU.PlacedFootprint = fp;
                            ctx.directCl->CopyTextureRegion(&dU, 0, 0, 0, &sU, nullptr);
                            SimBarrier(ctx.directCl, resTex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
                            D3D12_TEXTURE_COPY_LOCATION dR{}; dR.pResource = rb; dR.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dR.PlacedFootprint = fp;
                            D3D12_TEXTURE_COPY_LOCATION sR{ resTex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                            ctx.directCl->CopyTextureRegion(&dR, 0, 0, 0, &sR, nullptr);
                            SimWaitResult wr = ctx.FlushDirect("phase9_tiled");
                            if (!wr.ok) { r.reason = wr.errReason; r.max_delta = 1.0f; }
                            else {
                                uint8_t px[4]{}; void* p = nullptr;
                                if (SUCCEEDED(rb->Map(0, nullptr, &p)) && p) {
                                    std::memcpy(px, static_cast<uint8_t*>(p) + fp.Offset, 4);
                                    rb->Unmap(0, nullptr);
                                }
                                char nb[64];
                                std::snprintf(nb, sizeof(nb), "tiles=%u,px=0x%02X/%02X/%02X/%02X",
                                              (unsigned)numTiles, px[0], px[1], px[2], px[3]);
                                r.note = nb;
                                if (px[0] != 0x4Au || px[1] != 0x7Bu || px[2] != 0xC1u) {
                                    r.reason = "tiled_readback_mismatch"; r.max_delta = 1.0f;
                                } else {
                                    r.raw_min = 1.0f; r.raw_max = 1.0f;
                                }
                            }
                        }
                        if (rb) rb->Release(); if (up) up->Release();
                        tileHeap->Release();
                    }
                    resTex->Release();
                }
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }

        // 9e: PSO Compile Burst (Time-Boxed Cold vs Warm via PipelineLibrary + Explicit GPU Readback Sync)
        // Opt-in (Advanced DX12 option, default off): cold compiles of
        // 24 pipelines legitimately block the worker for tens of
        // seconds on PanVK in-process; the case is timing/coverage,
        // not a correctness gate for other DX12 paths.
        if (!opt.dx12_pso_burst) {
            ResultRow r = makeSimRow("sim_phase9_pso_cache_burst", "D3D12_PSO_CACHE", "ColdWarm+PipeLib", 64, 64, "vkd3d");
            r.skipped = true;
            r.reason = "pso_burst_opt_in_disabled";
            recordRow(r, false);
        } else {
        {
            ResultRow r = makeSimRow("sim_phase9_pso_cache_burst", "D3D12_PSO_CACHE", "ColdWarm+PipeLib", 64, 64, "vkd3d");
            double t0 = SimNowMs();
                // The PipelineLibrary segment is opt-in (Advanced DX12
                // option, default off): vkd3d-proton's implementation
                // crashes the process on the Wine + Mali/PanVK stack
                // (reproduced via DXVM and PanVK alike). The case still
                // passes without it via the direct-create fallback.
                const bool noPipelib9e = !opt.dx12_pipelib;
                auto crumb9e = [&](const char* s_) {
                    if (emitComment) emitComment(std::string("# phase9e ") + s_);
                };
                crumb9e("begin");
            if (!compileFn) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else if (!dx12PrereqHeapReady) {
                r.not_run = true; r.reason = "dx12_prereq_dxvm_heap_pending";
            } else {
                const int kMaxPsos = 24;
                const double kBudgetMs = (opt.dx12_heavy || opt.heavy) ? 12000.0 : 2500.0;
                static const char* kBurstVsHlsl = R"(
struct VSOut { float4 pos : SV_POSITION; };
VSOut VSMain(uint vid : SV_VertexID) {
    float2 pos[3] = { float2(-1,-1), float2(-1,3), float2(3,-1) };
    VSOut o; o.pos = float4(pos[vid], 0.0f, 1.0f); return o;
}
)";
                ID3DBlob* vs = nullptr;
                compileFn(kBurstVsHlsl, std::strlen(kBurstVsHlsl), nullptr, nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs, nullptr);
                std::vector<ID3DBlob*> psBlobs(kMaxPsos, nullptr);
                for (int i = 0; i < kMaxPsos; i++) {
                    if (progress) {
                        char hb[32];
                        std::snprintf(hb, sizeof(hb), "pso_compile_%d", i);
                        progress->Heartbeat(hb);
                    }
                    char psSrc[256];
                    float cr = 0.1f + 0.03f * (float)i;
                    float cg = 0.8f - 0.02f * (float)i;
                    std::snprintf(psSrc, sizeof(psSrc),
                        "float4 PSMain() : SV_TARGET { float x = %.4ff; float y = %.4ff; return float4(x, y, 0.5f, 1.0f); }\n",
                        cr, cg);
                    compileFn(psSrc, std::strlen(psSrc), nullptr, nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &psBlobs[i], nullptr);
                }

                crumb9e("compile_done");
                D3D12_ROOT_SIGNATURE_DESC rsd{ 0, nullptr, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
                ID3DBlob* rsB = nullptr; ID3D12RootSignature* rs = nullptr;
                if (SUCCEEDED(serializeRsFn(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, nullptr)) && rsB) {
                    dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rs);
                    rsB->Release();
                }
                D3D12_HEAP_PROPERTIES defH = SimHeap(D3D12_HEAP_TYPE_DEFAULT);
                D3D12_RESOURCE_DESC rtD = SimTex2D(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                D3D12_DESCRIPTOR_HEAP_DESC hdRtv{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ID3D12DescriptorHeap* hRtv = nullptr; ID3D12Resource* rt = nullptr;
                dev->CreateDescriptorHeap(&hdRtv, __uuidof(ID3D12DescriptorHeap), (void**)&hRtv);
                dev->CreateCommittedResource(&defH, D3D12_HEAP_FLAG_NONE, &rtD, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), (void**)&rt);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fpRt{}; UINT64 rbSz = 0;
                if (rt) dev->GetCopyableFootprints(&rtD, 0, 1, 0, &fpRt, nullptr, nullptr, &rbSz);
                ID3D12Resource* rbRt = rt ? ctx.CreateReadbackBuffer(std::max<UINT64>(rbSz, 256)) : nullptr;

                crumb9e("setup_done");
                BcnID3D12Device1* dev1 = nullptr;
                BcnID3D12PipelineLibrary* pipeLib = nullptr;
                if (SUCCEEDED(dev->QueryInterface(kIidID3D12Device1, (void**)&dev1)) && dev1) {
                    if (!noPipelib9e)
                        dev1->CreatePipelineLibrary(nullptr, 0, kIidID3D12PipelineLibrary, (void**)&pipeLib);
                    crumb9e(noPipelib9e ? "pipelib_skipped" : "pipelib_created");
                }

                if (!vs || !rs || !hRtv || !rt || !rbRt) {
                    r.reason = "pso_burst_setup_failed"; r.max_delta = 1.0f;
                } else {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = hRtv->GetCPUDescriptorHandleForHeapStart();
                    dev->CreateRenderTargetView(rt, nullptr, rtvH);

                    int builtCount = 0;
                    ID3D12PipelineState* lastColdPso = nullptr;
                    double coldStart = SimNowMs();
                    for (int i = 0; i < kMaxPsos; i++) {
                        if (builtCount > 0 && (SimNowMs() - coldStart) >= kBudgetMs) break;
                        if (progress) {
                            char hb[32];
                            std::snprintf(hb, sizeof(hb), "pso_cold_%d", i);
                            progress->Heartbeat(hb);
                        }

                        if (!psBlobs[i]) continue;
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                        pd.pRootSignature = rs;
                        pd.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
                        pd.PS = { psBlobs[i]->GetBufferPointer(), psBlobs[i]->GetBufferSize() };
                        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                        pd.SampleMask = UINT_MAX;
                        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                        pd.NumRenderTargets = 1; pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; pd.SampleDesc.Count = 1;
                        ID3D12PipelineState* pso = nullptr;
                        if (SUCCEEDED(dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso)) && pso) {
                            if (pipeLib) {
                                char aname[32];
                                wchar_t wname[32];
                                std::snprintf(aname, sizeof(aname), "pso_%d", i);
                                for (size_t k = 0; k < sizeof(aname); k++) {
                                    wname[k] = static_cast<wchar_t>(static_cast<unsigned char>(aname[k]));
                                    if (aname[k] == '\0') break;
                                }
                                pipeLib->StorePipeline(wname, pso);
                            }
                            if (lastColdPso) lastColdPso->Release();
                            lastColdPso = pso;
                            builtCount++;
                        }
                    }
                    bool coldSyncOk = false;
                    if (lastColdPso) {
                        ctx.BeginDirect();
                        D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                        ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                        ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                        ctx.directCl->SetGraphicsRootSignature(rs);
                        ctx.directCl->SetPipelineState(lastColdPso);
                        ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        ctx.directCl->DrawInstanced(3, 1, 0, 0);
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                        D3D12_TEXTURE_COPY_LOCATION dR{}; dR.pResource = rbRt; dR.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dR.PlacedFootprint = fpRt;
                        D3D12_TEXTURE_COPY_LOCATION sR{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                        ctx.directCl->CopyTextureRegion(&dR, 0, 0, 0, &sR, nullptr);
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                        if (ctx.FlushDirect("phase9_pso_cold").ok) {
                            void* p = nullptr;
                            if (SUCCEEDED(rbRt->Map(0, nullptr, &p)) && p) {
                                rbRt->Unmap(0, nullptr);
                                coldSyncOk = true;
                            }
                        }
                        lastColdPso->Release();
                    }
                    int coldMs = (int)(SimNowMs() - coldStart);

                crumb9e("cold_done");
                    // Warm pass: serialize/reload PipelineLibrary if supported, else recreate from blobs
                    BcnID3D12PipelineLibrary* warmLib = nullptr;
                    std::vector<uint8_t> serBlob;
                    if (pipeLib && dev1) {
                        SIZE_T sz = pipeLib->GetSerializedSize();
                        if (sz > 0) {
                            serBlob.resize(sz);
                            if (SUCCEEDED(pipeLib->Serialize(serBlob.data(), sz))) {
                                dev1->CreatePipelineLibrary(serBlob.data(), serBlob.size(), kIidID3D12PipelineLibrary, (void**)&warmLib);
                            }
                        }
                    }

                crumb9e("serialize_done");
                    double warmStart = SimNowMs();
                    ID3D12PipelineState* lastWarmPso = nullptr;
                    int warmLoaded = 0;
                    for (int i = 0; i < builtCount; i++) {
                        if (progress) {
                            char hb[32];
                            std::snprintf(hb, sizeof(hb), "pso_warm_%d", i);
                            progress->Heartbeat(hb);
                        }
                        if (!psBlobs[i]) continue;
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                        pd.pRootSignature = rs;
                        pd.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
                        pd.PS = { psBlobs[i]->GetBufferPointer(), psBlobs[i]->GetBufferSize() };
                        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                        pd.SampleMask = UINT_MAX;
                        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                        pd.NumRenderTargets = 1; pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; pd.SampleDesc.Count = 1;
                        ID3D12PipelineState* pso = nullptr;
                        if (warmLib) {
                            char aname[32];
                            wchar_t wname[32];
                            std::snprintf(aname, sizeof(aname), "pso_%d", i);
                            for (size_t k = 0; k < sizeof(aname); k++) {
                                wname[k] = static_cast<wchar_t>(static_cast<unsigned char>(aname[k]));
                                if (aname[k] == '\0') break;
                            }
                            warmLib->LoadGraphicsPipeline(wname, &pd, __uuidof(ID3D12PipelineState), (void**)&pso);
                        }
                        if (!pso) {
                            dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)&pso);
                        }
                        if (pso) {
                            if (lastWarmPso) lastWarmPso->Release();
                            lastWarmPso = pso;
                            warmLoaded++;
                        }
                    }
                crumb9e("warm_loop_done");
                    bool warmSyncOk = false;
                    uint8_t warmPx[4]{};
                    if (lastWarmPso) {
                        ctx.BeginDirect();
                        D3D12_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 }; D3D12_RECT sc{ 0, 0, 64, 64 };
                        ctx.directCl->RSSetViewports(1, &vp); ctx.directCl->RSSetScissorRects(1, &sc);
                        ctx.directCl->OMSetRenderTargets(1, &rtvH, FALSE, nullptr);
                        ctx.directCl->SetGraphicsRootSignature(rs);
                        ctx.directCl->SetPipelineState(lastWarmPso);
                        ctx.directCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        ctx.directCl->DrawInstanced(3, 1, 0, 0);
                        SimBarrier(ctx.directCl, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                        D3D12_TEXTURE_COPY_LOCATION dR{}; dR.pResource = rbRt; dR.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dR.PlacedFootprint = fpRt;
                        D3D12_TEXTURE_COPY_LOCATION sR{ rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                        ctx.directCl->CopyTextureRegion(&dR, 0, 0, 0, &sR, nullptr);
                        if (ctx.FlushDirect("phase9_pso_warm").ok) {
                            void* p = nullptr;
                            if (SUCCEEDED(rbRt->Map(0, nullptr, &p)) && p) {
                                std::memcpy(warmPx, static_cast<uint8_t*>(p) + fpRt.Offset, 4);
                                rbRt->Unmap(0, nullptr);
                                warmSyncOk = true;
                            }
                        }
                        lastWarmPso->Release();
                    }
                    int warmMs = (int)(SimNowMs() - warmStart);
                    if (warmLib) warmLib->Release();

                    char nb[128];
                    std::snprintf(nb, sizeof(nb), "cold_ms=%d,warm_ms=%d,psos=%d/%d,lib=%s",
                                  coldMs, warmMs, warmLoaded, builtCount, serBlob.empty() ? "none" : "serialized");
                    r.note = nb;
                    if (builtCount == 0 || !coldSyncOk || !warmSyncOk || warmPx[3] == 0) {
                        r.reason = "pso_burst_exec_failed"; r.max_delta = 1.0f;
                    } else {
                        r.raw_min = 1.0f; r.raw_max = 1.0f;
                    }
                }
                if (pipeLib) pipeLib->Release();
                if (dev1) dev1->Release();
                if (rbRt) rbRt->Release(); if (rt) rt->Release(); if (hRtv) hRtv->Release();
                if (rs) rs->Release();
                for (auto* b : psBlobs) if (b) b->Release();
                if (vs) vs->Release();
                crumb9e("cleanup_done");
            }
            r.ms = (int)(SimNowMs() - t0);
            recordRow(r, false);
        }
        }
    }

    (void)SimFlString;
    return totalUploads;
}

#endif // _WIN32

} // namespace bcn
