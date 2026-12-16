// bcn_game_worlds.hpp — Pure C++17 Deterministic Geometry, Procedural Game Materials & Shaders Input Data
// Zero Windows / D3D / OpenGL / Vulkan / X11 headers. Shared across all 5 real-game pipelines & host unit tests.
#pragma once

#include "bcn_core.hpp"
#include "bcn_options.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace bcn {

static constexpr uint32_t kDefaultGameSeed = 0xBC702026u;
static constexpr float kGameLoopSeconds = 16.0f;

inline float GameVerifyCameraTime(GraphicsApi api) {
    switch (api) {
        case API_DX9:  return 4.5f;  // Night-rain street shot
        case API_DX11: return 5.0f;  // Arena duel shot
        case API_DX12: return 6.0f;  // Deferred PBR plaza shot
        case API_VK:   return 7.0f;  // Compute+cull citadel shot
        case API_GL:   return 6.5f;  // AZDO industrial bay shot
        default:       return 5.0f;
    }
}

struct Vec3 {
    float x, y, z;
};

inline Vec3 V3Add(Vec3 a, Vec3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 V3Sub(Vec3 a, Vec3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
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
    out[0] = x.x; out[1] = y.x; out[2]  = z.x; out[3]  = 0.0f;
    out[4] = x.y; out[5] = y.y; out[6]  = z.y; out[7]  = 0.0f;
    out[8] = x.z; out[9] = y.z; out[10] = z.z; out[11] = 0.0f;
    out[12] = -V3Dot(x, eye);
    out[13] = -V3Dot(y, eye);
    out[14] = -V3Dot(z, eye);
    out[15] = 1.0f;
}

inline void MatLookAtRH(Vec3 eye, Vec3 target, Vec3 up, float* out) {
    Vec3 z = V3Norm(V3Sub(eye, target));
    Vec3 x = V3Norm(V3Cross(up, z));
    Vec3 y = V3Cross(z, x);
    out[0] = x.x; out[1] = y.x; out[2]  = z.x; out[3]  = 0.0f;
    out[4] = x.y; out[5] = y.y; out[6]  = z.y; out[7]  = 0.0f;
    out[8] = x.z; out[9] = y.z; out[10] = z.z; out[11] = 0.0f;
    out[12] = -V3Dot(x, eye);
    out[13] = -V3Dot(y, eye);
    out[14] = -V3Dot(z, eye);
    out[15] = 1.0f;
}

inline void MatPerspGL(float fovY, float aspect, float zn, float zf, float* out) {
    std::memset(out, 0, 64);
    float f = 1.0f / std::tan(fovY * 0.5f);
    out[0] = f / aspect;
    out[5] = f;
    out[10] = (zf + zn) / (zn - zf);
    out[11] = -1.0f;
    out[14] = (2.0f * zf * zn) / (zn - zf);
}

inline void MatPerspVkLH(float fovY, float aspect, float zn, float zf, float* out) {
    std::memset(out, 0, 64);
    float ys = 1.0f / std::tan(fovY * 0.5f);
    float xs = ys / aspect;
    out[0] = xs;
    out[5] = -ys;
    out[10] = zf / (zf - zn);
    out[11] = 1.0f;
    out[14] = (-zn * zf) / (zf - zn);
}

inline void MatOrthoLH(float w, float h, float zn, float zf, float* out) {
    std::memset(out, 0, 64);
    out[0] = 2.0f / w;
    out[5] = 2.0f / h;
    out[10] = 1.0f / (zf - zn);
    out[14] = -zn / (zf - zn);
    out[15] = 1.0f;
}

struct GameVertex {
    float pos[3];
    float norm[3];
    float tan[3];
    float uv[2];
    float col[4]; // Custom per-vertex weight (anime shadow bias, track AO, damage mask)
};

// Material roles shared conceptually across the 5 real game architectures
enum GameMaterialSlot {
    GMAT_BASE_BC1   = 0, // Street asphalt / Arena stone / Plaza concrete / Citadel wall / Armored panel
    GMAT_ALPHA_BC3  = 1, // Vinyl+chainlink / Energy VFX / Foliage decal / Grate stencil / Warning grille
    GMAT_NORM_BC5   = 2, // Wet asphalt puddle / Cloth / G-Buffer normal / Wall normal / Deck normal
    GMAT_HDR_BC6H   = 3, // Twilight IBL / Plasma glow / Portal glow (empty for DX9/DX11)
    GMAT_HERO_BC7   = 4, // Car lacquer / Cel ramp LUT / PBR ORM / Clustered MegaTex / MegaTex PBR
    GMAT_SLOT_COUNT = 5
};

// Material slot that carries a given BC texture mode in the suite scenes; -1 when the mode has no slot.
inline int GameMaterialSlotForMode(TexMode mode) {
    switch (mode) {
        case MODE_BC1:  return GMAT_BASE_BC1;
        case MODE_BC3:  return GMAT_ALPHA_BC3;
        case MODE_BC5:  return GMAT_NORM_BC5;
        case MODE_BC6H: return GMAT_HDR_BC6H;
        case MODE_BC7:  return GMAT_HERO_BC7;
        default:        return -1;
    }
}

struct GameDrawBatch {
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    uint32_t materialSlot = 0; // GameMaterialSlot
    float model[16]{};
    float boundsCenter[3]{};
    float boundsRadius = 1.0f;
    float tint[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
    float param[4]{ 0.5f, 0.0f, 0.0f, 0.0f }; // x=roughness, y=metallic, z=emissive, w=flags(e.g. outline/fresnel/wet)
    bool outlineHull = false; // Inverted-hull outline extrusion pass
    bool alphaCutout = false; // Transparent / alpha-tested pass (decals, chainlink, energy VFX, foliage)
    bool heroPass = false;
};

struct GameWorldCamera {
    float eye[3]{};
    float target[3]{};
    float up[3]{ 0.0f, 1.0f, 0.0f };
    float fovY = 0.85f;
};

struct GameWorldLights {
    float sunDir[4]{};
    float sunCol[4]{};
    float keyLightPos[4]{};
    float keyLightCol[4]{};
    float rimLightPos[4]{};
    float rimLightCol[4]{};
    float fogAndPost[4]{}; // x=fogDensity, y=bloomStrength, z=gradeIntensity, w=exposure
    float fogColor[4]{};
};

struct GameWorldBundle {
    GraphicsApi api = API_DX11;
    std::vector<GameVertex> vertices;
    std::vector<uint16_t> indices;
    std::vector<GameDrawBatch> draws;
};

// Build deterministic procedural 3D world mesh + instanced batches for the specified graphics API game engine
GameWorldBundle BuildGameWorldGeometry(GraphicsApi api, float timeSec = 0.0f, uint32_t seed = kDefaultGameSeed);

// Evaluate dynamic camera & lighting per game at deterministic timeSec
void EvaluateGameCameraAndLights(GraphicsApi api, float timeSec, GameWorldCamera& outCam, GameWorldLights& outLights);

// Build procedural material RGBA8 textures (albedo/color, tangent normal, optional HDR RGB float buffer for BC6H, optional 2D cubemap face)
void BuildGameMaterialTextures(GraphicsApi api,
                               GameMaterialSlot slot,
                               int texSize,
                               uint32_t seed,
                               std::vector<uint8_t>& outColorRgba,
                               std::vector<uint8_t>& outNormalRgba,
                               std::vector<float>* outHdrRgbaFloat = nullptr);

// Procedural 6-face night-street environment cubemap (for Fresnel reflection)
void BuildNightStreetCubemapFace(int faceIdx, int size, std::vector<uint8_t>& outRgba);

// 2D cel-shading step ramp LUT (encoded via BC7 or RGBA8 reference)
void BuildCelRampLut(int size, std::vector<uint8_t>& outRgba);

} // namespace bcn
