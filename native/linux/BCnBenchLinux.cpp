// BCnBenchLinux.cpp — Concept B Split Diagnostic Console Linux X11 + OpenGL/GLX BC1–BC7 Benchmark
// Build: g++ -O2 -std=c++17 native/linux/BCnBenchLinux.cpp -o public/BCnBench_linux_x64 -lX11 -lGL -ldl -lpthread

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <GL/gl.h>
#include <GL/glx.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <time.h>

#include <atomic>
#include <thread>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "../bcn_core.hpp"
#include "../bcn_options.hpp"
#include "../bcn_png.hpp"
#include "../bcn_scene.hpp"
#include "../bcn_i18n.hpp"
#include "../bcn_bench_verify.hpp"
#include "../bcn_dx12_sim.hpp"
#include "../bcn_gl.hpp"
#include "../bcn_result.hpp"
#include "../bcn_unified_report.hpp"
#include "../bcn_vk.hpp"
#include "../bcn_zip_bundle.hpp"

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
#ifndef GL_SHADING_LANGUAGE_VERSION
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_TEXTURE1
#define GL_TEXTURE1 0x84C1
#endif
#ifndef GL_TEXTURE2
#define GL_TEXTURE2 0x84C2
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT 0x8D00
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

typedef void (*PFNGLCOMPRESSEDTEXIMAGE2DPROC_LOCAL)(
    GLenum target, GLint level, GLenum internalformat,
    GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const void* data);
typedef void (*PFNGLXSWAPINTERVALEXTPROC_LOCAL)(Display* dpy, GLXDrawable drawable, int interval);
typedef int  (*PFNGLXSWAPINTERVALMESAPROC_LOCAL)(unsigned int interval);
typedef int  (*PFNGLXSWAPINTERVALSGIPROC_LOCAL)(int interval);

typedef void   (*PFNGLGENBUFFERSPROC_LOCAL)(GLsizei n, GLuint* buffers);
typedef void   (*PFNGLDELETEBUFFERSPROC_LOCAL)(GLsizei n, const GLuint* buffers);
typedef void   (*PFNGLBINDBUFFERPROC_LOCAL)(GLenum target, GLuint buffer);
typedef void   (*PFNGLBUFFERDATAPROC_LOCAL)(GLenum target, ptrdiff_t size, const void* data, GLenum usage);
typedef GLuint (*PFNGLCREATESHADERPROC_LOCAL)(GLenum type);
typedef void   (*PFNGLSHADERSOURCEPROC_LOCAL)(GLuint shader, GLsizei count, const char* const* string, const GLint* length);
typedef void   (*PFNGLCOMPILESHADERPROC_LOCAL)(GLuint shader);
typedef void   (*PFNGLGETSHADERIVPROC_LOCAL)(GLuint shader, GLenum pname, GLint* params);
typedef void   (*PFNGLGETSHADERINFOLOGPROC_LOCAL)(GLuint shader, GLsizei bufSize, GLsizei* length, char* infoLog);
typedef void   (*PFNGLDELETESHADERPROC_LOCAL)(GLuint shader);
typedef GLuint (*PFNGLCREATEPROGRAMPROC_LOCAL)(void);
typedef void   (*PFNGLATTACHSHADERPROC_LOCAL)(GLuint program, GLuint shader);
typedef void   (*PFNGLLINKPROGRAMPROC_LOCAL)(GLuint program);
typedef void   (*PFNGLGETPROGRAMIVPROC_LOCAL)(GLuint program, GLenum pname, GLint* params);
typedef void   (*PFNGLGETPROGRAMINFOLOGPROC_LOCAL)(GLuint program, GLsizei bufSize, GLsizei* length, char* infoLog);
typedef void   (*PFNGLUSEPROGRAMPROC_LOCAL)(GLuint program);
typedef void   (*PFNGLDELETEPROGRAMPROC_LOCAL)(GLuint program);
typedef void   (*PFNGLBINDATTRIBLOCATIONPROC_LOCAL)(GLuint program, GLuint index, const char* name);
typedef void   (*PFNGLENABLEVERTEXATTRIBARRAYPROC_LOCAL)(GLuint index);
typedef void   (*PFNGLDISABLEVERTEXATTRIBARRAYPROC_LOCAL)(GLuint index);
typedef void   (*PFNGLVERTEXATTRIBPOINTERPROC_LOCAL)(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer);
typedef GLint  (*PFNGLGETUNIFORMLOCATIONPROC_LOCAL)(GLuint program, const char* name);
typedef void   (*PFNGLUNIFORM1IPROC_LOCAL)(GLint location, GLint v0);
typedef void   (*PFNGLUNIFORM1FPROC_LOCAL)(GLint location, GLfloat v0);
typedef void   (*PFNGLUNIFORM3FPROC_LOCAL)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2);
typedef void   (*PFNGLUNIFORM4FPROC_LOCAL)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3);
typedef void   (*PFNGLUNIFORMMATRIX4FVPROC_LOCAL)(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value);
typedef void   (*PFNGLACTIVETEXTUREPROC_LOCAL)(GLenum texture);

typedef void   (*PFNGLGENFRAMEBUFFERSPROC_LOCAL)(GLsizei n, GLuint* framebuffers);
typedef void   (*PFNGLDELETEFRAMEBUFFERSPROC_LOCAL)(GLsizei n, const GLuint* framebuffers);
typedef void   (*PFNGLBINDFRAMEBUFFERPROC_LOCAL)(GLenum target, GLuint framebuffer);
typedef void   (*PFNGLFRAMEBUFFERTEXTURE2DPROC_LOCAL)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level);
typedef GLenum (*PFNGLCHECKFRAMEBUFFERSTATUSPROC_LOCAL)(GLenum target);

static constexpr int kGlShadowSize = 1024;
static constexpr int kSidebarW = 280;
static constexpr int kToolbarH = 66;
static constexpr const char* kLinuxAppTitle = "BCn Bench Linux x64";
static constexpr const char* kLinuxReportFile = "BCnBench_Linux_Report.txt";

static const char* kGlShadowVS = R"(
#version 120
attribute vec3 aPos;
uniform mat4 uLightWorldMvp;
void main() {
    gl_Position = uLightWorldMvp * vec4(aPos, 1.0);
}
)";

static const char* kGlShadowFS = R"(
#version 120
void main() {
    gl_FragColor = vec4(1.0);
}
)";

static const char* kGlCourtyardVS = R"(
#version 120
attribute vec3 aPos;
attribute vec3 aNorm;
attribute vec3 aTang;
attribute vec2 aUv;

uniform mat4 uMvp;
uniform mat4 uModel;
uniform mat4 uLightMvp;

varying vec3 vWorldPos;
varying vec3 vWorldN;
varying vec3 vWorldT;
varying vec3 vWorldB;
varying vec2 vUv;
varying vec4 vLightPos;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    mat3 m3 = mat3(uModel[0].xyz, uModel[1].xyz, uModel[2].xyz);
    vWorldN = normalize(m3 * aNorm);
    vWorldT = normalize(m3 * aTang);
    vWorldB = cross(vWorldN, vWorldT);
    vUv = aUv;
    vLightPos = uLightMvp * wp;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

static const char* kGlCourtyardFS = R"(
#version 120
uniform sampler2D uTexDiff;
uniform sampler2D uTexNorm;
uniform sampler2D uTexShadow;

uniform vec4 uCamPosFog;
uniform vec4 uSunDir;
uniform vec4 uSunCol;
uniform vec4 uPt0Pos;
uniform vec4 uPt0Col;
uniform vec4 uPt1Pos;
uniform vec4 uPt1Col;
uniform vec4 uFogCol;
uniform vec4 uMatParam;
uniform vec4 uTintEmissive;
uniform float uShadowEnabled;

varying vec3 vWorldPos;
varying vec3 vWorldN;
varying vec3 vWorldT;
varying vec3 vWorldB;
varying vec2 vUv;
varying vec4 vLightPos;

float EvalPcfShadow(vec4 lp, float ndotl) {
    if (uShadowEnabled < 0.5) return 1.0;
    vec3 ndc = lp.xyz / max(lp.w, 1e-5);
    vec2 suv = ndc.xy * 0.5 + 0.5;
    if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0 || ndc.z > 1.0 || ndc.z < -1.0) {
        return 1.0;
    }
    float bias = max(0.0012, 0.0038 * (1.0 - ndotl));
    float dRef = (ndc.z * 0.5 + 0.5) - bias;
    float texel = 1.0 / 1024.0;
    float s = 0.0;
    s += (texture2D(uTexShadow, suv + vec2(-0.5, -0.5) * texel).r >= dRef) ? 1.0 : 0.0;
    s += (texture2D(uTexShadow, suv + vec2( 0.5, -0.5) * texel).r >= dRef) ? 1.0 : 0.0;
    s += (texture2D(uTexShadow, suv + vec2(-0.5,  0.5) * texel).r >= dRef) ? 1.0 : 0.0;
    s += (texture2D(uTexShadow, suv + vec2( 0.5,  0.5) * texel).r >= dRef) ? 1.0 : 0.0;
    return s * 0.25;
}

void main() {
    vec4 albTex = texture2D(uTexDiff, vUv);
    vec3 albedo = albTex.rgb * uTintEmissive.rgb;

    vec2 nXY = texture2D(uTexNorm, vUv).xy * 2.0 - 1.0;
    float nZ = sqrt(clamp(1.0 - dot(nXY, nXY), 0.0, 1.0));
    vec3 N = normalize(vWorldT * nXY.x + vWorldB * nXY.y + vWorldN * nZ);
    vec3 V = normalize(uCamPosFog.xyz - vWorldPos);

    float rough = clamp(uMatParam.x, 0.12, 0.96);
    float metal = uMatParam.y;
    float shininess = mix(72.0, 8.0, rough);
    vec3 diffCol = albedo * (1.0 - 0.85 * metal);
    vec3 specCol = mix(vec3(0.04, 0.04, 0.04), albedo, metal);

    vec3 Ls = normalize(uSunDir.xyz);
    float ndotlS = clamp(dot(N, Ls), 0.0, 1.0);
    float shadow = EvalPcfShadow(vLightPos, ndotlS);
    vec3 Hs = normalize(Ls + V);
    float specS = pow(clamp(dot(N, Hs), 0.0, 1.0), shininess) * mix(0.85, 0.12, rough);
    vec3 lit = (diffCol * ndotlS + specCol * specS) * uSunCol.rgb * shadow;

    vec3 d0 = uPt0Pos.xyz - vWorldPos;
    float att0 = 1.0 / (1.0 + 0.18 * dot(d0, d0));
    vec3 L0 = normalize(d0);
    float ndl0 = clamp(dot(N, L0), 0.0, 1.0);
    vec3 H0 = normalize(L0 + V);
    float sp0 = pow(clamp(dot(N, H0), 0.0, 1.0), shininess) * mix(0.70, 0.10, rough);
    lit += (diffCol * ndl0 + specCol * sp0) * uPt0Col.rgb * att0;

    vec3 d1 = uPt1Pos.xyz - vWorldPos;
    float att1 = 1.0 / (1.0 + 0.22 * dot(d1, d1));
    vec3 L1 = normalize(d1);
    float ndl1 = clamp(dot(N, L1), 0.0, 1.0);
    vec3 H1 = normalize(L1 + V);
    float sp1 = pow(clamp(dot(N, H1), 0.0, 1.0), shininess) * mix(0.70, 0.10, rough);
    lit += (diffCol * ndl1 + specCol * sp1) * uPt1Col.rgb * att1;

    float hemi = 0.5 + 0.5 * N.y;
    lit += diffCol * mix(vec3(0.06, 0.07, 0.10), vec3(0.18, 0.20, 0.25), hemi);

    float emis = uTintEmissive.w;
    float runeGlow = clamp((albedo.b - albedo.r) * 1.8, 0.0, 1.0) * emis;
    lit += albedo * (runeGlow * 1.45 + max(0.0, emis - 0.9) * 0.5);

    float dist = length(uCamPosFog.xyz - vWorldPos);
    float fogT = 1.0 - exp(-pow(dist * uCamPosFog.w, 1.4));
    lit = mix(lit, uFogCol.rgb, clamp(fogT, 0.0, 1.0));
    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
)";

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
    int winW = 960;
    int winH = 600;

    // GL/GLX Function Pointers
    PFNGLCOMPRESSEDTEXIMAGE2DPROC_LOCAL pCompressedTexImage2D = nullptr;
    PFNGLXSWAPINTERVALEXTPROC_LOCAL pSwapIntervalEXT = nullptr;
    PFNGLXSWAPINTERVALMESAPROC_LOCAL pSwapIntervalMESA = nullptr;
    PFNGLXSWAPINTERVALSGIPROC_LOCAL pSwapIntervalSGI = nullptr;

    PFNGLGENBUFFERSPROC_LOCAL pGenBuffers = nullptr;
    PFNGLDELETEBUFFERSPROC_LOCAL pDeleteBuffers = nullptr;
    PFNGLBINDBUFFERPROC_LOCAL pBindBuffer = nullptr;
    PFNGLBUFFERDATAPROC_LOCAL pBufferData = nullptr;
    PFNGLCREATESHADERPROC_LOCAL pCreateShader = nullptr;
    PFNGLSHADERSOURCEPROC_LOCAL pShaderSource = nullptr;
    PFNGLCOMPILESHADERPROC_LOCAL pCompileShader = nullptr;
    PFNGLGETSHADERIVPROC_LOCAL pGetShaderiv = nullptr;
    PFNGLGETSHADERINFOLOGPROC_LOCAL pGetShaderInfoLog = nullptr;
    PFNGLDELETESHADERPROC_LOCAL pDeleteShader = nullptr;
    PFNGLCREATEPROGRAMPROC_LOCAL pCreateProgram = nullptr;
    PFNGLATTACHSHADERPROC_LOCAL pAttachShader = nullptr;
    PFNGLLINKPROGRAMPROC_LOCAL pLinkProgram = nullptr;
    PFNGLGETPROGRAMIVPROC_LOCAL pGetProgramiv = nullptr;
    PFNGLGETPROGRAMINFOLOGPROC_LOCAL pGetProgramInfoLog = nullptr;
    PFNGLUSEPROGRAMPROC_LOCAL pUseProgram = nullptr;
    PFNGLDELETEPROGRAMPROC_LOCAL pDeleteProgram = nullptr;
    PFNGLBINDATTRIBLOCATIONPROC_LOCAL pBindAttribLocation = nullptr;
    PFNGLENABLEVERTEXATTRIBARRAYPROC_LOCAL pEnableVertexAttribArray = nullptr;
    PFNGLDISABLEVERTEXATTRIBARRAYPROC_LOCAL pDisableVertexAttribArray = nullptr;
    PFNGLVERTEXATTRIBPOINTERPROC_LOCAL pVertexAttribPointer = nullptr;
    PFNGLGETUNIFORMLOCATIONPROC_LOCAL pGetUniformLocation = nullptr;
    PFNGLUNIFORM1IPROC_LOCAL pUniform1i = nullptr;
    PFNGLUNIFORM1FPROC_LOCAL pUniform1f = nullptr;
    PFNGLUNIFORM3FPROC_LOCAL pUniform3f = nullptr;
    PFNGLUNIFORM4FPROC_LOCAL pUniform4f = nullptr;
    PFNGLUNIFORMMATRIX4FVPROC_LOCAL pUniformMatrix4fv = nullptr;
    PFNGLACTIVETEXTUREPROC_LOCAL pActiveTexture = nullptr;

    PFNGLGENFRAMEBUFFERSPROC_LOCAL pGenFramebuffers = nullptr;
    PFNGLDELETEFRAMEBUFFERSPROC_LOCAL pDeleteFramebuffers = nullptr;
    PFNGLBINDFRAMEBUFFERPROC_LOCAL pBindFramebuffer = nullptr;
    PFNGLFRAMEBUFFERTEXTURE2DPROC_LOCAL pFramebufferTexture2D = nullptr;
    PFNGLCHECKFRAMEBUFFERSTATUSPROC_LOCAL pCheckFramebufferStatus = nullptr;

    bool gl2Ready = false;
    bool fboReady = false;
    bool hasAniso = false;
    float maxAniso = 1.0f;

    // Probed GPU capabilities
    std::string gpuVendor = "Unknown";
    std::string gpuRenderer = "Unknown GPU";
    std::string glVersion = "Unknown";
    std::string glslVersion = "Fixed";
    bool supS3tc = false;
    bool supRgtc = false;
    bool supBptc = false;
    bool fmtSupported[bcn::MODE_INTERACTIVE_COUNT] = {};

    // Cube Textures
    GLuint glTexIds[bcn::MODE_INTERACTIVE_COUNT] = {};
    size_t vramBytes[bcn::MODE_INTERACTIVE_COUNT] = {};

    // Temple Courtyard Resources
    bcn::CourtyardMeshBundle courtyardMesh;
    std::vector<bcn::SceneDrawBatch> courtyardDraws;
    bcn::CourtyardLights courtyardLights{};
    GLuint ctVbo = 0;
    GLuint ctIbo = 0;
    GLuint ctMainProg = 0;
    GLuint ctShadowProg = 0;
    GLuint ctShadowFbo = 0;
    GLuint ctShadowDepthTex = 0;
    GLuint ctDiff[bcn::MAT_COUNT][bcn::MODE_INTERACTIVE_COUNT]{};
    GLuint ctNorm[bcn::MAT_COUNT][bcn::MODE_INTERACTIVE_COUNT]{};
    size_t ctDiffVram[bcn::MODE_INTERACTIVE_COUNT]{};
    size_t ctNormVram[bcn::MODE_INTERACTIVE_COUNT]{};

    // Main program uniform locations
    GLint locMvp = -1, locModel = -1, locLightMvp = -1;
    GLint locTexDiff = -1, locTexNorm = -1, locTexShadow = -1;
    GLint locCamPosFog = -1, locSunDir = -1, locSunCol = -1;
    GLint locPt0Pos = -1, locPt0Col = -1, locPt1Pos = -1, locPt1Col = -1;
    GLint locFogCol = -1, locMatParam = -1, locTintEmissive = -1, locShadowEnabled = -1;
    GLint locShadowMvp = -1;

    // Launcher options
    AppViewState viewState = STATE_LAUNCHER;
    bcn::BenchScene selectedScene = bcn::SCENE_CUBE;
    bcn::TexPreset selectedPreset = bcn::PRESET_MASONRY;
    int selectedResIdx = 0; // 0=256, 1=512, 2=1024
    int presentInterval = 0; // 0=Immediate, 1=VSync
    bool dumpPng = false;
    uint32_t texSeed = bcn::kDefaultTexSeed;
    bcn::TexMode activeMode = bcn::MODE_BC7;

    // Scene & Telemetry Runtime
    float angle = 0.0f;
    float sceneTimeSec = 0.0f;
    float lastLoopElapsed = 0.0f;
    int drawCallsPerFrame = 1;
    int triangleCount = 12;
    double currentFps = 0.0;
    double lastFrameMs = 0.0;
    bool benchRunning = false;
    int benchStep = 0;
    double benchStepStart = 0.0;
    bcn::TelemetryTracker telemetry;
    double benchFps[bcn::MODE_INTERACTIVE_COUNT] = {};
    bcn::FormatTelemetrySummary benchResults[bcn::MODE_INTERACTIVE_COUNT]{};
    bool benchDone = false;
    std::string sceneChecksum;
    std::string diagError;
    std::vector<std::string> diagLines;
    std::string statusMsg = "Ready — OpenGL 3D benchmark stays idle until started.";

    bool showTechDetails = false;
    bool showAdvanced = false;

    // Clickable hitboxes
    UiRect btnLang[5]{};
    UiRect btnToggleTech{};
    UiRect btnToggleAdv{};
    UiRect btnScene[2]{};
    UiRect btnRes[3]{};
    UiRect btnVsync[2]{};
    UiRect btnDumpPng{};
    UiRect btnLaunchRun{};
    UiRect btnLaunchSave{};

    UiRect btnBack{};
    UiRect btnMode[5]{};
    UiRect btnRerun{};
    UiRect btnSave{};

    // Overview / Vulkan panels + async verification (milestone 2b)
    int linuxView = 0; // 0=Overview, 1=OpenGL, 2=Vulkan
    bcn::ApiCapabilities capsVk{};
    bcn::ApiCapabilities capsGl{};
    UiRect btnView[3]{};
    UiRect btnVerifyGl{};
    UiRect btnVerifyVk{};
    UiRect btnOverviewCopy{};
    bool verifyRunning = false;
    std::atomic<bool> verifyDoneFlag{false};
    std::thread verifyThread;
    bcn::GraphicsApi verifyApi = bcn::API_GL;
    bcn::VerifySummary verifySummary{};
    int verifyExitCode = 0;
    std::string verifyStatus = "Ready";
    bcn::VerifyProgressTracker verifyTracker;
    bcn::GraphicsApi benchApi = bcn::API_GL;
    Window vkWin = 0;
    bcn::VkBenchContext vkBench;
    UiRect btnBenchVk{};
    UiRect btnExitApp{};
};

static LinuxAppState gApp;

static void* ResolveGlProc(const char* name) {
    void* p = reinterpret_cast<void*>(glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(name)));
    if (!p) p = dlsym(RTLD_DEFAULT, name);
    return p;
}

static void LoadGlExtensions() {
    gApp.pCompressedTexImage2D = (PFNGLCOMPRESSEDTEXIMAGE2DPROC_LOCAL)ResolveGlProc("glCompressedTexImage2D");
    gApp.pSwapIntervalEXT = (PFNGLXSWAPINTERVALEXTPROC_LOCAL)ResolveGlProc("glXSwapIntervalEXT");
    gApp.pSwapIntervalMESA = (PFNGLXSWAPINTERVALMESAPROC_LOCAL)ResolveGlProc("glXSwapIntervalMESA");
    gApp.pSwapIntervalSGI = (PFNGLXSWAPINTERVALSGIPROC_LOCAL)ResolveGlProc("glXSwapIntervalSGI");

    gApp.pGenBuffers = (PFNGLGENBUFFERSPROC_LOCAL)ResolveGlProc("glGenBuffers");
    gApp.pDeleteBuffers = (PFNGLDELETEBUFFERSPROC_LOCAL)ResolveGlProc("glDeleteBuffers");
    gApp.pBindBuffer = (PFNGLBINDBUFFERPROC_LOCAL)ResolveGlProc("glBindBuffer");
    gApp.pBufferData = (PFNGLBUFFERDATAPROC_LOCAL)ResolveGlProc("glBufferData");
    gApp.pCreateShader = (PFNGLCREATESHADERPROC_LOCAL)ResolveGlProc("glCreateShader");
    gApp.pShaderSource = (PFNGLSHADERSOURCEPROC_LOCAL)ResolveGlProc("glShaderSource");
    gApp.pCompileShader = (PFNGLCOMPILESHADERPROC_LOCAL)ResolveGlProc("glCompileShader");
    gApp.pGetShaderiv = (PFNGLGETSHADERIVPROC_LOCAL)ResolveGlProc("glGetShaderiv");
    gApp.pGetShaderInfoLog = (PFNGLGETSHADERINFOLOGPROC_LOCAL)ResolveGlProc("glGetShaderInfoLog");
    gApp.pDeleteShader = (PFNGLDELETESHADERPROC_LOCAL)ResolveGlProc("glDeleteShader");
    gApp.pCreateProgram = (PFNGLCREATEPROGRAMPROC_LOCAL)ResolveGlProc("glCreateProgram");
    gApp.pAttachShader = (PFNGLATTACHSHADERPROC_LOCAL)ResolveGlProc("glAttachShader");
    gApp.pLinkProgram = (PFNGLLINKPROGRAMPROC_LOCAL)ResolveGlProc("glLinkProgram");
    gApp.pGetProgramiv = (PFNGLGETPROGRAMIVPROC_LOCAL)ResolveGlProc("glGetProgramiv");
    gApp.pGetProgramInfoLog = (PFNGLGETPROGRAMINFOLOGPROC_LOCAL)ResolveGlProc("glGetProgramInfoLog");
    gApp.pUseProgram = (PFNGLUSEPROGRAMPROC_LOCAL)ResolveGlProc("glUseProgram");
    gApp.pDeleteProgram = (PFNGLDELETEPROGRAMPROC_LOCAL)ResolveGlProc("glDeleteProgram");
    gApp.pBindAttribLocation = (PFNGLBINDATTRIBLOCATIONPROC_LOCAL)ResolveGlProc("glBindAttribLocation");
    gApp.pEnableVertexAttribArray = (PFNGLENABLEVERTEXATTRIBARRAYPROC_LOCAL)ResolveGlProc("glEnableVertexAttribArray");
    gApp.pDisableVertexAttribArray = (PFNGLDISABLEVERTEXATTRIBARRAYPROC_LOCAL)ResolveGlProc("glDisableVertexAttribArray");
    gApp.pVertexAttribPointer = (PFNGLVERTEXATTRIBPOINTERPROC_LOCAL)ResolveGlProc("glVertexAttribPointer");
    gApp.pGetUniformLocation = (PFNGLGETUNIFORMLOCATIONPROC_LOCAL)ResolveGlProc("glGetUniformLocation");
    gApp.pUniform1i = (PFNGLUNIFORM1IPROC_LOCAL)ResolveGlProc("glUniform1i");
    gApp.pUniform1f = (PFNGLUNIFORM1FPROC_LOCAL)ResolveGlProc("glUniform1f");
    gApp.pUniform3f = (PFNGLUNIFORM3FPROC_LOCAL)ResolveGlProc("glUniform3f");
    gApp.pUniform4f = (PFNGLUNIFORM4FPROC_LOCAL)ResolveGlProc("glUniform4f");
    gApp.pUniformMatrix4fv = (PFNGLUNIFORMMATRIX4FVPROC_LOCAL)ResolveGlProc("glUniformMatrix4fv");
    gApp.pActiveTexture = (PFNGLACTIVETEXTUREPROC_LOCAL)ResolveGlProc("glActiveTexture");

    gApp.pGenFramebuffers = (PFNGLGENFRAMEBUFFERSPROC_LOCAL)ResolveGlProc("glGenFramebuffers");
    if (!gApp.pGenFramebuffers) gApp.pGenFramebuffers = (PFNGLGENFRAMEBUFFERSPROC_LOCAL)ResolveGlProc("glGenFramebuffersEXT");
    gApp.pDeleteFramebuffers = (PFNGLDELETEFRAMEBUFFERSPROC_LOCAL)ResolveGlProc("glDeleteFramebuffers");
    if (!gApp.pDeleteFramebuffers) gApp.pDeleteFramebuffers = (PFNGLDELETEFRAMEBUFFERSPROC_LOCAL)ResolveGlProc("glDeleteFramebuffersEXT");
    gApp.pBindFramebuffer = (PFNGLBINDFRAMEBUFFERPROC_LOCAL)ResolveGlProc("glBindFramebuffer");
    if (!gApp.pBindFramebuffer) gApp.pBindFramebuffer = (PFNGLBINDFRAMEBUFFERPROC_LOCAL)ResolveGlProc("glBindFramebufferEXT");
    gApp.pFramebufferTexture2D = (PFNGLFRAMEBUFFERTEXTURE2DPROC_LOCAL)ResolveGlProc("glFramebufferTexture2D");
    if (!gApp.pFramebufferTexture2D) gApp.pFramebufferTexture2D = (PFNGLFRAMEBUFFERTEXTURE2DPROC_LOCAL)ResolveGlProc("glFramebufferTexture2DEXT");
    gApp.pCheckFramebufferStatus = (PFNGLCHECKFRAMEBUFFERSTATUSPROC_LOCAL)ResolveGlProc("glCheckFramebufferStatus");
    if (!gApp.pCheckFramebufferStatus) gApp.pCheckFramebufferStatus = (PFNGLCHECKFRAMEBUFFERSTATUSPROC_LOCAL)ResolveGlProc("glCheckFramebufferStatusEXT");

    gApp.gl2Ready = (gApp.pGenBuffers && gApp.pDeleteBuffers && gApp.pBindBuffer && gApp.pBufferData &&
                     gApp.pCreateShader && gApp.pShaderSource && gApp.pCompileShader && gApp.pGetShaderiv &&
                     gApp.pDeleteShader && gApp.pCreateProgram && gApp.pAttachShader && gApp.pLinkProgram &&
                     gApp.pGetProgramiv && gApp.pUseProgram && gApp.pDeleteProgram && gApp.pBindAttribLocation &&
                     gApp.pEnableVertexAttribArray && gApp.pDisableVertexAttribArray && gApp.pVertexAttribPointer &&
                     gApp.pGetUniformLocation && gApp.pUniform1i && gApp.pUniform1f && gApp.pUniform4f &&
                     gApp.pUniformMatrix4fv && gApp.pActiveTexture);
    gApp.fboReady = (gApp.pGenFramebuffers && gApp.pDeleteFramebuffers && gApp.pBindFramebuffer &&
                     gApp.pFramebufferTexture2D && gApp.pCheckFramebufferStatus);
}

static void ApplySwapInterval(int interval) {
    if (gApp.pSwapIntervalEXT) {
        gApp.pSwapIntervalEXT(gApp.dpy, gApp.glWin, interval);
    } else if (gApp.pSwapIntervalMESA) {
        gApp.pSwapIntervalMESA((unsigned int)interval);
    } else if (gApp.pSwapIntervalSGI) {
        gApp.pSwapIntervalSGI(interval);
    }
}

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
    int tx = r.x + std::max(6, (r.w - (int)label.size() * 6) / 2);
    int ty = r.y + r.h / 2 + 4;
    DrawLabel(tx, ty, label, fg);
}

static bool BenchHasMode(bcn::TexMode m) {
    if (m < 0 || m >= bcn::MODE_INTERACTIVE_COUNT) return false;
    if (gApp.benchApi == bcn::API_VK) return gApp.vkBench.HasMode(m);
    if (gApp.selectedScene == bcn::SCENE_CUBE) return gApp.glTexIds[m] != 0;
    if (m == bcn::MODE_BC5) return gApp.ctNorm[0][bcn::MODE_BC5] != 0 && gApp.ctDiff[0][bcn::MODE_RAW] != 0;
    return gApp.ctDiff[0][m] != 0;
}

static size_t ModeDiffVramBytes(bcn::TexMode m) {
    if (m < 0 || m >= bcn::MODE_INTERACTIVE_COUNT) return 0;
    if (gApp.benchApi == bcn::API_VK) return gApp.vkBench.ModeDiffVramBytes(m);
    if (gApp.selectedScene == bcn::SCENE_CUBE) return (m == bcn::MODE_BC5) ? 0 : gApp.vramBytes[m];
    return gApp.ctDiffVram[m];
}

static size_t ModeNormVramBytes(bcn::TexMode m) {
    if (m < 0 || m >= bcn::MODE_INTERACTIVE_COUNT) return 0;
    if (gApp.benchApi == bcn::API_VK) return gApp.vkBench.ModeNormVramBytes(m);
    if (gApp.selectedScene == bcn::SCENE_CUBE) return (m == bcn::MODE_BC5) ? gApp.vramBytes[m] : 0;
    return gApp.ctNormVram[m];
}

static size_t ModeTotalVramBytes(bcn::TexMode m) {
    return ModeDiffVramBytes(m) + ModeNormVramBytes(m);
}

static std::string ActiveShaderModelStr() {
    if (gApp.benchApi == bcn::API_VK) return gApp.vkBench.ActiveShaderModel();
    if (gApp.selectedScene == bcn::SCENE_COURTYARD && gApp.ctMainProg != 0) {
        return std::string("GLSL ") + gApp.glslVersion + " (OpenGL " + gApp.glVersion + ")";
    }
    return std::string("Fixed Pipeline (OpenGL ") + gApp.glVersion + ")";
}

static void FillFormatTelemetryMeta(bcn::FormatTelemetrySummary* out, int modeIdx) {
    if (!out || modeIdx < 0 || modeIdx >= bcn::MODE_INTERACTIVE_COUNT) return;
    bcn::TexMode m = (bcn::TexMode)modeIdx;
    out->diffuseVramBytes = ModeDiffVramBytes(m);
    out->normalVramBytes = ModeNormVramBytes(m);
    out->totalVramBytes = ModeTotalVramBytes(m);
    if (gApp.selectedScene == bcn::SCENE_CUBE) {
        if (m == bcn::MODE_BC5) {
            out->diffuseFmtLabel = "None";
            out->normalFmtLabel = "RGTC2 (BC5)";
        } else {
            out->diffuseFmtLabel = bcn::kModeNames[m];
            out->normalFmtLabel = "None";
        }
    } else {
        if (m == bcn::MODE_BC5) {
            out->diffuseFmtLabel = "RGBA8 (kept)";
            out->normalFmtLabel = "RGTC2 (BC5)";
        } else {
            out->diffuseFmtLabel = bcn::kModeNames[m];
            out->normalFmtLabel = "RGBA8";
        }
    }
}

static GLuint CompileShader(GLenum type, const char* src, std::string* errOut) {
    GLuint sh = gApp.pCreateShader(type);
    if (!sh) return 0;
    gApp.pShaderSource(sh, 1, &src, nullptr);
    gApp.pCompileShader(sh);
    GLint ok = 0;
    gApp.pGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        GLsizei len = 0;
        if (gApp.pGetShaderInfoLog) gApp.pGetShaderInfoLog(sh, sizeof(log) - 1, &len, log);
        if (errOut) *errOut = log;
        gApp.pDeleteShader(sh);
        return 0;
    }
    return sh;
}

static GLuint LinkCourtyardProgram(const char* vsSrc, const char* fsSrc, bool bindFullAttribs, std::string* errOut) {
    std::string e;
    GLuint vs = CompileShader(GL_VERTEX_SHADER, vsSrc, &e);
    if (!vs) { if (errOut) *errOut = std::string("VS: ") + e; return 0; }
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fsSrc, &e);
    if (!fs) { gApp.pDeleteShader(vs); if (errOut) *errOut = std::string("FS: ") + e; return 0; }

    GLuint prog = gApp.pCreateProgram();
    gApp.pAttachShader(prog, vs);
    gApp.pAttachShader(prog, fs);
    gApp.pBindAttribLocation(prog, 0, "aPos");
    if (bindFullAttribs) {
        gApp.pBindAttribLocation(prog, 1, "aNorm");
        gApp.pBindAttribLocation(prog, 2, "aTang");
        gApp.pBindAttribLocation(prog, 3, "aUv");
    }
    gApp.pLinkProgram(prog);
    gApp.pDeleteShader(vs);
    gApp.pDeleteShader(fs);

    GLint ok = 0;
    gApp.pGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        GLsizei len = 0;
        if (gApp.pGetProgramInfoLog) gApp.pGetProgramInfoLog(prog, sizeof(log) - 1, &len, log);
        if (errOut) *errOut = std::string("Link: ") + log;
        gApp.pDeleteProgram(prog);
        return 0;
    }
    return prog;
}

static void ReleaseBenchmarkResources() {
    if (gApp.glCtx && gApp.glWin) {
        glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);
        for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
            if (gApp.glTexIds[i] != 0) {
                glDeleteTextures(1, &gApp.glTexIds[i]);
                gApp.glTexIds[i] = 0;
            }
            gApp.vramBytes[i] = 0;
            gApp.ctDiffVram[i] = 0;
            gApp.ctNormVram[i] = 0;
            for (int m = 0; m < bcn::MAT_COUNT; m++) {
                if (gApp.ctDiff[m][i] != 0) { glDeleteTextures(1, &gApp.ctDiff[m][i]); gApp.ctDiff[m][i] = 0; }
                if (gApp.ctNorm[m][i] != 0) { glDeleteTextures(1, &gApp.ctNorm[m][i]); gApp.ctNorm[m][i] = 0; }
            }
        }
        if (gApp.ctVbo && gApp.pDeleteBuffers) { gApp.pDeleteBuffers(1, &gApp.ctVbo); gApp.ctVbo = 0; }
        if (gApp.ctIbo && gApp.pDeleteBuffers) { gApp.pDeleteBuffers(1, &gApp.ctIbo); gApp.ctIbo = 0; }
        if (gApp.ctMainProg && gApp.pDeleteProgram) { gApp.pDeleteProgram(gApp.ctMainProg); gApp.ctMainProg = 0; }
        if (gApp.ctShadowProg && gApp.pDeleteProgram) { gApp.pDeleteProgram(gApp.ctShadowProg); gApp.ctShadowProg = 0; }
        if (gApp.ctShadowFbo && gApp.pDeleteFramebuffers) { gApp.pDeleteFramebuffers(1, &gApp.ctShadowFbo); gApp.ctShadowFbo = 0; }
        if (gApp.ctShadowDepthTex) { glDeleteTextures(1, &gApp.ctShadowDepthTex); gApp.ctShadowDepthTex = 0; }
    }
}

static GLuint UploadGlTextureRgba8(const std::vector<uint8_t>& rgba, int sz, bool useAniso) {
    GLuint tid = 0;
    glGenTextures(1, &tid);
    glBindTexture(GL_TEXTURE_2D, tid);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (useAniso && gApp.hasAniso) {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(8.0f, gApp.maxAniso));
    }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sz, sz, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    return tid;
}

static GLuint UploadGlTextureComp(bcn::TexMode m, GLenum glFmt, const std::vector<uint8_t>& src,
                                  int sz, bool useAniso, size_t* outBytes) {
    if (!gApp.fmtSupported[m] || !gApp.pCompressedTexImage2D) return 0;
    std::vector<uint8_t> enc = bcn::EncodeImageBCn(m, src, sz, sz);
    GLuint tid = 0;
    glGenTextures(1, &tid);
    glBindTexture(GL_TEXTURE_2D, tid);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (useAniso && gApp.hasAniso) {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(8.0f, gApp.maxAniso));
    }
    gApp.pCompressedTexImage2D(GL_TEXTURE_2D, 0, glFmt, sz, sz, 0, (GLsizei)enc.size(), enc.data());
    if (outBytes) *outBytes = enc.size();
    return tid;
}

static bool BuildBenchmarkResources() {
    ReleaseBenchmarkResources();
    glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);
    gApp.diagError.clear();
    gApp.diagLines.clear();

    int sz = bcn::kResolutions[gApp.selectedResIdx];

    if (gApp.selectedScene == bcn::SCENE_CUBE) {
        std::vector<uint8_t> albedo, normal;
        bcn::BuildProceduralGameTextures(gApp.selectedPreset, sz, albedo, normal);

        gApp.glTexIds[bcn::MODE_RAW] = UploadGlTextureRgba8(albedo, sz, false);
        gApp.vramBytes[bcn::MODE_RAW] = albedo.size();
        gApp.glTexIds[bcn::MODE_BC1] = UploadGlTextureComp(bcn::MODE_BC1, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, albedo, sz, false, &gApp.vramBytes[bcn::MODE_BC1]);
        gApp.glTexIds[bcn::MODE_BC3] = UploadGlTextureComp(bcn::MODE_BC3, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, albedo, sz, false, &gApp.vramBytes[bcn::MODE_BC3]);
        gApp.glTexIds[bcn::MODE_BC5] = UploadGlTextureComp(bcn::MODE_BC5, GL_COMPRESSED_RG_RGTC2, normal, sz, false, &gApp.vramBytes[bcn::MODE_BC5]);
        gApp.glTexIds[bcn::MODE_BC7] = UploadGlTextureComp(bcn::MODE_BC7, GL_COMPRESSED_RGBA_BPTC_UNORM, albedo, sz, false, &gApp.vramBytes[bcn::MODE_BC7]);

        gApp.drawCallsPerFrame = 1;
        gApp.triangleCount = 12;
        return gApp.glTexIds[bcn::MODE_RAW] != 0;
    }

    // Temple Courtyard Scene Setup
    if (!gApp.gl2Ready) {
        gApp.diagError = "OpenGL 2.0 shader/VBO extensions missing for Temple Courtyard";
        gApp.diagLines.push_back(gApp.diagError);
        return false;
    }

    std::string errStr;
    gApp.ctMainProg = LinkCourtyardProgram(kGlCourtyardVS, kGlCourtyardFS, true, &errStr);
    if (!gApp.ctMainProg) {
        gApp.diagError = std::string("Courtyard shader compile/link failed: ") + errStr;
        gApp.diagLines.push_back(gApp.diagError);
        return false;
    }

    gApp.locMvp = gApp.pGetUniformLocation(gApp.ctMainProg, "uMvp");
    gApp.locModel = gApp.pGetUniformLocation(gApp.ctMainProg, "uModel");
    gApp.locLightMvp = gApp.pGetUniformLocation(gApp.ctMainProg, "uLightMvp");
    gApp.locTexDiff = gApp.pGetUniformLocation(gApp.ctMainProg, "uTexDiff");
    gApp.locTexNorm = gApp.pGetUniformLocation(gApp.ctMainProg, "uTexNorm");
    gApp.locTexShadow = gApp.pGetUniformLocation(gApp.ctMainProg, "uTexShadow");
    gApp.locCamPosFog = gApp.pGetUniformLocation(gApp.ctMainProg, "uCamPosFog");
    gApp.locSunDir = gApp.pGetUniformLocation(gApp.ctMainProg, "uSunDir");
    gApp.locSunCol = gApp.pGetUniformLocation(gApp.ctMainProg, "uSunCol");
    gApp.locPt0Pos = gApp.pGetUniformLocation(gApp.ctMainProg, "uPt0Pos");
    gApp.locPt0Col = gApp.pGetUniformLocation(gApp.ctMainProg, "uPt0Col");
    gApp.locPt1Pos = gApp.pGetUniformLocation(gApp.ctMainProg, "uPt1Pos");
    gApp.locPt1Col = gApp.pGetUniformLocation(gApp.ctMainProg, "uPt1Col");
    gApp.locFogCol = gApp.pGetUniformLocation(gApp.ctMainProg, "uFogCol");
    gApp.locMatParam = gApp.pGetUniformLocation(gApp.ctMainProg, "uMatParam");
    gApp.locTintEmissive = gApp.pGetUniformLocation(gApp.ctMainProg, "uTintEmissive");
    gApp.locShadowEnabled = gApp.pGetUniformLocation(gApp.ctMainProg, "uShadowEnabled");

    // Optional shadow FBO (graceful fallback if unavailable)
    if (gApp.fboReady) {
        std::string shErr;
        gApp.ctShadowProg = LinkCourtyardProgram(kGlShadowVS, kGlShadowFS, false, &shErr);
        if (gApp.ctShadowProg) {
            gApp.locShadowMvp = gApp.pGetUniformLocation(gApp.ctShadowProg, "uLightWorldMvp");
            glGenTextures(1, &gApp.ctShadowDepthTex);
            glBindTexture(GL_TEXTURE_2D, gApp.ctShadowDepthTex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kGlShadowSize, kGlShadowSize, 0,
                         GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);

            gApp.pGenFramebuffers(1, &gApp.ctShadowFbo);
            gApp.pBindFramebuffer(GL_FRAMEBUFFER, gApp.ctShadowFbo);
            glDrawBuffer(GL_NONE);
            glReadBuffer(GL_NONE);
            gApp.pFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, gApp.ctShadowDepthTex, 0);
            GLenum status = gApp.pCheckFramebufferStatus(GL_FRAMEBUFFER);
            gApp.pBindFramebuffer(GL_FRAMEBUFFER, 0);
            if (status != GL_FRAMEBUFFER_COMPLETE) {
                gApp.diagLines.push_back("Shadow FBO incomplete; running Courtyard without shadow pass.");
                gApp.pDeleteFramebuffers(1, &gApp.ctShadowFbo);
                gApp.ctShadowFbo = 0;
                glDeleteTextures(1, &gApp.ctShadowDepthTex);
                gApp.ctShadowDepthTex = 0;
                gApp.pDeleteProgram(gApp.ctShadowProg);
                gApp.ctShadowProg = 0;
            }
        }
    }

    // Geometry buffers
    gApp.courtyardMesh = bcn::BuildCourtyardStaticGeometry(gApp.texSeed);
    bcn::BuildCourtyardDrawList(gApp.courtyardMesh, 0.0f, gApp.courtyardDraws, gApp.courtyardLights);
    gApp.drawCallsPerFrame = (int)gApp.courtyardDraws.size();
    int tris = 0;
    for (const auto& d : gApp.courtyardDraws) tris += (int)(d.indexCount / 3);
    gApp.triangleCount = tris;

    gApp.pGenBuffers(1, &gApp.ctVbo);
    gApp.pBindBuffer(GL_ARRAY_BUFFER, gApp.ctVbo);
    gApp.pBufferData(GL_ARRAY_BUFFER,
                     (ptrdiff_t)(gApp.courtyardMesh.vertices.size() * sizeof(bcn::SceneVertex)),
                     gApp.courtyardMesh.vertices.data(), GL_STATIC_DRAW);
    gApp.pBindBuffer(GL_ARRAY_BUFFER, 0);

    gApp.pGenBuffers(1, &gApp.ctIbo);
    gApp.pBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gApp.ctIbo);
    gApp.pBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     (ptrdiff_t)(gApp.courtyardMesh.indices.size() * sizeof(uint16_t)),
                     gApp.courtyardMesh.indices.data(), GL_STATIC_DRAW);
    gApp.pBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    // 4 seeded materials x 5 modes; BC5 keeps RGBA8 diffuse + RGTC2 normal
    for (int mat = 0; mat < bcn::MAT_COUNT; mat++) {
        std::vector<uint8_t> albedo, normal;
        bcn::BuildCourtyardMaterialTextures((bcn::CourtyardMaterialId)mat, sz, gApp.texSeed, albedo, normal);

        gApp.ctDiff[mat][bcn::MODE_RAW] = UploadGlTextureRgba8(albedo, sz, true);
        gApp.ctNorm[mat][bcn::MODE_RAW] = UploadGlTextureRgba8(normal, sz, true);
        if (gApp.ctDiff[mat][bcn::MODE_RAW]) gApp.ctDiffVram[bcn::MODE_RAW] += albedo.size();
        if (gApp.ctNorm[mat][bcn::MODE_RAW]) gApp.ctNormVram[bcn::MODE_RAW] += normal.size();

        size_t bytes = 0;
        gApp.ctDiff[mat][bcn::MODE_BC1] = UploadGlTextureComp(bcn::MODE_BC1, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, albedo, sz, true, &bytes);
        if (gApp.ctDiff[mat][bcn::MODE_BC1]) gApp.ctDiffVram[bcn::MODE_BC1] += bytes;

        bytes = 0;
        gApp.ctDiff[mat][bcn::MODE_BC3] = UploadGlTextureComp(bcn::MODE_BC3, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, albedo, sz, true, &bytes);
        if (gApp.ctDiff[mat][bcn::MODE_BC3]) gApp.ctDiffVram[bcn::MODE_BC3] += bytes;

        bytes = 0;
        gApp.ctNorm[mat][bcn::MODE_BC5] = UploadGlTextureComp(bcn::MODE_BC5, GL_COMPRESSED_RG_RGTC2, normal, sz, true, &bytes);
        if (gApp.ctNorm[mat][bcn::MODE_BC5]) gApp.ctNormVram[bcn::MODE_BC5] += bytes;

        bytes = 0;
        gApp.ctDiff[mat][bcn::MODE_BC7] = UploadGlTextureComp(bcn::MODE_BC7, GL_COMPRESSED_RGBA_BPTC_UNORM, albedo, sz, true, &bytes);
        if (gApp.ctDiff[mat][bcn::MODE_BC7]) gApp.ctDiffVram[bcn::MODE_BC7] += bytes;
    }

    if (gApp.ctDiffVram[bcn::MODE_BC1] > 0) gApp.ctNormVram[bcn::MODE_BC1] = gApp.ctNormVram[bcn::MODE_RAW];
    if (gApp.ctDiffVram[bcn::MODE_BC3] > 0) gApp.ctNormVram[bcn::MODE_BC3] = gApp.ctNormVram[bcn::MODE_RAW];
    if (gApp.ctNormVram[bcn::MODE_BC5] > 0) gApp.ctDiffVram[bcn::MODE_BC5] = gApp.ctDiffVram[bcn::MODE_RAW];
    if (gApp.ctDiffVram[bcn::MODE_BC7] > 0) gApp.ctNormVram[bcn::MODE_BC7] = gApp.ctNormVram[bcn::MODE_RAW];

    return gApp.ctDiff[0][bcn::MODE_RAW] != 0;
}

static void SaveReport() {
    bcn::ReportInfo rep;
    rep.platformLabel = "Linux x64 OpenGL / GLX";
    rep.gpuName = gApp.gpuRenderer + " (" + gApp.gpuVendor + ")";
    rep.driverDetail = "OpenGL " + gApp.glVersion;
    rep.driverVersion = gApp.glVersion;
    rep.sceneName = bcn::SceneDisplayName(gApp.selectedScene);
    rep.shaderModel = ActiveShaderModelStr();
    rep.presentInterval = gApp.presentInterval;
    rep.textureSeed = gApp.texSeed;
    rep.sceneChecksum = gApp.sceneChecksum;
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
    rep.liveOnePercentLowFps = gApp.telemetry.cachedHud.valid ? gApp.telemetry.cachedHud.onePercentLowFps : 0.0;
    rep.benchDone = gApp.benchDone;
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
        rep.benchFps[i] = gApp.benchFps[i];
        rep.benchTelemetry[i] = gApp.benchResults[i];
    }
    rep.diagError = gApp.diagError;
    rep.diagLines = gApp.diagLines;

    if (bcn::WriteBenchmarkReport(kLinuxReportFile, rep)) {
        gApp.statusMsg = std::string("Saved report to ") + kLinuxReportFile;
    } else {
        gApp.statusMsg = std::string("Failed to write ") + kLinuxReportFile;
    }
}

static void DrawLauncherUI();

static std::string LinuxBcBadgesLine(const bcn::ApiCapabilities& c) {
    const char* labels[7] = { "BC1", "BC2", "BC3", "BC4", "BC5", "BC6H", "BC7" };
    std::string s;
    for (int i = 0; i < bcn::DIAG_COUNT; i++) {
        if (i) s += "  ";
        s += labels[i];
        s += c.fmtSupported[i] ? " OK" : " --";
    }
    return s;
}

static std::vector<std::string> BuildLinuxVkInfoLines(const bcn::ApiCapabilities& c) {
    std::vector<std::string> lines;
    if (!c.probed) { lines.push_back("Probing..."); return lines; }
    if (!c.available) { lines.push_back(c.unavailableReason); return lines; }
    char ids[64];
    std::snprintf(ids, sizeof(ids), "0x%04X:0x%04X", c.vendorId, c.deviceId);
    lines.push_back(c.gpuName);
    lines.push_back("Vulkan: " + c.vkApiVersion);
    lines.push_back("Driver: " + c.vkDriverName + " " + (c.vkDriverInfo.empty() ? c.driverVersion : c.vkDriverInfo));
    lines.push_back(std::string("Device: ") + ids);
    if (c.vramMB) {
        char vb[64];
        std::snprintf(vb, sizeof(vb), "VRAM: %llu MB", c.vramMB);
        lines.push_back(vb);
    }
    auto yn = [&](const char* n, bool b) { lines.push_back(std::string(n) + ": " + (b ? "YES" : "NO")); };
    yn("CustomBorder", c.vkCustomBorderColor);
    yn("MirrorClamp", c.vkSamplerMirrorClamp);
    yn("DrawParams", c.vkDrawParams);
    yn("GeomShader", c.vkGeomShader);
    yn("TessShader", c.vkTessShader);
    yn("Anisotropy", c.vkSamplerAniso);
    yn("PipelineStats", c.vkPipelineStats);
    yn("TexCompBC", c.vkTexCompBC);
    lines.push_back(LinuxBcBadgesLine(c));
    return lines;
}

static std::vector<std::string> BuildLinuxGlInfoLines(const bcn::ApiCapabilities& c) {
    std::vector<std::string> lines;
    if (!c.probed) { lines.push_back("Not probed yet"); return lines; }
    if (!c.available) { lines.push_back(c.unavailableReason); return lines; }
    char aniso[64];
    std::snprintf(aniso, sizeof(aniso), "%.1f", (double)c.glMaxAniso);
    lines.push_back(c.glRenderer);
    lines.push_back("Vendor: " + c.glVendor);
    lines.push_back("OpenGL: " + c.glVersion);
    lines.push_back("GLSL: " + c.glSlVersion);
    lines.push_back(std::string("MaxAniso: ") + aniso);
    auto yn = [&](const char* n, bool b) { lines.push_back(std::string(n) + ": " + (b ? "YES" : "NO")); };
    yn("S3TC", c.glS3tc);
    yn("RGTC", c.glRgtc);
    yn("BPTC", c.glBptc);
    yn("BaseVertex", c.glBaseVertex);
    yn("BaseInstance", c.glBaseInstance);
    yn("Tessellation", c.glTessShader);
    yn("GeometryShader", c.glGeomShader);
    yn("PrimitiveRestart", c.glPrimRestart);
    lines.push_back(LinuxBcBadgesLine(c));
    return lines;
}

static void EnsureLinuxProbed(bcn::GraphicsApi api) {
    if (api == bcn::API_VK) {
        if (!gApp.capsVk.probed) bcn::ProbeCapabilitiesVk(&gApp.capsVk);
    } else if (api == bcn::API_GL) {
        if (!gApp.capsGl.probed) {
            bcn::ProbeCapabilitiesGl(&gApp.capsGl);
            if (gApp.dpy && gApp.glCtx) glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);
        }
    }
}

static void DrawLinuxInfoCard(int x, int y, int w, int h, const std::string& title,
                              const std::vector<std::string>& lines) {
    DrawBox(x, y, w, h, 0x0D1119, 0x222938);
    DrawLabel(x + 16, y + 24, title, 0xF1F5F9);
    int ly = y + 52;
    for (const auto& ln : lines) {
        DrawLabel(x + 16, ly, ln, 0xCBD5E1);
        ly += 18;
    }
}

static void DrawLinuxOverviewCards(int tblX, int tblY, int tblW, int cw, int ch) {
    (void)cw;
    int cardW = (tblW - 16) / 2;
    int cardH = std::max(180, ch - tblY - 76);
    DrawLinuxInfoCard(tblX, tblY, cardW, cardH, bcn::Tr(bcn::STR_OVERVIEW_VK_CARD),
                      BuildLinuxVkInfoLines(gApp.capsVk));
    DrawLinuxInfoCard(tblX + cardW + 16, tblY, cardW, cardH, bcn::Tr(bcn::STR_OVERVIEW_GL_CARD),
                      BuildLinuxGlInfoLines(gApp.capsGl));
    gApp.btnOverviewCopy = { tblX, ch - 64, 230, 28 };
    DrawButton(gApp.btnOverviewCopy, bcn::Tr(bcn::STR_OVERVIEW_COPY_INFO), 0);
}

static void DrawLinuxVkPanel(int tblX, int tblY, int tblW, int cw, int ch) {
    (void)cw;
    DrawLabel(tblX, tblY + 14, bcn::Tr(bcn::STR_TAB_VK), 0xF1F5F9);
    gApp.btnVerifyVk = { tblX, tblY + 24, 190, 28 };
    DrawButton(gApp.btnVerifyVk, gApp.verifyRunning ? "Running..." : "Run Verification", 0);
    int boxY = tblY + 64;
    int boxH = std::max(140, ch - boxY - 92);
    DrawBox(tblX, boxY, tblW, boxH, 0x0D1119, 0x222938);
    auto lines = BuildLinuxVkInfoLines(gApp.capsVk);
    int ly = boxY + 28;
    for (const auto& ln : lines) {
        DrawLabel(tblX + 16, ly, ln, 0xCBD5E1);
        ly += 18;
    }
    gApp.btnBenchVk = { tblX, boxY + boxH + 16, 190, 28 };
    DrawButton(gApp.btnBenchVk, "Run 3D Benchmark", 0);
    DrawLabel(tblX, boxY + boxH + 44, gApp.verifyStatus.substr(0, 110), 0x38BDF8);
}

static void CopyLinuxOverviewToFile() {
    EnsureLinuxProbed(bcn::API_VK);
    EnsureLinuxProbed(bcn::API_GL);
    std::string text = "Vulkan Info\n";
    for (const auto& l : BuildLinuxVkInfoLines(gApp.capsVk)) text += l + "\n";
    text += "\nOpenGL Info\n";
    for (const auto& l : BuildLinuxGlInfoLines(gApp.capsGl)) text += l + "\n";
    FILE* f = std::fopen("BCnBench_Overview_Info.txt", "wb");
    bool ok = false;
    if (f) {
        ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
        std::fclose(f);
    }
    gApp.statusMsg = ok ? "Overview info written to BCnBench_Overview_Info.txt" : "Overview info write failed";
}

static void StartLinuxVerify(bcn::GraphicsApi api) {
    if (gApp.verifyRunning) return;
    EnsureLinuxProbed(api);
    bcn::Options opt;
    opt.verify = true;
    opt.full = true;
    opt.api = api;
    opt.dump_png = gApp.dumpPng;
    opt.dump_png_explicit = gApp.dumpPng ? 1 : 0;
    gApp.verifyRunning = true;
    gApp.verifyApi = api;
    gApp.verifyDoneFlag.store(false);
    gApp.verifyStatus = "Running verification...";
    gApp.statusMsg = gApp.verifyStatus;
    const char* outPath = bcn::VariantResultFilename(api);
    bcn::ApiCapabilities* capsPtr = (api == bcn::API_GL) ? &gApp.capsGl : &gApp.capsVk;
    gApp.verifyThread = std::thread([api, opt, outPath, capsPtr]() mutable {
        bcn::VerifySummary summary{};
        int ec = 0;
        if (api == bcn::API_GL)
            ec = bcn::RunVerificationGl(opt, outPath, &summary, &gApp.verifyTracker, capsPtr);
        else
            ec = bcn::RunVerificationVk(opt, outPath, &summary, &gApp.verifyTracker, capsPtr);
        gApp.verifySummary = summary;
        gApp.verifyExitCode = ec;
        gApp.verifyDoneFlag.store(true);
    });
    DrawLauncherUI();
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
    for (auto& chrc : tagLower) chrc = (char)std::tolower((unsigned char)chrc);
    char hdr[512];
    std::snprintf(hdr, sizeof(hdr),
        "%s 1.0.0 api=%s arch=%s adapter=Unknown %s Adapter mode=%s rt=%s%s%s%s%s%s",
        bcn::VariantAppTitle(), tagLower.c_str(), bcn::VariantArchTag(), bcn::ApiDisplayName(api),
        opt.quick ? "quick" : "full", bcn::RtPrefName(opt.rt_pref),
        opt.legacy ? " legacy=1" : "",
        opt.force_bc ? " force_bc=1" : "",
        opt.dump_png ? " dump_png=1" : "",
        opt.heavy ? " heavy=1" : "",
        opt.sim.empty() ? "" : (std::string(" sim=") + opt.sim).c_str());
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
    if (api == bcn::API_DX9) {
        bcn::AppendDx9DeviceUnavailableRows(opt, recordRow);
    } else if (api == bcn::API_DX11) {
        bcn::AppendDx11DeviceUnavailableRows(opt, recordRow);
    } else {
        bcn::Dx12ProbeReport probe{};
        bcn::AppendDeviceUnavailableSimRows(opt, probe, recordRow);
    }
    emit(bcn::FormatEngageResultComment(tagLower.c_str(), bcn::DxvkEngageInfo{}));
    emit("# error=device_unavailable");
    int effReqSkip = std::max(1, requiredSkippedCount);
    emit(bcn::FormatSummary(passCount, failCount, skippedCount, limitedCount, 0, effReqSkip));
    writer.Close();
    int ec = bcn::ExitCode(failCount, effReqSkip);
    if (summaryOut) {
        *summaryOut = bcn::VerifySummary{
            passCount, failCount, skippedCount, effReqSkip,
            limitedCount, 0, ec, {}, notRunCount, infoSkippedCount
        };
    }
    return ec;
}

static int RunLinuxHeadlessApi(const bcn::Options& opt) {
    bcn::VerifySummary summary{};
    const char* outPath = bcn::VariantResultFilename(opt.api);
    bcn::VerifyProgressTracker tracker;
    int estTotal = 0;
    int estFmt[bcn::DIAG_COUNT]{};
    bcn::EstimateVerificationTotals(opt, opt.api, &estTotal, estFmt);
    tracker.BeginApiStep((int)opt.api, bcn::ApiTag(opt.api), estTotal, estFmt, 1, 1);
    int ec = 2;
    if (opt.api == bcn::API_GL) {
        ec = bcn::RunVerificationGl(opt, outPath, &summary, &tracker, nullptr);
    } else if (opt.api == bcn::API_VK) {
        ec = bcn::RunVerificationVk(opt, outPath, &summary, &tracker, nullptr);
    } else {
        ec = EmitLinuxDxUnavailable(opt, opt.api, &summary);
    }
    tracker.Finish();
    std::printf("%s verification: %d PASS | %d FAIL | %d SKIP -> %s (exit=%d)\n",
                bcn::ApiDisplayName(opt.api), summary.pass, summary.fail, summary.skipped, outPath, ec);
    return ec;
}

static int RunLinuxAllApis(const bcn::Options& opt, const char* argv0) {
    const bcn::GraphicsApi apis[2] = { bcn::API_GL, bcn::API_VK };
    const char* tags[2] = { "GL", "VK" };
    const char* archTag = bcn::VariantArchTag();
    const char* reportName = bcn::UnifiedReportFilename(archTag);
    std::vector<bcn::ParsedApiResult> entries;
    std::vector<bcn::ZipBundleEntry> collected;
    int totalFail = 0;
    bool anyDied = false;
    for (int i = 0; i < 2; i++) {
        bcn::GraphicsApi api = apis[i];
        const char* outFile = bcn::VariantResultFilename(api);
        const char* capsFile = bcn::VariantCapsFilename(api);
        std::remove(outFile);
        std::remove(capsFile);
        std::vector<std::string> argStrs;
        argStrs.reserve(10);
        argStrs.push_back(argv0 ? argv0 : "BCnBench_linux_x64");
        argStrs.push_back("--verify");
        argStrs.push_back(std::string("--api=") + tags[i]);
        if (opt.quick) argStrs.push_back("--quick");
        if (opt.heavy) argStrs.push_back("--heavy");
        if (opt.dx12_heavy) argStrs.push_back("--dx12-heavy");
        if (opt.force_bc) argStrs.push_back("--force-bc");
        argStrs.push_back(opt.dump_png ? "--dump-png" : "--no-dump-png");
        if (!opt.sim.empty()) argStrs.push_back("--sim=" + opt.sim);
        if (!opt.formats.empty()) argStrs.push_back("--formats=" + opt.formats);
        std::vector<char*> argvv;
        argvv.reserve(argStrs.size() + 1);
        for (auto& a : argStrs) argvv.push_back(a.data());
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
            if (waitpid(pid, &status, 0) == pid && WIFEXITED(status))
                childExit = WEXITSTATUS(status);
            else
                died = true;
        }
        bcn::ParsedApiResult pr = bcn::LoadAndParseApiResultFile(
            tags[i], outFile, spawnedOk && !died, childExit);
        if (died) pr.processDied = true;
        entries.push_back(pr);
        if (died) anyDied = true;
        totalFail += pr.fail;
        bcn::ZipBundleEntry ze;
        if (bcn::ReadFileToZipEntry(outFile, bcn::MakeApiResultArchivePath(outFile), &ze))
            collected.push_back(std::move(ze));
        if (bcn::ReadFileToZipEntry(capsFile, bcn::MakeApiCapsArchivePath(capsFile), &ze))
            collected.push_back(std::move(ze));
    }
    bcn::WriteUnifiedSuiteReportFile(reportName, entries, archTag, opt.heavy || opt.dx12_heavy);
    {
        std::vector<std::string> archPaths;
        archPaths.push_back(reportName);
        for (auto& e : collected) archPaths.push_back(e.archivePath);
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
        if (bcn::ReadFileToZipEntry(reportName, reportName, &rze))
            collected.push_back(std::move(rze));
    }
    bool zipOk = bcn::WriteZipArchiveAtomic(bcn::UnifiedBundleFilename(archTag), collected);
    int totalPass = 0, totalSkip = 0;
    for (auto& e : entries) {
        totalPass += e.pass;
        totalSkip += e.skipped;
    }
    std::printf("Linux suite: %d PASS | %d FAIL | %d SKIP -> %s (%s)\n",
                totalPass, totalFail, totalSkip, reportName,
                zipOk ? bcn::UnifiedBundleFilename(archTag) : "zip unavailable");
    return (anyDied || totalFail > 0) ? 1 : 0;
}

static void DrawLauncherUI() {
    int cw = std::max(720, gApp.winW);
    int ch = std::max(540, gApp.winH);
    bcn::UiLanguage lang = bcn::GetCurrentLanguage();

    // Two-column Concept B Split Diagnostic Console
    FillRectRgb(0, 0, kSidebarW, ch, 0x111621);
    FillRectRgb(kSidebarW, 0, cw - kSidebarW, ch, 0x0B0E14);
    XSetForeground(gApp.dpy, gApp.gc, HexColor(0x222938));
    XDrawLine(gApp.dpy, gApp.mainWin, gApp.gc, kSidebarW, 0, kSidebarW, ch);

    DrawLabel(20, 24, kLinuxAppTitle, 0xF1F5F9);

    // Language Selector Buttons across top of sidebar
    const char* langCodes[5] = { "EN", "ID", "RU", "ZH", "AR" };
    int lW = (kSidebarW - 40 - 16) / 5;
    for (int i = 0; i < 5; i++) {
        gApp.btnLang[i] = { 20 + i * (lW + 4), 34, lW, 22 };
        DrawButton(gApp.btnLang[i], langCodes[i], (int)lang == i ? 2 : 0);
    }

    // Panel switcher (Overview / OpenGL / Vulkan)
    {
        const char* viewLabels[3] = { "Overview", "OpenGL", "Vulkan" };
        int vw = (kSidebarW - 40 - 16) / 3;
        for (int i = 0; i < 3; i++) {
            gApp.btnView[i] = { 20 + i * (vw + 8), 62, vw, 26 };
            DrawButton(gApp.btnView[i], viewLabels[i], gApp.linuxView == i ? 2 : 0);
        }
    }

    DrawLabel(20, 104, "Detected GPU", 0x94A3B8);
    DrawLabel(20, 124,  "Vendor  : " + gApp.gpuVendor.substr(0, 28), 0xE2E8F0);
    DrawLabel(20, 142, "Device  : " + gApp.gpuRenderer.substr(0, 28), 0xE2E8F0);
    DrawLabel(20, 160, "OpenGL  : " + gApp.glVersion.substr(0, 28), 0xCBD5E1);

    // Scene Selector
    DrawLabel(20, 192, "Scene", 0x94A3B8);
    int halfW = (kSidebarW - 40 - 8) / 2;
    gApp.btnScene[0] = { 20, 202, halfW, 26 };
    gApp.btnScene[1] = { 20 + halfW + 8, 202, halfW, 26 };
    DrawButton(gApp.btnScene[0], "Cube", gApp.selectedScene == bcn::SCENE_CUBE ? 2 : 0);
    DrawButton(gApp.btnScene[1], "Temple", gApp.selectedScene == bcn::SCENE_COURTYARD ? 2 : 0);

    // Resolution Selector
    DrawLabel(20, 246, "Resolution", 0x94A3B8);
    const char* resLabels[3] = { "256", "512", "1024" };
    int btnW = (kSidebarW - 40 - 12) / 3;
    for (int i = 0; i < 3; i++) {
        gApp.btnRes[i] = { 20 + i * (btnW + 6), 256, btnW, 26 };
        DrawButton(gApp.btnRes[i], resLabels[i], gApp.selectedResIdx == i ? 2 : 0);
    }

    // Present Interval Selector
    DrawLabel(20, 300, "Present Interval", 0x94A3B8);
    gApp.btnVsync[0] = { 20, 310, halfW, 26 };
    gApp.btnVsync[1] = { 20 + halfW + 8, 310, halfW, 26 };
    DrawButton(gApp.btnVsync[0], "0: Imm", gApp.presentInterval == 0 ? 2 : 0);
    DrawButton(gApp.btnVsync[1], "1: VSync", gApp.presentInterval == 1 ? 2 : 0);

    // Advanced Options Toggle
    gApp.btnToggleAdv = { 20, 348, kSidebarW - 40, 26 };
    DrawButton(gApp.btnToggleAdv, gApp.showAdvanced ? "- Advanced Options" : "+ Advanced Options", 0);

    if (gApp.showAdvanced) {
        gApp.btnDumpPng = { 20, 380, kSidebarW - 40, 24 };
        DrawButton(gApp.btnDumpPng, gApp.dumpPng ? "[x] Dump PNG @10s" : "[ ] Dump PNG @10s", gApp.dumpPng ? 2 : 0);
    }

    int yRun = gApp.showAdvanced ? 420 : 390;
    gApp.btnLaunchRun  = { 20, yRun, kSidebarW - 40, 36 };
    gApp.btnLaunchSave = { 20, yRun + 42, kSidebarW - 40, 30 };
    DrawButton(gApp.btnLaunchRun,  "Run 3D Benchmark", 1);
    DrawButton(gApp.btnLaunchSave, "Save Probe Report", 0);
    gApp.btnExitApp = { 20, yRun + 78, kSidebarW - 40, 30 };
    DrawButton(gApp.btnExitApp, "Exit", 0);

    char seedBuf[48];
    std::snprintf(seedBuf, sizeof(seedBuf), "Seed: 0x%08X", (unsigned)gApp.texSeed);
    DrawLabel(20, ch - 34, seedBuf, 0x64748B);
    DrawLabel(20, ch - 16, std::string("Out: ") + kLinuxReportFile, 0x64748B);

    // Right Main Panel: OpenGL Compression Diagnostic
    int tblX = kSidebarW + 24;
    int tblY = 24;
    int tblW = std::max(380, cw - tblX - 24);

    if (gApp.linuxView == 0) {
        DrawLinuxOverviewCards(tblX, tblY, tblW, cw, ch);
        DrawLabel(tblX, ch - 18, gApp.statusMsg.substr(0, 96), 0xCBD5E1);
        XFlush(gApp.dpy);
        return;
    }
    if (gApp.linuxView == 2) {
        DrawLinuxVkPanel(tblX, tblY, tblW, cw, ch);
        DrawLabel(tblX, ch - 18, gApp.statusMsg.substr(0, 96), 0xCBD5E1);
        XFlush(gApp.dpy);
        return;
    }

    DrawLabel(tblX, tblY + 14, "OpenGL BC1-BC7 Compression Diagnostic", 0xF1F5F9);

    gApp.btnToggleTech = { tblX + tblW - 160, tblY, 160, 24 };
    DrawButton(gApp.btnToggleTech, gApp.showTechDetails ? "- Technical Grid" : "+ Technical Details", 0);
    gApp.btnVerifyGl = { tblX + tblW - 340, tblY, 170, 24 };
    DrawButton(gApp.btnVerifyGl, gApp.verifyRunning ? "Running..." : "Run Verification", 0);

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

    if (gApp.showTechDetails) {
        int hdrH = 34;
        int rowH = 44;
        int tblH = hdrH + rowH * 7;

        DrawBox(tblX, tblY + 32, tblW, tblH, 0x0D1119, 0x222938);
        DrawBox(tblX, tblY + 32, tblW, hdrH, 0x131822, 0x222938);

        int cFmtX = tblX + 14;
        int cExtX = tblX + (int)(tblW * 0.14);
        int cSupX = tblX + (int)(tblW * 0.53);
        int cBarX = tblX + (int)(tblW * 0.80);
        int cBarW = tblX + tblW - 14 - cBarX;

        DrawLabel(cFmtX, tblY + 54, "Format", 0xCBD5E1);
        DrawLabel(cExtX, tblY + 54, "GL Extension", 0xCBD5E1);
        DrawLabel(cSupX, tblY + 54, "Support / Telemetry", 0xCBD5E1);
        DrawLabel(cBarX, tblY + 54, "Status", 0xCBD5E1);

        for (int i = 0; i < 7; i++) {
            int ry = tblY + 32 + hdrH + i * rowH;
            if (i > 0) {
                XSetForeground(gApp.dpy, gApp.gc, HexColor(0x1C2331));
                XDrawLine(gApp.dpy, gApp.mainWin, gApp.gc, tblX + 1, ry, tblX + tblW - 1, ry);
            }

            DrawLabel(cFmtX, ry + 27, rows[i].fmt, 0xF1F5F9);
            DrawLabel(cExtX, ry + 27, rows[i].ext, 0x94A3B8);

            if (gApp.benchDone && rows[i].benchIdx >= 0 && gApp.benchResults[rows[i].benchIdx].valid) {
                const auto& t = gApp.benchResults[rows[i].benchIdx];
                char fpsBuf[64];
                std::snprintf(fpsBuf, sizeof(fpsBuf), "%.1f FPS (1%% %.1f)", t.avgFps, t.onePercentLowFps);
                DrawLabel(cSupX, ry + 27, fpsBuf, 0x10B981);
            } else if (gApp.benchDone && rows[i].benchIdx >= 0 && gApp.benchFps[rows[i].benchIdx] > 0.0) {
                char fpsBuf[32];
                std::snprintf(fpsBuf, sizeof(fpsBuf), "%.1f FPS", gApp.benchFps[rows[i].benchIdx]);
                DrawLabel(cSupX, ry + 27, fpsBuf, 0x10B981);
            } else {
                DrawLabel(cSupX, ry + 27, rows[i].ok ? "SUPPORTED" : "UNAVAILABLE", rows[i].ok ? 0x10B981 : 0xEF4444);
            }

            int trackW = std::max(40, cBarW);
            int barY = ry + (rowH - 10) / 2;
            FillRectRgb(cBarX, barY, trackW, 10, 0x1A2232);
            int fillW = rows[i].ok ? trackW : (int)(trackW * 0.2f);
            FillRectRgb(cBarX, barY, fillW, 10, rows[i].ok ? 0x10B981 : 0x991B1B);
        }
    } else {
        // Beginner Pass/Fail Banner + Format Badges
        int bTop = tblY + 36;
        bool allOk = gApp.supS3tc && gApp.supRgtc && gApp.supBptc;
        DrawBox(tblX, bTop, tblW, 58, allOk ? 0x052E16 : 0x450A0A, allOk ? 0x166534 : 0x991B1B);
        DrawLabel(tblX + 16, bTop + 24, allOk ? "HARDWARE PASS: All BC1-BC7 formats supported" : "PARTIAL / UNAVAILABLE formats detected", allOk ? 0x86EFAC : 0xFCA5A5);
        DrawLabel(tblX + 16, bTop + 44, "Hardware texture decoding validated against OpenGL S3TC, RGTC, and BPTC extensions.", 0xCBD5E1);

        int badgeY = bTop + 72;
        int bW = (tblW - 6 * 6) / 7;
        for (int i = 0; i < 7; i++) {
            int bx = tblX + i * (bW + 6);
            DrawBox(bx, badgeY, bW, 36, rows[i].ok ? 0x0D1F17 : 0x221111, rows[i].ok ? 0x166534 : 0x7F1D1D);
            DrawLabel(bx + std::max(4, (bW - 24) / 2), badgeY + 16, rows[i].fmt, 0xF1F5F9);
            DrawLabel(bx + std::max(4, (bW - 20) / 2), badgeY + 30, rows[i].ok ? "OK" : "NO", rows[i].ok ? 0x4ADE80 : 0xF87171);
        }

        int infoY = badgeY + 52;
        DrawBox(tblX, infoY, tblW, 180, 0x0D1119, 0x222938);
        DrawLabel(tblX + 16, infoY + 28, "Simplified Benchmark Overview", 0xF1F5F9);
        DrawLabel(tblX + 16, infoY + 54, "- Real-time GLX rendering with mipmaps and normal mapping.", 0x94A3B8);
        DrawLabel(tblX + 16, infoY + 76, "- Evaluates VRAM footprint reduction and FPS frame pacing.", 0x94A3B8);
        DrawLabel(tblX + 16, infoY + 98, "- Click '+ Technical Details' above for full extension matrix.", 0x38BDF8);
    }

    DrawLabel(tblX, ch - 18, gApp.statusMsg.substr(0, 96), 0xCBD5E1);
    XFlush(gApp.dpy);
}

static void DrawBenchmarkHud() {
    DrawBox(0, 0, gApp.winW, kToolbarH, 0x0F131C, 0x1E293B);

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
    const auto& hudTel = gApp.telemetry.cachedHud;
    double dispFps = hudTel.valid ? hudTel.avgFps : gApp.currentFps;
    double dispLow = hudTel.valid ? hudTel.onePercentLowFps : 0.0;
    double dispMs  = hudTel.valid ? hudTel.avgMs : gApp.lastFrameMs;
    const char* sceneTag = (gApp.selectedScene == bcn::SCENE_COURTYARD) ? "Temple Courtyard" : "Cube";
    double vramKb = (double)ModeTotalVramBytes(gApp.activeMode) / 1024.0;

    char hud[512];
    std::snprintf(hud, sizeof(hud),
        "%s | %s (%dx%d) | PInt:%d | %s | Avg %.1f FPS | 1%% %.1f | %.2f ms | Draws %d | Tris %d | VRAM %.1f KB%s",
        gApp.gpuRenderer.substr(0, 20).c_str(),
        sceneTag, sz, sz, gApp.presentInterval,
        bcn::kModeNames[gApp.activeMode],
        dispFps, dispLow, dispMs,
        gApp.drawCallsPerFrame, gApp.triangleCount, vramKb,
        gApp.benchRunning ? ((NowMs() - gApp.benchStepStart) < bcn::kBenchmarkWarmupMs ? " [WARMUP]" : " [MEASURE]") : (gApp.benchDone ? " [COMPLETE]" : "")
    );
    DrawLabel(10, 55, hud, 0xCBD5E1);
    XFlush(gApp.dpy);
}

static void RenderCubeGL(float fixedAngleDeg, float dt, bool useFixedAngle) {
    int w = std::max(1, gApp.winW);
    int h = std::max(1, gApp.winH - kToolbarH);
    glViewport(0, 0, w, h);
    glClearColor(0.043f, 0.055f, 0.078f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    double aspect = (double)w / h;
    glFrustum(-0.5 * aspect, 0.5 * aspect, -0.5, 0.5, 1.0, 40.0);

    float drawAngle = useFixedAngle ? fixedAngleDeg : gApp.angle;
    if (!useFixedAngle) {
        gApp.angle += dt * 45.0f;
        if (gApp.angle >= 360.0f) gApp.angle -= 360.0f;
    }

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glTranslatef(0.0f, 0.0f, -3.4f);
    glRotatef(22.0f, 1.0f, 0.0f, 0.0f);
    glRotatef(drawAngle, 0.0f, 1.0f, 0.0f);

    GLuint tex = gApp.glTexIds[gApp.activeMode] ? gApp.glTexIds[gApp.activeMode] : gApp.glTexIds[bcn::MODE_RAW];
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor3f(1.0f, 1.0f, 1.0f);

    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex3f(-1, -1,  1); glTexCoord2f(1, 0); glVertex3f( 1, -1,  1);
    glTexCoord2f(1, 1); glVertex3f( 1,  1,  1); glTexCoord2f(0, 1); glVertex3f(-1,  1,  1);
    glTexCoord2f(0, 0); glVertex3f( 1, -1, -1); glTexCoord2f(1, 0); glVertex3f(-1, -1, -1);
    glTexCoord2f(1, 1); glVertex3f(-1,  1, -1); glTexCoord2f(0, 1); glVertex3f( 1,  1, -1);
    glTexCoord2f(0, 0); glVertex3f(-1, -1, -1); glTexCoord2f(1, 0); glVertex3f(-1, -1,  1);
    glTexCoord2f(1, 1); glVertex3f(-1,  1,  1); glTexCoord2f(0, 1); glVertex3f(-1,  1, -1);
    glTexCoord2f(0, 0); glVertex3f( 1, -1,  1); glTexCoord2f(1, 0); glVertex3f( 1, -1, -1);
    glTexCoord2f(1, 1); glVertex3f( 1,  1, -1); glTexCoord2f(0, 1); glVertex3f( 1,  1,  1);
    glTexCoord2f(0, 0); glVertex3f(-1,  1,  1); glTexCoord2f(1, 0); glVertex3f( 1,  1,  1);
    glTexCoord2f(1, 1); glVertex3f( 1,  1, -1); glTexCoord2f(0, 1); glVertex3f(-1,  1, -1);
    glTexCoord2f(0, 0); glVertex3f(-1, -1, -1); glTexCoord2f(1, 0); glVertex3f( 1, -1, -1);
    glTexCoord2f(1, 1); glVertex3f( 1, -1,  1); glTexCoord2f(0, 1); glVertex3f(-1, -1,  1);
    glEnd();
}

static void RenderCourtyardGL(float sceneT, bcn::TexMode mode) {
    int w = std::max(1, gApp.winW);
    int h = std::max(1, gApp.winH - kToolbarH);

    bcn::BuildCourtyardDrawList(gApp.courtyardMesh, sceneT, gApp.courtyardDraws, gApp.courtyardLights);
    gApp.drawCallsPerFrame = (int)gApp.courtyardDraws.size();

    float eye[3], tgt[3], up[3];
    bcn::EvaluateCourtyardCamera(sceneT, eye, tgt, up);
    float camView[16], camProj[16], camVp[16];
    bcn::MatLookAtLH({ eye[0], eye[1], eye[2] }, { tgt[0], tgt[1], tgt[2] }, { up[0], up[1], up[2] }, camView);
    bcn::MatPerspGLLH(0.92f, (float)w / (float)h, 0.25f, 80.0f, camProj);
    bcn::MatMul(camView, camProj, camVp);

    bcn::Vec3 lightPos = bcn::V3Scale(bcn::V3Norm({ gApp.courtyardLights.sunDir[0],
                                                    gApp.courtyardLights.sunDir[1],
                                                    gApp.courtyardLights.sunDir[2] }), 18.0f);
    float lightView[16], lightProj[16], lightVp[16];
    bcn::MatLookAtLH(lightPos, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, lightView);
    bcn::MatOrthoGLLH(18.0f, 18.0f, 1.0f, 36.0f, lightProj);
    bcn::MatMul(lightView, lightProj, lightVp);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glFrontFace(GL_CW);
    glCullFace(GL_BACK);

    gApp.pBindBuffer(GL_ARRAY_BUFFER, gApp.ctVbo);
    gApp.pBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gApp.ctIbo);

    // 1. Optional Shadow Depth Pass
    bool shadowActive = (gApp.ctShadowFbo != 0 && gApp.ctShadowProg != 0 && gApp.ctShadowDepthTex != 0);
    if (shadowActive) {
        gApp.pBindFramebuffer(GL_FRAMEBUFFER, gApp.ctShadowFbo);
        glViewport(0, 0, kGlShadowSize, kGlShadowSize);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.5f, 4.0f);

        gApp.pUseProgram(gApp.ctShadowProg);
        gApp.pEnableVertexAttribArray(0);
        gApp.pVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(bcn::SceneVertex), (const void*)0);

        for (const auto& d : gApp.courtyardDraws) {
            if (!d.castShadow) continue;
            float lmvp[16];
            bcn::MatMul(d.model, lightVp, lmvp);
            gApp.pUniformMatrix4fv(gApp.locShadowMvp, 1, GL_FALSE, lmvp);
            glDrawElements(GL_TRIANGLES, (GLsizei)d.indexCount, GL_UNSIGNED_SHORT,
                           (const void*)(uintptr_t)(d.indexOffset * sizeof(uint16_t)));
        }

        gApp.pDisableVertexAttribArray(0);
        glDisable(GL_POLYGON_OFFSET_FILL);
        gApp.pBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    // 2. Main Forward Pass
    glViewport(0, 0, w, h);
    glClearColor(gApp.courtyardLights.fogColor[0], gApp.courtyardLights.fogColor[1], gApp.courtyardLights.fogColor[2], 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    gApp.pUseProgram(gApp.ctMainProg);
    gApp.pEnableVertexAttribArray(0);
    gApp.pEnableVertexAttribArray(1);
    gApp.pEnableVertexAttribArray(2);
    gApp.pEnableVertexAttribArray(3);
    gApp.pVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(bcn::SceneVertex), (const void*)0);
    gApp.pVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(bcn::SceneVertex), (const void*)12);
    gApp.pVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(bcn::SceneVertex), (const void*)24);
    gApp.pVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(bcn::SceneVertex), (const void*)36);

    gApp.pUniform1i(gApp.locTexDiff, 0);
    gApp.pUniform1i(gApp.locTexNorm, 1);
    gApp.pUniform1i(gApp.locTexShadow, 2);
    gApp.pUniform4f(gApp.locCamPosFog, eye[0], eye[1], eye[2], gApp.courtyardLights.fogDensity);
    gApp.pUniform4f(gApp.locSunDir, gApp.courtyardLights.sunDir[0], gApp.courtyardLights.sunDir[1], gApp.courtyardLights.sunDir[2], 0.0f);
    gApp.pUniform4f(gApp.locSunCol, gApp.courtyardLights.sunColor[0], gApp.courtyardLights.sunColor[1], gApp.courtyardLights.sunColor[2], 1.0f);
    gApp.pUniform4f(gApp.locPt0Pos, gApp.courtyardLights.pt0Pos[0], gApp.courtyardLights.pt0Pos[1], gApp.courtyardLights.pt0Pos[2], 0.0f);
    gApp.pUniform4f(gApp.locPt0Col, gApp.courtyardLights.pt0Color[0], gApp.courtyardLights.pt0Color[1], gApp.courtyardLights.pt0Color[2], 1.0f);
    gApp.pUniform4f(gApp.locPt1Pos, gApp.courtyardLights.pt1Pos[0], gApp.courtyardLights.pt1Pos[1], gApp.courtyardLights.pt1Pos[2], 0.0f);
    gApp.pUniform4f(gApp.locPt1Col, gApp.courtyardLights.pt1Color[0], gApp.courtyardLights.pt1Color[1], gApp.courtyardLights.pt1Color[2], 1.0f);
    gApp.pUniform4f(gApp.locFogCol, gApp.courtyardLights.fogColor[0], gApp.courtyardLights.fogColor[1], gApp.courtyardLights.fogColor[2], 1.0f);
    gApp.pUniformMatrix4fv(gApp.locLightMvp, 1, GL_FALSE, lightVp);
    gApp.pUniform1f(gApp.locShadowEnabled, shadowActive ? 1.0f : 0.0f);

    if (shadowActive) {
        gApp.pActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, gApp.ctShadowDepthTex);
    }

    bcn::TexMode diffMode = (mode == bcn::MODE_BC5) ? bcn::MODE_RAW : mode;
    bcn::TexMode normMode = (mode == bcn::MODE_BC5) ? bcn::MODE_BC5 : bcn::MODE_RAW;

    for (const auto& d : gApp.courtyardDraws) {
        GLuint td = gApp.ctDiff[d.mat][diffMode] ? gApp.ctDiff[d.mat][diffMode] : gApp.ctDiff[d.mat][bcn::MODE_RAW];
        GLuint tn = gApp.ctNorm[d.mat][normMode] ? gApp.ctNorm[d.mat][normMode] : gApp.ctNorm[d.mat][bcn::MODE_RAW];
        gApp.pActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, td);
        gApp.pActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, tn);

        float mvp[16];
        bcn::MatMul(d.model, camVp, mvp);
        gApp.pUniformMatrix4fv(gApp.locMvp, 1, GL_FALSE, mvp);
        gApp.pUniformMatrix4fv(gApp.locModel, 1, GL_FALSE, d.model);
        gApp.pUniform4f(gApp.locMatParam, d.roughness, d.metallic, 0.0f, 0.0f);
        gApp.pUniform4f(gApp.locTintEmissive, d.tint[0], d.tint[1], d.tint[2], d.emissive);

        glDrawElements(GL_TRIANGLES, (GLsizei)d.indexCount, GL_UNSIGNED_SHORT,
                       (const void*)(uintptr_t)(d.indexOffset * sizeof(uint16_t)));
    }

    gApp.pActiveTexture(GL_TEXTURE0);
    gApp.pDisableVertexAttribArray(0);
    gApp.pDisableVertexAttribArray(1);
    gApp.pDisableVertexAttribArray(2);
    gApp.pDisableVertexAttribArray(3);
    gApp.pUseProgram(0);
    gApp.pBindBuffer(GL_ARRAY_BUFFER, 0);
    gApp.pBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDisable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
}

// Captures deterministic camera-time pose (t = 10.0s) RGBA checksum + optional PNG dump
static std::string CaptureLinuxCameraChecksum(bcn::TexMode mode, bool dumpPng) {
    glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);
    int w = std::max(1, gApp.winW);
    int h = std::max(1, gApp.winH - kToolbarH);

    bcn::TexMode prevMode = gApp.activeMode;
    gApp.activeMode = mode;

    if (gApp.selectedScene == bcn::SCENE_CUBE) {
        float poseAngle = std::fmod(bcn::kVerifyCameraTimeSec * 45.0f, 360.0f);
        RenderCubeGL(poseAngle, 0.0f, true);
    } else {
        RenderCourtyardGL(bcn::kVerifyCameraTimeSec, mode);
    }
    glFinish();

    std::vector<uint8_t> raw((size_t)w * h * 4, 0);
    std::vector<uint8_t> flipped((size_t)w * h * 4, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
    for (int y = 0; y < h; y++) {
        const uint8_t* src = &raw[(size_t)(h - 1 - y) * w * 4];
        uint8_t* dst = &flipped[(size_t)y * w * 4];
        std::memcpy(dst, src, (size_t)w * 4);
    }

    bcn::RgbaChecksum cs = bcn::ComputeRgba8Checksum(flipped.data(), w, h);
    std::string out = std::string(bcn::SceneTag(gApp.selectedScene)) + "@10s_" +
                      bcn::kModeNames[mode] + ":" + bcn::FormatRgbaChecksumToken(cs);
    if (dumpPng) {
        mkdir("BCnBench_Dumps", 0755);
        std::string p = std::string("BCnBench_Dumps/opengl_linux_x64_") +
                        bcn::SceneTag(gApp.selectedScene) + "_t10s.png";
        if (bcn::WritePngBytes(p.c_str(), flipped.data(), w, h, 4)) {
            out += " [PNG saved]";
        }
    }

    glXSwapBuffers(gApp.dpy, gApp.glWin);
    gApp.activeMode = prevMode;
    return out;
}

static bool RenderGLFrame(float dt) {
    glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);
    bool isSeam = false;
    if (gApp.selectedScene == bcn::SCENE_CUBE) {
        RenderCubeGL(0.0f, dt, false);
    } else {
        gApp.sceneTimeSec += dt;
        float wrapped = std::fmod(gApp.sceneTimeSec, bcn::kCourtyardLoopSeconds);
        isSeam = (wrapped < gApp.lastLoopElapsed);
        gApp.lastLoopElapsed = wrapped;
        RenderCourtyardGL(wrapped, gApp.activeMode);
    }
    glXSwapBuffers(gApp.dpy, gApp.glWin);
    return isSeam;
}

static void BeginBenchmarkRunState() {
    gApp.viewState = STATE_BENCHMARK;
    gApp.benchDone = false;
    gApp.benchRunning = true;
    gApp.sceneChecksum.clear();
    gApp.angle = 0.0f;
    gApp.sceneTimeSec = 0.0f;
    gApp.lastLoopElapsed = 0.0f;
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
        gApp.benchFps[i] = 0.0;
        gApp.benchResults[i] = bcn::FormatTelemetrySummary{};
    }
    gApp.benchStep = 0;
    gApp.activeMode = bcn::MODE_RAW;
    gApp.benchStepStart = NowMs();
    gApp.telemetry.ResetPass(gApp.benchStepStart);
    gApp.currentFps = 0.0;
    gApp.lastFrameMs = 0.0;
}

static bool RenderVkFrame(float dt) {
    bool isSeam = false;
    if (gApp.selectedScene == bcn::SCENE_CUBE) {
        gApp.angle += dt * 45.0f;
        if (gApp.angle >= 360.0f) gApp.angle -= 360.0f;
        gApp.vkBench.RenderFrame(dt, gApp.angle, gApp.sceneTimeSec, gApp.activeMode);
    } else {
        gApp.sceneTimeSec += dt;
        float wrapped = std::fmod(gApp.sceneTimeSec, bcn::kCourtyardLoopSeconds);
        isSeam = (wrapped < gApp.lastLoopElapsed);
        gApp.lastLoopElapsed = wrapped;
        gApp.vkBench.RenderFrame(dt, gApp.angle, wrapped, gApp.activeMode);
    }
    return isSeam;
}

static std::string CaptureVkCameraChecksum(bcn::TexMode mode, bool dumpPng) {
    std::string tok;
    const char* pngPath = nullptr;
    std::string pngStr;
    if (dumpPng) {
        mkdir("BCnBench_Dumps", 0755);
        pngStr = std::string("BCnBench_Dumps/vulkan_linux_x64_") +
                 bcn::SceneTag(gApp.selectedScene) + "_t10s.png";
        pngPath = pngStr.c_str();
    }
    if (!gApp.vkBench.CaptureCameraChecksum(bcn::kVerifyCameraTimeSec, mode, &tok, pngPath))
        return "";
    std::string out = std::string(bcn::SceneTag(gApp.selectedScene)) + "@10s_" +
                      bcn::kModeNames[mode] + ":" + tok;
    if (dumpPng) out += " [PNG saved]";
    return out;
}

static void StartVkBenchmarkFromLauncher() {
    gApp.benchApi = bcn::API_VK;
    gApp.statusMsg = "Encoding BCn textures for Vulkan 3D benchmark...";
    DrawLauncherUI();
    if (!gApp.vkWin) {
        gApp.vkWin = XCreateSimpleWindow(gApp.dpy, gApp.mainWin, 0, kToolbarH,
                                         (unsigned)gApp.winW, (unsigned)std::max(100, gApp.winH - kToolbarH),
                                         0, 0, 0);
        if (!gApp.vkWin) {
            gApp.statusMsg = "Failed to create Vulkan bench window";
            DrawLauncherUI();
            return;
        }
    }
    XMapWindow(gApp.dpy, gApp.vkWin);
    XMoveResizeWindow(gApp.dpy, gApp.vkWin, 0, kToolbarH, (unsigned)gApp.winW,
                      (unsigned)std::max(100, gApp.winH - kToolbarH));
    XFlush(gApp.dpy);
    EnsureLinuxProbed(bcn::API_VK);
    std::string err;
    int bw = std::max(1, gApp.winW), bh = std::max(100, gApp.winH - kToolbarH);
    if (!gApp.vkBench.InitX11(gApp.dpy, (unsigned long)gApp.vkWin, bw, bh, gApp.selectedScene,
                              gApp.selectedPreset, bcn::kResolutions[gApp.selectedResIdx],
                              gApp.presentInterval, gApp.texSeed, gApp.capsVk, &err, nullptr)) {
        XUnmapWindow(gApp.dpy, gApp.vkWin);
        gApp.viewState = STATE_LAUNCHER;
        gApp.statusMsg = err.empty() ? "Failed to initialize Vulkan benchmark scene" : err;
        DrawLauncherUI();
        return;
    }
    BeginBenchmarkRunState();
    DrawBenchmarkHud();
}

static void StartBenchmarkFromLauncher() {
    if (gApp.benchApi == bcn::API_VK) { StartVkBenchmarkFromLauncher(); return; }
    gApp.benchApi = bcn::API_GL;
    gApp.statusMsg = "Encoding BCn textures for 3D benchmark...";
    DrawLauncherUI();

    XMapWindow(gApp.dpy, gApp.glWin);
    XMoveResizeWindow(gApp.dpy, gApp.glWin, 0, kToolbarH, (unsigned)gApp.winW, (unsigned)std::max(100, gApp.winH - kToolbarH));
    glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);
    ApplySwapInterval(gApp.presentInterval);

    if (!BuildBenchmarkResources()) {
        XUnmapWindow(gApp.dpy, gApp.glWin);
        gApp.viewState = STATE_LAUNCHER;
        gApp.statusMsg = gApp.diagError.empty() ? "Failed to initialize OpenGL benchmark scene" : gApp.diagError;
        DrawLauncherUI();
        return;
    }

    BeginBenchmarkRunState();
    DrawBenchmarkHud();
}

static void ReturnToLauncher() {
    gApp.benchRunning = false;
    if (gApp.benchApi == bcn::API_VK) {
        gApp.vkBench.Shutdown();
        if (gApp.vkWin) {
            XUnmapWindow(gApp.dpy, gApp.vkWin);
            XDestroyWindow(gApp.dpy, gApp.vkWin);
            gApp.vkWin = 0;
        }
    } else {
        XUnmapWindow(gApp.dpy, gApp.glWin);
        ReleaseBenchmarkResources();
    }
    gApp.viewState = STATE_LAUNCHER;
    if (gApp.benchDone) {
        int sz = bcn::kResolutions[gApp.selectedResIdx];
        char sbuf[256];
        std::snprintf(sbuf, sizeof(sbuf),
            "Last %s (%dx%d): RGBA8 %.1f | BC1 %.1f | BC3 %.1f | BC5 %.1f | BC7 %.1f FPS",
            bcn::SceneTag(gApp.selectedScene), sz, sz,
            gApp.benchFps[0], gApp.benchFps[1], gApp.benchFps[2], gApp.benchFps[3], gApp.benchFps[4]);
        gApp.statusMsg = sbuf;
    } else {
        gApp.statusMsg = (gApp.benchApi == bcn::API_VK)
            ? "Ready — Vulkan 3D benchmark stays idle until started."
            : "Ready — OpenGL 3D benchmark stays idle until started.";
    }
    DrawLauncherUI();
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::cout << kLinuxAppTitle << " (OpenGL/GLX)\n"
                      << "Usage: " << argv[0] << " [--scene=cube|courtyard] [--vsync=0|1] [--present-interval=0|1] [--dump-png] [--help]\n"
                      << "Starts in Concept B Split Diagnostic Console until Run 3D Benchmark is clicked.\n";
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

    gApp.selectedScene = cliOpt.scene;
    gApp.presentInterval = cliOpt.present_interval;
    gApp.dumpPng = cliOpt.dump_png;

    bcn::SetCurrentLanguage(bcn::DetectSystemLanguage());

    gApp.dpy = XOpenDisplay(nullptr);
    if (!gApp.dpy) {
        std::cerr << kLinuxAppTitle << ": Unable to open X11 DISPLAY. Launch inside an X11/Wayland-Xwayland desktop session.\n";
        return 1;
    }
    gApp.screen = DefaultScreen(gApp.dpy);
    // Always fullscreen: size the main window to the whole screen.
    gApp.winW = std::max(1, DisplayWidth(gApp.dpy, gApp.screen));
    gApp.winH = std::max(1, DisplayHeight(gApp.dpy, gApp.screen));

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
    gApp.glWin = XCreateWindow(gApp.dpy, gApp.mainWin, 0, kToolbarH, (unsigned)gApp.winW, (unsigned)(gApp.winH - kToolbarH),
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
    const char* slStr = (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION);
    const char* eStr = (const char*)glGetString(GL_EXTENSIONS);
    if (vStr) gApp.gpuVendor = vStr;
    if (rStr) gApp.gpuRenderer = rStr;
    if (gStr) gApp.glVersion = gStr;
    if (slStr) gApp.glslVersion = slStr;
    std::string exts = eStr ? eStr : "";
    gApp.supS3tc = exts.find("GL_EXT_texture_compression_s3tc") != std::string::npos;
    gApp.supRgtc = exts.find("GL_ARB_texture_compression_rgtc") != std::string::npos ||
                   exts.find("GL_EXT_texture_compression_rgtc") != std::string::npos;
    gApp.supBptc = exts.find("GL_ARB_texture_compression_bptc") != std::string::npos ||
                   exts.find("GL_EXT_texture_compression_bptc") != std::string::npos;
    gApp.hasAniso = exts.find("GL_EXT_texture_filter_anisotropic") != std::string::npos;
    if (gApp.hasAniso) {
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &gApp.maxAniso);
    }

    gApp.fmtSupported[bcn::MODE_RAW] = true;
    gApp.fmtSupported[bcn::MODE_BC1] = gApp.supS3tc;
    gApp.fmtSupported[bcn::MODE_BC3] = gApp.supS3tc;
    gApp.fmtSupported[bcn::MODE_BC5] = gApp.supRgtc;
    gApp.fmtSupported[bcn::MODE_BC7] = gApp.supBptc;

    bcn::ProbeCapabilitiesVk(&gApp.capsVk);
    bcn::ProbeCapabilitiesGl(&gApp.capsGl);
    if (gApp.glCtx) glXMakeCurrent(gApp.dpy, gApp.glWin, gApp.glCtx);

    LoadGlExtensions();

    gApp.gc = XCreateGC(gApp.dpy, gApp.mainWin, 0, nullptr);
    XMapWindow(gApp.dpy, gApp.mainWin);
    {
        // Ask the WM for fullscreen (no-op under bare Xvfb; the window
        // is already sized to the full screen either way).
        Atom wmState = XInternAtom(gApp.dpy, "_NET_WM_STATE", False);
        Atom fsAtom = XInternAtom(gApp.dpy, "_NET_WM_STATE_FULLSCREEN", False);
        XEvent xev{};
        xev.xclient.type = ClientMessage;
        xev.xclient.window = gApp.mainWin;
        xev.xclient.message_type = wmState;
        xev.xclient.format = 32;
        xev.xclient.data.l[0] = 1; // _NET_WM_STATE_ADD
        xev.xclient.data.l[1] = (long)fsAtom;
        xev.xclient.data.l[2] = 0;
        xev.xclient.data.l[3] = 1; // source indication: application
        xev.xclient.data.l[4] = 0;
        XSendEvent(gApp.dpy, DefaultRootWindow(gApp.dpy), False,
                   SubstructureRedirectMask | SubstructureNotifyMask, &xev);
    }
    DrawLauncherUI();

    double lastTime = NowMs();
    bool running = true;

    while (running) {
        if (gApp.viewState == STATE_LAUNCHER) {
            if (gApp.verifyRunning && !gApp.verifyDoneFlag.load()) {
                bcn::VerifyProgressSnapshot snap = gApp.verifyTracker.Snapshot();
                if (!snap.active_case.empty()) {
                    std::string live = std::string(bcn::ApiDisplayName(gApp.verifyApi)) + ": " + snap.active_case;
                    if (!snap.active_substep.empty()) live += " (" + snap.active_substep + ")";
                    char cbuf[64];
                    std::snprintf(cbuf, sizeof(cbuf), " [%d/%d]", snap.completed_cases, snap.total_cases);
                    live += cbuf;
                    if (live != gApp.verifyStatus) {
                        gApp.verifyStatus = live;
                        gApp.statusMsg = live;
                        DrawLauncherUI();
                    }
                }
            }
            if (gApp.verifyRunning && gApp.verifyDoneFlag.load()) {
                if (gApp.verifyThread.joinable()) gApp.verifyThread.join();
                gApp.verifyRunning = false;
                char vbuf[256];
                std::snprintf(vbuf, sizeof(vbuf), "Verification (%s): %d PASS | %d FAIL | %d SKIP",
                              bcn::ApiDisplayName(gApp.verifyApi), gApp.verifySummary.pass,
                              gApp.verifySummary.fail, gApp.verifySummary.skipped);
                gApp.verifyStatus = vbuf;
                gApp.statusMsg = vbuf;
                DrawLauncherUI();
            }
            if (gApp.verifyRunning && XPending(gApp.dpy) == 0) {
                struct timespec ts{0, 50 * 1000 * 1000};
                nanosleep(&ts, nullptr);
                lastTime = NowMs();
                continue;
            }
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
                else if (ks == XK_Return || ks == XK_b || ks == XK_B) {
                    if (gApp.linuxView == 2) StartVkBenchmarkFromLauncher();
                    else StartBenchmarkFromLauncher();
                }
                else if (ks == XK_s || ks == XK_S) { SaveReport(); DrawLauncherUI(); }
            } else if (ev.type == ButtonPress && ev.xbutton.button == Button1) {
                int mx = ev.xbutton.x, my = ev.xbutton.y;
                for (int i = 0; i < 5; i++) {
                    if (gApp.btnLang[i].contains(mx, my)) {
                        bcn::SetCurrentLanguage((bcn::UiLanguage)i);
                        DrawLauncherUI();
                        break;
                    }
                }
                for (int i = 0; i < 3; i++) {
                    if (gApp.btnView[i].contains(mx, my)) { gApp.linuxView = i; DrawLauncherUI(); break; }
                }
                if (gApp.linuxView == 0 && gApp.btnOverviewCopy.contains(mx, my)) { CopyLinuxOverviewToFile(); DrawLauncherUI(); }
                else if (gApp.linuxView == 1 && gApp.btnVerifyGl.contains(mx, my)) { StartLinuxVerify(bcn::API_GL); }
                else if (gApp.linuxView == 2 && gApp.btnVerifyVk.contains(mx, my)) { StartLinuxVerify(bcn::API_VK); }
                else if (gApp.linuxView == 2 && gApp.btnBenchVk.contains(mx, my)) { StartVkBenchmarkFromLauncher(); }
                else if (gApp.btnExitApp.contains(mx, my)) { running = false; }
                else if (gApp.btnToggleTech.contains(mx, my)) {
                    gApp.showTechDetails = !gApp.showTechDetails;
                    DrawLauncherUI();
                } else if (gApp.btnToggleAdv.contains(mx, my)) {
                    gApp.showAdvanced = !gApp.showAdvanced;
                    DrawLauncherUI();
                } else if (gApp.btnScene[0].contains(mx, my)) { gApp.selectedScene = bcn::SCENE_CUBE; DrawLauncherUI(); }
                else if (gApp.btnScene[1].contains(mx, my)) { gApp.selectedScene = bcn::SCENE_COURTYARD; DrawLauncherUI(); }
                for (int i = 0; i < 3; i++) {
                    if (gApp.btnRes[i].contains(mx, my)) { gApp.selectedResIdx = i; DrawLauncherUI(); }
                }
                if (gApp.btnVsync[0].contains(mx, my)) { gApp.presentInterval = 0; DrawLauncherUI(); }
                else if (gApp.btnVsync[1].contains(mx, my)) { gApp.presentInterval = 1; DrawLauncherUI(); }
                else if (gApp.showAdvanced && gApp.btnDumpPng.contains(mx, my)) { gApp.dumpPng = !gApp.dumpPng; DrawLauncherUI(); }
                else if (gApp.btnLaunchRun.contains(mx, my)) {
                    if (gApp.linuxView == 2) StartVkBenchmarkFromLauncher();
                    else StartBenchmarkFromLauncher();
                }
                else if (gApp.btnLaunchSave.contains(mx, my)) { SaveReport(); DrawLauncherUI(); }
            }
            lastTime = NowMs();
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
                if (gApp.benchApi == bcn::API_VK) {
                    if (gApp.vkWin) XMoveResizeWindow(gApp.dpy, gApp.vkWin, 0, kToolbarH, (unsigned)gApp.winW, (unsigned)std::max(100, gApp.winH - kToolbarH));
                    gApp.vkBench.Resize(gApp.winW, std::max(100, gApp.winH - kToolbarH));
                } else {
                    XMoveResizeWindow(gApp.dpy, gApp.glWin, 0, kToolbarH, (unsigned)gApp.winW, (unsigned)std::max(100, gApp.winH - kToolbarH));
                }
                DrawBenchmarkHud();
            } else if (ev.type == Expose) {
                DrawBenchmarkHud();
            } else if (ev.type == KeyPress) {
                KeySym ks = XLookupKeysym(&ev.xkey, 0);
                if (ks == XK_Escape) ReturnToLauncher();
                else if (ks >= XK_1 && ks <= XK_5 && !gApp.benchRunning) {
                    bcn::TexMode m = (bcn::TexMode)(ks - XK_1);
                    if (BenchHasMode(m)) { gApp.activeMode = m; DrawBenchmarkHud(); }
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
                        if (gApp.btnMode[i].contains(mx, my) && BenchHasMode((bcn::TexMode)i)) {
                            gApp.activeMode = (bcn::TexMode)i;
                            DrawBenchmarkHud();
                        }
                    }
                }
            }
        }

        if (!running || gApp.viewState != STATE_BENCHMARK) continue;

        double now = NowMs();
        double frameMs = std::max(0.05, now - lastTime);
        float dt = (float)(frameMs / 1000.0);
        gApp.lastFrameMs = frameMs;
        gApp.currentFps = 1000.0 / frameMs;
        lastTime = now;

        bool isSeam = (gApp.benchApi == bcn::API_VK) ? RenderVkFrame(dt) : RenderGLFrame(dt);

        if (gApp.benchRunning) {
            bool hudRefresh = gApp.telemetry.RecordFrame(now, frameMs, isSeam);
            if (hudRefresh) DrawBenchmarkHud();

            double elapsedStep = now - gApp.benchStepStart;
            if (elapsedStep >= (bcn::kBenchmarkWarmupMs + bcn::kBenchmarkMeasureMs) &&
                gApp.telemetry.samples.size() >= 10) {
                bcn::FormatTelemetrySummary fin = gApp.telemetry.FinalizePass();
                FillFormatTelemetryMeta(&fin, gApp.benchStep);
                gApp.benchResults[gApp.benchStep] = fin;
                gApp.benchFps[gApp.benchStep] = fin.avgFps;

                gApp.benchStep++;
                while (gApp.benchStep < bcn::MODE_INTERACTIVE_COUNT && !BenchHasMode((bcn::TexMode)gApp.benchStep)) {
                    gApp.benchFps[gApp.benchStep] = 0.0;
                    gApp.benchResults[gApp.benchStep] = bcn::FormatTelemetrySummary{};
                    gApp.benchStep++;
                }
                if (gApp.benchStep >= bcn::MODE_INTERACTIVE_COUNT) {
                    gApp.benchRunning = false;
                    gApp.benchDone = true;
                    gApp.sceneChecksum = (gApp.benchApi == bcn::API_VK)
                        ? CaptureVkCameraChecksum(bcn::MODE_RAW, gApp.dumpPng)
                        : CaptureLinuxCameraChecksum(bcn::MODE_RAW, gApp.dumpPng);
                    gApp.activeMode = BenchHasMode(bcn::MODE_BC7) ? bcn::MODE_BC7 : bcn::MODE_RAW;
                    DrawBenchmarkHud();
                } else {
                    gApp.activeMode = (bcn::TexMode)gApp.benchStep;
                    gApp.benchStepStart = now;
                    gApp.telemetry.ResetPass(now);
                    DrawBenchmarkHud();
                }
            }
        } else if ((now - gApp.telemetry.lastHudRefreshMs) >= bcn::kHudUpdateIntervalMs) {
            gApp.telemetry.lastHudRefreshMs = now;
            DrawBenchmarkHud();
        }
    }

    if (gApp.benchApi == bcn::API_VK) gApp.vkBench.Shutdown();
    ReleaseBenchmarkResources();
    if (gApp.glCtx) glXDestroyContext(gApp.dpy, gApp.glCtx);
    if (gApp.gc) XFreeGC(gApp.dpy, gApp.gc);
    if (gApp.dpy) XCloseDisplay(gApp.dpy);
    return 0;
}
