// BCnBench.cpp — Unified Single-Button Real-Game Win32 Launcher & Multi-API Suite Runner (DX9 / DX11 / DX12 / GL / VK)
// Zero legacy PanProbe / Phase 0-10 / Cube / Courtyard code.
// Supports both x64 (x86_64-w64-mingw32-g++) and x32 (i686-w64-mingw32-g++) builds.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#include <d3d11.h>
#include <dxgi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_diag.hpp"
#include "bcn_dx12.hpp"
#include "bcn_dx9.hpp"
#include "bcn_dxvk_env.hpp"
#include "bcn_game_worlds.hpp"
#include "bcn_gl.hpp"
#include "bcn_i18n.hpp"
#include "bcn_options.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"
#include "bcn_unified_report.hpp"
#include "bcn_verify_progress.hpp"
#include "bcn_vk.hpp"
#include "bcn_zip_bundle.hpp"

namespace {

static constexpr int kTopBarH = 48;

enum ControlId {
    ID_TAB_OVERVIEW = 1001,
    ID_TAB_DX9      = 1002,
    ID_TAB_DX11     = 1003,
    ID_TAB_DX12     = 1004,
    ID_TAB_GL       = 1005,
    ID_TAB_VK       = 1006,
    ID_RUN_ALL      = 1007,
    ID_EXIT_APP     = 1008,
    ID_COMBO_LANG   = 1009,

    ID_RUN_SUITE    = 1010,
    ID_TOGGLE_TECH  = 1011,
    ID_COPY_CAPS    = 1012,
    ID_SAVE_REPORT  = 1013,

    ID_OVERVIEW_COPY    = 1014,
    ID_OVERVIEW_REFRESH = 1015,

    ID_TOGGLE_ADV      = 1020,
    ID_CHK_FORCE_BC    = 1021,
    ID_CHK_DUMP_PNG    = 1022,
    ID_CHK_CLEAN_CACHE = 1023,
    ID_PREVIEW_TOGGLE  = 1024,

    IDT_GL_PROBE       = 2001,
    IDT_VERIFY_ANIM    = 2002
};

static constexpr UINT WM_APP_GLPROBE     = WM_APP + 10;
static constexpr UINT WM_APP_SUITE_DONE  = WM_APP + 11;
static constexpr UINT WM_APP_RUNALL_DONE = WM_APP + 12;

struct UiPassRow {
    std::string caseName;
    std::string fmt;
    std::string vke;
    bool isOptional = false;
    bool hasResult = false;
    bool passed = false;
    bool failed = false;
    bool skipped = false;
    int ms = 0;
    float maxDelta = 0.0f;
    float limit = 0.0f;
    std::string reason;
    std::string note;
};

static double NowMs() {
    using clock = std::chrono::steady_clock;
    static const auto t0 = clock::now();
    return std::chrono::duration<double, std::milli>(clock::now() - t0).count();
}

static std::string ExtractToken(const std::string& line, const char* key) {
    std::string pat = std::string(" ") + key + "=";
    size_t pos = line.find(pat);
    if (pos == std::string::npos) return "";
    size_t vs = pos + pat.size();
    size_t ve = line.find(' ', vs);
    if (ve == std::string::npos) ve = line.size();
    while (ve > vs && (line[ve - 1] == '\r' || line[ve - 1] == '\n')) ve--;
    return line.substr(vs, ve - vs);
}

static std::vector<UiPassRow> BuildDefaultPassRows(bcn::GraphicsApi api) {
    bcn::Options opt{};
    opt.full = true;
    auto specs = bcn::GameSuiteCases(api, opt);
    std::vector<UiPassRow> rows;
    rows.reserve(specs.size());
    for (const auto& s : specs) {
        UiPassRow r{};
        r.caseName = s.caseName;
        r.fmt = s.fmt;
        r.vke = s.vke;
        r.isOptional = (s.kind == bcn::GCASE_OPTIONAL_FEATURE);
        r.limit = s.maxDeltaLimit;
        r.note = s.fallbackNote ? s.fallbackNote : "";
        rows.push_back(std::move(r));
    }
    return rows;
}

static void RefreshPassRowsFromResultFile(bcn::GraphicsApi api, std::vector<UiPassRow>& rows) {
    std::ifstream ifs(bcn::VariantResultFilename(api), std::ios::binary);
    if (!ifs.is_open()) return;
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.rfind("RESULT ", 0) != 0) continue;
        std::string cname = ExtractToken(line, "case");
        if (cname.empty()) continue;
        for (auto& r : rows) {
            if (r.caseName != cname) continue;
            std::string sk  = ExtractToken(line, "skipped");
            std::string ok  = ExtractToken(line, "ok");
            std::string nr  = ExtractToken(line, "not_run");
            std::string ms  = ExtractToken(line, "ms");
            std::string md  = ExtractToken(line, "max_delta");
            std::string lim = ExtractToken(line, "limit");
            std::string rsn = ExtractToken(line, "reason");
            std::string nt  = ExtractToken(line, "note");
            if (nr == "1") continue;
            r.hasResult = true;
            r.skipped = (sk == "1");
            r.passed = (!r.skipped && ok == "1");
            r.failed = (!r.skipped && ok == "0");
            if (!ms.empty()) r.ms = std::atoi(ms.c_str());
            if (!md.empty()) r.maxDelta = (float)std::atof(md.c_str());
            if (!lim.empty()) r.limit = (float)std::atof(lim.c_str());
            if (!rsn.empty()) r.reason = rsn;
            if (!nt.empty()) r.note = nt;
            break;
        }
    }
}

struct AppState {
    HINSTANCE hInst = nullptr;
    HWND hwnd = nullptr;
    HWND renderHwnd = nullptr;

    HFONT uiFont = nullptr;
    HFONT uiBoldFont = nullptr;
    HFONT titleFont = nullptr;
    HFONT monoFont = nullptr;
    HBRUSH bgBrush = nullptr;
    HBRUSH topBarBrush = nullptr;
    HBRUSH cardBrush = nullptr;

    // Top bar controls
    HWND btnTabOverview = nullptr;
    HWND btnTabDx9 = nullptr;
    HWND btnTabDx11 = nullptr;
    HWND btnTabDx12 = nullptr;
    HWND btnTabGl = nullptr;
    HWND btnTabVk = nullptr;
    HWND btnRunAll = nullptr;
    HWND btnExitApp = nullptr;
    HWND comboLang = nullptr;

    // Overview controls
    HWND btnOverviewCopy = nullptr;
    HWND btnOverviewRefresh = nullptr;

    // Card A controls
    HWND btnRunSuite = nullptr;
    HWND btnToggleTech = nullptr;
    HWND btnCopyCaps = nullptr;
    HWND btnSaveReport = nullptr;

    // Card B controls
    HWND btnToggleAdv = nullptr;
    HWND btnPreviewToggle = nullptr;
    HWND chkForceBc = nullptr;
    HWND chkDumpPng = nullptr;
    HWND chkCleanCache = nullptr;

    bcn::GraphicsApi activeApi = bcn::API_DX11;
    bool viewOverview = true;
    bool viewSummary = false;
    bool showTechDetails = false;
    bool showAdvanced = false;

    bcn::ApiCapabilities caps[bcn::API_COUNT]{};
    bool glProbePending = false;
    std::atomic<bool> glProbeAbandoned{false};

    bool hasSummary[bcn::API_COUNT]{};
    bcn::VerifySummary summaries[bcn::API_COUNT]{};
    std::vector<UiPassRow> passRows[bcn::API_COUNT];

    bool suiteRunning = false;
    bool suiteIsAll = false;
    bool suiteFollowApi = false;
    bool appClosing = false;
    int animTick = 0;
    HANDLE workerThread = nullptr;
    std::string statusText = "Ready";

    // Embedded live game viewport (launched ONLY after single-API suite completion)
    bool vpActive = false;
    bcn::GraphicsApi vpApi = bcn::API_DX11;
    bcn::TexMode vpMode = bcn::MODE_COUNT; // MODE_COUNT = All BCn (Game), MODE_RAW = RAW RGBA8 Reference
    float vpTimeSec = 0.0f;
    double vpFps = 0.0;
    double vpMs = 0.0;
    std::string vpErr;
    bcn::Dx9GameContext dx9Ctx;
    bcn::Dx11GameContext dx11Ctx;
    bcn::Dx12GameContext dx12Ctx;
    bcn::GlGameContext glCtx;
    bcn::VkGameContext vkCtx;

    // Overview scrolling state
    int ovScrollVk = 0, ovScrollGl = 0;
    int ovVkMaxScroll = 0, ovGlMaxScroll = 0;
    int ovVkViewH = 0, ovGlViewH = 0;
    RECT ovVkView{}, ovGlView{};
    RECT ovVkTrack{}, ovGlTrack{};
    RECT ovVkThumb{}, ovGlThumb{};
    bool ovDragging = false;
    bool ovDragIsGl = false;
    int ovDragGrab = 0;
};

static AppState gApp;
static bcn::VerifyProgressTracker gProgress;

static void StartGlProbeAsync();
static void SwitchToOverview();
static void SwitchToSummary();
static void SwitchSelectedApi(bcn::GraphicsApi nextApi);
static void SyncUiControls();
static void LayoutControls(int cw, int ch);

static void EnsureApiProbed(bcn::GraphicsApi api) {
    if (api == bcn::API_GL) {
        if (!gApp.caps[bcn::API_GL].probed && !gApp.glProbePending) {
            bcn::ProbeCapabilitiesGl(&gApp.caps[bcn::API_GL]);
        }
        return;
    }
    if (gApp.caps[api].probed) return;
    if (api == bcn::API_DX9)       bcn::ProbeCapabilitiesDx9(&gApp.caps[bcn::API_DX9]);
    else if (api == bcn::API_DX12) bcn::ProbeCapabilitiesDx12(&gApp.caps[bcn::API_DX12]);
    else if (api == bcn::API_VK)   bcn::ProbeCapabilitiesVk(&gApp.caps[bcn::API_VK]);
    else                           bcn::ProbeCapabilitiesDx11(&gApp.caps[bcn::API_DX11]);
}

static void ShutdownLiveViewport() {
    if (gApp.vpActive) {
        switch (gApp.vpApi) {
            case bcn::API_DX9:  gApp.dx9Ctx.Shutdown(); break;
            case bcn::API_DX11: gApp.dx11Ctx.Shutdown(); break;
            case bcn::API_DX12: gApp.dx12Ctx.Shutdown(); break;
            case bcn::API_GL:   gApp.glCtx.Shutdown(); break;
            case bcn::API_VK:   gApp.vkCtx.Shutdown(); break;
            default: break;
        }
        gApp.vpActive = false;
    }
    if (gApp.renderHwnd) {
        DestroyWindow(gApp.renderHwnd);
        gApp.renderHwnd = nullptr;
    }
}

static RECT ComputeCardBViewportRect(int cw, int ch) {
    bcn::UiLanguage lang = bcn::GetCurrentLanguage();
    bool rtl = bcn::IsRtl(lang);
    int yCards = kTopBarH + 12;
    int cardPad = 18;
    int cardGap = 16;
    int cardW = std::max(380, (cw - 2 * cardPad - cardGap) / 2);
    int cardH = ch - yCards - 38;
    int cardBx = !rtl ? (cardPad + cardW + cardGap) : cardPad;

    int advOffset = gApp.showAdvanced ? 78 : 0;
    int topY = yCards + 138 + advOffset;
    int botY = yCards + cardH - 36;
    RECT r{};
    r.left = cardBx + 16;
    r.right = cardBx + cardW - 16;
    r.top = topY;
    r.bottom = std::max(topY + 120, botY);
    return r;
}

static void ResizeLiveViewportIfPresent() {
    if (!gApp.hwnd || !gApp.renderHwnd) return;
    RECT rc{};
    GetClientRect(gApp.hwnd, &rc);
    int cw = std::max(1, (int)(rc.right - rc.left));
    int ch = std::max(1, (int)(rc.bottom - rc.top));
    RECT vr = ComputeCardBViewportRect(cw, ch);
    int vw = std::max(64, (int)(vr.right - vr.left));
    int vh = std::max(64, (int)(vr.bottom - vr.top));
    MoveWindow(gApp.renderHwnd, vr.left, vr.top, vw, vh, TRUE);
    if (gApp.vpActive) {
        switch (gApp.vpApi) {
            case bcn::API_DX9:  gApp.dx9Ctx.Resize(vw, vh); break;
            case bcn::API_DX11: gApp.dx11Ctx.Resize(vw, vh); break;
            case bcn::API_DX12: gApp.dx12Ctx.Resize(vw, vh); break;
            case bcn::API_GL:   gApp.glCtx.Resize(vw, vh); break;
            case bcn::API_VK:   gApp.vkCtx.Resize(vw, vh); break;
            default: break;
        }
    }
}

static void LaunchLiveViewport(bcn::GraphicsApi api) {
    ShutdownLiveViewport();
    gApp.vpErr.clear();
    if (!gApp.hwnd || gApp.viewOverview || gApp.viewSummary) return;

    EnsureApiProbed(api);
    const bcn::ApiCapabilities& c = gApp.caps[api];
    if (!c.available) {
        gApp.vpErr = c.unavailableReason;
        return;
    }

    RECT rc{};
    GetClientRect(gApp.hwnd, &rc);
    int cw = std::max(1, (int)(rc.right - rc.left));
    int ch = std::max(1, (int)(rc.bottom - rc.top));
    RECT vr = ComputeCardBViewportRect(cw, ch);
    int vw = std::max(64, (int)(vr.right - vr.left));
    int vh = std::max(64, (int)(vr.bottom - vr.top));

    gApp.renderHwnd = CreateWindowA(
        "BCnBenchViewportClass", "",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
        vr.left, vr.top, vw, vh, gApp.hwnd, nullptr, gApp.hInst, nullptr);
    if (!gApp.renderHwnd) {
        gApp.vpErr = "Failed to create child viewport HWND";
        return;
    }

    std::string err;
    bcn::ShaderDiagLog diag;
    bool ok = false;
    if (api == bcn::API_DX9) {
        ok = gApp.dx9Ctx.Init(gApp.renderHwnd, vw, vh, bcn::kDefaultGameSeed, c, &err, &diag);
    } else if (api == bcn::API_DX11) {
        ok = gApp.dx11Ctx.Init(gApp.renderHwnd, vw, vh, bcn::kDefaultGameSeed, c, &err, &diag);
    } else if (api == bcn::API_DX12) {
        ok = gApp.dx12Ctx.Init(gApp.renderHwnd, vw, vh, bcn::kDefaultGameSeed, c, &err, &diag);
    } else if (api == bcn::API_GL) {
        ok = gApp.glCtx.Init(gApp.renderHwnd, vw, vh, bcn::kDefaultGameSeed, c, &err, &diag);
    } else if (api == bcn::API_VK) {
        ok = gApp.vkCtx.Init(gApp.renderHwnd, vw, vh, bcn::kDefaultGameSeed, c, &err, &diag);
    }

    if (!ok) {
        DestroyWindow(gApp.renderHwnd);
        gApp.renderHwnd = nullptr;
        gApp.vpErr = err.empty() ? "Live viewport initialization failed" : err;
        return;
    }

    gApp.vpActive = true;
    gApp.vpApi = api;
    gApp.vpMode = bcn::MODE_COUNT;
    gApp.vpTimeSec = 0.0f;
    gApp.vpFps = 0.0;
    gApp.vpMs = 0.0;
    SyncUiControls();
}

static void RenderLiveViewportFrame(float dt) {
    if (!gApp.vpActive) return;
    gApp.vpTimeSec = std::fmod(gApp.vpTimeSec + dt, bcn::kGameLoopSeconds);
    switch (gApp.vpApi) {
        case bcn::API_DX9:  gApp.dx9Ctx.RenderFrame(dt, gApp.vpTimeSec, gApp.vpMode); break;
        case bcn::API_DX11: gApp.dx11Ctx.RenderFrame(dt, gApp.vpTimeSec, gApp.vpMode); break;
        case bcn::API_DX12: gApp.dx12Ctx.RenderFrame(dt, gApp.vpTimeSec, gApp.vpMode); break;
        case bcn::API_GL:   gApp.glCtx.RenderFrame(dt, gApp.vpTimeSec, gApp.vpMode); break;
        case bcn::API_VK:   gApp.vkCtx.RenderFrame(dt, gApp.vpTimeSec, gApp.vpMode); break;
        default: break;
    }
}

static const char* ActiveViewportPipelineLabel() {
    if (!gApp.vpActive) return bcn::GameTitleForApi(gApp.activeApi);
    switch (gApp.vpApi) {
        case bcn::API_DX9:  return gApp.dx9Ctx.ActivePipelineLabel();
        case bcn::API_DX11: return gApp.dx11Ctx.ActivePipelineLabel();
        case bcn::API_DX12: return gApp.dx12Ctx.ActivePipelineLabel();
        case bcn::API_GL:   return gApp.glCtx.ActivePipelineLabel();
        case bcn::API_VK:   return gApp.vkCtx.ActivePipelineLabel();
        default:            return bcn::GameTitleForApi(gApp.activeApi);
    }
}

static int ActiveViewportDraws() {
    if (!gApp.vpActive) return 0;
    switch (gApp.vpApi) {
        case bcn::API_DX9:  return gApp.dx9Ctx.DrawCallsPerFrame();
        case bcn::API_DX11: return gApp.dx11Ctx.DrawCallsPerFrame();
        case bcn::API_DX12: return gApp.dx12Ctx.DrawCallsPerFrame();
        case bcn::API_GL:   return gApp.glCtx.DrawCallsPerFrame();
        case bcn::API_VK:   return gApp.vkCtx.DrawCallsPerFrame();
        default:            return 0;
    }
}

static int ActiveViewportTris() {
    if (!gApp.vpActive) return 0;
    switch (gApp.vpApi) {
        case bcn::API_DX9:  return gApp.dx9Ctx.TriangleCount();
        case bcn::API_DX11: return gApp.dx11Ctx.TriangleCount();
        case bcn::API_DX12: return gApp.dx12Ctx.TriangleCount();
        case bcn::API_GL:   return gApp.glCtx.TriangleCount();
        case bcn::API_VK:   return gApp.vkCtx.TriangleCount();
        default:            return 0;
    }
}

static void CopyTextToClipboard(const std::string& text, bool* outClipOk) {
    bool clipOk = false;
    if (OpenClipboard(gApp.hwnd)) {
        EmptyClipboard();
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
        if (hMem) {
            void* dst = GlobalLock(hMem);
            if (dst) {
                std::memcpy(dst, text.c_str(), text.size() + 1);
                GlobalUnlock(hMem);
                if (SetClipboardData(CF_TEXT, hMem) != nullptr) {
                    clipOk = true;
                } else {
                    GlobalFree(hMem);
                }
            } else {
                GlobalFree(hMem);
            }
        }
        CloseClipboard();
    }
    if (outClipOk) *outClipOk = clipOk;
}

static void CopyCapsToClipboardAndFile() {
    EnsureApiProbed(gApp.activeApi);
    const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
    std::string text = c.capsClipboardReport;
    if (text.empty()) {
        text = std::string(bcn::ApiDisplayName(gApp.activeApi)) + ": no capability report available\r\n";
    }
    const char* capsFile = bcn::VariantCapsFilename(gApp.activeApi);
    bool fileOk = false;
    FILE* f = std::fopen(capsFile, "wb");
    if (f) {
        fileOk = (std::fwrite(text.data(), 1, text.size(), f) == text.size());
        std::fclose(f);
    }
    bool clipOk = false;
    CopyTextToClipboard(text, &clipOk);
    char status[256];
    std::snprintf(status, sizeof(status), "Caps: %s | File: %s (%s)",
                  clipOk ? "copied" : "clipboard unavailable",
                  capsFile, fileOk ? "written" : "failed");
    gApp.statusText = status;
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void SaveReport() {
    EnsureApiProbed(gApp.activeApi);
    const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
    bcn::ReportInfo rep{};
    char plat[64];
    std::snprintf(plat, sizeof(plat), "Windows %s %s", bcn::VariantArchTag(), bcn::ApiDisplayName(gApp.activeApi));
    rep.platformLabel = plat;
    rep.gamePipelineName = bcn::GameTitleForApi(gApp.activeApi);
    rep.gpuName = c.gpuName;
    rep.driverDetail = c.apiDetail.empty() ? bcn::ApiDisplayName(gApp.activeApi) : c.apiDetail;
    rep.driverVersion = c.driverVersion;
    rep.shaderModel = ActiveViewportPipelineLabel();
    rep.textureSeed = bcn::kDefaultGameSeed;
    rep.supBC1 = c.fmtSupported[bcn::DIAG_BC1];
    rep.supBC3 = c.fmtSupported[bcn::DIAG_BC3];
    rep.supBC4 = c.fmtSupported[bcn::DIAG_BC4];
    rep.supBC5 = c.fmtSupported[bcn::DIAG_BC5];
    rep.supBC6H = c.fmtSupported[bcn::DIAG_BC6H];
    rep.supBC7 = c.fmtSupported[bcn::DIAG_BC7];
    rep.resolution = bcn::kGameOffscreenSize;
    rep.activeMode = (gApp.vpMode == bcn::MODE_RAW) ? bcn::MODE_RAW : bcn::MODE_BC7;
    rep.liveFps = gApp.vpFps;
    if (!gApp.vpErr.empty()) rep.diagError = gApp.vpErr;

    const char* repFile = bcn::VariantReportFilename(gApp.activeApi);
    bool ok = bcn::WriteBenchmarkReport(repFile, rep);
    gApp.statusText = ok ? (std::string("Saved report to ") + repFile) : (std::string("Failed to write ") + repFile);
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void CopyOverviewInfoToClipboard() {
    EnsureApiProbed(bcn::API_VK);
    const bcn::ApiCapabilities& vk = gApp.caps[bcn::API_VK];
    const bcn::ApiCapabilities& gl = gApp.caps[bcn::API_GL];
    std::string text;
    if (!vk.capsClipboardReport.empty()) {
        text += vk.capsClipboardReport;
    } else if (vk.available) {
        text += "Vulkan (DOOM Eternal)\r\n" + vk.gpuName + " | Vulkan " + vk.vkApiVersion + "\r\n";
    } else {
        text += "Vulkan unavailable: " + vk.unavailableReason + "\r\n";
    }
    text += "\r\n";
    if (!gl.capsClipboardReport.empty()) {
        text += gl.capsClipboardReport;
    } else if (gl.available) {
        text += "OpenGL (DOOM 2016 AZDO)\r\n" + gl.glVendor + " | " + gl.glRenderer + " | " + gl.glVersion + "\r\n";
    } else {
        text += "OpenGL: " + (gl.probed ? gl.unavailableReason : std::string("probing")) + "\r\n";
    }
    bool clipOk = false;
    CopyTextToClipboard(text, &clipOk);
    gApp.statusText = clipOk ? "Overview info copied to clipboard" : "Clipboard unavailable";
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void StartGlProbeAsync() {
    if (gApp.glProbePending || gApp.caps[bcn::API_GL].probed) return;
    auto* pending = new bcn::ApiCapabilities();
    gApp.glProbePending = true;
    gApp.glProbeAbandoned.store(false);
    if (gApp.hwnd) SetTimer(gApp.hwnd, IDT_GL_PROBE, 3000, nullptr);
    std::thread([pending]() {
        bcn::ProbeCapabilitiesGl(pending);
        HWND hw = gApp.hwnd;
        if (hw && !gApp.appClosing) PostMessageW(hw, WM_APP_GLPROBE, 0, reinterpret_cast<LPARAM>(pending));
        else delete pending;
    }).detach();
}

static std::vector<std::string> CollectWrapperLogScanDirs() {
    std::vector<std::string> dirs;
    dirs.push_back(".");
    char envPath[512] = {};
    if (GetEnvironmentVariableA("DXVK_LOG_PATH", envPath, sizeof(envPath)) > 0 && envPath[0] != '\0') {
        DWORD attrs = GetFileAttributesA(envPath);
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            std::string d(envPath);
            while (!d.empty() && (d.back() == '\\' || d.back() == '/')) d.pop_back();
            if (!d.empty() && d != ".") dirs.push_back(d);
        }
    }
    return dirs;
}

static void CleanupWrapperLogsInKnownDirs(const std::string& exePfx) {
    for (const auto& dir : CollectWrapperLogScanDirs()) {
        std::string pattern = dir + "\\*.log";
        WIN32_FIND_DATAA fd{};
        HANDLE hFind = FindFirstFileA(pattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (bcn::IsWrapperLogFilename(fd.cFileName, exePfx)) {
                std::string full = dir + "\\" + fd.cFileName;
                DeleteFileA(full.c_str());
            }
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }
}

static void SnapshotAndRemoveApiWrapperLogs(const char* apiTag,
                                            const std::string& exePfx,
                                            std::vector<bcn::ZipBundleEntry>& zipEntries) {
    for (const auto& dir : CollectWrapperLogScanDirs()) {
        std::string pattern = dir + "\\*.log";
        WIN32_FIND_DATAA fd{};
        HANDLE hFind = FindFirstFileA(pattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!bcn::IsWrapperLogFilename(fd.cFileName, exePfx)) continue;
            std::string full = dir + "\\" + fd.cFileName;
            bcn::ZipBundleEntry ze;
            std::string archPath = bcn::MakeApiLogArchivePath(apiTag, fd.cFileName);
            if (bcn::ReadFileToZipEntry(full.c_str(), archPath, &ze)) {
                zipEntries.push_back(std::move(ze));
            }
            DeleteFileA(full.c_str());
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }
}

static void CollectFailPngsInDotForZip(const char* apiTag,
                                      std::vector<bcn::ZipBundleEntry>& collected,
                                      std::vector<std::string>& deleteAfterZip) {
    std::string pattern = std::string(apiTag) + "_*.png";
    WIN32_FIND_DATAA fd{};
    HANDLE hFind = FindFirstFileA(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::string name = fd.cFileName;
        bool isFailPng = (name.size() > 8 &&
                          (name.rfind("_gpu.png") == name.size() - 8 ||
                           name.rfind("_ref.png") == name.size() - 8));
        if (!isFailPng) continue;
        bcn::ZipBundleEntry ze;
        if (bcn::ReadFileToZipEntry(name.c_str(), bcn::MakeDumpArchivePath(name), &ze)) {
            collected.push_back(std::move(ze));
            deleteAfterZip.push_back(name);
        }
    } while (FindNextFileA(hFind, &fd));
    FindClose(hFind);
}

static bool SpawnVerifySubprocess(const bcn::Options& baseOpt, bcn::GraphicsApi api,
                                  const char* outFile, bcn::VerifyProgressTracker* progress,
                                  int* outExitCode, bool* outProcessDied) {
    char exePath[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, exePath, MAX_PATH) == 0) {
        if (outExitCode) *outExitCode = 2;
        if (outProcessDied) *outProcessDied = true;
        return false;
    }

    std::string cmd = std::string("\"") + exePath + "\" --verify --api=" + bcn::ApiTag(api);
    if (baseOpt.quick) cmd += " --quick";
    if (baseOpt.force_bc) cmd += " --force-bc";
    cmd += baseOpt.dump_png ? " --dump-png" : " --no-dump-png";
    if (!baseOpt.clean_cache) cmd += " --clean-cache=off";
    if (!baseOpt.formats.empty()) cmd += std::string(" --formats=") + baseOpt.formats;

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<char> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back('\0');

    char prevChildEnv[32] = {};
    DWORD prevChildLen = GetEnvironmentVariableA("BCNBENCH_CHILD_SUBPROCESS", prevChildEnv, sizeof(prevChildEnv));
    SetEnvironmentVariableA("BCNBENCH_CHILD_SUBPROCESS", "1");

    BOOL created = CreateProcessA(exePath, mutableCmd.data(), nullptr, nullptr, FALSE,
                                  CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);

    SetEnvironmentVariableA("BCNBENCH_CHILD_SUBPROCESS", prevChildLen > 0 ? prevChildEnv : nullptr);

    if (!created) {
        if (outExitCode) *outExitCode = 2;
        if (outProcessDied) *outProcessDied = true;
        return false;
    }

    std::streamoff fileOffset = 0;
    std::string partialLine;
    auto processLine = [&](const std::string& line, bool* parsedResult) {
        std::string cname, fmtStr;
        bool ok = false, failed = false, skipped = false, notRun = false;
        if (bcn::ParseIncrementalResultLine(line, &cname, &fmtStr, &ok, &failed, &skipped, &notRun)) {
            int df = bcn::MapDiagFamilyFromFmtStr(fmtStr);
            if (progress) progress->RecordCaseResult(cname, df, ok, failed, skipped, notRun);
            if (parsedResult) *parsedResult = true;
        } else if (progress && !line.empty() && line[0] != '#') {
            progress->Heartbeat();
        }
    };
    auto pollOutFile = [&](bool flushTail) {
        if (!outFile || !outFile[0]) return;
        std::ifstream ifs(outFile, std::ios::binary);
        if (ifs.is_open()) {
            ifs.seekg(0, std::ios::end);
            std::streamoff endPos = ifs.tellg();
            if (endPos > fileOffset) {
                ifs.seekg(fileOffset, std::ios::beg);
                std::string chunk((size_t)(endPos - fileOffset), '\0');
                ifs.read(&chunk[0], endPos - fileOffset);
                std::streamsize got = ifs.gcount();
                if (got > 0) {
                    fileOffset += got;
                    chunk.resize((size_t)got);
                    partialLine += chunk;
                    bool parsedResult = false;
                    size_t nl = 0;
                    while ((nl = partialLine.find('\n')) != std::string::npos) {
                        std::string line = partialLine.substr(0, nl);
                        if (!line.empty() && line.back() == '\r') line.pop_back();
                        partialLine.erase(0, nl + 1);
                        processLine(line, &parsedResult);
                    }
                    if (!parsedResult && progress) progress->Heartbeat();
                }
            }
        }
        if (flushTail && !partialLine.empty()) {
            std::string tail = partialLine;
            if (!tail.empty() && tail.back() == '\r') tail.pop_back();
            partialLine.clear();
            processLine(tail, nullptr);
        }
    };

    bool timedOut = false;
    uint64_t waitStartMs = bcn::MonotonicNowMs();
    while (true) {
        DWORD wr = WaitForSingleObject(pi.hProcess, 100);
        pollOutFile(false);
        if (wr == WAIT_OBJECT_0) break;
        if ((bcn::MonotonicNowMs() - waitStartMs) >= 180000ull) {
            timedOut = true;
            break;
        }
    }

    DWORD exitCode = 2;
    bool died = false;
    if (timedOut) {
        TerminateProcess(pi.hProcess, 0xC0000102u);
        WaitForSingleObject(pi.hProcess, 1000);
        exitCode = 0xC0000102u;
        died = true;
    } else if (!GetExitCodeProcess(pi.hProcess, &exitCode)) {
        exitCode = 2;
        died = true;
    } else if (exitCode >= 0xC0000000u) {
        died = true;
    }
    pollOutFile(true);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (outExitCode) *outExitCode = (int)exitCode;
    if (outProcessDied) *outProcessDied = died;
    return !died;
}

static void RefreshUnifiedReportFromDisk(bool quickMode) {
    const bcn::GraphicsApi apis[bcn::API_COUNT] = { bcn::API_DX9, bcn::API_DX11, bcn::API_DX12, bcn::API_GL, bcn::API_VK };
    const char* tags[bcn::API_COUNT] = { "DX9", "DX11", "DX12", "GL", "VK" };
    std::vector<bcn::ParsedApiResult> entries;
    for (int i = 0; i < (int)bcn::API_COUNT; i++) {
        bcn::ParsedApiResult pr = bcn::LoadAndParseApiResultFile(tags[i], bcn::VariantResultFilename(apis[i]), false, 0);
        if (pr.fileFound) entries.push_back(pr);
    }
    if (!entries.empty()) {
        bcn::WriteUnifiedSuiteReportFile(
            bcn::UnifiedReportFilename(bcn::VariantArchTag()),
            entries, bcn::VariantArchTag(), quickMode);
    }
}

static int RunUnifiedAllApis(const bcn::Options& opt, bcn::VerifySummary perApiOut[bcn::API_COUNT],
                             bool* outBundledZip = nullptr,
                             bcn::VerifyProgressTracker* progress = nullptr) {
    const bcn::GraphicsApi apis[bcn::API_COUNT] = { bcn::API_DX9, bcn::API_DX11, bcn::API_DX12, bcn::API_GL, bcn::API_VK };
    const char* tags[bcn::API_COUNT] = { "DX9", "DX11", "DX12", "GL", "VK" };
    const std::string exePfx = bcn::CurrentExeLogPrefix();
    const char* archTag = bcn::VariantArchTag();
    const char* unifiedReportName = bcn::UnifiedReportFilename(archTag);
    const char* bundleZipName = bcn::UnifiedBundleFilename(archTag);

    CleanupWrapperLogsInKnownDirs(exePfx);
    DeleteFileA(unifiedReportName);
    for (int i = 0; i < (int)bcn::API_COUNT; i++) {
        DeleteFileA(bcn::VariantResultFilename(apis[i]));
        DeleteFileA(bcn::VariantCapsFilename(apis[i]));
    }

    std::vector<bcn::ParsedApiResult> entries;
    entries.reserve(bcn::API_COUNT);
    std::vector<bcn::ZipBundleEntry> collectedEntries;
    std::vector<std::string> looseFilesToDelete;
    looseFilesToDelete.push_back(unifiedReportName);

    int totalFail = 0;
    int totalReqSkip = 0;
    bool anyDied = false;

    for (int i = 0; i < (int)bcn::API_COUNT; i++) {
        bcn::GraphicsApi api = apis[i];
        const char* outFile = bcn::VariantResultFilename(api);
        const char* capsFile = bcn::VariantCapsFilename(api);
        DeleteFileA(outFile);
        DeleteFileA(capsFile);

        if (progress) {
            int estTotal = 0;
            int estFmt[bcn::DIAG_COUNT]{};
            bcn::EstimateGameSuiteTotals(opt, api, &estTotal, estFmt);
            progress->BeginApiStep((int)api, tags[i], estTotal, estFmt, i + 1, (int)bcn::API_COUNT);
            progress->SetActiveLabel(std::string(bcn::GameTagForApi(api)) + "_init", "starting");
        }

        int childExit = 2;
        bool childDied = false;
        bool spawnedOk = SpawnVerifySubprocess(opt, api, outFile, progress, &childExit, &childDied);
        bcn::ParsedApiResult pr = bcn::LoadAndParseApiResultFile(
            tags[i], outFile, spawnedOk && !childDied, childExit);
        if (childDied) pr.processDied = true;
        entries.push_back(pr);

        bcn::ZipBundleEntry resZe;
        if (bcn::ReadFileToZipEntry(outFile, bcn::MakeApiResultArchivePath(outFile), &resZe)) {
            collectedEntries.push_back(std::move(resZe));
            looseFilesToDelete.push_back(outFile);
        }
        bcn::ZipBundleEntry capsZe;
        if (bcn::ReadFileToZipEntry(capsFile, bcn::MakeApiCapsArchivePath(capsFile), &capsZe)) {
            collectedEntries.push_back(std::move(capsZe));
            looseFilesToDelete.push_back(capsFile);
        }

        SnapshotAndRemoveApiWrapperLogs(tags[i], exePfx, collectedEntries);
        CollectFailPngsInDotForZip(tags[i], collectedEntries, looseFilesToDelete);

        if (pr.processDied) anyDied = true;
        totalFail += pr.fail;
        totalReqSkip += pr.requiredSkipped;

        if (perApiOut) {
            perApiOut[api] = bcn::VerifySummary{};
            perApiOut[api].pass = pr.pass;
            perApiOut[api].fail = pr.fail;
            perApiOut[api].skipped = pr.skipped;
            perApiOut[api].required_skipped = pr.requiredSkipped;
            perApiOut[api].limited = pr.limited;
            perApiOut[api].uploads = pr.uploads;
            perApiOut[api].not_run = pr.notRun;
            perApiOut[api].exit_code = pr.processDied ? 1 : pr.summaryExitCode;
        }
    }

    if (progress) progress->SetActiveLabel("zip_bundle", "packaging");

    std::vector<std::string> dumpFilesToDelete;
    {
        WIN32_FIND_DATAA fd{};
        HANDLE hDump = FindFirstFileA("BCnBench_Dumps\\*", &fd);
        if (hDump != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::string diskPath = std::string("BCnBench_Dumps\\") + fd.cFileName;
                bcn::ZipBundleEntry dumpZe;
                if (bcn::ReadFileToZipEntry(diskPath.c_str(), bcn::MakeDumpArchivePath(fd.cFileName), &dumpZe)) {
                    collectedEntries.push_back(std::move(dumpZe));
                    dumpFilesToDelete.push_back(std::move(diskPath));
                }
            } while (FindNextFileA(hDump, &fd));
            FindClose(hDump);
        }
    }

    std::string unifiedBody = bcn::FormatUnifiedSuiteReport(entries, archTag, opt.quick);
    std::vector<std::string> manifestPaths;
    manifestPaths.reserve(collectedEntries.size() + 1);
    manifestPaths.push_back(unifiedReportName);
    for (const auto& ce : collectedEntries) manifestPaths.push_back(ce.archivePath);
    std::string finalReportBody = bcn::AppendBundleManifestSection(unifiedBody, manifestPaths);

    std::vector<bcn::ZipBundleEntry> finalZipEntries;
    finalZipEntries.reserve(collectedEntries.size() + 1);
    bcn::AddTextZipEntry(finalZipEntries, unifiedReportName, finalReportBody);
    for (auto& ce : collectedEntries) finalZipEntries.push_back(std::move(ce));

    bool bundledOk = bcn::WriteZipArchiveAtomic(bundleZipName, finalZipEntries);
    if (bundledOk) {
        for (const auto& lp : looseFilesToDelete) DeleteFileA(lp.c_str());
        CleanupWrapperLogsInKnownDirs(exePfx);
        for (const auto& dp : dumpFilesToDelete) DeleteFileA(dp.c_str());
        if (!dumpFilesToDelete.empty()) RemoveDirectoryA("BCnBench_Dumps");
    } else {
        std::FILE* fp = std::fopen(unifiedReportName, "wb");
        if (fp) {
            std::fwrite(finalReportBody.data(), 1, finalReportBody.size(), fp);
            std::fclose(fp);
        }
    }
    if (outBundledZip) *outBundledZip = bundledOk;

    if (totalFail > 0 || anyDied) return 1;
    if (totalReqSkip > 0) return 2;
    return 0;
}

static int RunSingleApiHeadless(const bcn::Options& opt, bcn::VerifySummary* summaryOut,
                                bcn::VerifyProgressTracker* progress,
                                const bcn::ApiCapabilities* cachedCaps = nullptr) {
    const char* outPath = bcn::VariantResultFilename(opt.api);
    bcn::PrepareCleanCacheEnvironment(opt);
    switch (opt.api) {
        case bcn::API_DX9:
            return bcn::RunGameSuiteDx9(opt, outPath, summaryOut, progress);
        case bcn::API_DX12:
            return bcn::RunGameSuiteDx12(opt, outPath, summaryOut, progress);
        case bcn::API_GL:
            return bcn::RunGameSuiteGl(opt, outPath, summaryOut, progress, cachedCaps);
        case bcn::API_VK:
            return bcn::RunGameSuiteVk(opt, outPath, summaryOut, progress, cachedCaps);
        case bcn::API_DX11:
        default:
            return bcn::RunGameSuiteDx11(nullptr, nullptr, opt, outPath, summaryOut, progress);
    }
}

static bcn::Options CollectLauncherOptions(bcn::GraphicsApi api) {
    bcn::Options opt{};
    opt.full = true;
    opt.verify = true;
    opt.api = api;
    opt.force_bc = (gApp.chkForceBc && SendMessageW(gApp.chkForceBc, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opt.dump_png = (!gApp.chkDumpPng || SendMessageW(gApp.chkDumpPng, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opt.clean_cache = (!gApp.chkCleanCache || SendMessageW(gApp.chkCleanCache, BM_GETCHECK, 0, 0) == BST_CHECKED);
    return opt;
}

struct SuiteWorkerArgs {
    HWND hwnd = nullptr;
    bcn::Options opt{};
    bcn::GraphicsApi api = bcn::API_DX11;
};

struct SuiteWorkerResult {
    bcn::GraphicsApi api = bcn::API_DX11;
    bcn::VerifySummary summary{};
    int exitCode = 2;
};

static DWORD WINAPI SuiteWorkerProc(LPVOID param) {
    SuiteWorkerArgs* argsPtr = static_cast<SuiteWorkerArgs*>(param);
    SuiteWorkerArgs args = *argsPtr;
    delete argsPtr;

    auto* res = new SuiteWorkerResult{};
    res->api = args.api;
    gProgress.Reset();

    int estTotal = 0;
    int estFmt[bcn::DIAG_COUNT]{};
    bcn::EstimateGameSuiteTotals(args.opt, args.api, &estTotal, estFmt);
    gProgress.Start((int)args.api, bcn::ApiTag(args.api), estTotal, estFmt, 0, false, 1, 1);

    const bcn::ApiCapabilities* cached =
        gApp.caps[args.api].probed ? &gApp.caps[args.api] : nullptr;
    res->exitCode = RunSingleApiHeadless(args.opt, &res->summary, &gProgress, cached);

    RefreshUnifiedReportFromDisk(args.opt.quick);
    gProgress.Finish();

    if (!gApp.appClosing && IsWindow(args.hwnd)) {
        if (!PostMessageW(args.hwnd, WM_APP_SUITE_DONE, 0, reinterpret_cast<LPARAM>(res))) {
            delete res;
        }
    } else {
        delete res;
    }
    return 0;
}

struct RunAllWorkerArgs {
    HWND hwnd = nullptr;
    bcn::Options opt{};
};

struct RunAllWorkerResult {
    bcn::VerifySummary perApi[bcn::API_COUNT]{};
    bool bundledZip = false;
    int exitCode = 2;
};

static DWORD WINAPI RunAllWorkerProc(LPVOID param) {
    RunAllWorkerArgs* argsPtr = static_cast<RunAllWorkerArgs*>(param);
    RunAllWorkerArgs args = *argsPtr;
    delete argsPtr;

    auto* res = new RunAllWorkerResult{};
    res->exitCode = RunUnifiedAllApis(args.opt, res->perApi, &res->bundledZip, &gProgress);
    gProgress.Finish();

    if (!gApp.appClosing && IsWindow(args.hwnd)) {
        if (!PostMessageW(args.hwnd, WM_APP_RUNALL_DONE, 0, reinterpret_cast<LPARAM>(res))) {
            delete res;
        }
    } else {
        delete res;
    }
    return 0;
}

static std::string BuildLiveStatusText(const bcn::VerifyProgressSnapshot& snap) {
    const std::string dur = bcn::FormatDurationCompact(snap.elapsed_ms());
    char buf[256];
    const char* caseStr = snap.active_case.empty() ? "initializing" : snap.active_case.c_str();
    if (snap.is_stalled(bcn::kDefaultVerifyStallMs)) {
        double stallSec = (double)snap.stalled_ms() / 1000.0;
        std::snprintf(buf, sizeof(buf), "[!] STALL %.1fs (%s %d/%d) %s | %s",
                      stallSec, snap.api_tag.c_str(), snap.completed_cases, snap.total_cases, caseStr, dur.c_str());
    } else if (snap.is_suite) {
        std::snprintf(buf, sizeof(buf), "Suite [%d/%d %s] %d/%d: %s | %s",
                      snap.suite_step, snap.suite_total, snap.api_tag.c_str(),
                      snap.completed_cases, snap.total_cases, caseStr, dur.c_str());
    } else {
        std::snprintf(buf, sizeof(buf), "Running %s %d/%d: %s | %s",
                      snap.api_tag.c_str(), snap.completed_cases, snap.total_cases, caseStr, dur.c_str());
    }
    return std::string(buf);
}

static void StartSingleGameSuite() {
    if (gApp.suiteRunning) return;
    bcn::GraphicsApi api = gApp.activeApi;
    ShutdownLiveViewport();
    EnsureApiProbed(api);
    gApp.passRows[api] = BuildDefaultPassRows(api);
    if (!gApp.caps[api].available) {
        SyncUiControls();
        InvalidateRect(gApp.hwnd, nullptr, FALSE);
        return;
    }

    bcn::Options opt = CollectLauncherOptions(api);
    int estTotal = 0;
    int estFmt[bcn::DIAG_COUNT]{};
    bcn::EstimateGameSuiteTotals(opt, api, &estTotal, estFmt);
    gProgress.Start((int)api, bcn::ApiTag(api), estTotal, estFmt, 0, false, 1, 1);

    gApp.suiteRunning = true;
    gApp.suiteIsAll = false;
    gApp.suiteFollowApi = false;
    gApp.animTick = 0;
    gApp.statusText = BuildLiveStatusText(gProgress.Snapshot());
    SyncUiControls();

    auto* wargs = new SuiteWorkerArgs{ gApp.hwnd, opt, api };
    HANDLE hThread = CreateThread(nullptr, 0, SuiteWorkerProc, wargs, 0, nullptr);
    if (!hThread) {
        delete wargs;
        gProgress.Finish();
        gApp.suiteRunning = false;
        SyncUiControls();
        gApp.statusText = "Failed to start game suite worker thread.";
        InvalidateRect(gApp.hwnd, nullptr, FALSE);
        return;
    }
    gApp.workerThread = hThread;
    SetTimer(gApp.hwnd, IDT_VERIFY_ANIM, 85, nullptr);
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void StartRunAllSuites() {
    if (gApp.suiteRunning) return;
    ShutdownLiveViewport();
    bcn::Options opt = CollectLauncherOptions(bcn::API_DX9);
    opt.api_all = true;

    for (int i = 0; i < (int)bcn::API_COUNT; i++) {
        gApp.passRows[i] = BuildDefaultPassRows((bcn::GraphicsApi)i);
    }

    int estTotal = 0;
    int estFmt[bcn::DIAG_COUNT]{};
    bcn::EstimateGameSuiteTotals(opt, bcn::API_DX9, &estTotal, estFmt);
    gProgress.Start(0, "DX9", estTotal, estFmt, 0, true, 1, (int)bcn::API_COUNT);

    gApp.suiteFollowApi = true;
    if (gApp.viewOverview || gApp.viewSummary || gApp.activeApi != bcn::API_DX9) {
        SwitchSelectedApi(bcn::API_DX9);
    }

    gApp.suiteRunning = true;
    gApp.suiteIsAll = true;
    gApp.animTick = 0;
    gApp.statusText = BuildLiveStatusText(gProgress.Snapshot());
    SyncUiControls();

    auto* wargs = new RunAllWorkerArgs{ gApp.hwnd, opt };
    HANDLE hThread = CreateThread(nullptr, 0, RunAllWorkerProc, wargs, 0, nullptr);
    if (!hThread) {
        delete wargs;
        gProgress.Finish();
        gApp.suiteRunning = false;
        gApp.suiteIsAll = false;
        gApp.suiteFollowApi = false;
        SyncUiControls();
        gApp.statusText = "Failed to start Run All worker thread.";
        InvalidateRect(gApp.hwnd, nullptr, FALSE);
        return;
    }
    gApp.workerThread = hThread;
    SetTimer(gApp.hwnd, IDT_VERIFY_ANIM, 85, nullptr);
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void SetApiControlsVisible(bool show) {
    HWND ctrls[] = {
        gApp.btnRunSuite, gApp.btnToggleTech, gApp.btnCopyCaps, gApp.btnSaveReport,
        gApp.btnToggleAdv, gApp.btnPreviewToggle
    };
    for (HWND h : ctrls) {
        if (h) ShowWindow(h, show ? SW_SHOW : SW_HIDE);
    }
    int advCmd = (show && gApp.showAdvanced) ? SW_SHOW : SW_HIDE;
    if (gApp.chkForceBc)    ShowWindow(gApp.chkForceBc, advCmd);
    if (gApp.chkDumpPng)    ShowWindow(gApp.chkDumpPng, advCmd);
    if (gApp.chkCleanCache) ShowWindow(gApp.chkCleanCache, advCmd);
}

static void SwitchToOverview() {
    ShutdownLiveViewport();
    gApp.viewOverview = true;
    gApp.viewSummary = false;
    gApp.ovScrollVk = 0;
    gApp.ovScrollGl = 0;
    EnsureApiProbed(bcn::API_VK);
    StartGlProbeAsync();
    SetApiControlsVisible(false);
    if (gApp.btnOverviewCopy)    ShowWindow(gApp.btnOverviewCopy, SW_SHOW);
    if (gApp.btnOverviewRefresh) ShowWindow(gApp.btnOverviewRefresh, SW_SHOW);
    gApp.statusText = bcn::Tr(bcn::STR_OVERVIEW_STATUS_READY);
    SyncUiControls();
    if (gApp.hwnd) InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void SwitchToSummary() {
    ShutdownLiveViewport();
    gApp.viewSummary = true;
    gApp.viewOverview = false;
    SetApiControlsVisible(false);
    if (gApp.btnOverviewCopy)    ShowWindow(gApp.btnOverviewCopy, SW_HIDE);
    if (gApp.btnOverviewRefresh) ShowWindow(gApp.btnOverviewRefresh, SW_HIDE);
    SyncUiControls();
    if (gApp.hwnd) InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void SwitchSelectedApi(bcn::GraphicsApi nextApi) {
    if (gApp.vpActive && gApp.vpApi != nextApi) {
        ShutdownLiveViewport();
    }
    gApp.vpErr.clear();
    gApp.activeApi = nextApi;
    gApp.viewOverview = false;
    gApp.viewSummary = false;
    EnsureApiProbed(nextApi);
    if (gApp.passRows[nextApi].empty()) {
        gApp.passRows[nextApi] = BuildDefaultPassRows(nextApi);
    }
    RefreshPassRowsFromResultFile(nextApi, gApp.passRows[nextApi]);

    if (gApp.btnOverviewCopy)    ShowWindow(gApp.btnOverviewCopy, SW_HIDE);
    if (gApp.btnOverviewRefresh) ShowWindow(gApp.btnOverviewRefresh, SW_HIDE);
    SetApiControlsVisible(true);

    if (gApp.hwnd) {
        SetWindowTextW(gApp.hwnd, bcn::Utf8ToWide(bcn::VariantWindowTitle(nextApi)).c_str());
    }

    const bcn::ApiCapabilities& c = gApp.caps[nextApi];
    if (!c.available) {
        gApp.statusText = std::string(bcn::ApiDisplayName(nextApi)) + " unavailable: " + c.unavailableReason;
    } else if (gApp.hasSummary[nextApi]) {
        const bcn::VerifySummary& s = gApp.summaries[nextApi];
        char sbuf[256];
        std::snprintf(sbuf, sizeof(sbuf), "%s (%s): %d PASS | %d FAIL | %d SKIP -> %s",
                      bcn::ApiDisplayName(nextApi), bcn::GameTitleForApi(nextApi),
                      s.pass, s.fail, s.skipped, bcn::VariantResultFilename(nextApi));
        gApp.statusText = sbuf;
    } else {
        gApp.statusText = std::string(bcn::ApiDisplayName(nextApi)) + " (" +
                          bcn::GameTitleForApi(nextApi) + ") - " + bcn::Tr(bcn::STR_CARD_READY_SUB);
    }
    SyncUiControls();
    if (gApp.hwnd) InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void SyncUiControls() {
    bcn::UiLanguage lang = bcn::GetCurrentLanguage();
    bool rtl = bcn::IsRtl(lang);
    if (gApp.hwnd) {
        LONG_PTR ex = GetWindowLongPtrW(gApp.hwnd, GWL_EXSTYLE);
        LONG_PTR desired = rtl ? (ex | WS_EX_LAYOUTRTL) : (ex & ~WS_EX_LAYOUTRTL);
        if (desired != ex) {
            SetWindowLongPtrW(gApp.hwnd, GWL_EXSTYLE, desired);
            SetWindowPos(gApp.hwnd, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        }
    }

    if (gApp.btnTabOverview)  SetWindowTextW(gApp.btnTabOverview,  bcn::TrW(bcn::STR_TAB_OVERVIEW, lang).c_str());
    if (gApp.btnTabDx9)       SetWindowTextW(gApp.btnTabDx9,       bcn::TrW(bcn::STR_TAB_DX9, lang).c_str());
    if (gApp.btnTabDx11)      SetWindowTextW(gApp.btnTabDx11,      bcn::TrW(bcn::STR_TAB_DX11, lang).c_str());
    if (gApp.btnTabDx12)      SetWindowTextW(gApp.btnTabDx12,      bcn::TrW(bcn::STR_TAB_DX12, lang).c_str());
    if (gApp.btnTabGl)        SetWindowTextW(gApp.btnTabGl,        bcn::TrW(bcn::STR_TAB_GL, lang).c_str());
    if (gApp.btnTabVk)        SetWindowTextW(gApp.btnTabVk,        bcn::TrW(bcn::STR_TAB_VK, lang).c_str());
    if (gApp.btnRunAll)       SetWindowTextW(gApp.btnRunAll,       bcn::TrW(bcn::STR_BTN_RUN_ALL_SUITES, lang).c_str());
    if (gApp.btnExitApp)      SetWindowTextW(gApp.btnExitApp,      bcn::TrW(bcn::STR_BTN_EXIT, lang).c_str());

    if (gApp.btnOverviewCopy)    SetWindowTextW(gApp.btnOverviewCopy,    bcn::TrW(bcn::STR_OVERVIEW_COPY_INFO, lang).c_str());
    if (gApp.btnOverviewRefresh) SetWindowTextW(gApp.btnOverviewRefresh, bcn::TrW(bcn::STR_OVERVIEW_BTN_REFRESH, lang).c_str());

    if (gApp.btnRunSuite) SetWindowTextW(gApp.btnRunSuite, bcn::TrW(bcn::STR_BTN_RUN_GAME_SUITE, lang).c_str());
    if (gApp.btnToggleTech) {
        SetWindowTextW(gApp.btnToggleTech,
                       bcn::TrW(gApp.showTechDetails ? bcn::STR_BTN_TECH_DETAILS_HIDE : bcn::STR_BTN_TECH_DETAILS_SHOW, lang).c_str());
    }
    if (gApp.btnCopyCaps)   SetWindowTextW(gApp.btnCopyCaps,   bcn::TrW(bcn::STR_BTN_COPY_CAPS, lang).c_str());
    if (gApp.btnSaveReport) SetWindowTextW(gApp.btnSaveReport, bcn::TrW(bcn::STR_BTN_SAVE_REPORT, lang).c_str());
    if (gApp.btnToggleAdv) {
        SetWindowTextW(gApp.btnToggleAdv,
                       bcn::TrW(gApp.showAdvanced ? bcn::STR_BTN_ADV_OPTIONS_HIDE : bcn::STR_BTN_ADV_OPTIONS_SHOW, lang).c_str());
    }
    if (gApp.chkForceBc)    SetWindowTextW(gApp.chkForceBc,    bcn::TrW(bcn::STR_CHK_FORCE_BC, lang).c_str());
    if (gApp.chkDumpPng)    SetWindowTextW(gApp.chkDumpPng,    bcn::TrW(bcn::STR_CHK_DUMP_PNG, lang).c_str());
    if (gApp.chkCleanCache) SetWindowTextW(gApp.chkCleanCache, bcn::TrW(bcn::STR_CHK_CLEAN_CACHE, lang).c_str());

    if (gApp.btnPreviewToggle) {
        std::wstring lbl = (gApp.vpMode == bcn::MODE_RAW) ? L"Mode: RAW RGBA8" : L"Mode: All BCn (Game)";
        SetWindowTextW(gApp.btnPreviewToggle, lbl.c_str());
        EnableWindow(gApp.btnPreviewToggle, (gApp.vpActive && !gApp.suiteRunning) ? TRUE : FALSE);
    }

    const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
    if (gApp.btnRunSuite) EnableWindow(gApp.btnRunSuite, (!gApp.suiteRunning && c.available) ? TRUE : FALSE);
    if (gApp.btnRunAll)   EnableWindow(gApp.btnRunAll,   (!gApp.suiteRunning) ? TRUE : FALSE);
}

static void LayoutControls(int cw, int ch) {
    bcn::UiLanguage lang = bcn::GetCurrentLanguage();
    bool rtl = bcn::IsRtl(lang);

    int tabH = 30;
    int tabGap = 6;
    int runAllW = 190;
    int exitW = 76;
    int langW = 148;
    int tabW = std::min(108, std::max(70, (cw - 36 - runAllW - 14 - exitW - 12 - langW - 24 - tabGap * 5) / 6));

    if (!rtl) {
        if (gApp.btnTabOverview) MoveWindow(gApp.btnTabOverview, 18, 9, tabW, tabH, TRUE);
        if (gApp.btnTabDx9)      MoveWindow(gApp.btnTabDx9,      18 + (tabW + tabGap) * 1, 9, tabW, tabH, TRUE);
        if (gApp.btnTabDx11)     MoveWindow(gApp.btnTabDx11,     18 + (tabW + tabGap) * 2, 9, tabW, tabH, TRUE);
        if (gApp.btnTabDx12)     MoveWindow(gApp.btnTabDx12,     18 + (tabW + tabGap) * 3, 9, tabW, tabH, TRUE);
        if (gApp.btnTabGl)       MoveWindow(gApp.btnTabGl,       18 + (tabW + tabGap) * 4, 9, tabW, tabH, TRUE);
        if (gApp.btnTabVk)       MoveWindow(gApp.btnTabVk,       18 + (tabW + tabGap) * 5, 9, tabW, tabH, TRUE);
        int rx = 18 + tabW * 6 + tabGap * 5 + 14;
        if (gApp.btnRunAll)      MoveWindow(gApp.btnRunAll,  rx, 9, runAllW, tabH, TRUE);
        if (gApp.btnExitApp)     MoveWindow(gApp.btnExitApp, rx + runAllW + 10, 9, exitW, tabH, TRUE);
        if (gApp.comboLang)      MoveWindow(gApp.comboLang,  cw - langW - 18, 10, langW, 160, TRUE);
    } else {
        if (gApp.btnTabOverview) MoveWindow(gApp.btnTabOverview, cw - 18 - tabW, 9, tabW, tabH, TRUE);
        if (gApp.btnTabDx9)      MoveWindow(gApp.btnTabDx9,      cw - 18 - (tabW + tabGap) * 1 - tabW, 9, tabW, tabH, TRUE);
        if (gApp.btnTabDx11)     MoveWindow(gApp.btnTabDx11,     cw - 18 - (tabW + tabGap) * 2 - tabW, 9, tabW, tabH, TRUE);
        if (gApp.btnTabDx12)     MoveWindow(gApp.btnTabDx12,     cw - 18 - (tabW + tabGap) * 3 - tabW, 9, tabW, tabH, TRUE);
        if (gApp.btnTabGl)       MoveWindow(gApp.btnTabGl,       cw - 18 - (tabW + tabGap) * 4 - tabW, 9, tabW, tabH, TRUE);
        if (gApp.btnTabVk)       MoveWindow(gApp.btnTabVk,       cw - 18 - (tabW + tabGap) * 5 - tabW, 9, tabW, tabH, TRUE);
        int rx = cw - 18 - tabW * 6 - tabGap * 5 - 14 - runAllW;
        if (gApp.btnRunAll)      MoveWindow(gApp.btnRunAll,  rx, 9, runAllW, tabH, TRUE);
        if (gApp.btnExitApp)     MoveWindow(gApp.btnExitApp, rx - 10 - exitW, 9, exitW, tabH, TRUE);
        if (gApp.comboLang)      MoveWindow(gApp.comboLang,  18, 10, langW, 160, TRUE);
    }

    int yCards = kTopBarH + 12;
    int cardPad = 18;
    int cardGap = 16;
    int cardW = std::max(380, (cw - 2 * cardPad - cardGap) / 2);
    int cardH = ch - yCards - 38;
    int cardAx = !rtl ? cardPad : (cardPad + cardW + cardGap);
    int cardBx = !rtl ? (cardPad + cardW + cardGap) : cardPad;

    int btnW = (cardW - 40) / 2;
    if (gApp.btnOverviewCopy)    MoveWindow(gApp.btnOverviewCopy,    cardAx + 16, yCards + cardH - 42, 190, 30, TRUE);
    if (gApp.btnOverviewRefresh) MoveWindow(gApp.btnOverviewRefresh, cardAx + 216, yCards + cardH - 42, 160, 30, TRUE);

    int yBtnA = yCards + 122;
    if (gApp.btnRunSuite)   MoveWindow(gApp.btnRunSuite,   cardAx + 16, yBtnA, btnW + 24, 34, TRUE);
    if (gApp.btnToggleTech) MoveWindow(gApp.btnToggleTech, cardAx + 16 + btnW + 32, yBtnA, btnW - 24, 34, TRUE);

    int yBotA = yCards + cardH - 38;
    if (gApp.btnCopyCaps)   MoveWindow(gApp.btnCopyCaps,   cardAx + 16, yBotA, btnW, 28, TRUE);
    if (gApp.btnSaveReport) MoveWindow(gApp.btnSaveReport, cardAx + 16 + btnW + 8, yBotA, btnW, 28, TRUE);

    int yBtnB = yCards + 98;
    if (gApp.btnToggleAdv)     MoveWindow(gApp.btnToggleAdv,     cardBx + 16, yBtnB, btnW, 30, TRUE);
    if (gApp.btnPreviewToggle) MoveWindow(gApp.btnPreviewToggle, cardBx + 16 + btnW + 8, yBtnB, btnW, 30, TRUE);

    bool showAdvNow = !gApp.viewOverview && !gApp.viewSummary && gApp.showAdvanced;
    int advCmd = showAdvNow ? SW_SHOW : SW_HIDE;
    int yAdv = yCards + 136;
    if (gApp.chkForceBc) {
        MoveWindow(gApp.chkForceBc, cardBx + 22, yAdv, cardW - 44, 20, TRUE);
        ShowWindow(gApp.chkForceBc, advCmd);
    }
    if (gApp.chkDumpPng) {
        MoveWindow(gApp.chkDumpPng, cardBx + 22, yAdv + 22, cardW - 44, 20, TRUE);
        ShowWindow(gApp.chkDumpPng, advCmd);
    }
    if (gApp.chkCleanCache) {
        MoveWindow(gApp.chkCleanCache, cardBx + 22, yAdv + 44, cardW - 44, 20, TRUE);
        ShowWindow(gApp.chkCleanCache, advCmd);
    }

    ResizeLiveViewportIfPresent();
}

static void DrawSolidBorderRect(HDC hdc, int x, int y, int w, int h, COLORREF fillCol, COLORREF borderCol) {
    HBRUSH fillB = CreateSolidBrush(fillCol);
    RECT r{ x, y, x + w, y + h };
    FillRect(hdc, &r, fillB);
    DeleteObject(fillB);

    HPEN pen = CreatePen(PS_SOLID, 1, borderCol);
    HGDIOBJ oldP = SelectObject(hdc, pen);
    HGDIOBJ oldB = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, x, y, x + w, y + h);
    SelectObject(hdc, oldP);
    SelectObject(hdc, oldB);
    DeleteObject(pen);
}

static void DrawGdiSpinner(HDC hdc, int cx, int cy, int radius, int tick, COLORREF col, COLORREF bgCol) {
    constexpr double kPi = 3.14159265358979323846;
    const int r = (int)GetRValue(col), g = (int)GetGValue(col), b = (int)GetBValue(col);
    const int bgR = (int)GetRValue(bgCol), bgG = (int)GetGValue(bgCol), bgB = (int)GetBValue(bgCol);
    for (int s = 0; s < 8; s++) {
        int age = (tick - s) & 7;
        double alpha = std::max(0.18, 1.0 - (double)age * 0.11);
        int cr = (int)(bgR + (double)(r - bgR) * alpha);
        int cg = (int)(bgG + (double)(g - bgG) * alpha);
        int cb = (int)(bgB + (double)(b - bgB) * alpha);
        double ang = ((double)s * 2.0 * kPi) / 8.0;
        int x1 = cx + (int)std::lround(std::cos(ang) * ((double)radius * 0.42));
        int y1 = cy + (int)std::lround(std::sin(ang) * ((double)radius * 0.42));
        int x2 = cx + (int)std::lround(std::cos(ang) * (double)radius);
        int y2 = cy + (int)std::lround(std::sin(ang) * (double)radius);
        HPEN spPen = CreatePen(PS_SOLID, 2, RGB(cr, cg, cb));
        HGDIOBJ op = SelectObject(hdc, spPen);
        MoveToEx(hdc, x1, y1, nullptr);
        LineTo(hdc, x2, y2);
        SelectObject(hdc, op);
        DeleteObject(spPen);
    }
}

static void DrawGdiStallWarningIcon(HDC hdc, int cx, int cy, int radius, int tick) {
    bool pulseHi = ((tick / 4) & 1) == 0;
    COLORREF fillC = pulseHi ? RGB(245, 158, 11) : RGB(217, 119, 6);
    HBRUSH br = CreateSolidBrush(fillC);
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(180, 83, 9));
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pen);
    Ellipse(hdc, cx - radius, cy - radius, cx + radius, cy + radius);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);

    HPEN exPen = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
    op = SelectObject(hdc, exPen);
    MoveToEx(hdc, cx, cy - radius / 2, nullptr);
    LineTo(hdc, cx, cy + 1);
    MoveToEx(hdc, cx, cy + radius / 2 - 1, nullptr);
    LineTo(hdc, cx, cy + radius / 2);
    SelectObject(hdc, op);
    DeleteObject(exPen);
}

static void DrawSummaryCards(HDC hdc, int cw, int ch, bcn::UiLanguage lang, bool rtl) {
    int yCards = kTopBarH + 12;
    int cardPad = 18;
    int cardW = cw - 2 * cardPad;
    int cardH = ch - yCards - 38;
    UINT txtAlign = (rtl ? (DT_RIGHT | DT_RTLREADING) : DT_LEFT);

    DrawSolidBorderRect(hdc, cardPad, yCards, cardW, cardH, RGB(255, 255, 255), RGB(203, 213, 225));
    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    RECT titleR{ cardPad + 16, yCards + 14, cardPad + cardW - 16, yCards + 40 };
    DrawTextW(hdc, bcn::TrW(bcn::STR_RUNALL_SUMMARY_TITLE, lang).c_str(), -1, &titleR, txtAlign | DT_SINGLELINE);

    int totalPass = 0, totalFail = 0, totalSkip = 0;
    int rowY = yCards + 58;
    for (int i = 0; i < (int)bcn::API_COUNT; i++) {
        bcn::GraphicsApi api = (bcn::GraphicsApi)i;
        const bcn::VerifySummary& ssum = gApp.summaries[i];
        bool has = gApp.hasSummary[i];
        if (has) {
            totalPass += ssum.pass;
            totalFail += ssum.fail;
            totalSkip += ssum.skipped;
        }
        DrawSolidBorderRect(hdc, cardPad + 16, rowY, cardW - 32, 42, RGB(248, 250, 252), RGB(226, 232, 240));
        SelectObject(hdc, gApp.uiBoldFont);
        SetTextColor(hdc, (has && ssum.fail > 0) ? RGB(185, 28, 28) : RGB(15, 23, 42));
        char line[320];
        if (has) {
            std::snprintf(line, sizeof(line), "%s (%s): PASS %d | FAIL %d | SKIP %d (exit=%d)",
                          bcn::ApiDisplayName(api), bcn::GameTitleForApi(api),
                          ssum.pass, ssum.fail, ssum.skipped, ssum.exit_code);
        } else {
            std::snprintf(line, sizeof(line), "%s (%s): -",
                          bcn::ApiDisplayName(api), bcn::GameTitleForApi(api));
        }
        RECT rowR{ cardPad + 28, rowY, cardPad + cardW - 28, rowY + 42 };
        DrawTextW(hdc, bcn::Utf8ToWide(line).c_str(), -1, &rowR, txtAlign | DT_VCENTER | DT_SINGLELINE);
        rowY += 50;
    }

    char tot[256];
    std::snprintf(tot, sizeof(tot), "TOTAL: PASS %d | FAIL %d | SKIP %d   ->   %s",
                  totalPass, totalFail, totalSkip, bcn::UnifiedBundleFilename(bcn::VariantArchTag()));
    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, totalFail > 0 ? RGB(185, 28, 28) : RGB(22, 101, 52));
    RECT totR{ cardPad + 16, rowY + 12, cardPad + cardW - 16, rowY + 42 };
    DrawTextW(hdc, bcn::Utf8ToWide(tot).c_str(), -1, &totR, txtAlign | DT_SINGLELINE);
}

static void DrawOverviewCards(HDC hdc, int cw, int ch, bcn::UiLanguage lang, bool rtl) {
    int yCards = kTopBarH + 12;
    int cardPad = 18;
    int cardGap = 16;
    int cardW = std::max(380, (cw - 2 * cardPad - cardGap) / 2);
    int cardH = ch - yCards - 38;
    int cardAx = !rtl ? cardPad : (cardPad + cardW + cardGap);
    int cardBx = !rtl ? (cardPad + cardW + cardGap) : cardPad;
    UINT txtAlign = (rtl ? (DT_RIGHT | DT_RTLREADING) : DT_LEFT);
    auto yn = [](bool b) { return b ? L"YES" : L"NO"; };
    auto fmtBadges = [](const bcn::ApiCapabilities& c) {
        const char* labels[bcn::DIAG_COUNT] = { "BC1", "BC2", "BC3", "BC4", "BC5", "BC6H", "BC7" };
        std::wstring s;
        for (int i = 0; i < bcn::DIAG_COUNT; i++) {
            if (i) s += L"  ";
            s += bcn::Utf8ToWide(labels[i]);
            s += c.fmtSupported[i] ? L" OK" : L" --";
        }
        return s;
    };

    auto drawScrollBody = [&](const std::wstring& text, int cardX, RECT& viewOut, RECT& trackOut, RECT& thumbOut,
                              int& scrollOff, int& maxScrollOut, int& viewHOut) {
        RECT view{ cardX + 16, yCards + 48, cardX + cardW - 16, yCards + cardH - 56 };
        RECT meas = view;
        int contentH = DrawTextW(hdc, text.c_str(), -1, &meas, txtAlign | DT_WORDBREAK | DT_EXPANDTABS | DT_CALCRECT);
        int viewH = view.bottom - view.top;
        bool scrollable = contentH > viewH;
        if (scrollable) {
            RECT meas2 = view;
            meas2.right -= 14;
            contentH = DrawTextW(hdc, text.c_str(), -1, &meas2, txtAlign | DT_WORDBREAK | DT_EXPANDTABS | DT_CALCRECT);
        }
        maxScrollOut = std::max(0, contentH - viewH);
        viewHOut = viewH;
        if (scrollOff > maxScrollOut) scrollOff = maxScrollOut;
        if (scrollOff < 0) scrollOff = 0;
        viewOut = view;
        trackOut = {};
        thumbOut = {};
        RECT clip = view;
        if (scrollable) clip.right -= 14;
        int savedDc = SaveDC(hdc);
        IntersectClipRect(hdc, clip.left, clip.top, clip.right, clip.bottom);
        RECT dr = clip;
        dr.top -= scrollOff;
        dr.bottom = dr.top + std::max(contentH, viewH);
        DrawTextW(hdc, text.c_str(), -1, &dr, txtAlign | DT_WORDBREAK | DT_EXPANDTABS);
        RestoreDC(hdc, savedDc);
        if (scrollable) {
            RECT track{ view.right - 12, view.top, view.right - 2, view.bottom };
            int thumbH = std::max(24, (viewH * viewH) / std::max(1, contentH));
            int thumbY = view.top + (maxScrollOut > 0 ? (int)((long long)scrollOff * (viewH - thumbH) / maxScrollOut) : 0);
            RECT thumb{ track.left, thumbY, track.right, thumbY + thumbH };
            trackOut = track;
            thumbOut = thumb;
            DrawSolidBorderRect(hdc, track.left, track.top, track.right - track.left, track.bottom - track.top, RGB(226, 232, 240), RGB(203, 213, 225));
            DrawSolidBorderRect(hdc, thumb.left, thumb.top, thumb.right - thumb.left, thumb.bottom - thumb.top, RGB(148, 163, 184), RGB(100, 116, 139));
        }
    };

    // Vulkan Card (DOOM Eternal)
    DrawSolidBorderRect(hdc, cardAx, yCards, cardW, cardH, RGB(255, 255, 255), RGB(203, 213, 225));
    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    RECT vtR{ cardAx + 16, yCards + 12, cardAx + cardW - 16, yCards + 36 };
    DrawTextW(hdc, (bcn::TrW(bcn::STR_OVERVIEW_VK_CARD, lang) + L" - DOOM Eternal [id Tech 7]").c_str(), -1, &vtR, txtAlign | DT_SINGLELINE);
    const bcn::ApiCapabilities& vk = gApp.caps[bcn::API_VK];
    std::wstring body;
    if (!vk.probed) {
        body = L"Probing...";
    } else if (!vk.available) {
        body = bcn::Utf8ToWide(vk.unavailableReason);
    } else {
        char ids[64];
        std::snprintf(ids, sizeof(ids), "0x%04X:0x%04X", vk.vendorId, vk.deviceId);
        body += bcn::Utf8ToWide(vk.gpuName) + L"\r\n";
        body += L"Vulkan: " + bcn::Utf8ToWide(vk.vkApiVersion) + L"\r\n";
        body += L"Driver: " + bcn::Utf8ToWide(vk.vkDriverName) + L" " +
                bcn::Utf8ToWide(vk.vkDriverInfo.empty() ? vk.driverVersion : vk.vkDriverInfo) + L"\r\n";
        body += L"Device: " + bcn::Utf8ToWide(ids) + L"\r\n";
        if (vk.vramMB) {
            char vb[64];
            std::snprintf(vb, sizeof(vb), "VRAM: %llu MB\r\n", vk.vramMB);
            body += bcn::Utf8ToWide(vb);
        }
        body += L"TexCompBC: " + std::wstring(yn(vk.vkTexCompBC)) + L"\r\n";
        body += L"SamplerAniso: " + std::wstring(yn(vk.vkSamplerAniso)) + L"\r\n";
        body += L"TimelineSemaphores: " + std::wstring(yn(vk.vkTimelineSemaphores)) + L"\r\n";
        body += L"DescriptorIndexing: " + std::wstring(yn(vk.vkDescriptorIndexing)) + L"\r\n";
        body += L"DynamicRendering: " + std::wstring(yn(vk.vkDynamicRendering)) + L"\r\n";
        body += fmtBadges(vk);
        if (!vk.vkLimitsText.empty()) body += L"\r\n\r\n---\r\n" + bcn::Utf8ToWide(vk.vkLimitsText);
        if (!vk.vkFeaturesText.empty()) body += L"\r\n\r\n---\r\nFeatures: " + bcn::Utf8ToWide(vk.vkFeaturesText);
        if (!vk.vkExtensionsList.empty()) {
            char eb[64];
            std::snprintf(eb, sizeof(eb), "Extensions (%d):\r\n", vk.vkExtensionCount);
            body += L"\r\n\r\n---\r\n" + bcn::Utf8ToWide(eb) + bcn::Utf8ToWide(vk.vkExtensionsList);
        }
    }
    SelectObject(hdc, gApp.uiFont);
    SetTextColor(hdc, RGB(30, 41, 59));
    drawScrollBody(body, cardAx, gApp.ovVkView, gApp.ovVkTrack, gApp.ovVkThumb, gApp.ovScrollVk, gApp.ovVkMaxScroll, gApp.ovVkViewH);

    // OpenGL Card (DOOM 2016 AZDO)
    DrawSolidBorderRect(hdc, cardBx, yCards, cardW, cardH, RGB(255, 255, 255), RGB(203, 213, 225));
    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    RECT gtR{ cardBx + 16, yCards + 12, cardBx + cardW - 16, yCards + 36 };
    DrawTextW(hdc, (bcn::TrW(bcn::STR_OVERVIEW_GL_CARD, lang) + L" - DOOM 2016 AZDO").c_str(), -1, &gtR, txtAlign | DT_SINGLELINE);
    const bcn::ApiCapabilities& gl = gApp.caps[bcn::API_GL];
    body.clear();
    if (gApp.glProbePending) {
        body = L"Probing...";
    } else if (!gl.probed) {
        body = L"Not probed yet";
    } else if (!gl.available) {
        body = bcn::Utf8ToWide(gl.unavailableReason);
    } else {
        char aniso[64];
        std::snprintf(aniso, sizeof(aniso), "%.1f", (double)gl.glMaxAniso);
        body += bcn::Utf8ToWide(gl.glRenderer) + L"\r\n";
        body += L"Vendor: " + bcn::Utf8ToWide(gl.glVendor) + L"\r\n";
        body += L"OpenGL: " + bcn::Utf8ToWide(gl.glVersion) + L"\r\n";
        body += L"GLSL: " + bcn::Utf8ToWide(gl.glSlVersion) + L"\r\n";
        body += L"MaxAniso: " + bcn::Utf8ToWide(aniso) + L"\r\n";
        body += L"S3TC (BC1-BC3): " + std::wstring(yn(gl.glS3tc)) + L"\r\n";
        body += L"RGTC (BC4/BC5): " + std::wstring(yn(gl.glRgtc)) + L"\r\n";
        body += L"BPTC (BC6H/BC7): " + std::wstring(yn(gl.glBptc)) + L"\r\n";
        body += L"AZDO DSA (4.5): " + std::wstring(yn(gl.glAzdoDsa)) + L"\r\n";
        body += L"BufferStorage: " + std::wstring(yn(gl.glAzdoBufferStorage)) + L"\r\n";
        body += L"MultiDrawIndirect: " + std::wstring(yn(gl.glAzdoMultiDrawIndirect)) + L"\r\n";
        body += L"ComputeShader: " + std::wstring(yn(gl.glComputeShader)) + L"\r\n";
        body += fmtBadges(gl);
        if (!gl.glLimitsText.empty()) body += L"\r\n\r\n---\r\n" + bcn::Utf8ToWide(gl.glLimitsText);
        if (!gl.glExtensionsList.empty()) {
            char eb[64];
            std::snprintf(eb, sizeof(eb), "Extensions (%d):\r\n", gl.glExtensionCount);
            body += L"\r\n\r\n---\r\n" + bcn::Utf8ToWide(eb) + bcn::Utf8ToWide(gl.glExtensionsList);
        }
    }
    SelectObject(hdc, gApp.uiFont);
    SetTextColor(hdc, RGB(30, 41, 59));
    drawScrollBody(body, cardBx, gApp.ovGlView, gApp.ovGlTrack, gApp.ovGlThumb, gApp.ovScrollGl, gApp.ovGlMaxScroll, gApp.ovGlViewH);
}

static void DrawApiDashboard(HDC hdc, int cw, int ch, bcn::UiLanguage lang, bool rtl) {
    int yCards = kTopBarH + 12;
    int cardPad = 18;
    int cardGap = 16;
    int cardW = std::max(380, (cw - 2 * cardPad - cardGap) / 2);
    int cardH = ch - yCards - 38;
    int cardAx = !rtl ? cardPad : (cardPad + cardW + cardGap);
    int cardBx = !rtl ? (cardPad + cardW + cardGap) : cardPad;
    UINT txtAlign = (rtl ? (DT_RIGHT | DT_RTLREADING) : DT_LEFT) | DT_SINGLELINE;

    bcn::GraphicsApi api = gApp.activeApi;
    const bcn::ApiCapabilities& c = gApp.caps[api];
    const bool hasSum = gApp.hasSummary[api];
    const bcn::VerifySummary& vs = gApp.summaries[api];
    if (gApp.suiteRunning) gProgress.MaybeRequestStallAbort();
    const bcn::VerifyProgressSnapshot liveSnap = gApp.suiteRunning ? gProgress.Snapshot() : bcn::VerifyProgressSnapshot{};
    const bool liveStalled = gApp.suiteRunning && liveSnap.is_stalled(bcn::kDefaultVerifyStallMs);

    // ==========================================
    // CARD A: Real-Game Pipeline & Pass Results
    // ==========================================
    DrawSolidBorderRect(hdc, cardAx, yCards, cardW, cardH, RGB(255, 255, 255), RGB(203, 213, 225));

    bcn::StringId gNameId = bcn::STR_GAME_NAME_DX11;
    bcn::StringId gDescId = bcn::STR_GAME_DESC_DX11;
    if (api == bcn::API_DX9)       { gNameId = bcn::STR_GAME_NAME_DX9;  gDescId = bcn::STR_GAME_DESC_DX9; }
    else if (api == bcn::API_DX12) { gNameId = bcn::STR_GAME_NAME_DX12; gDescId = bcn::STR_GAME_DESC_DX12; }
    else if (api == bcn::API_GL)   { gNameId = bcn::STR_GAME_NAME_GL;   gDescId = bcn::STR_GAME_DESC_GL; }
    else if (api == bcn::API_VK)   { gNameId = bcn::STR_GAME_NAME_VK;   gDescId = bcn::STR_GAME_DESC_VK; }

    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    RECT aTitleR{ cardAx + 16, yCards + 10, cardAx + cardW - 16, yCards + 34 };
    DrawTextW(hdc, bcn::TrW(gNameId, lang).c_str(), -1, &aTitleR, txtAlign | DT_END_ELLIPSIS);

    SelectObject(hdc, gApp.uiFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    RECT aSubR{ cardAx + 16, yCards + 34, cardAx + cardW - 16, yCards + 52 };
    DrawTextW(hdc, bcn::TrW(gDescId, lang).c_str(), -1, &aSubR, txtAlign | DT_END_ELLIPSIS);

    // Animated Status Banner
    int bannerX = cardAx + 16;
    int bannerY = yCards + 56;
    int bannerW = cardW - 32;
    int bannerH = 56;
    COLORREF banBg, banBorder, banText;
    std::wstring banTitle, banSub;
    if (gApp.suiteRunning) {
        std::string durStr = bcn::FormatDurationCompact(liveSnap.elapsed_ms());
        std::string activeCase = liveSnap.active_case.empty() ? "initializing" : liveSnap.active_case;
        char subBuf[256];
        if (liveStalled) {
            banBg = RGB(255, 251, 235);
            banBorder = ((gApp.animTick / 4) & 1) == 0 ? RGB(245, 158, 11) : RGB(217, 119, 6);
            banText = RGB(180, 83, 9);
            banTitle = bcn::TrW(bcn::STR_CARD_STALL_TITLE, lang);
            std::snprintf(subBuf, sizeof(subBuf), "%.1fs idle on %s | %s %d/%d | %s",
                          (double)liveSnap.stalled_ms() / 1000.0, activeCase.c_str(),
                          liveSnap.api_tag.c_str(), liveSnap.completed_cases, liveSnap.total_cases, durStr.c_str());
        } else {
            banBg = RGB(239, 246, 255);
            banBorder = RGB(147, 197, 253);
            banText = RGB(30, 64, 175);
            banTitle = bcn::TrW(bcn::STR_CARD_RUNNING_TITLE, lang) + L": " + bcn::Utf8ToWide(activeCase);
            std::snprintf(subBuf, sizeof(subBuf), "%s %d/%d - %s | %s",
                          liveSnap.api_tag.c_str(), liveSnap.completed_cases, liveSnap.total_cases,
                          activeCase.c_str(), durStr.c_str());
        }
        banSub = bcn::Utf8ToWide(subBuf);
    } else if (!c.available) {
        banBg = RGB(254, 242, 242); banBorder = RGB(254, 202, 202); banText = RGB(153, 27, 27);
        banTitle = bcn::TrW(bcn::STR_CARD_UNAVAIL_TITLE, lang);
        banSub = bcn::Utf8ToWide(c.unavailableReason);
    } else if (hasSum) {
        if (vs.fail == 0) {
            banBg = RGB(240, 253, 244); banBorder = RGB(187, 247, 208); banText = RGB(22, 101, 52);
            banTitle = bcn::TrW(bcn::STR_CARD_ALL_PASSED_TITLE, lang);
            banSub = std::to_wstring(vs.pass) + L" " + bcn::TrW(bcn::STR_STAT_PASS, lang) +
                     L" | " + std::to_wstring(vs.skipped) + L" " + bcn::TrW(bcn::STR_STAT_SKIP, lang);
        } else {
            banBg = RGB(254, 242, 242); banBorder = RGB(254, 202, 202); banText = RGB(153, 27, 27);
            banTitle = bcn::TrW(bcn::STR_CARD_FAIL_TITLE, lang);
            banSub = std::to_wstring(vs.fail) + L" " + bcn::TrW(bcn::STR_STAT_FAIL, lang) +
                     L" / " + std::to_wstring(vs.pass) + L" " + bcn::TrW(bcn::STR_STAT_PASS, lang);
        }
    } else {
        banBg = RGB(240, 249, 255); banBorder = RGB(186, 230, 253); banText = RGB(3, 105, 161);
        banTitle = bcn::TrW(bcn::STR_CARD_READY_TITLE, lang);
        banSub = bcn::TrW(bcn::STR_CARD_READY_SUB, lang);
    }
    DrawSolidBorderRect(hdc, bannerX, bannerY, bannerW, bannerH, banBg, banBorder);

    int textLeft = bannerX + 12;
    int textRight = bannerX + bannerW - 12;
    if (gApp.suiteRunning) {
        int iconCx = !rtl ? (bannerX + 24) : (bannerX + bannerW - 24);
        int iconCy = bannerY + 25;
        if (liveStalled) DrawGdiStallWarningIcon(hdc, iconCx, iconCy, 10, gApp.animTick);
        else             DrawGdiSpinner(hdc, iconCx, iconCy, 10, gApp.animTick, RGB(2, 132, 199), banBg);
        if (!rtl) textLeft += 28;
        else textRight -= 28;
    }
    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, banText);
    RECT btr{ textLeft, bannerY + 6, textRight, bannerY + 26 };
    DrawTextW(hdc, banTitle.c_str(), -1, &btr, txtAlign);
    SelectObject(hdc, gApp.uiFont);
    RECT bsr{ textLeft, bannerY + 27, textRight, bannerY + 46 };
    DrawTextW(hdc, banSub.c_str(), -1, &bsr, txtAlign | DT_END_ELLIPSIS);

    if (gApp.suiteRunning) {
        int bx0 = bannerX + 1, bx1 = bannerX + bannerW - 1;
        int bw0 = std::max(10, bx1 - bx0);
        int by0 = bannerY + bannerH - 6, by1 = bannerY + bannerH - 1;
        RECT trR{ bx0, by0, bx1, by1 };
        HBRUSH trBr = CreateSolidBrush(liveStalled ? RGB(253, 230, 138) : RGB(219, 234, 254));
        FillRect(hdc, &trR, trBr);
        DeleteObject(trBr);
        int fillW = std::max(std::min(bw0, 18), (int)(bw0 * std::max(0.0f, std::min(1.0f, liveSnap.fraction()))));
        RECT flR{ !rtl ? bx0 : (bx1 - fillW), by0, !rtl ? (bx0 + fillW) : bx1, by1 };
        HBRUSH flBr = CreateSolidBrush(liveStalled ? RGB(245, 158, 11) : RGB(2, 132, 199));
        FillRect(hdc, &flR, flBr);
        DeleteObject(flBr);
    }

    // 6-Column Game Pass Results Table
    if (gApp.passRows[api].empty()) gApp.passRows[api] = BuildDefaultPassRows(api);
    const auto& rows = gApp.passRows[api];
    int dtY = yCards + 166;
    int dtW = bannerW;
    int techReserve = gApp.showTechDetails ? 56 : 0;
    int dtH = std::max(140, (yCards + cardH - 46) - dtY - techReserve);
    int hdrH = 26;
    int rowCount = std::max(1, (int)rows.size());
    int rowH = std::max(22, std::min(34, (dtH - hdrH) / rowCount));
    int tblH = hdrH + rowH * (int)rows.size();

    DrawSolidBorderRect(hdc, bannerX, dtY, dtW, tblH, RGB(255, 255, 255), RGB(203, 213, 225));
    DrawSolidBorderRect(hdc, bannerX, dtY, dtW, hdrH, RGB(241, 245, 249), RGB(203, 213, 225));

    int cPassX = bannerX + 8;
    int cStatX = bannerX + (int)(dtW * 0.36);
    int cMsX   = bannerX + (int)(dtW * 0.51);
    int cDelX  = bannerX + (int)(dtW * 0.62);
    int cLimX  = bannerX + (int)(dtW * 0.75);
    int cBarX  = bannerX + (int)(dtW * 0.87);
    int cBarW  = std::max(24, bannerX + dtW - 8 - cBarX);

    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, RGB(51, 65, 85));
    auto drawHdrCol = [&](int x, int w, bcn::StringId sid) {
        RECT hr{ x, dtY, x + w, dtY + hdrH };
        DrawTextW(hdc, bcn::TrW(sid, lang).c_str(), -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    };
    drawHdrCol(cPassX, cStatX - cPassX - 4, bcn::STR_TBL_GAME_PASS);
    drawHdrCol(cStatX, cMsX   - cStatX - 4, bcn::STR_TBL_STATUS);
    drawHdrCol(cMsX,   cDelX  - cMsX - 4,   bcn::STR_TBL_MS);
    drawHdrCol(cDelX,  cLimX  - cDelX - 4,  bcn::STR_TBL_DELTA);
    drawHdrCol(cLimX,  cBarX  - cLimX - 4,  bcn::STR_TBL_LIMIT);
    drawHdrCol(cBarX,  cBarW,               bcn::STR_TBL_PROGRESS);

    HPEN rowPen = CreatePen(PS_SOLID, 1, RGB(226, 232, 240));
    const bool liveMatches = gApp.suiteRunning && (liveSnap.api == (int)api);
    for (size_t i = 0; i < rows.size(); i++) {
        int ry = dtY + hdrH + (int)i * rowH;
        if (i > 0) {
            HGDIOBJ op = SelectObject(hdc, rowPen);
            MoveToEx(hdc, bannerX + 1, ry, nullptr);
            LineTo(hdc, bannerX + dtW - 1, ry);
            SelectObject(hdc, op);
        }
        const UiPassRow& rw = rows[i];

        SelectObject(hdc, gApp.uiBoldFont);
        SetTextColor(hdc, RGB(15, 23, 42));
        RECT pr{ cPassX, ry, cStatX - 4, ry + rowH };
        DrawTextA(hdc, rw.caseName.c_str(), -1, &pr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        std::wstring stW = bcn::TrW(bcn::STR_STAT_READY, lang);
        COLORREF stCol = RGB(100, 116, 139);
        COLORREF barCol = RGB(203, 213, 225);
        float frac = 0.08f;
        if (liveMatches && liveSnap.active_case == rw.caseName) {
            stW = bcn::TrW(liveStalled ? bcn::STR_STAT_STALL : bcn::STR_STAT_TESTING, lang);
            stCol = liveStalled ? RGB(180, 83, 9) : RGB(2, 132, 199);
            barCol = stCol;
            frac = 0.55f;
        } else if (rw.hasResult) {
            if (rw.skipped) {
                stW = bcn::TrW(bcn::STR_STAT_SKIP, lang);
                stCol = RGB(100, 116, 139);
                barCol = RGB(148, 163, 184);
                frac = 0.35f;
            } else if (rw.failed) {
                stW = bcn::TrW(bcn::STR_STAT_FAIL, lang);
                stCol = RGB(220, 38, 38);
                barCol = RGB(220, 38, 38);
                frac = 1.0f;
            } else {
                stW = bcn::TrW(bcn::STR_STAT_PASS, lang);
                stCol = RGB(5, 150, 105);
                barCol = RGB(16, 185, 129);
                frac = 1.0f;
            }
        }

        SelectObject(hdc, gApp.uiBoldFont);
        SetTextColor(hdc, stCol);
        RECT sr{ cStatX, ry, cMsX - 4, ry + rowH };
        DrawTextW(hdc, stW.c_str(), -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(hdc, gApp.monoFont);
        SetTextColor(hdc, RGB(30, 41, 59));
        char msBuf[24] = "--";
        if (rw.hasResult && !rw.skipped) std::snprintf(msBuf, sizeof(msBuf), "%d", rw.ms);
        RECT mr{ cMsX, ry, cDelX - 4, ry + rowH };
        DrawTextA(hdc, msBuf, -1, &mr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        char delBuf[32] = "--";
        if (rw.hasResult && !rw.skipped && !rw.isOptional) {
            std::snprintf(delBuf, sizeof(delBuf), "%.4f", rw.maxDelta);
        }
        RECT dr{ cDelX, ry, cLimX - 4, ry + rowH };
        DrawTextA(hdc, delBuf, -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        char limBuf[32];
        if (rw.isOptional) std::snprintf(limBuf, sizeof(limBuf), "opt");
        else               std::snprintf(limBuf, sizeof(limBuf), "%.2f", rw.limit);
        SetTextColor(hdc, RGB(100, 116, 139));
        RECT lr{ cLimX, ry, cBarX - 4, ry + rowH };
        DrawTextA(hdc, limBuf, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int barH = 8;
        int barTop = ry + (rowH - barH) / 2;
        RECT trR{ cBarX, barTop, cBarX + cBarW, barTop + barH };
        HBRUSH trBr = CreateSolidBrush(RGB(226, 232, 240));
        FillRect(hdc, &trR, trBr);
        DeleteObject(trBr);
        int fillW = (int)(cBarW * frac);
        if (fillW > 0) {
            RECT flR{ cBarX, barTop, cBarX + fillW, barTop + barH };
            HBRUSH flBr = CreateSolidBrush(barCol);
            FillRect(hdc, &flR, flBr);
            DeleteObject(flBr);
        }
    }
    DeleteObject(rowPen);

    // Optional Technical Details strip below table
    if (gApp.showTechDetails) {
        int ty = dtY + tblH + 8;
        DrawSolidBorderRect(hdc, bannerX, ty, dtW, 48, RGB(248, 250, 252), RGB(203, 213, 225));
        const char* flbls[bcn::DIAG_COUNT] = { "BC1", "BC2", "BC3", "BC4", "BC5", "BC6H", "BC7" };
        std::string bLine = "BC Caps: ";
        for (int i = 0; i < bcn::DIAG_COUNT; i++) {
            bLine += flbls[i];
            if (c.fmtApiInapplicable[i]) bLine += ":NA ";
            else if (c.fmtSupported[i])  bLine += ":OK ";
            else                         bLine += ":NO ";
        }
        std::string feat;
        if (api == bcn::API_DX9)       feat = std::string("Tier: SM3.0=") + (c.dx9Sm3 ? "YES" : "NO") + " ATI2N=" + (c.dx9Ati2n ? "YES" : "NO");
        else if (api == bcn::API_DX11) feat = std::string("Tier: FL11.1=") + (c.dx11Fl11_1 ? "YES" : "NO");
        else if (api == bcn::API_DX12) feat = std::string("Tier: SM6.5Bindless=") + (c.dx12BindlessSm65 ? "YES" : "NO") +
                                              " AsyncComp=" + (c.dx12AsyncCompute ? "YES" : "NO") +
                                              " EnhBarriers=" + (c.dx12EnhancedBarriers ? "YES" : "NO");
        else if (api == bcn::API_GL)   feat = std::string("AZDO: DSA=") + (c.glAzdoDsa ? "YES" : "NO") +
                                              " BufStor=" + (c.glAzdoBufferStorage ? "YES" : "NO") +
                                              " MDI=" + (c.glAzdoMultiDrawIndirect ? "YES" : "NO");
        else                           feat = std::string("VK1.3: Timeline=") + (c.vkTimelineSemaphores ? "YES" : "NO") +
                                              " DescIdx=" + (c.vkDescriptorIndexing ? "YES" : "NO") +
                                              " DynRend=" + (c.vkDynamicRendering ? "YES" : "NO");

        SelectObject(hdc, gApp.monoFont);
        SetTextColor(hdc, RGB(30, 41, 59));
        RECT f1{ bannerX + 8, ty + 4, bannerX + dtW - 8, ty + 22 };
        DrawTextA(hdc, feat.c_str(), -1, &f1, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        SetTextColor(hdc, RGB(71, 85, 105));
        RECT f2{ bannerX + 8, ty + 24, bannerX + dtW - 8, ty + 44 };
        DrawTextA(hdc, bLine.c_str(), -1, &f2, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    // ==========================================
    // CARD B: Live Game Viewport & Options
    // ==========================================
    DrawSolidBorderRect(hdc, cardBx, yCards, cardW, cardH, RGB(255, 255, 255), RGB(203, 213, 225));

    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    RECT bTitleR{ cardBx + 16, yCards + 10, cardBx + cardW - 16, yCards + 34 };
    DrawTextW(hdc, bcn::TrW(bcn::STR_SEC_GAME_VIEWPORT, lang).c_str(), -1, &bTitleR, txtAlign);

    int gpuY = yCards + 38;
    int gpuW = cardW - 32;
    DrawSolidBorderRect(hdc, cardBx + 16, gpuY, gpuW, 52, RGB(248, 250, 252), RGB(226, 232, 240));
    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, c.available ? RGB(15, 23, 42) : RGB(185, 28, 28));
    RECT gnR{ cardBx + 24, gpuY + 5, cardBx + cardW - 24, gpuY + 24 };
    DrawTextA(hdc, c.gpuName.c_str(), -1, &gnR, txtAlign | DT_END_ELLIPSIS);
    SelectObject(hdc, gApp.monoFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    char drvBuf[160];
    std::snprintf(drvBuf, sizeof(drvBuf), "%s | Drv: %s | 0x%04X:0x%04X",
                  c.apiDetail.c_str(), c.driverVersion.empty() ? "--" : c.driverVersion.c_str(),
                  c.vendorId, c.deviceId);
    RECT dvR{ cardBx + 24, gpuY + 26, cardBx + cardW - 24, gpuY + 46 };
    DrawTextA(hdc, drvBuf, -1, &dvR, txtAlign | DT_END_ELLIPSIS);

    if (gApp.showAdvanced) {
        DrawSolidBorderRect(hdc, cardBx + 16, yCards + 132, gpuW, 74, RGB(248, 250, 252), RGB(226, 232, 240));
    }

    RECT vr = ComputeCardBViewportRect(cw, ch);
    if (!gApp.vpActive) {
        DrawSolidBorderRect(hdc, vr.left, vr.top, vr.right - vr.left, vr.bottom - vr.top,
                            RGB(15, 23, 42), RGB(51, 65, 85));
        SelectObject(hdc, gApp.uiFont);
        SetTextColor(hdc, RGB(148, 163, 184));
        std::wstring vpMsg = gApp.vpErr.empty()
            ? (L"Run Game Suite to launch live " + bcn::Utf8ToWide(bcn::GameTitleForApi(api)) + L" viewport")
            : bcn::Utf8ToWide(gApp.vpErr);
        DrawTextW(hdc, vpMsg.c_str(), -1, &vr, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
    }

    // Live Viewport Telemetry Bar under viewport
    SelectObject(hdc, gApp.monoFont);
    SetTextColor(hdc, gApp.vpActive ? RGB(5, 150, 105) : RGB(100, 116, 139));
    char vpBar[192];
    if (gApp.vpActive) {
        std::snprintf(vpBar, sizeof(vpBar), "%s | Draws %d | Tris %d | %.1f FPS (%.2f ms)",
                      ActiveViewportPipelineLabel(), ActiveViewportDraws(), ActiveViewportTris(),
                      gApp.vpFps, gApp.vpMs);
    } else {
        std::snprintf(vpBar, sizeof(vpBar), "Pipeline: %s | 256x256 Offscreen vs RGBA8", bcn::GameTitleForApi(api));
    }
    RECT vpBarR{ cardBx + 16, vr.bottom + 6, cardBx + cardW - 16, yCards + cardH - 8 };
    DrawTextA(hdc, vpBar, -1, &vpBarR, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void PaintSceneOffscreen(HDC hdc, int cw, int ch) {
    RECT full{ 0, 0, cw, ch };
    FillRect(hdc, &full, gApp.bgBrush);

    bcn::UiLanguage lang = bcn::GetCurrentLanguage();
    bool rtl = bcn::IsRtl(lang);

    // Top bar
    RECT topBarR{ 0, 0, cw, kTopBarH };
    FillRect(hdc, &topBarR, gApp.topBarBrush ? gApp.topBarBrush : gApp.bgBrush);
    HPEN topDivPen = CreatePen(PS_SOLID, 1, RGB(203, 213, 225));
    HGDIOBJ oldP = SelectObject(hdc, topDivPen);
    MoveToEx(hdc, 0, kTopBarH - 1, nullptr);
    LineTo(hdc, cw, kTopBarH - 1);
    SelectObject(hdc, oldP);
    DeleteObject(topDivPen);

    // Active tab underline
    int tabGap = 6;
    int runAllW = 190;
    int exitW = 76;
    int langW = 148;
    int tabW = std::min(108, std::max(70, (cw - 36 - runAllW - 14 - exitW - 12 - langW - 24 - tabGap * 5) / 6));
    int activeTabIdx = gApp.viewOverview ? 0 : (1 + (int)gApp.activeApi);
    int actX = 0;
    int actW = tabW;
    if (gApp.viewSummary) {
        actW = runAllW;
        actX = !rtl ? (18 + tabW * 6 + tabGap * 5 + 14)
                    : (cw - 18 - tabW * 6 - tabGap * 5 - 14 - runAllW);
    } else if (!rtl) {
        actX = 18 + activeTabIdx * (tabW + tabGap);
    } else {
        actX = cw - 18 - (activeTabIdx + 1) * tabW - activeTabIdx * tabGap;
    }
    RECT actR{ actX, kTopBarH - 3, actX + actW, kTopBarH };
    HBRUSH actBr = CreateSolidBrush(RGB(2, 132, 199));
    FillRect(hdc, &actR, actBr);
    DeleteObject(actBr);

    if (gApp.viewSummary)       DrawSummaryCards(hdc, cw, ch, lang, rtl);
    else if (gApp.viewOverview) DrawOverviewCards(hdc, cw, ch, lang, rtl);
    else                        DrawApiDashboard(hdc, cw, ch, lang, rtl);

    // Bottom status bar
    SetBkMode(hdc, TRANSPARENT);
    SelectObject(hdc, gApp.uiFont);
    const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
    COLORREF stCol = RGB(30, 41, 59);
    if (gApp.suiteRunning) stCol = RGB(2, 132, 199);
    else if (!gApp.viewOverview && !gApp.viewSummary && (!c.available || (gApp.hasSummary[gApp.activeApi] && gApp.summaries[gApp.activeApi].fail > 0))) {
        stCol = RGB(185, 28, 28);
    }
    SetTextColor(hdc, stCol);
    UINT txtAlign = (rtl ? (DT_RIGHT | DT_RTLREADING) : DT_LEFT) | DT_SINGLELINE;
    RECT stR{ 20, ch - 30, cw - 220, ch - 8 };
    DrawTextW(hdc, bcn::Utf8ToWide(gApp.statusText).c_str(), -1, &stR, txtAlign | DT_END_ELLIPSIS);

    SelectObject(hdc, gApp.monoFont);
    SetTextColor(hdc, RGB(100, 116, 139));
    char outNote[96];
    std::snprintf(outNote, sizeof(outNote), "Out: %s", bcn::VariantResultFilename(gApp.activeApi));
    RECT outR{ cw - 210, ch - 30, cw - 20, ch - 8 };
    DrawTextA(hdc, outNote, -1, &outR, DT_RIGHT | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void PaintWindow(HWND hWnd) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hWnd, &ps);
    RECT rc{};
    GetClientRect(hWnd, &rc);
    int cw = std::max(1, (int)(rc.right - rc.left));
    int ch = std::max(1, (int)(rc.bottom - rc.top));

    HDC memDc = CreateCompatibleDC(hdc);
    HBITMAP memBmp = CreateCompatibleBitmap(hdc, cw, ch);
    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

    PaintSceneOffscreen(memDc, cw, ch);
    BitBlt(hdc, 0, 0, cw, ch, memDc, 0, 0, SRCCOPY);

    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
    EndPaint(hWnd, &ps);
}

static void CreateUIControls(HWND hWnd, HINSTANCE hInst) {
    HDC scr = GetDC(nullptr);
    int logY = scr ? GetDeviceCaps(scr, LOGPIXELSY) : 96;
    if (scr) ReleaseDC(nullptr, scr);
    if (logY <= 0) logY = 96;

    auto mkFont = [&](int pt, int weight, const wchar_t* face) {
        return CreateFontW(-MulDiv(pt, logY, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           DEFAULT_QUALITY, DEFAULT_PITCH, face);
    };
    gApp.uiFont     = mkFont(9, FW_NORMAL, L"Segoe UI");
    gApp.uiBoldFont = mkFont(9, FW_BOLD,   L"Segoe UI");
    gApp.titleFont  = mkFont(11, FW_BOLD,  L"Segoe UI");
    gApp.monoFont   = mkFont(8, FW_NORMAL, L"Courier New");

    gApp.bgBrush     = CreateSolidBrush(RGB(248, 250, 252));
    gApp.topBarBrush = CreateSolidBrush(RGB(241, 245, 249));
    gApp.cardBrush   = CreateSolidBrush(RGB(255, 255, 255));

    auto mkBtn = [&](int id, const std::wstring& txt, DWORD extraStyle = 0) {
        HWND b = CreateWindowW(L"BUTTON", txt.c_str(),
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | extraStyle,
                               0, 0, 0, 0, hWnd, (HMENU)(intptr_t)id, hInst, nullptr);
        SendMessageW(b, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);
        return b;
    };

    gApp.btnTabOverview = mkBtn(ID_TAB_OVERVIEW, bcn::TrW(bcn::STR_TAB_OVERVIEW));
    gApp.btnTabDx9      = mkBtn(ID_TAB_DX9,      bcn::TrW(bcn::STR_TAB_DX9));
    gApp.btnTabDx11     = mkBtn(ID_TAB_DX11,     bcn::TrW(bcn::STR_TAB_DX11));
    gApp.btnTabDx12     = mkBtn(ID_TAB_DX12,     bcn::TrW(bcn::STR_TAB_DX12));
    gApp.btnTabGl       = mkBtn(ID_TAB_GL,       bcn::TrW(bcn::STR_TAB_GL));
    gApp.btnTabVk       = mkBtn(ID_TAB_VK,       bcn::TrW(bcn::STR_TAB_VK));
    gApp.btnRunAll      = mkBtn(ID_RUN_ALL,      bcn::TrW(bcn::STR_BTN_RUN_ALL_SUITES));
    gApp.btnExitApp     = mkBtn(ID_EXIT_APP,     bcn::TrW(bcn::STR_BTN_EXIT));

    gApp.comboLang = CreateWindowW(L"COMBOBOX", L"",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                   0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_COMBO_LANG, hInst, nullptr);
    SendMessageW(gApp.comboLang, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);
    for (int i = 0; i < bcn::LANG_COUNT; i++) {
        SendMessageW(gApp.comboLang, CB_ADDSTRING, 0,
                     (LPARAM)bcn::Utf8ToWide(bcn::LanguageName((bcn::UiLanguage)i)).c_str());
    }
    SendMessageW(gApp.comboLang, CB_SETCURSEL, (WPARAM)bcn::GetCurrentLanguage(), 0);

    gApp.btnOverviewCopy    = mkBtn(ID_OVERVIEW_COPY,    bcn::TrW(bcn::STR_OVERVIEW_COPY_INFO));
    gApp.btnOverviewRefresh = mkBtn(ID_OVERVIEW_REFRESH, bcn::TrW(bcn::STR_OVERVIEW_BTN_REFRESH));

    gApp.btnRunSuite   = mkBtn(ID_RUN_SUITE,   bcn::TrW(bcn::STR_BTN_RUN_GAME_SUITE), BS_DEFPUSHBUTTON);
    gApp.btnToggleTech = mkBtn(ID_TOGGLE_TECH, bcn::TrW(bcn::STR_BTN_TECH_DETAILS_SHOW));
    gApp.btnCopyCaps   = mkBtn(ID_COPY_CAPS,   bcn::TrW(bcn::STR_BTN_COPY_CAPS));
    gApp.btnSaveReport = mkBtn(ID_SAVE_REPORT, bcn::TrW(bcn::STR_BTN_SAVE_REPORT));

    gApp.btnToggleAdv     = mkBtn(ID_TOGGLE_ADV,     bcn::TrW(bcn::STR_BTN_ADV_OPTIONS_SHOW));
    gApp.btnPreviewToggle = mkBtn(ID_PREVIEW_TOGGLE, L"Mode: All BCn (Game)");

    auto mkChk = [&](int id, const std::wstring& txt, bool initChecked) {
        HWND c = CreateWindowW(L"BUTTON", txt.c_str(),
                               WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
                               0, 0, 0, 0, hWnd, (HMENU)(intptr_t)id, hInst, nullptr);
        SendMessageW(c, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);
        SendMessageW(c, BM_SETCHECK, initChecked ? BST_CHECKED : BST_UNCHECKED, 0);
        return c;
    };
    gApp.chkForceBc    = mkChk(ID_CHK_FORCE_BC,    bcn::TrW(bcn::STR_CHK_FORCE_BC), false);
    gApp.chkDumpPng    = mkChk(ID_CHK_DUMP_PNG,    bcn::TrW(bcn::STR_CHK_DUMP_PNG), true);
    gApp.chkCleanCache = mkChk(ID_CHK_CLEAN_CACHE, bcn::TrW(bcn::STR_CHK_CLEAN_CACHE), true);
}

static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            PaintWindow(hWnd);
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 920;
            mmi->ptMinTrackSize.y = 620;
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, RGB(15, 23, 42));
            SetBkColor(hdc, RGB(248, 250, 252));
            return (LRESULT)gApp.bgBrush;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (id == ID_TAB_OVERVIEW) SwitchToOverview();
            else if (id == ID_TAB_DX9)  SwitchSelectedApi(bcn::API_DX9);
            else if (id == ID_TAB_DX11) SwitchSelectedApi(bcn::API_DX11);
            else if (id == ID_TAB_DX12) SwitchSelectedApi(bcn::API_DX12);
            else if (id == ID_TAB_GL)   SwitchSelectedApi(bcn::API_GL);
            else if (id == ID_TAB_VK)   SwitchSelectedApi(bcn::API_VK);
            else if (id == ID_RUN_ALL)  StartRunAllSuites();
            else if (id == ID_RUN_SUITE) StartSingleGameSuite();
            else if (id == ID_EXIT_APP) PostMessageW(hWnd, WM_CLOSE, 0, 0);
            else if (id == ID_OVERVIEW_COPY) CopyOverviewInfoToClipboard();
            else if (id == ID_OVERVIEW_REFRESH) {
                gApp.caps[bcn::API_VK].probed = false;
                gApp.caps[bcn::API_GL].probed = false;
                EnsureApiProbed(bcn::API_VK);
                StartGlProbeAsync();
                InvalidateRect(hWnd, nullptr, FALSE);
            } else if (id == ID_COPY_CAPS) {
                CopyCapsToClipboardAndFile();
            } else if (id == ID_SAVE_REPORT) {
                SaveReport();
            } else if (id == ID_PREVIEW_TOGGLE && gApp.vpActive) {
                gApp.vpMode = (gApp.vpMode == bcn::MODE_RAW) ? bcn::MODE_COUNT : bcn::MODE_RAW;
                SyncUiControls();
                InvalidateRect(hWnd, nullptr, FALSE);
            } else if (id == ID_TOGGLE_TECH) {
                gApp.showTechDetails = !gApp.showTechDetails;
                SyncUiControls();
                InvalidateRect(hWnd, nullptr, FALSE);
            } else if (id == ID_TOGGLE_ADV) {
                gApp.showAdvanced = !gApp.showAdvanced;
                SyncUiControls();
                RECT rc{}; GetClientRect(hWnd, &rc);
                LayoutControls(std::max(1, (int)(rc.right - rc.left)), std::max(1, (int)(rc.bottom - rc.top)));
                InvalidateRect(hWnd, nullptr, FALSE);
            } else if (id == ID_COMBO_LANG && code == CBN_SELCHANGE) {
                int idx = (int)SendMessageW(gApp.comboLang, CB_GETCURSEL, 0, 0);
                if (idx >= 0 && idx < bcn::LANG_COUNT) {
                    bcn::SetCurrentLanguage((bcn::UiLanguage)idx);
                    SyncUiControls();
                    RECT rc{}; GetClientRect(hWnd, &rc);
                    LayoutControls(std::max(1, (int)(rc.right - rc.left)), std::max(1, (int)(rc.bottom - rc.top)));
                    InvalidateRect(hWnd, nullptr, TRUE);
                }
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) PostMessageW(hWnd, WM_CLOSE, 0, 0);
            else if (wp == VK_RETURN && !gApp.viewOverview && !gApp.viewSummary) StartSingleGameSuite();
            return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                LayoutControls(std::max(1, (int)LOWORD(lp)), std::max(1, (int)HIWORD(lp)));
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            return 0;
        case WM_TIMER:
            if (wp == IDT_GL_PROBE) {
                KillTimer(hWnd, IDT_GL_PROBE);
                if (gApp.glProbePending) {
                    gApp.glProbeAbandoned.store(true);
                    gApp.glProbePending = false;
                    bcn::ApiCapabilities& c = gApp.caps[bcn::API_GL];
                    c.probed = true;
                    c.available = false;
                    c.unavailableReason = "OpenGL probe timed out";
                    InvalidateRect(hWnd, nullptr, FALSE);
                }
                return 0;
            }
            if (wp == IDT_VERIFY_ANIM && gApp.suiteRunning) {
                gApp.animTick++;
                bcn::VerifyProgressSnapshot snap = gProgress.Snapshot();
                if (gApp.suiteFollowApi && snap.is_suite && snap.state == bcn::VERIFY_RUNNING &&
                    snap.api >= 0 && snap.api < (int)bcn::API_COUNT &&
                    (bcn::GraphicsApi)snap.api != gApp.activeApi) {
                    SwitchSelectedApi((bcn::GraphicsApi)snap.api);
                }
                RefreshPassRowsFromResultFile(gApp.activeApi, gApp.passRows[gApp.activeApi]);
                gApp.statusText = BuildLiveStatusText(snap);
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            return 0;
        case WM_APP_GLPROBE: {
            auto* pending = reinterpret_cast<bcn::ApiCapabilities*>(lp);
            KillTimer(hWnd, IDT_GL_PROBE);
            if (pending) {
                if (!gApp.glProbeAbandoned.load()) gApp.caps[bcn::API_GL] = *pending;
                delete pending;
            }
            gApp.glProbePending = false;
            InvalidateRect(hWnd, nullptr, FALSE);
            return 0;
        }
        case WM_APP_SUITE_DONE: {
            auto* res = reinterpret_cast<SuiteWorkerResult*>(lp);
            KillTimer(hWnd, IDT_VERIFY_ANIM);
            if (gApp.workerThread) {
                WaitForSingleObject(gApp.workerThread, 2000);
                CloseHandle(gApp.workerThread);
                gApp.workerThread = nullptr;
            }
            gApp.suiteRunning = false;
            gApp.suiteIsAll = false;
            if (res) {
                gApp.hasSummary[res->api] = true;
                gApp.summaries[res->api] = res->summary;
                RefreshPassRowsFromResultFile(res->api, gApp.passRows[res->api]);
                char sbuf[256];
                std::snprintf(sbuf, sizeof(sbuf), "%s (%s): %d PASS | %d FAIL | %d SKIP -> %s (exit=%d)",
                              bcn::ApiDisplayName(res->api), bcn::GameTitleForApi(res->api),
                              res->summary.pass, res->summary.fail, res->summary.skipped,
                              bcn::VariantResultFilename(res->api), res->exitCode);
                gApp.statusText = sbuf;
                if (!gApp.viewOverview && !gApp.viewSummary && gApp.activeApi == res->api) {
                    LaunchLiveViewport(res->api);
                }
                delete res;
            }
            SyncUiControls();
            InvalidateRect(hWnd, nullptr, FALSE);
            return 0;
        }
        case WM_APP_RUNALL_DONE: {
            auto* res = reinterpret_cast<RunAllWorkerResult*>(lp);
            KillTimer(hWnd, IDT_VERIFY_ANIM);
            if (gApp.workerThread) {
                WaitForSingleObject(gApp.workerThread, 2000);
                CloseHandle(gApp.workerThread);
                gApp.workerThread = nullptr;
            }
            gApp.suiteRunning = false;
            gApp.suiteIsAll = false;
            gApp.suiteFollowApi = false;
            if (res) {
                int tp = 0, tf = 0, ts = 0;
                for (int i = 0; i < (int)bcn::API_COUNT; i++) {
                    gApp.hasSummary[i] = true;
                    gApp.summaries[i] = res->perApi[i];
                    RefreshPassRowsFromResultFile((bcn::GraphicsApi)i, gApp.passRows[i]);
                    tp += res->perApi[i].pass;
                    tf += res->perApi[i].fail;
                    ts += res->perApi[i].skipped;
                }
                char sbuf[256];
                std::snprintf(sbuf, sizeof(sbuf), "All Game Suites: %d PASS | %d FAIL | %d SKIP -> %s (exit=%d)",
                              tp, tf, ts,
                              res->bundledZip ? bcn::UnifiedBundleFilename(bcn::VariantArchTag())
                                              : bcn::UnifiedReportFilename(bcn::VariantArchTag()),
                              res->exitCode);
                gApp.statusText = sbuf;
                SwitchToSummary();
                delete res;
            }
            SyncUiControls();
            InvalidateRect(hWnd, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (gApp.viewOverview && !gApp.viewSummary) {
                POINT pt{ (int)(short)LOWORD(lp), (int)(short)HIWORD(lp) };
                ScreenToClient(hWnd, &pt);
                int step = (GET_WHEEL_DELTA_WPARAM(wp) / 120) * 48;
                if (PtInRect(&gApp.ovVkView, pt)) {
                    gApp.ovScrollVk -= step;
                    InvalidateRect(hWnd, nullptr, FALSE);
                } else if (PtInRect(&gApp.ovGlView, pt)) {
                    gApp.ovScrollGl -= step;
                    InvalidateRect(hWnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            if (gApp.viewOverview && !gApp.viewSummary) {
                POINT pt{ (int)(short)LOWORD(lp), (int)(short)HIWORD(lp) };
                auto hitCard = [&](const RECT& track, const RECT& thumb, bool isGl) -> bool {
                    if (thumb.right > thumb.left && PtInRect(&thumb, pt)) {
                        gApp.ovDragging = true;
                        gApp.ovDragIsGl = isGl;
                        gApp.ovDragGrab = pt.y - thumb.top;
                        SetCapture(hWnd);
                        return true;
                    }
                    if (track.right > track.left && PtInRect(&track, pt)) {
                        int& off = isGl ? gApp.ovScrollGl : gApp.ovScrollVk;
                        int mx = isGl ? gApp.ovGlMaxScroll : gApp.ovVkMaxScroll;
                        int vh = isGl ? gApp.ovGlViewH : gApp.ovVkViewH;
                        off += (pt.y < thumb.top) ? -vh : vh;
                        if (off > mx) off = mx;
                        if (off < 0) off = 0;
                        InvalidateRect(hWnd, nullptr, FALSE);
                        return true;
                    }
                    return false;
                };
                if (!hitCard(gApp.ovVkTrack, gApp.ovVkThumb, false)) hitCard(gApp.ovGlTrack, gApp.ovGlThumb, true);
            }
            break;
        }
        case WM_MOUSEMOVE: {
            if (gApp.ovDragging && gApp.viewOverview) {
                POINT pt{ (int)(short)LOWORD(lp), (int)(short)HIWORD(lp) };
                const RECT& track = gApp.ovDragIsGl ? gApp.ovGlTrack : gApp.ovVkTrack;
                const RECT& thumb = gApp.ovDragIsGl ? gApp.ovGlThumb : gApp.ovVkThumb;
                int& off = gApp.ovDragIsGl ? gApp.ovScrollGl : gApp.ovScrollVk;
                int mx = gApp.ovDragIsGl ? gApp.ovGlMaxScroll : gApp.ovVkMaxScroll;
                int trackH = track.bottom - track.top;
                int thumbH = thumb.bottom - thumb.top;
                if (trackH > thumbH && thumbH > 0) {
                    int newTop = pt.y - gApp.ovDragGrab;
                    off = (int)((long long)(newTop - track.top) * mx / (trackH - thumbH));
                    if (off > mx) off = mx;
                    if (off < 0) off = 0;
                    InvalidateRect(hWnd, nullptr, FALSE);
                }
            }
            break;
        }
        case WM_LBUTTONUP:
            if (gApp.ovDragging) {
                gApp.ovDragging = false;
                if (GetCapture() == hWnd) ReleaseCapture();
            }
            break;
        case WM_DESTROY:
            gApp.appClosing = true;
            KillTimer(hWnd, IDT_VERIFY_ANIM);
            KillTimer(hWnd, IDT_GL_PROBE);
            if (gApp.workerThread) {
                WaitForSingleObject(gApp.workerThread, 1000);
                CloseHandle(gApp.workerThread);
                gApp.workerThread = nullptr;
            }
            ShutdownLiveViewport();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wp, lp);
}

struct CliMonitorCtx {
    HANDLE stopEvent = nullptr;
    bcn::VerifyProgressTracker* tracker = nullptr;
    bool isTty = false;
};

static DWORD WINAPI CliMonitorProc(LPVOID param) {
    auto* ctx = static_cast<CliMonitorCtx*>(param);
    if (!ctx || !ctx->stopEvent || !ctx->tracker) return 0;

    int frameIdx = 0;
    bool wasStalled = false;
    int lastSuiteStep = -1;
    uint64_t lastPrintMs = 0;

    if (!ctx->isTty) {
        bcn::VerifyProgressSnapshot snap = ctx->tracker->Snapshot();
        std::fprintf(stderr, "%s\n", bcn::FormatCliProgressLine(snap, 0).c_str());
        std::fflush(stderr);
        lastSuiteStep = snap.suite_step;
        lastPrintMs = snap.now_ms;
    }

    while (WaitForSingleObject(ctx->stopEvent, 100) == WAIT_TIMEOUT) {
        bcn::VerifyProgressSnapshot snap = ctx->tracker->Snapshot();
        const bool stalled = snap.is_stalled(bcn::kDefaultVerifyStallMs);
        const std::string line = bcn::FormatCliProgressLine(snap, frameIdx++);
        if (ctx->isTty) {
            std::fprintf(stderr, "\r%-78s", line.c_str());
            std::fflush(stderr);
        } else {
            if (stalled != wasStalled || snap.suite_step != lastSuiteStep || (snap.now_ms - lastPrintMs) >= 5000ull) {
                std::fprintf(stderr, "%s\n", line.c_str());
                std::fflush(stderr);
                lastPrintMs = snap.now_ms;
            }
        }
        wasStalled = stalled;
        lastSuiteStep = snap.suite_step;
    }
    return 0;
}

} // namespace

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int) {
    bcn::Options cliOpt = bcn::ParseOptions(__argc, __argv);
    if (cliOpt.error != nullptr) {
        MessageBoxA(nullptr, cliOpt.error, bcn::VariantAppTitle(), MB_OK | MB_ICONERROR);
        ExitProcess(2);
    }

    if (cliOpt.verify) {
        char childBuf[16] = {};
        const bool isChildSubprocess =
            (GetEnvironmentVariableA("BCNBENCH_CHILD_SUBPROCESS", childBuf, sizeof(childBuf)) > 0 &&
             childBuf[0] == '1');

        HANDLE monThread = nullptr;
        HANDLE stopEvent = nullptr;
        CliMonitorCtx monCtx{};
        bool showCliProgress = !isChildSubprocess;
        bool cliIsTty = false;

        if (showCliProgress) {
            HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
            if (!hErr || hErr == INVALID_HANDLE_VALUE || GetFileType(hErr) == FILE_TYPE_UNKNOWN) {
                if (AttachConsole(ATTACH_PARENT_PROCESS)) {
                    std::freopen("CONOUT$", "w", stderr);
                    hErr = GetStdHandle(STD_ERROR_HANDLE);
                }
            }
            DWORD conMode = 0;
            cliIsTty = (hErr && hErr != INVALID_HANDLE_VALUE && GetConsoleMode(hErr, &conMode));

            if (cliOpt.api_all) {
                int estTotal = 0;
                int estFmt[bcn::DIAG_COUNT]{};
                bcn::EstimateGameSuiteTotals(cliOpt, bcn::API_DX9, &estTotal, estFmt);
                gProgress.Start(0, "DX9", estTotal, estFmt, 0, true, 1, (int)bcn::API_COUNT);
            } else {
                int estTotal = 0;
                int estFmt[bcn::DIAG_COUNT]{};
                bcn::EstimateGameSuiteTotals(cliOpt, cliOpt.api, &estTotal, estFmt);
                gProgress.Start((int)cliOpt.api, bcn::ApiTag(cliOpt.api), estTotal, estFmt, 0, false, 1, 1);
            }

            stopEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
            if (stopEvent) {
                monCtx.stopEvent = stopEvent;
                monCtx.tracker = &gProgress;
                monCtx.isTty = cliIsTty;
                monThread = CreateThread(nullptr, 0, CliMonitorProc, &monCtx, 0, nullptr);
            }
        }

        int exitCode = 2;
        if (cliOpt.api_all) {
            exitCode = RunUnifiedAllApis(cliOpt, nullptr, nullptr, showCliProgress ? &gProgress : nullptr);
        } else {
            exitCode = RunSingleApiHeadless(cliOpt, nullptr, showCliProgress ? &gProgress : nullptr, nullptr);
        }

        if (showCliProgress) {
            gProgress.Finish();
            if (stopEvent) SetEvent(stopEvent);
            if (monThread) {
                WaitForSingleObject(monThread, 1000);
                CloseHandle(monThread);
            }
            if (stopEvent) CloseHandle(stopEvent);
            std::string finLine = bcn::FormatCliProgressLine(gProgress.Snapshot(), 0);
            if (cliIsTty) std::fprintf(stderr, "\r%-78s\n", finLine.c_str());
            else std::fprintf(stderr, "%s\n", finLine.c_str());
            std::fflush(stderr);
        }
        ExitProcess((UINT)exitCode);
    }

    gApp.hInst = hInst;
    gApp.activeApi = cliOpt.api;
    bcn::SetCurrentLanguage(bcn::DetectSystemLanguage());

    WNDCLASSA vwc{};
    vwc.style = CS_OWNDC;
    vwc.lpfnWndProc = DefWindowProcA;
    vwc.hInstance = hInst;
    vwc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    vwc.lpszClassName = "BCnBenchViewportClass";
    RegisterClassA(&vwc);

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"BCnBenchWindowClass";
    RegisterClassW(&wc);

    const int fsX = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int fsY = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int fsW = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    const int fsH = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
    gApp.hwnd = CreateWindowW(wc.lpszClassName, bcn::Utf8ToWide(bcn::VariantWindowTitle(gApp.activeApi)).c_str(),
                              WS_POPUP | WS_CLIPCHILDREN,
                              fsX, fsY, fsW, fsH, nullptr, nullptr, hInst, nullptr);

    CreateUIControls(gApp.hwnd, hInst);
    if (gApp.chkDumpPng && cliOpt.dump_png_explicit == 0) {
        SendMessageW(gApp.chkDumpPng, BM_SETCHECK, BST_UNCHECKED, 0);
    }
    if (gApp.chkCleanCache && !cliOpt.clean_cache) {
        SendMessageW(gApp.chkCleanCache, BM_SETCHECK, BST_UNCHECKED, 0);
    }
    if (gApp.chkForceBc && cliOpt.force_bc) {
        SendMessageW(gApp.chkForceBc, BM_SETCHECK, BST_CHECKED, 0);
    }

    if (cliOpt.api_explicit) SwitchSelectedApi(cliOpt.api);
    else SwitchToOverview();

    {
        RECT clientRc{};
        GetClientRect(gApp.hwnd, &clientRc);
        LayoutControls(std::max(1, (int)(clientRc.right - clientRc.left)),
                       std::max(1, (int)(clientRc.bottom - clientRc.top)));
    }
    SetWindowPos(gApp.hwnd, HWND_TOP, fsX, fsY, fsW, fsH, SWP_FRAMECHANGED | SWP_SHOWWINDOW);

    MSG msg{};
    double lastTime = NowMs();
    double fpsAccumMs = 0.0;
    int fpsFrames = 0;
    double lastHudPaintMs = lastTime;

    while (true) {
        if (!gApp.vpActive || gApp.viewOverview || gApp.viewSummary || gApp.suiteRunning) {
            BOOL r = GetMessageW(&msg, nullptr, 0, 0);
            if (r <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            lastTime = NowMs();
            continue;
        }

        if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        } else {
            double now = NowMs();
            double frameMs = std::max(0.05, now - lastTime);
            lastTime = now;
            RenderLiveViewportFrame((float)(frameMs / 1000.0));

            fpsAccumMs += frameMs;
            fpsFrames++;
            if (fpsAccumMs >= 300.0 && fpsFrames > 0) {
                gApp.vpMs = fpsAccumMs / (double)fpsFrames;
                gApp.vpFps = 1000.0 / std::max(0.01, gApp.vpMs);
                fpsAccumMs = 0.0;
                fpsFrames = 0;
            }
            if ((now - lastHudPaintMs) >= 250.0) {
                lastHudPaintMs = now;
                RECT rc{};
                GetClientRect(gApp.hwnd, &rc);
                RECT vr = ComputeCardBViewportRect(std::max(1, (int)(rc.right - rc.left)),
                                                   std::max(1, (int)(rc.bottom - rc.top)));
                RECT hudStrip{ vr.left, vr.bottom + 2, vr.right, vr.bottom + 26 };
                InvalidateRect(gApp.hwnd, &hudStrip, FALSE);
            }
        }
    }

    ShutdownLiveViewport();
    if (gApp.uiFont)     DeleteObject(gApp.uiFont);
    if (gApp.uiBoldFont) DeleteObject(gApp.uiBoldFont);
    if (gApp.titleFont)  DeleteObject(gApp.titleFont);
    if (gApp.monoFont)   DeleteObject(gApp.monoFont);
    if (gApp.bgBrush)     DeleteObject(gApp.bgBrush);
    if (gApp.topBarBrush) DeleteObject(gApp.topBarBrush);
    if (gApp.cardBrush)   DeleteObject(gApp.cardBrush);
    return 0;
}
