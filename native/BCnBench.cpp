// BCnBench.cpp — Launcher-First Native Windows Direct3D 11 BC1–BC7 GPU Benchmark
// Supports both x64 (x86_64-w64-mingw32-g++) and x32 (i686-w64-mingw32-g++) builds.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_options.hpp"

#ifndef D3D_FEATURE_LEVEL_11_1
#define D3D_FEATURE_LEVEL_11_1 ((D3D_FEATURE_LEVEL)0xb100)
#endif

static const char* kHlslSource = R"(
cbuffer FrameCB : register(b0) {
    float4x4 mvp;
    float4x4 model;
    float4 lightDirMode; // xyz = lightDir, w = 1 if BC5 normal map preview else 0
};

Texture2D texDiffuse : register(t0);
Texture2D texNormal  : register(t1);
SamplerState sampLinear : register(s0);

struct VSIn {
    float3 pos : POSITION;
    float3 norm : NORMAL;
    float3 tan : TANGENT;
    float2 uv : TEXCOORD0;
};

struct PSIn {
    float4 svPos : SV_POSITION;
    float3 worldN : TEXCOORD0;
    float3 worldT : TEXCOORD1;
    float3 worldB : TEXCOORD2;
    float2 uv : TEXCOORD3;
};

PSIn VSMain(VSIn input) {
    PSIn o;
    o.svPos = mul(float4(input.pos, 1.0f), mvp);
    o.worldN = normalize(mul(input.norm, (float3x3)model));
    o.worldT = normalize(mul(input.tan, (float3x3)model));
    o.worldB = cross(o.worldN, o.worldT);
    o.uv = input.uv;
    return o;
}

float4 PSMain(PSIn input) : SV_TARGET {
    float4 albedo = texDiffuse.Sample(sampLinear, input.uv);
    float2 nXY = texNormal.Sample(sampLinear, input.uv).xy * 2.0f - 1.0f;
    float nZ = sqrt(saturate(1.0f - dot(nXY, nXY)));
    float3 N = normalize(input.worldT * nXY.x + input.worldB * nXY.y + input.worldN * nZ);

    float3 L = normalize(lightDirMode.xyz);
    float ndotl = saturate(dot(N, L));
    float3 V = normalize(float3(0.0f, 0.35f, 1.0f));
    float3 H = normalize(L + V);
    float spec = pow(saturate(dot(N, H)), 28.0f) * 0.35f;

    float3 baseCol = (lightDirMode.w > 0.5f)
        ? float3(nXY.x * 0.5f + 0.5f, nXY.y * 0.5f + 0.5f, nZ * 0.5f + 0.5f)
        : albedo.rgb;

    float3 lit = baseCol * (0.28f + 0.82f * ndotl) + float3(1.0f, 0.92f, 0.78f) * spec;
    return float4(lit, 1.0f);
}
)";

struct Vertex {
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;
    float u, v;
};

struct FrameCB {
    float mvp[16];
    float model[16];
    float lightDirMode[4];
};

enum AppViewState {
    STATE_LAUNCHER = 0,
    STATE_BENCHMARK = 1
};

enum ControlIds {
    ID_BTN_BACK     = 100,
    ID_BTN_RAW      = 101,
    ID_BTN_BC1      = 102,
    ID_BTN_BC3      = 103,
    ID_BTN_BC5      = 104,
    ID_BTN_BC7      = 105,
    ID_BTN_RERUN    = 106,
    ID_BTN_SAVE     = 107,
    ID_LAUNCH_RUN    = 201,
    ID_LAUNCH_SAVE   = 202,
    ID_COMBO_RES     = 203,
    ID_COMBO_PRESET  = 204,
    ID_COMBO_SCOPE   = 205,
    ID_LAUNCH_VERIFY = 206
};

struct AppState {
    HWND hwnd = nullptr;
    HFONT uiFont = nullptr;
    HFONT titleFont = nullptr;
    HFONT monoFont = nullptr;
    HBRUSH bgBrush = nullptr;
    HBRUSH cardBrush = nullptr;

    // Launcher controls
    std::vector<HWND> launcherCtrls;
    HWND comboRes = nullptr;
    HWND comboPreset = nullptr;
    HWND comboScope = nullptr;
    HWND btnLaunchRun = nullptr;
    HWND btnLaunchVerify = nullptr;
    HWND btnLaunchSave = nullptr;
    HWND statusBanner = nullptr;

    // Benchmark toolbar controls
    std::vector<HWND> benchCtrls;
    HWND hudLabel = nullptr;

    // D3D11 objects
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain* sc = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* il = nullptr;
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* ib = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11SamplerState* samp = nullptr;
    ID3D11ShaderResourceView* srvs[bcn::MODE_INTERACTIVE_COUNT] = {};
    size_t vramBytes[bcn::MODE_INTERACTIVE_COUNT] = {};

    // Hardware probe info
    std::string gpuName = "Unknown GPU";
    unsigned int vendorId = 0;
    unsigned int deviceId = 0;
    unsigned long long dedicatedVramMB = 0;
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    bool fmtSupported[bcn::MODE_INTERACTIVE_COUNT] = {};
    bool bc4Supported = false;
    bool bc6Supported = false;

    // App & benchmark state
    AppViewState viewState = STATE_LAUNCHER;
    bcn::TexPreset selectedPreset = bcn::PRESET_MASONRY;
    int selectedResolution = 256;
    int selectedScope = 0; // 0 = All Formats, 1..5 = specific mode (scope - 1)
    bcn::TexMode activeMode = bcn::MODE_BC7;
    float angle = 0.0f;
    double currentFps = 0.0;
    double lastFrameMs = 0.0;

    bool benchRunning = false;
    int benchStep = 0;
    int benchFrames = 0;
    double benchStepStart = 0.0;
    double benchFps[bcn::MODE_INTERACTIVE_COUNT] = {};
    bool benchDone = false;
};

static AppState gApp;

static double NowMs() {
    static LARGE_INTEGER freq = []() { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
}

static bool CheckDxgiSupport(ID3D11Device* dev, DXGI_FORMAT fmt) {
    UINT sup = 0;
    if (FAILED(dev->CheckFormatSupport(fmt, &sup))) return false;
    return (sup & D3D11_FORMAT_SUPPORT_TEXTURE2D) && (sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE);
}

static ID3D11ShaderResourceView* CreateTexSRV(ID3D11Device* dev, DXGI_FORMAT fmt, const uint8_t* data, int size, UINT pitch) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width = (UINT)size;
    td.Height = (UINT)size;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = fmt;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = data;
    sd.SysMemPitch = pitch;
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(dev->CreateTexture2D(&td, &sd, &tex))) return nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    dev->CreateShaderResourceView(tex, nullptr, &srv);
    tex->Release();
    return srv;
}

static void ReleaseBenchmarkTextures() {
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
        if (gApp.srvs[i]) {
            gApp.srvs[i]->Release();
            gApp.srvs[i] = nullptr;
        }
        gApp.vramBytes[i] = 0;
    }
}

static void CreateRenderTargets(UINT w, UINT h) {
    if (!gApp.sc || !gApp.dev) return;
    if (gApp.rtv) { gApp.rtv->Release(); gApp.rtv = nullptr; }
    if (gApp.dsv) { gApp.dsv->Release(); gApp.dsv = nullptr; }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    gApp.sc->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);

    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(gApp.sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back))) {
        gApp.dev->CreateRenderTargetView(back, nullptr, &gApp.rtv);
        back->Release();
    }
    D3D11_TEXTURE2D_DESC dd{};
    dd.Width = w;
    dd.Height = h;
    dd.MipLevels = 1;
    dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dd.SampleDesc.Count = 1;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ID3D11Texture2D* depth = nullptr;
    if (SUCCEEDED(gApp.dev->CreateTexture2D(&dd, nullptr, &depth))) {
        gApp.dev->CreateDepthStencilView(depth, nullptr, &gApp.dsv);
        depth->Release();
    }
}

static void UpdateHudText() {
    if (!gApp.hudLabel) return;
    char buf[512];
    const char* benchTag = gApp.benchRunning ? " [BENCHMARKING...]" : (gApp.benchDone ? " [COMPLETE]" : "");
    std::snprintf(buf, sizeof(buf),
        "GPU: %s  |  %s (%dx%d)  |  Mode: %s (%s)  |  %.1f FPS (%.2f ms)  |  VRAM: %.1f KB%s",
        gApp.gpuName.c_str(),
        bcn::kPresetNames[gApp.selectedPreset],
        gApp.selectedResolution,
        gApp.selectedResolution,
        bcn::kModeNames[gApp.activeMode],
        gApp.fmtSupported[gApp.activeMode] ? "HW" : "N/A",
        gApp.currentFps,
        gApp.lastFrameMs,
        (double)gApp.vramBytes[gApp.activeMode] / 1024.0,
        benchTag
    );
    SetWindowTextA(gApp.hudLabel, buf);
}

static void SaveReport() {
    char detail[128];
    std::snprintf(detail, sizeof(detail), "Direct3D 11 (Feature Level 0x%X, VRAM %llu MB)",
        (unsigned)gApp.featureLevel, gApp.dedicatedVramMB);

    bcn::ReportInfo rep;
#if defined(_WIN64) || defined(__x86_64__)
    rep.platformLabel = "Windows x64 Direct3D 11";
#else
    rep.platformLabel = "Windows x32 Direct3D 11";
#endif
    rep.gpuName = gApp.gpuName;
    rep.driverDetail = detail;
    rep.supBC1 = gApp.fmtSupported[bcn::MODE_BC1];
    rep.supBC3 = gApp.fmtSupported[bcn::MODE_BC3];
    rep.supBC4 = gApp.bc4Supported;
    rep.supBC5 = gApp.fmtSupported[bcn::MODE_BC5];
    rep.supBC6H = gApp.bc6Supported;
    rep.supBC7 = gApp.fmtSupported[bcn::MODE_BC7];
    rep.preset = gApp.selectedPreset;
    rep.resolution = gApp.selectedResolution;
    rep.activeMode = gApp.activeMode;
    rep.liveFps = gApp.currentFps;
    rep.benchDone = gApp.benchDone;
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) rep.benchFps[i] = gApp.benchFps[i];

    bcn::WriteBenchmarkReport("BCnBench_Report.txt", rep);
    MessageBoxA(gApp.hwnd, "Saved report to BCnBench_Report.txt (use Run Verification for BCnBench_RESULT.txt)", "BCn Bench", MB_OK | MB_ICONINFORMATION);
}

static void RunVerificationFromLauncher() {
    if (!gApp.dev || !gApp.ctx) return;
    if (gApp.btnLaunchRun) EnableWindow(gApp.btnLaunchRun, FALSE);
    if (gApp.btnLaunchVerify) EnableWindow(gApp.btnLaunchVerify, FALSE);
    if (gApp.btnLaunchSave) EnableWindow(gApp.btnLaunchSave, FALSE);
    if (gApp.statusBanner) {
        SetWindowTextA(gApp.statusBanner, "Running D3D11 BC1-BC7 verification & readback suite... please wait.");
        UpdateWindow(gApp.hwnd);
    }

    bcn::Options opt{};
    opt.full = true;
    opt.verify = true;
    bcn::VerifySummary summary{};
    int code = bcn::RunVerification(gApp.dev, gApp.ctx, opt, "BCnBench_RESULT.txt", &summary);

    if (gApp.btnLaunchRun) EnableWindow(gApp.btnLaunchRun, TRUE);
    if (gApp.btnLaunchVerify) EnableWindow(gApp.btnLaunchVerify, TRUE);
    if (gApp.btnLaunchSave) EnableWindow(gApp.btnLaunchSave, TRUE);
    if (gApp.statusBanner) {
        SetWindowTextA(gApp.statusBanner, "Verification complete — results written to BCnBench_RESULT.txt.");
    }

    char msg[512];
    std::snprintf(msg, sizeof(msg),
        "D3D11 BCn Verification Complete (%s)\n\n"
        "Pass: %d  |  Fail: %d  |  Skipped: %d  |  Limited: %d\n"
        "Total Uploads: %d  |  Exit Code: %d\n\n"
        "Detailed results written to BCnBench_RESULT.txt",
        gApp.gpuName.c_str(),
        summary.pass, summary.fail, summary.skipped, summary.limited,
        summary.uploads, code);
    MessageBoxA(gApp.hwnd, msg, "BCn Bench Verification Results",
                code == 0 ? (MB_OK | MB_ICONINFORMATION) : (MB_OK | MB_ICONWARNING));
}

static bool InitD3D11DeviceAndPipeline(HWND hWnd) {
    RECT rc{};
    GetClientRect(hWnd, &rc);
    UINT w = (UINT)std::max(1L, rc.right - rc.left);
    UINT h = (UINT)std::max(1L, rc.bottom - rc.top - 64);

    DXGI_SWAP_CHAIN_DESC scd{};
    scd.BufferCount = 2;
    scd.BufferDesc.Width = w;
    scd.BufferDesc.Height = h;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hWnd;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;

    D3D_FEATURE_LEVEL reqLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        reqLevels, 3, D3D11_SDK_VERSION, &scd, &gApp.sc, &gApp.dev, &gApp.featureLevel, &gApp.ctx))) {
        return false;
    }

    IDXGIDevice* dxgiDev = nullptr;
    IDXGIAdapter* adapter = nullptr;
    if (SUCCEEDED(gApp.dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev)) &&
        SUCCEEDED(dxgiDev->GetAdapter(&adapter))) {
        DXGI_ADAPTER_DESC desc{};
        if (SUCCEEDED(adapter->GetDesc(&desc))) {
            char name[128];
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name), nullptr, nullptr);
            gApp.gpuName = name;
            gApp.vendorId = desc.VendorId;
            gApp.deviceId = desc.DeviceId;
            gApp.dedicatedVramMB = (unsigned long long)(desc.DedicatedVideoMemory / (1024ULL * 1024ULL));
        }
        adapter->Release();
        dxgiDev->Release();
    }

    // Probe DXGI BCn hardware format support immediately for Launcher UI
    gApp.fmtSupported[bcn::MODE_RAW] = true;
    gApp.fmtSupported[bcn::MODE_BC1] = CheckDxgiSupport(gApp.dev, DXGI_FORMAT_BC1_UNORM);
    gApp.fmtSupported[bcn::MODE_BC3] = CheckDxgiSupport(gApp.dev, DXGI_FORMAT_BC3_UNORM);
    gApp.fmtSupported[bcn::MODE_BC5] = CheckDxgiSupport(gApp.dev, DXGI_FORMAT_BC5_UNORM);
    gApp.fmtSupported[bcn::MODE_BC7] = CheckDxgiSupport(gApp.dev, DXGI_FORMAT_BC7_UNORM);
    gApp.bc4Supported = CheckDxgiSupport(gApp.dev, DXGI_FORMAT_BC4_UNORM);
    gApp.bc6Supported = CheckDxgiSupport(gApp.dev, DXGI_FORMAT_BC6H_UF16);

    CreateRenderTargets(w, h);

    // Load D3DCompile dynamically from d3dcompiler_47.dll (fallback d3dcompiler_43.dll)
    typedef HRESULT(WINAPI* PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
    HMODULE hComp = LoadLibraryA("d3dcompiler_47.dll");
    if (!hComp) hComp = LoadLibraryA("d3dcompiler_43.dll");
    if (!hComp) return false;
    auto pCompile = (PFN_D3DCompile)GetProcAddress(hComp, "D3DCompile");
    if (!pCompile) return false;

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    if (FAILED(pCompile(kHlslSource, std::strlen(kHlslSource), nullptr, nullptr, nullptr, "VSMain", "vs_4_0", 0, 0, &vsBlob, nullptr)))
        return false;
    if (FAILED(pCompile(kHlslSource, std::strlen(kHlslSource), nullptr, nullptr, nullptr, "PSMain", "ps_4_0", 0, 0, &psBlob, nullptr)))
        return false;

    gApp.dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &gApp.vs);
    gApp.dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &gApp.ps);

    D3D11_INPUT_ELEMENT_DESC ied[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TANGENT",  0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    gApp.dev->CreateInputLayout(ied, 4, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &gApp.il);
    vsBlob->Release();
    psBlob->Release();

    const Vertex verts[] = {
        {-1,-1,-1,  0,0,-1, 1,0,0, 0,1}, {-1, 1,-1,  0,0,-1, 1,0,0, 0,0}, { 1, 1,-1,  0,0,-1, 1,0,0, 1,0}, { 1,-1,-1,  0,0,-1, 1,0,0, 1,1},
        { 1,-1, 1,  0,0, 1,-1,0,0, 0,1}, { 1, 1, 1,  0,0, 1,-1,0,0, 0,0}, {-1, 1, 1,  0,0, 1,-1,0,0, 1,0}, {-1,-1, 1,  0,0, 1,-1,0,0, 1,1},
        {-1,-1, 1, -1,0, 0, 0,0,-1, 0,1}, {-1, 1, 1, -1,0, 0, 0,0,-1, 0,0}, {-1, 1,-1, -1,0, 0, 0,0,-1, 1,0}, {-1,-1,-1, -1,0, 0, 0,0,-1, 1,1},
        { 1,-1,-1,  1,0, 0, 0,0, 1, 0,1}, { 1, 1,-1,  1,0, 0, 0,0, 1, 0,0}, { 1, 1, 1,  1,0, 0, 0,0, 1, 1,0}, { 1,-1, 1,  1,0, 0, 0,0, 1, 1,1},
        {-1, 1,-1,  0,1, 0, 1,0,0, 0,1}, {-1, 1, 1,  0,1, 0, 1,0,0, 0,0}, { 1, 1, 1,  0,1, 0, 1,0,0, 1,0}, { 1, 1,-1,  0,1, 0, 1,0,0, 1,1},
        {-1,-1, 1,  0,-1,0, 1,0,0, 0,1}, {-1,-1,-1,  0,-1,0, 1,0,0, 0,0}, { 1,-1,-1,  0,-1,0, 1,0,0, 1,0}, { 1,-1, 1,  0,-1,0, 1,0,0, 1,1},
    };
    const uint16_t inds[] = {
        0,1,2, 0,2,3, 4,5,6, 4,6,7, 8,9,10, 8,10,11,
        12,13,14, 12,14,15, 16,17,18, 16,18,19, 20,21,22, 20,22,23
    };
    D3D11_BUFFER_DESC vbd{ sizeof(verts), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
    D3D11_SUBRESOURCE_DATA vsd{ verts, 0, 0 };
    gApp.dev->CreateBuffer(&vbd, &vsd, &gApp.vb);

    D3D11_BUFFER_DESC ibd{ sizeof(inds), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0 };
    D3D11_SUBRESOURCE_DATA isd{ inds, 0, 0 };
    gApp.dev->CreateBuffer(&ibd, &isd, &gApp.ib);

    D3D11_BUFFER_DESC cbd{ sizeof(FrameCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    gApp.dev->CreateBuffer(&cbd, nullptr, &gApp.cb);

    D3D11_SAMPLER_DESC smd{};
    smd.Filter = D3D11_FILTER_ANISOTROPIC;
    smd.MaxAnisotropy = 8;
    smd.AddressU = smd.AddressV = smd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    smd.MaxLOD = D3D11_FLOAT32_MAX;
    gApp.dev->CreateSamplerState(&smd, &gApp.samp);

    return true;
}

static void BuildBenchmarkTexturesFromLauncherConfig() {
    ReleaseBenchmarkTextures();
    int texSize = gApp.selectedResolution;
    std::vector<uint8_t> albedo, normal;
    bcn::BuildProceduralGameTextures(gApp.selectedPreset, texSize, albedo, normal);

    gApp.srvs[bcn::MODE_RAW] = CreateTexSRV(gApp.dev, DXGI_FORMAT_R8G8B8A8_UNORM, albedo.data(), texSize, (UINT)(texSize * 4));
    gApp.vramBytes[bcn::MODE_RAW] = albedo.size();

    auto uploadCompressed = [&](bcn::TexMode m, DXGI_FORMAT dxFmt, const std::vector<uint8_t>& src, int bpb) {
        if (!gApp.fmtSupported[m]) return;
        std::vector<uint8_t> enc = bcn::EncodeImageBCn(m, src, texSize, texSize);
        gApp.vramBytes[m] = enc.size();
        gApp.srvs[m] = CreateTexSRV(gApp.dev, dxFmt, enc.data(), texSize, (UINT)((texSize / 4) * bpb));
    };
    uploadCompressed(bcn::MODE_BC1, DXGI_FORMAT_BC1_UNORM, albedo, 8);
    uploadCompressed(bcn::MODE_BC3, DXGI_FORMAT_BC3_UNORM, albedo, 16);
    uploadCompressed(bcn::MODE_BC5, DXGI_FORMAT_BC5_UNORM, normal, 16);
    uploadCompressed(bcn::MODE_BC7, DXGI_FORMAT_BC7_UNORM, albedo, 16);
}

static void SetViewMode(AppViewState nextState) {
    gApp.viewState = nextState;
    for (HWND h : gApp.launcherCtrls) ShowWindow(h, nextState == STATE_LAUNCHER ? SW_SHOW : SW_HIDE);
    for (HWND h : gApp.benchCtrls) ShowWindow(h, nextState == STATE_BENCHMARK ? SW_SHOW : SW_HIDE);
    InvalidateRect(gApp.hwnd, nullptr, TRUE);
}

static void StartBenchmarkFromLauncher() {
    int resIdx = (int)SendMessageA(gApp.comboRes, CB_GETCURSEL, 0, 0);
    int preIdx = (int)SendMessageA(gApp.comboPreset, CB_GETCURSEL, 0, 0);
    int scpIdx = (int)SendMessageA(gApp.comboScope, CB_GETCURSEL, 0, 0);

    if (resIdx >= 0 && resIdx < 3) gApp.selectedResolution = bcn::kResolutions[resIdx];
    if (preIdx >= 0 && preIdx < bcn::PRESET_COUNT) gApp.selectedPreset = (bcn::TexPreset)preIdx;
    gApp.selectedScope = (scpIdx >= 0 && scpIdx <= bcn::MODE_INTERACTIVE_COUNT) ? scpIdx : 0;

    if (gApp.statusBanner) {
        SetWindowTextA(gApp.statusBanner, "Encoding BCn textures for benchmark... please wait.");
        UpdateWindow(gApp.hwnd);
    }

    BuildBenchmarkTexturesFromLauncherConfig();

    gApp.benchDone = false;
    gApp.benchRunning = true;
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) gApp.benchFps[i] = 0.0;

    if (gApp.selectedScope == 0) {
        gApp.benchStep = 0;
        gApp.activeMode = bcn::MODE_RAW;
    } else {
        bcn::TexMode target = (bcn::TexMode)(gApp.selectedScope - 1);
        if (!gApp.srvs[target]) target = bcn::MODE_RAW;
        gApp.benchStep = (int)target;
        gApp.activeMode = target;
    }

    gApp.benchFrames = 0;
    gApp.benchStepStart = NowMs();
    gApp.currentFps = 0.0;
    gApp.lastFrameMs = 0.0;

    if (gApp.statusBanner) SetWindowTextA(gApp.statusBanner, "Ready. Click Run Benchmark to begin GPU rendering.");
    SetViewMode(STATE_BENCHMARK);
    UpdateHudText();
}

static void ReturnToLauncher() {
    gApp.benchRunning = false;
    ReleaseBenchmarkTextures();
    SetViewMode(STATE_LAUNCHER);
}

static void RenderFrame(float dt) {
    if (!gApp.rtv || !gApp.dsv) return;
    RECT rc{};
    GetClientRect(gApp.hwnd, &rc);
    UINT w = (UINT)std::max(1L, rc.right - rc.left);
    UINT h = (UINT)std::max(1L, rc.bottom - rc.top - 64);

    D3D11_VIEWPORT vp{ 0.0f, 64.0f, (float)w, (float)h, 0.0f, 1.0f };
    gApp.ctx->RSSetViewports(1, &vp);
    gApp.ctx->OMSetRenderTargets(1, &gApp.rtv, gApp.dsv);

    const float clearCol[4] = { 0.043f, 0.055f, 0.078f, 1.0f };
    gApp.ctx->ClearRenderTargetView(gApp.rtv, clearCol);
    gApp.ctx->ClearDepthStencilView(gApp.dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

    gApp.angle += dt * 0.75f;
    float rx[16], ry[16], model[16], view[16], proj[16], mv[16], mvp[16];
    bcn::MatRotX(0.42f, rx);
    bcn::MatRotY(gApp.angle, ry);
    bcn::MatMul(ry, rx, model);
    bcn::MatTrans(0.0f, 0.0f, 3.6f, view);
    bcn::MatPerspLH(0.85f, (float)w / (float)h, 0.1f, 100.0f, proj);
    bcn::MatMul(model, view, mv);
    bcn::MatMul(mv, proj, mvp);

    FrameCB cb{};
    bcn::MatTranspose(mvp, cb.mvp);
    bcn::MatTranspose(model, cb.model);
    cb.lightDirMode[0] = 0.6f; cb.lightDirMode[1] = 0.8f; cb.lightDirMode[2] = -0.6f;
    cb.lightDirMode[3] = (gApp.activeMode == bcn::MODE_BC5) ? 1.0f : 0.0f;
    gApp.ctx->UpdateSubresource(gApp.cb, 0, nullptr, &cb, 0, 0);

    UINT stride = sizeof(Vertex), offset = 0;
    gApp.ctx->IASetInputLayout(gApp.il);
    gApp.ctx->IASetVertexBuffers(0, 1, &gApp.vb, &stride, &offset);
    gApp.ctx->IASetIndexBuffer(gApp.ib, DXGI_FORMAT_R16_UINT, 0);
    gApp.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    gApp.ctx->VSSetShader(gApp.vs, nullptr, 0);
    gApp.ctx->VSSetConstantBuffers(0, 1, &gApp.cb);
    gApp.ctx->PSSetShader(gApp.ps, nullptr, 0);
    gApp.ctx->PSSetConstantBuffers(0, 1, &gApp.cb);
    gApp.ctx->PSSetSamplers(0, 1, &gApp.samp);

    ID3D11ShaderResourceView* diffSrv = gApp.srvs[gApp.activeMode] ? gApp.srvs[gApp.activeMode] : gApp.srvs[bcn::MODE_RAW];
    ID3D11ShaderResourceView* normSrv = gApp.srvs[bcn::MODE_BC5] ? gApp.srvs[bcn::MODE_BC5] : gApp.srvs[bcn::MODE_RAW];
    ID3D11ShaderResourceView* pair[2] = { diffSrv, normSrv };
    gApp.ctx->PSSetShaderResources(0, 2, pair);

    gApp.ctx->DrawIndexed(36, 0, 0);
    gApp.sc->Present(0, 0);
}

static void PaintLauncherBackground(HWND hWnd) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hWnd, &ps);
    RECT rc{};
    GetClientRect(hWnd, &rc);

    FillRect(hdc, &rc, gApp.bgBrush);

    if (gApp.viewState == STATE_LAUNCHER) {
        SetBkMode(hdc, TRANSPARENT);
        auto drawCard = [&](int x, int y, int w, int h, const char* header) {
            RECT r{ x, y, x + w, y + h };
            FillRect(hdc, &r, gApp.cardBrush);
            HPEN pen = CreatePen(PS_SOLID, 1, RGB(42, 52, 71));
            HGDIOBJ oldP = SelectObject(hdc, pen);
            HGDIOBJ oldB = SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc, x, y, x + w, y + h);
            SelectObject(hdc, oldP);
            SelectObject(hdc, oldB);
            DeleteObject(pen);

            SelectObject(hdc, gApp.uiFont);
            SetTextColor(hdc, RGB(245, 158, 11));
            RECT hr{ x + 16, y + 12, x + w - 16, y + 34 };
            DrawTextA(hdc, header, -1, &hr, DT_LEFT | DT_SINGLELINE);
        };

        // Header Banner
        SelectObject(hdc, gApp.titleFont);
        SetTextColor(hdc, RGB(241, 245, 249));
        RECT tr{ 28, 22, rc.right - 28, 56 };
#if defined(_WIN64) || defined(__x86_64__)
        DrawTextA(hdc, "BCn Bench  (Windows x64 Direct3D 11 Launcher)", -1, &tr, DT_LEFT | DT_SINGLELINE);
#else
        DrawTextA(hdc, "BCn Bench  (Windows x32 Direct3D 11 Launcher)", -1, &tr, DT_LEFT | DT_SINGLELINE);
#endif

        SelectObject(hdc, gApp.uiFont);
        SetTextColor(hdc, RGB(148, 163, 184));
        RECT subr{ 28, 56, rc.right - 28, 78 };
        DrawTextA(hdc, "Verify GPU BC1-BC7 support and configure test parameters before launching the 3D renderer.", -1, &subr, DT_LEFT | DT_SINGLELINE);

        int cardW = std::max(400, (int)(rc.right - 84) / 2);
        int leftX = 28;
        int rightX = leftX + cardW + 28;

        // Card 1: Detected GPU
        drawCard(leftX, 94, cardW, 180, "DETECTED GPU ADAPTER");
        SelectObject(hdc, gApp.monoFont);
        SetTextColor(hdc, RGB(226, 232, 240));
        char gpuLines[512];
        std::snprintf(gpuLines, sizeof(gpuLines),
            "Adapter        : %s\n"
            "Vendor / Dev   : 0x%04X / 0x%04X\n"
            "Dedicated VRAM : %llu MB\n"
            "D3D Feature Lvl: 0x%X",
            gApp.gpuName.c_str(), gApp.vendorId, gApp.deviceId,
            gApp.dedicatedVramMB, (unsigned)gApp.featureLevel);
        RECT gr{ leftX + 16, 134, leftX + cardW - 16, 260 };
        DrawTextA(hdc, gpuLines, -1, &gr, DT_LEFT | DT_WORDBREAK);

        // Card 2: BC1-BC7 Capability Matrix
        drawCard(rightX, 94, cardW, 180, "DXGI HARDWARE BC1-BC7 SUPPORT");
        struct FmtRow { const char* name; bool ok; };
        FmtRow rows[6] = {
            { "BC1 (DXT1 Color)",       gApp.fmtSupported[bcn::MODE_BC1] },
            { "BC3 (DXT5 Alpha)",       gApp.fmtSupported[bcn::MODE_BC3] },
            { "BC4 (RGTC1 Single)",     gApp.bc4Supported },
            { "BC5 (RGTC2 Normal)",     gApp.fmtSupported[bcn::MODE_BC5] },
            { "BC6H (HDR Float)",       gApp.bc6Supported },
            { "BC7 (BPTC High Qual.)",  gApp.fmtSupported[bcn::MODE_BC7] }
        };
        SelectObject(hdc, gApp.monoFont);
        for (int i = 0; i < 6; i++) {
            int ry = 132 + i * 21;
            SetTextColor(hdc, RGB(203, 213, 225));
            RECT nr{ rightX + 16, ry, rightX + cardW - 125, ry + 20 };
            DrawTextA(hdc, rows[i].name, -1, &nr, DT_LEFT | DT_SINGLELINE);

            SetTextColor(hdc, rows[i].ok ? RGB(52, 211, 153) : RGB(248, 113, 113));
            RECT sr{ rightX + cardW - 120, ry, rightX + cardW - 16, ry + 20 };
            DrawTextA(hdc, rows[i].ok ? "SUPPORTED" : "UNAVAILABLE", -1, &sr, DT_RIGHT | DT_SINGLELINE);
        }

        // Card 3: Benchmark Options (controls live inside this region)
        drawCard(leftX, 294, rc.right - 56, 200, "BENCHMARK TEST OPTIONS");
        SelectObject(hdc, gApp.uiFont);
        SetTextColor(hdc, RGB(148, 163, 184));
        RECT l1{ leftX + 20, 340, leftX + 240, 362 };
        DrawTextA(hdc, "Texture Resolution", -1, &l1, DT_LEFT | DT_SINGLELINE);
        RECT l2{ leftX + 270, 340, leftX + 540, 362 };
        DrawTextA(hdc, "Material Preset", -1, &l2, DT_LEFT | DT_SINGLELINE);
        RECT l3{ leftX + 560, 340, rc.right - 48, 362 };
        DrawTextA(hdc, "Target Format Scope", -1, &l3, DT_LEFT | DT_SINGLELINE);
    }

    EndPaint(hWnd, &ps);
}

static void CreateUIControls(HWND hWnd, HINSTANCE hInst) {
    gApp.uiFont = CreateFontA(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    gApp.titleFont = CreateFontA(24, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    gApp.monoFont = CreateFontA(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH, "Consolas");
    gApp.bgBrush = CreateSolidBrush(RGB(11, 14, 20));
    gApp.cardBrush = CreateSolidBrush(RGB(19, 24, 34));

    // --- Launcher Controls ---
    gApp.comboRes = CreateWindowA("COMBOBOX", "", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL,
        48, 366, 220, 160, hWnd, (HMENU)(intptr_t)ID_COMBO_RES, hInst, nullptr);
    SendMessageA(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)"256 x 256 px");
    SendMessageA(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)"512 x 512 px");
    SendMessageA(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)"1024 x 1024 px");
    SendMessageA(gApp.comboRes, CB_SETCURSEL, 0, 0);

    gApp.comboPreset = CreateWindowA("COMBOBOX", "", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL,
        298, 366, 260, 160, hWnd, (HMENU)(intptr_t)ID_COMBO_PRESET, hInst, nullptr);
    for (int i = 0; i < bcn::PRESET_COUNT; i++) {
        SendMessageA(gApp.comboPreset, CB_ADDSTRING, 0, (LPARAM)bcn::kPresetNames[i]);
    }
    SendMessageA(gApp.comboPreset, CB_SETCURSEL, 0, 0);

    gApp.comboScope = CreateWindowA("COMBOBOX", "", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL,
        588, 366, 260, 200, hWnd, (HMENU)(intptr_t)ID_COMBO_SCOPE, hInst, nullptr);
    SendMessageA(gApp.comboScope, CB_ADDSTRING, 0, (LPARAM)"All Formats (RGBA8 + BC1-BC7)");
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
        SendMessageA(gApp.comboScope, CB_ADDSTRING, 0, (LPARAM)bcn::kModeNames[i]);
    }
    SendMessageA(gApp.comboScope, CB_SETCURSEL, 0, 0);

    gApp.btnLaunchRun = CreateWindowA("BUTTON", "Run Benchmark", WS_CHILD | BS_DEFPUSHBUTTON,
        48, 424, 190, 42, hWnd, (HMENU)(intptr_t)ID_LAUNCH_RUN, hInst, nullptr);
    gApp.btnLaunchVerify = CreateWindowA("BUTTON", "Run Verification", WS_CHILD | BS_PUSHBUTTON,
        252, 424, 190, 42, hWnd, (HMENU)(intptr_t)ID_LAUNCH_VERIFY, hInst, nullptr);
    gApp.btnLaunchSave = CreateWindowA("BUTTON", "Save Probe Report (.txt)", WS_CHILD | BS_PUSHBUTTON,
        456, 424, 210, 42, hWnd, (HMENU)(intptr_t)ID_LAUNCH_SAVE, hInst, nullptr);
    gApp.statusBanner = CreateWindowA("STATIC", "Idle — 3D renderer will not start until you click Run Benchmark or Run Verification.",
        WS_CHILD, 28, 514, 900, 24, hWnd, nullptr, hInst, nullptr);

    gApp.launcherCtrls = {
        gApp.comboRes, gApp.comboPreset, gApp.comboScope,
        gApp.btnLaunchRun, gApp.btnLaunchVerify, gApp.btnLaunchSave, gApp.statusBanner
    };
    for (HWND h : gApp.launcherCtrls) SendMessageA(h, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    // --- Benchmark Toolbar Controls ---
    struct BtnSpec { int id; const char* text; int w; };
    const BtnSpec bspecs[8] = {
        { ID_BTN_BACK,  "< Launcher",    100 },
        { ID_BTN_RAW,   "1: RGBA8",      82 },
        { ID_BTN_BC1,   "2: BC1",        76 },
        { ID_BTN_BC3,   "3: BC3",        76 },
        { ID_BTN_BC5,   "4: BC5",        76 },
        { ID_BTN_BC7,   "5: BC7",        76 },
        { ID_BTN_RERUN, "Re-Run Sweep",  112 },
        { ID_BTN_SAVE,  "Save Report",   105 }
    };
    int xPos = 8;
    for (int i = 0; i < 8; i++) {
        HWND b = CreateWindowA("BUTTON", bspecs[i].text, WS_CHILD | BS_PUSHBUTTON,
            xPos, 6, bspecs[i].w, 26, hWnd, (HMENU)(intptr_t)bspecs[i].id, hInst, nullptr);
        SendMessageA(b, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);
        gApp.benchCtrls.push_back(b);
        xPos += bspecs[i].w + 6;
    }
    gApp.hudLabel = CreateWindowA("STATIC", "Initializing...", WS_CHILD,
        8, 38, 940, 20, hWnd, nullptr, hInst, nullptr);
    SendMessageA(gApp.hudLabel, WM_SETFONT, (WPARAM)gApp.monoFont, TRUE);
    gApp.benchCtrls.push_back(gApp.hudLabel);

    SetViewMode(STATE_LAUNCHER);
}

static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            PaintLauncherBackground(hWnd);
            return 0;
        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, RGB(148, 163, 184));
            SetBkColor(hdc, RGB(11, 14, 20));
            return (LRESULT)gApp.bgBrush;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == ID_LAUNCH_RUN) {
                StartBenchmarkFromLauncher();
            } else if (id == ID_LAUNCH_VERIFY) {
                RunVerificationFromLauncher();
            } else if (id == ID_LAUNCH_SAVE || id == ID_BTN_SAVE) {
                SaveReport();
            } else if (id == ID_BTN_BACK) {
                ReturnToLauncher();
            } else if (id >= ID_BTN_RAW && id <= ID_BTN_BC7 && gApp.viewState == STATE_BENCHMARK && !gApp.benchRunning) {
                bcn::TexMode m = (bcn::TexMode)(id - ID_BTN_RAW);
                if (gApp.srvs[m]) gApp.activeMode = m;
                UpdateHudText();
            } else if (id == ID_BTN_RERUN && gApp.viewState == STATE_BENCHMARK) {
                gApp.benchRunning = true;
                gApp.benchDone = false;
                gApp.benchStep = 0;
                gApp.benchFrames = 0;
                gApp.benchStepStart = NowMs();
                gApp.activeMode = bcn::MODE_RAW;
                for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) gApp.benchFps[i] = 0.0;
                UpdateHudText();
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                if (gApp.viewState == STATE_BENCHMARK) ReturnToLauncher();
                else PostQuitMessage(0);
            } else if (wp == VK_RETURN && gApp.viewState == STATE_LAUNCHER) {
                StartBenchmarkFromLauncher();
            } else if (wp == 'S') {
                SaveReport();
            } else if (gApp.viewState == STATE_BENCHMARK) {
                if (wp >= '1' && wp <= '5' && !gApp.benchRunning) {
                    bcn::TexMode m = (bcn::TexMode)(wp - '1');
                    if (gApp.srvs[m]) gApp.activeMode = m;
                    UpdateHudText();
                } else if (wp == 'B') {
                    SendMessageA(hWnd, WM_COMMAND, ID_BTN_RERUN, 0);
                }
            }
            return 0;
        case WM_SIZE:
            if (gApp.sc && wp != SIZE_MINIMIZED) {
                int cw = LOWORD(lp);
                int ch = HIWORD(lp);
                CreateRenderTargets((UINT)cw, (UINT)std::max(1, ch - 64));
                if (gApp.hudLabel) MoveWindow(gApp.hudLabel, 8, 38, std::max(200, cw - 16), 20, TRUE);
                if (gApp.statusBanner) MoveWindow(gApp.statusBanner, 28, 514, std::max(300, cw - 56), 24, TRUE);
                InvalidateRect(hWnd, nullptr, TRUE);
            }
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcA(hWnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    bcn::Options cliOpt = bcn::ParseOptions(__argc, __argv);
    if (cliOpt.error != nullptr) {
        MessageBoxA(nullptr, cliOpt.error, "BCn Bench CLI Error", MB_OK | MB_ICONERROR);
        ExitProcess(2);
    }
    if (cliOpt.verify) {
        D3D_FEATURE_LEVEL reqLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        ID3D11Device* offDev = nullptr;
        ID3D11DeviceContext* offCtx = nullptr;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
            reqLevels, 3, D3D11_SDK_VERSION, &offDev, &fl, &offCtx))) {
            ExitProcess(2);
        }
        int exitCode = bcn::RunVerification(offDev, offCtx, cliOpt, "BCnBench_RESULT.txt");
        offCtx->Release();
        offDev->Release();
        ExitProcess((UINT)exitCode);
    }

    WNDCLASSA wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = "BCnBenchWindowClass";
    RegisterClassA(&wc);

    gApp.hwnd = CreateWindowA(wc.lpszClassName, "BCn Bench - Direct3D 11 GPU Launcher & Benchmark",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 980, 640, nullptr, nullptr, hInst, nullptr);

    if (!InitD3D11DeviceAndPipeline(gApp.hwnd)) {
        MessageBoxA(gApp.hwnd,
            "Failed to initialize Direct3D 11 device or shader compiler.\nEnsure DXVK or WineD3D / DirectX 11 is available.",
            "BCn Bench", MB_OK | MB_ICONERROR);
        return 1;
    }

    CreateUIControls(gApp.hwnd, hInst);
    ShowWindow(gApp.hwnd, nCmdShow);

    MSG msg{};
    double lastTime = NowMs();
    double fpsTimer = lastTime;
    int fpsFrames = 0;

    while (true) {
        if (gApp.viewState == STATE_LAUNCHER) {
            // Idle cleanly in Launcher mode until user interacts or clicks Run Benchmark
            BOOL r = GetMessageA(&msg, nullptr, 0, 0);
            if (r <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
            lastTime = NowMs();
            fpsTimer = lastTime;
            fpsFrames = 0;
            continue;
        }

        if (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) break;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        } else {
            double now = NowMs();
            float dt = (float)std::max(0.0001, (now - lastTime) / 1000.0);
            gApp.lastFrameMs = now - lastTime;
            lastTime = now;

            RenderFrame(dt);
            fpsFrames++;

            if (gApp.benchRunning) {
                gApp.benchFrames++;
                if (now - gApp.benchStepStart >= 1200.0 && gApp.benchFrames >= 10) {
                    gApp.benchFps[gApp.benchStep] = (double)gApp.benchFrames * 1000.0 / (now - gApp.benchStepStart);

                    if (gApp.selectedScope != 0) {
                        // Single-format benchmark complete; keep rendering live preview
                        gApp.benchRunning = false;
                        gApp.benchDone = true;
                        UpdateHudText();
                        char summary[512];
                        std::snprintf(summary, sizeof(summary),
                            "Benchmark Complete (%s)\nPreset: %s (%dx%d)\n\n%s: %.1f FPS",
                            gApp.gpuName.c_str(),
                            bcn::kPresetNames[gApp.selectedPreset],
                            gApp.selectedResolution, gApp.selectedResolution,
                            bcn::kModeNames[gApp.benchStep], gApp.benchFps[gApp.benchStep]);
                        MessageBoxA(gApp.hwnd, summary, "BCn Bench Results", MB_OK | MB_ICONINFORMATION);
                    } else {
                        gApp.benchStep++;
                        while (gApp.benchStep < bcn::MODE_INTERACTIVE_COUNT && !gApp.srvs[gApp.benchStep]) {
                            gApp.benchFps[gApp.benchStep] = 0.0;
                            gApp.benchStep++;
                        }
                        if (gApp.benchStep >= bcn::MODE_INTERACTIVE_COUNT) {
                            gApp.benchRunning = false;
                            gApp.benchDone = true;
                            UpdateHudText();
                            char summary[512];
                            std::snprintf(summary, sizeof(summary),
                                "Benchmark Complete (%s)\nPreset: %s (%dx%d)\n\nRGBA8: %.1f FPS\nBC1: %.1f FPS\nBC3: %.1f FPS\nBC5: %.1f FPS\nBC7: %.1f FPS",
                                gApp.gpuName.c_str(),
                                bcn::kPresetNames[gApp.selectedPreset],
                                gApp.selectedResolution, gApp.selectedResolution,
                                gApp.benchFps[0], gApp.benchFps[1], gApp.benchFps[2], gApp.benchFps[3], gApp.benchFps[4]);
                            MessageBoxA(gApp.hwnd, summary, "BCn Bench Results", MB_OK | MB_ICONINFORMATION);
                        } else {
                            gApp.activeMode = (bcn::TexMode)gApp.benchStep;
                            gApp.benchFrames = 0;
                            gApp.benchStepStart = now;
                            UpdateHudText();
                        }
                    }
                }
            }

            if (now - fpsTimer >= 400.0) {
                gApp.currentFps = (double)fpsFrames * 1000.0 / (now - fpsTimer);
                fpsFrames = 0;
                fpsTimer = now;
                UpdateHudText();
            }
        }
    }

    ReleaseBenchmarkTextures();
    if (gApp.samp) gApp.samp->Release();
    if (gApp.cb) gApp.cb->Release();
    if (gApp.ib) gApp.ib->Release();
    if (gApp.vb) gApp.vb->Release();
    if (gApp.il) gApp.il->Release();
    if (gApp.ps) gApp.ps->Release();
    if (gApp.vs) gApp.vs->Release();
    if (gApp.dsv) gApp.dsv->Release();
    if (gApp.rtv) gApp.rtv->Release();
    if (gApp.sc) gApp.sc->Release();
    if (gApp.ctx) gApp.ctx->Release();
    if (gApp.dev) gApp.dev->Release();
    if (gApp.uiFont) DeleteObject(gApp.uiFont);
    if (gApp.titleFont) DeleteObject(gApp.titleFont);
    if (gApp.monoFont) DeleteObject(gApp.monoFont);
    if (gApp.bgBrush) DeleteObject(gApp.bgBrush);
    if (gApp.cardBrush) DeleteObject(gApp.cardBrush);
    return 0;
}
