// BCnBenchLinux.cpp — Native Linux x64 Single-Button Real-Game BCnBench Console (OpenGL DOOM 2016 AZDO + Vulkan DOOM Eternal)
// Build:
//   g++ -O2 -std=c++17 -pthread native/linux/BCnBenchLinux.cpp native/bcn_i18n.cpp \
//     native/bcn_gl.cpp native/bcn_vk.cpp native/bcn_game_worlds.cpp native/bcn_game_suite.cpp \
//     native/bcn_result.cpp native/bcn_unified_report.cpp native/bcn_zip_bundle.cpp native/bcn_bc6h.cpp \
//     -o public/BCnBench_linux_x64 -lX11 -lGL -ldl -lpthread

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../bcn_bench_verify.hpp"
#include "../bcn_core.hpp"
#include "../bcn_dxvk_env.hpp"
#include "../bcn_game_worlds.hpp"
#include "../bcn_gl.hpp"
#include "../bcn_i18n.hpp"
#include "../bcn_options.hpp"
#include "../bcn_result.hpp"
#include "../bcn_unified_report.hpp"
#include "../bcn_vk.hpp"
#include "../bcn_zip_bundle.hpp"

namespace {

static constexpr const char* kLinuxAppTitle = "BCnBench Linux x64";
static constexpr int kTopBarH = 52;
static constexpr int kSidebarW = 290;

struct UiRect {
    int x = 0, y = 0, w = 0, h = 0;
    bool contains(int px, int py) const {
        return w > 0 && h > 0 && px >= x && px <= x + w && py >= y && py <= y + h;
    }
};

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
            std::string sk = ExtractToken(line, "skipped");
            std::string ok = ExtractToken(line, "ok");
            std::string nr = ExtractToken(line, "not_run");
            std::string ms = ExtractToken(line, "ms");
            std::string md = ExtractToken(line, "max_delta");
            std::string lim = ExtractToken(line, "limit");
            std::string rsn = ExtractToken(line, "reason");
            std::string nt = ExtractToken(line, "note");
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

struct LinuxAppState {
    Display* dpy = nullptr;
    int screen = 0;
    Window mainWin = 0;
    GC gc = nullptr;
    Atom wmDelete = 0;
    int winW = 1200;
    int winH = 740;

    int activeTab = 0; // 0=Overview, 1=OpenGL (DOOM 2016), 2=Vulkan (DOOM Eternal)
    bool showTechDetails = false;
    bool showAdvanced = false;
    bool optForceBc = false;
    bool optDumpPng = true;
    bool optCleanCache = true;

    bcn::ApiCapabilities capsGl{};
    bcn::ApiCapabilities capsVk{};
    bool hasSummaryGl = false;
    bool hasSummaryVk = false;
    bcn::VerifySummary summaryGl{};
    bcn::VerifySummary summaryVk{};
    std::vector<UiPassRow> passRowsGl;
    std::vector<UiPassRow> passRowsVk;

    // Single-worker runner (either single API or Run All GL+VK)
    bool runningSuite = false;
    bool runningAll = false;
    bcn::GraphicsApi runningApi = bcn::API_GL;
    std::atomic<bool> workerDone{false};
    std::thread workerThread;
    bcn::VerifyProgressTracker progress;
    bcn::VerifySummary workerSummary{};
    int workerExitCode = 0;
    std::string statusMsg = "Ready";

    // Live embedded real-game viewport (started after Run Game Suite completes)
    Window viewportWin = 0;
    bcn::GraphicsApi viewportApi = bcn::API_GL;
    bool viewportActive = false;
    bcn::TexMode viewportMode = bcn::MODE_COUNT; // MODE_COUNT = All BCn (Game), MODE_RAW = RGBA8
    float viewportTimeSec = 0.0f;
    double viewportFps = 0.0;
    double viewportMs = 0.0;
    std::string viewportErr;
    bcn::GlGameContext glCtxGame;
    bcn::VkGameContext vkCtxGame;

    // Hitboxes
    UiRect btnTab[3]{}; // Overview, OpenGL, Vulkan
    UiRect btnRunAll{};
    UiRect btnLang[5]{};
    UiRect btnExit{};

    UiRect btnRunGameSuite{};
    UiRect btnToggleTech{};
    UiRect btnToggleAdv{};
    UiRect btnCopyCaps{};
    UiRect btnSaveReport{};
    UiRect btnOverviewCopy{};
    UiRect btnRefreshProbe{};

    UiRect chkForceBc{};
    UiRect chkDumpPng{};
    UiRect chkCleanCache{};

    UiRect btnPreviewToggle{}; // Toggle RAW RGBA8 vs All BCn in active live viewport
};

static LinuxAppState gApp;

static unsigned long HexColor(unsigned int rgb) {
    Colormap cm = DefaultColormap(gApp.dpy, gApp.screen);
    XColor col{};
    col.red   = (unsigned short)(((rgb >> 16) & 0xFF) * 257);
    col.green = (unsigned short)(((rgb >> 8) & 0xFF) * 257);
    col.blue  = (unsigned short)((rgb & 0xFF) * 257);
    XAllocColor(gApp.dpy, cm, &col);
    return col.pixel;
}

static void FillRectRgb(int x, int y, int w, int h, unsigned int rgb) {
    if (w <= 0 || h <= 0) return;
    XSetForeground(gApp.dpy, gApp.gc, HexColor(rgb));
    XFillRectangle(gApp.dpy, gApp.mainWin, gApp.gc, x, y, (unsigned)w, (unsigned)h);
}

static void DrawBox(int x, int y, int w, int h, unsigned int fillRgb, unsigned int borderRgb) {
    if (w <= 0 || h <= 0) return;
    FillRectRgb(x, y, w, h, fillRgb);
    XSetForeground(gApp.dpy, gApp.gc, HexColor(borderRgb));
    XDrawRectangle(gApp.dpy, gApp.mainWin, gApp.gc, x, y, (unsigned)w, (unsigned)h);
}

static void DrawLabel(int x, int y, const std::string& text, unsigned int rgb) {
    if (text.empty()) return;
    XSetForeground(gApp.dpy, gApp.gc, HexColor(rgb));
    XDrawString(gApp.dpy, gApp.mainWin, gApp.gc, x, y, text.c_str(), (int)text.size());
}

static void DrawButton(const UiRect& r, const std::string& label, int style /*0=outline,1=primary,2=active,3=disabled*/) {
    unsigned int fill = (style == 1) ? 0x0284C7 : (style == 2 ? 0x1E293B : (style == 3 ? 0x0F172A : 0x131B29));
    unsigned int border = (style == 1) ? 0x38BDF8 : (style == 2 ? 0x38BDF8 : (style == 3 ? 0x1E293B : 0x334155));
    unsigned int fg = (style == 1) ? 0xFFFFFF : (style == 3 ? 0x475569 : 0xE2E8F0);
    DrawBox(r.x, r.y, r.w, r.h, fill, border);
    int tx = r.x + std::max(6, (r.w - (int)label.size() * 6) / 2);
    int ty = r.y + r.h / 2 + 4;
    DrawLabel(tx, ty, label, fg);
}

static bcn::GraphicsApi CurrentTabApi() {
    return (gApp.activeTab == 2) ? bcn::API_VK : bcn::API_GL;
}

static void EnsureProbed(bcn::GraphicsApi api) {
    if (api == bcn::API_VK) {
        if (!gApp.capsVk.probed) bcn::ProbeCapabilitiesVk(&gApp.capsVk);
    } else if (api == bcn::API_GL) {
        if (!gApp.capsGl.probed) bcn::ProbeCapabilitiesGl(&gApp.capsGl);
    }
}

static void ShutdownLiveViewport() {
    if (gApp.viewportActive) {
        if (gApp.viewportApi == bcn::API_VK) gApp.vkCtxGame.Shutdown();
        else gApp.glCtxGame.Shutdown();
        gApp.viewportActive = false;
    }
    if (gApp.viewportWin && gApp.dpy) {
        XUnmapWindow(gApp.dpy, gApp.viewportWin);
        XDestroyWindow(gApp.dpy, gApp.viewportWin);
        gApp.viewportWin = 0;
    }
}

static UiRect ComputeViewportRect() {
    int cw = std::max(880, gApp.winW);
    int ch = std::max(600, gApp.winH);
    int rightX = kSidebarW + 18;
    int rightW = std::max(380, cw - rightX - 18);
    int halfW = (rightW - 14) / 2;
    int vpX = rightX + halfW + 14;
    int vpY = kTopBarH + 14 + 78;
    int vpW = std::max(180, rightW - halfW - 14 - 24);
    int vpH = std::max(180, ch - vpY - 96);
    return { vpX + 12, vpY, vpW, vpH };
}

static void LaunchLiveViewport(bcn::GraphicsApi api) {
    ShutdownLiveViewport();
    gApp.viewportErr.clear();
    if (!gApp.dpy || (api != bcn::API_GL && api != bcn::API_VK)) return;
    EnsureProbed(api);
    const bcn::ApiCapabilities& caps = (api == bcn::API_VK) ? gApp.capsVk : gApp.capsGl;
    if (!caps.available) {
        gApp.viewportErr = caps.unavailableReason;
        return;
    }
    UiRect vr = ComputeViewportRect();
    gApp.viewportWin = XCreateSimpleWindow(gApp.dpy, gApp.mainWin, vr.x, vr.y,
                                           (unsigned)vr.w, (unsigned)vr.h, 1,
                                           HexColor(0x334155), HexColor(0x090D16));
    if (!gApp.viewportWin) {
        gApp.viewportErr = "Failed to create X11 viewport window";
        return;
    }
    XMapWindow(gApp.dpy, gApp.viewportWin);
    XFlush(gApp.dpy);

    std::string err;
    bool ok = false;
    if (api == bcn::API_VK) {
        ok = gApp.vkCtxGame.InitX11(gApp.dpy, (unsigned long)gApp.viewportWin, vr.w, vr.h,
                                    0xBC702026u, caps, &err, nullptr);
    } else {
        ok = gApp.glCtxGame.InitX11(gApp.dpy, (unsigned long)gApp.viewportWin, vr.w, vr.h,
                                    0xBC702026u, caps, &err, nullptr);
    }
    if (!ok) {
        XDestroyWindow(gApp.dpy, gApp.viewportWin);
        gApp.viewportWin = 0;
        gApp.viewportErr = err.empty() ? "Live viewport init failed" : err;
        return;
    }
    gApp.viewportApi = api;
    gApp.viewportActive = true;
    gApp.viewportMode = bcn::MODE_COUNT;
    gApp.viewportTimeSec = 0.0f;
}

static int EmitLinuxDxUnavailable(const bcn::Options& opt, bcn::GraphicsApi api,
                                  bcn::VerifySummary* summaryOut) {
    const char* outPath = bcn::VariantResultFilename(api);
    {
        FILE* cf = std::fopen(bcn::VariantCapsFilename(api), "wb");
        if (cf) {
            std::string msg = std::string(bcn::ApiDisplayName(api)) +
                " unavailable (Linux native build: Direct3D backends are Windows-only)\r\n";
            std::fwrite(msg.data(), 1, msg.size(), cf);
            std::fclose(cf);
        }
    }
    bcn::IncrementalResultWriter writer;
    writer.Open(outPath);
    int passCount = 0, failCount = 0, skippedCount = 0, requiredSkippedCount = 0;
    int infoSkippedCount = 0, notRunCount = 0, limitedCount = 0;
    auto emit = [&](const std::string& s) {
        writer.WriteLine(s);
        std::fprintf(stdout, "%s\n", s.c_str());
    };
    std::string tagLower = bcn::ApiTag(api);
    for (char& chrc : tagLower) chrc = (char)std::tolower((unsigned char)chrc);
    char hdr[512];
    std::snprintf(hdr, sizeof(hdr),
        "%s 2.0.0 api=%s arch=linux_x64 game=%s adapter=Linux_Direct3D_Unavailable mode=%s",
        bcn::VariantAppTitle(), tagLower.c_str(), bcn::GameTagForApi(api),
        opt.quick ? "quick" : "full");
    emit(hdr);
    auto recordRow = [&](const bcn::ResultRow& r, bool requiredIfSkipped) {
        emit(bcn::FormatResult(r));
        if (r.not_run) { notRunCount++; return; }
        if (r.skipped) {
            skippedCount++;
            if (requiredIfSkipped) requiredSkippedCount++;
            else infoSkippedCount++;
        } else {
            if (r.max_delta <= r.limit && r.reason.empty()) passCount++;
            else failCount++;
        }
        if (r.known_limitation || r.forced) limitedCount++;
    };
    bcn::AppendGameUnavailableRows(api, opt, recordRow);
    emit(bcn::FormatEngageResultComment(tagLower.c_str(), bcn::DxvkEngageInfo{}));
    emit("# error=device_unavailable");
    int effReqSkip = std::max(1, requiredSkippedCount);
    emit(bcn::FormatSummary(passCount, failCount, skippedCount, limitedCount, 0, effReqSkip));
    writer.Close();
    int ec = bcn::ExitCode(failCount, effReqSkip);
    if (summaryOut) {
        *summaryOut = bcn::VerifySummary{
            passCount, failCount, skippedCount, effReqSkip,
            limitedCount, 0, ec, {}, notRunCount, infoSkippedCount, 0.0
        };
    }
    return ec;
}

static void CollectFailPngsInDotForZip(const char* apiTag, std::vector<bcn::ZipBundleEntry>& collected,
                                      std::vector<std::string>& deleteAfterZip) {
    DIR* dir = opendir(".");
    if (!dir) return;
    std::string prefix = std::string(apiTag) + "_";
    while (struct dirent* ent = readdir(dir)) {
        std::string name = ent->d_name;
        if (name.rfind(prefix, 0) != 0) continue;
        bool isFailPng = (name.size() > 8 &&
                          (name.rfind("_gpu.png") == name.size() - 8 ||
                           name.rfind("_ref.png") == name.size() - 8));
        if (!isFailPng) continue;
        bcn::ZipBundleEntry ze;
        if (bcn::ReadFileToZipEntry(name.c_str(), bcn::MakeDumpArchivePath(name), &ze)) {
            collected.push_back(std::move(ze));
            deleteAfterZip.push_back(name);
        }
    }
    closedir(dir);
}

static int RunLinuxHeadlessApi(const bcn::Options& opt) {
    bcn::VerifySummary summary{};
    const char* outPath = bcn::VariantResultFilename(opt.api);
    bcn::VerifyProgressTracker tracker;
    int estTotal = 0;
    int estFmt[bcn::DIAG_COUNT]{};
    bcn::EstimateGameSuiteTotals(opt, opt.api, &estTotal, estFmt);
    tracker.Start((int)opt.api, bcn::ApiTag(opt.api), estTotal, estFmt, 0, false, 1, 1);
    bcn::PrepareCleanCacheEnvironment(opt);
    int ec = 2;
    if (opt.api == bcn::API_GL) {
        ec = bcn::RunGameSuiteGl(opt, outPath, &summary, &tracker, nullptr);
    } else if (opt.api == bcn::API_VK) {
        ec = bcn::RunGameSuiteVk(opt, outPath, &summary, &tracker, nullptr);
    } else {
        ec = EmitLinuxDxUnavailable(opt, opt.api, &summary);
    }
    tracker.Finish();
    std::printf("%s (%s): %d PASS | %d FAIL | %d SKIP -> %s (exit=%d)\n",
                bcn::ApiDisplayName(opt.api), bcn::GameTitleForApi(opt.api),
                summary.pass, summary.fail, summary.skipped, outPath, ec);
    return ec;
}

static int RunLinuxAllApis(const bcn::Options& opt, const char* argv0,
                           bcn::VerifyProgressTracker* progress = nullptr,
                           bcn::VerifySummary* outGl = nullptr,
                           bcn::VerifySummary* outVk = nullptr) {
    const bcn::GraphicsApi apis[2] = { bcn::API_GL, bcn::API_VK };
    const char* tags[2] = { "GL", "VK" };
    const char* archTag = "linux_x64";
    const char* reportName = bcn::UnifiedReportFilename(archTag);
    const char* zipName = bcn::UnifiedBundleFilename(archTag);
    std::vector<bcn::ParsedApiResult> entries;
    std::vector<bcn::ZipBundleEntry> collected;
    std::vector<std::string> deleteAfterZip;
    int totalFail = 0;
    int totalReqSkip = 0;
    bool anyDied = false;

    for (int i = 0; i < 2; i++) {
        bcn::GraphicsApi api = apis[i];
        const char* outFile = bcn::VariantResultFilename(api);
        const char* capsFile = bcn::VariantCapsFilename(api);
        std::remove(outFile);
        std::remove(capsFile);

        if (progress) {
            int estTotal = 0;
            int estFmt[bcn::DIAG_COUNT]{};
            bcn::EstimateGameSuiteTotals(opt, api, &estTotal, estFmt);
            progress->BeginApiStep((int)api, tags[i], estTotal, estFmt, i + 1, 2);
            progress->SetActiveLabel(std::string(bcn::GameTagForApi(api)) + "_init", "starting");
        }

        std::vector<std::string> argStrs;
        argStrs.push_back(argv0 ? argv0 : "BCnBench_linux_x64");
        argStrs.push_back("--verify");
        argStrs.push_back(std::string("--api=") + tags[i]);
        if (opt.quick) argStrs.push_back("--quick");
        if (opt.force_bc) argStrs.push_back("--force-bc");
        argStrs.push_back(opt.dump_png ? "--dump-png" : "--no-dump-png");
        if (!opt.clean_cache) argStrs.push_back("--clean-cache=off");
        if (!opt.formats.empty()) argStrs.push_back("--formats=" + opt.formats);

        std::vector<char*> argvv;
        for (auto& a : argStrs) argvv.push_back(const_cast<char*>(a.c_str()));
        argvv.push_back(nullptr);

        pid_t pid = fork();
        if (pid == 0) {
            execvp(argvv[0], argvv.data());
            _exit(2);
        }
        bool spawnedOk = pid > 0;
        int childExit = 2;
        bool died = false;
        if (spawnedOk) {
            int status = 0;
            if (waitpid(pid, &status, 0) == pid && WIFEXITED(status)) childExit = WEXITSTATUS(status);
            else died = true;
        }
        bcn::ParsedApiResult pr = bcn::LoadAndParseApiResultFile(tags[i], outFile, spawnedOk && !died, childExit);
        if (died) pr.processDied = true;
        entries.push_back(pr);
        if (died) anyDied = true;
        totalFail += pr.fail;
        totalReqSkip += pr.requiredSkipped;

        if (i == 0 && outGl) {
            *outGl = bcn::VerifySummary{ pr.pass, pr.fail, pr.skipped, pr.requiredSkipped, pr.limited, pr.uploads, pr.summaryExitCode };
        } else if (i == 1 && outVk) {
            *outVk = bcn::VerifySummary{ pr.pass, pr.fail, pr.skipped, pr.requiredSkipped, pr.limited, pr.uploads, pr.summaryExitCode };
        }

        bcn::ZipBundleEntry ze;
        if (bcn::ReadFileToZipEntry(outFile, bcn::MakeApiResultArchivePath(outFile), &ze)) {
            collected.push_back(std::move(ze));
        }
        if (bcn::ReadFileToZipEntry(capsFile, bcn::MakeApiCapsArchivePath(capsFile), &ze)) {
            collected.push_back(std::move(ze));
        }
        CollectFailPngsInDotForZip(tags[i], collected, deleteAfterZip);
    }

    bcn::WriteUnifiedSuiteReportFile(reportName, entries, archTag, opt.quick);
    {
        std::vector<std::string> archPaths;
        archPaths.push_back(reportName);
        for (const auto& e : collected) archPaths.push_back(e.archivePath);
        std::vector<uint8_t> reportBytes;
        if (bcn::ReadBinaryFile(reportName, &reportBytes)) {
            std::string body(reportBytes.begin(), reportBytes.end());
            std::string updated = bcn::AppendBundleManifestSection(body, archPaths);
            FILE* f = std::fopen(reportName, "wb");
            if (f) {
                std::fwrite(updated.data(), 1, updated.size(), f);
                std::fclose(f);
            }
        }
        bcn::ZipBundleEntry rze;
        if (bcn::ReadFileToZipEntry(reportName, reportName, &rze)) {
            collected.push_back(std::move(rze));
        }
    }

    bool zipOk = bcn::WriteZipArchiveAtomic(zipName, collected);
    if (zipOk) {
        for (const auto& p : deleteAfterZip) std::remove(p.c_str());
    }
    int totalPass = 0, totalSkip = 0;
    for (const auto& e : entries) {
        totalPass += e.pass;
        totalSkip += e.skipped;
    }
    std::printf("Linux Real-Game Suite: %d PASS | %d FAIL | %d SKIP -> %s (%s)\n",
                totalPass, totalFail, totalSkip, reportName, zipOk ? zipName : "zip unavailable");
    if (anyDied || totalFail > 0) return 1;
    if (totalReqSkip > 0) return 2;
    return 0;
}

static void SaveCurrentReport() {
    bcn::GraphicsApi api = CurrentTabApi();
    EnsureProbed(api);
    const bcn::ApiCapabilities& c = (api == bcn::API_VK) ? gApp.capsVk : gApp.capsGl;
    bcn::ReportInfo rep{};
    rep.platformLabel = (api == bcn::API_VK) ? "Linux x64 Vulkan" : "Linux x64 OpenGL";
    rep.gamePipelineName = bcn::GameTitleForApi(api);
    rep.gpuName = c.gpuName;
    rep.driverDetail = c.apiDetail;
    rep.driverVersion = c.driverVersion;
    rep.shaderModel = gApp.viewportActive
        ? (api == bcn::API_VK ? gApp.vkCtxGame.ActivePipelineLabel() : gApp.glCtxGame.ActivePipelineLabel())
        : bcn::GameTitleForApi(api);
    rep.supBC1 = c.fmtSupported[bcn::DIAG_BC1];
    rep.supBC3 = c.fmtSupported[bcn::DIAG_BC3];
    rep.supBC4 = c.fmtSupported[bcn::DIAG_BC4];
    rep.supBC5 = c.fmtSupported[bcn::DIAG_BC5];
    rep.supBC6H = c.fmtSupported[bcn::DIAG_BC6H];
    rep.supBC7 = c.fmtSupported[bcn::DIAG_BC7];
    rep.resolution = bcn::kGameOffscreenSize;
    const char* file = bcn::VariantReportFilename(api);
    bool ok = bcn::WriteBenchmarkReport(file, rep);
    gApp.statusMsg = ok ? (std::string("Saved ") + file) : (std::string("Failed to write ") + file);
}

static void CopyCapsToFile(bcn::GraphicsApi api) {
    EnsureProbed(api);
    const bcn::ApiCapabilities& c = (api == bcn::API_VK) ? gApp.capsVk : gApp.capsGl;
    const char* capsFile = bcn::VariantCapsFilename(api);
    FILE* f = std::fopen(capsFile, "wb");
    bool ok = false;
    if (f) {
        std::string txt = c.capsClipboardReport.empty() ? c.gpuName : c.capsClipboardReport;
        ok = std::fwrite(txt.data(), 1, txt.size(), f) == txt.size();
        std::fclose(f);
    }
    gApp.statusMsg = ok ? (std::string("Wrote ") + capsFile) : "Failed to write Caps file";
}

static void CopyOverviewToFile() {
    EnsureProbed(bcn::API_VK);
    EnsureProbed(bcn::API_GL);
    std::string text = "=== Vulkan (DOOM Eternal [id Tech 7]) ===\n" + gApp.capsVk.capsClipboardReport +
                       "\n=== OpenGL (DOOM 2016 [id Tech 6 AZDO]) ===\n" + gApp.capsGl.capsClipboardReport;
    FILE* f = std::fopen("BCnBench_Overview_Info.txt", "wb");
    bool ok = false;
    if (f) {
        ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
        std::fclose(f);
    }
    gApp.statusMsg = ok ? "Overview written to BCnBench_Overview_Info.txt" : "Overview write failed";
}

static void StartSingleGameSuite(bcn::GraphicsApi api) {
    if (gApp.runningSuite) return;
    ShutdownLiveViewport();
    EnsureProbed(api);
    bcn::Options opt{};
    opt.verify = true;
    opt.full = true;
    opt.api = api;
    opt.force_bc = gApp.optForceBc;
    opt.dump_png = gApp.optDumpPng;
    opt.dump_png_explicit = gApp.optDumpPng ? 1 : 0;
    opt.clean_cache = gApp.optCleanCache;

    if (api == bcn::API_VK) gApp.passRowsVk = BuildDefaultPassRows(bcn::API_VK);
    else gApp.passRowsGl = BuildDefaultPassRows(bcn::API_GL);

    int estTotal = 0;
    int estFmt[bcn::DIAG_COUNT]{};
    bcn::EstimateGameSuiteTotals(opt, api, &estTotal, estFmt);
    gApp.progress.Reset();
    gApp.progress.Start((int)api, bcn::ApiTag(api), estTotal, estFmt, 0, false, 1, 1);

    gApp.runningSuite = true;
    gApp.runningAll = false;
    gApp.runningApi = api;
    gApp.workerDone.store(false);
    gApp.statusMsg = bcn::Tr(bcn::STR_STATUS_RUNNING);

    const char* outPath = bcn::VariantResultFilename(api);
    std::remove(outPath);
    bcn::ApiCapabilities* capsPtr = (api == bcn::API_VK) ? &gApp.capsVk : &gApp.capsGl;

    gApp.workerThread = std::thread([api, opt, outPath, capsPtr]() mutable {
        bcn::PrepareCleanCacheEnvironment(opt);
        bcn::VerifySummary summary{};
        int ec = (api == bcn::API_VK)
            ? bcn::RunGameSuiteVk(opt, outPath, &summary, &gApp.progress, capsPtr)
            : bcn::RunGameSuiteGl(opt, outPath, &summary, &gApp.progress, capsPtr);
        gApp.progress.Finish();
        gApp.workerSummary = summary;
        gApp.workerExitCode = ec;
        gApp.workerDone.store(true);
    });
}

static void StartRunAllSuites(const char* argv0) {
    if (gApp.runningSuite) return;
    ShutdownLiveViewport();
    bcn::Options opt{};
    opt.verify = true;
    opt.full = true;
    opt.api_all = true;
    opt.force_bc = gApp.optForceBc;
    opt.dump_png = gApp.optDumpPng;
    opt.dump_png_explicit = gApp.optDumpPng ? 1 : 0;
    opt.clean_cache = gApp.optCleanCache;

    gApp.passRowsGl = BuildDefaultPassRows(bcn::API_GL);
    gApp.passRowsVk = BuildDefaultPassRows(bcn::API_VK);

    int estTotal = 0;
    int estFmt[bcn::DIAG_COUNT]{};
    bcn::EstimateGameSuiteTotals(opt, bcn::API_GL, &estTotal, estFmt);
    gApp.progress.Reset();
    gApp.progress.Start((int)bcn::API_GL, "GL", estTotal, estFmt, 0, true, 1, 2);

    gApp.runningSuite = true;
    gApp.runningAll = true;
    gApp.workerDone.store(false);
    gApp.statusMsg = bcn::Tr(bcn::STR_STATUS_RUNNING);

    std::string argv0Str = argv0 ? argv0 : "BCnBench_linux_x64";
    gApp.workerThread = std::thread([opt, argv0Str]() mutable {
        bcn::VerifySummary sumGl{}, sumVk{};
        int ec = RunLinuxAllApis(opt, argv0Str.c_str(), &gApp.progress, &sumGl, &sumVk);
        gApp.summaryGl = sumGl;
        gApp.summaryVk = sumVk;
        gApp.progress.Finish();
        gApp.workerExitCode = ec;
        gApp.workerDone.store(true);
    });
}

static void DrawUI() {
    if (!gApp.dpy || !gApp.mainWin || !gApp.gc) return;
    int cw = std::max(880, gApp.winW);
    int ch = std::max(600, gApp.winH);
    bcn::UiLanguage lang = bcn::GetCurrentLanguage();

    // Background + Top Bar
    FillRectRgb(0, 0, cw, ch, 0x0B0E14);
    DrawBox(0, 0, cw, kTopBarH, 0x111621, 0x1E293B);
    DrawLabel(16, 30, bcn::Tr(bcn::STR_APP_TITLE, lang), 0xF8FAFC);

    const char* tabLabels[3] = {
        bcn::Tr(bcn::STR_TAB_OVERVIEW, lang),
        bcn::Tr(bcn::STR_TAB_GL, lang),
        bcn::Tr(bcn::STR_TAB_VK, lang)
    };
    int tx = 110;
    for (int i = 0; i < 3; i++) {
        gApp.btnTab[i] = { tx, 10, 104, 32 };
        DrawButton(gApp.btnTab[i], tabLabels[i], gApp.activeTab == i ? 2 : 0);
        tx += 112;
    }

    gApp.btnRunAll = { tx + 10, 10, 190, 32 };
    DrawButton(gApp.btnRunAll, gApp.runningSuite ? bcn::Tr(bcn::STR_CARD_RUNNING_TITLE, lang) : bcn::Tr(bcn::STR_BTN_RUN_ALL_SUITES, lang),
               gApp.runningSuite ? 3 : 1);

    const char* langCodes[5] = { "EN", "ID", "RU", "ZH", "AR" };
    int lx = cw - 86 - 5 * 36;
    for (int i = 0; i < 5; i++) {
        gApp.btnLang[i] = { lx + i * 36, 12, 32, 28 };
        DrawButton(gApp.btnLang[i], langCodes[i], (int)lang == i ? 2 : 0);
    }
    gApp.btnExit = { cw - 78, 12, 64, 28 };
    DrawButton(gApp.btnExit, bcn::Tr(bcn::STR_BTN_EXIT, lang), 0);

    // Left Sidebar
    DrawBox(0, kTopBarH, kSidebarW, ch - kTopBarH, 0x111621, 0x1E293B);
    bcn::GraphicsApi api = CurrentTabApi();
    const bcn::ApiCapabilities& caps = (api == bcn::API_VK) ? gApp.capsVk : gApp.capsGl;

    if (gApp.activeTab == 0) {
        DrawLabel(18, kTopBarH + 28, bcn::Tr(bcn::STR_OVERVIEW_TITLE, lang), 0xF8FAFC);
        DrawLabel(18, kTopBarH + 54, "OpenGL: " + gApp.capsGl.glRenderer.substr(0, 28), 0xCBD5E1);
        DrawLabel(18, kTopBarH + 74, "Vulkan: " + gApp.capsVk.gpuName.substr(0, 28), 0xCBD5E1);

        gApp.btnRefreshProbe = { 18, kTopBarH + 104, kSidebarW - 36, 30 };
        DrawButton(gApp.btnRefreshProbe, bcn::Tr(bcn::STR_OVERVIEW_BTN_REFRESH, lang), 0);
        gApp.btnOverviewCopy = { 18, kTopBarH + 144, kSidebarW - 36, 30 };
        DrawButton(gApp.btnOverviewCopy, bcn::Tr(bcn::STR_OVERVIEW_COPY_INFO, lang), 0);
        gApp.btnRunGameSuite = {};
        gApp.btnToggleTech = {};
        gApp.btnCopyCaps = {};
        gApp.btnSaveReport = {};
    } else {
        DrawLabel(18, kTopBarH + 26, bcn::ApiDisplayName(api), 0x38BDF8);
        DrawLabel(18, kTopBarH + 46, bcn::GameTitleForApi(api), 0xF8FAFC);
        DrawLabel(18, kTopBarH + 70, std::string(bcn::Tr(bcn::STR_LBL_GPU, lang)) + ": " + caps.gpuName.substr(0, 26), 0xCBD5E1);
        DrawLabel(18, kTopBarH + 88, std::string(bcn::Tr(bcn::STR_LBL_DRIVER, lang)) + ": " + caps.driverVersion.substr(0, 26), 0x94A3B8);

        // Single primary button: Run Game Suite
        gApp.btnRunGameSuite = { 18, kTopBarH + 112, kSidebarW - 36, 38 };
        DrawButton(gApp.btnRunGameSuite,
                   gApp.runningSuite ? bcn::Tr(bcn::STR_CARD_RUNNING_TITLE, lang) : bcn::Tr(bcn::STR_BTN_RUN_GAME_SUITE, lang),
                   (!caps.available || gApp.runningSuite) ? 3 : 1);

        gApp.btnToggleTech = { 18, kTopBarH + 160, kSidebarW - 36, 28 };
        DrawButton(gApp.btnToggleTech,
                   gApp.showTechDetails ? bcn::Tr(bcn::STR_BTN_TECH_DETAILS_HIDE, lang) : bcn::Tr(bcn::STR_BTN_TECH_DETAILS_SHOW, lang),
                   0);

        gApp.btnToggleAdv = { 18, kTopBarH + 196, kSidebarW - 36, 28 };
        DrawButton(gApp.btnToggleAdv,
                   gApp.showAdvanced ? bcn::Tr(bcn::STR_BTN_ADV_OPTIONS_HIDE, lang) : bcn::Tr(bcn::STR_BTN_ADV_OPTIONS_SHOW, lang),
                   0);

        int nextY = kTopBarH + 234;
        if (gApp.showAdvanced) {
            gApp.chkForceBc = { 18, nextY, kSidebarW - 36, 24 };
            DrawButton(gApp.chkForceBc, std::string(gApp.optForceBc ? "[x] " : "[ ] ") + bcn::Tr(bcn::STR_CHK_FORCE_BC, lang), gApp.optForceBc ? 2 : 0);
            nextY += 30;
            gApp.chkDumpPng = { 18, nextY, kSidebarW - 36, 24 };
            DrawButton(gApp.chkDumpPng, std::string(gApp.optDumpPng ? "[x] " : "[ ] ") + bcn::Tr(bcn::STR_CHK_DUMP_PNG, lang), gApp.optDumpPng ? 2 : 0);
            nextY += 30;
            gApp.chkCleanCache = { 18, nextY, kSidebarW - 36, 24 };
            DrawButton(gApp.chkCleanCache, std::string(gApp.optCleanCache ? "[x] " : "[ ] ") + bcn::Tr(bcn::STR_CHK_CLEAN_CACHE, lang), gApp.optCleanCache ? 2 : 0);
            nextY += 36;
        } else {
            gApp.chkForceBc = {};
            gApp.chkDumpPng = {};
            gApp.chkCleanCache = {};
        }

        gApp.btnCopyCaps = { 18, nextY, kSidebarW - 36, 28 };
        DrawButton(gApp.btnCopyCaps, bcn::Tr(bcn::STR_BTN_COPY_CAPS, lang), 0);
        gApp.btnSaveReport = { 18, nextY + 34, kSidebarW - 36, 28 };
        DrawButton(gApp.btnSaveReport, bcn::Tr(bcn::STR_BTN_SAVE_REPORT, lang), 0);
        gApp.btnOverviewCopy = {};
        gApp.btnRefreshProbe = {};
    }

    DrawLabel(18, ch - 36, std::string("Out: ") + bcn::VariantResultFilename(api), 0x64748B);
    DrawLabel(18, ch - 18, gApp.statusMsg.substr(0, 40), 0x94A3B8);

    // Right Content Area
    int rx = kSidebarW + 18;
    int ry = kTopBarH + 14;
    int rw = std::max(380, cw - rx - 18);
    int rh = ch - ry - 34;

    if (gApp.activeTab == 0) {
        int cardW = (rw - 14) / 2;
        DrawBox(rx, ry, cardW, rh, 0x0F172A, 0x1E293B);
        DrawLabel(rx + 16, ry + 26, bcn::Tr(bcn::STR_OVERVIEW_GL_CARD, lang), 0xF8FAFC);
        std::istringstream giss(gApp.capsGl.capsClipboardReport.empty() ? gApp.capsGl.unavailableReason : gApp.capsGl.capsClipboardReport);
        std::string ln;
        int ly = ry + 54;
        while (std::getline(giss, ln) && ly < ry + rh - 20) {
            if (!ln.empty() && ln.back() == '\r') ln.pop_back();
            DrawLabel(rx + 16, ly, ln.substr(0, 62), 0xCBD5E1);
            ly += 18;
        }

        int bx = rx + cardW + 14;
        DrawBox(bx, ry, cardW, rh, 0x0F172A, 0x1E293B);
        DrawLabel(bx + 16, ry + 26, bcn::Tr(bcn::STR_OVERVIEW_VK_CARD, lang), 0xF8FAFC);
        std::istringstream viss(gApp.capsVk.capsClipboardReport.empty() ? gApp.capsVk.unavailableReason : gApp.capsVk.capsClipboardReport);
        ly = ry + 54;
        while (std::getline(viss, ln) && ly < ry + rh - 20) {
            if (!ln.empty() && ln.back() == '\r') ln.pop_back();
            DrawLabel(bx + 16, ly, ln.substr(0, 62), 0xCBD5E1);
            ly += 18;
        }
        DrawLabel(rx, ch - 12, gApp.statusMsg.substr(0, 100), 0xCBD5E1);
        XFlush(gApp.dpy);
        return;
    }

    // Two-column Game Card Layout: Left = Pass Results, Right = Game Viewport
    int halfW = (rw - 14) / 2;
    int colA = rx;
    int colB = rx + halfW + 14;

    DrawBox(colA, ry, halfW, rh, 0x0F172A, 0x1E293B);
    DrawLabel(colA + 16, ry + 26, bcn::Tr(bcn::STR_SEC_PASS_RESULTS, lang), 0xF8FAFC);

    const bcn::VerifySummary& sum = (api == bcn::API_VK) ? gApp.summaryVk : gApp.summaryGl;
    bool hasSum = (api == bcn::API_VK) ? gApp.hasSummaryVk : gApp.hasSummaryGl;
    const std::vector<UiPassRow>& rows = (api == bcn::API_VK) ? gApp.passRowsVk : gApp.passRowsGl;

    // Status Banner
    unsigned int bFill = 0x172554, bBrd = 0x1D4ED8, bFg = 0x93C5FD;
    std::string bTitle = bcn::Tr(bcn::STR_CARD_READY_TITLE, lang);
    std::string bSub = bcn::Tr(bcn::STR_CARD_READY_SUB, lang);
    if (gApp.runningSuite) {
        bcn::VerifyProgressSnapshot snap = gApp.progress.Snapshot();
        bTitle = std::string(bcn::Tr(bcn::STR_CARD_RUNNING_TITLE, lang)) + " " + snap.active_case;
        char sub[128];
        std::snprintf(sub, sizeof(sub), "%d/%d | %s", snap.completed_cases, snap.total_cases,
                      bcn::FormatDurationCompact(snap.elapsed_ms()).c_str());
        bSub = sub;
    } else if (!caps.available) {
        bFill = 0x450A0A; bBrd = 0x991B1B; bFg = 0xFCA5A5;
        bTitle = bcn::Tr(bcn::STR_CARD_UNAVAIL_TITLE, lang);
        bSub = caps.unavailableReason;
    } else if (hasSum) {
        char sub[128];
        std::snprintf(sub, sizeof(sub), "%d PASS | %d FAIL | %d SKIP | avg %.2f ms",
                      sum.pass, sum.fail, sum.skipped, sum.avg_frame_ms);
        bSub = sub;
        if (sum.fail == 0) {
            bFill = 0x052E16; bBrd = 0x166534; bFg = 0x86EFAC;
            bTitle = bcn::Tr(bcn::STR_CARD_ALL_PASSED_TITLE, lang);
        } else {
            bFill = 0x450A0A; bBrd = 0x991B1B; bFg = 0xFCA5A5;
            bTitle = bcn::Tr(bcn::STR_CARD_FAIL_TITLE, lang);
        }
    }
    DrawBox(colA + 14, ry + 38, halfW - 28, 48, bFill, bBrd);
    DrawLabel(colA + 24, ry + 58, bTitle.substr(0, 52), bFg);
    DrawLabel(colA + 24, ry + 76, bSub.substr(0, 56), 0xE2E8F0);

    // Pass Table
    int tblY = ry + 98;
    int hdrH = 26;
    int rowH = 34;
    DrawBox(colA + 14, tblY, halfW - 28, hdrH + (int)rows.size() * rowH, 0x0B0E14, 0x1E293B);
    DrawBox(colA + 14, tblY, halfW - 28, hdrH, 0x1E293B, 0x334155);
    DrawLabel(colA + 22, tblY + 17, bcn::Tr(bcn::STR_TBL_GAME_PASS, lang), 0xCBD5E1);
    DrawLabel(colA + (int)(halfW * 0.45), tblY + 17, bcn::Tr(bcn::STR_TBL_STATUS, lang), 0xCBD5E1);
    DrawLabel(colA + (int)(halfW * 0.63), tblY + 17, bcn::Tr(bcn::STR_TBL_MS, lang), 0xCBD5E1);
    DrawLabel(colA + (int)(halfW * 0.80), tblY + 17, bcn::Tr(bcn::STR_TBL_DELTA, lang), 0xCBD5E1);

    for (size_t i = 0; i < rows.size(); i++) {
        int rY = tblY + hdrH + (int)i * rowH;
        const auto& r = rows[i];
        DrawLabel(colA + 22, rY + 16, r.caseName.substr(0, 26), 0xF1F5F9);
        DrawLabel(colA + 22, rY + 29, r.vke.substr(0, 28), 0x64748B);

        std::string st = bcn::Tr(bcn::STR_STAT_READY, lang);
        unsigned int stCol = 0x38BDF8;
        if (r.hasResult) {
            if (r.skipped) { st = bcn::Tr(bcn::STR_STAT_SKIP, lang); stCol = 0x94A3B8; }
            else if (r.passed) { st = bcn::Tr(bcn::STR_STAT_PASS, lang); stCol = 0x4ADE80; }
            else { st = bcn::Tr(bcn::STR_STAT_FAIL, lang); stCol = 0xF87171; }
        }
        DrawLabel(colA + (int)(halfW * 0.45), rY + 21, st, stCol);

        char msBuf[24] = "--";
        if (r.hasResult) std::snprintf(msBuf, sizeof(msBuf), "%d ms", r.ms);
        DrawLabel(colA + (int)(halfW * 0.63), rY + 21, msBuf, 0xE2E8F0);

        char dBuf[24] = "--";
        if (r.hasResult && !r.skipped && !r.isOptional) std::snprintf(dBuf, sizeof(dBuf), "%.4f", r.maxDelta);
        DrawLabel(colA + (int)(halfW * 0.80), rY + 21, dBuf, r.failed ? 0xF87171 : 0xCBD5E1);
    }

    if (gApp.showTechDetails) {
        int ty = tblY + hdrH + (int)rows.size() * rowH + 14;
        if (ty + 80 < ry + rh) {
            DrawBox(colA + 14, ty, halfW - 28, ry + rh - ty - 14, 0x0B0E14, 0x1E293B);
            if (api == bcn::API_GL) {
                DrawLabel(colA + 24, ty + 20,
                          std::string("GL 4.5 DSA: ") + (caps.glAzdoDsa ? "YES" : "NO") +
                          " | BufferStorage: " + (caps.glAzdoBufferStorage ? "YES" : "NO") +
                          " | MDI: " + (caps.glAzdoMultiDrawIndirect ? "YES" : "NO"),
                          0x38BDF8);
            } else {
                DrawLabel(colA + 24, ty + 20,
                          std::string("TimelineSem: ") + (caps.vkTimelineSemaphores ? "YES" : "NO") +
                          " | DescIdx: " + (caps.vkDescriptorIndexing ? "YES" : "NO") +
                          " | DynRender: " + (caps.vkDynamicRendering ? "YES" : "NO"),
                          0x38BDF8);
            }
            std::string badges = "Formats: ";
            const char* nms[7] = { "BC1", "BC2", "BC3", "BC4", "BC5", "BC6H", "BC7" };
            for (int f = 0; f < 7; f++) {
                badges += std::string(nms[f]) + ":" + (caps.fmtSupported[f] ? "OK " : "-- ");
            }
            DrawLabel(colA + 24, ty + 44, badges, 0xCBD5E1);
        }
    }

    // Right Card: Real-Game Viewport
    DrawBox(colB, ry, halfW, rh, 0x0F172A, 0x1E293B);
    DrawLabel(colB + 16, ry + 26, bcn::Tr(bcn::STR_SEC_GAME_VIEWPORT, lang), 0xF8FAFC);
    DrawLabel(colB + 16, ry + 48, bcn::Tr(api == bcn::API_VK ? bcn::STR_GAME_DESC_VK : bcn::STR_GAME_DESC_GL, lang), 0x94A3B8);

    UiRect vr = ComputeViewportRect();
    if (!gApp.viewportActive || gApp.viewportApi != api) {
        DrawBox(vr.x, vr.y, vr.w, vr.h, 0x090D16, 0x1E293B);
        std::string msg = gApp.viewportErr.empty()
            ? std::string("Click '") + bcn::Tr(bcn::STR_BTN_RUN_GAME_SUITE, lang) + "' to run & preview the live game scene."
            : gApp.viewportErr;
        DrawLabel(vr.x + 16, vr.y + vr.h / 2, msg.substr(0, 62), 0x64748B);
        gApp.btnPreviewToggle = {};
    } else {
        const char* pLbl = (api == bcn::API_VK) ? gApp.vkCtxGame.ActivePipelineLabel() : gApp.glCtxGame.ActivePipelineLabel();
        int draws = (api == bcn::API_VK) ? gApp.vkCtxGame.DrawCallsPerFrame() : gApp.glCtxGame.DrawCallsPerFrame();
        int tris = (api == bcn::API_VK) ? gApp.vkCtxGame.TriangleCount() : gApp.glCtxGame.TriangleCount();
        char stats[160];
        std::snprintf(stats, sizeof(stats), "%s | Draws %d Tris %d | %.1f FPS (%.2f ms)",
                      pLbl, draws, tris, gApp.viewportFps, gApp.viewportMs);
        DrawLabel(colB + 16, vr.y + vr.h + 22, stats, 0xCBD5E1);
        gApp.btnPreviewToggle = { colB + 16, vr.y + vr.h + 32, 220, 26 };
        DrawButton(gApp.btnPreviewToggle,
                   (gApp.viewportMode == bcn::MODE_RAW) ? "Mode: RAW RGBA8 (Click: All BCn)" : "Mode: All BCn (Click: RAW RGBA8)",
                   2);
    }

    DrawLabel(rx, ch - 12, gApp.statusMsg.substr(0, 100), 0xCBD5E1);
    XFlush(gApp.dpy);
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::cout << kLinuxAppTitle << " (DOOM 2016 AZDO GL + DOOM Eternal VK)\n"
                      << "Usage: " << argv[0] << " [--verify] [--api=gl|vk|all] [--quick|--full] "
                      << "[--formats=...] [--force-bc] [--dump-png|--no-dump-png] [--clean-cache=off] [--help]\n";
            return 0;
        }
    }

    bcn::Options cliOpt = bcn::ParseOptions(argc, argv);
    if (cliOpt.error != nullptr) {
        std::cerr << kLinuxAppTitle << ": " << cliOpt.error << "\n";
        return 2;
    }
    if (cliOpt.api_all) {
        return RunLinuxAllApis(cliOpt, argv[0]);
    }
    if (cliOpt.verify) {
        return RunLinuxHeadlessApi(cliOpt);
    }

    bcn::SetCurrentLanguage(bcn::DetectSystemLanguage());
    gApp.optForceBc = cliOpt.force_bc;
    gApp.optDumpPng = (cliOpt.dump_png_explicit != 0);
    gApp.optCleanCache = cliOpt.clean_cache;
    gApp.passRowsGl = BuildDefaultPassRows(bcn::API_GL);
    gApp.passRowsVk = BuildDefaultPassRows(bcn::API_VK);

    gApp.dpy = XOpenDisplay(nullptr);
    if (!gApp.dpy) {
        std::cerr << kLinuxAppTitle << ": Unable to open X11 DISPLAY.\n";
        return 1;
    }
    gApp.screen = DefaultScreen(gApp.dpy);
    gApp.winW = std::max(1040, std::min(1440, DisplayWidth(gApp.dpy, gApp.screen)));
    gApp.winH = std::max(680, std::min(880, DisplayHeight(gApp.dpy, gApp.screen)));

    Window root = RootWindow(gApp.dpy, gApp.screen);
    gApp.mainWin = XCreateSimpleWindow(gApp.dpy, root, 0, 0,
                                       (unsigned)gApp.winW, (unsigned)gApp.winH,
                                       0, BlackPixel(gApp.dpy, gApp.screen),
                                       HexColor(0x0B0E14));
    XSelectInput(gApp.dpy, gApp.mainWin, ExposureMask | KeyPressMask | ButtonPressMask | StructureNotifyMask);
    XStoreName(gApp.dpy, gApp.mainWin, kLinuxAppTitle);
    gApp.wmDelete = XInternAtom(gApp.dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(gApp.dpy, gApp.mainWin, &gApp.wmDelete, 1);
    gApp.gc = XCreateGC(gApp.dpy, gApp.mainWin, 0, nullptr);
    XMapWindow(gApp.dpy, gApp.mainWin);

    EnsureProbed(bcn::API_GL);
    EnsureProbed(bcn::API_VK);
    gApp.statusMsg = bcn::Tr(bcn::STR_OVERVIEW_STATUS_READY);
    DrawUI();

    double lastTime = NowMs();
    bool running = true;

    while (running) {
        if (gApp.runningSuite && !gApp.workerDone.load()) {
            RefreshPassRowsFromResultFile(gApp.runningAll ? (bcn::GraphicsApi)gApp.progress.Snapshot().api : gApp.runningApi,
                                          (gApp.progress.Snapshot().api == bcn::API_VK) ? gApp.passRowsVk : gApp.passRowsGl);
            DrawUI();
        }
        if (gApp.runningSuite && gApp.workerDone.load()) {
            if (gApp.workerThread.joinable()) gApp.workerThread.join();
            gApp.runningSuite = false;
            if (gApp.runningAll) {
                RefreshPassRowsFromResultFile(bcn::API_GL, gApp.passRowsGl);
                RefreshPassRowsFromResultFile(bcn::API_VK, gApp.passRowsVk);
                gApp.hasSummaryGl = true;
                gApp.hasSummaryVk = true;
                gApp.statusMsg = "All Game Suites finished -> BCnBench_Suite_Linux_x64_Bundle.zip";
                gApp.activeTab = 1;
                LaunchLiveViewport(bcn::API_GL);
            } else {
                RefreshPassRowsFromResultFile(gApp.runningApi, (gApp.runningApi == bcn::API_VK) ? gApp.passRowsVk : gApp.passRowsGl);
                if (gApp.runningApi == bcn::API_VK) {
                    gApp.hasSummaryVk = true;
                    gApp.summaryVk = gApp.workerSummary;
                } else {
                    gApp.hasSummaryGl = true;
                    gApp.summaryGl = gApp.workerSummary;
                }
                char sbuf[160];
                std::snprintf(sbuf, sizeof(sbuf), "%s: %d PASS | %d FAIL | %d SKIP (avg %.2f ms)",
                              bcn::GameTitleForApi(gApp.runningApi),
                              gApp.workerSummary.pass, gApp.workerSummary.fail,
                              gApp.workerSummary.skipped, gApp.workerSummary.avg_frame_ms);
                gApp.statusMsg = sbuf;
                LaunchLiveViewport(gApp.runningApi);
            }
            DrawUI();
        }

        if (!gApp.viewportActive && XPending(gApp.dpy) == 0) {
            if (gApp.runningSuite) {
                struct timespec ts{0, 80 * 1000 * 1000};
                nanosleep(&ts, nullptr);
                continue;
            }
        }

        while (XPending(gApp.dpy) > 0 || (!gApp.viewportActive && !gApp.runningSuite)) {
            XEvent ev{};
            XNextEvent(gApp.dpy, &ev);
            if (ev.type == ClientMessage && (Atom)ev.xclient.data.l[0] == gApp.wmDelete) {
                running = false;
                break;
            } else if (ev.type == ConfigureNotify && ev.xconfigure.window == gApp.mainWin) {
                gApp.winW = ev.xconfigure.width;
                gApp.winH = ev.xconfigure.height;
                if (gApp.viewportActive && gApp.viewportWin) {
                    UiRect vr = ComputeViewportRect();
                    XMoveResizeWindow(gApp.dpy, gApp.viewportWin, vr.x, vr.y, (unsigned)vr.w, (unsigned)vr.h);
                    if (gApp.viewportApi == bcn::API_VK) gApp.vkCtxGame.Resize(vr.w, vr.h);
                    else gApp.glCtxGame.Resize(vr.w, vr.h);
                }
                DrawUI();
            } else if (ev.type == Expose) {
                DrawUI();
            } else if (ev.type == KeyPress) {
                KeySym ks = XLookupKeysym(&ev.xkey, 0);
                if (ks == XK_Escape) { running = false; break; }
            } else if (ev.type == ButtonPress && ev.xbutton.button == Button1) {
                int mx = ev.xbutton.x, my = ev.xbutton.y;
                if (gApp.btnExit.contains(mx, my)) { running = false; break; }
                for (int i = 0; i < 5; i++) {
                    if (gApp.btnLang[i].contains(mx, my)) {
                        bcn::SetCurrentLanguage((bcn::UiLanguage)i);
                        DrawUI();
                    }
                }
                for (int i = 0; i < 3; i++) {
                    if (gApp.btnTab[i].contains(mx, my) && !gApp.runningSuite) {
                        if (gApp.activeTab != i) {
                            ShutdownLiveViewport();
                            gApp.activeTab = i;
                            if (i == 1) EnsureProbed(bcn::API_GL);
                            else if (i == 2) EnsureProbed(bcn::API_VK);
                        }
                        DrawUI();
                    }
                }
                if (gApp.btnRunAll.contains(mx, my) && !gApp.runningSuite) {
                    StartRunAllSuites(argv[0]);
                    DrawUI();
                } else if (gApp.activeTab == 0) {
                    if (gApp.btnRefreshProbe.contains(mx, my)) {
                        gApp.capsGl.probed = false;
                        gApp.capsVk.probed = false;
                        EnsureProbed(bcn::API_GL);
                        EnsureProbed(bcn::API_VK);
                        gApp.statusMsg = bcn::Tr(bcn::STR_OVERVIEW_STATUS_READY);
                        DrawUI();
                    } else if (gApp.btnOverviewCopy.contains(mx, my)) {
                        CopyOverviewToFile();
                        DrawUI();
                    }
                } else {
                    if (gApp.btnRunGameSuite.contains(mx, my) && !gApp.runningSuite) {
                        StartSingleGameSuite(CurrentTabApi());
                        DrawUI();
                    } else if (gApp.btnToggleTech.contains(mx, my)) {
                        gApp.showTechDetails = !gApp.showTechDetails;
                        DrawUI();
                    } else if (gApp.btnToggleAdv.contains(mx, my)) {
                        gApp.showAdvanced = !gApp.showAdvanced;
                        DrawUI();
                    } else if (gApp.showAdvanced && gApp.chkForceBc.contains(mx, my)) {
                        gApp.optForceBc = !gApp.optForceBc;
                        DrawUI();
                    } else if (gApp.showAdvanced && gApp.chkDumpPng.contains(mx, my)) {
                        gApp.optDumpPng = !gApp.optDumpPng;
                        DrawUI();
                    } else if (gApp.showAdvanced && gApp.chkCleanCache.contains(mx, my)) {
                        gApp.optCleanCache = !gApp.optCleanCache;
                        DrawUI();
                    } else if (gApp.btnCopyCaps.contains(mx, my)) {
                        CopyCapsToFile(CurrentTabApi());
                        DrawUI();
                    } else if (gApp.btnSaveReport.contains(mx, my)) {
                        SaveCurrentReport();
                        DrawUI();
                    } else if (gApp.viewportActive && gApp.btnPreviewToggle.contains(mx, my)) {
                        gApp.viewportMode = (gApp.viewportMode == bcn::MODE_RAW) ? bcn::MODE_COUNT : bcn::MODE_RAW;
                        DrawUI();
                    }
                }
            }
            if (!gApp.viewportActive && !gApp.runningSuite) {
                lastTime = NowMs();
            }
        }

        if (running && gApp.viewportActive) {
            double now = NowMs();
            double dtMs = std::max(0.5, now - lastTime);
            lastTime = now;
            float dt = (float)(dtMs / 1000.0);
            gApp.viewportTimeSec += dt;
            gApp.viewportMs = dtMs;
            gApp.viewportFps = 1000.0 / dtMs;
            if (gApp.viewportApi == bcn::API_VK) {
                gApp.vkCtxGame.RenderFrame(dt, gApp.viewportTimeSec, gApp.viewportMode);
            } else {
                gApp.glCtxGame.RenderFrame(dt, gApp.viewportTimeSec, gApp.viewportMode);
            }
            struct timespec ts{0, 8 * 1000 * 1000};
            nanosleep(&ts, nullptr);
        }
    }

    if (gApp.workerThread.joinable()) gApp.workerThread.join();
    ShutdownLiveViewport();
    if (gApp.gc) XFreeGC(gApp.dpy, gApp.gc);
    if (gApp.mainWin) XDestroyWindow(gApp.dpy, gApp.mainWin);
    if (gApp.dpy) XCloseDisplay(gApp.dpy);
    return 0;
}
