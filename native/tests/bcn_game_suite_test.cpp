// Host unit tests for bcn_game_suite: catalog specs, frame evaluator, row builders, unavailable schemas, and PNG dump writer
#include "../bcn_bench_verify.hpp"
#include "../bcn_unified_report.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static std::vector<uint8_t> MakeGradientFrame(int w, int h, uint8_t shift) {
    std::vector<uint8_t> rgba((size_t)w * h * 4, 255);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            size_t o = ((size_t)y * w + x) * 4;
            rgba[o + 0] = (uint8_t)std::min(255, (x * 255) / std::max(1, w - 1) + shift);
            rgba[o + 1] = (uint8_t)std::min(255, (y * 255) / std::max(1, h - 1));
            rgba[o + 2] = 64;
            rgba[o + 3] = 255;
        }
    }
    return rgba;
}

int main() {
    // 1. GameSuiteCases & EstimateGameSuiteTotals parity across all 5 APIs
    {
        bcn::Options optFull{};
        optFull.full = true;
        for (int a = 0; a < bcn::API_COUNT; a++) {
            bcn::GraphicsApi api = (bcn::GraphicsApi)a;
            auto cases = bcn::GameSuiteCases(api, optFull);
            int est = 0;
            int perFmt[bcn::DIAG_COUNT]{};
            bcn::EstimateGameSuiteTotals(optFull, api, &est, perFmt);
            assert((int)cases.size() == est);
            int fmtSum = 0;
            for (int f = 0; f < bcn::DIAG_COUNT; f++) fmtSum += perFmt[f];
            int featureCount = 0;
            for (const auto& c : cases) {
                assert(c.api == api);
                assert(c.caseName && c.caseName[0] != '\0');
                if (c.kind == bcn::GCASE_OPTIONAL_FEATURE) {
                    assert(!c.requiredByApi);
                    featureCount++;
                }
            }
            assert(fmtSum + featureCount == est);
        }
    }

    // 2. EvaluateGamePassFrame pass, blank rejection, delta rejection, and null safety
    {
        auto ref = MakeGradientFrame(32, 32, 0);
        auto okTest = MakeGradientFrame(32, 32, 3); // max delta ~3/255 = 0.0118 <= 0.05
        auto badTest = MakeGradientFrame(32, 32, 40); // max delta ~40/255 = 0.1569 > 0.05
        std::vector<uint8_t> blank(32u * 32u * 4u, 20);

        bcn::GamePassEval eOk = bcn::EvaluateGamePassFrame(ref.data(), okTest.data(), 32, 32, 0.05f);
        assert(eOk.ok && !eOk.blankRef && eOk.maxDelta < 0.02f && eOk.reason.empty());
        assert(eOk.checksumToken.rfind("avg_rgba=", 0) == 0);

        bcn::GamePassEval eBlankRef = bcn::EvaluateGamePassFrame(blank.data(), okTest.data(), 32, 32, 0.05f);
        assert(!eBlankRef.ok && eBlankRef.blankRef && eBlankRef.reason == "game_blank_frame");

        bcn::GamePassEval eBlankTest = bcn::EvaluateGamePassFrame(ref.data(), blank.data(), 32, 32, 0.05f);
        assert(!eBlankTest.ok && !eBlankTest.blankRef && eBlankTest.reason == "game_blank_output");

        bcn::GamePassEval eDelta = bcn::EvaluateGamePassFrame(ref.data(), badTest.data(), 32, 32, 0.05f);
        assert(!eDelta.ok && eDelta.reason == "game_delta_exceeded" && eDelta.maxDelta > 0.10f);

        bcn::GamePassEval eNull = bcn::EvaluateGamePassFrame(nullptr, okTest.data(), 32, 32, 0.05f);
        assert(!eNull.ok && eNull.reason == "game_readback_failed");
    }

    // 3. ResultRow builders & formatting
    {
        bcn::Options opt{};
        opt.full = true;
        auto dx12Cases = bcn::GameSuiteCases(bcn::API_DX12, opt);
        assert(dx12Cases.size() == 7);

        bcn::GamePassEval eval{};
        eval.ok = true;
        eval.rawMin = 0.01f;
        eval.rawMax = 0.99f;
        eval.maxDelta = 0.012f;
        eval.checksumToken = "avg_rgba=0.400,0.450,0.500,1.000#12345678";

        std::string rPass = bcn::FormatResult(bcn::MakeGamePassResultRow(dx12Cases[2], "DX12", eval, 17));
        assert(rPass.find("case=aaa_concrete_bc1") != std::string::npos);
        assert(rPass.find("ok=1") != std::string::npos);
        assert(rPass.find("ms=17") != std::string::npos);

        std::string rFeat = bcn::FormatResult(bcn::MakeGameFeaturePassRow(dx12Cases[0], "DX12", "sm65_bindless_ok", 5));
        assert(rFeat.find("case=aaa_sm65_bindless_cull") != std::string::npos);
        assert(rFeat.find("ok=1") != std::string::npos);

        std::string rSkip = bcn::FormatResult(bcn::MakeGameSkippedRow(dx12Cases[1], "DX12", "enhanced_barriers_unsupported"));
        assert(rSkip.find("skipped=1 reason=enhanced_barriers_unsupported") != std::string::npos);

        std::string rFail = bcn::FormatResult(bcn::MakeGameFailedRow(dx12Cases[3], "DX12", "pso_compile_failed", 8));
        assert(rFail.find("ok=0") != std::string::npos && rFail.find("reason=pso_compile_failed") != std::string::npos);
    }

    // 4. WriteGameFailPngPair produces valid PNGs with expected filenames
    {
        auto ref = MakeGradientFrame(16, 16, 0);
        auto gpu = MakeGradientFrame(16, 16, 16);
        std::string gpuPath, refPath;
        bool ok = bcn::WriteGameFailPngPair(
            "/tmp", bcn::API_GL, "linux_x64", "doom16_uac_pbr_bc7",
            gpu.data(), ref.data(), 16, 16, &gpuPath, &refPath);
        assert(ok);
        assert(gpuPath == "/tmp/GL_linux_x64_doom16_uac_pbr_bc7_gpu.png");
        assert(refPath == "/tmp/GL_linux_x64_doom16_uac_pbr_bc7_ref.png");

        FILE* f1 = std::fopen(gpuPath.c_str(), "rb");
        FILE* f2 = std::fopen(refPath.c_str(), "rb");
        assert(f1 != nullptr && f2 != nullptr);
        uint8_t sig[8]{};
        assert(std::fread(sig, 1, 8, f1) == 8);
        assert(sig[0] == 0x89u && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G');
        std::fclose(f1);
        std::fclose(f2);
        std::remove(gpuPath.c_str());
        std::remove(refPath.c_str());
    }

    std::printf("PASS: bcn_game_suite_test\n");
    return 0;
}
