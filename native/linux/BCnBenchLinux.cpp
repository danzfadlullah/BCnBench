// BCnBenchLinux.cpp — Launcher-First Native Linux X11 + OpenGL/GLX BC1–BC7 GPU Benchmark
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

struct LinuxAppState {
    Display* dpy = nullptr;
    int screen = 0;
    Window mainWin = 0;
    Window glWin = 0;
    GLXContext glCtx = nullptr;
    GC gc = nullptr;
    Atom wmDelete = 0;
    int winW = 980;
    int winH = 640;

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

    // Launcher options
    AppViewState viewState = STATE_LAUNCHER;
    bcn::TexPreset selectedPreset = bcn::PRESET_MASONRY;
    int selectedResIdx = 0; // 0=256, 1=512, 2=1024
    int selectedScope = 0;  // 0=All, 1..5=mode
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
    std::string statusMsg = "Idle — 3D renderer will not start until you click Run Benchmark.";

    // Clickable hitboxes
    UiRect btnRes[3]{};
    UiRect btnPreset[3]{};
    UiRect btnScope[6]{};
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

static void DrawBox(int x, int y, int w, int h, unsigned int fillRgb, unsigned int borderRgb) {
    XSetForeground(gApp.dpy, gApp.gc, HexColor(fillRgb));
    XFillRectangle(gApp.dpy, gApp.mainWin, gApp.gc, x, y, (unsigned)w, (unsigned)h);
    XSetForeground(gApp.dpy, gApp.gc, HexColor(borderRgb));
    XDrawRectangle(gApp.dpy, gApp.mainWin, gApp.gc, x, y, (unsigned)w, (unsigned)h);
}

static void DrawLabel(int x, int y, const std::string& text, unsigned int rgb) {
    XSetForeground(gApp.dpy, gApp.gc, HexColor(rgb));
    XDrawString(gApp.dpy, gApp.mainWin, gApp.gc, x, y, text.c_str(), (int)text.size());
}

static void DrawButton(const UiRect& r, const std::string& label, bool primary, bool active) {
    unsigned int fill = primary ? 0xF59E0B : (active ? 0x0284C7 : 0x1E293B);
    unsigned int border = primary ? 0xFBBF24 : (active ? 0x38BDF8 : 0x334155);
    unsigned int fg = (primary || active) ? 0x090D16 : 0xE2E8F0;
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

    if (bcn::WriteBenchmarkReport("BCnBench_Report.txt", rep)) {
        gApp.statusMsg = "Saved report to BCnBench_Report.txt";
    } else {
        gApp.statusMsg = "Failed to write BCnBench_Report.txt";
    }
}

static void DrawLauncherUI() {
    XSetForeground(gApp.dpy, gApp.gc, HexColor(0x0B0E14));
    XFillRectangle(gApp.dpy, gApp.mainWin, gApp.gc, 0, 0, (unsigned)gApp.winW, (unsigned)gApp.winH);

    DrawLabel(28, 38, "BCn Bench  (Linux x64 OpenGL/GLX Launcher)", 0xF1F5F9);
    DrawLabel(28, 58, "Verify GPU BC1-BC7 extension support and configure test parameters before launching 3D rendering.", 0x94A3B8);

    int cardW = std::max(400, (gApp.winW - 84) / 2);
    int leftX = 28;
    int rightX = leftX + cardW + 28;

    // Card 1: Detected GPU
    DrawBox(leftX, 82, cardW, 175, 0x131822, 0x2A3447);
    DrawLabel(leftX + 16, 106, "DETECTED OPENGL GPU", 0xF59E0B);
    DrawLabel(leftX + 16, 134, "Vendor   : " + gApp.gpuVendor.substr(0, 44), 0xE2E8F0);
    DrawLabel(leftX + 16, 158, "Renderer : " + gApp.gpuRenderer.substr(0, 44), 0xE2E8F0);
    DrawLabel(leftX + 16, 182, "GL Ver   : " + gApp.glVersion.substr(0, 44), 0xE2E8F0);
    DrawLabel(leftX + 16, 206, std::string("Upload   : ") + (gApp.pCompressedTexImage2D ? "glCompressedTexImage2D READY" : "MISSING"), 0x94A3B8);

    // Card 2: BC1-BC7 Matrix
    DrawBox(rightX, 82, cardW, 175, 0x131822, 0x2A3447);
    DrawLabel(rightX + 16, 106, "OPENGL BC1-BC7 EXTENSION SUPPORT", 0xF59E0B);
    struct Row { const char* name; bool ok; };
    Row rows[6] = {
        { "BC1 (S3TC DXT1)", gApp.supS3tc },
        { "BC3 (S3TC DXT5)", gApp.supS3tc },
        { "BC4 (RGTC1)",     gApp.supRgtc },
        { "BC5 (RGTC2)",     gApp.supRgtc },
        { "BC6H (BPTC HDR)", gApp.supBptc },
        { "BC7 (BPTC RGBA)", gApp.supBptc }
    };
    for (int i = 0; i < 6; i++) {
        int ry = 132 + i * 20;
        DrawLabel(rightX + 16, ry, rows[i].name, 0xCBD5E1);
        DrawLabel(rightX + cardW - 104, ry, rows[i].ok ? "SUPPORTED" : "UNAVAILABLE", rows[i].ok ? 0x34D399 : 0xF87171);
    }

    // Card 3: Benchmark Options
    DrawBox(leftX, 276, gApp.winW - 56, 244, 0x131822, 0x2A3447);
    DrawLabel(leftX + 16, 300, "BENCHMARK TEST OPTIONS", 0xF59E0B);

    DrawLabel(leftX + 16, 326, "Texture Resolution:", 0x94A3B8);
    const char* resLabels[3] = { "256 x 256", "512 x 512", "1024 x 1024" };
    for (int i = 0; i < 3; i++) {
        gApp.btnRes[i] = { leftX + 150 + i * 114, 309, 104, 26 };
        DrawButton(gApp.btnRes[i], resLabels[i], false, gApp.selectedResIdx == i);
    }

    DrawLabel(leftX + 16, 366, "Material Preset:", 0x94A3B8);
    const char* preLabels[3] = { "Stone Masonry", "Armored Alloy", "Runic Gradient" };
    for (int i = 0; i < 3; i++) {
        gApp.btnPreset[i] = { leftX + 150 + i * 150, 349, 140, 26 };
        DrawButton(gApp.btnPreset[i], preLabels[i], false, gApp.selectedPreset == i);
    }

    DrawLabel(leftX + 16, 406, "Target Scope:", 0x94A3B8);
    const char* scopeLabels[6] = { "All Formats", "RGBA8", "BC1", "BC3", "BC5", "BC7" };
    for (int i = 0; i < 6; i++) {
        int bw = (i == 0) ? 104 : 66;
        int bx = leftX + 150 + (i == 0 ? 0 : 112 + (i - 1) * 74);
        gApp.btnScope[i] = { bx, 389, bw, 26 };
        DrawButton(gApp.btnScope[i], scopeLabels[i], false, gApp.selectedScope == i);
    }

    gApp.btnLaunchRun = { leftX + 16, 444, 210, 44 };
    gApp.btnLaunchSave = { leftX + 242, 444, 210, 44 };
    DrawButton(gApp.btnLaunchRun, "Run Benchmark", true, false);
    DrawButton(gApp.btnLaunchSave, "Save Probe Report (.txt)", false, false);

    DrawLabel(leftX, 552, gApp.statusMsg, 0x94A3B8);
    XFlush(gApp.dpy);
}

static void DrawBenchmarkHud() {
    DrawBox(0, 0, gApp.winW, 64, 0x0F131C, 0x1E293B);

    gApp.btnBack = { 8, 8, 96, 26 };
    DrawButton(gApp.btnBack, "< Launcher", false, false);

    const char* mLabels[5] = { "1: RGBA8", "2: BC1", "3: BC3", "4: BC5", "5: BC7" };
    for (int i = 0; i < 5; i++) {
        gApp.btnMode[i] = { 112 + i * 82, 8, 76, 26 };
        DrawButton(gApp.btnMode[i], mLabels[i], false, gApp.activeMode == i);
    }
    gApp.btnRerun = { 530, 8, 110, 26 };
    gApp.btnSave  = { 648, 8, 108, 26 };
    DrawButton(gApp.btnRerun, "Re-Run Sweep", true, false);
    DrawButton(gApp.btnSave, "Save Report", false, false);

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
    gApp.statusMsg = "Encoding BCn textures...";
    DrawLauncherUI();

    XMapWindow(gApp.dpy, gApp.glWin);
    XMoveResizeWindow(gApp.dpy, gApp.glWin, 0, 64, (unsigned)gApp.winW, (unsigned)std::max(100, gApp.winH - 64));
    BuildBenchmarkTextures();

    gApp.viewState = STATE_BENCHMARK;
    gApp.benchDone = false;
    gApp.benchRunning = true;
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) gApp.benchFps[i] = 0.0;

    if (gApp.selectedScope == 0) {
        gApp.benchStep = 0;
        gApp.activeMode = bcn::MODE_RAW;
    } else {
        bcn::TexMode target = (bcn::TexMode)(gApp.selectedScope - 1);
        if (!gApp.glTexIds[target]) target = bcn::MODE_RAW;
        gApp.benchStep = (int)target;
        gApp.activeMode = target;
    }

    gApp.benchFrames = 0;
    gApp.benchStepStart = NowMs();
    gApp.currentFps = 0.0;
    gApp.lastFrameMs = 0.0;
    gApp.statusMsg = "Ready — 3D renderer will not start until you click Run Benchmark.";
    DrawBenchmarkHud();
}

static void ReturnToLauncher() {
    gApp.benchRunning = false;
    XUnmapWindow(gApp.dpy, gApp.glWin);
    ReleaseBenchmarkTextures();
    gApp.viewState = STATE_LAUNCHER;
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
        std::cout << "BCn Bench (Linux x64 OpenGL/GLX)\n"
                  << "Usage: " << argv[0] << " [--help]\n"
                  << "Starts in Launcher mode (GPU probe + options) until Run Benchmark is clicked.\n";
        return 0;
    }

    gApp.dpy = XOpenDisplay(nullptr);
    if (!gApp.dpy) {
        std::cerr << "BCn Bench: Unable to open X11 DISPLAY. Launch inside an X11/Wayland-Xwayland desktop session.\n";
        return 1;
    }
    gApp.screen = DefaultScreen(gApp.dpy);

    int attribs[] = { GLX_RGBA, GLX_DEPTH_SIZE, 24, GLX_DOUBLEBUFFER, None };
    XVisualInfo* vi = glXChooseVisual(gApp.dpy, gApp.screen, attribs);
    if (!vi) {
        std::cerr << "BCn Bench: No suitable GLX visual found.\n";
        XCloseDisplay(gApp.dpy);
        return 1;
    }

    Window root = RootWindow(gApp.dpy, gApp.screen);
    XSetWindowAttributes swa{};
    swa.colormap = XCreateColormap(gApp.dpy, root, vi->visual, AllocNone);
    swa.event_mask = ExposureMask | KeyPressMask | ButtonPressMask | StructureNotifyMask;

    gApp.mainWin = XCreateWindow(gApp.dpy, root, 0, 0, (unsigned)gApp.winW, (unsigned)gApp.winH, 0,
        vi->depth, InputOutput, vi->visual, CWColormap | CWEventMask, &swa);
    XStoreName(gApp.dpy, gApp.mainWin, "BCn Bench - Linux OpenGL Launcher & Benchmark");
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
        std::cerr << "BCn Bench: Failed to create GLX context.\n";
        return 1;
    }

    // Probe OpenGL renderer & BCn extensions immediately for Launcher UI (no 3D loop started!)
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
            // Block cleanly on XNextEvent so 0% 3D rendering happens before Run Benchmark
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
                    if (gApp.btnPreset[i].contains(mx, my)) { gApp.selectedPreset = (bcn::TexPreset)i; DrawLauncherUI(); }
                }
                for (int i = 0; i < 6; i++) {
                    if (gApp.btnScope[i].contains(mx, my)) { gApp.selectedScope = i; DrawLauncherUI(); }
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
                if (gApp.selectedScope != 0) {
                    gApp.benchRunning = false;
                    gApp.benchDone = true;
                    DrawBenchmarkHud();
                } else {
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
