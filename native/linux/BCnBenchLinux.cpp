// BCnBenchLinux.cpp — Concept B Split Diagnostic Console Linux X11 + OpenGL/GLX BC1–BC7 Benchmark
// Build: g++ -O2 -std=c++17 native/linux/BCnBenchLinux.cpp -o public/BCnBench_linux_x64 -lX11 -lGL -ldl -lpthread

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <GL/gl.h>
#include <GL/glx.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>

#include "../bcn_core.hpp"

#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#ifndef GL_COMPRESSED_RG_RGTC2
#define GL_COMPRESSED_RG_RGTC2 0x8DBD
#endif
#ifndef GL_COMPRESSED_RGBA_BPTC_UNORM
#define GL_COMPRESSED_RGBA_BPTC_UNORM 0x8E8C
#endif

typedef void (*PFNGLCOMPRESSEDTEXIMAGE2DPROC_LOCAL)(
    GLenum target, GLint level, GLenum internalformat,
    GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const void* data);

enum AppViewState {
    STATE_LAUNCHER = 0,
    STATE_BENCHMARK = 1
};

struct UiRect {
    int x, y, w, h;
    bool contains(int px, int py) const {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }
};

static constexpr int kSidebarW = 280;
static constexpr const char* kLinuxAppTitle = "BCn Bench Linux x64";
static constexpr const char* kLinuxReportFile = "BCnBench_Linux_Report.txt";

struct LinuxAppState {
    Display* dpy = nullptr;
    int screen = 0;
    Window mainWin = 0;
    Window glWin = 0;
    GLXContext glCtx = nullptr;
    GC gc = nullptr;
    Atom wmDelete = 0;
    int winW = 960;
    int winH = 560;

    PFNGLCOMPRESSEDTEXIMAGE2DPROC_LOCAL pCompressedTexImage2D = nullptr;

    // Probed GPU capabilities
    std::string gpuVendor = "Unknown";
    std::string gpuRenderer = "Unknown GPU";
    std::string glVersion = "Unknown";
    bool supS3tc = false;
    bool supRgtc = false;
    bool supBptc = false;
    bool fmtSupported[bcn::MODE_INTERACTIVE_COUNT] = {};

    // Textures
    GLuint glTexIds[bcn::MODE_INTERACTIVE_COUNT] = {};
    size_t vramBytes[bcn::MODE_INTERACTIVE_COUNT] = {};

    // Launcher options (simplified Concept B: single Resolution control)
    AppViewState viewState = STATE_LAUNCHER;
    bcn::TexPreset selectedPreset = bcn::PRESET_MASONRY;
    int selectedResIdx = 0; // 0=256, 1=512, 2=1024
    bcn::TexMode activeMode = bcn::MODE_BC7;

    // Benchmark runtime
    float angle = 0.0f;
    double currentFps = 0.0;
    double lastFrameMs = 0.0;
    bool benchRunning = false;
    int benchStep = 0;
    int benchFrames = 0;
    double benchStepStart = 0.0;
    double benchFps[bcn::MODE_INTERACTIVE_COUNT] = {};
    bool benchDone = false;
    std::string statusMsg = "Ready — OpenGL 3D benchmark stays idle until started.";

    // Clickable hitboxes
    UiRect btnRes[3]{};
    UiRect btnLaunchRun{};
    UiRect btnLaunchSave{};

    UiRect btnBack{};
    UiRect btnMode[5]{};
    UiRect btnRerun{};
    UiRect btnSave{};
};

static LinuxAppState gApp;

static double NowMs() {
    using clock = std::chrono::steady_clock;
    static const auto t0 = clock::now();
    auto dt = std::chrono::duration<double, std::milli>(clock::now() - t0);
    return dt.count();
}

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
    FillRectRgb(x, y, w, h, fillRgb);
    XSetForeground(gApp.dpy, gApp.gc, HexColor(borderRgb));
    XDrawRectangle(gApp.dpy, gApp.mainWin, gApp.gc, x, y, (unsigned)w, (unsigned)h);
}

static void DrawLabel(int x, int y, const std::string& text, unsigned int rgb) {
    XSetForeground(gApp.dpy, gApp.gc, HexColor(rgb));
    XDrawString(gApp.dpy, gApp.mainWin, gApp.gc, x, y, text.c_str(), (int)text.size());
}

static void DrawButton(const UiRect& r, const std::string& label, int style /*0=outline,1=primary amber,2=active*/) {
    unsigned int fill = (style == 1) ? 0xF59E0B : (style == 2 ? 0x1E293B : 0x111621);
    unsigned int border = (style == 1) ? 0xFBBF24 : (style == 2 ? 0x38BDF8 : 0x334155);
    unsigned int fg = (style == 1) ? 0x090D16 : 0xE2E8F0;
    DrawBox(r.x, r.y, r.w, r.h, fill, border);
    int tx = r.x + std::max(8, (r.w - (int)label.size() * 6) / 2);
    int ty = r.y + r.h / 2 + 4;
    DrawLabel(tx, ty, label, fg);
}

static void ReleaseBenchmarkTextures() {
    if (gApp.glCtx && gApp.glWin) {
        glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);
        for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
            if (gApp.glTexIds[i] != 0) {
                glDeleteTextures(1, &gApp.glTexIds[i]);
                gApp.glTexIds[i] = 0;
            }
            gApp.vramBytes[i] = 0;
        }
    }
}

static void BuildBenchmarkTextures() {
    ReleaseBenchmarkTextures();
    glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);

    int sz = bcn::kResolutions[gApp.selectedResIdx];
    std::vector<uint8_t> albedo, normal;
    bcn::BuildProceduralGameTextures(gApp.selectedPreset, sz, albedo, normal);

    auto uploadRaw = [&]() {
        GLuint tid = 0;
        glGenTextures(1, &tid);
        glBindTexture(GL_TEXTURE_2D, tid);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sz, sz, 0, GL_RGBA, GL_UNSIGNED_BYTE, albedo.data());
        gApp.glTexIds[bcn::MODE_RAW] = tid;
        gApp.vramBytes[bcn::MODE_RAW] = albedo.size();
    };
    uploadRaw();

    auto uploadComp = [&](bcn::TexMode m, GLenum glFmt, const std::vector<uint8_t>& src) {
        if (!gApp.fmtSupported[m] || !gApp.pCompressedTexImage2D) return;
        std::vector<uint8_t> enc = bcn::EncodeImageBCn(m, src, sz, sz);
        GLuint tid = 0;
        glGenTextures(1, &tid);
        glBindTexture(GL_TEXTURE_2D, tid);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        gApp.pCompressedTexImage2D(GL_TEXTURE_2D, 0, glFmt, sz, sz, 0, (GLsizei)enc.size(), enc.data());
        gApp.glTexIds[m] = tid;
        gApp.vramBytes[m] = enc.size();
    };

    uploadComp(bcn::MODE_BC1, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, albedo);
    uploadComp(bcn::MODE_BC3, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, albedo);
    uploadComp(bcn::MODE_BC5, GL_COMPRESSED_RG_RGTC2, normal);
    uploadComp(bcn::MODE_BC7, GL_COMPRESSED_RGBA_BPTC_UNORM, albedo);
}

static void SaveReport() {
    bcn::ReportInfo rep;
    rep.platformLabel = "Linux x64 OpenGL / GLX";
    rep.gpuName = gApp.gpuRenderer + " (" + gApp.gpuVendor + ")";
    rep.driverDetail = "OpenGL " + gApp.glVersion;
    rep.supBC1 = gApp.supS3tc;
    rep.supBC3 = gApp.supS3tc;
    rep.supBC4 = gApp.supRgtc;
    rep.supBC5 = gApp.supRgtc;
    rep.supBC6H = gApp.supBptc;
    rep.supBC7 = gApp.supBptc;
    rep.preset = gApp.selectedPreset;
    rep.resolution = bcn::kResolutions[gApp.selectedResIdx];
    rep.activeMode = gApp.activeMode;
    rep.liveFps = gApp.currentFps;
    rep.benchDone = gApp.benchDone;
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) rep.benchFps[i] = gApp.benchFps[i];

    if (bcn::WriteBenchmarkReport(kLinuxReportFile, rep)) {
        gApp.statusMsg = std::string("Saved probe report to ") + kLinuxReportFile;
    } else {
        gApp.statusMsg = std::string("Failed to write ") + kLinuxReportFile;
    }
}

static void DrawLauncherUI() {
    int cw = std::max(720, gApp.winW);
    int ch = std::max(480, gApp.winH);

    // Two-column Concept B Split Diagnostic Console
    FillRectRgb(0, 0, kSidebarW, ch, 0x111621);
    FillRectRgb(kSidebarW, 0, cw - kSidebarW, ch, 0x0B0E14);
    XSetForeground(gApp.dpy, gApp.gc, HexColor(0x222938));
    XDrawLine(gApp.dpy, gApp.mainWin, gApp.gc, kSidebarW, 0, kSidebarW, ch);

    // Left Sidebar: Variant identity, Detected GPU, single Resolution control, actions
    DrawLabel(20, 34, kLinuxAppTitle, 0xF1F5F9);
    DrawLabel(20, 68, "Detected GPU", 0x94A3B8);
    DrawLabel(20, 92, "Vendor  : " + gApp.gpuVendor.substr(0, 28), 0xE2E8F0);
    DrawLabel(20, 112, "Device  : " + gApp.gpuRenderer.substr(0, 28), 0xE2E8F0);
    DrawLabel(20, 132, "OpenGL  : " + gApp.glVersion.substr(0, 28), 0xCBD5E1);
    DrawLabel(20, 152, std::string("Upload  : ") + (gApp.pCompressedTexImage2D ? "glCompressedTexImage2D" : "MISSING"),
              gApp.pCompressedTexImage2D ? 0x10B981 : 0xEF4444);

    DrawLabel(20, 192, "Resolution", 0x94A3B8);
    const char* resLabels[3] = { "256", "512", "1024" };
    int btnW = (kSidebarW - 40 - 12) / 3;
    for (int i = 0; i < 3; i++) {
        gApp.btnRes[i] = { 20 + i * (btnW + 6), 204, btnW, 30 };
        DrawButton(gApp.btnRes[i], resLabels[i], gApp.selectedResIdx == i ? 2 : 0);
    }

    gApp.btnLaunchRun  = { 20, 254, kSidebarW - 40, 40 };
    gApp.btnLaunchSave = { 20, 306, kSidebarW - 40, 38 };
    DrawButton(gApp.btnLaunchRun,  "Run 3D Benchmark", 1);
    DrawButton(gApp.btnLaunchSave, "Save Probe Report", 0);

    DrawLabel(20, ch - 20, std::string("Output: ") + kLinuxReportFile, 0x64748B);

    // Right Main Panel: BC1-BC7 OpenGL Diagnostic Table
    int tblX = kSidebarW + 28;
    int tblY = 24;
    int tblW = std::max(380, cw - tblX - 28);
    int hdrH = 38;
    int rowH = 48;
    int tblH = hdrH + rowH * 7;

    DrawBox(tblX, tblY, tblW, tblH, 0x0D1119, 0x222938);
    DrawBox(tblX, tblY, tblW, hdrH, 0x131822, 0x222938);

    int cFmtX = tblX + 16;
    int cExtX = tblX + (int)(tblW * 0.16);
    int cSupX = tblX + (int)(tblW * 0.60);
    int cBarX = tblX + (int)(tblW * 0.78);
    int cBarW = tblX + tblW - 16 - cBarX;

    DrawLabel(cFmtX, tblY + 24, "Format", 0xCBD5E1);
    DrawLabel(cExtX, tblY + 24, "GL Extension", 0xCBD5E1);
    DrawLabel(cSupX, tblY + 24, "Support", 0xCBD5E1);
    DrawLabel(cBarX, tblY + 24, "Status", 0xCBD5E1);

    struct FmtRow {
        const char* fmt;
        const char* ext;
        bool ok;
        int benchIdx;
    };
    const FmtRow rows[7] = {
        { "BC1",  "EXT_texture_compression_s3tc", gApp.supS3tc, bcn::MODE_BC1 },
        { "BC2",  "EXT_texture_compression_s3tc", gApp.supS3tc, -1 },
        { "BC3",  "EXT_texture_compression_s3tc", gApp.supS3tc, bcn::MODE_BC3 },
        { "BC4",  "ARB_texture_compression_rgtc", gApp.supRgtc, -1 },
        { "BC5",  "ARB_texture_compression_rgtc", gApp.supRgtc, bcn::MODE_BC5 },
        { "BC6H", "ARB_texture_compression_bptc", gApp.supBptc, -1 },
        { "BC7",  "ARB_texture_compression_bptc", gApp.supBptc, bcn::MODE_BC7 }
    };

    for (int i = 0; i < 7; i++) {
        int ry = tblY + hdrH + i * rowH;
        if (i > 0) {
            XSetForeground(gApp.dpy, gApp.gc, HexColor(0x1C2331));
            XDrawLine(gApp.dpy, gApp.mainWin, gApp.gc, tblX + 1, ry, tblX + tblW - 1, ry);
        }

        DrawLabel(cFmtX, ry + 29, rows[i].fmt, 0xF1F5F9);
        DrawLabel(cExtX, ry + 29, rows[i].ext, 0x94A3B8);

        if (gApp.benchDone && rows[i].benchIdx >= 0 && gApp.benchFps[rows[i].benchIdx] > 0.0) {
            char fpsBuf[32];
            std::snprintf(fpsBuf, sizeof(fpsBuf), "%.1f FPS", gApp.benchFps[rows[i].benchIdx]);
            DrawLabel(cSupX, ry + 29, fpsBuf, 0x10B981);
        } else {
            DrawLabel(cSupX, ry + 29, rows[i].ok ? "SUPPORTED" : "UNAVAILABLE", rows[i].ok ? 0x10B981 : 0xEF4444);
        }

        int trackW = std::max(40, cBarW);
        int barY = ry + (rowH - 10) / 2;
        FillRectRgb(cBarX, barY, trackW, 10, 0x1A2232);
        int fillW = rows[i].ok ? trackW : (int)(trackW * 0.2f);
        FillRectRgb(cBarX, barY, fillW, 10, rows[i].ok ? 0x10B981 : 0x991B1B);
    }

    DrawLabel(tblX, tblY + tblH + 22,
        "S3TC = BC1-3  |  RGTC = BC4-5  |  BPTC = BC6H/BC7", 0x64748B);
    DrawLabel(tblX, ch - 20, gApp.statusMsg, 0xCBD5E1);
    XFlush(gApp.dpy);
}

static void DrawBenchmarkHud() {
    DrawBox(0, 0, gApp.winW, 64, 0x0F131C, 0x1E293B);

    gApp.btnBack = { 8, 8, 96, 26 };
    DrawButton(gApp.btnBack, "< Console", 0);

    const char* mLabels[5] = { "1: RGBA8", "2: BC1", "3: BC3", "4: BC5", "5: BC7" };
    for (int i = 0; i < 5; i++) {
        gApp.btnMode[i] = { 112 + i * 82, 8, 76, 26 };
        DrawButton(gApp.btnMode[i], mLabels[i], gApp.activeMode == i ? 2 : 0);
    }
    gApp.btnRerun = { 530, 8, 110, 26 };
    gApp.btnSave  = { 648, 8, 108, 26 };
    DrawButton(gApp.btnRerun, "Re-Run Sweep", 1);
    DrawButton(gApp.btnSave, "Save Report", 0);

    int sz = bcn::kResolutions[gApp.selectedResIdx];
    char hud[512];
    std::snprintf(hud, sizeof(hud),
        "GPU: %s | %s (%dx%d) | Mode: %s | %.1f FPS (%.2f ms) | VRAM: %.1f KB%s",
        gApp.gpuRenderer.substr(0, 28).c_str(),
        bcn::kPresetNames[gApp.selectedPreset], sz, sz,
        bcn::kModeNames[gApp.activeMode],
        gApp.currentFps, gApp.lastFrameMs,
        (double)gApp.vramBytes[gApp.activeMode] / 1024.0,
        gApp.benchRunning ? " [BENCHMARKING...]" : (gApp.benchDone ? " [COMPLETE]" : "")
    );
    DrawLabel(10, 54, hud, 0xCBD5E1);
    XFlush(gApp.dpy);
}

static void StartBenchmarkFromLauncher() {
    gApp.statusMsg = "Encoding BCn textures for 3D benchmark...";
    DrawLauncherUI();

    XMapWindow(gApp.dpy, gApp.glWin);
    XMoveResizeWindow(gApp.dpy, gApp.glWin, 0, 64, (unsigned)gApp.winW, (unsigned)std::max(100, gApp.winH - 64));
    BuildBenchmarkTextures();

    gApp.viewState = STATE_BENCHMARK;
    gApp.benchDone = false;
    gApp.benchRunning = true;
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) gApp.benchFps[i] = 0.0;

    gApp.benchStep = 0;
    gApp.activeMode = bcn::MODE_RAW;
    gApp.benchFrames = 0;
    gApp.benchStepStart = NowMs();
    gApp.currentFps = 0.0;
    gApp.lastFrameMs = 0.0;
    DrawBenchmarkHud();
}

static void ReturnToLauncher() {
    gApp.benchRunning = false;
    XUnmapWindow(gApp.dpy, gApp.glWin);
    ReleaseBenchmarkTextures();
    gApp.viewState = STATE_LAUNCHER;
    if (gApp.benchDone) {
        int sz = bcn::kResolutions[gApp.selectedResIdx];
        char sbuf[256];
        std::snprintf(sbuf, sizeof(sbuf),
            "Last 3D Bench (%dx%d): RGBA8 %.1f | BC1 %.1f | BC3 %.1f | BC5 %.1f | BC7 %.1f FPS",
            sz, sz, gApp.benchFps[0], gApp.benchFps[1], gApp.benchFps[2], gApp.benchFps[3], gApp.benchFps[4]);
        gApp.statusMsg = sbuf;
    } else {
        gApp.statusMsg = "Ready — OpenGL 3D benchmark stays idle until started.";
    }
    DrawLauncherUI();
}

static void RenderGLFrame(float dt) {
    glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);
    int w = std::max(1, gApp.winW);
    int h = std::max(1, gApp.winH - 64);
    glViewport(0, 0, w, h);
    glClearColor(0.043f, 0.055f, 0.078f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    double aspect = (double)w / h;
    glFrustum(-0.5 * aspect, 0.5 * aspect, -0.5, 0.5, 1.0, 40.0);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glTranslatef(0.0f, 0.0f, -3.4f);
    glRotatef(22.0f, 1.0f, 0.0f, 0.0f);
    glRotatef(gApp.angle, 0.0f, 1.0f, 0.0f);
    gApp.angle += dt * 45.0f;
    if (gApp.angle >= 360.0f) gApp.angle -= 360.0f;

    GLuint tex = gApp.glTexIds[gApp.activeMode] ? gApp.glTexIds[gApp.activeMode] : gApp.glTexIds[bcn::MODE_RAW];
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor3f(1.0f, 1.0f, 1.0f);

    glBegin(GL_QUADS);
    // Front
    glTexCoord2f(0, 0); glVertex3f(-1, -1, 1);
    glTexCoord2f(1, 0); glVertex3f( 1, -1, 1);
    glTexCoord2f(1, 1); glVertex3f( 1,  1, 1);
    glTexCoord2f(0, 1); glVertex3f(-1,  1, 1);
    // Back
    glTexCoord2f(0, 0); glVertex3f( 1, -1, -1);
    glTexCoord2f(1, 0); glVertex3f(-1, -1, -1);
    glTexCoord2f(1, 1); glVertex3f(-1,  1, -1);
    glTexCoord2f(0, 1); glVertex3f( 1,  1, -1);
    // Left
    glTexCoord2f(0, 0); glVertex3f(-1, -1, -1);
    glTexCoord2f(1, 0); glVertex3f(-1, -1,  1);
    glTexCoord2f(1, 1); glVertex3f(-1,  1,  1);
    glTexCoord2f(0, 1); glVertex3f(-1,  1, -1);
    // Right
    glTexCoord2f(0, 0); glVertex3f( 1, -1,  1);
    glTexCoord2f(1, 0); glVertex3f( 1, -1, -1);
    glTexCoord2f(1, 1); glVertex3f( 1,  1, -1);
    glTexCoord2f(0, 1); glVertex3f( 1,  1,  1);
    // Top
    glTexCoord2f(0, 0); glVertex3f(-1,  1,  1);
    glTexCoord2f(1, 0); glVertex3f( 1,  1,  1);
    glTexCoord2f(1, 1); glVertex3f( 1,  1, -1);
    glTexCoord2f(0, 1); glVertex3f(-1,  1, -1);
    // Bottom
    glTexCoord2f(0, 0); glVertex3f(-1, -1, -1);
    glTexCoord2f(1, 0); glVertex3f( 1, -1, -1);
    glTexCoord2f(1, 1); glVertex3f( 1, -1,  1);
    glTexCoord2f(0, 1); glVertex3f(-1, -1,  1);
    glEnd();

    glXSwapBuffers(gApp.dpy, gApp.glWin);
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--help") {
        std::cout << kLinuxAppTitle << " (OpenGL/GLX)\n"
                  << "Usage: " << argv[0] << " [--help]\n"
                  << "Starts in Concept B Split Diagnostic Console until Run 3D Benchmark is clicked.\n";
        return 0;
    }

    gApp.dpy = XOpenDisplay(nullptr);
    if (!gApp.dpy) {
        std::cerr << kLinuxAppTitle << ": Unable to open X11 DISPLAY. Launch inside an X11/Wayland-Xwayland desktop session.\n";
        return 1;
    }
    gApp.screen = DefaultScreen(gApp.dpy);

    int attribs[] = { GLX_RGBA, GLX_DEPTH_SIZE, 24, GLX_DOUBLEBUFFER, None };
    XVisualInfo* vi = glXChooseVisual(gApp.dpy, gApp.screen, attribs);
    if (!vi) {
        std::cerr << kLinuxAppTitle << ": No suitable GLX visual found.\n";
        XCloseDisplay(gApp.dpy);
        return 1;
    }

    Window root = RootWindow(gApp.dpy, gApp.screen);
    XSetWindowAttributes swa{};
    swa.colormap = XCreateColormap(gApp.dpy, root, vi->visual, AllocNone);
    swa.event_mask = ExposureMask | KeyPressMask | ButtonPressMask | StructureNotifyMask;

    gApp.mainWin = XCreateWindow(gApp.dpy, root, 0, 0, (unsigned)gApp.winW, (unsigned)gApp.winH, 0,
        vi->depth, InputOutput, vi->visual, CWColormap | CWEventMask, &swa);
    XStoreName(gApp.dpy, gApp.mainWin, kLinuxAppTitle);
    gApp.wmDelete = XInternAtom(gApp.dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(gApp.dpy, gApp.mainWin, &gApp.wmDelete, 1);

    XSetWindowAttributes glSwa{};
    glSwa.colormap = swa.colormap;
    glSwa.event_mask = ExposureMask;
    gApp.glWin = XCreateWindow(gApp.dpy, gApp.mainWin, 0, 64, (unsigned)gApp.winW, (unsigned)(gApp.winH - 64),
        0, vi->depth, InputOutput, vi->visual, CWColormap | CWEventMask, &glSwa);

    gApp.glCtx = glXCreateContext(gApp.dpy, vi, nullptr, GL_TRUE);
    XFree(vi);
    if (!gApp.glCtx) {
        std::cerr << kLinuxAppTitle << ": Failed to create GLX context.\n";
        return 1;
    }

    // Probe OpenGL renderer & BCn extensions immediately for Launcher Console
    glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);
    const char* vStr = (const char*)glGetString(GL_VENDOR);
    const char* rStr = (const char*)glGetString(GL_RENDERER);
    const char* gStr = (const char*)glGetString(GL_VERSION);
    const char* eStr = (const char*)glGetString(GL_EXTENSIONS);
    if (vStr) gApp.gpuVendor = vStr;
    if (rStr) gApp.gpuRenderer = rStr;
    if (gStr) gApp.glVersion = gStr;
    std::string exts = eStr ? eStr : "";
    gApp.supS3tc = exts.find("GL_EXT_texture_compression_s3tc") != std::string::npos;
    gApp.supRgtc = exts.find("GL_ARB_texture_compression_rgtc") != std::string::npos ||
                   exts.find("GL_EXT_texture_compression_rgtc") != std::string::npos;
    gApp.supBptc = exts.find("GL_ARB_texture_compression_bptc") != std::string::npos ||
                   exts.find("GL_EXT_texture_compression_bptc") != std::string::npos;

    gApp.fmtSupported[bcn::MODE_RAW] = true;
    gApp.fmtSupported[bcn::MODE_BC1] = gApp.supS3tc;
    gApp.fmtSupported[bcn::MODE_BC3] = gApp.supS3tc;
    gApp.fmtSupported[bcn::MODE_BC5] = gApp.supRgtc;
    gApp.fmtSupported[bcn::MODE_BC7] = gApp.supBptc;

    gApp.pCompressedTexImage2D = (PFNGLCOMPRESSEDTEXIMAGE2DPROC_LOCAL)
        glXGetProcAddressARB((const GLubyte*)"glCompressedTexImage2D");

    gApp.gc = XCreateGC(gApp.dpy, gApp.mainWin, 0, nullptr);
    XMapWindow(gApp.dpy, gApp.mainWin);
    DrawLauncherUI();

    double lastTime = NowMs();
    double fpsTimer = lastTime;
    int fpsFrames = 0;
    bool running = true;

    while (running) {
        if (gApp.viewState == STATE_LAUNCHER) {
            XEvent ev{};
            XNextEvent(gApp.dpy, &ev);
            if (ev.type == ClientMessage && (Atom)ev.xclient.data.l[0] == gApp.wmDelete) {
                running = false;
            } else if (ev.type == ConfigureNotify) {
                gApp.winW = ev.xconfigure.width;
                gApp.winH = ev.xconfigure.height;
                DrawLauncherUI();
            } else if (ev.type == Expose) {
                DrawLauncherUI();
            } else if (ev.type == KeyPress) {
                KeySym ks = XLookupKeysym(&ev.xkey, 0);
                if (ks == XK_Escape) running = false;
                else if (ks == XK_Return || ks == XK_b || ks == XK_B) StartBenchmarkFromLauncher();
                else if (ks == XK_s || ks == XK_S) { SaveReport(); DrawLauncherUI(); }
            } else if (ev.type == ButtonPress && ev.xbutton.button == Button1) {
                int mx = ev.xbutton.x, my = ev.xbutton.y;
                for (int i = 0; i < 3; i++) {
                    if (gApp.btnRes[i].contains(mx, my)) { gApp.selectedResIdx = i; DrawLauncherUI(); }
                }
                if (gApp.btnLaunchRun.contains(mx, my)) StartBenchmarkFromLauncher();
                else if (gApp.btnLaunchSave.contains(mx, my)) { SaveReport(); DrawLauncherUI(); }
            }
            lastTime = NowMs();
            fpsTimer = lastTime;
            fpsFrames = 0;
            continue;
        }

        while (XPending(gApp.dpy) > 0) {
            XEvent ev{};
            XNextEvent(gApp.dpy, &ev);
            if (ev.type == ClientMessage && (Atom)ev.xclient.data.l[0] == gApp.wmDelete) {
                running = false;
            } else if (ev.type == ConfigureNotify) {
                gApp.winW = ev.xconfigure.width;
                gApp.winH = ev.xconfigure.height;
                XMoveResizeWindow(gApp.dpy, gApp.glWin, 0, 64, (unsigned)gApp.winW, (unsigned)std::max(100, gApp.winH - 64));
                DrawBenchmarkHud();
            } else if (ev.type == Expose) {
                DrawBenchmarkHud();
            } else if (ev.type == KeyPress) {
                KeySym ks = XLookupKeysym(&ev.xkey, 0);
                if (ks == XK_Escape) ReturnToLauncher();
                else if (ks >= XK_1 && ks <= XK_5 && !gApp.benchRunning) {
                    bcn::TexMode m = (bcn::TexMode)(ks - XK_1);
                    if (gApp.glTexIds[m]) { gApp.activeMode = m; DrawBenchmarkHud(); }
                } else if (ks == XK_b || ks == XK_B) {
                    StartBenchmarkFromLauncher();
                } else if (ks == XK_s || ks == XK_S) {
                    SaveReport();
                    DrawBenchmarkHud();
                }
            } else if (ev.type == ButtonPress && ev.xbutton.button == Button1) {
                int mx = ev.xbutton.x, my = ev.xbutton.y;
                if (gApp.btnBack.contains(mx, my)) ReturnToLauncher();
                else if (gApp.btnRerun.contains(mx, my)) StartBenchmarkFromLauncher();
                else if (gApp.btnSave.contains(mx, my)) { SaveReport(); DrawBenchmarkHud(); }
                else if (!gApp.benchRunning) {
                    for (int i = 0; i < 5; i++) {
                        if (gApp.btnMode[i].contains(mx, my) && gApp.glTexIds[i]) {
                            gApp.activeMode = (bcn::TexMode)i;
                            DrawBenchmarkHud();
                        }
                    }
                }
            }
        }

        if (!running || gApp.viewState != STATE_BENCHMARK) continue;

        double now = NowMs();
        float dt = (float)std::max(0.0001, (now - lastTime) / 1000.0);
        gApp.lastFrameMs = now - lastTime;
        lastTime = now;

        RenderGLFrame(dt);
        fpsFrames++;

        if (gApp.benchRunning) {
            gApp.benchFrames++;
            if (now - gApp.benchStepStart >= 1200.0 && gApp.benchFrames >= 10) {
                gApp.benchFps[gApp.benchStep] = (double)gApp.benchFrames * 1000.0 / (now - gApp.benchStepStart);
                gApp.benchStep++;
                while (gApp.benchStep < bcn::MODE_INTERACTIVE_COUNT && !gApp.glTexIds[gApp.benchStep]) {
                    gApp.benchFps[gApp.benchStep] = 0.0;
                    gApp.benchStep++;
                }
                if (gApp.benchStep >= bcn::MODE_INTERACTIVE_COUNT) {
                    gApp.benchRunning = false;
                    gApp.benchDone = true;
                    DrawBenchmarkHud();
                } else {
                    gApp.activeMode = (bcn::TexMode)gApp.benchStep;
                    gApp.benchFrames = 0;
                    gApp.benchStepStart = now;
                    DrawBenchmarkHud();
                }
            }
        }

        if (now - fpsTimer >= 400.0) {
            gApp.currentFps = (double)fpsFrames * 1000.0 / (now - fpsTimer);
            fpsFrames = 0;
            fpsTimer = now;
            DrawBenchmarkHud();
        }
    }

    ReleaseBenchmarkTextures();
    if (gApp.glCtx) glXDestroyContext(gApp.dpy, gApp.glCtx);
    if (gApp.gc) XFreeGC(gApp.dpy, gApp.gc);
    if (gApp.dpy) XCloseDisplay(gApp.dpy);
    return 0;
}
