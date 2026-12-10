// bcn_dxvk_env.hpp — DXVK environment configuration & log-path setup (Decision 4 & 6)
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "bcn_options.hpp"
#include "bcn_unified_report.hpp"

#include <cstdio>
#include <string>

namespace bcn {

inline std::string DxvkLogFilenameForApi(GraphicsApi api) {
    switch (api) {
        case API_DX9:  return "BCnBench_DXVK_dx9.log";
        case API_DX12: return "BCnBench_VKD3D_dx12.log";
        case API_DX11:
        default:       return "BCnBench_DXVK_dx11.log";
    }
}

// Configure DXVK_LOG_PATH / DXVK_LOG_LEVEL (always during verify) and
// DXVK_CONFIG prefer-enable options (ONLY when opt.heavy / opt.dx12_heavy is set).
// Must be invoked BEFORE creating the first Direct3D device.
inline std::string PrepareDxvkVerifyEnvironment(const Options& opt, GraphicsApi api) {
    const char* staleLogs[] = {
        "BCnBench_DXVK_dx9.log", "BCnBench_DXVK_dx11.log", "BCnBench_VKD3D_dx12.log",
        "BCnBench_x64_d3d9.log", "BCnBench_x32_d3d9.log",
        "BCnBench_x64_d3d11.log", "BCnBench_x32_d3d11.log",
        "BCnBench_x64_d3d12.log", "BCnBench_x32_d3d12.log",
        "d3d9.log", "d3d11.log", "vkd3d-proton.log"
    };
    for (const char* p : staleLogs) DeleteFileA(p);

    std::string logFile = DxvkLogFilenameForApi(api);

    // DXVK accepts a directory ("." writes <exe>_d3d9.log / <exe>_d3d11.log);
    // vkd3d-proton accepts VKD3D_LOG_FILE + VKD3D_DEBUG=info.
    SetEnvironmentVariableA("DXVK_LOG_LEVEL", "info");
    SetEnvironmentVariableA("DXVK_LOG_PATH", ".");
    if (api == API_DX12) {
        SetEnvironmentVariableA("VKD3D_DEBUG", "info");
        SetEnvironmentVariableA("VKD3D_LOG_FILE", logFile.c_str());
    }

    if (opt.heavy || opt.dx12_heavy) {
        const char* cfg =
            "dxvk.enableGraphicsPipelineLibrary=True;"
            "dxvk.enableDescriptorBuffer=True;"
            "dxvk.enableMemoryDefrag=True;"
            "dxvk.trackPipelineLifetime=True;"
            "dxvk.useRawSsbo=True;"
            "dxvk.tilerMode=True";
        SetEnvironmentVariableA("DXVK_CONFIG", cfg);
        SetEnvironmentVariableA("VKD3D_CONFIG", "pipeline_library_app_cache");
    }
    return logFile;
}

// Reads candidate DXVK/VKD3D log files in CWD and returns parsed engage diagnostics.
inline DxvkEngageInfo CollectDxvkEngageInfo(GraphicsApi api) {
    const char* candidatesDx9[] = {
        "BCnBench_x64_d3d9.log",
        "BCnBench_x32_d3d9.log",
        "BCnBench_DXVK_dx9.log",
        "d3d9.log"
    };
    const char* candidatesDx11[] = {
        "BCnBench_x64_d3d11.log",
        "BCnBench_x32_d3d11.log",
        "BCnBench_DXVK_dx11.log",
        "d3d11.log"
    };
    const char* candidatesDx12[] = {
        "BCnBench_VKD3D_dx12.log",
        "BCnBench_x64_d3d12.log",
        "BCnBench_x32_d3d12.log",
        "vkd3d-proton.log"
    };

    const char* const* list = candidatesDx11;
    size_t count = sizeof(candidatesDx11) / sizeof(candidatesDx11[0]);
    if (api == API_DX9) {
        list = candidatesDx9;
        count = sizeof(candidatesDx9) / sizeof(candidatesDx9[0]);
    } else if (api == API_DX12) {
        list = candidatesDx12;
        count = sizeof(candidatesDx12) / sizeof(candidatesDx12[0]);
    }

    for (size_t i = 0; i < count; i++) {
        DxvkEngageInfo info = ParseDxvkEngageLogFile(list[i]);
        if (info.logFound) return info;
    }

    // Also inspect DXVK_LOG_PATH if caller pointed it to a custom file
    char envPath[512] = {};
    if (GetEnvironmentVariableA("DXVK_LOG_PATH", envPath, sizeof(envPath)) > 0 && envPath[0] != '\0') {
        DxvkEngageInfo info = ParseDxvkEngageLogFile(envPath);
        if (info.logFound) return info;
    }

    return ParseDxvkEngageLogText("", false);
}

} // namespace bcn
