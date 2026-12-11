// bcn_dxvk_d3d11.hpp — Direct3D 11 DXVK Feature Probe & Phase D11-0..D11-8 Simulation Suite
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>

#include "bcn_bench_verify.hpp"
#include "bcn_diag.hpp"
#include "bcn_options.hpp"
#include "bcn_result.hpp"
#include "bcn_unified_report.hpp"
#include "bcn_verify_progress.hpp"

#include <string>

namespace bcn {

struct Dx11DxvkProbe {
    bool probed = false;
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    // OPTIONS (feature enum 6)
    bool optionsQueried = false;
    bool cbOffsetting = false;
    bool uavOnlyForcedSampleCount = false;
    bool discardViewSupported = false;
    bool extendedDoubles = false;
    bool outputMergerLogicOp = false;
    // OPTIONS1 (feature enum 9)
    bool options1Queried = false;
    int tiledResourcesTier = 0;
    bool minMaxFiltering = false;
    // OPTIONS2 (feature enum 10)
    bool options2Queried = false;
    bool typedUavLoadAdditionalFormats = false;
    int conservativeRasterTier = 0;
    bool rovsSupported = false;
    // Pipeline capability gates (Decision 1)
    bool hasShaderModel5 = false;
    bool hasStreamOutput = false;
    bool hasTessellation = false;
    bool hasDualSourceBlend = false;
    bool hasPredication = false;
    bool hasDepthTypeless = false;
    bool hasMsaa4x = false;
};

void ProbeDx11DxvkCapabilities(ID3D11Device* dev, Dx11DxvkProbe* out);
std::string FormatDx11DxvkCapsSection(const Dx11DxvkProbe& p);
void ProbeDx11CapabilitiesFromDevice(ID3D11Device* dev, const char* appTitle, ApiCapabilities* out);
std::string FormatDx11CapsReportFromDevice(ID3D11Device* dev, const char* appTitle);

// Executes D11-0..D11-8 DXVK simulation phases, streaming each ResultRow
// immediately via recordRow (which flushes incrementally to disk).
int RunDx11DxvkSimulationPhases(ID3D11Device* dev,
                                ID3D11DeviceContext* ctx,
                                const Options& opt,
                                const Dx11DxvkProbe& probe,
                                const SimPhaseRecordFn& recordRow,
                                bool runPhases1To7,
                                ShaderDiagLog* diagOut = nullptr,
                                VerifyProgressTracker* progress = nullptr);

} // namespace bcn
