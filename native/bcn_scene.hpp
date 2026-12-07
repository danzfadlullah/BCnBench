// bcn_scene.hpp — Platform-neutral Temple Courtyard 3D Scene, Seeded Materials, Camera Spline & Telemetry
// Pure C++17 header (zero Windows/D3D/OpenGL headers) for shared cross-API use and host unit testing.
#pragma once

#include "bcn_core.hpp"
#include "bcn_options.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace bcn {

static constexpr uint32_t kDefaultTexSeed = 0xBC702026u;
static constexpr float kCourtyardLoopSeconds = 20.0f;
static constexpr float kVerifyCameraTimeSec = 10.0f;
static constexpr double kBenchmarkWarmupMs = 1000.0;
static constexpr double kBenchmarkMeasureMs = 1500.0;
static constexpr double kHudUpdateIntervalMs = 250.0;

enum CourtyardMaterialId {
    MAT_STONE = 0,
    MAT_METAL = 1,
    MAT_WOOD  = 2,
    MAT_RUNES = 3,
    MAT_COUNT = 4
};

inline constexpr const char* kCourtyardMaterialNames[MAT_COUNT] = {
    "Stone Masonry",
    "Brushed Bronze Metal",
    "Carved Temple Wood",
    "Glowing Runic Stone"
};

// --- Minimal Deterministic Vector & Matrix Helpers ---
struct Vec3 {
    float x, y, z;
};

inline Vec3 V3Sub(Vec3 a, Vec3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 V3Add(Vec3 a, Vec3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 V3Scale(Vec3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float V3Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 V3Cross(Vec3 a, Vec3 b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}
inline Vec3 V3Norm(Vec3 a) {
    float len = std::sqrt(V3Dot(a, a));
    if (len < 1e-6f) return { 0.0f, 1.0f, 0.0f };
    float inv = 1.0f / len;
    return { a.x * inv, a.y * inv, a.z * inv };
}

inline void MatIdentity(float* out) {
    std::memset(out, 0, 64);
    out[0] = out[5] = out[10] = out[15] = 1.0f;
}

inline void MatScale(float sx, float sy, float sz, float* out) {
    std::memset(out, 0, 64);
    out[0] = sx; out[5] = sy; out[10] = sz; out[15] = 1.0f;
}

inline void MatRotZ(float ang, float* out) {
    std::memset(out, 0, 64);
    float c = std::cos(ang), s = std::sin(ang);
    out[0] = c; out[1] = s;
    out[4] = -s; out[5] = c;
    out[10] = 1.0f;
    out[15] = 1.0f;
}

inline void MatTRS(float tx, float ty, float tz,
                   float rx, float ry, float rz,
                   float sx, float sy, float sz,
                   float* out) {
    float s[16], mx[16], my[16], mz[16], tr[16], t1[16], t2[16];
    MatScale(sx, sy, sz, s);
    MatRotX(rx, mx);
    MatRotY(ry, my);
    MatRotZ(rz, mz);
    MatTrans(tx, ty, tz, tr);
    MatMul(s, mx, t1);
    MatMul(t1, my, t2);
    MatMul(t2, mz, t1);
    MatMul(t1, tr, out);
}

inline void MatLookAtLH(Vec3 eye, Vec3 target, Vec3 up, float* out) {
    Vec3 z = V3Norm(V3Sub(target, eye));
    Vec3 x = V3Norm(V3Cross(up, z));
    Vec3 y = V3Cross(z, x);
    std::memset(out, 0, 64);
    out[0] = x.x; out[1] = y.x; out[2]  = z.x;
    out[4] = x.y; out[5] = y.y; out[6]  = z.y;
    out[8] = x.z; out[9] = y.z; out[10] = z.z;
    out[12] = -V3Dot(x, eye);
    out[13] = -V3Dot(y, eye);
    out[14] = -V3Dot(z, eye);
    out[15] = 1.0f;
}

// D3D [0,1] depth orthographic LH
inline void MatOrthoLH(float w, float h, float zn, float zf, float* out) {
    std::memset(out, 0, 64);
    out[0] = 2.0f / w;
    out[5] = 2.0f / h;
    out[10] = 1.0f / (zf - zn);
    out[14] = -zn / (zf - zn);
    out[15] = 1.0f;
}

// OpenGL [-1,1] depth perspective & ortho matching LH view convention (+Z forward)
inline void MatPerspGLLH(float fovY, float aspect, float zn, float zf, float* out) {
    std::memset(out, 0, 64);
    float ys = 1.0f / std::tan(fovY * 0.5f);
    float xs = ys / aspect;
    out[0] = xs;
    out[5] = ys;
    out[10] = (zf + zn) / (zf - zn);
    out[11] = 1.0f;
    out[14] = (-2.0f * zn * zf) / (zf - zn);
}

inline void MatOrthoGLLH(float w, float h, float zn, float zf, float* out) {
    std::memset(out, 0, 64);
    out[0] = 2.0f / w;
    out[5] = 2.0f / h;
    out[10] = 2.0f / (zf - zn);
    out[14] = -(zf + zn) / (zf - zn);
    out[15] = 1.0f;
}

// --- Seeded Deterministic 2D Value Noise ---
inline float Hash2D(int x, int y, uint32_t seed) {
    uint32_t h = seed ^ (uint32_t)(x * 374761393u + y * 668265263u);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return (float)(h & 0xFFFFu) / 65535.0f;
}

inline float SmoothNoise2D(float u, float v, float scale, uint32_t seed) {
    float x = u * scale;
    float y = v * scale;
    int xi = (int)std::floor(x);
    int yi = (int)std::floor(y);
    float tx = x - (float)xi;
    float ty = y - (float)yi;
    int wrap = std::max(1, (int)scale);
    int x0 = ((xi % wrap) + wrap) % wrap;
    int x1 = (x0 + 1) % wrap;
    int y0 = ((yi % wrap) + wrap) % wrap;
    int y1 = (y0 + 1) % wrap;
    float sx = tx * tx * (3.0f - 2.0f * tx);
    float sy = ty * ty * (3.0f - 2.0f * ty);
    float n00 = Hash2D(x0, y0, seed);
    float n10 = Hash2D(x1, y0, seed);
    float n01 = Hash2D(x0, y1, seed);
    float n11 = Hash2D(x1, y1, seed);
    float nx0 = n00 * (1.0f - sx) + n10 * sx;
    float nx1 = n01 * (1.0f - sx) + n11 * sx;
    return nx0 * (1.0f - sy) + nx1 * sy;
}

// Builds 4 unique, bit-identical seeded game material sets (diffuse RGBA8 + tangent normal RGBA8)
inline void BuildCourtyardMaterialTextures(CourtyardMaterialId mat, int size, uint32_t seed,
                                           std::vector<uint8_t>& albedo, std::vector<uint8_t>& normal) {
    albedo.resize((size_t)size * size * 4);
    normal.resize((size_t)size * size * 4);
    std::vector<float> hf((size_t)size * size);
    const uint32_t mSeed = seed ^ ((uint32_t)(mat + 1) * 0x9E3779B9u);

    for (int y = 0; y < size; y++) {
        float v = (float)y / (float)size;
        for (int x = 0; x < size; x++) {
            float u = (float)x / (float)size;
            float nCoarse = SmoothNoise2D(u, v, 8.0f, mSeed);
            float nFine = SmoothNoise2D(u, v, 32.0f, mSeed ^ 0xA5A5u);
            float r = 128.0f, g = 128.0f, b = 128.0f, hVal = 0.5f;

            if (mat == MAT_STONE) {
                int row = (int)(v * 4.0f);
                float bu = std::fmod(u * 2.0f + (row % 2) * 0.5f, 1.0f);
                float bv = std::fmod(v * 4.0f, 1.0f);
                float edge = std::min(std::min(bu, 1.0f - bu) * 2.0f, std::min(bv, 1.0f - bv));
                bool isMortar = edge < 0.065f;
                float chip = nCoarse * 0.65f + nFine * 0.35f;
                float moss = std::max(0.0f, nCoarse * 1.15f - 0.56f);
                hVal = isMortar ? 0.14f : (0.58f + chip * 0.32f);
                r = isMortar ? 68.0f : (116.0f + chip * 48.0f);
                g = isMortar ? 65.0f : (112.0f + chip * 44.0f);
                b = isMortar ? 59.0f : (102.0f + chip * 36.0f);
                if (!isMortar && moss > 0.0f) {
                    float m = std::min(0.68f, moss * 1.5f);
                    r = r * (1.0f - m) + 48.0f * m;
                    g = g * (1.0f - m) + 118.0f * m;
                    b = b * (1.0f - m) + 46.0f * m;
                }
            } else if (mat == MAT_METAL) {
                float px = std::fmod(u * 2.0f, 1.0f);
                float py = std::fmod(v * 2.0f, 1.0f);
                float seam = std::min(std::min(px, 1.0f - px), std::min(py, 1.0f - py));
                bool isSeam = seam < 0.038f;
                float brush = 0.5f + 0.5f * std::sin(u * 120.0f + nFine * 4.0f);
                float dx = px - 0.5f, dy = py - 0.5f;
                bool rivet = (std::fabs(dx) > 0.36f && std::fabs(dy) > 0.36f) &&
                             (((std::fabs(dx) - 0.41f) * (std::fabs(dx) - 0.41f) +
                               (std::fabs(dy) - 0.41f) * (std::fabs(dy) - 0.41f)) < 0.0022f);
                float patina = std::max(0.0f, nCoarse - 0.62f) * 1.4f;
                hVal = isSeam ? 0.12f : (rivet ? 0.94f : (0.56f + brush * 0.14f));
                r = isSeam ? 52.0f : (176.0f + brush * 40.0f);
                g = isSeam ? 42.0f : (126.0f + brush * 34.0f);
                b = isSeam ? 28.0f : (64.0f  + brush * 20.0f);
                if (rivet) { r = 224.0f; g = 178.0f; b = 96.0f; }
                if (!isSeam && patina > 0.0f) {
                    float p = std::min(0.45f, patina);
                    r = r * (1.0f - p) + 56.0f * p;
                    g = g * (1.0f - p) + 128.0f * p;
                    b = b * (1.0f - p) + 112.0f * p;
                }
            } else if (mat == MAT_WOOD) {
                float plank = std::fmod(v * 6.0f, 1.0f);
                bool isGap = (plank < 0.055f || plank > 0.945f);
                float grain = 0.5f + 0.5f * std::sin((v * 28.0f + std::sin(u * 6.28318f) * 1.3f + nCoarse * 2.5f) * 3.14159f);
                float ring = 0.7f * grain + 0.3f * nFine;
                hVal = isGap ? 0.15f : (0.52f + ring * 0.28f);
                r = isGap ? 44.0f : (92.0f + ring * 54.0f);
                g = isGap ? 30.0f : (60.0f + ring * 38.0f);
                b = isGap ? 20.0f : (34.0f + ring * 22.0f);
            } else { // MAT_RUNES: dark slate + bright cyan/teal engraved runic sigils
                float cx = u - 0.5f, cy = v - 0.5f;
                float rad = std::sqrt(cx * cx + cy * cy);
                float ang = std::atan2(cy, cx);
                float outerRing = (std::fabs(rad - 0.34f) < 0.026f) ? 1.0f : 0.0f;
                float innerRing = (std::fabs(rad - 0.20f) < 0.020f) ? 1.0f : 0.0f;
                float spokes = (std::fabs(std::sin(ang * 4.0f)) < 0.12f && rad > 0.18f && rad < 0.36f) ? 1.0f : 0.0f;
                float centerSigil = (rad < 0.095f) ? 1.0f : 0.0f;
                float runeMask = std::max(std::max(outerRing, innerRing), std::max(spokes, centerSigil));
                float slate = nCoarse * 0.55f + nFine * 0.45f;
                hVal = 0.48f + slate * 0.18f - runeMask * 0.36f;
                r = 28.0f + slate * 22.0f + runeMask * 26.0f;
                g = 34.0f + slate * 24.0f + runeMask * 172.0f;
                b = 46.0f + slate * 28.0f + runeMask * 204.0f;
            }

            hf[(size_t)y * size + x] = hVal;
            size_t o = ((size_t)y * size + x) * 4;
            albedo[o + 0] = ClampB((int)r);
            albedo[o + 1] = ClampB((int)g);
            albedo[o + 2] = ClampB((int)b);
            albedo[o + 3] = 255;
        }
    }

    for (int y = 0; y < size; y++) {
        int ym = (y - 1 + size) % size, yp = (y + 1) % size;
        for (int x = 0; x < size; x++) {
            int xm = (x - 1 + size) % size, xp = (x + 1) % size;
            float dx = (hf[(size_t)y * size + xp] - hf[(size_t)y * size + xm]) * 4.5f;
            float dy = (hf[(size_t)yp * size + x] - hf[(size_t)ym * size + x]) * 4.5f;
            float nx = -dx, ny = -dy, nz = 1.0f;
            float inv = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
            size_t o = ((size_t)y * size + x) * 4;
            normal[o + 0] = ClampB((int)((nx * inv * 0.5f + 0.5f) * 255.0f));
            normal[o + 1] = ClampB((int)((ny * inv * 0.5f + 0.5f) * 255.0f));
            normal[o + 2] = ClampB((int)((nz * inv * 0.5f + 0.5f) * 255.0f));
            normal[o + 3] = 255;
        }
    }
}

// --- Shared Vertex & Mesh Bundle ---
struct SceneVertex {
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;
    float u, v;
};

struct MeshSlice {
    uint32_t indexOffset = 0;
    uint32_t indexCount = 0;
};

enum CourtyardPartId {
    PART_GROUND = 0,
    PART_DAIS_TIER1,
    PART_DAIS_TIER2,
    PART_PEDESTAL,
    PART_COLLAR,
    PART_PILLAR_BASE,
    PART_PILLAR_SHAFT,
    PART_PILLAR_CAP,
    PART_WALL_STONE,
    PART_WALL_WOOD,
    PART_WALL_POST,
    PART_BRAZIER_BOWL,
    PART_RUNE_SLAB,
    PART_RUNE_FRAME,
    PART_RING_OUTER,
    PART_RING_INNER,
    PART_CRYSTAL,
    PART_BOULDER,
    PART_MOTE,
    PART_COUNT
};

struct CourtyardMeshBundle {
    std::vector<SceneVertex> vertices;
    std::vector<uint16_t> indices;
    MeshSlice parts[PART_COUNT]{};
};

namespace detail {

inline void PushQuad(std::vector<SceneVertex>& verts, std::vector<uint16_t>& inds,
                     Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3,
                     Vec3 normal, Vec3 tangent, float u0, float v0, float u1, float v1) {
    uint16_t base = (uint16_t)verts.size();
    verts.push_back({ p0.x, p0.y, p0.z, normal.x, normal.y, normal.z, tangent.x, tangent.y, tangent.z, u0, v1 });
    verts.push_back({ p1.x, p1.y, p1.z, normal.x, normal.y, normal.z, tangent.x, tangent.y, tangent.z, u0, v0 });
    verts.push_back({ p2.x, p2.y, p2.z, normal.x, normal.y, normal.z, tangent.x, tangent.y, tangent.z, u1, v0 });
    verts.push_back({ p3.x, p3.y, p3.z, normal.x, normal.y, normal.z, tangent.x, tangent.y, tangent.z, u1, v1 });
    // CW from outside when (p1-p0)x(p2-p0) aligns with normal (LH winding convention)
    inds.push_back(base + 0); inds.push_back(base + 1); inds.push_back(base + 2);
    inds.push_back(base + 0); inds.push_back(base + 2); inds.push_back(base + 3);
}

inline MeshSlice AppendBoxSlice(CourtyardMeshBundle& b, float sx, float sy, float sz, float uvScale) {
    MeshSlice s{ (uint32_t)b.indices.size(), 0 };
    float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
    // Front (-Z)
    PushQuad(b.vertices, b.indices, {-hx,-hy,-hz}, {-hx, hy,-hz}, { hx, hy,-hz}, { hx,-hy,-hz}, { 0, 0,-1}, { 1, 0, 0}, 0, 0, uvScale, uvScale);
    // Back (+Z)
    PushQuad(b.vertices, b.indices, { hx,-hy, hz}, { hx, hy, hz}, {-hx, hy, hz}, {-hx,-hy, hz}, { 0, 0, 1}, {-1, 0, 0}, 0, 0, uvScale, uvScale);
    // Left (-X)
    PushQuad(b.vertices, b.indices, {-hx,-hy, hz}, {-hx, hy, hz}, {-hx, hy,-hz}, {-hx,-hy,-hz}, {-1, 0, 0}, { 0, 0,-1}, 0, 0, uvScale, uvScale);
    // Right (+X)
    PushQuad(b.vertices, b.indices, { hx,-hy,-hz}, { hx, hy,-hz}, { hx, hy, hz}, { hx,-hy, hz}, { 1, 0, 0}, { 0, 0, 1}, 0, 0, uvScale, uvScale);
    // Top (+Y)
    PushQuad(b.vertices, b.indices, {-hx, hy,-hz}, {-hx, hy, hz}, { hx, hy, hz}, { hx, hy,-hz}, { 0, 1, 0}, { 1, 0, 0}, 0, 0, uvScale, uvScale);
    // Bottom (-Y)
    PushQuad(b.vertices, b.indices, {-hx,-hy, hz}, {-hx,-hy,-hz}, { hx,-hy,-hz}, { hx,-hy, hz}, { 0,-1, 0}, { 1, 0, 0}, 0, 0, uvScale, uvScale);
    s.indexCount = (uint32_t)b.indices.size() - s.indexOffset;
    return s;
}

inline MeshSlice AppendPrismSlice(CourtyardMeshBundle& b, float rBot, float rTop, float height,
                                  int sides, float uvU, float uvV) {
    MeshSlice s{ (uint32_t)b.indices.size(), 0 };
    float hy = height * 0.5f;
    const float kTwoPi = 6.283185307f;
    for (int i = 0; i < sides; i++) {
        float a0 = (float)i / (float)sides * kTwoPi;
        float a1 = (float)(i + 1) / (float)sides * kTwoPi;
        float c0 = std::cos(a0), s0 = std::sin(a0);
        float c1 = std::cos(a1), s1 = std::sin(a1);
        // Stepping clockwise as angle increases when viewed from outside:
        // Wait: (c0, s0) -> (c1, s1) moves +a around Y; in LH (+X right, +Z forward),
        // point at a0=(c0, s0): e.g. a0=0 (+X), a1=pi/2 (+Z).
        // Viewed from outside (+X, +Z), a1 is to the LEFT of a0!
        // So going p0=(a1, bot) -> p1=(a1, top) -> p2=(a0, top) -> p3=(a0, bot):
        // (p1-p0)=(0,h,0), (p2-p0)=(c0-c1, h, s0-s1). Cross has outward normal!
        Vec3 b0{ c1 * rBot, -hy, s1 * rBot };
        Vec3 t0{ c1 * rTop,  hy, s1 * rTop };
        Vec3 t1{ c0 * rTop,  hy, s0 * rTop };
        Vec3 b1{ c0 * rBot, -hy, s0 * rBot };
        Vec3 eUp = V3Sub(t0, b0);
        Vec3 eSide = V3Sub(b1, b0);
        Vec3 n = V3Norm(V3Cross(eUp, eSide));
        Vec3 tan = V3Norm(eSide);
        float uA = ((float)i / (float)sides) * uvU;
        float uB = ((float)(i + 1) / (float)sides) * uvU;
        PushQuad(b.vertices, b.indices, b0, t0, t1, b1, n, tan, uA, 0.0f, uB, uvV);

        // Top cap (+Y)
        uint16_t ct = (uint16_t)b.vertices.size();
        b.vertices.push_back({ 0, hy, 0, 0, 1, 0, 1, 0, 0, 0.5f, 0.5f });
        b.vertices.push_back({ t0.x, t0.y, t0.z, 0, 1, 0, 1, 0, 0, 0.5f + c1 * 0.5f, 0.5f + s1 * 0.5f });
        b.vertices.push_back({ t1.x, t1.y, t1.z, 0, 1, 0, 1, 0, 0, 0.5f + c0 * 0.5f, 0.5f + s0 * 0.5f });
        b.indices.push_back(ct + 0); b.indices.push_back(ct + 1); b.indices.push_back(ct + 2);

        // Bottom cap (-Y)
        uint16_t cb = (uint16_t)b.vertices.size();
        b.vertices.push_back({ 0, -hy, 0, 0, -1, 0, 1, 0, 0, 0.5f, 0.5f });
        b.vertices.push_back({ b1.x, b1.y, b1.z, 0, -1, 0, 1, 0, 0, 0.5f + c0 * 0.5f, 0.5f + s0 * 0.5f });
        b.vertices.push_back({ b0.x, b0.y, b0.z, 0, -1, 0, 1, 0, 0, 0.5f + c1 * 0.5f, 0.5f + s1 * 0.5f });
        b.indices.push_back(cb + 0); b.indices.push_back(cb + 1); b.indices.push_back(cb + 2);
    }
    s.indexCount = (uint32_t)b.indices.size() - s.indexOffset;
    return s;
}

inline MeshSlice AppendTorusSlice(CourtyardMeshBundle& b, float majorR, float minorR, int majSeg, int minSeg) {
    MeshSlice s{ (uint32_t)b.indices.size(), 0 };
    const float kTwoPi = 6.283185307f;
    uint16_t base = (uint16_t)b.vertices.size();
    for (int i = 0; i <= majSeg; i++) {
        float u = (float)i / (float)majSeg;
        float theta = u * kTwoPi;
        float ct = std::cos(theta), st = std::sin(theta);
        for (int j = 0; j <= minSeg; j++) {
            float v = (float)j / (float)minSeg;
            float phi = v * kTwoPi;
            float cp = std::cos(phi), sp = std::sin(phi);
            float x = (majorR + minorR * cp) * ct;
            float y = (majorR + minorR * cp) * st;
            float z = minorR * sp;
            Vec3 n = V3Norm({ cp * ct, cp * st, sp });
            Vec3 t = V3Norm({ -st, ct, 0.0f });
            b.vertices.push_back({ x, y, z, n.x, n.y, n.z, t.x, t.y, t.z, u * 4.0f, v });
        }
    }
    int stride = minSeg + 1;
    for (int i = 0; i < majSeg; i++) {
        for (int j = 0; j < minSeg; j++) {
            uint16_t a = (uint16_t)(base + i * stride + j);
            uint16_t c = (uint16_t)(base + (i + 1) * stride + j);
            uint16_t d = (uint16_t)(base + (i + 1) * stride + (j + 1));
            uint16_t e = (uint16_t)(base + i * stride + (j + 1));
            b.indices.push_back(a); b.indices.push_back(e); b.indices.push_back(d);
            b.indices.push_back(a); b.indices.push_back(d); b.indices.push_back(c);
        }
    }
    s.indexCount = (uint32_t)b.indices.size() - s.indexOffset;
    return s;
}

inline MeshSlice AppendOctahedronSlice(CourtyardMeshBundle& b, float rx, float ry, float rz) {
    MeshSlice s{ (uint32_t)b.indices.size(), 0 };
    Vec3 top{ 0, ry, 0 }, bot{ 0, -ry, 0 };
    Vec3 ring[4] = { { rx, 0, 0 }, { 0, 0, -rz }, { -rx, 0, 0 }, { 0, 0, rz } };
    auto pushTri = [&](Vec3 p0, Vec3 p1, Vec3 p2, float u0, float v0, float u1, float v1, float u2, float v2) {
        Vec3 n = V3Norm(V3Cross(V3Sub(p1, p0), V3Sub(p2, p0)));
        Vec3 t = V3Norm(V3Sub(p2, p0));
        uint16_t base = (uint16_t)b.vertices.size();
        b.vertices.push_back({ p0.x, p0.y, p0.z, n.x, n.y, n.z, t.x, t.y, t.z, u0, v0 });
        b.vertices.push_back({ p1.x, p1.y, p1.z, n.x, n.y, n.z, t.x, t.y, t.z, u1, v1 });
        b.vertices.push_back({ p2.x, p2.y, p2.z, n.x, n.y, n.z, t.x, t.y, t.z, u2, v2 });
        b.indices.push_back(base); b.indices.push_back(base + 1); b.indices.push_back(base + 2);
    };
    for (int i = 0; i < 4; i++) {
        Vec3 a = ring[i], c = ring[(i + 1) % 4];
        pushTri(a, top, c, 0, 1, 0.5f, 0, 1, 1);
        pushTri(c, bot, a, 1, 0, 0.5f, 1, 0, 0);
    }
    s.indexCount = (uint32_t)b.indices.size() - s.indexOffset;
    return s;
}

inline MeshSlice AppendBoulderSlice(CourtyardMeshBundle& b, uint32_t seed) {
    MeshSlice s{ (uint32_t)b.indices.size(), 0 };
    // Subdivided faceted icosphere/octa-sphere (rings=5, segs=8) with seeded crag displacement
    const int rings = 5, segs = 8;
    const float kPi = 3.14159265f;
    std::vector<Vec3> grid((size_t)(rings + 1) * (segs + 1));
    for (int r = 0; r <= rings; r++) {
        float vf = (float)r / (float)rings;
        float phi = vf * kPi;
        float sp = std::sin(phi), cp = std::cos(phi);
        for (int g = 0; g <= segs; g++) {
            int gw = g % segs;
            float uf = (float)gw / (float)segs;
            float theta = uf * 2.0f * kPi;
            float jit = 0.78f + 0.36f * Hash2D(gw + 3, r + 7, seed);
            if (r == 0 || r == rings) jit = 0.88f;
            grid[(size_t)r * (segs + 1) + g] = {
                std::cos(theta) * sp * jit,
                cp * jit * 0.85f,
                std::sin(theta) * sp * jit
            };
        }
    }
    auto pushTri = [&](Vec3 p0, Vec3 p1, Vec3 p2, float u0, float v0, float u1, float v1, float u2, float v2) {
        Vec3 e1 = V3Sub(p1, p0), e2 = V3Sub(p2, p0);
        Vec3 cr = V3Cross(e1, e2);
        if (V3Dot(cr, cr) < 1e-10f) return;
        Vec3 n = V3Norm(cr);
        Vec3 t = V3Norm(e2);
        uint16_t base = (uint16_t)b.vertices.size();
        b.vertices.push_back({ p0.x, p0.y, p0.z, n.x, n.y, n.z, t.x, t.y, t.z, u0, v0 });
        b.vertices.push_back({ p1.x, p1.y, p1.z, n.x, n.y, n.z, t.x, t.y, t.z, u1, v1 });
        b.vertices.push_back({ p2.x, p2.y, p2.z, n.x, n.y, n.z, t.x, t.y, t.z, u2, v2 });
        b.indices.push_back(base); b.indices.push_back(base + 1); b.indices.push_back(base + 2);
    };
    for (int r = 0; r < rings; r++) {
        for (int g = 0; g < segs; g++) {
            Vec3 p00 = grid[(size_t)r * (segs + 1) + g];
            Vec3 p10 = grid[(size_t)(r + 1) * (segs + 1) + g];
            Vec3 p11 = grid[(size_t)(r + 1) * (segs + 1) + (g + 1)];
            Vec3 p01 = grid[(size_t)r * (segs + 1) + (g + 1)];
            float u0 = (float)g / (float)segs, u1 = (float)(g + 1) / (float)segs;
            float v0 = (float)r / (float)rings, v1 = (float)(r + 1) / (float)rings;
            // Note: p00->p10 is down (-Y), p00->p01 is +theta (left from outside).
            // Wait: p01->p11->p10 has outward normal in LH! Let's verify: (p00-p10)=(+Y), (p11-p10)=(+theta).
            if (r > 0) pushTri(p10, p00, p01, u0, v1, u0, v0, u1, v0);
            if (r + 1 < rings) pushTri(p10, p01, p11, u0, v1, u1, v0, u1, v1);
        }
    }
    s.indexCount = (uint32_t)b.indices.size() - s.indexOffset;
    return s;
}

} // namespace detail

inline CourtyardMeshBundle BuildCourtyardStaticGeometry(uint32_t seed = kDefaultTexSeed) {
    CourtyardMeshBundle b;
    b.parts[PART_GROUND]      = detail::AppendBoxSlice(b, 38.0f, 0.24f, 38.0f, 14.0f);
    b.parts[PART_DAIS_TIER1]  = detail::AppendPrismSlice(b, 3.05f, 2.82f, 0.34f, 8, 6.0f, 0.5f);
    b.parts[PART_DAIS_TIER2]  = detail::AppendPrismSlice(b, 2.25f, 2.04f, 0.30f, 8, 4.0f, 0.5f);
    b.parts[PART_PEDESTAL]    = detail::AppendPrismSlice(b, 0.84f, 0.68f, 0.94f, 6, 3.0f, 1.0f);
    b.parts[PART_COLLAR]      = detail::AppendPrismSlice(b, 0.78f, 0.76f, 0.14f, 12, 3.0f, 0.25f);
    b.parts[PART_PILLAR_BASE] = detail::AppendBoxSlice(b, 0.68f, 0.28f, 0.68f, 1.0f);
    b.parts[PART_PILLAR_SHAFT]= detail::AppendPrismSlice(b, 0.25f, 0.20f, 2.30f, 10, 2.0f, 2.5f);
    b.parts[PART_PILLAR_CAP]  = detail::AppendBoxSlice(b, 0.60f, 0.22f, 0.60f, 1.0f);
    b.parts[PART_WALL_STONE]  = detail::AppendBoxSlice(b, 2.80f, 1.05f, 0.42f, 2.0f);
    b.parts[PART_WALL_WOOD]   = detail::AppendBoxSlice(b, 2.94f, 0.18f, 0.52f, 2.0f);
    b.parts[PART_WALL_POST]   = detail::AppendBoxSlice(b, 0.48f, 1.32f, 0.48f, 1.0f);
    b.parts[PART_BRAZIER_BOWL]= detail::AppendPrismSlice(b, 0.28f, 0.52f, 0.46f, 8, 2.0f, 0.8f);
    b.parts[PART_RUNE_SLAB]   = detail::AppendBoxSlice(b, 1.32f, 1.32f, 0.12f, 1.0f);
    b.parts[PART_RUNE_FRAME]  = detail::AppendBoxSlice(b, 1.50f, 1.50f, 0.10f, 1.5f);
    b.parts[PART_RING_OUTER]  = detail::AppendTorusSlice(b, 0.76f, 0.048f, 28, 10);
    b.parts[PART_RING_INNER]  = detail::AppendTorusSlice(b, 0.54f, 0.040f, 24, 10);
    b.parts[PART_CRYSTAL]     = detail::AppendOctahedronSlice(b, 0.28f, 0.42f, 0.28f);
    b.parts[PART_BOULDER]     = detail::AppendBoulderSlice(b, seed ^ 0x51F0u);
    b.parts[PART_MOTE]        = detail::AppendOctahedronSlice(b, 0.055f, 0.085f, 0.055f);
    return b;
}

struct SceneDrawBatch {
    uint32_t indexOffset = 0;
    uint32_t indexCount = 0;
    CourtyardMaterialId mat = MAT_STONE;
    float model[16]{};
    float roughness = 0.75f;
    float metallic = 0.1f;
    float emissive = 0.0f;
    float tint[3] = { 1.0f, 1.0f, 1.0f };
    bool castShadow = true;
};

struct CourtyardLights {
    float sunDir[3];
    float sunColor[3];
    float pt0Pos[3];
    float pt0Color[3];
    float pt1Pos[3];
    float pt1Color[3];
    float fogColor[3];
    float fogDensity;
};

inline Vec3 CatmullRomVec3(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    auto eval = [&](float a, float b, float c, float d) -> float {
        return 0.5f * ((2.0f * b) +
                       (-a + c) * t +
                       (2.0f * a - 5.0f * b + 4.0f * c - d) * t2 +
                       (-a + 3.0f * b - 3.0f * c + d) * t3);
    };
    return { eval(p0.x, p1.x, p2.x, p3.x), eval(p0.y, p1.y, p2.y, p3.y), eval(p0.z, p1.z, p2.z, p3.z) };
}

inline void EvaluateCourtyardCamera(float elapsedSec, float outEye[3], float outTarget[3], float outUp[3]) {
    static const Vec3 kEyePts[8] = {
        {  8.6f, 4.9f,  8.6f },
        {  5.4f, 1.8f,  5.5f },
        {  2.9f, 2.4f,  2.1f },
        {  1.9f, 2.5f, -4.6f },
        { -5.6f, 3.0f, -5.0f },
        { -6.1f, 2.0f,  1.9f },
        { -3.1f, 7.0f,  6.7f },
        {  4.0f, 5.8f,  9.4f }
    };
    static const Vec3 kTgtPts[8] = {
        { 0.0f, 1.6f, 0.0f },
        { 0.0f, 1.8f, 0.0f },
        { 0.0f, 2.2f, 0.0f },
        { 0.0f, 1.6f, 0.0f },
        { 0.3f, 1.7f, 0.2f },
        { 0.0f, 2.1f, 0.0f },
        { 0.0f, 1.2f, 0.0f },
        { 0.0f, 1.5f, 0.0f }
    };

    float wrapped = std::fmod(std::max(0.0f, elapsedSec), kCourtyardLoopSeconds);
    float normU = wrapped / kCourtyardLoopSeconds;
    float scaled = normU * 8.0f;
    int i1 = ((int)std::floor(scaled)) % 8;
    float frac = scaled - std::floor(scaled);
    int i0 = (i1 + 7) % 8;
    int i2 = (i1 + 1) % 8;
    int i3 = (i1 + 2) % 8;

    Vec3 eye = CatmullRomVec3(kEyePts[i0], kEyePts[i1], kEyePts[i2], kEyePts[i3], frac);
    Vec3 tgt = CatmullRomVec3(kTgtPts[i0], kTgtPts[i1], kTgtPts[i2], kTgtPts[i3], frac);
    outEye[0] = eye.x; outEye[1] = eye.y; outEye[2] = eye.z;
    outTarget[0] = tgt.x; outTarget[1] = tgt.y; outTarget[2] = tgt.z;
    outUp[0] = 0.0f; outUp[1] = 1.0f; outUp[2] = 0.0f;
}

inline void BuildCourtyardDrawList(const CourtyardMeshBundle& b, float elapsedSec,
                                   std::vector<SceneDrawBatch>& outDraws,
                                   CourtyardLights& outLights) {
    outDraws.clear();
    outDraws.reserve(72);

    auto emit = [&](CourtyardPartId part, CourtyardMaterialId mat,
                    float tx, float ty, float tz,
                    float rx, float ry, float rz,
                    float sx, float sy, float sz,
                    float rough, float metal, float emis,
                    float cr, float cg, float cb, bool shadow) {
        SceneDrawBatch d{};
        d.indexOffset = b.parts[part].indexOffset;
        d.indexCount = b.parts[part].indexCount;
        d.mat = mat;
        MatTRS(tx, ty, tz, rx, ry, rz, sx, sy, sz, d.model);
        d.roughness = rough;
        d.metallic = metal;
        d.emissive = emis;
        d.tint[0] = cr; d.tint[1] = cg; d.tint[2] = cb;
        d.castShadow = shadow;
        outDraws.push_back(d);
    };

    // 1. Ground Courtyard Plane (y = -0.12 -> top at y=0)
    emit(PART_GROUND, MAT_STONE, 0, -0.12f, 0, 0, 0, 0, 1, 1, 1, 0.86f, 0.05f, 0.0f, 0.92f, 0.94f, 0.90f, false);

    // 2. Stepped Octagonal Dais & Shrine Base
    emit(PART_DAIS_TIER1, MAT_STONE, 0, 0.17f, 0, 0, 0, 0, 1, 1, 1, 0.78f, 0.08f, 0.0f, 1, 1, 1, true);
    emit(PART_DAIS_TIER2, MAT_STONE, 0, 0.49f, 0, 0, 0.3927f, 0, 1, 1, 1, 0.75f, 0.10f, 0.0f, 1, 1, 1, true);
    emit(PART_PEDESTAL,   MAT_STONE, 0, 1.11f, 0, 0, 0, 0, 1, 1, 1, 0.72f, 0.12f, 0.0f, 1, 1, 1, true);
    emit(PART_COLLAR,     MAT_METAL, 0, 1.65f, 0, 0, 0, 0, 1, 1, 1, 0.25f, 0.88f, 0.0f, 1.0f, 0.84f, 0.48f, true);

    // 3. Four Corner Stone Pillars + Bronze Capitals + Floating Crystals
    const float kPillarR = 2.20f;
    for (int i = 0; i < 4; i++) {
        float ang = 0.785398f + (float)i * 1.570796f;
        float px = std::cos(ang) * kPillarR;
        float pz = std::sin(ang) * kPillarR;
        emit(PART_PILLAR_BASE,  MAT_STONE, px, 0.46f, pz, 0, ang, 0, 1, 1, 1, 0.80f, 0.10f, 0.0f, 1, 1, 1, true);
        emit(PART_PILLAR_SHAFT, MAT_STONE, px, 1.75f, pz, 0, ang, 0, 1, 1, 1, 0.74f, 0.12f, 0.0f, 1, 1, 1, true);
        emit(PART_PILLAR_CAP,   MAT_METAL, px, 3.01f, pz, 0, ang, 0, 1, 1, 1, 0.26f, 0.86f, 0.0f, 1.0f, 0.80f, 0.42f, true);
        float bob = std::sin(elapsedSec * 2.2f + (float)i * 1.57f) * 0.08f;
        emit(PART_CRYSTAL, MAT_RUNES, px, 3.38f + bob, pz,
             0, elapsedSec * 1.1f + (float)i, 0,
             0.55f, 0.55f, 0.55f, 0.18f, 0.35f, 0.95f, 0.35f, 0.92f, 1.0f, false);
    }

    // 4. Perimeter Stone Walls + Carved Temple Wood Top Rails + Bronze Posts
    struct WallPos { float x, z, ry; };
    const WallPos walls[4] = {
        {  0.0f,  5.6f, 0.0f },
        {  0.0f, -5.6f, 0.0f },
        {  5.6f,  0.0f, 1.570796f },
        { -5.6f,  0.0f, 1.570796f }
    };
    for (int i = 0; i < 4; i++) {
        const auto& w = walls[i];
        emit(PART_WALL_STONE, MAT_STONE, w.x, 0.525f, w.z, 0, w.ry, 0, 1, 1, 1, 0.84f, 0.06f, 0.0f, 0.96f, 0.95f, 0.92f, true);
        emit(PART_WALL_WOOD,  MAT_WOOD,  w.x, 1.14f,  w.z, 0, w.ry, 0, 1, 1, 1, 0.64f, 0.08f, 0.0f, 1.0f, 0.88f, 0.74f, true);
        float ox = std::cos(w.ry) * 1.50f;
        float oz = -std::sin(w.ry) * 1.50f;
        emit(PART_WALL_POST, MAT_METAL, w.x + ox, 0.66f, w.z + oz, 0, w.ry, 0, 1, 1, 1, 0.28f, 0.85f, 0.0f, 0.95f, 0.75f, 0.42f, true);
    }

    // 5. Corner Fire Braziers (Bronze Bowls + Glowing Ember Cores)
    const float braz[2][2] = { { 4.3f, 4.3f }, { -4.3f, -4.3f } };
    for (int i = 0; i < 2; i++) {
        emit(PART_BRAZIER_BOWL, MAT_METAL, braz[i][0], 0.23f, braz[i][1], 0, 0, 0, 1, 1, 1, 0.30f, 0.88f, 0.0f, 0.90f, 0.68f, 0.38f, true);
        float flick = 0.85f + 0.15f * std::sin(elapsedSec * 9.5f + (float)i * 2.1f);
        emit(PART_CRYSTAL, MAT_RUNES, braz[i][0], 0.54f, braz[i][1],
             0, elapsedSec * 2.4f, 0, 0.62f, 0.52f, 0.62f,
             0.20f, 0.10f, 1.25f * flick, 1.0f, 0.58f, 0.18f, false);
    }

    // 6. Four Engraved Runic Monoliths
    const WallPos runes[4] = {
        {  3.85f,  0.0f, 1.570796f },
        { -3.85f,  0.0f, 1.570796f },
        {  0.0f,  3.85f, 0.0f },
        {  0.0f, -3.85f, 0.0f }
    };
    for (int i = 0; i < 4; i++) {
        const auto& rn = runes[i];
        emit(PART_RUNE_FRAME, MAT_WOOD,  rn.x, 0.86f, rn.z, 0, rn.ry, 0, 1, 1, 1, 0.62f, 0.12f, 0.0f, 0.94f, 0.82f, 0.66f, true);
        emit(PART_RUNE_SLAB,  MAT_RUNES, rn.x, 0.86f, rn.z, 0, rn.ry, 0, 1, 1, 1, 0.45f, 0.22f, 0.95f, 1.0f, 1.0f, 1.0f, true);
    }

    // 7. Central Floating Relic Core & Counter-Rotating Golden Rings
    float coreY = 2.52f + std::sin(elapsedSec * 1.8f) * 0.10f;
    emit(PART_RING_OUTER, MAT_METAL, 0, coreY, 0,
         0.25f * std::sin(elapsedSec * 0.7f), elapsedSec * 0.65f, 0.15f,
         1, 1, 1, 0.22f, 0.92f, 0.0f, 1.0f, 0.84f, 0.44f, true);
    emit(PART_RING_INNER, MAT_METAL, 0, coreY, 0,
         1.570796f + elapsedSec * 0.5f, -elapsedSec * 1.05f, 0.3f,
         1, 1, 1, 0.22f, 0.92f, 0.0f, 1.0f, 0.84f, 0.44f, true);
    emit(PART_CRYSTAL, MAT_RUNES, 0, coreY, 0,
         0.12f, elapsedSec * 1.4f, 0.0f,
         1.1f, 1.1f, 1.1f, 0.12f, 0.35f, 1.30f, 0.32f, 0.92f, 1.0f, true);

    // 8. Sixteen Perimeter Rock Boulders
    for (int i = 0; i < 16; i++) {
        float ang = ((float)i / 16.0f) * 6.283185f + (float)(i % 3) * 0.14f;
        float dist = 9.4f + (float)(i % 4) * 2.0f;
        float scH = 0.85f + (float)((i * 7) % 9) * 0.20f;
        float scW = 0.85f + (float)((i * 5) % 7) * 0.18f;
        float shade = 0.42f + (float)((i * 11) % 6) * 0.05f;
        emit(PART_BOULDER, MAT_STONE,
             std::cos(ang) * dist, scH * 0.42f, std::sin(ang) * dist,
             (float)(i % 5) * 0.18f, ang, (float)(i % 3) * 0.12f,
             scW, scH, scW, 0.90f, 0.04f, 0.0f, shade, shade * 1.03f, shade * 1.08f, true);
    }

    // 9. Twelve Rising Ambient Dust / Ember Motes
    for (int i = 0; i < 12; i++) {
        float ang = ((float)i / 12.0f) * 6.283185f + elapsedSec * (0.18f + (float)(i % 3) * 0.05f);
        float rad = 1.6f + (float)(i % 5) * 0.72f;
        float yCycle = std::fmod(elapsedSec * 0.45f + (float)i * 0.31f, 3.6f);
        float my = 0.45f + yCycle;
        bool warm = (i % 2 == 0);
        emit(PART_MOTE, MAT_RUNES,
             std::cos(ang) * rad, my, std::sin(ang) * rad,
             0.0f, elapsedSec * 1.5f, 0.0f,
             1.0f, 1.0f, 1.0f, 0.25f, 0.0f, 1.4f,
             warm ? 1.0f : 0.36f, warm ? 0.65f : 0.90f, warm ? 0.22f : 1.0f, false);
    }

    // Lighting & Atmospheric Fog Rig
    float flicker = 0.88f + 0.12f * std::sin(elapsedSec * 8.3f) * std::cos(elapsedSec * 5.1f);
    outLights.sunDir[0] = 0.56f; outLights.sunDir[1] = 0.78f; outLights.sunDir[2] = 0.48f;
    outLights.sunColor[0] = 1.05f; outLights.sunColor[1] = 0.96f; outLights.sunColor[2] = 0.82f;
    outLights.pt0Pos[0] = 0.0f; outLights.pt0Pos[1] = 2.65f; outLights.pt0Pos[2] = 0.0f;
    outLights.pt0Color[0] = 0.38f; outLights.pt0Color[1] = 0.88f; outLights.pt0Color[2] = 1.20f;
    outLights.pt1Pos[0] = 4.3f; outLights.pt1Pos[1] = 0.95f; outLights.pt1Pos[2] = 4.3f;
    outLights.pt1Color[0] = 1.35f * flicker; outLights.pt1Color[1] = 0.72f * flicker; outLights.pt1Color[2] = 0.24f * flicker;
    outLights.fogColor[0] = 0.043f; outLights.fogColor[1] = 0.055f; outLights.fogColor[2] = 0.078f;
    outLights.fogDensity = 0.032f;
}

// --- Deterministic Telemetry & Percentile Engine (Zero per-frame sorting!) ---
struct FrameSample {
    double frameMs = 0.0;
    bool isCameraLoopSeam = false;
};

struct TelemetryTracker {
    double passStartMs = 0.0;
    double lastHudRefreshMs = 0.0;
    int warmupFrames = 0;
    int seamFrames = 0;
    double sumMs = 0.0;
    double minMs = 1e9;
    double maxMs = 0.0;
    std::vector<FrameSample> samples;
    std::vector<double> scratchSorted;

    FormatTelemetrySummary cachedHud{};

    void ResetPass(double startMs) {
        passStartMs = startMs;
        lastHudRefreshMs = startMs;
        warmupFrames = 0;
        seamFrames = 0;
        sumMs = 0.0;
        minMs = 1e9;
        maxMs = 0.0;
        samples.clear();
        cachedHud = FormatTelemetrySummary{};
    }

    static FormatTelemetrySummary ComputeFromBuffer(const std::vector<FrameSample>& buf,
                                                    std::vector<double>& scratch,
                                                    double sumMs, double minMs, double maxMs,
                                                    int warmupFrames, int seamFrames) {
        FormatTelemetrySummary s{};
        if (buf.empty()) {
            s.warmupFrames = warmupFrames;
            s.seamFrames = seamFrames;
            return s;
        }
        const size_t n = buf.size();
        s.valid = true;
        s.measuredFrames = (int)n;
        s.warmupFrames = warmupFrames;
        s.seamFrames = seamFrames;
        s.avgMs = sumMs / (double)n;
        s.avgFps = (s.avgMs > 1e-6) ? (1000.0 / s.avgMs) : 0.0;
        s.minMs = minMs;
        s.maxMs = maxMs;

        scratch.resize(n);
        for (size_t i = 0; i < n; i++) scratch[i] = buf[i].frameMs;
        std::sort(scratch.begin(), scratch.end());

        size_t p99Idx = std::min(n - 1, (size_t)std::ceil(0.99 * (double)n) - 1);
        s.p99Ms = scratch[p99Idx];

        // 1% Low FPS = 1000 / average of slowest 1% frame times
        size_t tailCount = std::max<size_t>(1, n / 100);
        double tailSum = 0.0;
        for (size_t i = n - tailCount; i < n; i++) tailSum += scratch[i];
        double tailAvgMs = tailSum / (double)tailCount;
        s.onePercentLowFps = (tailAvgMs > 1e-6) ? (1000.0 / tailAvgMs) : 0.0;
        return s;
    }

    // Returns true when live HUD cache refreshed (at most once per kHudUpdateIntervalMs = 250 ms)
    bool RecordFrame(double nowMs, double frameMs, bool isCameraLoopSeam) {
        if ((nowMs - passStartMs) < kBenchmarkWarmupMs) {
            warmupFrames++;
            return false;
        }
        double clampedMs = std::max(0.01, frameMs);
        samples.push_back({ clampedMs, isCameraLoopSeam });
        sumMs += clampedMs;
        if (clampedMs < minMs) minMs = clampedMs;
        if (clampedMs > maxMs) maxMs = clampedMs;
        if (isCameraLoopSeam) seamFrames++;

        if ((nowMs - lastHudRefreshMs) >= kHudUpdateIntervalMs) {
            lastHudRefreshMs = nowMs;
            cachedHud = ComputeFromBuffer(samples, scratchSorted, sumMs, minMs, maxMs, warmupFrames, seamFrames);
            return true;
        }
        return false;
    }

    FormatTelemetrySummary FinalizePass() {
        cachedHud = ComputeFromBuffer(samples, scratchSorted, sumMs, minMs, maxMs, warmupFrames, seamFrames);
        return cachedHud;
    }
};

} // namespace bcn
