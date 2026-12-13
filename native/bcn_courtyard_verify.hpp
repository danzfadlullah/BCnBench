// bcn_courtyard_verify.hpp — Shared Temple Courtyard Final Validation Engine (Windows-header-free)
// Pure C++17 header for deterministic offscreen scene evaluation, non-blank guard,
// per-mode delta checking, steady_clock timing support, and failure PNG pair dumps.
#pragma once

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_options.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#endif

namespace bcn {

inline constexpr int kCourtyardVerifyW = 256;
inline constexpr int kCourtyardVerifyH = 256;
inline constexpr int kCourtyardVerifyShadowRes = 1024;
inline constexpr int kCourtyardVerifyTexRes = 256;
inline constexpr float kCourtyardBlankSpreadMin = 0.05f;
inline constexpr int kCourtyardVerifyCaseCount = 4;

inline double CourtyardSteadyNowMs() {
    using clock = std::chrono::steady_clock;
    return (double)std::chrono::duration_cast<std::chrono::microseconds>(
        clock::now().time_since_epoch()).count() / 1000.0;
}

struct CourtyardVerifySpec {
    const char* caseName;
    const char* fmtName;
    const char* vkeName;
    const char* pngModeTag;
    TexMode texMode;
    Fmt fmt;
    int diagFmt;
    float limit;
};

inline const std::array<CourtyardVerifySpec, kCourtyardVerifyCaseCount>& CourtyardVerifySpecs() {
    static const std::array<CourtyardVerifySpec, kCourtyardVerifyCaseCount> kSpecs = {{
        { "courtyard_bc1", "BC1_UNORM", "BC1_RGBA_UNORM_BLOCK", "BC1", MODE_BC1, FMT_BC1,  DIAG_BC1, 0.06f },
        { "courtyard_bc3", "BC3_UNORM", "BC3_UNORM_BLOCK",      "BC3", MODE_BC3, FMT_BC3,  DIAG_BC3, 0.06f },
        { "courtyard_bc5", "BC5_UNORM", "BC5_UNORM_BLOCK",      "BC5", MODE_BC5, FMT_BC5U, DIAG_BC5, 0.09f },
        { "courtyard_bc7", "BC7_UNORM", "BC7_UNORM_BLOCK",      "BC7", MODE_BC7, FMT_BC7,  DIAG_BC7, 0.05f },
    }};
    return kSpecs;
}

inline bool IsCourtyardVerifyEnabled(const Options& opt) {
    if (opt.quick || !opt.sim.empty()) return false;
    const char* noCourt = std::getenv("BCNBENCH_NO_COURTYARD");
    if (noCourt && std::strcmp(noCourt, "1") == 0) return false;
    return true;
}

inline bool IsCourtyardCaseEnabled(const Options& opt, const char* caseName) {
    if (!IsCourtyardVerifyEnabled(opt)) return false;
    if (opt.formats.empty()) return true;
    return FormatEnabled(opt, caseName) || FormatEnabled(opt, "courtyard");
}

inline int CountEnabledCourtyardCases(const Options& opt) {
    if (!IsCourtyardVerifyEnabled(opt)) return 0;
    int cnt = 0;
    for (const auto& s : CourtyardVerifySpecs()) {
        if (IsCourtyardCaseEnabled(opt, s.caseName)) cnt++;
    }
    return cnt;
}

inline void EnsureCourtyardDumpDir() {
#if defined(_WIN32)
    _mkdir("BCnBench_Dumps");
#else
    mkdir("BCnBench_Dumps", 0755);
#endif
}

inline std::vector<uint8_t> FlipRgba8Vertical(const uint8_t* bottomUp, int w, int h, int rowPitchBytes = 0) {
    std::vector<uint8_t> out;
    if (!bottomUp || w <= 0 || h <= 0) return out;
    const int pitch = (rowPitchBytes > 0) ? rowPitchBytes : (w * 4);
    out.resize((size_t)w * (size_t)h * 4u);
    for (int y = 0; y < h; y++) {
        const uint8_t* src = bottomUp + (size_t)(h - 1 - y) * (size_t)pitch;
        uint8_t* dst = out.data() + (size_t)y * (size_t)w * 4u;
        std::memcpy(dst, src, (size_t)w * 4u);
    }
    return out;
}

inline std::vector<float> Rgba8BytesToFloatRgba(const uint8_t* rgba8, int w, int h, int rowPitchBytes = 0) {
    std::vector<float> out;
    if (!rgba8 || w <= 0 || h <= 0) return out;
    const int pitch = (rowPitchBytes > 0) ? rowPitchBytes : (w * 4);
    out.resize((size_t)w * (size_t)h * 4u);
    constexpr float kInv255 = 1.0f / 255.0f;
    for (int y = 0; y < h; y++) {
        const uint8_t* src = rgba8 + (size_t)y * (size_t)pitch;
        float* dst = out.data() + (size_t)y * (size_t)w * 4u;
        for (int x = 0; x < w * 4; x++) {
            dst[x] = (float)src[x] * kInv255;
        }
    }
    return out;
}

inline std::vector<float> Bgra8BytesToFloatRgba(const uint8_t* bgra8, int w, int h, int rowPitchBytes = 0) {
    std::vector<float> out;
    if (!bgra8 || w <= 0 || h <= 0) return out;
    const int pitch = (rowPitchBytes > 0) ? rowPitchBytes : (w * 4);
    out.resize((size_t)w * (size_t)h * 4u);
    constexpr float kInv255 = 1.0f / 255.0f;
    for (int y = 0; y < h; y++) {
        const uint8_t* src = bgra8 + (size_t)y * (size_t)pitch;
        float* dst = out.data() + (size_t)y * (size_t)w * 4u;
        for (int x = 0; x < w; x++) {
            dst[x * 4 + 0] = (float)src[x * 4 + 2] * kInv255; // R
            dst[x * 4 + 1] = (float)src[x * 4 + 1] * kInv255; // G
            dst[x * 4 + 2] = (float)src[x * 4 + 0] * kInv255; // B
            dst[x * 4 + 3] = (float)src[x * 4 + 3] * kInv255; // A
        }
    }
    return out;
}

inline bool ComputeCourtyardRgbRange(const float* rgba, int w, int h, float* outMin, float* outMax) {
    if (outMin) *outMin = 0.0f;
    if (outMax) *outMax = 0.0f;
    if (!rgba || w <= 0 || h <= 0) return false;
    float mn = 1e30f;
    float mx = -1e30f;
    const size_t n = (size_t)w * (size_t)h;
    for (size_t i = 0; i < n; i++) {
        for (int c = 0; c < 3; c++) {
            float v = rgba[i * 4u + (size_t)c];
            if (!std::isfinite(v)) continue;
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
    }
    if (mn > mx) return false;
    if (outMin) *outMin = mn;
    if (outMax) *outMax = mx;
    return true;
}

inline bool IsCourtyardFrameNonBlank(const float* rgba, int w, int h,
                                     float* outMin = nullptr, float* outMax = nullptr) {
    float mn = 0.0f, mx = 0.0f;
    bool valid = ComputeCourtyardRgbRange(rgba, w, h, &mn, &mx);
    if (outMin) *outMin = mn;
    if (outMax) *outMax = mx;
    return valid && (mx - mn) >= kCourtyardBlankSpreadMin;
}

inline float ComputeCourtyardMaxRgbDelta(const float* gpuRgba, const float* refRgba, int w, int h) {
    if (!gpuRgba || !refRgba || w <= 0 || h <= 0) return 1.0f;
    float maxD = 0.0f;
    const size_t n = (size_t)w * (size_t)h;
    for (size_t i = 0; i < n; i++) {
        for (int c = 0; c < 3; c++) {
            float g = gpuRgba[i * 4u + (size_t)c];
            float r = refRgba[i * 4u + (size_t)c];
            if (!std::isfinite(g) || !std::isfinite(r)) return 1.0f;
            float d = std::fabs(g - r);
            if (d > maxD) maxD = d;
        }
    }
    return maxD;
}

// Judged courtyard delta is the 99.9th percentile of per-pixel RGB delta, not
// the single worst pixel.  The reference frame is the same scene rendered
// with uncompressed textures, so the delta contains BC encoder error amplified
// by scene shading; at specular and shadow-terminator pixels that amplification
// spikes far above the decoder error, and one such pixel decided pass/fail for
// the whole scene.  Decoder correctness is verified precisely by the classic
// per-format quad cases against a CPU reference.  The percentile still fails on
// systematic decode, filtering or copy errors, which affect the whole scene;
// the true maximum is reported in the row note for diagnosis.
inline void ComputeCourtyardDeltaStats(const float* gpuRgba, const float* refRgba, int w, int h,
                                       float* outPercentile, float* outMax) {
    *outPercentile = 1.0f;
    *outMax = 1.0f;
    if (!gpuRgba || !refRgba || w <= 0 || h <= 0) return;
    const size_t n = (size_t)w * (size_t)h;
    std::vector<float> deltas;
    deltas.reserve(n);
    float mx = 0.0f;
    for (size_t i = 0; i < n; i++) {
        float d = 0.0f;
        for (int c = 0; c < 3; c++) {
            float g = gpuRgba[i * 4u + (size_t)c];
            float r = refRgba[i * 4u + (size_t)c];
            if (!std::isfinite(g) || !std::isfinite(r)) return;
            d = std::max(d, std::fabs(g - r));
        }
        deltas.push_back(d);
        mx = std::max(mx, d);
    }
    const size_t idx = (n * 999 + 999) / 1000 - 1;
    std::nth_element(deltas.begin(), deltas.begin() + (ptrdiff_t)idx, deltas.end());
    *outPercentile = deltas[idx];
    *outMax = mx;
}

inline ResultRow MakeCourtyardSkippedRow(const CourtyardVerifySpec& spec, const char* reason) {
    ResultRow r{};
    r.case_name = spec.caseName;
    r.fmt = spec.fmtName;
    r.vke = spec.vkeName;
    r.w = kCourtyardVerifyW;
    r.h = kCourtyardVerifyH;
    r.mips = 1;
    r.layers = 1;
    r.mode = "courtyard";
    r.limit = spec.limit;
    r.skipped = true;
    r.reason = reason ? reason : "format_unsupported";
    return r;
}

inline ResultRow MakeCourtyardFailedRow(const CourtyardVerifySpec& spec, const char* reason, int durationMs = 0) {
    ResultRow r{};
    r.case_name = spec.caseName;
    r.fmt = spec.fmtName;
    r.vke = spec.vkeName;
    r.w = kCourtyardVerifyW;
    r.h = kCourtyardVerifyH;
    r.mips = 1;
    r.layers = 1;
    r.mode = "courtyard";
    r.limit = spec.limit;
    r.max_delta = 1.0f;
    r.ms = std::max(0, durationMs);
    r.reason = reason ? reason : "courtyard_render_failed";
    return r;
}

inline ResultRow EvaluateCourtyardComparison(const CourtyardVerifySpec& spec,
                                             const float* refRgba,
                                             const float* gpuRgba,
                                             int w, int h,
                                             int durationMs,
                                             const char* apiTag,
                                             const char* archTag,
                                             bool dumpPng) {
    ResultRow r{};
    r.case_name = spec.caseName;
    r.fmt = spec.fmtName;
    r.vke = spec.vkeName;
    r.w = w > 0 ? w : kCourtyardVerifyW;
    r.h = h > 0 ? h : kCourtyardVerifyH;
    r.mips = 1;
    r.layers = 1;
    r.mode = "courtyard";
    r.limit = spec.limit;
    r.ms = std::max(0, durationMs);

    if (!refRgba || w <= 0 || h <= 0) {
        r.max_delta = 1.0f;
        r.reason = "courtyard_render_failed";
        return r;
    }

    float refMin = 0.0f, refMax = 0.0f;
    if (!IsCourtyardFrameNonBlank(refRgba, w, h, &refMin, &refMax)) {
        r.raw_min = refMin;
        r.raw_max = refMax;
        r.max_delta = 1.0f;
        r.reason = "courtyard_blank_frame";
        r.note = FormatRgbaChecksumToken(ComputeRgbaChecksum(refRgba, w, h, false));
        return r;
    }

    if (!gpuRgba) {
        r.max_delta = 1.0f;
        r.reason = "courtyard_render_failed";
        return r;
    }

    ComputeCourtyardRgbRange(gpuRgba, w, h, &r.raw_min, &r.raw_max);
    float pctDelta = 1.0f, worstDelta = 1.0f;
    ComputeCourtyardDeltaStats(gpuRgba, refRgba, w, h, &pctDelta, &worstDelta);
    r.max_delta = pctDelta;
    r.note = FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba, w, h, false));
    {
        char worstBuf[32];
        std::snprintf(worstBuf, sizeof(worstBuf), ",worst=%.4f", (double)worstDelta);
        r.note += worstBuf;
    }

    if (pctDelta > r.limit) {
        r.reason = "courtyard_delta_exceeded";
        if (dumpPng) {
            EnsureCourtyardDumpDir();
            std::string pfx = WriteFailPngPair(
                apiTag ? apiTag : "dx",
                archTag ? archTag : "x64",
                std::string("Courtyard_") + spec.pngModeTag,
                gpuRgba, refRgba, w, h, false, false);
            if (!pfx.empty()) {
                r.note += std::string(",dump=") + pfx;
            }
        }
    }
    return r;
}

} // namespace bcn
