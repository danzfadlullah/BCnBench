// bcn_dxvk_d3d9.hpp — Direct3D 9 / D3D9Ex DXVK Feature Probe & Phase D9-0..D9-6 Simulation Suite
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>

#include "bcn_diag.hpp"
#include "bcn_options.hpp"
#include "bcn_result.hpp"
#include "bcn_unified_report.hpp"
#include "bcn_verify_progress.hpp"

#include <string>

namespace bcn {

struct Dx9DxvkProbe {
    bool probed = false;
    bool hasDirect3D9Ex = false;
    bool hasSm3 = false;
    UINT vsMajor = 0;
    UINT vsMinor = 0;
    UINT psMajor = 0;
    UINT psMinor = 0;
    UINT numSimultaneousRTs = 1;
    UINT maxStreams = 1;
    UINT stencilCaps = 0;
    bool hasRtRgba8 = false;
    bool hasRtF32 = false;
    bool hasDsD24S8 = false;
    // Per-format, per-usage FourCC capability probes (Decision 1)
    bool hasIntzDepthTex = false;  // MAKEFOURCC('I','N','T','Z'), D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE
    bool hasDf16DepthTex = false;  // MAKEFOURCC('D','F','1','6'), D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE
    bool hasDf24DepthTex = false;  // MAKEFOURCC('D','F','2','4'), D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE
    bool hasRawzDepthTex = false;  // MAKEFOURCC('R','A','W','Z'), D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE
    bool hasNullRtSurf = false;    // MAKEFOURCC('N','U','L','L'), D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE
    bool hasReszRtSurf = false;    // MAKEFOURCC('R','E','S','Z'), D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE
    bool hasAtocFormat = false;    // MAKEFOURCC('A','T','O','C'), 0, D3DRTYPE_SURFACE
};

void ProbeDx9DxvkCapabilities(IDirect3D9* d3d, D3DFORMAT adapterFmt, Dx9DxvkProbe* out);
std::string FormatDx9DxvkCapsSection(const Dx9DxvkProbe& p);

// Executes D9-0..D9-6 DXVK simulation phases in safe order (D9-0..D9-3, D9-5, D9-6, D9-4 last),
// streaming each ResultRow immediately via recordRow. Returns upload count.
int RunDx9DxvkSimulationPhases(IDirect3D9* d3d,
                               IDirect3DDevice9* dev,
                               D3DFORMAT adapterFmt,
                               const Options& opt,
                               const Dx9DxvkProbe& probe,
                               const SimPhaseRecordFn& recordRow,
                               bool runPhases1To5,
                               ShaderDiagLog* diagOut = nullptr,
                               VerifyProgressTracker* progress = nullptr);

} // namespace bcn
