// bcn_dx12.hpp — Direct3D 12 Capability Probe, Readback Verification & Child-HWND 3D Benchmark
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_diag.hpp"
#include "bcn_options.hpp"

#include <cstddef>
#include <string>

namespace bcn {

void ProbeCapabilitiesDx12(ApiCapabilities* out);

struct Dx12BenchContext {
    void* impl = nullptr;

    bool Init(HWND renderHwnd, int w, int h, TexPreset preset, int resolution,
              const ApiCapabilities& caps, std::string* errOut = nullptr,
              ShaderDiagLog* diagOut = nullptr);
    bool BuildTextures(TexPreset preset, int resolution, const ApiCapabilities& caps);
    bool HasMode(TexMode mode) const;
    size_t ModeVramBytes(TexMode mode) const;
    void Resize(int w, int h);
    void RenderFrame(float dt, float angle, TexMode activeMode);
    void Shutdown();
};

} // namespace bcn
