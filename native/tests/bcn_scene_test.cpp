// Host unit tests for bcn_scene.hpp (deterministic seeded textures, Courtyard mesh, camera, TelemetryTracker)
#include "../bcn_scene.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

int main() {
    // 1. Seeded procedural materials are deterministic and vary across seeds & material IDs
    {
        std::vector<uint8_t> a1, n1, a2, n2, aDiffSeed, nDiffSeed, aMetal, nMetal;
        bcn::BuildCourtyardMaterialTextures(bcn::MAT_STONE, 64, bcn::kDefaultTexSeed, a1, n1);
        bcn::BuildCourtyardMaterialTextures(bcn::MAT_STONE, 64, bcn::kDefaultTexSeed, a2, n2);
        bcn::BuildCourtyardMaterialTextures(bcn::MAT_STONE, 64, 0x12345678u, aDiffSeed, nDiffSeed);
        bcn::BuildCourtyardMaterialTextures(bcn::MAT_METAL, 64, bcn::kDefaultTexSeed, aMetal, nMetal);

        assert(a1.size() == 64u * 64u * 4u);
        assert(n1.size() == 64u * 64u * 4u);
        assert(a1 == a2 && n1 == n2);
        assert(a1 != aDiffSeed);
        assert(a1 != aMetal);
    }

    // 2. Courtyard geometry has valid index bounds, valid part slices, and outward unit normals
    {
        bcn::CourtyardMeshBundle mesh = bcn::BuildCourtyardStaticGeometry(bcn::kDefaultTexSeed);
        assert(!mesh.vertices.empty());
        assert(!mesh.indices.empty());
        assert((mesh.indices.size() % 3u) == 0u);
        for (int p = 0; p < bcn::PART_COUNT; p++) {
            const auto& sl = mesh.parts[p];
            assert(sl.indexCount > 0u);
            assert((sl.indexCount % 3u) == 0u);
            assert(sl.indexOffset + sl.indexCount <= mesh.indices.size());
        }
        for (uint16_t idx : mesh.indices) {
            assert(idx < mesh.vertices.size());
        }
        for (const auto& v : mesh.vertices) {
            float nLen = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
            assert(std::fabs(nLen - 1.0f) < 0.02f);
        }

        std::vector<bcn::SceneDrawBatch> draws;
        bcn::CourtyardLights lights{};
        bcn::BuildCourtyardDrawList(mesh, bcn::kVerifyCameraTimeSec, draws, lights);
        assert(draws.size() > 40u); // Multiple meshes (dais, 4 pillars, 4 walls, braziers, runes, rings, boulders, motes)
    }

    // 3. Camera spline wraps cleanly at kCourtyardLoopSeconds (20s) and matches at t=10.0s
    {
        float e0[3], t0[3], u0[3], eLoop[3], tLoop[3], uLoop[3], e10[3], t10[3], u10[3];
        bcn::EvaluateCourtyardCamera(0.0f, e0, t0, u0);
        bcn::EvaluateCourtyardCamera(bcn::kCourtyardLoopSeconds, eLoop, tLoop, uLoop);
        bcn::EvaluateCourtyardCamera(bcn::kVerifyCameraTimeSec, e10, t10, u10);
        for (int i = 0; i < 3; i++) {
            assert(std::fabs(e0[i] - eLoop[i]) < 1e-4f);
            assert(std::fabs(t0[i] - tLoop[i]) < 1e-4f);
        }
        assert(std::isfinite(e10[0]) && std::isfinite(e10[1]) && std::isfinite(e10[2]));
    }

    // 4. TelemetryTracker discards first 1000ms warmup, throttles HUD at 250ms, tracks seams & 1% Low FPS
    {
        bcn::TelemetryTracker tr;
        tr.ResetPass(1000.0);

        // First 999 ms -> warmup frames only
        for (int i = 0; i < 50; i++) {
            bool hud = tr.RecordFrame(1000.0 + i * 19.0, 19.0, false);
            assert(!hud);
        }
        assert(tr.warmupFrames == 50);
        assert(tr.samples.empty());

        // 100 frames after warmup: 99 frames at 10.0 ms + 1 slow frame at 50.0 ms on camera loop seam
        for (int i = 0; i < 99; i++) {
            tr.RecordFrame(2000.0 + i * 10.0, 10.0, false);
        }
        tr.RecordFrame(3000.0, 50.0, true);

        bcn::FormatTelemetrySummary sum = tr.FinalizePass();
        assert(sum.valid);
        assert(sum.warmupFrames == 50);
        assert(sum.measuredFrames == 100);
        assert(sum.seamFrames == 1);
        assert(std::fabs(sum.minMs - 10.0) < 1e-4);
        assert(std::fabs(sum.maxMs - 50.0) < 1e-4);
        // Average frame time = (99*10 + 50) / 100 = 10.4 ms -> 96.1538 FPS
        assert(std::fabs(sum.avgMs - 10.4) < 1e-4);
        assert(std::fabs(sum.avgFps - (1000.0 / 10.4)) < 0.05);
        // Slowest 1% (1 frame of 100) = 50.0 ms -> 20.0 FPS
        assert(std::fabs(sum.onePercentLowFps - 20.0) < 0.05);
    }

    std::printf("PASS: bcn_scene_test\n");
    return 0;
}
