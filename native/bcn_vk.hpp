// bcn_vk.hpp — Pure Vulkan Capability Probe, Readback Verification & Child-Window 3D Benchmark
// Header-free of <windows.h>, <vulkan/vulkan.h>, and <X11/Xlib.h> for portable Windows & Linux builds.
#pragma once

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_diag.hpp"
#include "bcn_options.hpp"
#include "bcn_scene.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace bcn {

void ProbeCapabilitiesVk(ApiCapabilities* out);

struct VkBenchContext {
    void* impl = nullptr;

    bool Init(void* renderHwnd, int w, int h, BenchScene scene, TexPreset preset, int resolution,
              int presentInterval, uint32_t texSeed,
              const ApiCapabilities& caps, std::string* errOut = nullptr,
              ShaderDiagLog* diagOut = nullptr);
    bool InitX11(void* xDisplay, unsigned long xWindow, int w, int h, BenchScene scene, TexPreset preset, int resolution,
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
