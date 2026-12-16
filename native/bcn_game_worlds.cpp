// bcn_game_worlds.cpp — Pure C++17 Deterministic 3D Game Worlds, Materials & Camera Evaluation
#include "bcn_game_worlds.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bcn {

static inline float Clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static inline uint32_t HashU32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static inline float Noise2D(int x, int y, uint32_t seed) {
    uint32_t h = HashU32((uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed);
    return (float)(h & 0xFFFFu) / 65535.0f;
}

static inline float SmoothNoise2D(float x, float y, uint32_t seed) {
    int xi = (int)std::floor(x);
    int yi = (int)std::floor(y);
    float xf = x - (float)xi;
    float yf = y - (float)yi;
    float u = xf * xf * (3.0f - 2.0f * xf);
    float v = yf * yf * (3.0f - 2.0f * yf);
    float a = Noise2D(xi, yi, seed);
    float b = Noise2D(xi + 1, yi, seed);
    float c = Noise2D(xi, yi + 1, seed);
    float d = Noise2D(xi + 1, yi + 1, seed);
    return (a * (1.0f - u) + b * u) * (1.0f - v) + (c * (1.0f - u) + d * u) * v;
}

static void AppendBox(GameWorldBundle& dst,
                      float cx, float cy, float cz,
                      float hx, float hy, float hz,
                      float uvScaleU, float uvScaleV,
                      float cr, float cg, float cb, float ca,
                      uint32_t* outFirstIndex, uint32_t* outIndexCount) {
    struct FaceDef {
        float n[3];
        float t[3];
        float p[4][3];
    };
    const FaceDef faces[6] = {
        { { 0, 0,-1}, { 1, 0, 0}, { {-hx,-hy,-hz}, {-hx, hy,-hz}, { hx, hy,-hz}, { hx,-hy,-hz} } },
        { { 0, 0, 1}, {-1, 0, 0}, { { hx,-hy, hz}, { hx, hy, hz}, {-hx, hy, hz}, {-hx,-hy, hz} } },
        { {-1, 0, 0}, { 0, 0,-1}, { {-hx,-hy, hz}, {-hx, hy, hz}, {-hx, hy,-hz}, {-hx,-hy,-hz} } },
        { { 1, 0, 0}, { 0, 0, 1}, { { hx,-hy,-hz}, { hx, hy,-hz}, { hx, hy, hz}, { hx,-hy, hz} } },
        { { 0, 1, 0}, { 1, 0, 0}, { {-hx, hy,-hz}, {-hx, hy, hz}, { hx, hy, hz}, { hx, hy,-hz} } },
        { { 0,-1, 0}, { 1, 0, 0}, { {-hx,-hy, hz}, {-hx,-hy,-hz}, { hx,-hy,-hz}, { hx,-hy, hz} } }
    };
    const float uvs[4][2] = { {0, uvScaleV}, {0, 0}, {uvScaleU, 0}, {uvScaleU, uvScaleV} };
    uint32_t firstIdx = (uint32_t)dst.indices.size();
    for (int f = 0; f < 6; f++) {
        uint16_t base = (uint16_t)dst.vertices.size();
        for (int k = 0; k < 4; k++) {
            GameVertex v{};
            v.pos[0] = cx + faces[f].p[k][0];
            v.pos[1] = cy + faces[f].p[k][1];
            v.pos[2] = cz + faces[f].p[k][2];
            v.norm[0] = faces[f].n[0]; v.norm[1] = faces[f].n[1]; v.norm[2] = faces[f].n[2];
            v.tan[0]  = faces[f].t[0]; v.tan[1]  = faces[f].t[1]; v.tan[2]  = faces[f].t[2];
            v.uv[0]   = uvs[k][0];     v.uv[1]   = uvs[k][1];
            v.col[0]  = cr; v.col[1] = cg; v.col[2] = cb; v.col[3] = ca;
            dst.vertices.push_back(v);
        }
        dst.indices.push_back(base + 0); dst.indices.push_back(base + 1); dst.indices.push_back(base + 2);
        dst.indices.push_back(base + 0); dst.indices.push_back(base + 2); dst.indices.push_back(base + 3);
    }
    *outFirstIndex = firstIdx;
    *outIndexCount = (uint32_t)dst.indices.size() - firstIdx;
}

static void AppendQuad(GameWorldBundle& dst,
                       Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3,
                       Vec3 normal, Vec3 tangent,
                       float uvU, float uvV,
                       float cr, float cg, float cb, float ca,
                       uint32_t* outFirstIndex, uint32_t* outIndexCount) {
    uint32_t firstIdx = (uint32_t)dst.indices.size();
    uint16_t base = (uint16_t)dst.vertices.size();
    Vec3 pts[4] = { p0, p1, p2, p3 };
    float uvs[4][2] = { {0, uvV}, {0, 0}, {uvU, 0}, {uvU, uvV} };
    for (int k = 0; k < 4; k++) {
        GameVertex v{};
        v.pos[0] = pts[k].x; v.pos[1] = pts[k].y; v.pos[2] = pts[k].z;
        v.norm[0] = normal.x; v.norm[1] = normal.y; v.norm[2] = normal.z;
        v.tan[0] = tangent.x; v.tan[1] = tangent.y; v.tan[2] = tangent.z;
        v.uv[0] = uvs[k][0]; v.uv[1] = uvs[k][1];
        v.col[0] = cr; v.col[1] = cg; v.col[2] = cb; v.col[3] = ca;
        dst.vertices.push_back(v);
    }
    dst.indices.push_back(base + 0); dst.indices.push_back(base + 1); dst.indices.push_back(base + 2);
    dst.indices.push_back(base + 0); dst.indices.push_back(base + 2); dst.indices.push_back(base + 3);
    *outFirstIndex = firstIdx;
    *outIndexCount = 6u;
}

static void AppendSphere(GameWorldBundle& dst,
                         float cx, float cy, float cz, float radius,
                         int segU, int segV,
                         float cr, float cg, float cb, float ca,
                         uint32_t* outFirstIndex, uint32_t* outIndexCount) {
    uint32_t firstIdx = (uint32_t)dst.indices.size();
    uint16_t base = (uint16_t)dst.vertices.size();
    const float pi = 3.14159265359f;
    for (int iv = 0; iv <= segV; iv++) {
        float vFrac = (float)iv / (float)segV;
        float phi = vFrac * pi;
        float sp = std::sin(phi), cp = std::cos(phi);
        for (int iu = 0; iu <= segU; iu++) {
            float uFrac = (float)iu / (float)segU;
            float theta = uFrac * 2.0f * pi;
            float st = std::sin(theta), ct = std::cos(theta);
            float nx = sp * ct;
            float ny = cp;
            float nz = sp * st;
            GameVertex v{};
            v.pos[0] = cx + nx * radius;
            v.pos[1] = cy + ny * radius;
            v.pos[2] = cz + nz * radius;
            v.norm[0] = nx; v.norm[1] = ny; v.norm[2] = nz;
            v.tan[0] = -st; v.tan[1] = 0.0f; v.tan[2] = ct;
            v.uv[0] = uFrac; v.uv[1] = vFrac;
            v.col[0] = cr; v.col[1] = cg; v.col[2] = cb; v.col[3] = ca;
            dst.vertices.push_back(v);
        }
    }
    int rowStride = segU + 1;
    for (int iv = 0; iv < segV; iv++) {
        for (int iu = 0; iu < segU; iu++) {
            uint16_t a = (uint16_t)(base + iv * rowStride + iu);
            uint16_t b = (uint16_t)(a + 1);
            uint16_t c = (uint16_t)(a + rowStride);
            uint16_t d = (uint16_t)(c + 1);
            dst.indices.push_back(a); dst.indices.push_back(c); dst.indices.push_back(b);
            dst.indices.push_back(b); dst.indices.push_back(c); dst.indices.push_back(d);
        }
    }
    *outFirstIndex = firstIdx;
    *outIndexCount = (uint32_t)dst.indices.size() - firstIdx;
}

static GameDrawBatch MakeBatch(uint32_t firstIndex, uint32_t indexCount,
                               GameMaterialSlot slot,
                               float tx, float ty, float tz,
                               float rx, float ry, float rz,
                               float sx, float sy, float sz,
                               float boundsRadius,
                               float tr, float tg, float tb, float ta,
                               float rough, float metal, float emis, float flags,
                               bool outline = false, bool alpha = false, bool hero = false) {
    GameDrawBatch b{};
    b.firstIndex = firstIndex;
    b.indexCount = indexCount;
    b.materialSlot = (uint32_t)slot;
    MatTRS(tx, ty, tz, rx, ry, rz, sx, sy, sz, b.model);
    b.boundsCenter[0] = tx;
    b.boundsCenter[1] = ty;
    b.boundsCenter[2] = tz;
    b.boundsRadius = boundsRadius;
    b.tint[0] = tr; b.tint[1] = tg; b.tint[2] = tb; b.tint[3] = ta;
    b.param[0] = rough; b.param[1] = metal; b.param[2] = emis; b.param[3] = flags;
    b.outlineHull = outline;
    b.alphaCutout = alpha;
    b.heroPass = hero;
    return b;
}

GameWorldBundle BuildGameWorldGeometry(GraphicsApi api, float timeSec, uint32_t /*seed*/) {
    GameWorldBundle b{};
    b.api = api;

    uint32_t fIdx = 0, iCnt = 0;

    if (api == API_DX9) {
        // Need for Speed: Most Wanted (2005) — Rockport Wet Night Street + Tuner Coupe
        AppendQuad(b, { -5.0f, 0.0f, -12.0f }, { -5.0f, 0.0f, 12.0f },
                      {  5.0f, 0.0f,  12.0f }, {  5.0f, 0.0f, -12.0f },
                      { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 2.0f, 6.0f,
                      0.9f, 0.85f, 0.78f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1,
                                    0, 0, 0, 0, 0, 0, 1, 1, 1, 13.0f,
                                    1.0f, 0.96f, 0.88f, 1.0f,
                                    0.45f, 0.10f, 0.0f, 0.8f)); // Asphalt wet reflections

        // Wet puddle sheen strip down racing line (BC5 normal map)
        AppendQuad(b, { -2.4f, 0.015f, -10.0f }, { -2.4f, 0.015f, 10.0f },
                      {  2.4f, 0.015f,  10.0f }, {  2.4f, 0.015f, -10.0f },
                      { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 2.0f, 5.0f,
                      0.8f, 0.85f, 0.95f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_NORM_BC5,
                                    0, 0, 0, 0, 0, 0, 1, 1, 1, 11.0f,
                                    0.95f, 0.92f, 0.85f, 1.0f,
                                    0.12f, 0.25f, 0.0f, 1.0f)); // Wet puddle

        // Rockport side barriers + streetlamps (4 lamp poles)
        AppendBox(b, 0, 0.38f, 0, 0.28f, 0.38f, 11.5f, 1.0f, 8.0f,
                  0.85f, 0.82f, 0.75f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1, -4.6f, 0, 0, 0, 0, 0, 1, 1, 1, 12.0f,
                                    0.95f, 0.88f, 0.75f, 1.0f, 0.65f, 0.2f, 0.0f, 0.0f));
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1,  4.6f, 0, 0, 0, 0, 0, 1, 1, 1, 12.0f,
                                    0.95f, 0.88f, 0.75f, 1.0f, 0.65f, 0.2f, 0.0f, 0.0f));

        // Chainlink / vinyl fence overlay panels (BC3 alpha)
        AppendBox(b, 0, 1.05f, 0, 0.04f, 0.65f, 8.5f, 6.0f, 1.0f,
                  1.0f, 0.95f, 0.85f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_ALPHA_BC3, -4.55f, 0.0f, 0.0f, 0, 0, 0, 1, 1, 1, 9.0f,
                                    1.0f, 0.96f, 0.88f, 1.0f, 0.35f, 0.45f, 0.15f, 0.0f,
                                    false, true, false));
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_ALPHA_BC3,  4.55f, 0.0f, 0.0f, 0, 0, 0, 1, 1, 1, 9.0f,
                                    1.0f, 0.96f, 0.88f, 1.0f, 0.35f, 0.45f, 0.15f, 0.0f,
                                    false, true, false));

        // Hero M3-inspired Street Racer Coupe: lower chassis + cabin + rear GT wing + glowing taillights
        const float driftYaw = std::sin(timeSec * 0.7f) * 0.08f;
        AppendBox(b, 0, 0.55f, 0, 0.95f, 0.35f, 2.05f, 1.0f, 1.0f,
                  1.0f, 1.0f, 1.0f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1,
                                    0, 0.02f, 0, 0, driftYaw, 0, 1, 1, 1, 2.5f,
                                    0.18f, 0.42f, 0.92f, 1.0f,
                                    0.10f, 0.90f, 0.05f, 1.0f,
                                    false, false, true)); // Metallic cobalt lacquer + cubemap Fresnel

        AppendBox(b, 0, 1.02f, -0.18f, 0.72f, 0.24f, 0.95f, 1.0f, 1.0f,
                  1.0f, 1.0f, 1.0f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_ALPHA_BC3,
                                    0, 0.02f, 0, 0, driftYaw, 0, 1, 1, 1, 1.4f,
                                    0.85f, 0.90f, 0.98f, 1.0f,
                                    0.06f, 0.95f, 0.18f, 1.0f,
                                    false, false, true)); // Vinyl stripes + tinted glass + gloss

        // Spoiler & golden Rockport streetlamps
        AppendBox(b, 0, 1.08f, -1.85f, 0.98f, 0.06f, 0.22f, 1.0f, 1.0f,
                  1.0f, 0.9f, 0.7f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1,
                                    0, 0.02f, 0, 0, driftYaw, 0, 1, 1, 1, 1.2f,
                                    0.12f, 0.14f, 0.18f, 1.0f, 0.15f, 0.85f, 0.0f, 1.0f));

        AppendBox(b, 0, 3.8f, 0, 0.22f, 0.12f, 0.52f, 1.0f, 1.0f,
                  1.0f, 0.85f, 0.45f, 1.0f, &fIdx, &iCnt);
        for (int s = -1; s <= 1; s += 2) {
            b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1,
                                        (float)s * 3.8f, 0.0f, 3.8f, 0, 0, 0, 1, 1, 1, 1.0f,
                                        1.0f, 0.78f, 0.35f, 1.0f, 0.2f, 0.1f, 2.2f, 0.0f));
            b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1,
                                        (float)s * 3.8f, 0.0f, -4.2f, 0, 0, 0, 1, 1, 1, 1.0f,
                                        1.0f, 0.78f, 0.35f, 1.0f, 0.2f, 0.1f, 2.2f, 0.0f));
        }
    } else if (api == API_DX11) {
        // Naruto Shippuden: Ultimate Ninja Storm 3 Full Burst — CC2 Arena + Shinobi + Inverted-Hull Outline + Rasengan
        AppendQuad(b, { -7.0f, 0.0f, -7.0f }, { -7.0f, 0.0f, 7.0f },
                      {  7.0f, 0.0f,  7.0f }, {  7.0f, 0.0f, -7.0f },
                      { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 3.0f, 3.0f,
                      0.95f, 0.90f, 0.82f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1,
                                    0, 0, 0, 0, 0, 0, 1, 1, 1, 10.0f,
                                    0.92f, 0.88f, 0.78f, 1.0f,
                                    0.65f, 0.05f, 0.0f, 0.0f)); // Valley of the End arena stone

        // Cracked arena monolith pillars
        AppendBox(b, 0, 1.8f, 0, 0.65f, 1.8f, 0.65f, 1.0f, 2.0f,
                  0.9f, 0.88f, 0.85f, 1.0f, &fIdx, &iCnt);
        const float px[4] = { -4.4f, 4.4f, -4.0f, 4.0f };
        const float pz[4] = {  3.8f, 3.8f, -3.5f, -3.5f };
        for (int p = 0; p < 4; p++) {
            b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1,
                                        px[p], 0.0f, pz[p], 0, 0.4f * (float)p, 0, 1, 1, 1, 2.2f,
                                        0.85f, 0.82f, 0.78f, 1.0f, 0.75f, 0.0f, 0.0f, 0.0f));
        }

        // Shinobi hero body (torso + flowing cloak + head) -> normal pass + inverted-hull ink outline pass!
        const float sway = std::sin(timeSec * 1.4f) * 0.12f;
        AppendSphere(b, 0.0f, 1.35f, 0.0f, 0.68f, 14, 10,
                     1.0f, 0.65f, 0.20f, 1.0f, &fIdx, &iCnt); // stylized shinobi form (smoothed normals!)
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_HERO_BC7,
                                    0, 0, 0, 0, sway, 0, 1.0f, 1.45f, 0.92f, 1.3f,
                                    1.0f, 0.56f, 0.16f, 1.0f,
                                    0.40f, 0.05f, 0.05f, 1.0f,
                                    false, false, true)); // Main cel-shaded character
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_HERO_BC7,
                                    0, 0, 0, 0, sway, 0, 1.0f, 1.45f, 0.92f, 1.3f,
                                    0.05f, 0.04f, 0.06f, 1.0f,
                                    0.0f, 0.0f, 0.0f, 1.0f,
                                    true, false, true)); // Inverted-hull ink outline!

        // Cloth scarf/cape mesh (BC5 cloth normal map)
        AppendBox(b, 0.0f, 1.15f, -0.58f, 0.52f, 0.68f, 0.10f, 1.0f, 1.0f,
                  1.0f, 0.35f, 0.15f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_NORM_BC5,
                                    0, 0, 0, 0.18f, sway, 0, 1, 1, 1, 1.0f,
                                    0.92f, 0.28f, 0.16f, 1.0f,
                                    0.55f, 0.0f, 0.05f, 1.0f));
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_NORM_BC5,
                                    0, 0, 0, 0.18f, sway, 0, 1, 1, 1, 1.0f,
                                    0.05f, 0.04f, 0.06f, 1.0f,
                                    0.0f, 0.0f, 0.0f, 1.0f,
                                    true, false, false));

        // Rasengan chakra orb + alpha wind slash cards (BC3 VFX + bloom emissive)
        AppendSphere(b, 0.85f, 1.38f, 0.65f, 0.42f, 12, 8,
                     0.35f, 0.85f, 1.0f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_ALPHA_BC3,
                                    0, 0, 0, 0, timeSec * 1.8f, 0, 1, 1, 1, 0.7f,
                                    0.32f, 0.82f, 1.0f, 1.0f,
                                    0.15f, 0.0f, 2.4f, 1.0f,
                                    false, true, true));

        // Swirling chakra ground ring card
        AppendQuad(b, { -1.9f, 0.05f, -1.9f }, { -1.9f, 0.05f, 1.9f },
                      {  1.9f, 0.05f,  1.9f }, {  1.9f, 0.05f, -1.9f },
                      { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 1.0f, 1.0f,
                      0.4f, 0.85f, 1.0f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_ALPHA_BC3,
                                    0, 0, 0, 0, -timeSec * 0.6f, 0, 1, 1, 1, 2.6f,
                                    0.45f, 0.88f, 1.0f, 1.0f,
                                    0.2f, 0.0f, 1.8f, 1.0f,
                                    false, true, false));
    } else if (api == API_DX12) {
        // Modern AAA Engine (UE5/Cyberpunk/Frostbite) — Cyber-Megastructure Plaza (42 instances for GPU culling)
        AppendQuad(b, { -9.0f, 0.0f, -9.0f }, { -9.0f, 0.0f, 9.0f },
                      {  9.0f, 0.0f,  9.0f }, {  9.0f, 0.0f, -9.0f },
                      { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 4.0f, 4.0f,
                      0.9f, 0.9f, 0.95f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_NORM_BC5,
                                    0, 0, 0, 0, 0, 0, 1, 1, 1, 13.0f,
                                    0.78f, 0.82f, 0.88f, 1.0f,
                                    0.24f, 0.65f, 0.0f, 0.0f));

        // Central AAA Chrome & PBR Hero Artifact (BC7 ORM + BC6H IBL reflections)
        AppendSphere(b, 0.0f, 1.65f, 0.0f, 1.15f, 18, 12,
                     1.0f, 1.0f, 1.0f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_HERO_BC7,
                                    0, 0, 0, 0, timeSec * 0.35f, 0, 1, 1, 1, 1.4f,
                                    0.94f, 0.92f, 0.90f, 1.0f,
                                    0.18f, 0.92f, 0.15f, 1.0f,
                                    false, false, true));

        // HDR Twilight Sky Beacon Crown (BC6H HDR emissive/reflection showcase)
        AppendBox(b, 0.0f, 3.65f, 0.0f, 1.4f, 0.28f, 1.4f, 1.0f, 1.0f,
                  1.0f, 0.95f, 0.9f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_HDR_BC6H,
                                    0, 0, 0, 0, -timeSec * 0.25f, 0, 1, 1, 1, 2.2f,
                                    1.0f, 0.95f, 0.92f, 1.0f,
                                    0.12f, 0.85f, 1.85f, 1.0f));

        // Grid of 24 instanced brutalist megastructure pylons (BC1 + BC7) -> genuine GPU culling fodder
        AppendBox(b, 0, 1.6f, 0, 0.42f, 1.6f, 0.42f, 1.0f, 3.0f,
                  0.9f, 0.92f, 0.96f, 1.0f, &fIdx, &iCnt);
        for (int iz = -2; iz <= 2; iz++) {
            for (int ix = -2; ix <= 2; ix++) {
                if (std::abs(ix) <= 1 && std::abs(iz) <= 1) continue;
                GameMaterialSlot s = ((ix + iz) & 1) ? GMAT_BASE_BC1 : GMAT_HERO_BC7;
                float hScale = 0.7f + 0.35f * (float)((std::abs(ix) + std::abs(iz)) % 3);
                b.draws.push_back(MakeBatch(fIdx, iCnt, s,
                                            (float)ix * 2.8f, 0.0f, (float)iz * 2.8f,
                                            0, 0.15f * (float)ix, 0, 1.0f, hScale, 1.0f, 2.4f,
                                            0.84f, 0.88f, 0.95f, 1.0f,
                                            0.38f, 0.55f, 0.12f, 0.0f));
            }
        }

        // Perforated metallic foliage / cyber-grille panels (BC3 alpha cutout)
        AppendBox(b, 0, 0.95f, 0, 0.85f, 0.95f, 0.05f, 2.0f, 2.0f,
                  0.85f, 1.0f, 0.88f, 1.0f, &fIdx, &iCnt);
        for (int k = 0; k < 4; k++) {
            float ang = (float)k * 1.5707963f + 0.7854f;
            b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_ALPHA_BC3,
                                        std::cos(ang) * 3.4f, 0.0f, std::sin(ang) * 3.4f,
                                        0, ang, 0, 1, 1, 1, 1.5f,
                                        0.85f, 1.0f, 0.90f, 1.0f,
                                        0.32f, 0.25f, 0.10f, 0.0f,
                                        false, true, false));
        }
    } else if (api == API_VK) {
        // DOOM Eternal (id Tech 7) — Hell-Forged Foundry Citadel (Clustered Forward PBR + MegaTexture)
        AppendQuad(b, { -8.5f, 0.0f, -8.5f }, { -8.5f, 0.0f, 8.5f },
                      {  8.5f, 0.0f,  8.5f }, {  8.5f, 0.0f, -8.5f },
                      { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 4.0f, 4.0f,
                      0.85f, 0.80f, 0.78f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_NORM_BC5,
                                    0, 0, 0, 0, 0, 0, 1, 1, 1, 12.5f,
                                    0.85f, 0.82f, 0.80f, 1.0f,
                                    0.32f, 0.60f, 0.08f, 0.0f));

        // Central Argent Crux Reactor Core (BC6H HDR plasma + BC7 forged MegaTexture ring)
        AppendSphere(b, 0.0f, 1.55f, 0.0f, 0.88f, 16, 12,
                     1.0f, 0.45f, 0.20f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_HDR_BC6H,
                                    0, 0, 0, 0, timeSec * 0.9f, 0, 1, 1, 1, 1.2f,
                                    1.0f, 0.45f, 0.22f, 1.0f,
                                    0.10f, 0.20f, 2.8f, 1.0f,
                                    false, false, true));

        AppendBox(b, 0.0f, 0.55f, 0.0f, 1.75f, 0.55f, 1.75f, 2.0f, 1.0f,
                  0.95f, 0.88f, 0.85f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_HERO_BC7,
                                    0, 0, 0, 0, 0.0f, 0, 1, 1, 1, 2.5f,
                                    0.92f, 0.88f, 0.84f, 1.0f,
                                    0.28f, 0.80f, 0.22f, 0.0f,
                                    false, false, true));

        // Obsidian Forge Pillars (8 radial columns, BC1 citadel wall tiles)
        AppendBox(b, 0, 2.1f, 0, 0.52f, 2.1f, 0.52f, 1.0f, 3.0f,
                  0.8f, 0.78f, 0.78f, 1.0f, &fIdx, &iCnt);
        for (int k = 0; k < 8; k++) {
            float a = (float)k * (3.14159265f * 0.25f);
            b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1,
                                        std::cos(a) * 4.8f, 0.0f, std::sin(a) * 4.8f,
                                        0, -a, 0, 1, 1, 1, 2.5f,
                                        0.86f, 0.82f, 0.80f, 1.0f,
                                        0.52f, 0.45f, 0.15f, 0.0f));
        }

        // Industrial Forge Catwalk Grates (BC3 alpha)
        AppendBox(b, 0, 1.15f, 0, 1.25f, 0.75f, 0.06f, 2.0f, 1.5f,
                  0.95f, 0.90f, 0.85f, 1.0f, &fIdx, &iCnt);
        for (int k = 0; k < 4; k++) {
            float a = (float)k * 1.5707963f + 0.35f;
            b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_ALPHA_BC3,
                                        std::cos(a) * 3.1f, 0.0f, std::sin(a) * 3.1f,
                                        0, a, 0, 1, 1, 1, 1.6f,
                                        0.95f, 0.92f, 0.88f, 1.0f,
                                        0.35f, 0.70f, 0.10f, 0.0f,
                                        false, true, false));
        }
    } else {
        // DOOM (2016) (id Tech 6 AZDO) — UAC Mars Hell-Gate Industrial Bay (Multi-Draw Indirect + MegaTexture)
        AppendQuad(b, { -8.0f, 0.0f, -8.0f }, { -8.0f, 0.0f, 8.0f },
                      {  8.0f, 0.0f,  8.0f }, {  8.0f, 0.0f, -8.0f },
                      { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 4.0f, 4.0f,
                      0.85f, 0.88f, 0.92f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_NORM_BC5,
                                    0, 0, 0, 0, 0, 0, 1, 1, 1, 12.0f,
                                    0.86f, 0.88f, 0.92f, 1.0f,
                                    0.30f, 0.75f, 0.05f, 0.0f));

        // UAC Gore-Nest Pedestal + Armor Vault (BC7 BPTC MegaTexture page)
        AppendBox(b, 0, 0.75f, 0, 1.45f, 0.75f, 1.45f, 1.5f, 1.0f,
                  0.92f, 0.95f, 0.95f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_HERO_BC7,
                                    0, 0, 0, 0, 0.2f, 0, 1, 1, 1, 2.2f,
                                    0.95f, 0.96f, 0.98f, 1.0f,
                                    0.22f, 0.88f, 0.12f, 0.0f,
                                    false, false, true));

        // Mars Hell-Portal HDR Core (BC6H BPTC_UF16)
        AppendSphere(b, 0.0f, 2.05f, 0.0f, 0.82f, 16, 12,
                     1.0f, 0.55f, 0.25f, 1.0f, &fIdx, &iCnt);
        b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_HDR_BC6H,
                                    0, 0, 0, 0, -timeSec * 0.85f, 0, 1, 1, 1, 1.1f,
                                    1.0f, 0.52f, 0.24f, 1.0f,
                                    0.12f, 0.15f, 2.6f, 1.0f,
                                    false, false, true));

        // 12 Armored UAC Bulkheads (BC1 S3TC)
        AppendBox(b, 0, 1.75f, 0, 0.60f, 1.75f, 0.45f, 1.0f, 2.0f,
                  0.85f, 0.88f, 0.92f, 1.0f, &fIdx, &iCnt);
        for (int k = 0; k < 12; k++) {
            float a = (float)k * (2.0f * 3.14159265f / 12.0f);
            b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_BASE_BC1,
                                        std::cos(a) * 5.2f, 0.0f, std::sin(a) * 5.2f,
                                        0, -a, 0, 1, 1, 1, 2.2f,
                                        0.84f, 0.88f, 0.92f, 1.0f,
                                        0.42f, 0.70f, 0.04f, 0.0f));
        }

        // UAC Laser Warning Grilles (BC3 S3TC DXT5)
        AppendBox(b, 0, 1.05f, 0, 1.15f, 0.80f, 0.06f, 2.0f, 1.5f,
                  1.0f, 0.92f, 0.82f, 1.0f, &fIdx, &iCnt);
        for (int k = 0; k < 4; k++) {
            float a = (float)k * 1.5707963f + 0.52f;
            b.draws.push_back(MakeBatch(fIdx, iCnt, GMAT_ALPHA_BC3,
                                        std::cos(a) * 3.0f, 0.0f, std::sin(a) * 3.0f,
                                        0, a, 0, 1, 1, 1, 1.5f,
                                        1.0f, 0.92f, 0.82f, 1.0f,
                                        0.30f, 0.65f, 0.14f, 0.0f,
                                        false, true, false));
        }
    }
    return b;
}

void EvaluateGameCameraAndLights(GraphicsApi api, float timeSec, GameWorldCamera& outCam, GameWorldLights& outLights) {
    float orbitAng = (timeSec / kGameLoopSeconds) * 2.0f * 3.14159265f;
    if (api == API_DX9) {
        // Low dramatic NFS Most Wanted chase-quarter cam capturing wet asphalt reflections & car lacquer
        outCam.eye[0] = std::sin(orbitAng) * 4.1f;
        outCam.eye[1] = 1.65f + 0.25f * std::cos(orbitAng * 2.0f);
        outCam.eye[2] = -std::cos(orbitAng) * 4.4f;
        outCam.target[0] = 0.0f; outCam.target[1] = 0.72f; outCam.target[2] = 0.0f;
        outCam.fovY = 0.92f;

        outLights.sunDir[0] = -0.35f; outLights.sunDir[1] = 0.65f; outLights.sunDir[2] = 0.55f; outLights.sunDir[3] = 0.0f;
        outLights.sunCol[0] = 1.25f;  outLights.sunCol[1] = 0.94f; outLights.sunCol[2] = 0.52f; outLights.sunCol[3] = 1.0f; // Golden Rockport sepia tint
        outLights.keyLightPos[0] = 3.2f; outLights.keyLightPos[1] = 3.6f; outLights.keyLightPos[2] = 3.2f; outLights.keyLightPos[3] = 1.0f;
        outLights.keyLightCol[0] = 1.60f; outLights.keyLightCol[1] = 1.15f; outLights.keyLightCol[2] = 0.55f; outLights.keyLightCol[3] = 1.0f;
        outLights.rimLightPos[0] = -3.4f; outLights.rimLightPos[1] = 2.8f; outLights.rimLightPos[2] = -3.6f; outLights.rimLightPos[3] = 1.0f;
        outLights.rimLightCol[0] = 0.65f; outLights.rimLightCol[1] = 0.85f; outLights.rimLightCol[2] = 1.35f; outLights.rimLightCol[3] = 1.0f;
        outLights.fogAndPost[0] = 0.045f; outLights.fogAndPost[1] = 0.42f; outLights.fogAndPost[2] = 0.65f; outLights.fogAndPost[3] = 1.15f;
        outLights.fogColor[0] = 0.18f; outLights.fogColor[1] = 0.14f; outLights.fogColor[2] = 0.08f; outLights.fogColor[3] = 1.0f;
    } else if (api == API_DX11) {
        // Naruto Storm 3 heroic low anime action camera
        outCam.eye[0] = std::sin(orbitAng) * 4.5f;
        outCam.eye[1] = 1.95f;
        outCam.eye[2] = -std::cos(orbitAng) * 4.5f;
        outCam.target[0] = 0.25f; outCam.target[1] = 1.25f; outCam.target[2] = 0.1f;
        outCam.fovY = 0.84f;

        outLights.sunDir[0] = 0.45f; outLights.sunDir[1] = 0.80f; outLights.sunDir[2] = -0.38f; outLights.sunDir[3] = 0.0f;
        outLights.sunCol[0] = 1.25f; outLights.sunCol[1] = 1.18f; outLights.sunCol[2] = 1.05f; outLights.sunCol[3] = 1.0f;
        outLights.keyLightPos[0] = 0.85f; outLights.keyLightPos[1] = 1.45f; outLights.keyLightPos[2] = 0.85f; outLights.keyLightPos[3] = 1.0f;
        outLights.keyLightCol[0] = 0.40f; outLights.keyLightCol[1] = 1.25f; outLights.keyLightCol[2] = 1.85f; outLights.keyLightCol[3] = 1.0f; // Rasengan cyan bounce
        outLights.rimLightPos[0] = -2.5f; outLights.rimLightPos[1] = 2.6f; outLights.rimLightPos[2] = 2.8f; outLights.rimLightPos[3] = 1.0f;
        outLights.rimLightCol[0] = 1.45f; outLights.rimLightCol[1] = 0.85f; outLights.rimLightCol[2] = 0.40f; outLights.rimLightCol[3] = 1.0f;
        outLights.fogAndPost[0] = 0.025f; outLights.fogAndPost[1] = 0.36f; outLights.fogAndPost[2] = 0.40f; outLights.fogAndPost[3] = 1.10f;
        outLights.fogColor[0] = 0.22f; outLights.fogColor[1] = 0.30f; outLights.fogColor[2] = 0.42f; outLights.fogColor[3] = 1.0f;
    } else if (api == API_DX12) {
        // AAA Cyber-Plaza wide architectural sweep
        outCam.eye[0] = std::sin(orbitAng) * 5.6f;
        outCam.eye[1] = 2.55f + 0.35f * std::sin(orbitAng);
        outCam.eye[2] = -std::cos(orbitAng) * 5.6f;
        outCam.target[0] = 0.0f; outCam.target[1] = 1.45f; outCam.target[2] = 0.0f;
        outCam.fovY = 0.88f;

        outLights.sunDir[0] = -0.45f; outLights.sunDir[1] = 0.72f; outLights.sunDir[2] = 0.52f; outLights.sunDir[3] = 0.0f;
        outLights.sunCol[0] = 1.15f; outLights.sunCol[1] = 1.12f; outLights.sunCol[2] = 1.25f; outLights.sunCol[3] = 1.0f;
        outLights.keyLightPos[0] = 0.0f; outLights.keyLightPos[1] = 3.6f; outLights.keyLightPos[2] = 0.0f; outLights.keyLightPos[3] = 1.0f;
        outLights.keyLightCol[0] = 0.45f; outLights.keyLightCol[1] = 1.35f; outLights.keyLightCol[2] = 1.95f; outLights.keyLightCol[3] = 1.0f;
        outLights.rimLightPos[0] = 3.6f; outLights.rimLightPos[1] = 2.2f; outLights.rimLightPos[2] = -3.6f; outLights.rimLightPos[3] = 1.0f;
        outLights.rimLightCol[0] = 1.75f; outLights.rimLightCol[1] = 0.42f; outLights.rimLightCol[2] = 0.95f; outLights.rimLightCol[3] = 1.0f;
        outLights.fogAndPost[0] = 0.032f; outLights.fogAndPost[1] = 0.45f; outLights.fogAndPost[2] = 0.55f; outLights.fogAndPost[3] = 1.20f;
        outLights.fogColor[0] = 0.08f; outLights.fogColor[1] = 0.11f; outLights.fogColor[2] = 0.18f; outLights.fogColor[3] = 1.0f;
    } else if (api == API_VK) {
        // DOOM Eternal id Tech 7 high-contrast Argent Foundry camera
        outCam.eye[0] = std::sin(orbitAng) * 5.2f;
        outCam.eye[1] = 2.35f;
        outCam.eye[2] = -std::cos(orbitAng) * 5.2f;
        outCam.target[0] = 0.0f; outCam.target[1] = 1.35f; outCam.target[2] = 0.0f;
        outCam.fovY = 0.92f;

        outLights.sunDir[0] = 0.35f; outLights.sunDir[1] = 0.78f; outLights.sunDir[2] = 0.52f; outLights.sunDir[3] = 0.0f;
        outLights.sunCol[0] = 1.30f; outLights.sunCol[1] = 0.85f; outLights.sunCol[2] = 0.65f; outLights.sunCol[3] = 1.0f;
        outLights.keyLightPos[0] = 0.0f; outLights.keyLightPos[1] = 1.85f; outLights.keyLightPos[2] = 0.0f; outLights.keyLightPos[3] = 1.0f;
        outLights.keyLightCol[0] = 2.10f; outLights.keyLightCol[1] = 0.55f; outLights.keyLightCol[2] = 0.25f; outLights.keyLightCol[3] = 1.0f;
        outLights.rimLightPos[0] = -3.8f; outLights.rimLightPos[1] = 2.5f; outLights.rimLightPos[2] = 2.8f; outLights.rimLightPos[3] = 1.0f;
        outLights.rimLightCol[0] = 0.45f; outLights.rimLightCol[1] = 1.15f; outLights.rimLightCol[2] = 1.65f; outLights.rimLightCol[3] = 1.0f;
        outLights.fogAndPost[0] = 0.040f; outLights.fogAndPost[1] = 0.50f; outLights.fogAndPost[2] = 0.55f; outLights.fogAndPost[3] = 1.25f;
        outLights.fogColor[0] = 0.14f; outLights.fogColor[1] = 0.06f; outLights.fogColor[2] = 0.05f; outLights.fogColor[3] = 1.0f;
    } else {
        // DOOM (2016) UAC Mars Hell-Gate camera
        outCam.eye[0] = std::sin(orbitAng) * 5.0f;
        outCam.eye[1] = 2.40f;
        outCam.eye[2] = -std::cos(orbitAng) * 5.0f;
        outCam.target[0] = 0.0f; outCam.target[1] = 1.40f; outCam.target[2] = 0.0f;
        outCam.fovY = 0.90f;

        outLights.sunDir[0] = -0.40f; outLights.sunDir[1] = 0.80f; outLights.sunDir[2] = -0.44f; outLights.sunDir[3] = 0.0f;
        outLights.sunCol[0] = 1.15f; outLights.sunCol[1] = 1.05f; outLights.sunCol[2] = 0.95f; outLights.sunCol[3] = 1.0f;
        outLights.keyLightPos[0] = 0.0f; outLights.keyLightPos[1] = 2.15f; outLights.keyLightPos[2] = 0.0f; outLights.keyLightPos[3] = 1.0f;
        outLights.keyLightCol[0] = 2.05f; outLights.keyLightCol[1] = 0.72f; outLights.keyLightCol[2] = 0.22f; outLights.keyLightCol[3] = 1.0f;
        outLights.rimLightPos[0] = 3.5f; outLights.rimLightPos[1] = 2.8f; outLights.rimLightPos[2] = 3.2f; outLights.rimLightPos[3] = 1.0f;
        outLights.rimLightCol[0] = 0.55f; outLights.rimLightCol[1] = 0.92f; outLights.rimLightCol[2] = 1.35f; outLights.rimLightCol[3] = 1.0f;
        outLights.fogAndPost[0] = 0.036f; outLights.fogAndPost[1] = 0.45f; outLights.fogAndPost[2] = 0.50f; outLights.fogAndPost[3] = 1.18f;
        outLights.fogColor[0] = 0.16f; outLights.fogColor[1] = 0.09f; outLights.fogColor[2] = 0.06f; outLights.fogColor[3] = 1.0f;
    }
}

void BuildGameMaterialTextures(GraphicsApi api,
                               GameMaterialSlot slot,
                               int texSize,
                               uint32_t seed,
                               std::vector<uint8_t>& outColorRgba,
                               std::vector<uint8_t>& outNormalRgba,
                               std::vector<float>* outHdrRgbaFloat) {
    const int n = std::max(16, texSize);
    outColorRgba.resize((size_t)n * n * 4);
    outNormalRgba.resize((size_t)n * n * 4);
    if (outHdrRgbaFloat) outHdrRgbaFloat->resize((size_t)n * n * 4, 0.0f);

    std::vector<float> heightMap((size_t)n * n, 0.5f);
    uint32_t matSeed = seed ^ ((uint32_t)api * 0x9E3779B9u) ^ ((uint32_t)slot * 0x85EBCA6Bu);

    for (int y = 0; y < n; y++) {
        float v = (float)y / (float)n;
        for (int x = 0; x < n; x++) {
            float u = (float)x / (float)n;
            float fbm = SmoothNoise2D(u * 12.0f, v * 12.0f, matSeed) * 0.65f +
                        SmoothNoise2D(u * 32.0f, v * 32.0f, matSeed + 17u) * 0.35f;

            float r = 128.0f, g = 128.0f, b = 128.0f, a = 255.0f;
            float h = 0.5f;
            float hdrR = 0.5f, hdrG = 0.5f, hdrB = 0.5f;

            if (slot == GMAT_BASE_BC1) {
                if (api == API_DX9) {
                    // Wet asphalt grain + Rockport yellow/white lane stripe
                    bool stripe = (std::fabs(u - 0.5f) < 0.045f) && (std::fmod(v * 4.0f, 1.0f) < 0.65f);
                    float asp = 38.0f + fbm * 42.0f;
                    r = stripe ? 232.0f : asp;
                    g = stripe ? 186.0f : asp * 0.98f;
                    b = stripe ? 44.0f  : asp * 1.04f;
                    h = stripe ? 0.68f  : (0.25f + fbm * 0.50f);
                } else if (api == API_DX11) {
                    // Valley of the End chiseled stone masonry
                    float tx = std::fmod(u * 4.0f, 1.0f), ty = std::fmod(v * 4.0f, 1.0f);
                    bool crack = std::min(std::min(tx, 1.0f - tx), std::min(ty, 1.0f - ty)) < 0.055f;
                    float base = crack ? 64.0f : (132.0f + fbm * 48.0f);
                    r = base * 1.04f; g = base * 0.99f; b = base * 0.88f;
                    h = crack ? 0.15f : (0.55f + fbm * 0.35f);
                } else {
                    // Brutalist / Obsidian Citadel / UAC Armored Panels
                    float gx = std::fmod(u * 4.0f, 1.0f), gy = std::fmod(v * 4.0f, 1.0f);
                    bool seam = std::min(std::min(gx, 1.0f - gx), std::min(gy, 1.0f - gy)) < 0.04f;
                    float plate = seam ? 32.0f : (82.0f + fbm * 46.0f);
                    r = (api == API_VK) ? plate * 1.12f : plate * 0.92f;
                    g = plate * 0.96f;
                    b = (api == API_DX12 || api == API_GL) ? plate * 1.15f : plate * 0.90f;
                    h = seam ? 0.14f : (0.52f + fbm * 0.35f);
                }
            } else if (slot == GMAT_ALPHA_BC3) {
                if (api == API_DX9) {
                    // Vinyl decal & chainlink wire fence mask (alpha test / gloss)
                    float d1 = std::abs(std::fmod(u * 10.0f + v * 10.0f, 1.0f) - 0.5f);
                    float d2 = std::abs(std::fmod(u * 10.0f - v * 10.0f + 10.0f, 1.0f) - 0.5f);
                    bool wire = (d1 < 0.11f || d2 < 0.11f);
                    bool racingStripe = (u > 0.28f && u < 0.72f && v > 0.30f && v < 0.70f);
                    r = racingStripe ? 240.0f : (wire ? 185.0f : 32.0f);
                    g = racingStripe ? 210.0f : (wire ? 190.0f : 38.0f);
                    b = racingStripe ? 85.0f  : (wire ? 205.0f : 44.0f);
                    a = (wire || racingStripe) ? 242.0f : 36.0f;
                    h = wire ? 0.85f : 0.25f;
                } else if (api == API_DX11) {
                    // Naruto Rasengan chakra spiral & alpha slash
                    float cx = u - 0.5f, cy = v - 0.5f;
                    float dist = std::sqrt(cx * cx + cy * cy);
                    float ang = std::atan2(cy, cx);
                    float spiral = 0.5f + 0.5f * std::sin(ang * 5.0f + dist * 28.0f);
                    float mask = Clamp01(1.0f - dist * 2.0f);
                    r = 65.0f + spiral * 140.0f;
                    g = 185.0f + spiral * 65.0f;
                    b = 250.0f;
                    a = Clamp01(mask * (0.45f + 0.55f * spiral)) * 255.0f;
                    h = 0.4f + 0.5f * spiral;
                } else {
                    // Foliage cutout / Industrial grating stencil
                    float gx = std::fmod(u * 8.0f, 1.0f), gy = std::fmod(v * 8.0f, 1.0f);
                    bool hole = (gx > 0.22f && gx < 0.78f && gy > 0.22f && gy < 0.78f);
                    bool bar = !hole;
                    r = bar ? ((api == API_DX12) ? 72.0f : 168.0f) : 24.0f;
                    g = bar ? ((api == API_DX12) ? 165.0f : 148.0f) : 28.0f;
                    b = bar ? ((api == API_DX12) ? 88.0f : 128.0f) : 24.0f;
                    a = bar ? 245.0f : 28.0f;
                    h = bar ? 0.82f : 0.15f;
                }
            } else if (slot == GMAT_NORM_BC5) {
                // High-contrast wavy/riveted height field ideal for testing BC5 normal reconstruction
                float ripple = std::sin(u * 25.1327f) * std::cos(v * 25.1327f);
                float rivet = (std::fmod(u * 4.0f, 1.0f) - 0.5f) * (std::fmod(u * 4.0f, 1.0f) - 0.5f) +
                              (std::fmod(v * 4.0f, 1.0f) - 0.5f) * (std::fmod(v * 4.0f, 1.0f) - 0.5f);
                h = Clamp01(0.5f + ripple * 0.28f + (rivet < 0.03f ? 0.25f : 0.0f) + (fbm - 0.5f) * 0.22f);
                r = 85.0f + h * 110.0f;
                g = 90.0f + h * 105.0f;
                b = 98.0f + h * 100.0f;
            } else if (slot == GMAT_HDR_BC6H) {
                // HDR Sky / Argent Plasma / Hell-Gate Emissive Radiance (0.05 .. 4.5 HDR range for BC6H_UF16)
                float cx = u - 0.5f, cy = v - 0.5f;
                float dist = std::sqrt(cx * cx + cy * cy);
                float core = std::exp(-dist * dist * 14.0f);
                float wave = 0.5f + 0.5f * std::sin((u + v) * 18.8495f);
                if (api == API_DX12) {
                    hdrR = 0.25f + core * 3.2f + wave * 0.35f;
                    hdrG = 0.55f + core * 2.4f + wave * 0.45f;
                    hdrB = 0.95f + core * 4.2f;
                } else {
                    // Argent Crimson / Orange Plasma
                    hdrR = 0.35f + core * 4.2f + wave * 0.55f;
                    hdrG = 0.14f + core * 1.9f + wave * 0.20f;
                    hdrB = 0.08f + core * 0.8f;
                }
                // LDR preview proxy for RGBA8 compare reference (clamped scaled 1/4 EV)
                r = Clamp01(hdrR * 0.25f) * 255.0f;
                g = Clamp01(hdrG * 0.25f) * 255.0f;
                b = Clamp01(hdrB * 0.25f) * 255.0f;
                h = Clamp01(core * 0.7f + wave * 0.3f);
            } else {
                // GMAT_HERO_BC7: High-precision Albedo + ORM / Cel Palette / MegaTexture Tile Atlas
                if (api == API_DX11) {
                    // Naruto Storm 3 stepped cel-shaded orange/black shinobi textile + headband sheen
                    bool trim = (v > 0.38f && v < 0.62f);
                    bool emblem = (std::abs(u - 0.5f) < 0.12f && std::abs(v - 0.5f) < 0.12f);
                    r = emblem ? 225.0f : (trim ? 38.0f : (232.0f - fbm * 24.0f));
                    g = emblem ? 230.0f : (trim ? 40.0f : (112.0f + fbm * 18.0f));
                    b = emblem ? 238.0f : (trim ? 48.0f : (32.0f + fbm * 12.0f));
                    h = emblem ? 0.90f : (trim ? 0.30f : 0.62f);
                } else {
                    // Rich multi-tile MegaTexture / PBR ORM texture
                    int tile = ((int)(u * 2.0f) + 2 * (int)(v * 2.0f)) & 3;
                    float fx = std::fmod(u * 2.0f, 1.0f), fy = std::fmod(v * 2.0f, 1.0f);
                    float ring = std::abs(std::sqrt((fx - 0.5f) * (fx - 0.5f) + (fy - 0.5f) * (fy - 0.5f)) - 0.30f);
                    bool glow = ring < 0.045f;
                    if (tile == 0) { r = 185; g = 148; b = 64; }
                    else if (tile == 1) { r = 58; g = 142; b = 198; }
                    else if (tile == 2) { r = 175; g = 62; b = 52; }
                    else { r = 135; g = 145; b = 158; }
                    if (glow) {
                        r = std::min(255.0f, r + 90.0f);
                        g = std::min(255.0f, g + 85.0f);
                        b = std::min(255.0f, b + 65.0f);
                    }
                    r = r * (0.75f + 0.25f * fbm);
                    g = g * (0.75f + 0.25f * fbm);
                    b = b * (0.75f + 0.25f * fbm);
                    h = glow ? 0.92f : (0.42f + 0.35f * fbm);
                }
            }

            heightMap[(size_t)y * n + x] = h;
            size_t o = ((size_t)y * n + x) * 4;
            outColorRgba[o + 0] = ClampB((int)r);
            outColorRgba[o + 1] = ClampB((int)g);
            outColorRgba[o + 2] = ClampB((int)b);
            outColorRgba[o + 3] = ClampB((int)a);
            if (outHdrRgbaFloat) {
                (*outHdrRgbaFloat)[o + 0] = hdrR;
                (*outHdrRgbaFloat)[o + 1] = hdrG;
                (*outHdrRgbaFloat)[o + 2] = hdrB;
                (*outHdrRgbaFloat)[o + 3] = 1.0f;
            }
        }
    }

    // Derive tangent-space normals cleanly from heightMap
    for (int y = 0; y < n; y++) {
        int ym = (y - 1 + n) % n, yp = (y + 1) % n;
        for (int x = 0; x < n; x++) {
            int xm = (x - 1 + n) % n, xp = (x + 1) % n;
            float dx = (heightMap[(size_t)y * n + xp] - heightMap[(size_t)y * n + xm]) * 5.0f;
            float dy = (heightMap[(size_t)yp * n + x] - heightMap[(size_t)ym * n + x]) * 5.0f;
            float nx = -dx, ny = -dy, nz = 1.0f;
            float inv = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
            size_t o = ((size_t)y * n + x) * 4;
            outNormalRgba[o + 0] = ClampB((int)((nx * inv * 0.5f + 0.5f) * 255.0f));
            outNormalRgba[o + 1] = ClampB((int)((ny * inv * 0.5f + 0.5f) * 255.0f));
            outNormalRgba[o + 2] = ClampB((int)((nz * inv * 0.5f + 0.5f) * 255.0f));
            outNormalRgba[o + 3] = 255;
        }
    }
}

void BuildNfsCubemapFace(int faceIdx, int size, std::vector<uint8_t>& outRgba) {
    const int n = std::max(16, size);
    outRgba.resize((size_t)n * n * 4);
    for (int y = 0; y < n; y++) {
        float v = ((float)y + 0.5f) / (float)n * 2.0f - 1.0f;
        for (int x = 0; x < n; x++) {
            float u = ((float)x + 0.5f) / (float)n * 2.0f - 1.0f;
            float dx = 0, dy = 0, dz = 0;
            switch (faceIdx) {
                case 0: dx =  1; dy = -v; dz = -u; break; // +X
                case 1: dx = -1; dy = -v; dz =  u; break; // -X
                case 2: dx =  u; dy =  1; dz =  v; break; // +Y
                case 3: dx =  u; dy = -1; dz = -v; break; // -Y
                case 4: dx =  u; dy = -v; dz =  1; break; // +Z
                default:dx = -u; dy = -v; dz = -1; break; // -Z
            }
            float len = std::sqrt(dx * dx + dy * dy + dz * dz);
            dx /= len; dy /= len; dz /= len;
            // Rockport golden horizon + streetlamp specular spots + night indigo zenith
            float horizon = std::exp(-std::abs(dy) * 5.2f);
            float lamp = std::pow(std::max(0.0f, std::abs(dx) * 0.7f + dy * 0.6f), 14.0f);
            float r = (18.0f + horizon * 178.0f + lamp * 240.0f);
            float g = (22.0f + horizon * 124.0f + lamp * 188.0f);
            float b = (48.0f + horizon * 54.0f  + lamp * 95.0f);
            size_t o = ((size_t)y * n + x) * 4;
            outRgba[o + 0] = ClampB((int)r);
            outRgba[o + 1] = ClampB((int)g);
            outRgba[o + 2] = ClampB((int)b);
            outRgba[o + 3] = 255;
        }
    }
}

void BuildNarutoCelRampLut(int size, std::vector<uint8_t>& outRgba) {
    const int n = std::max(16, size);
    outRgba.resize((size_t)n * n * 4);
    for (int y = 0; y < n; y++) {
        float rowTint = (float)y / (float)n;
        for (int x = 0; x < n; x++) {
            float ndl = (float)x / (float)n;
            // CyberConnect2 3-step anime cel curve with warm shadow shift
            float r = 0, g = 0, b = 0;
            if (ndl < 0.34f) {
                r = 96.0f + rowTint * 20.0f; g = 74.0f; b = 104.0f;
            } else if (ndl < 0.72f) {
                r = 212.0f; g = 188.0f; b = 176.0f;
            } else {
                r = 255.0f; g = 248.0f; b = 232.0f;
            }
            size_t o = ((size_t)y * n + x) * 4;
            outRgba[o + 0] = ClampB((int)r);
            outRgba[o + 1] = ClampB((int)g);
            outRgba[o + 2] = ClampB((int)b);
            outRgba[o + 3] = 255;
        }
    }
}

} // namespace bcn
