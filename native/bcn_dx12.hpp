// bcn_dx12.hpp — Direct3D 12 Capability Probe, Readback Verification & Child-HWND 3D Benchmark
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_diag.hpp"
#include "bcn_options.hpp"
#include "bcn_scene.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace bcn {

void ProbeCapabilitiesDx12(ApiCapabilities* out);

struct Dx12BenchContext {
    void* impl = nullptr;

    bool Init(HWND renderHwnd, int w, int h, BenchScene scene, TexPreset preset, int resolution,
              int presentInterval, uint32_t texSeed,
              const ApiCapabilities& caps, std::string* errOut = nullptr,
              ShaderDiagLog* diagOut = nullptr);
    bool BuildTextures(TexPreset preset, int resolution, uint32_t texSeed, const ApiCapabilities& caps);
    bool HasMode(TexMode mode) const;
    size_t ModeVramBytes(TexMode mode) const;
    size_t ModeDiffVramBytes(TexMode mode) const;
    size_t ModeNormVramBytes(TexMode mode) const;
    const char* ActiveShaderModel() const;
    int DrawCallsPerFrame() const;
    int TriangleCount() const;
    void Resize(int w, int h);
    void RenderFrame(float dt, float angle, float sceneTimeSec, TexMode activeMode);
    bool CaptureCameraChecksum(float cameraTimeSec, TexMode activeMode,
                               std::string* outToken, const char* optionalPngPath = nullptr);
    void Shutdown();
};

} // namespace bcn
