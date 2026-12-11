// bcn_panprobe.hpp — Pure C++17 PanProbe-adapted reference patterns, converters & timing/delta helpers
// No Windows or Direct3D headers (host-testable on Linux).
#pragma once

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_png.hpp"
#include "bcn_verify.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace bcn {
namespace panprobe {

inline constexpr int kSurfaceW = 64;
inline constexpr int kSurfaceH = 64;

// Canonical quadrant colors for draw_params (RGBA float [0,1])
inline constexpr float kDrawQ0[4] = { 0.90f, 0.20f, 0.15f, 1.00f }; // TL: Draw 0 (base=0)
inline constexpr float kDrawQ1[4] = { 0.15f, 0.85f, 0.25f, 1.00f }; // TR: StartIndex>0, BaseVertex>0
inline constexpr float kDrawQ2[4] = { 0.15f, 0.35f, 0.92f, 1.00f }; // BL: StartInstance>0
inline constexpr float kDrawQ3[4] = { 0.92f, 0.82f, 0.12f, 1.00f }; // BR: Negative BaseVertex (or secondary offset)
inline constexpr float kDrawSentinelMagenta[4] = { 0.85f, 0.10f, 0.85f, 1.00f };

// Canonical strip_restart / degenerate strip isolation colors & bounds
inline constexpr float kStripClear[4] = { 0.00f, 0.00f, 0.00f, 1.00f };
inline constexpr float kStripLeft[4]  = { 0.18f, 0.82f, 0.42f, 1.00f };
inline constexpr float kStripRight[4] = { 0.22f, 0.55f, 0.94f, 1.00f };

// Canonical border_color colors (custom non-black/non-white with partial alpha)
inline constexpr float kBorderInside[4] = { 0.10f, 0.80f, 0.30f, 1.00f };
inline constexpr float kBorderCustom[4] = { 0.85f, 0.25f, 0.65f, 0.50f };
inline constexpr float kBorderWhite[4]  = { 1.00f, 1.00f, 1.00f, 1.00f };

// Canonical 4-layer colors for gs_layers_queries (SV_RenderTargetArrayIndex)
inline constexpr float kLayerColors[4][4] = {
    { 0.90f, 0.15f, 0.15f, 1.00f },
    { 0.15f, 0.85f, 0.20f, 1.00f },
    { 0.15f, 0.35f, 0.92f, 1.00f },
    { 0.92f, 0.78f, 0.15f, 1.00f },
};

// Canonical expected colors for large_draw & tess_perf
inline constexpr float kLargeDrawColor[4] = { 0.20f, 0.72f, 0.88f, 1.00f };
inline constexpr float kTessQuadColor[4]  = { 0.30f, 0.62f, 0.92f, 1.00f };

inline std::vector<float> Rgba8ToFloatRgba(const uint8_t* src, int w, int h) {
    std::vector<float> out;
    if (!src || w <= 0 || h <= 0) return out;
    const size_t total = (size_t)w * (size_t)h * 4u;
    out.resize(total);
    for (size_t i = 0; i < total; i++) {
        out[i] = (float)src[i] / 255.0f;
    }
    return out;
}

inline std::vector<float> Bgra8ToFloatRgba(const uint8_t* src, int w, int h) {
    std::vector<float> out;
    if (!src || w <= 0 || h <= 0) return out;
    const size_t pxCount = (size_t)w * (size_t)h;
    out.resize(pxCount * 4u);
    for (size_t i = 0; i < pxCount; i++) {
        out[i * 4u + 0u] = (float)src[i * 4u + 2u] / 255.0f; // R <- B_offset+2
        out[i * 4u + 1u] = (float)src[i * 4u + 1u] / 255.0f; // G
        out[i * 4u + 2u] = (float)src[i * 4u + 0u] / 255.0f; // B <- byte 0
        out[i * 4u + 3u] = (float)src[i * 4u + 3u] / 255.0f; // A
    }
    return out;
}

inline float SampleDeltaRgb(const std::vector<float>& img, int w, int h, int x, int y,
                            const float expected[4]) {
    if (w <= 0 || h <= 0 || x < 0 || x >= w || y < 0 || y >= h || !expected) return 1.0f;
    size_t idx = ((size_t)y * (size_t)w + (size_t)x) * 4u;
    if (idx + 3u >= img.size()) return 1.0f;
    float dr = std::fabs(img[idx + 0u] - expected[0]);
    float dg = std::fabs(img[idx + 1u] - expected[1]);
    float db = std::fabs(img[idx + 2u] - expected[2]);
    return std::max(dr, std::max(dg, db));
}

inline float SampleDeltaRgba(const std::vector<float>& img, int w, int h, int x, int y,
                             const float expected[4]) {
    float rgb = SampleDeltaRgb(img, w, h, x, y, expected);
    if (w <= 0 || h <= 0 || x < 0 || x >= w || y < 0 || y >= h || !expected) return 1.0f;
    size_t idx = ((size_t)y * (size_t)w + (size_t)x) * 4u;
    if (idx + 3u >= img.size()) return 1.0f;
    float da = std::fabs(img[idx + 3u] - expected[3]);
    return std::max(rgb, da);
}

// Detects known driver/Vulkan border fallbacks when VK_EXT_custom_border_color is absent:
// transparent black (0,0,0,0), opaque black (0,0,0,1), opaque white (1,1,1,1), or clamp-to-edge (inside).
inline bool MatchesBorderFallback(const std::vector<float>& img, int w, int h, int x, int y,
                                  const float insideColor[4], float tol = 0.06f) {
    static constexpr float kTransBlack[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    static constexpr float kOpaqueBlack[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    static constexpr float kOpaqueWhite[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    if (SampleDeltaRgba(img, w, h, x, y, kTransBlack) <= tol) return true;
    if (SampleDeltaRgba(img, w, h, x, y, kOpaqueBlack) <= tol) return true;
    if (SampleDeltaRgba(img, w, h, x, y, kOpaqueWhite) <= tol) return true;
    if (insideColor && SampleDeltaRgba(img, w, h, x, y, insideColor) <= tol) return true;
    return false;
}

inline std::vector<float> BuildQuadrantRefRgba(int w, int h, bool includeQ3) {
    std::vector<float> out((size_t)w * (size_t)h * 4u, 0.0f);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const float* c = kStripClear;
            bool left = (x < w / 2);
            bool top = (y < h / 2);
            if (top && left) c = kDrawQ0;
            else if (top && !left) c = kDrawQ1;
            else if (!top && left) c = kDrawQ2;
            else c = includeQ3 ? kDrawQ3 : kStripClear;
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 4u;
            out[o + 0] = c[0];
            out[o + 1] = c[1];
            out[o + 2] = c[2];
            out[o + 3] = c[3];
        }
    }
    return out;
}

// Left quad [4..24) x [16..48), Right quad [40..60) x [16..48), rest clear
inline std::vector<float> BuildStripIsolationRefRgba(int w, int h) {
    std::vector<float> out((size_t)w * (size_t)h * 4u, 0.0f);
    const int xL0 = (w * 4) / 64, xL1 = (w * 24) / 64;
    const int xR0 = (w * 40) / 64, xR1 = (w * 60) / 64;
    const int y0 = (h * 16) / 64, y1 = (h * 48) / 64;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const float* c = kStripClear;
            if (y >= y0 && y < y1) {
                if (x >= xL0 && x < xL1) c = kStripLeft;
                else if (x >= xR0 && x < xR1) c = kStripRight;
            }
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 4u;
            out[o + 0] = c[0];
            out[o + 1] = c[1];
            out[o + 2] = c[2];
            out[o + 3] = c[3];
        }
    }
    return out;
}

// Inner box [16..48) x [16..48) = inside texture color, outer region = custom border color
inline std::vector<float> BuildBorderTestRefRgba(int w, int h) {
    std::vector<float> out((size_t)w * (size_t)h * 4u, 0.0f);
    const int ix0 = w / 4, ix1 = (w * 3) / 4;
    const int iy0 = h / 4, iy1 = (h * 3) / 4;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const bool inside = (x >= ix0 && x < ix1 && y >= iy0 && y < iy1);
            const float* c = inside ? kBorderInside : kBorderCustom;
            size_t o = ((size_t)y * (size_t)w + (size_t)x) * 4u;
            out[o + 0] = c[0];
            out[o + 1] = c[1];
            out[o + 2] = c[2];
            out[o + 3] = c[3];
        }
    }
    return out;
}

inline std::vector<float> BuildSolidRefRgba(int w, int h, const float rgba[4]) {
    std::vector<float> out((size_t)w * (size_t)h * 4u, 0.0f);
    if (!rgba) return out;
    const size_t pxCount = (size_t)w * (size_t)h;
    for (size_t i = 0; i < pxCount; i++) {
        out[i * 4u + 0u] = rgba[0];
        out[i * 4u + 1u] = rgba[1];
        out[i * 4u + 2u] = rgba[2];
        out[i * 4u + 3u] = rgba[3];
    }
    return out;
}

inline std::vector<uint8_t> EncodePanProbeBcLevel(Fmt fmt, const RgbaMipLevel& lvl) {
    TexMode mode = MODE_BC1;
    switch (fmt) {
        case FMT_BC1: mode = MODE_BC1; break;
        case FMT_BC3: mode = MODE_BC3; break;
        case FMT_BC7: mode = MODE_BC7; break;
        default:      mode = MODE_BC1; break;
    }
    return EncodeImageBCn(mode, lvl.rgba, lvl.w, lvl.h);
}

inline std::string MaybeWritePanProbeFailPng(const char* apiTag, const char* archTag,
                                             const std::string& caseName,
                                             const std::vector<float>& gpuRgba,
                                             const std::vector<float>& refRgba,
                                             int w, int h) {
    if (gpuRgba.size() < (size_t)w * (size_t)h * 4u ||
        refRgba.size() < (size_t)w * (size_t)h * 4u) {
        return "";
    }
    return WriteFailPngPair(apiTag, archTag, caseName,
                            gpuRgba.data(), refRgba.data(), w, h, false, false);
}

} // namespace panprobe
} // namespace bcn
