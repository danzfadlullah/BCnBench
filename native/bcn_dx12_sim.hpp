// bcn_dx12_sim.hpp — DX12 Phase 0-10 real-game workload simulation & vkd3d-proton capability probe
#pragma once

#include "bcn_options.hpp"
#include "bcn_result.hpp"
#include "bcn_verify_progress.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#endif

namespace bcn {

struct Dx12ProbeReport {
    bool d3d12DllLoaded = false;
    bool adapterFound = false;
    bool deviceCreated = false;
    bool fl12_0RequestedSucceeded = false;
    bool fl11_0FallbackSucceeded = false;
    uint32_t fl12_0Hresult = 0x80004005u; // E_FAIL default
    uint32_t negotiatedFeatureLevel = 0;  // e.g. 0xC000 (12.0), 0xC100 (12.1), 0xB000 (11.0)

    std::string adapterName = "Unknown";
    std::string driverVersion = "Unknown";
    uint32_t vendorId = 0;
    uint32_t deviceId = 0;
    uint64_t vramMB = 0;

    // D3D12_FEATURE_DATA_D3D12_OPTIONS (core)
    bool optionsQueried = false;
    int resourceBindingTier = 0;           // 1, 2, 3
    int conservativeRasterTier = 0;        // 0..3
    int tiledResourcesTier = 0;            // 0..4
    bool typedUavLoadAdditionalFormats = false;
    bool rovsSupported = false;
    bool standardSwizzle64KBSupported = false;

    // Root Signature & Descriptor Heap limits
    bool rootSigQueried = false;
    uint32_t maxRootSigVersion = 0;        // 1 (1.0), 2 (1.1), 3 (1.2)
    uint32_t maxRootSigDwords = 64;        // Standard D3D12 ABI limit = 64 dwords (256 bytes)
    bool options19Queried = false;
    uint32_t maxViewDescriptorHeapSize = 0;
    uint32_t maxSamplerDescriptorHeapSize = 0;
    uint32_t maxSamplerHeapWithStatic = 0;

    // Shader Model Table (6.0, 6.2, 6.5, 6.6, 6.7)
    bool smQueried = false;
    uint32_t highestShaderModel = 0;       // 0x60..0x67
    bool smSupported[5] = {};              // [0]=6.0, [1]=6.2, [2]=6.5, [3]=6.6, [4]=6.7

    // OPTIONS1 (Wave ops)
    bool options1Queried = false;
    bool waveOps = false;
    uint32_t waveLaneMin = 0;
    uint32_t waveLaneMax = 0;
    bool int64ShaderOps = false;

    // OPTIONS5 (Raytracing, RenderPasses)
    bool options5Queried = false;
    int renderPassesTier = 0;
    int raytracingTier = 0;                // 0=not supported, 10=1.0, 11=1.1

    // OPTIONS6 (VRS)
    bool options6Queried = false;
    int vrsTier = 0;                       // 0=none, 1=per-draw, 2=per-image+combiners
    bool vrsAdditionalRates = false;
    uint32_t vrsTileSize = 0;

    // OPTIONS7 (Mesh Shader, Sampler Feedback)
    bool options7Queried = false;
    int meshShaderTier = 0;                // 0=none, 10=tier1
    int samplerFeedbackTier = 0;           // 0=none, 90=0.9, 100=1.0

    // OPTIONS12 (Enhanced Barriers, Relaxed Format Casting)
    bool options12Queried = false;
    bool enhancedBarriersSupported = false;
    bool relaxedFormatCastingSupported = false;

    // Device Generated Commands / ExecuteIndirect CommandSignature probe
    // (vkd3d-proton 3.1 implements ExecuteIndirect via VK_EXT_device_generated_commands)
    bool dgcProbed = false;
    bool indirectDrawSigSupported = false;          // Basic DRAW command signature
    bool deviceGeneratedCommandsSupported = false;  // State-changing CONSTANT+DRAW signature (DGC)

    // Render Target & Typed UAV Load counts
    bool rtF32 = false;
    bool rtF16 = false;
    bool rtRgba8 = false;
    int typedUavLoadSupportedCount = 0;
    int typedUavLoadTotalChecked = 0;

    struct FormatRow {
        std::string name;
        uint32_t support1 = 0;
        uint32_t support2 = 0;
        bool tex2dSample = false;
    };
    std::vector<FormatRow> bcnFormats;

    uint32_t EffectiveCbvSrvUavHeapLimit() const {
        if (options19Queried && maxViewDescriptorHeapSize > 0) return maxViewDescriptorHeapSize;
        if (resourceBindingTier >= 2) return 1000000u;
        if (resourceBindingTier == 1) return 1000000u; // Tier 1 CBV/SRV/UAV heap ceiling = 1M, per-table caps apply
        return 0u;
    }

    uint32_t EffectiveSamplerHeapLimit() const {
        if (options19Queried && maxSamplerDescriptorHeapSize > 0) return maxSamplerDescriptorHeapSize;
        return deviceCreated ? 2048u : 0u;
    }
};

// Pure ASCII formatters & offline/device_unavailable emitters (host-testable on Linux)
std::string FeatureLevelLabel(uint32_t fl);
std::string ShaderModelLabel(uint32_t sm);
std::string SamplerFeedbackTierLabel(int tier);
std::string FormatDx12CapsReport(const Dx12ProbeReport& rep, const char* appTitle);

using SimRowCallback = std::function<void(const ResultRow& row, bool requiredIfSkipped)>;
using SimCommentCallback = std::function<void(const std::string& line)>;

// Emits full Phases 0-9 schema cleanly when device creation failed completely
// so RESULT files remain machine-parseable and end with exit=2.
void AppendDeviceUnavailableSimRows(const Options& opt,
                                    const Dx12ProbeReport& probe,
                                    const SimRowCallback& recordRow);

#ifdef _WIN32
using PFN_D3D12CreateDeviceFn = HRESULT (WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
using PFN_D3D12SerializeRootSignatureFn = HRESULT (WINAPI*)(
    const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);
using PFN_D3DCompileFn = HRESULT (WINAPI*)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

// Probes FL 12_0 first (falls back to FL 11_0 only for partial Caps reporting if 12_0 fails)
Dx12ProbeReport ProbeDx12CapabilitiesFull(PFN_D3D12CreateDeviceFn createDeviceFn,
                                          ID3D12Device** outDevice = nullptr,
                                          IDXGIFactory4** outFactory = nullptr);

// Runs selected Phases 0-10 (filtered by opt.sim and intersected with opt.formats).
// Returns total GPU uploads performed by simulation phases.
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
                            VerifyProgressTracker* progress = nullptr,
                            const SimCommentCallback& emitComment = nullptr);
#endif

} // namespace bcn
