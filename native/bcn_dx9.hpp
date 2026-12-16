// bcn_dx9.hpp — Direct3D 9 NFS: Most Wanted (2005) [EAGL / Speed] Real-Game Suite & Viewport
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_diag.hpp"
#include "bcn_options.hpp"

#include <cstdint>
#include <string>

namespace bcn {

void ProbeCapabilitiesDx9(ApiCapabilities* out);

struct Dx9GameContext {
    void* impl = nullptr;

    bool Init(HWND renderHwnd, int w, int h, uint32_t texSeed,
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
