// Host unit tests for bcn_game_worlds: procedural 3D meshes, seamless camera loops, materials, HDR maps, cubemaps, and cel LUT
#include "../bcn_game_worlds.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

static bool VecNear(const float* a, const float* b, float eps) {
    return std::fabs(a[0] - b[0]) <= eps &&
           std::fabs(a[1] - b[1]) <= eps &&
           std::fabs(a[2] - b[2]) <= eps;
}

int main() {
    // 1. Deterministic geometry across all 5 real-game APIs
    bool sawOutlineHull = false;
    bool sawAlphaCutout = false;
    bool sawHeroPass = false;

    for (int a = 0; a < bcn::API_COUNT; a++) {
        bcn::GraphicsApi api = (bcn::GraphicsApi)a;
        bcn::GameWorldBundle w1 = bcn::BuildGameWorldGeometry(api, 0.0f, bcn::kDefaultGameSeed);
        bcn::GameWorldBundle w2 = bcn::BuildGameWorldGeometry(api, 0.0f, bcn::kDefaultGameSeed);

        assert(w1.api == api);
        assert(!w1.vertices.empty());
        assert(!w1.indices.empty());
        assert(w1.indices.size() % 3 == 0);
        assert(!w1.draws.empty());

        // Determinism
        assert(w1.vertices.size() == w2.vertices.size());
        assert(w1.indices == w2.indices);
        assert(w1.draws.size() == w2.draws.size());

        // Index & material slot bounds
        for (uint16_t idx : w1.indices) {
            assert((size_t)idx < w1.vertices.size());
        }
        for (const auto& d : w1.draws) {
            assert(d.indexCount > 0 && (d.indexCount % 3) == 0);
            assert((size_t)d.firstIndex + (size_t)d.indexCount <= w1.indices.size());
            assert(d.materialSlot < bcn::GMAT_SLOT_COUNT);
            assert(std::isfinite(d.boundsRadius) && d.boundsRadius > 0.0f);
            if (d.outlineHull) sawOutlineHull = true;
            if (d.alphaCutout) sawAlphaCutout = true;
            if (d.heroPass) sawHeroPass = true;
        }
    }
    assert(sawOutlineHull && sawAlphaCutout && sawHeroPass);

    // 2. Camera & lights continuity over full 16s seamless loop
    for (int a = 0; a < bcn::API_COUNT; a++) {
        bcn::GraphicsApi api = (bcn::GraphicsApi)a;
        bcn::GameWorldCamera c0{}, cEnd{}, cVerify{};
        bcn::GameWorldLights l0{}, lEnd{}, lVerify{};
        bcn::EvaluateGameCameraAndLights(api, 0.0f, c0, l0);
        bcn::EvaluateGameCameraAndLights(api, bcn::kGameLoopSeconds, cEnd, lEnd);
        bcn::EvaluateGameCameraAndLights(api, bcn::GameVerifyCameraTime(api), cVerify, lVerify);

        assert(VecNear(c0.eye, cEnd.eye, 1e-4f));
        assert(VecNear(c0.target, cEnd.target, 1e-4f));
        assert(std::isfinite(cVerify.fovY) && cVerify.fovY > 0.3f && cVerify.fovY < 2.0f);
        assert(lVerify.fogAndPost[3] > 0.5f);
    }

    // 3. Procedural material textures (including HDR BC6H float radiance)
    for (int a = 0; a < bcn::API_COUNT; a++) {
        bcn::GraphicsApi api = (bcn::GraphicsApi)a;
        for (int s = 0; s < bcn::GMAT_SLOT_COUNT; s++) {
            bcn::GameMaterialSlot slot = (bcn::GameMaterialSlot)s;
            std::vector<uint8_t> col, norm;
            std::vector<float> hdr;
            bcn::BuildGameMaterialTextures(api, slot, 64, bcn::kDefaultGameSeed, col, norm, &hdr);
            assert(col.size() == 64u * 64u * 4u);
            assert(norm.size() == 64u * 64u * 4u);
            assert(hdr.size() == 64u * 64u * 4u);

            // Check normal Z dominance (tangent-space normal map)
            size_t avgZ = 0;
            bool hasAlphaVariation = false;
            float maxHdr = 0.0f;
            for (size_t i = 0; i < 64u * 64u; i++) {
                avgZ += norm[i * 4 + 2];
                if (col[i * 4 + 3] < 200) hasAlphaVariation = true;
                maxHdr = std::max(maxHdr, std::max(hdr[i * 4 + 0], std::max(hdr[i * 4 + 1], hdr[i * 4 + 2])));
            }
            assert(avgZ / (64u * 64u) >= 128u);
            if (slot == bcn::GMAT_ALPHA_BC3) assert(hasAlphaVariation);
            if (slot == bcn::GMAT_HDR_BC6H) assert(maxHdr > 1.5f);
        }
    }

    // 4. NFS Most Wanted 6-face Rockport night cubemap
    for (int face = 0; face < 6; face++) {
        std::vector<uint8_t> cube;
        bcn::BuildNfsCubemapFace(face, 32, cube);
        assert(cube.size() == 32u * 32u * 4u);
        uint8_t mn = 255, mx = 0;
        for (size_t i = 0; i < 32u * 32u; i++) {
            mn = std::min(mn, cube[i * 4 + 0]);
            mx = std::max(mx, cube[i * 4 + 0]);
            assert(cube[i * 4 + 3] == 255);
        }
        assert(mx > mn);
    }

    // 5. Naruto Storm 3 stepped cel-shading ramp LUT
    {
        std::vector<uint8_t> lut;
        bcn::BuildNarutoCelRampLut(64, lut);
        assert(lut.size() == 64u * 64u * 4u);
        // Shadow zone (x=4), midtone zone (x=32), highlight zone (x=60)
        assert(lut[(4) * 4 + 0] < lut[(32) * 4 + 0]);
        assert(lut[(32) * 4 + 0] < lut[(60) * 4 + 0]);
        assert(lut[(60) * 4 + 0] >= 250);
    }

    std::printf("PASS: bcn_game_worlds_test\n");
    return 0;
}
