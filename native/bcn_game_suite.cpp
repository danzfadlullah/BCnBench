// bcn_game_suite.cpp — Pure C++17 Game Suite Case Catalog, Progress Estimator, Frame Evaluator & PNG Fail Writer
#include "bcn_bench_verify.hpp"
#include "bcn_png.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace bcn {

std::vector<GameCaseSpec> GameSuiteCases(GraphicsApi api, const Options& opt) {
    std::vector<GameCaseSpec> out;
    auto push = [&](const GameCaseSpec& s) {
        if (opt.quick && !s.runInQuickMode) return;
        if (!opt.formats.empty() && !FormatEnabled(opt, s.caseName) && !FormatEnabled(opt, s.fmt)) return;
        out.push_back(s);
    };

    switch (api) {
        case API_DX9: // Need for Speed: Most Wanted (2005) [EAGL / Speed]
            push({ API_DX9, "nfsmw_sm3_visual_treatment", "SM3_VISUAL_TREATMENT", "PS30_Bloom_Sepia_SpeedBlur",
                   GCASE_OPTIONAL_FEATURE, GMAT_BASE_BC1, MODE_RAW, -1, 0.05f, false, false, "fallback_sm2_0" });
            push({ API_DX9, "nfsmw_carpaint_bc1", "BC1_UNORM", "DXT1_CarPaint_Cubemap",
                   GCASE_BCN_SHADER_PASS, GMAT_BASE_BC1, MODE_BC1, DIAG_BC1, 0.06f, true, true, "eagl_road_paint" });
            push({ API_DX9, "nfsmw_vinyl_alpha_bc3", "BC3_UNORM", "DXT5_Vinyl_Chainlink_Gloss",
                   GCASE_BCN_SHADER_PASS, GMAT_ALPHA_BC3, MODE_BC3, DIAG_BC3, 0.06f, true, true, "eagl_alpha_vinyl" });
            push({ API_DX9, "nfsmw_wetasphalt_bc5", "BC5_UNORM", "ATI2N_WetAsphalt_Normal",
                   GCASE_BCN_SHADER_PASS, GMAT_NORM_BC5, MODE_BC5, DIAG_BC5, 0.08f, false, false, "fallback_rgba8_norm" });
            push({ API_DX9, "nfsmw_livery_bc7", "BC7_UNORM", "DX9_NO_BC7_STRUCTURAL",
                   GCASE_BCN_SHADER_PASS, GMAT_HERO_BC7, MODE_BC7, DIAG_BC7, 0.05f, false, true, "dx9_no_bc7" });
            break;

        case API_DX11: // Naruto Shippuden: Ultimate Ninja Storm 3 Full Burst [CC2 NUCC]
            push({ API_DX11, "naruto_fl11_1_outline", "FL11_1_OUTLINE", "InvertedHull_PCFShadow",
                   GCASE_OPTIONAL_FEATURE, GMAT_HERO_BC7, MODE_RAW, -1, 0.05f, false, false, "fallback_fl11_0" });
            push({ API_DX11, "naruto_arena_bc1", "BC1_UNORM", "BC1_ArenaStone_PCFShadow",
                   GCASE_BCN_SHADER_PASS, GMAT_BASE_BC1, MODE_BC1, DIAG_BC1, 0.06f, true, true, "cc2_arena_pass" });
            push({ API_DX11, "naruto_chakra_vfx_bc3", "BC3_UNORM", "BC3_Rasengan_ChakraAlpha",
                   GCASE_BCN_SHADER_PASS, GMAT_ALPHA_BC3, MODE_BC3, DIAG_BC3, 0.06f, true, true, "cc2_vfx_bloom" });
            push({ API_DX11, "naruto_cloth_norm_bc5", "BC5_UNORM", "BC5_ShinobiCloth_Normal",
                   GCASE_BCN_SHADER_PASS, GMAT_NORM_BC5, MODE_BC5, DIAG_BC5, 0.08f, true, true, "cc2_rim_light" });
            push({ API_DX11, "naruto_celramp_bc7", "BC7_UNORM", "BC7_CelRampLUT_HeroToon",
                   GCASE_BCN_SHADER_PASS, GMAT_HERO_BC7, MODE_BC7, DIAG_BC7, 0.05f, true, true, "cc2_cel_lut" });
            break;

        case API_DX12: // Modern AAA GPU-Driven Deferred PBR (UE5 / Cyberpunk / Frostbite)
            push({ API_DX12, "aaa_sm65_bindless_cull", "SM65_BINDLESS_CULL", "ExecuteIndirect_AsyncCompute",
                   GCASE_OPTIONAL_FEATURE, GMAT_BASE_BC1, MODE_RAW, -1, 0.05f, false, false, "fallback_static_root" });
            push({ API_DX12, "aaa_enhanced_barriers", "DX12_ENHANCED_BARRIERS", "EnhancedBarriers_Mesh_VRS",
                   GCASE_OPTIONAL_FEATURE, GMAT_BASE_BC1, MODE_RAW, -1, 0.05f, false, false, "fallback_legacy_barrier" });
            push({ API_DX12, "aaa_concrete_bc1", "BC1_UNORM", "BC1_Megastructure_GBuf",
                   GCASE_BCN_SHADER_PASS, GMAT_BASE_BC1, MODE_BC1, DIAG_BC1, 0.06f, true, true, "aaa_gbuffer_pbr" });
            push({ API_DX12, "aaa_foliage_decal_bc3", "BC3_UNORM", "BC3_AlphaCutout_Foliage",
                   GCASE_BCN_SHADER_PASS, GMAT_ALPHA_BC3, MODE_BC3, DIAG_BC3, 0.06f, true, true, "aaa_decal_cutout" });
            push({ API_DX12, "aaa_gbuffer_normal_bc5", "BC5_UNORM", "BC5_CookTorrance_GBufNorm",
                   GCASE_BCN_SHADER_PASS, GMAT_NORM_BC5, MODE_BC5, DIAG_BC5, 0.08f, true, true, "aaa_ggx_normal" });
            push({ API_DX12, "aaa_hdr_sky_bc6h", "BC6H_UF16", "BC6H_HDR_IBL_ACESTonemap",
                   GCASE_BCN_SHADER_PASS, GMAT_HDR_BC6H, MODE_BC6H, DIAG_BC6H, 0.08f, true, false, "aaa_hdr_aces" });
            push({ API_DX12, "aaa_pbr_orm_bc7", "BC7_UNORM", "BC7_HeroAlbedoORM_Clustered",
                   GCASE_BCN_SHADER_PASS, GMAT_HERO_BC7, MODE_BC7, DIAG_BC7, 0.05f, true, true, "aaa_hero_pbr" });
            break;

        case API_VK: // DOOM Eternal [id Tech 7]
            push({ API_VK, "doom_et_timeline_bindless", "VK12_TIMELINE_BINDLESS", "TimelineSem_DescriptorIdx",
                   GCASE_OPTIONAL_FEATURE, GMAT_BASE_BC1, MODE_RAW, -1, 0.05f, false, false, "fallback_binary_sem" });
            push({ API_VK, "doom_et_dynamic_rendering", "VK_DYNAMIC_RENDERING", "KHR_DynamicRendering",
                   GCASE_OPTIONAL_FEATURE, GMAT_BASE_BC1, MODE_RAW, -1, 0.05f, false, false, "fallback_vk_renderpass" });
            push({ API_VK, "doom_et_megatex_bc1", "BC1_UNORM", "BC1_FoundryWall_MegaTex",
                   GCASE_BCN_SHADER_PASS, GMAT_BASE_BC1, MODE_BC1, DIAG_BC1, 0.06f, false, true, "idtech7_fwd_pbr" });
            push({ API_VK, "doom_et_decal_bc3", "BC3_UNORM", "BC3_ForgeGrate_Alpha",
                   GCASE_BCN_SHADER_PASS, GMAT_ALPHA_BC3, MODE_BC3, DIAG_BC3, 0.06f, false, true, "idtech7_grate" });
            push({ API_VK, "doom_et_normal_bc5", "BC5_UNORM", "BC5_MegaTex_Normal",
                   GCASE_BCN_SHADER_PASS, GMAT_NORM_BC5, MODE_BC5, DIAG_BC5, 0.08f, false, true, "idtech7_norm" });
            push({ API_VK, "doom_et_plasma_bc6h", "BC6H_UF16", "BC6H_ArgentPlasma_HDR",
                   GCASE_BCN_SHADER_PASS, GMAT_HDR_BC6H, MODE_BC6H, DIAG_BC6H, 0.08f, false, false, "idtech7_hdr" });
            push({ API_VK, "doom_et_albedo_bc7", "BC7_UNORM", "BC7_HeroMegaTex_Clustered",
                   GCASE_BCN_SHADER_PASS, GMAT_HERO_BC7, MODE_BC7, DIAG_BC7, 0.05f, false, true, "idtech7_hero" });
            break;

        case API_GL: // DOOM (2016) [id Tech 6 AZDO]
            push({ API_GL, "doom16_azdo_dsa_mdi", "GL45_AZDO_DSA_MDI", "DSA_PersistentMap_MDI",
                   GCASE_OPTIONAL_FEATURE, GMAT_BASE_BC1, MODE_RAW, -1, 0.05f, false, false, "fallback_gl33_core" });
            push({ API_GL, "doom16_bulkhead_bc1", "BC1_UNORM", "S3TC_DXT1_Bulkhead",
                   GCASE_BCN_SHADER_PASS, GMAT_BASE_BC1, MODE_BC1, DIAG_BC1, 0.06f, false, true, "idtech6_s3tc" });
            push({ API_GL, "doom16_grille_bc3", "BC3_UNORM", "S3TC_DXT5_UACGrille",
                   GCASE_BCN_SHADER_PASS, GMAT_ALPHA_BC3, MODE_BC3, DIAG_BC3, 0.06f, false, true, "idtech6_alpha" });
            push({ API_GL, "doom16_deck_norm_bc5", "BC5_UNORM", "RGTC2_Deck_Normal",
                   GCASE_BCN_SHADER_PASS, GMAT_NORM_BC5, MODE_BC5, DIAG_BC5, 0.08f, false, true, "idtech6_rgtc" });
            push({ API_GL, "doom16_hellglow_bc6h", "BC6H_UF16", "BPTC_UF16_HellPortal_HDR",
                   GCASE_BCN_SHADER_PASS, GMAT_HDR_BC6H, MODE_BC6H, DIAG_BC6H, 0.08f, false, false, "idtech6_hdr" });
            push({ API_GL, "doom16_uac_pbr_bc7", "BC7_UNORM", "BPTC_UNORM_MegaTex_PBR",
                   GCASE_BCN_SHADER_PASS, GMAT_HERO_BC7, MODE_BC7, DIAG_BC7, 0.05f, false, true, "idtech6_bptc" });
            break;

        default:
            break;
    }
    return out;
}

void EstimateGameSuiteTotals(const Options& opt, GraphicsApi api, int* outTotal, int perFmt[DIAG_COUNT]) {
    if (perFmt) {
        for (int i = 0; i < DIAG_COUNT; i++) perFmt[i] = 0;
    }
    auto cases = GameSuiteCases(api, opt);
    int total = (int)cases.size();
    if (perFmt) {
        for (const auto& c : cases) {
            if (c.diagFmt >= 0 && c.diagFmt < DIAG_COUNT) {
                perFmt[c.diagFmt]++;
            }
        }
    }
    if (outTotal) *outTotal = total;
}

std::string FormatGameChecksumToken(const uint8_t* rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0) return "avg_rgba=0.000,0.000,0.000,0.000#00000000";
    double sum[4] = {};
    size_t count = (size_t)w * (size_t)h;
    uint32_t fnv = 2166136261u;
    for (size_t i = 0; i < count; i++) {
        for (int c = 0; c < 4; c++) {
            uint8_t b = rgba[i * 4 + c];
            sum[c] += (double)b / 255.0;
            fnv ^= (uint32_t)b;
            fnv *= 16777619u;
        }
    }
    char buf[96];
    std::snprintf(buf, sizeof(buf), "avg_rgba=%.3f,%.3f,%.3f,%.3f#%08x",
                  sum[0] / (double)count,
                  sum[1] / (double)count,
                  sum[2] / (double)count,
                  sum[3] / (double)count,
                  (unsigned)fnv);
    return std::string(buf);
}

GamePassEval EvaluateGamePassFrame(const uint8_t* refRgba,
                                   const uint8_t* testRgba,
                                   int w, int h,
                                   float maxDeltaLimit) {
    GamePassEval res{};
    if (!refRgba || !testRgba || w <= 0 || h <= 0) {
        res.ok = false;
        res.reason = "game_readback_failed";
        return res;
    }

    size_t count = (size_t)w * (size_t)h;
    float refMin = 1.0f, refMax = 0.0f;
    float testMin = 1.0f, testMax = 0.0f;
    float maxDelta = 0.0f;

    for (size_t i = 0; i < count; i++) {
        for (int c = 0; c < 3; c++) {
            float rf = (float)refRgba[i * 4 + c] / 255.0f;
            float tf = (float)testRgba[i * 4 + c] / 255.0f;
            if (rf < refMin) refMin = rf;
            if (rf > refMax) refMax = rf;
            if (tf < testMin) testMin = tf;
            if (tf > testMax) testMax = tf;
            float d = std::fabs(rf - tf);
            if (d > maxDelta) maxDelta = d;
        }
    }

    res.rawMin = testMin;
    res.rawMax = testMax;
    res.maxDelta = maxDelta;
    res.checksumToken = FormatGameChecksumToken(testRgba, w, h);

    if ((refMax - refMin) < kGameNonBlankMinSpread) {
        res.blankRef = true;
        res.ok = false;
        res.reason = "game_blank_frame";
        return res;
    }
    if ((testMax - testMin) < kGameNonBlankMinSpread) {
        res.ok = false;
        res.reason = "game_blank_output";
        return res;
    }
    if (maxDelta > maxDeltaLimit) {
        res.ok = false;
        res.reason = "game_delta_exceeded";
        return res;
    }
    res.ok = true;
    return res;
}

ResultRow MakeGamePassResultRow(const GameCaseSpec& spec,
                                const char* modeLabel,
                                const GamePassEval& eval,
                                int ms) {
    ResultRow r{};
    r.case_name = spec.caseName;
    r.fmt = spec.fmt;
    r.vke = spec.vke;
    r.w = kGameOffscreenSize;
    r.h = kGameOffscreenSize;
    r.mips = 1;
    r.layers = 1;
    r.mode = (modeLabel && modeLabel[0]) ? modeLabel : "game";
    r.raw_min = eval.rawMin;
    r.raw_max = eval.rawMax;
    r.max_delta = eval.maxDelta;
    r.limit = spec.maxDeltaLimit;
    r.reason = eval.ok ? "" : (eval.reason.empty() ? "game_delta_exceeded" : eval.reason);
    r.note = eval.checksumToken;
    r.ms = std::max(0, ms);
    return r;
}

ResultRow MakeGameFeaturePassRow(const GameCaseSpec& spec,
                                 const char* modeLabel,
                                 const char* note,
                                 int ms) {
    ResultRow r{};
    r.case_name = spec.caseName;
    r.fmt = spec.fmt;
    r.vke = spec.vke;
    r.w = kGameOffscreenSize;
    r.h = kGameOffscreenSize;
    r.mips = 1;
    r.layers = 1;
    r.mode = (modeLabel && modeLabel[0]) ? modeLabel : "game";
    r.raw_min = 0.0f;
    r.raw_max = 1.0f;
    r.max_delta = 0.0f;
    r.limit = spec.maxDeltaLimit;
    r.note = (note && note[0]) ? note : "optional_feature_active";
    r.ms = std::max(0, ms);
    return r;
}

ResultRow MakeGameSkippedRow(const GameCaseSpec& spec,
                             const char* modeLabel,
                             const char* reason,
                             const char* note,
                             int ms) {
    ResultRow r{};
    r.case_name = spec.caseName;
    r.fmt = spec.fmt;
    r.vke = spec.vke;
    r.w = kGameOffscreenSize;
    r.h = kGameOffscreenSize;
    r.mips = 1;
    r.layers = 1;
    r.mode = (modeLabel && modeLabel[0]) ? modeLabel : "game";
    r.skipped = true;
    r.reason = (reason && reason[0]) ? reason : "optional_feature_unsupported";
    if (note && note[0]) {
        r.note = note;
    } else if (spec.fallbackNote && spec.fallbackNote[0]) {
        r.note = spec.fallbackNote;
    }
    r.ms = std::max(0, ms);
    return r;
}

ResultRow MakeGameFailedRow(const GameCaseSpec& spec,
                            const char* modeLabel,
                            const char* reason,
                            int ms) {
    ResultRow r{};
    r.case_name = spec.caseName;
    r.fmt = spec.fmt;
    r.vke = spec.vke;
    r.w = kGameOffscreenSize;
    r.h = kGameOffscreenSize;
    r.mips = 1;
    r.layers = 1;
    r.mode = (modeLabel && modeLabel[0]) ? modeLabel : "game";
    r.raw_min = 0.0f;
    r.raw_max = 0.0f;
    r.max_delta = 1.0f;
    r.limit = spec.maxDeltaLimit;
    r.reason = (reason && reason[0]) ? reason : "game_render_failed";
    r.ms = std::max(0, ms);
    return r;
}

bool WriteGameFailPngPair(const char* dumpDir,
                          GraphicsApi api,
                          const char* archTag,
                          const char* caseName,
                          const uint8_t* gpuRgba,
                          const uint8_t* refRgba,
                          int w, int h,
                          std::string* outGpuPath,
                          std::string* outRefPath) {
    if (!dumpDir || !gpuRgba || !refRgba || w <= 0 || h <= 0) return false;
    const std::string apiStr = SanitizePngToken(ApiTag(api));
    const std::string arch = SanitizePngToken((archTag && archTag[0]) ? archTag : VariantArchTag());
    const std::string cname = SanitizePngToken((caseName && caseName[0]) ? caseName : "game_pass");
    std::string gpuPath = std::string(dumpDir) + "/" + apiStr + "_" + arch + "_" + cname + "_gpu.png";
    std::string refPath = std::string(dumpDir) + "/" + apiStr + "_" + arch + "_" + cname + "_ref.png";
    bool okGpu = WritePngBytes(gpuPath.c_str(), gpuRgba, w, h, 4);
    bool okRef = WritePngBytes(refPath.c_str(), refRgba, w, h, 4);
    if (outGpuPath) *outGpuPath = gpuPath;
    if (outRefPath) *outRefPath = refPath;
    return okGpu && okRef;
}

} // namespace bcn
