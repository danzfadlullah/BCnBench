// bcn_dxvk_env.hpp — DXVK environment configuration & log-path setup (Decision 4 & 6)
#pragma once

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cstdlib>
#endif

#include "bcn_options.hpp"
#include "bcn_unified_report.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace bcn {

inline std::string DxvkLogFilenameForApi(GraphicsApi api) {
    switch (api) {
        case API_DX9:  return "BCnBench_DXVK_dx9.log";
        case API_DX12: return "BCnBench_VKD3D_dx12.log";
        case API_DX11:
        default:       return "BCnBench_DXVK_dx11.log";
    }
}

#if defined(_WIN32)
inline std::string CurrentExeLogPrefix() {
    char modPath[MAX_PATH] = {};
    DWORD len = GetModuleFileNameA(nullptr, modPath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return "";
    std::string s(modPath, len);
    size_t slash = s.find_last_of("\\/");
    std::string base = (slash == std::string::npos) ? s : s.substr(slash + 1);
    size_t dot = base.find_last_of('.');
    if (dot != std::string::npos) base = base.substr(0, dot);
    return base;
}

inline void PrepareCleanCacheEnvironment(const Options& opt) {
    if (!opt.clean_cache) return;
    SetEnvironmentVariableA("MESA_SHADER_CACHE_DISABLE", "true");
    SetEnvironmentVariableA("DXVK_STATE_CACHE_PATH", ".\\BCnBench_CleanStateCache");
    SetEnvironmentVariableA("VKD3D_SHADER_CACHE_PATH", ".\\BCnBench_CleanShaderCache");
}

inline std::string PrepareDxvkVerifyEnvironment(const Options& opt, GraphicsApi api) {
    const char* staleLogs[] = {
        "BCnBench_DXVK_dx9.log", "BCnBench_DXVK_dx11.log", "BCnBench_VKD3D_dx12.log",
        "BCnBench_x64_dxgi.log", "BCnBench_x32_dxgi.log", "dxgi.log",
        "BCnBench_x64_d3d9.log", "BCnBench_x32_d3d9.log",
        "BCnBench_x64_d3d11.log", "BCnBench_x32_d3d11.log",
        "BCnBench_x64_d3d12.log", "BCnBench_x32_d3d12.log",
        "d3d9.log", "d3d11.log", "vkd3d-proton.log"
    };
    for (const char* p : staleLogs) DeleteFileA(p);
    std::string exePfx = CurrentExeLogPrefix();
    if (!exePfx.empty()) {
        DeleteFileA((exePfx + "_dxgi.log").c_str());
        DeleteFileA((exePfx + "_d3d9.log").c_str());
        DeleteFileA((exePfx + "_d3d11.log").c_str());
        DeleteFileA((exePfx + "_d3d12.log").c_str());
    }

    std::string logFile = DxvkLogFilenameForApi(api);
    SetEnvironmentVariableA("DXVK_LOG_LEVEL", "info");
    SetEnvironmentVariableA("DXVK_LOG_PATH", ".");

    PrepareCleanCacheEnvironment(opt);
    if (api == API_DX12) {
        SetEnvironmentVariableA("VKD3D_DEBUG", "info");
        SetEnvironmentVariableA("VKD3D_LOG_FILE", logFile.c_str());
    }

    if (opt.full) {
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

inline DxvkEngageInfo CollectDxvkEngageInfo(GraphicsApi api) {
    std::vector<std::string> candidates;
    std::string exePfx = CurrentExeLogPrefix();

    if (api == API_DX9) {
        if (!exePfx.empty()) candidates.push_back(exePfx + "_d3d9.log");
        candidates.push_back("BCnBench_x64_d3d9.log");
        candidates.push_back("BCnBench_x32_d3d9.log");
        candidates.push_back("BCnBench_DXVK_dx9.log");
        candidates.push_back("d3d9.log");
    } else if (api == API_DX12) {
        candidates.push_back("BCnBench_VKD3D_dx12.log");
        if (!exePfx.empty()) candidates.push_back(exePfx + "_d3d12.log");
        candidates.push_back("BCnBench_x64_d3d12.log");
        candidates.push_back("BCnBench_x32_d3d12.log");
        candidates.push_back("vkd3d-proton.log");
    } else {
        if (!exePfx.empty()) candidates.push_back(exePfx + "_dxgi.log");
        candidates.push_back("dxgi.log");
        candidates.push_back("BCnBench_x64_dxgi.log");
        candidates.push_back("BCnBench_x32_dxgi.log");
        if (!exePfx.empty()) candidates.push_back(exePfx + "_d3d11.log");
        candidates.push_back("BCnBench_x64_d3d11.log");
        candidates.push_back("BCnBench_x32_d3d11.log");
        candidates.push_back("BCnBench_DXVK_dx11.log");
        candidates.push_back("d3d11.log");
    }

    char envPath[512] = {};
    if (GetEnvironmentVariableA("DXVK_LOG_PATH", envPath, sizeof(envPath)) > 0 && envPath[0] != '\0') {
        DWORD attrs = GetFileAttributesA(envPath);
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            std::string dir(envPath);
            if (!dir.empty() && dir.back() != '\\' && dir.back() != '/') dir.push_back('\\');
            if (api == API_DX9) {
                if (!exePfx.empty()) candidates.push_back(dir + exePfx + "_d3d9.log");
                candidates.push_back(dir + "d3d9.log");
            } else if (api == API_DX12) {
                if (!exePfx.empty()) candidates.push_back(dir + exePfx + "_d3d12.log");
                candidates.push_back(dir + "vkd3d-proton.log");
            } else {
                if (!exePfx.empty()) candidates.push_back(dir + exePfx + "_dxgi.log");
                candidates.push_back(dir + "dxgi.log");
                if (!exePfx.empty()) candidates.push_back(dir + exePfx + "_d3d11.log");
                candidates.push_back(dir + "d3d11.log");
            }
        } else {
            candidates.push_back(envPath);
        }
    }

    return CollectDxvkEngageInfoFromPaths(candidates);
}
#else
inline void PrepareCleanCacheEnvironment(const Options& opt) {
    if (!opt.clean_cache) return;
    setenv("MESA_SHADER_CACHE_DISABLE", "true", 1);
}

inline DxvkEngageInfo CollectDxvkEngageInfo(GraphicsApi /*api*/) {
    return DxvkEngageInfo{};
}
#endif

} // namespace bcn
