// BCnBench.cpp — Classic Light Win32 Launcher & Unified Direct3D 9 / 11 / 12 Benchmark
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
#include "bcn_diag.hpp"
#include "bcn_dx9.hpp"
#include "bcn_dx12.hpp"
#include "bcn_options.hpp"

#ifndef D3D_FEATURE_LEVEL_11_1
#define D3D_FEATURE_LEVEL_11_1 ((D3D_FEATURE_LEVEL)0xb100)
#endif

static const char* kDx11HlslSource = R"(
cbuffer FrameCB : register(b0) {
    float4x4 mvp;
    float4x4 model;
    float4 lightDirMode;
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

struct Dx11Vertex {
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;
    float u, v;
};

struct Dx11FrameCB {
    float mvp[16];
    float model[16];
    float lightDirMode[4];
};

static bool CheckDxgiSupport(ID3D11Device* dev, DXGI_FORMAT fmt, UINT* outSup = nullptr) {
    UINT sup = 0;
    if (FAILED(dev->CheckFormatSupport(fmt, &sup))) {
        if (outSup) *outSup = 0;
        return false;
    }
    if (outSup) *outSup = sup;
    return (sup & D3D11_FORMAT_SUPPORT_TEXTURE2D) && (sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE);
}

static const char* FeatureLevelStr11(D3D_FEATURE_LEVEL fl) {
    switch (fl) {
        case D3D_FEATURE_LEVEL_11_1: return "11.1";
        case D3D_FEATURE_LEVEL_11_0: return "11.0";
        case D3D_FEATURE_LEVEL_10_1: return "10.1";
        case D3D_FEATURE_LEVEL_10_0: return "10.0";
        default: return "11.0";
    }
}

static void ProbeCapabilitiesDx11(bcn::ApiCapabilities* out) {
    if (!out) return;
    *out = bcn::ApiCapabilities{};
    out->probed = true;

    D3D_FEATURE_LEVEL reqLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                 reqLevels, 3, D3D11_SDK_VERSION, &dev, &fl, &ctx)) || !dev) {
        out->available = false;
        out->unavailableReason = "D3D11CreateDevice failed (ensure DXVK or DirectX 11 is available)";
        out->apiDetail = "Direct3D 11 unavailable";
        out->capsClipboardReport = "Direct3D 11 unavailable (D3D11CreateDevice failed)\r\n";
        return;
    }

    IDXGIDevice* dxgiDev = nullptr;
    IDXGIAdapter* adapter = nullptr;
    if (SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev)) &&
        SUCCEEDED(dxgiDev->GetAdapter(&adapter))) {
        DXGI_ADAPTER_DESC desc{};
        if (SUCCEEDED(adapter->GetDesc(&desc))) {
            char name[128];
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name), nullptr, nullptr);
            out->gpuName = name;
            out->vendorId = desc.VendorId;
            out->deviceId = desc.DeviceId;
            out->vramMB = (unsigned long long)(desc.DedicatedVideoMemory / (1024ULL * 1024ULL));
        }
        adapter->Release();
        dxgiDev->Release();
    } else if (dxgiDev) {
        dxgiDev->Release();
    }

    char det[128];
    std::snprintf(det, sizeof(det), "Direct3D 11 (FL %s, VRAM %llu MB)", FeatureLevelStr11(fl), out->vramMB);
    out->apiDetail = det;

    auto setFam = [&](bcn::DiagFamily df, DXGI_FORMAT fmt) {
        UINT sup = 0;
        out->fmtSupported[df] = CheckDxgiSupport(dev, fmt, &sup);
        out->fmtMask[df] = (unsigned int)sup;
        char lbl[24];
        std::snprintf(lbl, sizeof(lbl), "0x%08X", (unsigned)sup);
        out->fmtCapsLabel[df] = lbl;
    };
    setFam(bcn::DIAG_BC1,  DXGI_FORMAT_BC1_UNORM);
    setFam(bcn::DIAG_BC2,  DXGI_FORMAT_BC2_UNORM);
    setFam(bcn::DIAG_BC3,  DXGI_FORMAT_BC3_UNORM);
    setFam(bcn::DIAG_BC4,  DXGI_FORMAT_BC4_UNORM);
    setFam(bcn::DIAG_BC5,  DXGI_FORMAT_BC5_UNORM);
    setFam(bcn::DIAG_BC6H, DXGI_FORMAT_BC6H_UF16);
    setFam(bcn::DIAG_BC7,  DXGI_FORMAT_BC7_UNORM);

    auto rtSup = [&](DXGI_FORMAT rtf) -> bool {
        UINT sup = 0;
        CheckDxgiSupport(dev, rtf, &sup);
        return (sup & D3D11_FORMAT_SUPPORT_RENDER_TARGET) != 0;
    };

    std::string rep;
    char hdrBuf[512];
    std::snprintf(hdrBuf, sizeof(hdrBuf),
        "=== %s Hardware Capability Dump ===\r\n"
        "API        : %s\r\n"
        "Adapter    : %s\r\n"
        "Vendor/Dev : 0x%04X / 0x%04X\r\n"
        "VRAM       : %llu MB\r\n"
        "RT Support : R32G32B32A32F=%s | R16G16B16A16F=%s | R8G8B8A8=%s\r\n\r\n"
        "DXGI Format    | SupportMask | Flags\r\n"
        "---------------+-------------+-------------------------------\r\n",
        bcn::VariantAppTitle(), det, out->gpuName.c_str(), out->vendorId, out->deviceId, out->vramMB,
        rtSup(DXGI_FORMAT_R32G32B32A32_FLOAT) ? "YES" : "NO",
        rtSup(DXGI_FORMAT_R16G16B16A16_FLOAT) ? "YES" : "NO",
        rtSup(DXGI_FORMAT_R8G8B8A8_UNORM) ? "YES" : "NO");
    rep += hdrBuf;

    struct Fmt14 { const char* name; DXGI_FORMAT fmt; };
    const Fmt14 k14[14] = {
        { "BC1_UNORM",  DXGI_FORMAT_BC1_UNORM },
        { "BC1_SRGB",   DXGI_FORMAT_BC1_UNORM_SRGB },
        { "BC2_UNORM",  DXGI_FORMAT_BC2_UNORM },
        { "BC2_SRGB",   DXGI_FORMAT_BC2_UNORM_SRGB },
        { "BC3_UNORM",  DXGI_FORMAT_BC3_UNORM },
        { "BC3_SRGB",   DXGI_FORMAT_BC3_UNORM_SRGB },
        { "BC4_UNORM",  DXGI_FORMAT_BC4_UNORM },
        { "BC4_SNORM",  DXGI_FORMAT_BC4_SNORM },
        { "BC5_UNORM",  DXGI_FORMAT_BC5_UNORM },
        { "BC5_SNORM",  DXGI_FORMAT_BC5_SNORM },
        { "BC6H_UF16",  DXGI_FORMAT_BC6H_UF16 },
        { "BC6H_SF16",  DXGI_FORMAT_BC6H_SF16 },
        { "BC7_UNORM",  DXGI_FORMAT_BC7_UNORM },
        { "BC7_SRGB",   DXGI_FORMAT_BC7_UNORM_SRGB },
    };
    for (const auto& f : k14) {
        UINT s = 0;
        bool ok = CheckDxgiSupport(dev, f.fmt, &s);
        char lineBuf[256];
        std::snprintf(lineBuf, sizeof(lineBuf),
            "%-14s | 0x%08X  | TEX2D=%d TEX3D=%d SAMPLE=%d SUP=%d\r\n",
            f.name, (unsigned)s,
            (s & D3D11_FORMAT_SUPPORT_TEXTURE2D) ? 1 : 0,
            (s & D3D11_FORMAT_SUPPORT_TEXTURE3D) ? 1 : 0,
            (s & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) ? 1 : 0,
            ok ? 1 : 0);
        rep += lineBuf;
    }
    out->capsClipboardReport = rep;
    out->available = true;

    ctx->Release();
    dev->Release();
}

struct Dx11BenchContext {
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
    ID3D11ShaderResourceView* srvs[bcn::MODE_INTERACTIVE_COUNT]{};
    size_t vramBytes[bcn::MODE_INTERACTIVE_COUNT]{};
    int width = 1;
    int height = 1;

    void CreateTargets(UINT w, UINT h) {
        if (!sc || !dev) return;
        if (rtv) { rtv->Release(); rtv = nullptr; }
        if (dsv) { dsv->Release(); dsv = nullptr; }
        w = std::max(1u, w);
        h = std::max(1u, h);
        width = (int)w;
        height = (int)h;
        sc->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);

        ID3D11Texture2D* back = nullptr;
        if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back))) {
            dev->CreateRenderTargetView(back, nullptr, &rtv);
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
        if (SUCCEEDED(dev->CreateTexture2D(&dd, nullptr, &depth))) {
            dev->CreateDepthStencilView(depth, nullptr, &dsv);
            depth->Release();
        }
    }

    ID3D11ShaderResourceView* CreateTexSRV(DXGI_FORMAT fmt, const uint8_t* data, int size, UINT pitch) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = (UINT)size;
        td.Height = (UINT)size;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = fmt;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sd{ data, pitch, 0 };
        ID3D11Texture2D* tex = nullptr;
        if (FAILED(dev->CreateTexture2D(&td, &sd, &tex))) return nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        dev->CreateShaderResourceView(tex, nullptr, &srv);
        tex->Release();
        return srv;
    }

    bool Init(HWND renderHwnd, int w, int h, bcn::TexPreset preset, int resolution,
              const bcn::ApiCapabilities& caps, std::string* errOut, bcn::ShaderDiagLog* diagOut = nullptr) {
        Shutdown();
        bcn::ShaderDiagLog localDiag;
        bcn::ShaderDiagLog* diag = diagOut ? diagOut : &localDiag;
        diag->Clear();

        width = std::max(1, w);
        height = std::max(1, h);

        DXGI_SWAP_CHAIN_DESC scd{};
        scd.BufferCount = 2;
        scd.BufferDesc.Width = (UINT)width;
        scd.BufferDesc.Height = (UINT)height;
        scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.OutputWindow = renderHwnd;
        scd.SampleDesc.Count = 1;
        scd.Windowed = TRUE;

        D3D_FEATURE_LEVEL reqLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
        D3D_FEATURE_LEVEL fl{};
        HRESULT hrDev = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
            reqLevels, 3, D3D11_SDK_VERSION, &scd, &sc, &dev, &fl, &ctx);
        if (FAILED(hrDev) || !dev || !ctx || !sc) {
            diag->Record("dx11", "bench_create_device_sc", "HAL", (uint32_t)hrDev, "none",
                         "Failed to initialize Direct3D 11 swapchain on viewport");
            if (errOut) *errOut = diag->BuildErrorSummary();
            Shutdown();
            return false;
        }
        std::string capsStr = std::string("fl=") + FeatureLevelStr11(fl);
        CreateTargets((UINT)width, (UINT)height);
        if (!rtv || !dsv) {
            diag->Record("dx11", "bench_create_targets", "RTV/DSV", (uint32_t)E_FAIL, capsStr,
                         "Failed to create swapchain RTV/DSV");
            if (errOut) *errOut = diag->BuildErrorSummary();
            Shutdown();
            return false;
        }

        typedef HRESULT(WINAPI* PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*,
            ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
        HMODULE hComp = LoadLibraryA("d3dcompiler_47.dll");
        if (!hComp) hComp = LoadLibraryA("d3dcompiler_43.dll");
        PFN_D3DCompile pCompile = hComp ? reinterpret_cast<PFN_D3DCompile>(GetProcAddress(hComp, "D3DCompile")) : nullptr;
        if (!pCompile) {
            diag->Record("dx11", "d3dcompiler_load", "D3DCompile", (uint32_t)E_FAIL, capsStr, "d3dcompiler_47.dll not found");
            if (errOut) *errOut = diag->BuildErrorSummary();
            Shutdown();
            return false;
        }

        auto blobMsg = [](ID3DBlob* b) -> std::string {
            if (!b || !b->GetBufferPointer() || b->GetBufferSize() == 0) return "";
            return std::string(static_cast<const char*>(b->GetBufferPointer()), b->GetBufferSize());
        };

        ID3DBlob* vsBlob = nullptr;
        ID3DBlob* psBlob = nullptr;
        ID3DBlob* errBlob = nullptr;
        HRESULT hrVsC = pCompile(kDx11HlslSource, std::strlen(kDx11HlslSource), nullptr, nullptr, nullptr,
                                 "VSMain", "vs_4_0", 0, 0, &vsBlob, &errBlob);
        diag->Record("dx11", "bench_compile_vs", "vs_4_0", (uint32_t)hrVsC, capsStr, blobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }

        HRESULT hrPsC = pCompile(kDx11HlslSource, std::strlen(kDx11HlslSource), nullptr, nullptr, nullptr,
                                 "PSMain", "ps_4_0", 0, 0, &psBlob, &errBlob);
        diag->Record("dx11", "bench_compile_ps", "ps_4_0", (uint32_t)hrPsC, capsStr, blobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }

        if (FAILED(hrVsC) || !vsBlob || FAILED(hrPsC) || !psBlob) {
            if (vsBlob) vsBlob->Release();
            if (psBlob) psBlob->Release();
            if (errOut) *errOut = diag->BuildErrorSummary();
            Shutdown();
            return false;
        }

        HRESULT hrVs = dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs);
        diag->Record("dx11", "bench_create_vs", "vs_4_0", (uint32_t)hrVs, capsStr, FAILED(hrVs) ? "CreateVertexShader failed" : "");
        HRESULT hrPs = dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps);
        diag->Record("dx11", "bench_create_ps", "ps_4_0", (uint32_t)hrPs, capsStr, FAILED(hrPs) ? "CreatePixelShader failed" : "");
        D3D11_INPUT_ELEMENT_DESC ied[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TANGENT",  0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        HRESULT hrIl = dev->CreateInputLayout(ied, 4, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &il);
        diag->Record("dx11", "bench_create_il", "cube", (uint32_t)hrIl, capsStr, FAILED(hrIl) ? "CreateInputLayout failed" : "");
        vsBlob->Release();
        psBlob->Release();

        if (FAILED(hrVs) || !vs || FAILED(hrPs) || !ps || FAILED(hrIl) || !il) {
            if (errOut) *errOut = diag->BuildErrorSummary();
            Shutdown();
            return false;
        }

        const Dx11Vertex verts[] = {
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
        HRESULT hrVb = dev->CreateBuffer(&vbd, &vsd, &vb);

        D3D11_BUFFER_DESC ibd{ sizeof(inds), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0 };
        D3D11_SUBRESOURCE_DATA isd{ inds, 0, 0 };
        HRESULT hrIb = dev->CreateBuffer(&ibd, &isd, &ib);

        D3D11_BUFFER_DESC cbd{ sizeof(Dx11FrameCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
        HRESULT hrCb = dev->CreateBuffer(&cbd, nullptr, &cb);

        D3D11_SAMPLER_DESC smd{};
        smd.Filter = D3D11_FILTER_ANISOTROPIC;
        smd.MaxAnisotropy = 8;
        smd.AddressU = smd.AddressV = smd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        smd.MaxLOD = D3D11_FLOAT32_MAX;
        HRESULT hrSm = dev->CreateSamplerState(&smd, &samp);

        if (FAILED(hrVb) || FAILED(hrIb) || FAILED(hrCb) || FAILED(hrSm) || !vb || !ib || !cb || !samp) {
            diag->Record("dx11", "bench_create_buffers", "VB/IB/CB/Samp",
                         (uint32_t)(FAILED(hrVb) ? hrVb : (FAILED(hrIb) ? hrIb : (FAILED(hrCb) ? hrCb : hrSm))),
                         capsStr, "Failed to create benchmark buffer/sampler state");
            if (errOut) *errOut = diag->BuildErrorSummary();
            Shutdown();
            return false;
        }

        if (!BuildTextures(preset, resolution, caps)) {
            if (errOut) *errOut = "Failed to build Direct3D 11 baseline RGBA8 texture";
            Shutdown();
            return false;
        }
        return true;
    }

    bool BuildTextures(bcn::TexPreset preset, int resolution, const bcn::ApiCapabilities& caps) {
        for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
            if (srvs[i]) { srvs[i]->Release(); srvs[i] = nullptr; }
            vramBytes[i] = 0;
        }
        std::vector<uint8_t> albedo, normal;
        bcn::BuildProceduralGameTextures(preset, resolution, albedo, normal);

        srvs[bcn::MODE_RAW] = CreateTexSRV(DXGI_FORMAT_R8G8B8A8_UNORM, albedo.data(), resolution, (UINT)(resolution * 4));
        vramBytes[bcn::MODE_RAW] = albedo.size();

        auto uploadBC = [&](bcn::TexMode m, DXGI_FORMAT fmt, bool sup, const std::vector<uint8_t>& src, int bpb) {
            if (!sup) return;
            std::vector<uint8_t> enc = bcn::EncodeImageBCn(m, src, resolution, resolution);
            vramBytes[m] = enc.size();
            srvs[m] = CreateTexSRV(fmt, enc.data(), resolution, (UINT)((resolution / 4) * bpb));
        };
        uploadBC(bcn::MODE_BC1, DXGI_FORMAT_BC1_UNORM, caps.fmtSupported[bcn::DIAG_BC1], albedo, 8);
        uploadBC(bcn::MODE_BC3, DXGI_FORMAT_BC3_UNORM, caps.fmtSupported[bcn::DIAG_BC3], albedo, 16);
        uploadBC(bcn::MODE_BC5, DXGI_FORMAT_BC5_UNORM, caps.fmtSupported[bcn::DIAG_BC5], normal, 16);
        uploadBC(bcn::MODE_BC7, DXGI_FORMAT_BC7_UNORM, caps.fmtSupported[bcn::DIAG_BC7], albedo, 16);
        return srvs[bcn::MODE_RAW] != nullptr;
    }

    bool HasMode(bcn::TexMode m) const {
        if (m < 0 || m >= bcn::MODE_INTERACTIVE_COUNT) return false;
        return srvs[m] != nullptr;
    }

    size_t ModeVramBytes(bcn::TexMode m) const {
        if (m < 0 || m >= bcn::MODE_INTERACTIVE_COUNT) return 0;
        return vramBytes[m];
    }

    void Resize(int w, int h) {
        if (w < 1 || h < 1 || !sc) return;
        if (width == w && height == h) return;
        CreateTargets((UINT)w, (UINT)h);
    }

    void RenderFrame(float /*dt*/, float angle, bcn::TexMode activeMode) {
        if (!rtv || !dsv || !ctx || !sc) return;
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);
        ctx->OMSetRenderTargets(1, &rtv, dsv);

        const float clearCol[4] = { 0.043f, 0.055f, 0.078f, 1.0f };
        ctx->ClearRenderTargetView(rtv, clearCol);
        ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

        float rx[16], ry[16], model[16], view[16], proj[16], mv[16], mvp[16];
        bcn::MatRotX(0.42f, rx);
        bcn::MatRotY(angle, ry);
        bcn::MatMul(ry, rx, model);
        bcn::MatTrans(0.0f, 0.0f, 3.6f, view);
        bcn::MatPerspLH(0.85f, (float)width / (float)std::max(1, height), 0.1f, 100.0f, proj);
        bcn::MatMul(model, view, mv);
        bcn::MatMul(mv, proj, mvp);

        Dx11FrameCB cbData{};
        bcn::MatTranspose(mvp, cbData.mvp);
        bcn::MatTranspose(model, cbData.model);
        cbData.lightDirMode[0] = 0.6f; cbData.lightDirMode[1] = 0.8f; cbData.lightDirMode[2] = -0.6f;
        cbData.lightDirMode[3] = (activeMode == bcn::MODE_BC5) ? 1.0f : 0.0f;
        ctx->UpdateSubresource(cb, 0, nullptr, &cbData, 0, 0);

        UINT stride = sizeof(Dx11Vertex), offset = 0;
        ctx->IASetInputLayout(il);
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R16_UINT, 0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        ctx->VSSetShader(vs, nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetSamplers(0, 1, &samp);

        ID3D11ShaderResourceView* diffSrv = srvs[activeMode] ? srvs[activeMode] : srvs[bcn::MODE_RAW];
        ID3D11ShaderResourceView* normSrv = srvs[bcn::MODE_BC5] ? srvs[bcn::MODE_BC5] : srvs[bcn::MODE_RAW];
        ID3D11ShaderResourceView* pair[2] = { diffSrv, normSrv };
        ctx->PSSetShaderResources(0, 2, pair);

        ctx->DrawIndexed(36, 0, 0);
        sc->Present(0, 0);
    }

    void Shutdown() {
        for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
            if (srvs[i]) { srvs[i]->Release(); srvs[i] = nullptr; }
            vramBytes[i] = 0;
        }
        if (samp) { samp->Release(); samp = nullptr; }
        if (cb) { cb->Release(); cb = nullptr; }
        if (ib) { ib->Release(); ib = nullptr; }
        if (vb) { vb->Release(); vb = nullptr; }
        if (il) { il->Release(); il = nullptr; }
        if (ps) { ps->Release(); ps = nullptr; }
        if (vs) { vs->Release(); vs = nullptr; }
        if (dsv) { dsv->Release(); dsv = nullptr; }
        if (rtv) { rtv->Release(); rtv = nullptr; }
        if (sc) { sc->Release(); sc = nullptr; }
        if (ctx) { ctx->Release(); ctx = nullptr; }
        if (dev) { dev->Release(); dev = nullptr; }
    }
};

// =========================================================================
// Unified Classic Light Win32 Launcher + Deferred Child-HWND 3D Benchmark
// =========================================================================

enum AppViewState {
    STATE_LAUNCHER = 0,
    STATE_BENCHMARK = 1
};

enum ControlIds {
    ID_BTN_BACK      = 100,
    ID_BTN_RAW       = 101,
    ID_BTN_BC1       = 102,
    ID_BTN_BC3       = 103,
    ID_BTN_BC5       = 104,
    ID_BTN_BC7       = 105,
    ID_BTN_RERUN     = 106,
    ID_BTN_SAVE      = 107,
    ID_LAUNCH_RUN       = 201,
    ID_LAUNCH_SAVE      = 202,
    ID_COMBO_RES        = 203,
    ID_COMBO_API        = 204,
    ID_LAUNCH_VERIFY    = 206,
    ID_LAUNCH_COPY_CAPS = 207,
    ID_CHK_FORCE_BC     = 208,
    ID_COMBO_RT         = 209,
    ID_CHK_DUMP_PNG     = 210
};

static constexpr int kSidebarW = 304;
static constexpr int kToolbarH = 64;

// Map combo index <-> GraphicsApi (order: DX11, DX9, DX12)
static bcn::GraphicsApi ComboIdxToApi(int idx) {
    if (idx == 1) return bcn::API_DX9;
    if (idx == 2) return bcn::API_DX12;
    return bcn::API_DX11;
}

static int ApiToComboIdx(bcn::GraphicsApi api) {
    if (api == bcn::API_DX9) return 1;
    if (api == bcn::API_DX12) return 2;
    return 0;
}

struct AppState {
    HINSTANCE hInst = nullptr;
    HWND hwnd = nullptr;
    HWND renderHwnd = nullptr;

    HFONT uiFont = nullptr;
    HFONT uiBoldFont = nullptr;
    HFONT titleFont = nullptr;
    HFONT monoFont = nullptr;

    // Classic Light theme brushes (for older Windows & Wine stability)
    HBRUSH bgBrush = nullptr;
    HBRUSH sidebarBrush = nullptr;
    HBRUSH cardBrush = nullptr;

    std::vector<HWND> launcherCtrls;
    HWND comboApi = nullptr;
    HWND comboRes = nullptr;
    HWND comboRt = nullptr;
    HWND chkForceBc = nullptr;
    HWND chkDumpPng = nullptr;
    HWND btnLaunchVerify = nullptr;
    HWND btnLaunchRun = nullptr;
    HWND btnLaunchCopyCaps = nullptr;
    HWND btnLaunchSave = nullptr;

    std::vector<HWND> benchCtrls;
    HWND btnModes[bcn::MODE_INTERACTIVE_COUNT]{};
    HWND hudLabel = nullptr;

    bcn::GraphicsApi activeApi = bcn::API_DX11;
    bcn::ApiCapabilities caps[3]{};
    bool hasVerifySummary[3]{};
    bcn::VerifySummary lastVerify[3]{};

    Dx11BenchContext dx11Bench;
    bcn::Dx9BenchContext dx9Bench;
    bcn::Dx12BenchContext dx12Bench;

    AppViewState viewState = STATE_LAUNCHER;
    bcn::TexPreset selectedPreset = bcn::PRESET_MASONRY;
    int selectedResolution = 256;
    bcn::TexMode activeMode = bcn::MODE_BC7;
    float angle = 0.0f;
    double currentFps = 0.0;
    double lastFrameMs = 0.0;

    bool benchRunning = false;
    int benchStep = 0;
    int benchFrames = 0;
    double benchStepStart = 0.0;
    double benchFps[bcn::MODE_INTERACTIVE_COUNT]{};
    bool benchDone = false;

    bool verifyRunning = false;
    std::string lastBenchDiagErr;
    std::vector<std::string> lastBenchDiagLines;
    std::string statusText = "Ready - click Run Verification or Run 3D Benchmark.";
};

static AppState gApp;

static double NowMs() {
    static LARGE_INTEGER freq = []() { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
}

static void EnsureApiProbed(bcn::GraphicsApi api) {
    if (gApp.caps[api].probed) return;
    if (api == bcn::API_DX9) bcn::ProbeCapabilitiesDx9(&gApp.caps[api]);
    else if (api == bcn::API_DX12) bcn::ProbeCapabilitiesDx12(&gApp.caps[api]);
    else ProbeCapabilitiesDx11(&gApp.caps[api]);
}

static void SyncLauncherButtons() {
    const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
    BOOL canRun = (c.available && !gApp.verifyRunning) ? TRUE : FALSE;
    if (gApp.btnLaunchVerify)   EnableWindow(gApp.btnLaunchVerify, canRun);
    if (gApp.btnLaunchRun)      EnableWindow(gApp.btnLaunchRun, canRun);
    if (gApp.btnLaunchCopyCaps) EnableWindow(gApp.btnLaunchCopyCaps, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnLaunchSave)     EnableWindow(gApp.btnLaunchSave, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.comboApi)          EnableWindow(gApp.comboApi, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.comboRes)          EnableWindow(gApp.comboRes, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.comboRt)           EnableWindow(gApp.comboRt, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.chkForceBc)        EnableWindow(gApp.chkForceBc, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.chkDumpPng)        EnableWindow(gApp.chkDumpPng, gApp.verifyRunning ? FALSE : TRUE);
}

static bool BenchHasMode(bcn::TexMode m) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.HasMode(m);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.HasMode(m);
    return gApp.dx11Bench.HasMode(m);
}

static size_t BenchModeVram(bcn::TexMode m) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.ModeVramBytes(m);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.ModeVramBytes(m);
    return gApp.dx11Bench.ModeVramBytes(m);
}

static void ShutdownActiveBench() {
    gApp.dx11Bench.Shutdown();
    gApp.dx9Bench.Shutdown();
    gApp.dx12Bench.Shutdown();
    if (gApp.renderHwnd) {
        DestroyWindow(gApp.renderHwnd);
        gApp.renderHwnd = nullptr;
    }
}

static void UpdateHudText() {
    if (!gApp.hudLabel) return;
    const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
    const char* benchTag = gApp.benchRunning ? " [BENCHMARKING...]" : (gApp.benchDone ? " [COMPLETE]" : "");
    char buf[512];
    std::snprintf(buf, sizeof(buf),
        "%s %s | GPU: %s | %s (%dx%d) | %s (%s) | %.1f FPS (%.2f ms) | VRAM: %.1f KB%s",
        bcn::ApiDisplayName(gApp.activeApi),
        bcn::VariantArchTag(),
        c.gpuName.c_str(),
        bcn::kPresetNames[gApp.selectedPreset],
        gApp.selectedResolution,
        gApp.selectedResolution,
        bcn::kModeNames[gApp.activeMode],
        BenchHasMode(gApp.activeMode) ? "HW" : "N/A",
        gApp.currentFps,
        gApp.lastFrameMs,
        (double)BenchModeVram(gApp.activeMode) / 1024.0,
        benchTag);
    SetWindowTextA(gApp.hudLabel, buf);
}

static void SaveReport() {
    const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
    bcn::ReportInfo rep;
    char plat[64];
    std::snprintf(plat, sizeof(plat), "Windows %s %s", bcn::VariantArchTag(), bcn::ApiDisplayName(gApp.activeApi));
    rep.platformLabel = plat;
    rep.gpuName = c.gpuName;
    rep.driverDetail = c.apiDetail.empty() ? bcn::ApiDisplayName(gApp.activeApi) : c.apiDetail;
    rep.supBC1 = c.fmtSupported[bcn::DIAG_BC1];
    rep.supBC3 = c.fmtSupported[bcn::DIAG_BC3];
    rep.supBC4 = c.fmtSupported[bcn::DIAG_BC4];
    rep.supBC5 = c.fmtSupported[bcn::DIAG_BC5];
    rep.supBC6H = c.fmtSupported[bcn::DIAG_BC6H];
    rep.supBC7 = c.fmtSupported[bcn::DIAG_BC7];
    rep.preset = gApp.selectedPreset;
    rep.resolution = gApp.selectedResolution;
    rep.activeMode = gApp.activeMode;
    rep.liveFps = gApp.currentFps;
    rep.benchDone = gApp.benchDone;
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) rep.benchFps[i] = gApp.benchFps[i];
    rep.diagError = gApp.lastBenchDiagErr;
    rep.diagLines = gApp.lastBenchDiagLines;

    const char* repFile = bcn::VariantReportFilename(gApp.activeApi);
    bool ok = bcn::WriteBenchmarkReport(repFile, rep);
    char status[256];
    std::snprintf(status, sizeof(status), ok
        ? "Saved probe report to %s"
        : "Failed to write %s", repFile);
    gApp.statusText = status;
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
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

    char status[256];
    std::snprintf(status, sizeof(status), "Caps: %s | File: %s (%s)",
        clipOk ? "copied to clipboard" : "clipboard unavailable",
        capsFile,
        fileOk ? "written" : "write failed");
    gApp.statusText = status;
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void SwitchSelectedApi(bcn::GraphicsApi nextApi) {
    gApp.activeApi = nextApi;
    EnsureApiProbed(nextApi);
    SetWindowTextA(gApp.hwnd, bcn::VariantWindowTitle(nextApi));

    const bcn::ApiCapabilities& c = gApp.caps[nextApi];
    if (!c.available) {
        gApp.statusText = std::string(bcn::ApiDisplayName(nextApi)) + " unavailable: " + c.unavailableReason;
    } else if (gApp.hasVerifySummary[nextApi]) {
        const bcn::VerifySummary& s = gApp.lastVerify[nextApi];
        char sbuf[256];
        std::snprintf(sbuf, sizeof(sbuf),
            "%s Verification: %d PASS | %d FAIL | %d SKIP -> %s",
            bcn::ApiDisplayName(nextApi), s.pass, s.fail, s.skipped, bcn::VariantResultFilename(nextApi));
        gApp.statusText = sbuf;
    } else {
        gApp.statusText = std::string("Ready (") + bcn::ApiDisplayName(nextApi) + ") - click Run Verification or Run 3D Benchmark.";
    }
    SyncLauncherButtons();
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void RunVerificationFromLauncher() {
    bcn::GraphicsApi api = gApp.activeApi;
    EnsureApiProbed(api);
    if (!gApp.caps[api].available) {
        SyncLauncherButtons();
        return;
    }

    gApp.verifyRunning = true;
    SyncLauncherButtons();
    gApp.statusText = std::string("Running ") + bcn::ApiDisplayName(api) +
                      " BC1-BC7 verification -> " + bcn::VariantResultFilename(api) + "...";
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
    UpdateWindow(gApp.hwnd);

    bcn::Options opt{};
    opt.full = true;
    opt.verify = true;
    opt.api = api;
    int rtIdx = gApp.comboRt ? (int)SendMessageA(gApp.comboRt, CB_GETCURSEL, 0, 0) : 0;
    if (rtIdx == 1) opt.rt_pref = bcn::RT_F32;
    else if (rtIdx == 2) opt.rt_pref = bcn::RT_F16;
    else if (rtIdx == 3) opt.rt_pref = bcn::RT_B8;
    else opt.rt_pref = bcn::RT_AUTO;
    opt.force_bc = (gApp.chkForceBc && SendMessageA(gApp.chkForceBc, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opt.dump_png = (gApp.chkDumpPng && SendMessageA(gApp.chkDumpPng, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bcn::VerifySummary summary{};
    const char* outPath = bcn::VariantResultFilename(api);
    int code = 2;

    if (api == bcn::API_DX9) {
        code = bcn::RunVerificationDx9(opt, outPath, &summary);
    } else if (api == bcn::API_DX12) {
        code = bcn::RunVerificationDx12(opt, outPath, &summary);
    } else {
        D3D_FEATURE_LEVEL reqLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
        D3D_FEATURE_LEVEL fl{};
        ID3D11Device* offDev = nullptr;
        ID3D11DeviceContext* offCtx = nullptr;
        if (SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                        reqLevels, 3, D3D11_SDK_VERSION, &offDev, &fl, &offCtx))) {
            code = bcn::RunVerification(offDev, offCtx, opt, outPath, &summary);
            offCtx->Release();
            offDev->Release();
        }
    }

    gApp.verifyRunning = false;
    gApp.hasVerifySummary[api] = true;
    gApp.lastVerify[api] = summary;
    SyncLauncherButtons();

    char sbuf[256];
    std::snprintf(sbuf, sizeof(sbuf),
        "Verification (%s): %d PASS | %d FAIL | %d SKIP -> %s (exit=%d)",
        bcn::ApiDisplayName(api), summary.pass, summary.fail, summary.skipped, outPath, code);
    gApp.statusText = sbuf;
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void SetViewMode(AppViewState nextState) {
    gApp.viewState = nextState;
    for (HWND h : gApp.launcherCtrls) ShowWindow(h, nextState == STATE_LAUNCHER ? SW_SHOW : SW_HIDE);
    for (HWND h : gApp.benchCtrls) ShowWindow(h, nextState == STATE_BENCHMARK ? SW_SHOW : SW_HIDE);
    if (gApp.renderHwnd) ShowWindow(gApp.renderHwnd, nextState == STATE_BENCHMARK ? SW_SHOW : SW_HIDE);
    InvalidateRect(gApp.hwnd, nullptr, TRUE);
}

static void StartBenchmarkFromLauncher() {
    bcn::GraphicsApi api = gApp.activeApi;
    EnsureApiProbed(api);
    if (!gApp.caps[api].available) return;

    int resIdx = (int)SendMessageA(gApp.comboRes, CB_GETCURSEL, 0, 0);
    if (resIdx >= 0 && resIdx < 3) gApp.selectedResolution = bcn::kResolutions[resIdx];

    gApp.statusText = std::string("Initializing ") + bcn::ApiDisplayName(api) + " 3D viewport & encoding BCn textures...";
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
    UpdateWindow(gApp.hwnd);

    ShutdownActiveBench();

    RECT rc{};
    GetClientRect(gApp.hwnd, &rc);
    int cw = std::max(1, (int)(rc.right - rc.left));
    int ch = std::max(1, (int)(rc.bottom - rc.top - kToolbarH));

    // Create dedicated child viewport HWND ONLY when running 3D benchmark
    gApp.renderHwnd = CreateWindowA(
        "BCnBenchViewportClass", "",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
        0, kToolbarH, cw, ch, gApp.hwnd, nullptr, gApp.hInst, nullptr);

    std::string err;
    bcn::ShaderDiagLog benchDiag;
    bool initOk = false;
    if (gApp.renderHwnd) {
        if (api == bcn::API_DX9) {
            initOk = gApp.dx9Bench.Init(gApp.renderHwnd, cw, ch, gApp.selectedPreset,
                                        gApp.selectedResolution, gApp.caps[api], &err, &benchDiag);
        } else if (api == bcn::API_DX12) {
            initOk = gApp.dx12Bench.Init(gApp.renderHwnd, cw, ch, gApp.selectedPreset,
                                         gApp.selectedResolution, gApp.caps[api], &err, &benchDiag);
        } else {
            initOk = gApp.dx11Bench.Init(gApp.renderHwnd, cw, ch, gApp.selectedPreset,
                                         gApp.selectedResolution, gApp.caps[api], &err, &benchDiag);
        }
    } else {
        err = "Failed to create child viewport HWND";
    }

    if (!initOk) {
        ShutdownActiveBench();
        gApp.lastBenchDiagErr = err;
        gApp.lastBenchDiagLines = benchDiag.FormatAllLines();
        SaveReport();
        std::string msg = std::string("3D Benchmark init failed:\n") + err +
                          "\n\nDiagnostics written to: " + bcn::VariantReportFilename(api);
        gApp.statusText = std::string("3D Benchmark init failed: ") + err;
        InvalidateRect(gApp.hwnd, nullptr, FALSE);
        MessageBoxA(gApp.hwnd, msg.c_str(), bcn::VariantWindowTitle(api), MB_OK | MB_ICONERROR);
        return;
    }
    gApp.lastBenchDiagErr.clear();
    gApp.lastBenchDiagLines.clear();

    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
        gApp.benchFps[i] = 0.0;
        if (gApp.btnModes[i]) {
            EnableWindow(gApp.btnModes[i], BenchHasMode((bcn::TexMode)i) ? TRUE : FALSE);
        }
    }

    gApp.benchDone = false;
    gApp.benchRunning = true;
    gApp.benchStep = 0;
    gApp.activeMode = bcn::MODE_RAW;
    gApp.benchFrames = 0;
    gApp.benchStepStart = NowMs();
    gApp.currentFps = 0.0;
    gApp.lastFrameMs = 0.0;

    SetViewMode(STATE_BENCHMARK);
    UpdateHudText();
}

static void ReturnToLauncher() {
    gApp.benchRunning = false;
    ShutdownActiveBench();
    if (gApp.benchDone) {
        char sbuf[256];
        std::snprintf(sbuf, sizeof(sbuf),
            "Last 3D Bench (%s %dx%d): RGBA8 %.1f | BC1 %.1f | BC3 %.1f | BC5 %.1f | BC7 %.1f FPS",
            bcn::ApiDisplayName(gApp.activeApi),
            gApp.selectedResolution, gApp.selectedResolution,
            gApp.benchFps[0], gApp.benchFps[1], gApp.benchFps[2], gApp.benchFps[3], gApp.benchFps[4]);
        gApp.statusText = sbuf;
    } else {
        gApp.statusText = std::string("Ready (") + bcn::ApiDisplayName(gApp.activeApi) + ") - click Run Verification or Run 3D Benchmark.";
    }
    SetViewMode(STATE_LAUNCHER);
    SyncLauncherButtons();
}

static void RenderBenchmarkFrame(float dt) {
    gApp.angle += dt * 0.75f;
    if (gApp.activeApi == bcn::API_DX9) {
        gApp.dx9Bench.RenderFrame(dt, gApp.angle, gApp.activeMode);
    } else if (gApp.activeApi == bcn::API_DX12) {
        gApp.dx12Bench.RenderFrame(dt, gApp.angle, gApp.activeMode);
    } else {
        gApp.dx11Bench.RenderFrame(dt, gApp.angle, gApp.activeMode);
    }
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

static void PaintSceneOffscreen(HDC hdc, int cw, int ch) {
    RECT full{ 0, 0, cw, ch };
    if (gApp.viewState != STATE_LAUNCHER) {
        RECT bar{ 0, 0, cw, kToolbarH };
        FillRect(hdc, &full, gApp.bgBrush);
        FillRect(hdc, &bar, gApp.sidebarBrush);
        HPEN divPen = CreatePen(PS_SOLID, 1, RGB(203, 213, 225));
        HGDIOBJ op = SelectObject(hdc, divPen);
        MoveToEx(hdc, 0, kToolbarH - 1, nullptr);
        LineTo(hdc, cw, kToolbarH - 1);
        SelectObject(hdc, op);
        DeleteObject(divPen);
        return;
    }

    const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
    const bool hasVerify = gApp.hasVerifySummary[gApp.activeApi];
    const bcn::VerifySummary& vs = gApp.lastVerify[gApp.activeApi];

    // Two-column Classic Light Concept B Split Diagnostic Console
    RECT leftPane{ 0, 0, kSidebarW, ch };
    RECT rightPane{ kSidebarW, 0, cw, ch };
    FillRect(hdc, &leftPane, gApp.sidebarBrush);
    FillRect(hdc, &rightPane, gApp.bgBrush);

    HPEN divPen = CreatePen(PS_SOLID, 1, RGB(203, 213, 225));
    HGDIOBJ oldP = SelectObject(hdc, divPen);
    MoveToEx(hdc, kSidebarW, 0, nullptr);
    LineTo(hdc, kSidebarW, ch);
    SelectObject(hdc, oldP);
    DeleteObject(divPen);

    SetBkMode(hdc, TRANSPARENT);

    // --- Left Sidebar Labels (light surface, high-contrast dark slate ink) ---
    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    RECT brandR{ 18, 16, kSidebarW - 18, 42 };
    DrawTextA(hdc, bcn::VariantAppTitle(), -1, &brandR, DT_LEFT | DT_SINGLELINE);

    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    RECT apiLbl{ 18, 48, kSidebarW - 18, 66 };
    DrawTextA(hdc, "Graphics API", -1, &apiLbl, DT_LEFT | DT_SINGLELINE);

    // (comboApi positioned at y=68..94)

    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    RECT gpuHdr{ 18, 100, kSidebarW - 18, 118 };
    DrawTextA(hdc, "Detected GPU", -1, &gpuHdr, DT_LEFT | DT_SINGLELINE);

    SelectObject(hdc, gApp.uiFont);
    SetTextColor(hdc, c.available ? RGB(15, 23, 42) : RGB(185, 28, 28));
    char gpuBlock[384];
    if (c.available) {
        std::snprintf(gpuBlock, sizeof(gpuBlock),
            "%s\n%s\nVendor: 0x%04X  Dev: 0x%04X",
            c.gpuName.c_str(), c.apiDetail.c_str(), c.vendorId, c.deviceId);
    } else {
        std::snprintf(gpuBlock, sizeof(gpuBlock),
            "%s\n%s",
            bcn::ApiDisplayName(gApp.activeApi),
            c.unavailableReason.c_str());
    }
    RECT gpuBody{ 18, 120, kSidebarW - 18, 182 };
    DrawTextA(hdc, gpuBlock, -1, &gpuBody, DT_LEFT | DT_WORDBREAK);

    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    RECT resLbl{ 18, 186, kSidebarW - 18, 204 };
    DrawTextA(hdc, "Texture Resolution", -1, &resLbl, DT_LEFT | DT_SINGLELINE);

    RECT rtLbl{ 18, 238, kSidebarW - 18, 256 };
    DrawTextA(hdc, "Render Target", -1, &rtLbl, DT_LEFT | DT_SINGLELINE);

    // (comboRes positioned at y=218..244, buttons at y=262..392)

    SelectObject(hdc, gApp.monoFont);
    SetTextColor(hdc, RGB(100, 116, 139));
    char outNote[128];
    std::snprintf(outNote, sizeof(outNote), "Out: %s", bcn::VariantResultFilename(gApp.activeApi));
    RECT outR{ 18, ch - 30, kSidebarW - 14, ch - 10 };
    DrawTextA(hdc, outNote, -1, &outR, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

    // --- Right Main Panel: Clean White BC1-BC7 6-Column Diagnostic Table ---
    int tblX = kSidebarW + 22;
    int tblY = 20;
    int tblW = std::max(560, cw - tblX - 22);
    int hdrH = 38;
    int rowH = 50;
    int tblH = hdrH + rowH * bcn::DIAG_COUNT;

    DrawSolidBorderRect(hdc, tblX, tblY, tblW, tblH, RGB(255, 255, 255), RGB(203, 213, 225));
    DrawSolidBorderRect(hdc, tblX, tblY, tblW, hdrH, RGB(241, 245, 249), RGB(203, 213, 225));

    int cFmtX  = tblX + 14;
    int cStatX = tblX + (int)(tblW * 0.12);
    int cCapsX = tblX + (int)(tblW * 0.28);
    int cDelX  = tblX + (int)(tblW * 0.48);
    int cLimX  = tblX + (int)(tblW * 0.64);
    int cBarX  = tblX + (int)(tblW * 0.80);
    int cBarW  = tblX + tblW - 14 - cBarX;

    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, RGB(51, 65, 85));
    auto drawHdrCol = [&](int x, int w, const char* txt) {
        RECT hr{ x, tblY, x + w, tblY + hdrH };
        DrawTextA(hdc, txt, -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    };
    drawHdrCol(cFmtX,  80,  "Format");
    drawHdrCol(cStatX, 100, "Status");
    drawHdrCol(cCapsX, 120, "Caps");
    drawHdrCol(cDelX,  95,  "Max Delta");
    drawHdrCol(cLimX,  95,  "ASTC Limit");
    drawHdrCol(cBarX,  cBarW, "Progress");

    struct RowSpec {
        const char* label;
        bool hwSupported;
        bool apiInapplicable;
        const char* defaultLimit;
        bcn::DiagFamily fam;
    };
    const RowSpec specs[bcn::DIAG_COUNT] = {
        { "BC1",  c.fmtSupported[bcn::DIAG_BC1],  c.fmtApiInapplicable[bcn::DIAG_BC1],  "0.0300*", bcn::DIAG_BC1 },
        { "BC2",  c.fmtSupported[bcn::DIAG_BC2],  c.fmtApiInapplicable[bcn::DIAG_BC2],  "0.0235",  bcn::DIAG_BC2 },
        { "BC3",  c.fmtSupported[bcn::DIAG_BC3],  c.fmtApiInapplicable[bcn::DIAG_BC3],  "0.0235",  bcn::DIAG_BC3 },
        { "BC4",  c.fmtSupported[bcn::DIAG_BC4],  c.fmtApiInapplicable[bcn::DIAG_BC4],  "0.0400*", bcn::DIAG_BC4 },
        { "BC5",  c.fmtSupported[bcn::DIAG_BC5],  c.fmtApiInapplicable[bcn::DIAG_BC5],  "0.0400*", bcn::DIAG_BC5 },
        { "BC6H", c.fmtSupported[bcn::DIAG_BC6H], c.fmtApiInapplicable[bcn::DIAG_BC6H], "HDR Tol", bcn::DIAG_BC6H },
        { "BC7",  c.fmtSupported[bcn::DIAG_BC7],  c.fmtApiInapplicable[bcn::DIAG_BC7],  "0.0235",  bcn::DIAG_BC7 }
    };

    HPEN rowPen = CreatePen(PS_SOLID, 1, RGB(226, 232, 240));
    for (int i = 0; i < bcn::DIAG_COUNT; i++) {
        int ry = tblY + hdrH + i * rowH;
        if (i > 0) {
            HGDIOBJ op = SelectObject(hdc, rowPen);
            MoveToEx(hdc, tblX + 1, ry, nullptr);
            LineTo(hdc, tblX + tblW - 1, ry);
            SelectObject(hdc, op);
        }

        const RowSpec& sp = specs[i];
        const bcn::FormatDiagStats& st = vs.per_format[sp.fam];

        SelectObject(hdc, gApp.uiBoldFont);
        SetTextColor(hdc, RGB(15, 23, 42));
        RECT fr{ cFmtX, ry, cStatX - 6, ry + rowH };
        DrawTextA(hdc, sp.label, -1, &fr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        const char* statusLabel = "READY";
        COLORREF statusCol = RGB(2, 132, 199);
        COLORREF barCol = RGB(148, 163, 184);
        float fillFrac = 1.0f;
        char deltaStr[32] = "--";
        char limitStr[32];
        std::snprintf(limitStr, sizeof(limitStr), "%s", sp.defaultLimit);

        if (sp.apiInapplicable) {
            statusLabel = "N/A (DX9)";
            statusCol = RGB(100, 116, 139);
            barCol = RGB(203, 213, 225);
            fillFrac = 0.0f;
            std::snprintf(limitStr, sizeof(limitStr), "--");
        } else if (!c.available || !sp.hwSupported) {
            statusLabel = "UNAVAIL";
            statusCol = RGB(220, 38, 38);
            barCol = RGB(239, 68, 68);
            fillFrac = 0.2f;
        }

        if (gApp.verifyRunning && !sp.apiInapplicable && c.available) {
            statusLabel = "TESTING";
            statusCol = RGB(217, 119, 6);
            barCol = RGB(245, 158, 11);
            fillFrac = 0.45f;
        } else if (hasVerify && st.total > 0 && !sp.apiInapplicable) {
            if (st.fail > 0) {
                statusLabel = "FAIL";
                statusCol = RGB(220, 38, 38);
                barCol = RGB(220, 38, 38);
                fillFrac = std::max(0.25f, (float)st.pass / (float)std::max(1, st.pass + st.fail));
            } else if (st.pass > 0) {
                statusLabel = "PASS";
                statusCol = RGB(5, 150, 105);
                barCol = RGB(16, 185, 129);
                fillFrac = 1.0f;
            } else {
                statusLabel = "SKIP";
                statusCol = RGB(100, 116, 139);
                barCol = RGB(148, 163, 184);
                fillFrac = 0.35f;
            }
            if (st.pass + st.fail > 0) {
                std::snprintf(deltaStr, sizeof(deltaStr), "%.4f", st.max_delta);
                std::snprintf(limitStr, sizeof(limitStr), "%.4f", st.limit);
            }
        }

        SelectObject(hdc, gApp.uiBoldFont);
        SetTextColor(hdc, statusCol);
        RECT sr{ cStatX, ry, cCapsX - 6, ry + rowH };
        DrawTextA(hdc, statusLabel, -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(hdc, gApp.monoFont);
        SetTextColor(hdc, sp.apiInapplicable ? RGB(100, 116, 139) : RGB(51, 65, 85));
        const char* capsLbl = c.fmtCapsLabel[sp.fam].empty() ? "--" : c.fmtCapsLabel[sp.fam].c_str();
        RECT cr{ cCapsX, ry, cDelX - 6, ry + rowH };
        DrawTextA(hdc, capsLbl, -1, &cr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SetTextColor(hdc, RGB(15, 23, 42));
        RECT dr{ cDelX, ry, cLimX - 6, ry + rowH };
        DrawTextA(hdc, deltaStr, -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SetTextColor(hdc, RGB(100, 116, 139));
        RECT lr{ cLimX, ry, cBarX - 8, ry + rowH };
        DrawTextA(hdc, limitStr, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int barH = 10;
        int barTop = ry + (rowH - barH) / 2;
        int trackW = std::max(40, cBarW);
        RECT trackR{ cBarX, barTop, cBarX + trackW, barTop + barH };
        HBRUSH trackBr = CreateSolidBrush(RGB(226, 232, 240));
        FillRect(hdc, &trackR, trackBr);
        DeleteObject(trackBr);

        int fillW = (int)(trackW * std::max(0.0f, std::min(1.0f, fillFrac)));
        if (fillW > 0) {
            RECT fillR{ cBarX, barTop, cBarX + fillW, barTop + barH };
            HBRUSH fillBr = CreateSolidBrush(barCol);
            FillRect(hdc, &fillR, fillBr);
            DeleteObject(fillBr);
        }
    }
    DeleteObject(rowPen);

    SelectObject(hdc, gApp.monoFont);
    SetTextColor(hdc, RGB(100, 116, 139));
    RECT legR{ tblX, tblY + tblH + 10, tblX + tblW, tblY + tblH + 30 };
    const char* legTxt = (gApp.activeApi == bcn::API_DX9)
        ? "DX9 Caps: 0x01=TEX2D 0x02=VOLTEX 0x04=SRGBREAD | *ASTC: BC1 edge 0.03, BC4/5 U 0.02 S 0.04"
        : "Caps: D3D11/12 FORMAT_SUPPORT bitmask | *ASTC: BC1 edge 0.03, BC4/5 UNORM 0.02 SNORM 0.04";
    DrawTextA(hdc, legTxt, -1, &legR, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

    SelectObject(hdc, gApp.uiFont);
    bool errStatus = !c.available || (hasVerify && vs.fail > 0);
    SetTextColor(hdc, errStatus ? RGB(185, 28, 28) : RGB(30, 41, 59));
    RECT stR{ tblX, ch - 32, cw - 24, ch - 10 };
    DrawTextA(hdc, gApp.statusText.c_str(), -1, &stR, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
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

static void LayoutLauncherControls(int ch) {
    int yChkForce = (ch < 540) ? 286 : 292;
    int yBtn1 = yChkForce + 52;
    int yBtn2 = yBtn1 + 42;
    int yBtn3 = yBtn2 + 42;
    int halfW = (kSidebarW - 36 - 8) / 2;
    if (gApp.comboApi)          MoveWindow(gApp.comboApi,          18, 68,        kSidebarW - 36, 160, TRUE);
    if (gApp.comboRes)          MoveWindow(gApp.comboRes,          18, 206,       kSidebarW - 36, 160, TRUE);
    if (gApp.comboRt)           MoveWindow(gApp.comboRt,           18, 258,       kSidebarW - 36, 160, TRUE);
    if (gApp.chkForceBc)        MoveWindow(gApp.chkForceBc,        18, yChkForce,      kSidebarW - 36, 20,  TRUE);
    if (gApp.chkDumpPng)        MoveWindow(gApp.chkDumpPng,        18, yChkForce + 24, kSidebarW - 36, 20,  TRUE);
    if (gApp.btnLaunchVerify)   MoveWindow(gApp.btnLaunchVerify,   18, yBtn1,          kSidebarW - 36, 36,  TRUE);
    if (gApp.btnLaunchRun)      MoveWindow(gApp.btnLaunchRun,      18, yBtn2,     kSidebarW - 36, 36,  TRUE);
    if (gApp.btnLaunchCopyCaps) MoveWindow(gApp.btnLaunchCopyCaps, 18, yBtn3,     halfW,          32,  TRUE);
    if (gApp.btnLaunchSave)     MoveWindow(gApp.btnLaunchSave,     18 + halfW + 8, yBtn3, halfW,   32,  TRUE);
}

static void CreateUIControls(HWND hWnd, HINSTANCE hInst) {
    HDC scr = GetDC(nullptr);
    int logY = scr ? GetDeviceCaps(scr, LOGPIXELSY) : 96;
    if (scr) ReleaseDC(nullptr, scr);
    if (logY <= 0) logY = 96;

    // MS Shell Dlg 2 + Courier New render cleanly across Windows XP/7/10/11 and Wine without corefonts
    gApp.uiFont = CreateFontA(-MulDiv(9, logY, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, "MS Shell Dlg 2");
    gApp.uiBoldFont = CreateFontA(-MulDiv(9, logY, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, "MS Shell Dlg 2");
    gApp.titleFont = CreateFontA(-MulDiv(13, logY, 72), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, "MS Shell Dlg 2");
    gApp.monoFont = CreateFontA(-MulDiv(8, logY, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FIXED_PITCH, "Courier New");

    gApp.bgBrush      = CreateSolidBrush(RGB(248, 250, 252));
    gApp.sidebarBrush = CreateSolidBrush(RGB(240, 244, 248));
    gApp.cardBrush    = CreateSolidBrush(RGB(255, 255, 255));

    // Standard Classic Light Win32 ComboBoxes and PushButtons (zero BS_OWNERDRAW glitches on Wine/Win7)
    gApp.comboApi = CreateWindowA("COMBOBOX", "",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        18, 68, kSidebarW - 36, 160, hWnd, (HMENU)(intptr_t)ID_COMBO_API, hInst, nullptr);
    SendMessageA(gApp.comboApi, CB_ADDSTRING, 0, (LPARAM)"Direct3D 11");
    SendMessageA(gApp.comboApi, CB_ADDSTRING, 0, (LPARAM)"Direct3D 9");
    SendMessageA(gApp.comboApi, CB_ADDSTRING, 0, (LPARAM)"Direct3D 12");
    SendMessageA(gApp.comboApi, CB_SETCURSEL, ApiToComboIdx(gApp.activeApi), 0);
    SendMessageA(gApp.comboApi, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.comboRes = CreateWindowA("COMBOBOX", "",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        18, 206, kSidebarW - 36, 160, hWnd, (HMENU)(intptr_t)ID_COMBO_RES, hInst, nullptr);
    SendMessageA(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)"256 x 256 px");
    SendMessageA(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)"512 x 512 px");
    SendMessageA(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)"1024 x 1024 px");
    SendMessageA(gApp.comboRes, CB_SETCURSEL, 0, 0);
    SendMessageA(gApp.comboRes, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.comboRt = CreateWindowA("COMBOBOX", "",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        18, 258, kSidebarW - 36, 160, hWnd, (HMENU)(intptr_t)ID_COMBO_RT, hInst, nullptr);
    SendMessageA(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)"Auto (f32 > f16 > b8)");
    SendMessageA(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)"f32 (R32G32B32A32_FLOAT)");
    SendMessageA(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)"f16 (R16G16B16A16_FLOAT)");
    SendMessageA(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)"b8 (R8G8B8A8_UNORM)");
    SendMessageA(gApp.comboRt, CB_SETCURSEL, 0, 0);
    SendMessageA(gApp.comboRt, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.chkForceBc = CreateWindowA("BUTTON", "Force BC (bypass caps)",
        WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
        18, 292, kSidebarW - 36, 20, hWnd, (HMENU)(intptr_t)ID_CHK_FORCE_BC, hInst, nullptr);
    SendMessageA(gApp.chkForceBc, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.chkDumpPng = CreateWindowA("BUTTON", "Dump PNG on fail",
        WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
        18, 316, kSidebarW - 36, 20, hWnd, (HMENU)(intptr_t)ID_CHK_DUMP_PNG, hInst, nullptr);
    SendMessageA(gApp.chkDumpPng, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.btnLaunchVerify = CreateWindowA("BUTTON", "Run Verification",
        WS_CHILD | WS_TABSTOP | BS_DEFPUSHBUTTON,
        18, 344, kSidebarW - 36, 36, hWnd, (HMENU)(intptr_t)ID_LAUNCH_VERIFY, hInst, nullptr);
    SendMessageA(gApp.btnLaunchVerify, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnLaunchRun = CreateWindowA("BUTTON", "Run 3D Benchmark",
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        18, 386, kSidebarW - 36, 36, hWnd, (HMENU)(intptr_t)ID_LAUNCH_RUN, hInst, nullptr);
    SendMessageA(gApp.btnLaunchRun, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    int halfW = (kSidebarW - 36 - 8) / 2;
    gApp.btnLaunchCopyCaps = CreateWindowA("BUTTON", "Copy Caps",
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        18, 428, halfW, 32, hWnd, (HMENU)(intptr_t)ID_LAUNCH_COPY_CAPS, hInst, nullptr);
    SendMessageA(gApp.btnLaunchCopyCaps, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.btnLaunchSave = CreateWindowA("BUTTON", "Save Report",
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        18 + halfW + 8, 428, halfW, 32, hWnd, (HMENU)(intptr_t)ID_LAUNCH_SAVE, hInst, nullptr);
    SendMessageA(gApp.btnLaunchSave, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.launcherCtrls = {
        gApp.comboApi, gApp.comboRes, gApp.comboRt, gApp.chkForceBc, gApp.chkDumpPng,
        gApp.btnLaunchVerify, gApp.btnLaunchRun, gApp.btnLaunchCopyCaps, gApp.btnLaunchSave
    };

    // Benchmark Top Toolbar Controls
    struct BtnSpec { int id; const char* text; int w; };
    const BtnSpec bspecs[8] = {
        { ID_BTN_BACK,  "< Console",    100 },
        { ID_BTN_RAW,   "1: RGBA8",      82 },
        { ID_BTN_BC1,   "2: BC1",        76 },
        { ID_BTN_BC3,   "3: BC3",        76 },
        { ID_BTN_BC5,   "4: BC5",        76 },
        { ID_BTN_BC7,   "5: BC7",        76 },
        { ID_BTN_RERUN, "Re-Run Sweep", 112 },
        { ID_BTN_SAVE,  "Save Report",  105 }
    };
    int xPos = 8;
    for (int i = 0; i < 8; i++) {
        HWND b = CreateWindowA("BUTTON", bspecs[i].text, WS_CHILD | BS_PUSHBUTTON,
            xPos, 6, bspecs[i].w, 26, hWnd, (HMENU)(intptr_t)bspecs[i].id, hInst, nullptr);
        SendMessageA(b, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);
        gApp.benchCtrls.push_back(b);
        if (i >= 1 && i <= bcn::MODE_INTERACTIVE_COUNT) {
            gApp.btnModes[i - 1] = b;
        }
        xPos += bspecs[i].w + 6;
    }

    gApp.hudLabel = CreateWindowA("STATIC", "Initializing...", WS_CHILD,
        8, 38, 920, 20, hWnd, nullptr, hInst, nullptr);
    SendMessageA(gApp.hudLabel, WM_SETFONT, (WPARAM)gApp.monoFont, TRUE);
    gApp.benchCtrls.push_back(gApp.hudLabel);

    SetViewMode(STATE_LAUNCHER);
    SyncLauncherButtons();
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
            mmi->ptMinTrackSize.y = 550;
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, RGB(15, 23, 42));
            SetBkColor(hdc, RGB(240, 244, 248));
            return (LRESULT)gApp.sidebarBrush;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (id == ID_COMBO_API && code == CBN_SELCHANGE) {
                int idx = (int)SendMessageA(gApp.comboApi, CB_GETCURSEL, 0, 0);
                SwitchSelectedApi(ComboIdxToApi(idx));
            } else if (id == ID_LAUNCH_RUN) {
                StartBenchmarkFromLauncher();
            } else if (id == ID_LAUNCH_VERIFY) {
                RunVerificationFromLauncher();
            } else if (id == ID_LAUNCH_COPY_CAPS) {
                CopyCapsToClipboardAndFile();
            } else if (id == ID_LAUNCH_SAVE || id == ID_BTN_SAVE) {
                SaveReport();
            } else if (id == ID_BTN_BACK) {
                ReturnToLauncher();
            } else if (id >= ID_BTN_RAW && id <= ID_BTN_BC7 && gApp.viewState == STATE_BENCHMARK && !gApp.benchRunning) {
                bcn::TexMode m = (bcn::TexMode)(id - ID_BTN_RAW);
                if (BenchHasMode(m)) gApp.activeMode = m;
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
                RunVerificationFromLauncher();
            } else if (wp == 'S') {
                SaveReport();
            } else if (gApp.viewState == STATE_BENCHMARK) {
                if (wp >= '1' && wp <= '5' && !gApp.benchRunning) {
                    bcn::TexMode m = (bcn::TexMode)(wp - '1');
                    if (BenchHasMode(m)) gApp.activeMode = m;
                    UpdateHudText();
                } else if (wp == 'B') {
                    SendMessageA(hWnd, WM_COMMAND, ID_BTN_RERUN, 0);
                }
            }
            return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                int cw = std::max(1, (int)LOWORD(lp));
                int ch = std::max(1, (int)HIWORD(lp));
                LayoutLauncherControls(ch);
                if (gApp.hudLabel) MoveWindow(gApp.hudLabel, 8, 38, std::max(200, cw - 16), 20, TRUE);
                if (gApp.renderHwnd) {
                    int vh = std::max(1, ch - kToolbarH);
                    MoveWindow(gApp.renderHwnd, 0, kToolbarH, cw, vh, TRUE);
                    if (gApp.activeApi == bcn::API_DX9) gApp.dx9Bench.Resize(cw, vh);
                    else if (gApp.activeApi == bcn::API_DX12) gApp.dx12Bench.Resize(cw, vh);
                    else gApp.dx11Bench.Resize(cw, vh);
                }
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            return 0;
        case WM_DESTROY:
            ShutdownActiveBench();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcA(hWnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    bcn::Options cliOpt = bcn::ParseOptions(__argc, __argv);
    if (cliOpt.error != nullptr) {
        MessageBoxA(nullptr, cliOpt.error, bcn::VariantAppTitle(), MB_OK | MB_ICONERROR);
        ExitProcess(2);
    }

    if (cliOpt.verify) {
        int exitCode = 2;
        const char* outPath = bcn::VariantResultFilename(cliOpt.api);
        if (cliOpt.api == bcn::API_DX9) {
            exitCode = bcn::RunVerificationDx9(cliOpt, outPath);
        } else if (cliOpt.api == bcn::API_DX12) {
            exitCode = bcn::RunVerificationDx12(cliOpt, outPath);
        } else {
            D3D_FEATURE_LEVEL reqLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
            D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
            ID3D11Device* offDev = nullptr;
            ID3D11DeviceContext* offCtx = nullptr;
            if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                         reqLevels, 3, D3D11_SDK_VERSION, &offDev, &fl, &offCtx))) {
                ExitProcess(2);
            }
            exitCode = bcn::RunVerification(offDev, offCtx, cliOpt, outPath);
            offCtx->Release();
            offDev->Release();
        }
        ExitProcess((UINT)exitCode);
    }

    gApp.hInst = hInst;
    gApp.activeApi = cliOpt.api;

    // Register viewport child window class (no swapchain until Run 3D Benchmark is clicked)
    WNDCLASSA vwc{};
    vwc.style = CS_OWNDC;
    vwc.lpfnWndProc = DefWindowProcA;
    vwc.hInstance = hInst;
    vwc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    vwc.hbrBackground = nullptr;
    vwc.lpszClassName = "BCnBenchViewportClass";
    RegisterClassA(&vwc);

    WNDCLASSA wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = "BCnBenchWindowClass";
    RegisterClassA(&wc);

    // Headless capability probe only (ZERO swapchains on Launcher startup!)
    EnsureApiProbed(gApp.activeApi);

    gApp.hwnd = CreateWindowA(wc.lpszClassName, bcn::VariantWindowTitle(gApp.activeApi),
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1060, 600, nullptr, nullptr, hInst, nullptr);

    CreateUIControls(gApp.hwnd, hInst);
    SwitchSelectedApi(gApp.activeApi);
    ShowWindow(gApp.hwnd, nCmdShow);

    MSG msg{};
    double lastTime = NowMs();
    double fpsTimer = lastTime;
    int fpsFrames = 0;

    while (true) {
        if (gApp.viewState == STATE_LAUNCHER) {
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

            RenderBenchmarkFrame(dt);
            fpsFrames++;

            if (gApp.benchRunning) {
                gApp.benchFrames++;
                if (now - gApp.benchStepStart >= 1200.0 && gApp.benchFrames >= 10) {
                    gApp.benchFps[gApp.benchStep] = (double)gApp.benchFrames * 1000.0 / (now - gApp.benchStepStart);
                    gApp.benchStep++;
                    while (gApp.benchStep < bcn::MODE_INTERACTIVE_COUNT && !BenchHasMode((bcn::TexMode)gApp.benchStep)) {
                        gApp.benchFps[gApp.benchStep] = 0.0;
                        gApp.benchStep++;
                    }
                    if (gApp.benchStep >= bcn::MODE_INTERACTIVE_COUNT) {
                        gApp.benchRunning = false;
                        gApp.benchDone = true;
                        UpdateHudText();
                        const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
                        char summary[512];
                        std::snprintf(summary, sizeof(summary),
                            "3D Benchmark Complete (%s %s - %s)\n%s (%dx%d)\n\nRGBA8: %.1f FPS\nBC1: %.1f FPS\nBC3: %.1f FPS\nBC5: %.1f FPS\nBC7: %.1f FPS",
                            bcn::ApiDisplayName(gApp.activeApi),
                            bcn::VariantArchTag(),
                            c.gpuName.c_str(),
                            bcn::kPresetNames[gApp.selectedPreset],
                            gApp.selectedResolution, gApp.selectedResolution,
                            gApp.benchFps[0], gApp.benchFps[1], gApp.benchFps[2], gApp.benchFps[3], gApp.benchFps[4]);
                        MessageBoxA(gApp.hwnd, summary, bcn::VariantWindowTitle(gApp.activeApi), MB_OK | MB_ICONINFORMATION);
                    } else {
                        gApp.activeMode = (bcn::TexMode)gApp.benchStep;
                        gApp.benchFrames = 0;
                        gApp.benchStepStart = now;
                        UpdateHudText();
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

    ShutdownActiveBench();
    if (gApp.uiFont) DeleteObject(gApp.uiFont);
    if (gApp.uiBoldFont) DeleteObject(gApp.uiBoldFont);
    if (gApp.titleFont) DeleteObject(gApp.titleFont);
    if (gApp.monoFont) DeleteObject(gApp.monoFont);
    if (gApp.bgBrush) DeleteObject(gApp.bgBrush);
    if (gApp.sidebarBrush) DeleteObject(gApp.sidebarBrush);
    if (gApp.cardBrush) DeleteObject(gApp.cardBrush);
    return 0;
}
