// bcn_bench_verify.hpp — Windows-header-free verification cases, HLSL shader source & entry API
#pragma once

#include "bcn_options.hpp"
#include "bcn_verify.hpp"
#include "bcn_verify_progress.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace bcn {

inline const char* VariantArchTag() {
#if defined(_WIN64) || defined(__x86_64__)
    return "x64";
#else
    return "x32";
#endif
}

inline const char* VariantAppTitle() {
#if defined(_WIN64) || defined(__x86_64__)
    return "BCn Bench x64";
#else
    return "BCn Bench x32";
#endif
}

inline const char* VariantResultFilename(GraphicsApi api = API_DX11) {
#if defined(_WIN64) || defined(__x86_64__)
    switch (api) {
        case API_DX9:  return "BCnBench_DX9_x64_RESULT.txt";
        case API_DX12: return "BCnBench_DX12_x64_RESULT.txt";
        case API_GL:   return "BCnBench_GL_x64_RESULT.txt";
        case API_VK:   return "BCnBench_VK_x64_RESULT.txt";
        case API_DX11:
        default:       return "BCnBench_DX11_x64_RESULT.txt";
    }
#else
    switch (api) {
        case API_DX9:  return "BCnBench_DX9_x32_RESULT.txt";
        case API_DX12: return "BCnBench_DX12_x32_RESULT.txt";
        case API_GL:   return "BCnBench_GL_x32_RESULT.txt";
        case API_VK:   return "BCnBench_VK_x32_RESULT.txt";
        case API_DX11:
        default:       return "BCnBench_DX11_x32_RESULT.txt";
    }
#endif
}

inline const char* VariantReportFilename(GraphicsApi api = API_DX11) {
#if defined(_WIN64) || defined(__x86_64__)
    switch (api) {
        case API_DX9:  return "BCnBench_DX9_x64_Report.txt";
        case API_DX12: return "BCnBench_DX12_x64_Report.txt";
        case API_GL:   return "BCnBench_GL_x64_Report.txt";
        case API_VK:   return "BCnBench_VK_x64_Report.txt";
        case API_DX11:
        default:       return "BCnBench_DX11_x64_Report.txt";
    }
#else
    switch (api) {
        case API_DX9:  return "BCnBench_DX9_x32_Report.txt";
        case API_DX12: return "BCnBench_DX12_x32_Report.txt";
        case API_GL:   return "BCnBench_GL_x32_Report.txt";
        case API_VK:   return "BCnBench_VK_x32_Report.txt";
        case API_DX11:
        default:       return "BCnBench_DX11_x32_Report.txt";
    }
#endif
}

inline const char* VariantCapsFilename(GraphicsApi api = API_DX11) {
#if defined(_WIN64) || defined(__x86_64__)
    switch (api) {
        case API_DX9:  return "BCnBench_DX9_x64_Caps.txt";
        case API_DX12: return "BCnBench_DX12_x64_Caps.txt";
        case API_GL:   return "BCnBench_GL_x64_Caps.txt";
        case API_VK:   return "BCnBench_VK_x64_Caps.txt";
        case API_DX11:
        default:       return "BCnBench_DX11_x64_Caps.txt";
    }
#else
    switch (api) {
        case API_DX9:  return "BCnBench_DX9_x32_Caps.txt";
        case API_DX12: return "BCnBench_DX12_x32_Caps.txt";
        case API_GL:   return "BCnBench_GL_x32_Caps.txt";
        case API_VK:   return "BCnBench_VK_x32_Caps.txt";
        case API_DX11:
        default:       return "BCnBench_DX11_x32_Caps.txt";
    }
#endif
}

inline const char* VariantWindowTitle(GraphicsApi api = API_DX11) {
#if defined(_WIN64) || defined(__x86_64__)
    switch (api) {
        case API_DX9:  return "BCn Bench x64 - Direct3D 9";
        case API_DX12: return "BCn Bench x64 - Direct3D 12";
        case API_GL:   return "BCn Bench x64 - OpenGL";
        case API_VK:   return "BCn Bench x64 - Vulkan";
        case API_DX11:
        default:       return "BCn Bench x64 - Direct3D 11";
    }
#else
    switch (api) {
        case API_DX9:  return "BCn Bench x32 - Direct3D 9";
        case API_DX12: return "BCn Bench x32 - Direct3D 12";
        case API_GL:   return "BCn Bench x32 - OpenGL";
        case API_VK:   return "BCn Bench x32 - Vulkan";
        case API_DX11:
        default:       return "BCn Bench x32 - Direct3D 11";
    }
#endif
}

// Relaxed thresholds reflecting quantization & ASTC transcode precision on mobile/translation GPUs
// Max-composed rules: BC5S (0.085) | BC5U (0.045) | BC4S/SNORM (0.04) | <=64x64 + sRGB (16/255) | sRGB (12/255) | <=64x64 (10/255) | odd (>=0.11) | base (6/255)
// BC5 tiers are raised globally for the ASTC-transcode edge artifact (measured
// max delta 0.0358 UNORM / 0.0714 SNORM through DXVM->ASTC; averages exact).
inline float CaseThreshold(Fmt fmt, int w = 256, int h = 256, bool srgb = false) {
    float limit = 6.0f / 255.0f;
    switch (fmt) {
        case FMT_BC4U:
            limit = 0.02f;
            break;
        case FMT_BC5U:
            limit = 0.045f;
            break;
        case FMT_BC4S:
            limit = 0.04f;
            break;
        case FMT_BC5S:
            limit = 0.085f;
            break;
        default:
            limit = 6.0f / 255.0f;
            break;
    }
    const bool isOdd = (w > 0 && h > 0) && (((w % 4) != 0) || ((h % 4) != 0)) &&
                     fmt != FMT_BC4S && fmt != FMT_BC5S;
    const bool isSmall = (w > 0 && h > 0 && w <= 64 && h <= 64);
    if (isOdd) {
        if (limit < 0.11f) limit = 0.11f; // transcode spikes at pattern discontinuities inside blocks for odd sizes (PanVK-validated)
    }
    if (isSmall) {
        const float smallLim = 10.0f / 255.0f;
        if (limit < smallLim) limit = smallLim;
    }
    if (srgb) {
        const float srgbLim = isSmall ? (16.0f / 255.0f) : (12.0f / 255.0f);
        if (limit < srgbLim) limit = srgbLim;
    }
    return limit;
}

inline float OddEdgeRingThreshold(Fmt fmt, int w, int h, bool srgb = false) {
    float base = CaseThreshold(fmt, w, h, srgb);
    return base > 0.14f ? base : 0.14f;
}

enum DiagFamily {
    DIAG_BC1 = 0,
    DIAG_BC2 = 1,
    DIAG_BC3 = 2,
    DIAG_BC4 = 3,
    DIAG_BC5 = 4,
    DIAG_BC6H = 5,
    DIAG_BC7 = 6,
    DIAG_COUNT = 7
};

struct ApiCapabilities {
    bool probed = false;
    bool available = false;
    std::string gpuName = "Unknown GPU";
    std::string apiDetail;
    std::string driverVersion;
    std::string unavailableReason;
    unsigned int vendorId = 0;
    unsigned int deviceId = 0;
    unsigned long long vramMB = 0;
    bool fmtSupported[DIAG_COUNT]{};
    bool fmtApiInapplicable[DIAG_COUNT]{};
    unsigned int fmtMask[DIAG_COUNT]{};
    std::string fmtCapsLabel[DIAG_COUNT];
    std::string capsClipboardReport;

    // Vulkan Overview metadata (populated by ProbeCapabilitiesVk)
    std::string vkApiVersion;
    std::string vkDriverName;
    std::string vkDriverInfo;
    bool vkTexCompBC = false;
    bool vkCustomBorderColor = false;
    bool vkSamplerMirrorClamp = false;
    bool vkDrawParams = false;
    bool vkGeomShader = false;
    bool vkTessShader = false;
    bool vkSamplerAniso = false;
    bool vkPipelineStats = false;
    std::string vkExtensionsList;
    int vkExtensionCount = 0;
    std::string vkLimitsText;
    std::string vkFeaturesText;

    // OpenGL Overview metadata (populated by ProbeCapabilitiesGl)
    std::string glVendor;
    std::string glRenderer;
    std::string glVersion;
    std::string glSlVersion;
    float glMaxAniso = 1.0f;
    bool glS3tc = false;
    bool glRgtc = false;
    bool glBptc = false;
    bool glBaseVertex = false;
    bool glBaseInstance = false;
    bool glTessShader = false;
    bool glGeomShader = false;
    bool glPrimRestart = false;
    bool glSnormOk = true; // false when signed RGTC sampling clamps negatives (Mesa llvmpipe/Zink)
    bool glIsSurfaceless = false;
    std::string glExtensionsList;
    int glExtensionCount = 0;
    std::string glLimitsText;
};

struct FormatDiagStats {
    int total = 0;
    int pass = 0;
    int fail = 0;
    int skipped = 0;
    float max_delta = 0.0f;
    float limit = 0.0f;
};

struct VerifyCase {
    Fmt fmt;
    bool srgb;
    int w;
    int h;
    int mips;
    int layers;
    int depth;
    int src_row_pitch_pad;
    const char* name;
    bool subrect_skipped;
};

struct VerifySummary {
    int pass = 0;
    int fail = 0;
    int skipped = 0;
    int required_skipped = 0;
    int limited = 0;
    int uploads = 0;
    int exit_code = 0;
    FormatDiagStats per_format[DIAG_COUNT]{};
    int not_run = 0;
    int info_skipped = 0;
};

inline int CalcMaxMips(int w, int h) {
    int m = 1;
    int dim = (w > h) ? w : h;
    while (dim > 1) {
        dim >>= 1;
        m++;
    }
    return m;
}

inline std::vector<VerifyCase> VerificationCases(const Options& opt) {
    std::vector<VerifyCase> all;
    auto push = [&](Fmt fmt, bool srgb, int w, int h, int mips, int layers, int depth,
                    int pad, const char* name, bool subrect_skipped) {
        if (!FormatEnabled(opt, name)) return;
        all.push_back({ fmt, srgb, w, h, mips, layers, depth, pad, name, subrect_skipped });
    };

    if (opt.quick) {
        push(FMT_BC1, false, 256, 256, 1, 1, 1, 0, "BC1_UNORM", false);
        push(FMT_BC3, false, 256, 256, 1, 1, 1, 0, "BC3_UNORM", false);
        push(FMT_BC5U, false, 256, 256, 1, 1, 1, 0, "BC5_UNORM", false);
        push(FMT_BC7, false, 256, 256, 1, 1, 1, 0, "BC7_UNORM", false);
        return all;
    }

    // 8-bit UNORM & SRGB matrix (Task 3 & 4)
    push(FMT_BC1, false, 256, 256, 1, 1, 1, 0, "BC1_UNORM", false);
    push(FMT_BC1, true,  256, 256, 1, 1, 1, 0, "BC1_SRGB",  false);
    push(FMT_BC2, false, 256, 256, 1, 1, 1, 0, "BC2_UNORM", false);
    push(FMT_BC2, true,  256, 256, 1, 1, 1, 0, "BC2_SRGB",  false);
    push(FMT_BC3, false, 256, 256, 1, 1, 1, 0, "BC3_UNORM", false);
    push(FMT_BC3, true,  256, 256, 1, 1, 1, 0, "BC3_SRGB",  false);
    push(FMT_BC7, false, 256, 256, 1, 1, 1, 0, "BC7_UNORM", false);
    push(FMT_BC7, true,  256, 256, 1, 1, 1, 0, "BC7_SRGB",  false);

    // BC4 / BC5 UNORM & SNORM (Task 5)
    push(FMT_BC4U, false, 256, 256, 1, 1, 1, 0, "BC4_UNORM", false);
    push(FMT_BC4S, false, 256, 256, 1, 1, 1, 0, "BC4_SNORM", false);
    push(FMT_BC5U, false, 256, 256, 1, 1, 1, 0, "BC5_UNORM", false);
    push(FMT_BC5S, false, 256, 256, 1, 1, 1, 0, "BC5_SNORM", false);

    // Sizes, mip chains, arrays, 3D, pitch & subrect (Task 6)
    push(FMT_BC1, false, 256, 256, 9, 1, 1, 0,  "BC1_mips9",        false);
    push(FMT_BC1, false,   1,   1, 1, 1, 1, 0,  "BC1_1x1",          false);
    push(FMT_BC1, false,   2,   2, 1, 1, 1, 0,  "BC1_2x2",          false);
    push(FMT_BC1, false,   7,   3, 1, 1, 1, 0,  "BC1_7x3",          false);
    push(FMT_BC1, false,  15,  17, 1, 1, 1, 0,  "BC1_15x17",        false);
    push(FMT_BC1, false, 130,  66, 1, 1, 1, 0,  "BC1_130x66",       false);
    push(FMT_BC3, false,  64,  64, 1, 2, 1, 0,  "BC3_array2",       false);
    push(FMT_BC1, false,  64,  64, 1, 1, 2, 0,  "BC1_3d2",          false);
    push(FMT_BC3, false,  64,  64, 1, 1, 1, 64, "BC3_padded_pitch", false);
    push(FMT_BC3, false,  64,  64, 1, 1, 1, 0,  "BC3_subrect",      true);

    // Memory-heavy 2048x2048 at the end
    push(FMT_BC1, false, 2048, 2048, 1, 1, 1, 0, "BC1_2048", false);

    return all;
}

inline const char* PsSource() {
    return R"(
cbuffer VerifyCB : register(b0) {
    uint2 texSize;
    uint mode;
    uint slice;
    float sliceW;
    float3 _pad;
};

Texture2D<float4> tex2d : register(t0);
Texture2DArray<float4> texArr : register(t1);
Texture3D<float4> tex3d : register(t2);
SamplerState sampPoint : register(s0);

struct VSOut {
    float4 pos : SV_POSITION;
    nointerpolation uint tag : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
    o.tag = vid;
    return o;
}

float4 PSMain(VSOut input) : SV_TARGET {
    float2 size = float2(texSize);
    float2 uv = (floor(input.pos.xy) + 0.5f) / size;
    if (mode == 1u) {
        return texArr.SampleLevel(sampPoint, float3(uv, (float)slice), 0.0f);
    }
    if (mode == 2u) {
        return tex3d.SampleLevel(sampPoint, float3(uv, sliceW), 0.0f);
    }
    return tex2d.SampleLevel(sampPoint, uv, 0.0f);
}
)";
}

inline int DiagFamilyFromFmt(Fmt fmt) {
    switch (fmt) {
        case FMT_BC1:   return DIAG_BC1;
        case FMT_BC2:   return DIAG_BC2;
        case FMT_BC3:   return DIAG_BC3;
        case FMT_BC4U:
        case FMT_BC4S:  return DIAG_BC4;
        case FMT_BC5U:
        case FMT_BC5S:  return DIAG_BC5;
        case FMT_BC6HU:
        case FMT_BC6HS: return DIAG_BC6H;
        case FMT_BC7:   return DIAG_BC7;
        default:        return -1;
    }
}

inline void EstimateVerificationTotals(const Options& opt, GraphicsApi api,
                                       int* outTotal, int perFmt[DIAG_COUNT]) {
    if (perFmt) {
        for (int i = 0; i < DIAG_COUNT; i++) perFmt[i] = 0;
    }
    int total = 0;
    if (opt.sim.empty()) {
        auto cases = VerificationCases(opt);
        for (const auto& vc : cases) {
            total++;
            int df = DiagFamilyFromFmt(vc.fmt);
            if (perFmt && df >= 0 && df < DIAG_COUNT) perFmt[df]++;
        }
        if (!opt.quick) {
            if (api == API_DX11 || api == API_DX12 || api == API_GL || api == API_VK) {
                if (FormatEnabled(opt, "BC1_RGB")) {
                    total++;
                    if (perFmt) perFmt[DIAG_BC1]++;
                }
                const int bc6Pos = 9;
                const int bc6Neg = 3;
                if (FormatEnabled(opt, "BC6H_UF16")) {
                    total += bc6Pos;
                    if (perFmt) perFmt[DIAG_BC6H] += bc6Pos;
                }
                if (FormatEnabled(opt, "BC6H_SF16")) {
                    total += bc6Pos + bc6Neg;
                    if (perFmt) perFmt[DIAG_BC6H] += bc6Pos + bc6Neg;
                }
            }
            if (FormatEnabled(opt, "viewformat_dual")) {
                total++;
                if (perFmt) perFmt[DIAG_BC1]++;
            }
            if (FormatEnabled(opt, "srgb_vs_unorm")) {
                total++;
                if (perFmt) perFmt[DIAG_BC1]++;
            }
            if (FormatEnabled(opt, "lifecycle")) {
                total++;
                if (perFmt) perFmt[api == API_DX9 ? DIAG_BC3 : DIAG_BC7]++;
            }
            if (FormatEnabled(opt, "image_to_image")) {
                total++;
                if (perFmt) perFmt[DIAG_BC1]++;
            }
            if (FormatEnabled(opt, "capability")) total++;
            const char* noCourt = std::getenv("BCNBENCH_NO_COURTYARD");
            if (!noCourt || std::strcmp(noCourt, "1") != 0) {
                const struct { const char* name; int df; } kCourt[] = {
                    { "courtyard_bc1", DIAG_BC1 },
                    { "courtyard_bc3", DIAG_BC3 },
                    { "courtyard_bc5", DIAG_BC5 },
                    { "courtyard_bc7", DIAG_BC7 },
                };
                for (const auto& c : kCourt) {
                    if (opt.formats.empty() || FormatEnabled(opt, c.name) || FormatEnabled(opt, "courtyard")) {
                        total++;
                        if (perFmt) perFmt[c.df]++;
                    }
                }
            }
        }
        // Account for DXVK / VKD3D / Native GL / Native VK workload & PanProbe rows
        if (api == API_DX9) total += opt.quick ? 1 : 17;
        else if (api == API_DX12) total += opt.quick ? 2 : 25;
        else if (api == API_GL || api == API_VK) total += opt.quick ? 1 : 8;
        else total += opt.quick ? 1 : 22;
    } else {
        auto isOnlyPanProbeToken = [&]() -> bool {
            if (opt.quick) return false;
            std::string tok = opt.sim;
            while (!tok.empty() && tok.front() == ' ') tok.erase(tok.begin());
            while (!tok.empty() && tok.back() == ' ') tok.pop_back();
            int p = ParseSimPhaseToken(tok);
            return (p == 100) || (p == PanProbePhaseForApi(api));
        };
        if (isOnlyPanProbeToken()) {
            total = (api == API_DX9) ? 5 : 7;
        } else if (api == API_GL || api == API_VK) {
            total = 8;
        } else {
            total = (api == API_DX12) ? 25 : ((api == API_DX11) ? 22 : 17);
        }
    }
    if (outTotal) *outTotal = total;
}

int RunVerification(ID3D11Device* dev, ID3D11DeviceContext* ctx,
                    const Options& opt, const char* out_path,
                    VerifySummary* summary_out = nullptr,
                    VerifyProgressTracker* progress = nullptr);

int RunVerificationDx9(const Options& opt, const char* out_path,
                       VerifySummary* summary_out = nullptr,
                       VerifyProgressTracker* progress = nullptr);

int RunVerificationDx12(const Options& opt, const char* out_path,
                        VerifySummary* summary_out = nullptr,
                        VerifyProgressTracker* progress = nullptr);

int RunVerificationGl(const Options& opt, const char* out_path,
                      VerifySummary* summary_out = nullptr,
                      VerifyProgressTracker* progress = nullptr,
                      const ApiCapabilities* cachedCaps = nullptr);

int RunVerificationVk(const Options& opt, const char* out_path,
                      VerifySummary* summary_out = nullptr,
                      VerifyProgressTracker* progress = nullptr,
                      const ApiCapabilities* cachedCaps = nullptr);

} // namespace bcn
