// bcn_options.hpp — Clean CLI option & graphics API parsing for BCnBench Game Suites
#pragma once

#include <cctype>
#include <cstring>
#include <string>

namespace bcn {

enum GraphicsApi {
    API_DX9   = 0,
    API_DX11  = 1,
    API_DX12  = 2,
    API_GL    = 3,
    API_VK    = 4,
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

inline const char* GameTitleForApi(GraphicsApi api) {
    switch (api) {
        case API_DX9:  return "NFS: Most Wanted (2005) [EAGL]";
        case API_DX11: return "Naruto Storm 3 Full Burst [CC2 NUCC]";
        case API_DX12: return "AAA GPU-Driven Deferred PBR";
        case API_GL:   return "DOOM (2016) [id Tech 6 AZDO]";
        case API_VK:   return "DOOM Eternal [id Tech 7]";
        default:       return "Unknown Game Pipeline";
    }
}

inline const char* GameTagForApi(GraphicsApi api) {
    switch (api) {
        case API_DX9:  return "nfsmw";
        case API_DX11: return "naruto";
        case API_DX12: return "aaa_dx12";
        case API_GL:   return "doom2016";
        case API_VK:   return "doom_eternal";
        default:       return "game";
    }
}

struct Options {
    GraphicsApi api = API_DX11;
    bool api_explicit = false;
    bool api_all = false;
    bool quick = false;
    bool full = false;
    bool verify = false; // true whenever a headless game suite run is requested
    bool gui = false;
    bool force_bc = false;
    bool dump_png = false;
    int dump_png_explicit = -1; // -1: default, 0: explicit no, 1: explicit yes
    bool clean_cache = true;    // disk shader caches OFF by default; opt out with --clean-cache=off
    std::string formats;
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
        } else if (std::strcmp(arg, "--gui") == 0) {
            opt.gui = true;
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
                opt.error = "Invalid --dump-png= value (use 0, 1, true, or false)";
                return opt;
            }
        } else if (std::strcmp(arg, "--clean-cache") == 0) {
            opt.clean_cache = true;
        } else if (std::strncmp(arg, "--clean-cache=", 14) == 0) {
            const char* val = arg + 14;
            opt.clean_cache = !(EqualsIgnoreCaseAscii(val, "0") ||
                                EqualsIgnoreCaseAscii(val, "false") ||
                                EqualsIgnoreCaseAscii(val, "off") ||
                                EqualsIgnoreCaseAscii(val, "no"));
        } else if (std::strncmp(arg, "--formats=", 10) == 0) {
            const char* val = arg + 10;
            if (val[0] == '\0') {
                opt.error = "Empty --formats= value";
                return opt;
            }
            opt.formats = val;
            opt.verify = true;
        } else if (std::strncmp(arg, "--api=", 6) == 0) {
            const char* val = arg + 6;
            if (EqualsIgnoreCaseAscii(val, "dx9") || EqualsIgnoreCaseAscii(val, "d3d9")) {
                opt.api = API_DX9;
                opt.api_explicit = true;
                opt.api_all = false;
                opt.verify = true;
            } else if (EqualsIgnoreCaseAscii(val, "dx11") || EqualsIgnoreCaseAscii(val, "d3d11")) {
                opt.api = API_DX11;
                opt.api_explicit = true;
                opt.api_all = false;
                opt.verify = true;
            } else if (EqualsIgnoreCaseAscii(val, "dx12") || EqualsIgnoreCaseAscii(val, "d3d12")) {
                opt.api = API_DX12;
                opt.api_explicit = true;
                opt.api_all = false;
                opt.verify = true;
            } else if (EqualsIgnoreCaseAscii(val, "gl") || EqualsIgnoreCaseAscii(val, "opengl") ||
                       EqualsIgnoreCaseAscii(val, "opengl32")) {
                opt.api = API_GL;
                opt.api_explicit = true;
                opt.api_all = false;
                opt.verify = true;
            } else if (EqualsIgnoreCaseAscii(val, "vk") || EqualsIgnoreCaseAscii(val, "vulkan")) {
                opt.api = API_VK;
                opt.api_explicit = true;
                opt.api_all = false;
                opt.verify = true;
            } else if (EqualsIgnoreCaseAscii(val, "all")) {
                opt.api_all = true;
                opt.api_explicit = true;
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

    if (opt.gui) {
        opt.verify = false;
    }
    if (opt.verify && !opt.quick) {
        opt.full = true;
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
        if (EqualsIgnoreCaseAscii(tok.c_str(), name)) return true;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

} // namespace bcn
