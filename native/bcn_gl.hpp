// bcn_gl.hpp — OpenGL DOOM (2016) id Tech 6 AZDO Probe, Game Suite & Live Viewport
// Header-free of <windows.h>, <GL/gl.h>, and <X11/Xlib.h> for portable Windows & Linux builds.
#pragma once

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_diag.hpp"
#include "bcn_options.hpp"

#include <cstdint>
#include <string>

namespace bcn {

void ProbeCapabilitiesGl(ApiCapabilities* out);

struct GlGameContext {
    void* impl = nullptr;

    bool Init(void* renderHwnd, int w, int h, uint32_t texSeed,
              const ApiCapabilities& caps, std::string* errOut = nullptr,
              ShaderDiagLog* diagOut = nullptr);
    bool InitX11(void* xDisplay, unsigned long xWindow, int w, int h, uint32_t texSeed,
                 const ApiCapabilities& caps, std::string* errOut = nullptr,
                 ShaderDiagLog* diagOut = nullptr);
    bool HasMode(TexMode mode) const;
    const char* ActivePipelineLabel() const;
    int DrawCallsPerFrame() const;
    int TriangleCount() const;
    void Resize(int w, int h);
    void RenderFrame(float dt, float sceneTimeSec, TexMode activeMode);
    void Shutdown();
};

} // namespace bcn
