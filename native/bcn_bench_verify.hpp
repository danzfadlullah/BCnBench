// bcn_bench_verify.hpp — Pure C++17 Capabilities, Game Suite Spec, Frame Evaluator & Entry API
#pragma once

#include "bcn_core.hpp"
#include "bcn_diag.hpp"
#include "bcn_game_worlds.hpp"
#include "bcn_options.hpp"
#include "bcn_result.hpp"
#include "bcn_verify_progress.hpp"

#include <cstdint>
#include <string>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace bcn {

static constexpr int kGameOffscreenSize = 256;
static constexpr float kGameNonBlankMinSpread = 0.05f;

inline const char* VariantArchTag() {
#if defined(_WIN64) || defined(__x86_64__)
    return "x64";
#else
    return "x32";
#endif
}

inline const char* VariantAppTitle() {
#if defined(_WIN64) || defined(__x86_64__)
    return "BCnBench x64";
#else
    return "BCnBench x32";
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
        case API_DX9:  return "BCnBench x64 - Direct3D 9 (NFS Most Wanted)";
        case API_DX12: return "BCnBench x64 - Direct3D 12 (AAA GPU-Driven)";
        case API_GL:   return "BCnBench x64 - OpenGL (DOOM 2016 AZDO)";
        case API_VK:   return "BCnBench x64 - Vulkan (DOOM Eternal)";
        case API_DX11:
        default:       return "BCnBench x64 - Direct3D 11 (Naruto Storm 3)";
    }
#else
    switch (api) {
        case API_DX9:  return "BCnBench x32 - Direct3D 9 (NFS Most Wanted)";
        case API_DX12: return "BCnBench x32 - Direct3D 12 (AAA GPU-Driven)";
        case API_GL:   return "BCnBench x32 - OpenGL (DOOM 2016 AZDO)";
        case API_VK:   return "BCnBench x32 - Vulkan (DOOM Eternal)";
        case API_DX11:
        default:       return "BCnBench x32 - Direct3D 11 (Naruto Storm 3)";
    }
#endif
}

enum DiagFamily {
    DIAG_BC1   = 0,
    DIAG_BC2   = 1,
    DIAG_BC3   = 2,
    DIAG_BC4   = 3,
    DIAG_BC5   = 4,
    DIAG_BC6H  = 5,
    DIAG_BC7   = 6,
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

    // Direct3D 9 (NFS Most Wanted) optional tier probes
    bool dx9Sm3 = false;
    bool dx9Ati2n = false;

    // Direct3D 11 (Naruto Storm 3) optional tier probes
    bool dx11Fl11_1 = false;

    // Direct3D 12 (Modern AAA) optional modern features
    bool dx12BindlessSm65 = false;
    bool dx12AsyncCompute = false;
    bool dx12EnhancedBarriers = false;
    bool dx12VrsTier1 = false;
    bool dx12MeshShader = false;

    // Vulkan Overview + DOOM Eternal modern extensions
    std::string vkApiVersion;
    std::string vkDriverName;
    std::string vkDriverInfo;
    bool vkTexCompBC = false;
    bool vkSamplerAniso = false;
    bool vkTimelineSemaphores = false;
    bool vkDescriptorIndexing = false;
    bool vkDynamicRendering = false;
    std::string vkExtensionsList;
    int vkExtensionCount = 0;
    std::string vkLimitsText;
    std::string vkFeaturesText;

    // OpenGL Overview + DOOM 2016 AZDO extensions
    std::string glVendor;
    std::string glRenderer;
    std::string glVersion;
    std::string glSlVersion;
    float glMaxAniso = 1.0f;
    bool glS3tc = false;
    bool glRgtc = false;
    bool glBptc = false;
    bool glAzdoDsa = false;
    bool glAzdoBufferStorage = false;
    bool glAzdoMultiDrawIndirect = false;
    bool glComputeShader = false;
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
    double avg_frame_ms = 0.0;
};

enum GameCaseKind {
    GCASE_OPTIONAL_FEATURE = 0, // Optional modern feature pass; SKIP with safe fallback if missing
    GCASE_BCN_SHADER_PASS  = 1  // Integrated BCn texture pass compared against live RGBA8 reference
};

struct GameCaseSpec {
    GraphicsApi api = API_DX11;
    const char* caseName = "";
    const char* fmt = "";
    const char* vke = "";
    GameCaseKind kind = GCASE_BCN_SHADER_PASS;
    GameMaterialSlot matSlot = GMAT_BASE_BC1;
    TexMode texMode = MODE_BC1;
    int diagFmt = DIAG_BC1; // -1 if pure pipeline/feature pass
    float maxDeltaLimit = 0.06f;
    bool requiredByApi = true;     // false for optional features or structurally absent formats
    bool runInQuickMode = true;
    const char* fallbackNote = "";
};

std::vector<GameCaseSpec> GameSuiteCases(GraphicsApi api, const Options& opt);
void EstimateGameSuiteTotals(const Options& opt, GraphicsApi api, int* outTotal, int perFmt[DIAG_COUNT]);

struct GamePassEval {
    bool ok = false;
    bool blankRef = false;
    float rawMin = 0.0f;
    float rawMax = 0.0f;
    float maxDelta = 0.0f;
    std::string checksumToken;
    std::string reason;
};

// Pure evaluation of GPU offscreen RGBA8 uint8 readback against RGBA8 reference frame
GamePassEval EvaluateGamePassFrame(const uint8_t* refRgba,
                                   const uint8_t* testRgba,
                                   int w, int h,
                                   float maxDeltaLimit);

std::string FormatGameChecksumToken(const uint8_t* rgba, int w, int h);

ResultRow MakeGamePassResultRow(const GameCaseSpec& spec,
                                const char* modeLabel,
                                const GamePassEval& eval,
                                int ms);

ResultRow MakeGameSkippedRow(const GameCaseSpec& spec,
                             const char* modeLabel,
                             const char* reason,
                             const char* note = "",
                             int ms = 0);

ResultRow MakeGameFeaturePassRow(const GameCaseSpec& spec,
                                 const char* modeLabel,
                                 const char* note,
                                 int ms);

ResultRow MakeGameFailedRow(const GameCaseSpec& spec,
                            const char* modeLabel,
                            const char* reason,
                            int ms = 0);

bool WriteGameFailPngPair(const char* dumpDir,
                          GraphicsApi api,
                          const char* archTag,
                          const char* caseName,
                          const uint8_t* gpuRgba,
                          const uint8_t* refRgba,
                          int w, int h,
                          std::string* outGpuPath = nullptr,
                          std::string* outRefPath = nullptr);

void ProbeCapabilitiesDx11(ApiCapabilities* out);

struct Dx11GameContext {
    void* impl = nullptr;

    bool Init(void* renderHwnd, int w, int h, uint32_t texSeed,
              const ApiCapabilities& caps, std::string* errOut = nullptr,
              ShaderDiagLog* diagOut = nullptr);
    bool HasMode(TexMode mode) const;
    const char* ActivePipelineLabel() const;
    int DrawCallsPerFrame() const;
    int TriangleCount() const;
    void Resize(int w, int h);
    void RenderFrame(float dt, float sceneTimeSec, TexMode activeMode);
    void Shutdown();
};

int RunGameSuiteDx9(const Options& opt, const char* out_path,
                    VerifySummary* summary_out = nullptr,
                    VerifyProgressTracker* progress = nullptr);

int RunGameSuiteDx11(ID3D11Device* dev, ID3D11DeviceContext* ctx,
                     const Options& opt, const char* out_path,
                     VerifySummary* summary_out = nullptr,
                     VerifyProgressTracker* progress = nullptr);

int RunGameSuiteDx12(const Options& opt, const char* out_path,
                     VerifySummary* summary_out = nullptr,
                     VerifyProgressTracker* progress = nullptr);

int RunGameSuiteGl(const Options& opt, const char* out_path,
                   VerifySummary* summary_out = nullptr,
                   VerifyProgressTracker* progress = nullptr,
                   const ApiCapabilities* cachedCaps = nullptr);

int RunGameSuiteVk(const Options& opt, const char* out_path,
                   VerifySummary* summary_out = nullptr,
                   VerifyProgressTracker* progress = nullptr,
                   const ApiCapabilities* cachedCaps = nullptr);

} // namespace bcn
