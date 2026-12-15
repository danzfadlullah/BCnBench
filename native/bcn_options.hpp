// bcn_options.hpp — Pure CLI option & graphics API parsing for BCn Bench
#pragma once

#include <cctype>
#include <cstring>
#include <string>

namespace bcn {

enum GraphicsApi {
    API_DX9  = 0,
    API_DX11 = 1,
    API_DX12 = 2,
    API_GL   = 3,
    API_VK   = 4,
    API_COUNT = 5
};

inline const char* ApiTag(GraphicsApi api) {
    switch (api) {
        case API_DX9:  return "DX9";
        case API_DX11: return "DX11";
        case API_DX12: return "DX12";
        case API_GL:   return "GL";
        case API_VK:   return "VK";
        default:       return "DX11";
    }
}

inline const char* ApiDisplayName(GraphicsApi api) {
    switch (api) {
        case API_DX9:  return "Direct3D 9";
        case API_DX11: return "Direct3D 11";
        case API_DX12: return "Direct3D 12";
        case API_GL:   return "OpenGL";
        case API_VK:   return "Vulkan";
        default:       return "Direct3D 11";
    }
}

enum BenchScene {
    SCENE_CUBE      = 0,
    SCENE_COURTYARD = 1,
    SCENE_COUNT     = 2
};

inline const char* SceneTag(BenchScene s) {
    switch (s) {
        case SCENE_COURTYARD: return "courtyard";
        case SCENE_CUBE:
        default:              return "cube";
    }
}

inline const char* SceneDisplayName(BenchScene s) {
    switch (s) {
        case SCENE_COURTYARD: return "Temple Courtyard (Game Scene)";
        case SCENE_CUBE:
        default:              return "Classic Cube (PBR Test)";
    }
}

enum RenderTargetPref {
    RT_AUTO = 0,
    RT_F32  = 1,
    RT_F16  = 2,
    RT_B8   = 3
};

inline const char* RtPrefName(RenderTargetPref p) {
    switch (p) {
        case RT_F32:  return "f32";
        case RT_F16:  return "f16";
        case RT_B8:   return "b8";
        case RT_AUTO:
        default:      return "auto";
    }
}

struct Options {
    GraphicsApi api = API_DX11;
    BenchScene scene = SCENE_CUBE;
    int present_interval = 0;
    RenderTargetPref rt_pref = RT_AUTO;
    bool quick = false;
    bool full = false;
    bool legacy = false;
    bool verify = false;
    bool force_bc = false;
    bool dump_png = false;
    int dump_png_explicit = -1; // -1: default, 0: explicit no, 1: explicit yes
    bool dx12_heavy = false;
    bool dx12_pso_burst = false; // Phase 9e PSO cache burst case (opt-in)
    bool heavy = false;
    bool clean_cache = true; // disk shader caches OFF by default; opt out with --clean-cache=off
    bool api_all = false;
    std::string formats;
    std::string sim;
    const char* error = nullptr;
};

inline bool EqualsIgnoreCaseAscii(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (std::tolower((unsigned char)*a) != std::tolower((unsigned char)*b)) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

inline int ParseSimPhaseToken(const std::string& rawTok) {
    std::string tok = rawTok;
    while (!tok.empty() && tok.front() == ' ') tok.erase(tok.begin());
    while (!tok.empty() && tok.back() == ' ') tok.pop_back();
    if (tok.empty()) return -1;
    if (EqualsIgnoreCaseAscii(tok.c_str(), "all")) return 99;
    if (EqualsIgnoreCaseAscii(tok.c_str(), "panprobe")) return 100;
    if (EqualsIgnoreCaseAscii(tok.c_str(), "gl_panprobe")) return 101;
    if (EqualsIgnoreCaseAscii(tok.c_str(), "vk_panprobe")) return 102;
    for (int p = 0; p <= 10; p++) {
        char pbuf[16];
        std::snprintf(pbuf, sizeof(pbuf), "phase%d", p);
        if (EqualsIgnoreCaseAscii(tok.c_str(), pbuf)) return p;
        if (p <= 6) {
            std::snprintf(pbuf, sizeof(pbuf), "d9_%d", p);
            if (EqualsIgnoreCaseAscii(tok.c_str(), pbuf)) return p;
        }
        if (p <= 8) {
            std::snprintf(pbuf, sizeof(pbuf), "d11_%d", p);
            if (EqualsIgnoreCaseAscii(tok.c_str(), pbuf)) return p;
        }
    }
    return -1;
}

inline Options ParseOptions(int argc, char** argv) {
    Options opt{};
    for (int i = 1; i < argc; i++) {
        const char* arg = argv[i];
        if (!arg || arg[0] == '\0') continue;
        if (std::strcmp(arg, "--quick") == 0) {
            opt.quick = true;
            opt.verify = true;
        } else if (std::strcmp(arg, "--full") == 0 || std::strcmp(arg, "--verify") == 0) {
            opt.full = true;
            opt.verify = true;
        } else if (std::strcmp(arg, "--legacy") == 0) {
            opt.legacy = true;
        } else if (std::strcmp(arg, "--force-bc") == 0) {
            opt.force_bc = true;
        } else if (std::strcmp(arg, "--no-dump-png") == 0) {
            opt.dump_png_explicit = 0;
        } else if (std::strcmp(arg, "--dump-png") == 0) {
            opt.dump_png_explicit = 1;
        } else if (std::strncmp(arg, "--dump-png=", 11) == 0) {
            const char* val = arg + 11;
            if (EqualsIgnoreCaseAscii(val, "1") || EqualsIgnoreCaseAscii(val, "true")) {
                opt.dump_png_explicit = 1;
            } else if (EqualsIgnoreCaseAscii(val, "0") || EqualsIgnoreCaseAscii(val, "false")) {
                opt.dump_png_explicit = 0;
            } else {
                opt.error = "Unknown CLI option";
                return opt;
            }
        } else if (std::strcmp(arg, "--dx12-heavy") == 0 ||
                   std::strcmp(arg, "--dxvk-heavy") == 0 ||
                   std::strcmp(arg, "--heavy") == 0) {
            opt.dx12_heavy = true;
            opt.heavy = true;
        } else if (std::strcmp(arg, "--dx12-pso-burst") == 0) {
            opt.dx12_pso_burst = true;
        } else if (std::strcmp(arg, "--clean-cache") == 0) {
            opt.clean_cache = true;
        } else if (std::strncmp(arg, "--clean-cache=", 14) == 0) {
            const char* val = arg + 14;
            opt.clean_cache = !(EqualsIgnoreCaseAscii(val, "0") ||
                                EqualsIgnoreCaseAscii(val, "false") ||
                                EqualsIgnoreCaseAscii(val, "off") ||
                                EqualsIgnoreCaseAscii(val, "no"));
        } else if (std::strncmp(arg, "--scene=", 8) == 0) {
            const char* val = arg + 8;
            if (EqualsIgnoreCaseAscii(val, "cube")) {
                opt.scene = SCENE_CUBE;
            } else if (EqualsIgnoreCaseAscii(val, "courtyard") || EqualsIgnoreCaseAscii(val, "temple")) {
                opt.scene = SCENE_COURTYARD;
            } else {
                opt.error = "Invalid --scene= value (use cube or courtyard)";
                return opt;
            }
        } else if (std::strncmp(arg, "--vsync=", 8) == 0 || std::strncmp(arg, "--present-interval=", 19) == 0) {
            const char* val = (arg[2] == 'v') ? (arg + 8) : (arg + 19);
            if (std::strcmp(val, "0") == 0) {
                opt.present_interval = 0;
            } else if (std::strcmp(val, "1") == 0) {
                opt.present_interval = 1;
            } else {
                opt.error = "Invalid present interval (use 0 or 1)";
                return opt;
            }
        } else if (std::strncmp(arg, "--rt=", 5) == 0) {
            const char* val = arg + 5;
            if (EqualsIgnoreCaseAscii(val, "auto")) {
                opt.rt_pref = RT_AUTO;
            } else if (EqualsIgnoreCaseAscii(val, "f32")) {
                opt.rt_pref = RT_F32;
            } else if (EqualsIgnoreCaseAscii(val, "f16")) {
                opt.rt_pref = RT_F16;
            } else if (EqualsIgnoreCaseAscii(val, "b8")) {
                opt.rt_pref = RT_B8;
            } else {
                opt.error = "Invalid --rt= value (use auto, f32, f16, or b8)";
                return opt;
            }
        } else if (std::strncmp(arg, "--formats=", 10) == 0) {
            const char* val = arg + 10;
            if (val[0] == '\0') {
                opt.error = "Empty --formats= value";
                return opt;
            }
            opt.formats = val;
            opt.verify = true;
        } else if (std::strncmp(arg, "--sim=", 6) == 0) {
            const char* val = arg + 6;
            if (val[0] == '\0') {
                opt.error = "Empty --sim= value";
                return opt;
            }
            std::string s(val);
            size_t start = 0;
            bool anyValid = false;
            while (start <= s.size()) {
                size_t comma = s.find(',', start);
                size_t len = (comma == std::string::npos) ? (s.size() - start) : (comma - start);
                std::string tok = s.substr(start, len);
                if (ParseSimPhaseToken(tok) < 0) {
                    opt.error = "Invalid --sim= value (use phase0..phase10, d9_0..6, d11_0..8, panprobe, or all)";
                    return opt;
                }
                anyValid = true;
                if (comma == std::string::npos) break;
                start = comma + 1;
            }
            if (!anyValid) {
                opt.error = "Empty --sim= value";
                return opt;
            }
            opt.sim = val;
            opt.verify = true;
        } else if (std::strncmp(arg, "--api=", 6) == 0) {
            const char* val = arg + 6;
            if (EqualsIgnoreCaseAscii(val, "dx9") || EqualsIgnoreCaseAscii(val, "d3d9")) {
                opt.api = API_DX9;
                opt.api_all = false;
            } else if (EqualsIgnoreCaseAscii(val, "dx11") || EqualsIgnoreCaseAscii(val, "d3d11")) {
                opt.api = API_DX11;
                opt.api_all = false;
            } else if (EqualsIgnoreCaseAscii(val, "dx12") || EqualsIgnoreCaseAscii(val, "d3d12")) {
                opt.api = API_DX12;
                opt.api_all = false;
            } else if (EqualsIgnoreCaseAscii(val, "gl") || EqualsIgnoreCaseAscii(val, "opengl") ||
                       EqualsIgnoreCaseAscii(val, "opengl32")) {
                opt.api = API_GL;
                opt.api_all = false;
            } else if (EqualsIgnoreCaseAscii(val, "vk") || EqualsIgnoreCaseAscii(val, "vulkan")) {
                opt.api = API_VK;
                opt.api_all = false;
            } else if (EqualsIgnoreCaseAscii(val, "all")) {
                opt.api_all = true;
                opt.verify = true;
            } else {
                opt.error = "Invalid --api= value (use dx9, dx11, dx12, gl, vk, or all)";
                return opt;
            }
        } else {
            opt.error = "Unknown CLI option";
            return opt;
        }
    }
    if (opt.dump_png_explicit >= 0) {
        opt.dump_png = (opt.dump_png_explicit == 1);
    } else {
        opt.dump_png = (opt.verify || opt.full || opt.quick || opt.api_all);
    }
    return opt;
}

inline bool FormatEnabled(const Options& opt, const char* name) {
    if (!name || name[0] == '\0') return false;
    if (opt.formats.empty()) return true;
    size_t start = 0;
    while (start <= opt.formats.size()) {
        size_t comma = opt.formats.find(',', start);
        size_t len = (comma == std::string::npos) ? (opt.formats.size() - start) : (comma - start);
        std::string tok = opt.formats.substr(start, len);
        while (!tok.empty() && tok.front() == ' ') tok.erase(tok.begin());
        while (!tok.empty() && tok.back() == ' ') tok.pop_back();
        if (tok == name) return true;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

inline bool SimPhaseEnabled(const Options& opt, int phase) {
    if (phase < 0 || phase > 10) return false;
    if (opt.sim.empty()) return true;
    size_t start = 0;
    while (start <= opt.sim.size()) {
        size_t comma = opt.sim.find(',', start);
        size_t len = (comma == std::string::npos) ? (opt.sim.size() - start) : (comma - start);
        int parsed = ParseSimPhaseToken(opt.sim.substr(start, len));
        if (parsed == 99 || parsed == phase) return true;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

inline int PanProbePhaseForApi(GraphicsApi api) {
    switch (api) {
        case API_DX9:  return 6;
        case API_DX12: return 10;
        case API_GL:   return 101;
        case API_VK:   return 102;
        case API_DX11:
        default:       return 8;
    }
}

inline bool IsPanProbePhaseEnabled(const Options& opt, GraphicsApi api) {
    if (opt.quick) return false;
    int targetPhase = PanProbePhaseForApi(api);
    if (opt.sim.empty()) return true;
    size_t start = 0;
    while (start <= opt.sim.size()) {
        size_t comma = opt.sim.find(',', start);
        size_t len = (comma == std::string::npos) ? (opt.sim.size() - start) : (comma - start);
        int parsed = ParseSimPhaseToken(opt.sim.substr(start, len));
        if (parsed == 99 || parsed == 100 || parsed == targetPhase) return true;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

} // namespace bcn
