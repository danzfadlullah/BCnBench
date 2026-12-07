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
#include "bcn_png.hpp"
#include "bcn_scene.hpp"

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

static const char* kDx11CourtyardShadowHlsl = R"(
cbuffer ObjCB : register(b1) {
    float4x4 mvp;
    float4x4 model;
    float4x4 lightMvp;
    float4 matParam;
    float4 tintEmissive;
};

struct VSIn {
    float3 pos : POSITION;
    float3 norm : NORMAL;
    float3 tan : TANGENT;
    float2 uv : TEXCOORD0;
};

float4 ShadowVSMain(VSIn input) : SV_POSITION {
    return mul(float4(input.pos, 1.0f), lightMvp);
}
)";

static const char* kDx11CourtyardHlsl = R"(
cbuffer SceneCB : register(b0) {
    float4 camPosFog;
    float4 sunDir;
    float4 sunCol;
    float4 pt0Pos;
    float4 pt0Col;
    float4 pt1Pos;
    float4 pt1Col;
    float4 fogCol;
};

cbuffer ObjCB : register(b1) {
    float4x4 mvp;
    float4x4 model;
    float4x4 lightMvp;
    float4 matParam;     // x = roughness, y = metallic, z = shadowSize, w = shadowEnabled
    float4 tintEmissive; // xyz = tint, w = emissive
};

Texture2D texDiffuse : register(t0);
Texture2D texNormal  : register(t1);
Texture2D<float> texShadow : register(t2);
SamplerState sampLinear : register(s0);
SamplerState sampPoint  : register(s1);

struct VSIn {
    float3 pos : POSITION;
    float3 norm : NORMAL;
    float3 tan : TANGENT;
    float2 uv : TEXCOORD0;
};

struct PSIn {
    float4 svPos    : SV_POSITION;
    float3 worldPos : TEXCOORD0;
    float3 worldN   : TEXCOORD1;
    float3 worldT   : TEXCOORD2;
    float3 worldB   : TEXCOORD3;
    float4 lightPos : TEXCOORD4;
    float2 uv       : TEXCOORD5;
};

PSIn VSMain(VSIn input) {
    PSIn o;
    o.svPos = mul(float4(input.pos, 1.0f), mvp);
    o.worldPos = mul(float4(input.pos, 1.0f), model).xyz;
    o.worldN = normalize(mul(input.norm, (float3x3)model));
    o.worldT = normalize(mul(input.tan, (float3x3)model));
    o.worldB = cross(o.worldN, o.worldT);
    o.lightPos = mul(float4(input.pos, 1.0f), lightMvp);
    o.uv = input.uv;
    return o;
}

float EvalPcfShadow(float4 lp, float ndotl) {
    if (matParam.w < 0.5f) return 1.0f;
    float3 ndc = lp.xyz / max(1e-4f, lp.w);
    float2 suv = float2(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f);
    if (suv.x < 0.0f || suv.x > 1.0f || suv.y < 0.0f || suv.y > 1.0f || ndc.z > 1.0f) return 1.0f;
    float bias = max(0.0015f, 0.005f * (1.0f - ndotl));
    float dRef = ndc.z - bias;
    float o = 1.25f / max(256.0f, matParam.z);
    float s0 = (texShadow.SampleLevel(sampPoint, suv + float2(-o, -o), 0).r >= dRef) ? 1.0f : 0.0f;
    float s1 = (texShadow.SampleLevel(sampPoint, suv + float2( o, -o), 0).r >= dRef) ? 1.0f : 0.0f;
    float s2 = (texShadow.SampleLevel(sampPoint, suv + float2(-o,  o), 0).r >= dRef) ? 1.0f : 0.0f;
    float s3 = (texShadow.SampleLevel(sampPoint, suv + float2( o,  o), 0).r >= dRef) ? 1.0f : 0.0f;
    return 0.25f * (s0 + s1 + s2 + s3);
}

float4 PSMain(PSIn input) : SV_TARGET {
    float3 albedo = texDiffuse.Sample(sampLinear, input.uv).rgb * tintEmissive.xyz;
    float2 nXY = texNormal.Sample(sampLinear, input.uv).xy * 2.0f - 1.0f;
    float nZ = sqrt(saturate(1.0f - dot(nXY, nXY)));
    float3 N = normalize(input.worldT * nXY.x + input.worldB * nXY.y + input.worldN * nZ);
    float3 V = normalize(camPosFog.xyz - input.worldPos);

    float rough = clamp(matParam.x, 0.12f, 0.96f);
    float metal = matParam.y;
    float shininess = lerp(72.0f, 8.0f, rough);
    float3 diffCol = albedo * (1.0f - 0.85f * metal);
    float3 specCol = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metal);

    float3 Ls = normalize(sunDir.xyz);
    float ndotlS = saturate(dot(N, Ls));
    float shadow = EvalPcfShadow(input.lightPos, ndotlS);
    float3 Hs = normalize(Ls + V);
    float specS = pow(saturate(dot(N, Hs)), shininess) * lerp(0.85f, 0.12f, rough);
    float3 lit = (diffCol * ndotlS + specCol * specS) * sunCol.rgb * shadow;

    float3 d0 = pt0Pos.xyz - input.worldPos;
    float att0 = 1.0f / (1.0f + 0.18f * dot(d0, d0));
    float3 L0 = normalize(d0);
    float ndl0 = saturate(dot(N, L0));
    float3 H0 = normalize(L0 + V);
    float sp0 = pow(saturate(dot(N, H0)), shininess) * lerp(0.7f, 0.1f, rough);
    lit += (diffCol * ndl0 + specCol * sp0) * pt0Col.rgb * att0;

    float3 d1 = pt1Pos.xyz - input.worldPos;
    float att1 = 1.0f / (1.0f + 0.22f * dot(d1, d1));
    float3 L1 = normalize(d1);
    float ndl1 = saturate(dot(N, L1));
    float3 H1 = normalize(L1 + V);
    float sp1 = pow(saturate(dot(N, H1)), shininess) * lerp(0.7f, 0.1f, rough);
    lit += (diffCol * ndl1 + specCol * sp1) * pt1Col.rgb * att1;

    float hemi = 0.5f + 0.5f * N.y;
    lit += diffCol * lerp(float3(0.06f, 0.07f, 0.10f), float3(0.18f, 0.20f, 0.25f), hemi);

    float emis = tintEmissive.w;
    float runeGlow = saturate((albedo.b - albedo.r) * 1.8f) * emis;
    lit += albedo * (runeGlow * 1.45f + max(0.0f, emis - 0.9f) * 0.5f);

    float dist = length(camPosFog.xyz - input.worldPos);
    float fogT = 1.0f - exp(-pow(dist * camPosFog.w, 1.4f));
    lit = lerp(lit, fogCol.rgb, saturate(fogT));
    return float4(saturate(lit), 1.0f);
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

struct Dx11SceneCB {
    float camPosFog[4];
    float sunDir[4];
    float sunCol[4];
    float pt0Pos[4];
    float pt0Col[4];
    float pt1Pos[4];
    float pt1Col[4];
    float fogCol[4];
};

struct Dx11ObjCB {
    float mvp[16];
    float model[16];
    float lightMvp[16];
    float matParam[4];
    float tintEmissive[4];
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
        LARGE_INTEGER umdVer{};
        if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umdVer))) {
            char dv[64];
            std::snprintf(dv, sizeof(dv), "%u.%u.%u.%u",
                          (unsigned)HIWORD(umdVer.HighPart),
                          (unsigned)LOWORD(umdVer.HighPart),
                          (unsigned)HIWORD(umdVer.LowPart),
                          (unsigned)LOWORD(umdVer.LowPart));
            out->driverVersion = dv;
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
    char hdrBuf[640];
    std::snprintf(hdrBuf, sizeof(hdrBuf),
        "=== %s Hardware Capability Dump ===\r\n"
        "API        : %s\r\n"
        "Adapter    : %s\r\n"
        "Driver Ver : %s\r\n"
        "Vendor/Dev : 0x%04X / 0x%04X\r\n"
        "VRAM       : %llu MB\r\n"
        "RT Support : R32G32B32A32F=%s | R16G16B16A16F=%s | R8G8B8A8=%s\r\n\r\n"
        "DXGI Format    | SupportMask | Flags\r\n"
        "---------------+-------------+-------------------------------\r\n",
        bcn::VariantAppTitle(), det, out->gpuName.c_str(),
        out->driverVersion.empty() ? "Unknown" : out->driverVersion.c_str(),
        out->vendorId, out->deviceId, out->vramMB,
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

static constexpr int kDx11ShadowSize = 1024;

struct Dx11BenchContext {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain* sc = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11VertexShader* shadowVs = nullptr;
    ID3D11InputLayout* il = nullptr;
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* ib = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11Buffer* sceneCb = nullptr;
    ID3D11Buffer* objCb = nullptr;
    ID3D11SamplerState* samp = nullptr;
    ID3D11SamplerState* sampPoint = nullptr;
    ID3D11RasterizerState* rsShadow = nullptr;
    ID3D11DepthStencilView* shadowDsv = nullptr;
    ID3D11ShaderResourceView* shadowSrv = nullptr;

    // Classic Cube SRVs & VRAM
    ID3D11ShaderResourceView* srvs[bcn::MODE_INTERACTIVE_COUNT]{};
    size_t vramBytes[bcn::MODE_INTERACTIVE_COUNT]{};

    // Courtyard SRVs & VRAM (4 materials x 5 modes; BC5 keeps RGBA8 diffuse + BC5 normal)
    ID3D11ShaderResourceView* ctDiff[bcn::MAT_COUNT][bcn::MODE_INTERACTIVE_COUNT]{};
    ID3D11ShaderResourceView* ctNorm[bcn::MAT_COUNT][bcn::MODE_INTERACTIVE_COUNT]{};
    size_t ctDiffVram[bcn::MODE_INTERACTIVE_COUNT]{};
    size_t ctNormVram[bcn::MODE_INTERACTIVE_COUNT]{};

    bcn::CourtyardMeshBundle courtyardMesh;
    std::vector<bcn::SceneDrawBatch> courtyardDraws;
    bcn::CourtyardLights courtyardLights{};

    bcn::BenchScene scene = bcn::SCENE_CUBE;
    int presentInterval = 0;
    uint32_t texSeed = bcn::kDefaultTexSeed;
    std::string shaderModelLabel = "SM4.0";
    int drawCallsPerFrame = 1;
    int triangleCount = 12;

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

    bool Init(HWND renderHwnd, int w, int h, bcn::BenchScene inScene, bcn::TexPreset preset,
              int resolution, int inPresentInterval, uint32_t inTexSeed,
              const bcn::ApiCapabilities& caps, std::string* errOut, bcn::ShaderDiagLog* diagOut = nullptr) {
        Shutdown();
        bcn::ShaderDiagLog localDiag;
        bcn::ShaderDiagLog* diag = diagOut ? diagOut : &localDiag;
        diag->Clear();

        scene = inScene;
        presentInterval = inPresentInterval;
        texSeed = inTexSeed;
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
        shaderModelLabel = std::string("SM4.0 (FL ") + FeatureLevelStr11(fl) + ")";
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

        const char* hlslSrc = (scene == bcn::SCENE_CUBE) ? kDx11HlslSource : kDx11CourtyardHlsl;
        ID3DBlob* vsBlob = nullptr;
        ID3DBlob* psBlob = nullptr;
        ID3DBlob* errBlob = nullptr;
        HRESULT hrVsC = pCompile(hlslSrc, std::strlen(hlslSrc), nullptr, nullptr, nullptr,
                                 "VSMain", "vs_4_0", 0, 0, &vsBlob, &errBlob);
        diag->Record("dx11", "bench_compile_vs", "vs_4_0", (uint32_t)hrVsC, capsStr, blobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }

        HRESULT hrPsC = pCompile(hlslSrc, std::strlen(hlslSrc), nullptr, nullptr, nullptr,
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
        diag->Record("dx11", "bench_create_il", "mesh", (uint32_t)hrIl, capsStr, FAILED(hrIl) ? "CreateInputLayout failed" : "");
        vsBlob->Release();
        psBlob->Release();

        if (FAILED(hrVs) || !vs || FAILED(hrPs) || !ps || FAILED(hrIl) || !il) {
            if (errOut) *errOut = diag->BuildErrorSummary();
            Shutdown();
            return false;
        }

        // Shadow shader & depth target for Temple Courtyard
        if (scene == bcn::SCENE_COURTYARD) {
            ID3DBlob* svsBlob = nullptr;
            HRESULT hrSvsC = pCompile(kDx11CourtyardShadowHlsl, std::strlen(kDx11CourtyardShadowHlsl), nullptr, nullptr, nullptr,
                                      "ShadowVSMain", "vs_4_0", 0, 0, &svsBlob, &errBlob);
            if (errBlob) { errBlob->Release(); errBlob = nullptr; }
            if (SUCCEEDED(hrSvsC) && svsBlob) {
                dev->CreateVertexShader(svsBlob->GetBufferPointer(), svsBlob->GetBufferSize(), nullptr, &shadowVs);
                svsBlob->Release();
            }

            D3D11_TEXTURE2D_DESC sd{};
            sd.Width = kDx11ShadowSize;
            sd.Height = kDx11ShadowSize;
            sd.MipLevels = 1;
            sd.ArraySize = 1;
            sd.Format = DXGI_FORMAT_R32_TYPELESS;
            sd.SampleDesc.Count = 1;
            sd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
            ID3D11Texture2D* shTex = nullptr;
            if (SUCCEEDED(dev->CreateTexture2D(&sd, nullptr, &shTex)) && shTex) {
                D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
                dsvd.Format = DXGI_FORMAT_D32_FLOAT;
                dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
                dev->CreateDepthStencilView(shTex, &dsvd, &shadowDsv);

                D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
                srvd.Format = DXGI_FORMAT_R32_FLOAT;
                srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                srvd.Texture2D.MipLevels = 1;
                dev->CreateShaderResourceView(shTex, &srvd, &shadowSrv);
                shTex->Release();
            }

            D3D11_RASTERIZER_DESC rsd{};
            rsd.FillMode = D3D11_FILL_SOLID;
            rsd.CullMode = D3D11_CULL_BACK;
            rsd.DepthBias = 1500;
            rsd.SlopeScaledDepthBias = 1.5f;
            rsd.DepthClipEnable = TRUE;
            dev->CreateRasterizerState(&rsd, &rsShadow);

            D3D11_SAMPLER_DESC pmd{};
            pmd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
            pmd.AddressU = pmd.AddressV = pmd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            pmd.MaxLOD = D3D11_FLOAT32_MAX;
            dev->CreateSamplerState(&pmd, &sampPoint);
        }

        const Dx11Vertex kCubeVerts[] = {
            {-1,-1,-1,  0,0,-1, 1,0,0, 0,1}, {-1, 1,-1,  0,0,-1, 1,0,0, 0,0}, { 1, 1,-1,  0,0,-1, 1,0,0, 1,0}, { 1,-1,-1,  0,0,-1, 1,0,0, 1,1},
            { 1,-1, 1,  0,0, 1,-1,0,0, 0,1}, { 1, 1, 1,  0,0, 1,-1,0,0, 0,0}, {-1, 1, 1,  0,0, 1,-1,0,0, 1,0}, {-1,-1, 1,  0,0, 1,-1,0,0, 1,1},
            {-1,-1, 1, -1,0, 0, 0,0,-1, 0,1}, {-1, 1, 1, -1,0, 0, 0,0,-1, 0,0}, {-1, 1,-1, -1,0, 0, 0,0,-1, 1,0}, {-1,-1,-1, -1,0, 0, 0,0,-1, 1,1},
            { 1,-1,-1,  1,0, 0, 0,0, 1, 0,1}, { 1, 1,-1,  1,0, 0, 0,0, 1, 0,0}, { 1, 1, 1,  1,0, 0, 0,0, 1, 1,0}, { 1,-1, 1,  1,0, 0, 0,0, 1, 1,1},
            {-1, 1,-1,  0,1, 0, 1,0,0, 0,1}, {-1, 1, 1,  0,1, 0, 1,0,0, 0,0}, { 1, 1, 1,  0,1, 0, 1,0,0, 1,0}, { 1, 1,-1,  0,1, 0, 1,0,0, 1,1},
            {-1,-1, 1,  0,-1,0, 1,0,0, 0,1}, {-1,-1,-1,  0,-1,0, 1,0,0, 0,0}, { 1,-1,-1,  0,-1,0, 1,0,0, 1,0}, { 1,-1, 1,  0,-1,0, 1,0,0, 1,1},
        };
        const uint16_t kCubeInds[] = {
            0,1,2, 0,2,3, 4,5,6, 4,6,7, 8,9,10, 8,10,11,
            12,13,14, 12,14,15, 16,17,18, 16,18,19, 20,21,22, 20,22,23
        };

        const void* vbPtr = nullptr;
        UINT vbBytes = 0;
        const void* ibPtr = nullptr;
        UINT ibBytes = 0;
        if (scene == bcn::SCENE_CUBE) {
            vbPtr = kCubeVerts;
            vbBytes = (UINT)sizeof(kCubeVerts);
            ibPtr = kCubeInds;
            ibBytes = (UINT)sizeof(kCubeInds);
            drawCallsPerFrame = 1;
            triangleCount = 12;
        } else {
            courtyardMesh = bcn::BuildCourtyardStaticGeometry(texSeed);
            vbPtr = courtyardMesh.vertices.data();
            vbBytes = (UINT)(courtyardMesh.vertices.size() * sizeof(bcn::SceneVertex));
            ibPtr = courtyardMesh.indices.data();
            ibBytes = (UINT)(courtyardMesh.indices.size() * sizeof(uint16_t));
            bcn::BuildCourtyardDrawList(courtyardMesh, 0.0f, courtyardDraws, courtyardLights);
            drawCallsPerFrame = (int)courtyardDraws.size();
            int tris = 0;
            for (const auto& d : courtyardDraws) tris += (int)(d.indexCount / 3);
            triangleCount = tris;
        }

        D3D11_BUFFER_DESC vbd{ vbBytes, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
        D3D11_SUBRESOURCE_DATA vsd{ vbPtr, 0, 0 };
        HRESULT hrVb = dev->CreateBuffer(&vbd, &vsd, &vb);

        D3D11_BUFFER_DESC ibd{ ibBytes, D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0 };
        D3D11_SUBRESOURCE_DATA isd{ ibPtr, 0, 0 };
        HRESULT hrIb = dev->CreateBuffer(&ibd, &isd, &ib);

        HRESULT hrCb = S_OK;
        if (scene == bcn::SCENE_CUBE) {
            D3D11_BUFFER_DESC cbd{ sizeof(Dx11FrameCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
            hrCb = dev->CreateBuffer(&cbd, nullptr, &cb);
        } else {
            D3D11_BUFFER_DESC scbd{ sizeof(Dx11SceneCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
            HRESULT hrScb = dev->CreateBuffer(&scbd, nullptr, &sceneCb);
            D3D11_BUFFER_DESC ocbd{ sizeof(Dx11ObjCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
            HRESULT hrOcb = dev->CreateBuffer(&ocbd, nullptr, &objCb);
            hrCb = FAILED(hrScb) ? hrScb : hrOcb;
        }

        D3D11_SAMPLER_DESC smd{};
        smd.Filter = D3D11_FILTER_ANISOTROPIC;
        smd.MaxAnisotropy = 8;
        smd.AddressU = smd.AddressV = smd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        smd.MaxLOD = D3D11_FLOAT32_MAX;
        HRESULT hrSm = dev->CreateSamplerState(&smd, &samp);

        if (FAILED(hrVb) || FAILED(hrIb) || FAILED(hrCb) || FAILED(hrSm) || !vb || !ib || !samp ||
            (scene == bcn::SCENE_CUBE && !cb) || (scene == bcn::SCENE_COURTYARD && (!sceneCb || !objCb))) {
            diag->Record("dx11", "bench_create_buffers", "VB/IB/CB/Samp",
                         (uint32_t)(FAILED(hrVb) ? hrVb : (FAILED(hrIb) ? hrIb : (FAILED(hrCb) ? hrCb : hrSm))),
                         capsStr, "Failed to create benchmark buffer/sampler state");
            if (errOut) *errOut = diag->BuildErrorSummary();
            Shutdown();
            return false;
        }

        if (!BuildTextures(preset, resolution, texSeed, caps)) {
            if (errOut) *errOut = "Failed to build Direct3D 11 baseline RGBA8 texture";
            Shutdown();
            return false;
        }
        return true;
    }

    bool BuildTextures(bcn::TexPreset preset, int resolution, uint32_t seed, const bcn::ApiCapabilities& caps) {
        texSeed = seed;
        for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
            if (srvs[i]) { srvs[i]->Release(); srvs[i] = nullptr; }
            vramBytes[i] = 0;
            ctDiffVram[i] = 0;
            ctNormVram[i] = 0;
            for (int mat = 0; mat < bcn::MAT_COUNT; mat++) {
                if (ctDiff[mat][i]) { ctDiff[mat][i]->Release(); ctDiff[mat][i] = nullptr; }
                if (ctNorm[mat][i]) { ctNorm[mat][i]->Release(); ctNorm[mat][i] = nullptr; }
            }
        }

        if (scene == bcn::SCENE_CUBE) {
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

        // Temple Courtyard: 4 unique seeded materials x 5 modes; BC5 keeps RGBA8 diffuse + BC5 normal
        for (int mat = 0; mat < bcn::MAT_COUNT; mat++) {
            std::vector<uint8_t> albedo, normal;
            bcn::BuildCourtyardMaterialTextures((bcn::CourtyardMaterialId)mat, resolution, seed, albedo, normal);

            ctDiff[mat][bcn::MODE_RAW] = CreateTexSRV(DXGI_FORMAT_R8G8B8A8_UNORM, albedo.data(), resolution, (UINT)(resolution * 4));
            ctNorm[mat][bcn::MODE_RAW] = CreateTexSRV(DXGI_FORMAT_R8G8B8A8_UNORM, normal.data(), resolution, (UINT)(resolution * 4));
            if (ctDiff[mat][bcn::MODE_RAW]) ctDiffVram[bcn::MODE_RAW] += albedo.size();
            if (ctNorm[mat][bcn::MODE_RAW]) ctNormVram[bcn::MODE_RAW] += normal.size();

            auto uploadMatBC = [&](bcn::TexMode m, DXGI_FORMAT fmt, bool sup, const std::vector<uint8_t>& src, int bpb, bool isNorm) {
                if (!sup) return;
                std::vector<uint8_t> enc = bcn::EncodeImageBCn(m, src, resolution, resolution);
                ID3D11ShaderResourceView* s = CreateTexSRV(fmt, enc.data(), resolution, (UINT)((resolution / 4) * bpb));
                if (s) {
                    if (isNorm) {
                        ctNorm[mat][m] = s;
                        ctNormVram[m] += enc.size();
                    } else {
                        ctDiff[mat][m] = s;
                        ctDiffVram[m] += enc.size();
                    }
                }
            };
            uploadMatBC(bcn::MODE_BC1, DXGI_FORMAT_BC1_UNORM, caps.fmtSupported[bcn::DIAG_BC1], albedo, 8,  false);
            uploadMatBC(bcn::MODE_BC3, DXGI_FORMAT_BC3_UNORM, caps.fmtSupported[bcn::DIAG_BC3], albedo, 16, false);
            uploadMatBC(bcn::MODE_BC5, DXGI_FORMAT_BC5_UNORM, caps.fmtSupported[bcn::DIAG_BC5], normal, 16, true);
            uploadMatBC(bcn::MODE_BC7, DXGI_FORMAT_BC7_UNORM, caps.fmtSupported[bcn::DIAG_BC7], albedo, 16, false);
        }
        if (ctDiffVram[bcn::MODE_BC1] > 0) ctNormVram[bcn::MODE_BC1] = ctNormVram[bcn::MODE_RAW];
        if (ctDiffVram[bcn::MODE_BC3] > 0) ctNormVram[bcn::MODE_BC3] = ctNormVram[bcn::MODE_RAW];
        if (ctNormVram[bcn::MODE_BC5] > 0) ctDiffVram[bcn::MODE_BC5] = ctDiffVram[bcn::MODE_RAW];
        if (ctDiffVram[bcn::MODE_BC7] > 0) ctNormVram[bcn::MODE_BC7] = ctNormVram[bcn::MODE_RAW];
        return ctDiff[0][bcn::MODE_RAW] != nullptr;
    }

    bool HasMode(bcn::TexMode m) const {
        if (m < 0 || m >= bcn::MODE_INTERACTIVE_COUNT) return false;
        if (scene == bcn::SCENE_CUBE) return srvs[m] != nullptr;
        if (m == bcn::MODE_BC5) return ctNorm[0][bcn::MODE_BC5] != nullptr && ctDiff[0][bcn::MODE_RAW] != nullptr;
        return ctDiff[0][m] != nullptr;
    }

    size_t ModeDiffVramBytes(bcn::TexMode m) const {
        if (m < 0 || m >= bcn::MODE_INTERACTIVE_COUNT) return 0;
        if (scene == bcn::SCENE_CUBE) return (m == bcn::MODE_BC5) ? 0 : vramBytes[m];
        return ctDiffVram[m];
    }

    size_t ModeNormVramBytes(bcn::TexMode m) const {
        if (m < 0 || m >= bcn::MODE_INTERACTIVE_COUNT) return 0;
        if (scene == bcn::SCENE_CUBE) return (m == bcn::MODE_BC5) ? vramBytes[m] : 0;
        return ctNormVram[m];
    }

    size_t ModeVramBytes(bcn::TexMode m) const {
        return ModeDiffVramBytes(m) + ModeNormVramBytes(m);
    }

    const char* ActiveShaderModel() const { return shaderModelLabel.c_str(); }
    int DrawCallsPerFrame() const { return drawCallsPerFrame; }
    int TriangleCount() const { return triangleCount; }

    void Resize(int w, int h) {
        if (w < 1 || h < 1 || !sc) return;
        if (width == w && height == h) return;
        CreateTargets((UINT)w, (UINT)h);
    }

    void RenderSceneToTargets(ID3D11RenderTargetView* targetRtv, ID3D11DepthStencilView* targetDsv,
                              int targetW, int targetH,
                              float angle, float sceneTimeSec, bcn::TexMode activeMode) {
        if (!targetRtv || !targetDsv || !ctx) return;

        UINT offset = 0;
        ctx->IASetInputLayout(il);
        ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R16_UINT, 0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        if (scene == bcn::SCENE_CUBE) {
            UINT stride = sizeof(Dx11Vertex);
            ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);

            D3D11_VIEWPORT vp{ 0.0f, 0.0f, (float)targetW, (float)targetH, 0.0f, 1.0f };
            ctx->RSSetViewports(1, &vp);
            ctx->RSSetState(nullptr);
            ctx->OMSetRenderTargets(1, &targetRtv, targetDsv);

            const float clearCol[4] = { 0.043f, 0.055f, 0.078f, 1.0f };
            ctx->ClearRenderTargetView(targetRtv, clearCol);
            ctx->ClearDepthStencilView(targetDsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

            float rx[16], ry[16], model[16], view[16], proj[16], mv[16], mvp[16];
            bcn::MatRotX(0.42f, rx);
            bcn::MatRotY(angle, ry);
            bcn::MatMul(ry, rx, model);
            bcn::MatTrans(0.0f, 0.0f, 3.6f, view);
            bcn::MatPerspLH(0.85f, (float)targetW / (float)std::max(1, targetH), 0.1f, 100.0f, proj);
            bcn::MatMul(model, view, mv);
            bcn::MatMul(mv, proj, mvp);

            Dx11FrameCB cbData{};
            bcn::MatTranspose(mvp, cbData.mvp);
            bcn::MatTranspose(model, cbData.model);
            cbData.lightDirMode[0] = 0.6f; cbData.lightDirMode[1] = 0.8f; cbData.lightDirMode[2] = -0.6f;
            cbData.lightDirMode[3] = (activeMode == bcn::MODE_BC5) ? 1.0f : 0.0f;
            ctx->UpdateSubresource(cb, 0, nullptr, &cbData, 0, 0);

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
            return;
        }

        // Temple Courtyard multi-mesh shadowed forward renderer
        UINT stride = sizeof(bcn::SceneVertex);
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);

        bcn::BuildCourtyardDrawList(courtyardMesh, sceneTimeSec, courtyardDraws, courtyardLights);

        float eye[3], tgt[3], up[3];
        bcn::EvaluateCourtyardCamera(sceneTimeSec, eye, tgt, up);

        float view[16], proj[16], vpMat[16];
        bcn::MatLookAtLH({ eye[0], eye[1], eye[2] }, { tgt[0], tgt[1], tgt[2] }, { up[0], up[1], up[2] }, view);
        bcn::MatPerspLH(0.82f, (float)targetW / (float)std::max(1, targetH), 0.15f, 90.0f, proj);
        bcn::MatMul(view, proj, vpMat);

        bcn::Vec3 sunDir = bcn::V3Norm({ courtyardLights.sunDir[0], courtyardLights.sunDir[1], courtyardLights.sunDir[2] });
        bcn::Vec3 lightEye = bcn::V3Scale(sunDir, 20.0f);
        float lightView[16], lightProj[16], lightVP[16];
        bcn::MatLookAtLH(lightEye, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, lightView);
        bcn::MatOrthoLH(22.0f, 22.0f, 1.0f, 45.0f, lightProj);
        bcn::MatMul(lightView, lightProj, lightVP);

        Dx11SceneCB scb{};
        scb.camPosFog[0] = eye[0]; scb.camPosFog[1] = eye[1]; scb.camPosFog[2] = eye[2]; scb.camPosFog[3] = courtyardLights.fogDensity;
        scb.sunDir[0] = courtyardLights.sunDir[0]; scb.sunDir[1] = courtyardLights.sunDir[1]; scb.sunDir[2] = courtyardLights.sunDir[2];
        scb.sunCol[0] = courtyardLights.sunColor[0]; scb.sunCol[1] = courtyardLights.sunColor[1]; scb.sunCol[2] = courtyardLights.sunColor[2];
        scb.pt0Pos[0] = courtyardLights.pt0Pos[0]; scb.pt0Pos[1] = courtyardLights.pt0Pos[1]; scb.pt0Pos[2] = courtyardLights.pt0Pos[2];
        scb.pt0Col[0] = courtyardLights.pt0Color[0]; scb.pt0Col[1] = courtyardLights.pt0Color[1]; scb.pt0Col[2] = courtyardLights.pt0Color[2];
        scb.pt1Pos[0] = courtyardLights.pt1Pos[0]; scb.pt1Pos[1] = courtyardLights.pt1Pos[1]; scb.pt1Pos[2] = courtyardLights.pt1Pos[2];
        scb.pt1Col[0] = courtyardLights.pt1Color[0]; scb.pt1Col[1] = courtyardLights.pt1Color[1]; scb.pt1Col[2] = courtyardLights.pt1Color[2];
        scb.fogCol[0] = courtyardLights.fogColor[0]; scb.fogCol[1] = courtyardLights.fogColor[1]; scb.fogCol[2] = courtyardLights.fogColor[2];
        ctx->UpdateSubresource(sceneCb, 0, nullptr, &scb, 0, 0);

        const bool hasShadow = (shadowDsv != nullptr && shadowSrv != nullptr && shadowVs != nullptr);
        if (hasShadow) {
            ID3D11ShaderResourceView* nullSh = nullptr;
            ctx->PSSetShaderResources(2, 1, &nullSh); // detach SRV before binding DSV
            D3D11_VIEWPORT svp{ 0.0f, 0.0f, (float)kDx11ShadowSize, (float)kDx11ShadowSize, 0.0f, 1.0f };
            ctx->RSSetViewports(1, &svp);
            ctx->RSSetState(rsShadow);
            ctx->OMSetRenderTargets(0, nullptr, shadowDsv);
            ctx->ClearDepthStencilView(shadowDsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
            ctx->VSSetShader(shadowVs, nullptr, 0);
            ctx->VSSetConstantBuffers(1, 1, &objCb);
            ctx->PSSetShader(nullptr, nullptr, 0);

            for (const auto& d : courtyardDraws) {
                if (!d.castShadow) continue;
                float lmvp[16];
                bcn::MatMul(d.model, lightVP, lmvp);
                Dx11ObjCB ocb{};
                bcn::MatTranspose(lmvp, ocb.lightMvp);
                ctx->UpdateSubresource(objCb, 0, nullptr, &ocb, 0, 0);
                ctx->DrawIndexed(d.indexCount, d.indexOffset, 0);
            }
        }

        // Main Forward Pass
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, (float)targetW, (float)targetH, 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(nullptr);
        ctx->OMSetRenderTargets(1, &targetRtv, targetDsv);

        const float clearCol[4] = { 0.043f, 0.055f, 0.078f, 1.0f };
        ctx->ClearRenderTargetView(targetRtv, clearCol);
        ctx->ClearDepthStencilView(targetDsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

        ctx->VSSetShader(vs, nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &sceneCb);
        ctx->VSSetConstantBuffers(1, 1, &objCb);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, &sceneCb);
        ctx->PSSetConstantBuffers(1, 1, &objCb);

        ID3D11SamplerState* samps[2] = { samp, sampPoint ? sampPoint : samp };
        ctx->PSSetSamplers(0, 2, samps);
        if (hasShadow) ctx->PSSetShaderResources(2, 1, &shadowSrv);

        int mIdx = (activeMode >= 0 && activeMode < bcn::MODE_INTERACTIVE_COUNT) ? (int)activeMode : 0;
        for (const auto& d : courtyardDraws) {
            float mvp[16], lmvp[16];
            bcn::MatMul(d.model, vpMat, mvp);
            bcn::MatMul(d.model, lightVP, lmvp);
            Dx11ObjCB ocb{};
            bcn::MatTranspose(mvp, ocb.mvp);
            bcn::MatTranspose(d.model, ocb.model);
            bcn::MatTranspose(lmvp, ocb.lightMvp);
            ocb.matParam[0] = d.roughness;
            ocb.matParam[1] = d.metallic;
            ocb.matParam[2] = (float)kDx11ShadowSize;
            ocb.matParam[3] = hasShadow ? 1.0f : 0.0f;
            ocb.tintEmissive[0] = d.tint[0];
            ocb.tintEmissive[1] = d.tint[1];
            ocb.tintEmissive[2] = d.tint[2];
            ocb.tintEmissive[3] = d.emissive;
            ctx->UpdateSubresource(objCb, 0, nullptr, &ocb, 0, 0);

            ID3D11ShaderResourceView* diffSrv = (mIdx == bcn::MODE_BC5)
                ? ctDiff[d.mat][bcn::MODE_RAW]
                : (ctDiff[d.mat][mIdx] ? ctDiff[d.mat][mIdx] : ctDiff[d.mat][bcn::MODE_RAW]);
            ID3D11ShaderResourceView* normSrv = (mIdx == bcn::MODE_BC5 && ctNorm[d.mat][bcn::MODE_BC5])
                ? ctNorm[d.mat][bcn::MODE_BC5]
                : ctNorm[d.mat][bcn::MODE_RAW];
            ID3D11ShaderResourceView* pair[2] = { diffSrv, normSrv };
            ctx->PSSetShaderResources(0, 2, pair);

            ctx->DrawIndexed(d.indexCount, d.indexOffset, 0);
        }

        if (hasShadow) {
            ID3D11ShaderResourceView* nullSh = nullptr;
            ctx->PSSetShaderResources(2, 1, &nullSh);
        }
    }

    void RenderFrame(float /*dt*/, float angle, float sceneTimeSec, bcn::TexMode activeMode) {
        if (!rtv || !dsv || !ctx || !sc) return;
        RenderSceneToTargets(rtv, dsv, width, height, angle, sceneTimeSec, activeMode);
        sc->Present(presentInterval ? 1u : 0u, 0u);
    }

    bool CaptureCameraChecksum(float cameraTimeSec, bcn::TexMode activeMode,
                               std::string* outToken, const char* optionalPngPath = nullptr) {
        if (!dev || !ctx || !dsv || !outToken) return false;
        const UINT cw = (UINT)std::max(1, width);
        const UINT ch = (UINT)std::max(1, height);

        D3D11_TEXTURE2D_DESC td{};
        td.Width = cw; td.Height = ch; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        ID3D11Texture2D* offTex = nullptr;
        ID3D11RenderTargetView* offRtv = nullptr;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &offTex)) || !offTex) return false;
        if (FAILED(dev->CreateRenderTargetView(offTex, nullptr, &offRtv)) || !offRtv) {
            offTex->Release();
            return false;
        }

        D3D11_TEXTURE2D_DESC sd = td;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ID3D11Texture2D* stgTex = nullptr;
        if (FAILED(dev->CreateTexture2D(&sd, nullptr, &stgTex)) || !stgTex) {
            offRtv->Release();
            offTex->Release();
            return false;
        }

        RenderSceneToTargets(offRtv, dsv, (int)cw, (int)ch, cameraTimeSec * 0.75f, cameraTimeSec, activeMode);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->CopyResource(stgTex, offTex);

        bool ok = false;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(ctx->Map(stgTex, 0, D3D11_MAP_READ, 0, &mapped)) && mapped.pData) {
            std::vector<uint8_t> rgba((size_t)cw * (size_t)ch * 4u);
            const uint8_t* src = static_cast<const uint8_t*>(mapped.pData);
            for (UINT y = 0; y < ch; y++) {
                const uint8_t* srow = src + (size_t)y * mapped.RowPitch;
                uint8_t* drow = rgba.data() + (size_t)y * cw * 4u;
                std::memcpy(drow, srow, (size_t)cw * 4u);
                for (UINT x = 0; x < cw; x++) drow[x * 4 + 3] = 255u;
            }
            ctx->Unmap(stgTex, 0);

            bcn::RgbaChecksum cs = bcn::ComputeRgba8Checksum(rgba.data(), (int)cw, (int)ch);
            char prefix[64];
            std::snprintf(prefix, sizeof(prefix), "t=%.2fs (%s): ", cameraTimeSec, bcn::kModeNames[activeMode]);
            *outToken = std::string(prefix) + bcn::FormatRgbaChecksumToken(cs);
            if (optionalPngPath && optionalPngPath[0]) {
                bcn::WritePngBytes(optionalPngPath, rgba.data(), (int)cw, (int)ch, 4);
            }
            ok = true;
        }

        stgTex->Release();
        offRtv->Release();
        offTex->Release();
        return ok;
    }

    void Shutdown() {
        for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
            if (srvs[i]) { srvs[i]->Release(); srvs[i] = nullptr; }
            vramBytes[i] = 0;
            ctDiffVram[i] = 0;
            ctNormVram[i] = 0;
            for (int mat = 0; mat < bcn::MAT_COUNT; mat++) {
                if (ctDiff[mat][i]) { ctDiff[mat][i]->Release(); ctDiff[mat][i] = nullptr; }
                if (ctNorm[mat][i]) { ctNorm[mat][i]->Release(); ctNorm[mat][i] = nullptr; }
            }
        }
        if (shadowSrv) { shadowSrv->Release(); shadowSrv = nullptr; }
        if (shadowDsv) { shadowDsv->Release(); shadowDsv = nullptr; }
        if (rsShadow) { rsShadow->Release(); rsShadow = nullptr; }
        if (sampPoint) { sampPoint->Release(); sampPoint = nullptr; }
        if (samp) { samp->Release(); samp = nullptr; }
        if (objCb) { objCb->Release(); objCb = nullptr; }
        if (sceneCb) { sceneCb->Release(); sceneCb = nullptr; }
        if (cb) { cb->Release(); cb = nullptr; }
        if (ib) { ib->Release(); ib = nullptr; }
        if (vb) { vb->Release(); vb = nullptr; }
        if (il) { il->Release(); il = nullptr; }
        if (shadowVs) { shadowVs->Release(); shadowVs = nullptr; }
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
    ID_CHK_DUMP_PNG     = 210,
    ID_COMBO_SCENE      = 211,
    ID_COMBO_VSYNC      = 212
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
    HWND comboScene = nullptr;
    HWND comboRes = nullptr;
    HWND comboVsync = nullptr;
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
    bcn::BenchScene selectedScene = bcn::SCENE_CUBE;
    bcn::TexPreset selectedPreset = bcn::PRESET_MASONRY;
    int selectedResolution = 256;
    int presentInterval = 0;
    uint32_t texSeed = bcn::kDefaultTexSeed;
    bcn::TexMode activeMode = bcn::MODE_BC7;
    float angle = 0.0f;
    float sceneTimeSec = 0.0f;
    float lastLoopElapsed = 0.0f;
    double currentFps = 0.0;
    double lastFrameMs = 0.0;

    bool benchRunning = false;
    int benchStep = 0;
    double benchStepStart = 0.0;
    double benchFps[bcn::MODE_INTERACTIVE_COUNT]{};
    bcn::FormatTelemetrySummary benchResults[bcn::MODE_INTERACTIVE_COUNT]{};
    bcn::TelemetryTracker telemetry;
    std::string sceneChecksum;
    std::string activeShaderModel;
    int activeDraws = 1;
    int activeTris = 12;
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
    if (gApp.comboScene)        EnableWindow(gApp.comboScene, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.comboRes)          EnableWindow(gApp.comboRes, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.comboVsync)        EnableWindow(gApp.comboVsync, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.comboRt)           EnableWindow(gApp.comboRt, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.chkForceBc)        EnableWindow(gApp.chkForceBc, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.chkDumpPng)        EnableWindow(gApp.chkDumpPng, gApp.verifyRunning ? FALSE : TRUE);
}

static bool BenchHasMode(bcn::TexMode m) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.HasMode(m);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.HasMode(m);
    return gApp.dx11Bench.HasMode(m);
}

static size_t BenchModeDiffVram(bcn::TexMode m) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.ModeDiffVramBytes(m);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.ModeDiffVramBytes(m);
    return gApp.dx11Bench.ModeDiffVramBytes(m);
}

static size_t BenchModeNormVram(bcn::TexMode m) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.ModeNormVramBytes(m);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.ModeNormVramBytes(m);
    return gApp.dx11Bench.ModeNormVramBytes(m);
}

static size_t BenchModeVram(bcn::TexMode m) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.ModeVramBytes(m);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.ModeVramBytes(m);
    return gApp.dx11Bench.ModeVramBytes(m);
}

static const char* BenchActiveShaderModel() {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.ActiveShaderModel();
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.ActiveShaderModel();
    return gApp.dx11Bench.ActiveShaderModel();
}

static int BenchDrawCalls() {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.DrawCallsPerFrame();
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.DrawCallsPerFrame();
    return gApp.dx11Bench.DrawCallsPerFrame();
}

static int BenchTriangles() {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.TriangleCount();
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.TriangleCount();
    return gApp.dx11Bench.TriangleCount();
}

static bool BenchCaptureChecksum(float tSec, bcn::TexMode m, std::string* outToken, const char* optionalPngPath) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.CaptureCameraChecksum(tSec, m, outToken, optionalPngPath);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.CaptureCameraChecksum(tSec, m, outToken, optionalPngPath);
    return gApp.dx11Bench.CaptureCameraChecksum(tSec, m, outToken, optionalPngPath);
}

static void FillFormatTelemetryMeta(bcn::FormatTelemetrySummary* sum, int modeIdx) {
    if (!sum) return;
    bcn::TexMode m = (bcn::TexMode)modeIdx;
    sum->diffuseVramBytes = BenchModeDiffVram(m);
    sum->normalVramBytes = BenchModeNormVram(m);
    sum->totalVramBytes = sum->diffuseVramBytes + sum->normalVramBytes;
    if (gApp.selectedScene == bcn::SCENE_CUBE) {
        if (m == bcn::MODE_BC5) {
            sum->diffuseFmtLabel = "Normal Diag";
            sum->normalFmtLabel = "BC5";
        } else {
            sum->diffuseFmtLabel = (m == bcn::MODE_RAW) ? "RGBA8" :
                                   (m == bcn::MODE_BC1 ? "BC1" : (m == bcn::MODE_BC3 ? "BC3" : "BC7"));
            sum->normalFmtLabel = "--";
        }
    } else {
        if (m == bcn::MODE_BC5) {
            sum->diffuseFmtLabel = "RGBA8";
            sum->normalFmtLabel = "BC5";
        } else {
            sum->diffuseFmtLabel = (m == bcn::MODE_RAW) ? "RGBA8" :
                                   (m == bcn::MODE_BC1 ? "BC1" : (m == bcn::MODE_BC3 ? "BC3" : "BC7"));
            sum->normalFmtLabel = "RGBA8";
        }
    }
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
    const bcn::FormatTelemetrySummary& h = gApp.telemetry.cachedHud;
    double dispFps = h.valid ? h.avgFps : (gApp.benchResults[gApp.activeMode].valid ? gApp.benchResults[gApp.activeMode].avgFps : gApp.currentFps);
    double dispLow = h.valid ? h.onePercentLowFps : (gApp.benchResults[gApp.activeMode].valid ? gApp.benchResults[gApp.activeMode].onePercentLowFps : 0.0);
    double dispMs  = h.valid ? h.avgMs : gApp.lastFrameMs;
    const char* benchTag = gApp.benchRunning
        ? (gApp.telemetry.samples.empty() ? " [WARMUP]" : " [MEASURING]")
        : (gApp.benchDone ? " [COMPLETE]" : "");
    char buf[512];
    std::snprintf(buf, sizeof(buf),
        "%s %s | %s (%dx%d) | %s | Avg %.1f FPS (1%% Low %.1f, %.2f ms) | Draws %d Tris %d | VRAM %.1f KB | PInt %d%s | GPU: %s",
        bcn::ApiDisplayName(gApp.activeApi),
        bcn::VariantArchTag(),
        bcn::SceneTag(gApp.selectedScene),
        gApp.selectedResolution,
        gApp.selectedResolution,
        bcn::kModeNames[gApp.activeMode],
        dispFps,
        dispLow,
        dispMs,
        gApp.activeDraws,
        gApp.activeTris,
        (double)BenchModeVram(gApp.activeMode) / 1024.0,
        gApp.presentInterval,
        benchTag,
        c.gpuName.c_str());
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
    rep.driverVersion = c.driverVersion;
    rep.sceneName = bcn::SceneDisplayName(gApp.selectedScene);
    rep.shaderModel = gApp.activeShaderModel;
    rep.presentInterval = gApp.presentInterval;
    rep.textureSeed = gApp.texSeed;
    rep.sceneChecksum = gApp.sceneChecksum;
    rep.supBC1 = c.fmtSupported[bcn::DIAG_BC1];
    rep.supBC3 = c.fmtSupported[bcn::DIAG_BC3];
    rep.supBC4 = c.fmtSupported[bcn::DIAG_BC4];
    rep.supBC5 = c.fmtSupported[bcn::DIAG_BC5];
    rep.supBC6H = c.fmtSupported[bcn::DIAG_BC6H];
    rep.supBC7 = c.fmtSupported[bcn::DIAG_BC7];
    rep.preset = gApp.selectedPreset;
    rep.resolution = gApp.selectedResolution;
    rep.activeMode = gApp.activeMode;
    rep.liveFps = gApp.telemetry.cachedHud.valid ? gApp.telemetry.cachedHud.avgFps : gApp.currentFps;
    rep.liveOnePercentLowFps = gApp.telemetry.cachedHud.valid ? gApp.telemetry.cachedHud.onePercentLowFps : 0.0;
    rep.benchDone = gApp.benchDone;
    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
        rep.benchFps[i] = gApp.benchFps[i];
        rep.benchTelemetry[i] = gApp.benchResults[i];
    }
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

    int sceneIdx = gApp.comboScene ? (int)SendMessageA(gApp.comboScene, CB_GETCURSEL, 0, 0) : 0;
    gApp.selectedScene = (sceneIdx == 1) ? bcn::SCENE_COURTYARD : bcn::SCENE_CUBE;

    int resIdx = gApp.comboRes ? (int)SendMessageA(gApp.comboRes, CB_GETCURSEL, 0, 0) : 0;
    if (resIdx >= 0 && resIdx < 3) gApp.selectedResolution = bcn::kResolutions[resIdx];

    int vsIdx = gApp.comboVsync ? (int)SendMessageA(gApp.comboVsync, CB_GETCURSEL, 0, 0) : 0;
    gApp.presentInterval = (vsIdx == 1) ? 1 : 0;

    gApp.statusText = std::string("Initializing ") + bcn::ApiDisplayName(api) + " (" +
                      bcn::SceneDisplayName(gApp.selectedScene) + ") & encoding BCn textures...";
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
            initOk = gApp.dx9Bench.Init(gApp.renderHwnd, cw, ch, gApp.selectedScene, gApp.selectedPreset,
                                        gApp.selectedResolution, gApp.presentInterval, gApp.texSeed,
                                        gApp.caps[api], &err, &benchDiag);
        } else if (api == bcn::API_DX12) {
            initOk = gApp.dx12Bench.Init(gApp.renderHwnd, cw, ch, gApp.selectedScene, gApp.selectedPreset,
                                         gApp.selectedResolution, gApp.presentInterval, gApp.texSeed,
                                         gApp.caps[api], &err, &benchDiag);
        } else {
            initOk = gApp.dx11Bench.Init(gApp.renderHwnd, cw, ch, gApp.selectedScene, gApp.selectedPreset,
                                         gApp.selectedResolution, gApp.presentInterval, gApp.texSeed,
                                         gApp.caps[api], &err, &benchDiag);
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
    gApp.activeShaderModel = BenchActiveShaderModel();
    gApp.activeDraws = BenchDrawCalls();
    gApp.activeTris = BenchTriangles();
    gApp.sceneChecksum.clear();

    for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
        gApp.benchFps[i] = 0.0;
        gApp.benchResults[i] = bcn::FormatTelemetrySummary{};
        if (gApp.btnModes[i]) {
            EnableWindow(gApp.btnModes[i], BenchHasMode((bcn::TexMode)i) ? TRUE : FALSE);
        }
    }

    gApp.benchDone = false;
    gApp.benchRunning = true;
    gApp.benchStep = 0;
    gApp.activeMode = bcn::MODE_RAW;
    gApp.angle = 0.0f;
    gApp.sceneTimeSec = 0.0f;
    gApp.lastLoopElapsed = 0.0f;
    gApp.benchStepStart = NowMs();
    gApp.telemetry.ResetPass(gApp.benchStepStart);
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
            "Last 3D Bench (%s %s %dx%d): RGBA8 %.1f | BC1 %.1f | BC3 %.1f | BC5 %.1f | BC7 %.1f FPS",
            bcn::ApiDisplayName(gApp.activeApi),
            bcn::SceneTag(gApp.selectedScene),
            gApp.selectedResolution, gApp.selectedResolution,
            gApp.benchFps[0], gApp.benchFps[1], gApp.benchFps[2], gApp.benchFps[3], gApp.benchFps[4]);
        gApp.statusText = sbuf;
    } else {
        gApp.statusText = std::string("Ready (") + bcn::ApiDisplayName(gApp.activeApi) + ") - click Run Verification or Run 3D Benchmark.";
    }
    SetViewMode(STATE_LAUNCHER);
    SyncLauncherButtons();
}

static bool RenderBenchmarkFrame(float dt) {
    float prevT = gApp.lastLoopElapsed;
    gApp.angle += dt * 0.75f;
    gApp.sceneTimeSec += dt;
    float curT = std::fmod(gApp.sceneTimeSec, bcn::kCourtyardLoopSeconds);
    bool isSeam = (gApp.selectedScene == bcn::SCENE_COURTYARD) &&
                  ((prevT + dt >= bcn::kCourtyardLoopSeconds) || (curT < prevT));
    gApp.lastLoopElapsed = curT;

    if (gApp.activeApi == bcn::API_DX9) {
        gApp.dx9Bench.RenderFrame(dt, gApp.angle, gApp.sceneTimeSec, gApp.activeMode);
    } else if (gApp.activeApi == bcn::API_DX12) {
        gApp.dx12Bench.RenderFrame(dt, gApp.angle, gApp.sceneTimeSec, gApp.activeMode);
    } else {
        gApp.dx11Bench.RenderFrame(dt, gApp.angle, gApp.sceneTimeSec, gApp.activeMode);
    }
    return isSeam;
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
    RECT brandR{ 18, 14, kSidebarW - 18, 40 };
    DrawTextA(hdc, bcn::VariantAppTitle(), -1, &brandR, DT_LEFT | DT_SINGLELINE);

    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    RECT apiLbl{ 18, 46, kSidebarW - 18, 62 };
    DrawTextA(hdc, "Graphics API", -1, &apiLbl, DT_LEFT | DT_SINGLELINE);

    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    RECT gpuHdr{ 18, 94, kSidebarW - 18, 110 };
    DrawTextA(hdc, "Detected GPU", -1, &gpuHdr, DT_LEFT | DT_SINGLELINE);

    SelectObject(hdc, gApp.uiFont);
    SetTextColor(hdc, c.available ? RGB(15, 23, 42) : RGB(185, 28, 28));
    char gpuBlock[448];
    if (c.available) {
        std::snprintf(gpuBlock, sizeof(gpuBlock),
            "%s\n%s\nDrv: %s (0x%04X/0x%04X)",
            c.gpuName.c_str(), c.apiDetail.c_str(),
            c.driverVersion.empty() ? "--" : c.driverVersion.c_str(),
            c.vendorId, c.deviceId);
    } else {
        std::snprintf(gpuBlock, sizeof(gpuBlock),
            "%s\n%s",
            bcn::ApiDisplayName(gApp.activeApi),
            c.unavailableReason.c_str());
    }
    RECT gpuBody{ 18, 112, kSidebarW - 18, 170 };
    DrawTextA(hdc, gpuBlock, -1, &gpuBody, DT_LEFT | DT_WORDBREAK);

    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    RECT scnLbl{ 18, 176, kSidebarW - 18, 192 };
    DrawTextA(hdc, "Benchmark Scene", -1, &scnLbl, DT_LEFT | DT_SINGLELINE);

    RECT resLbl{ 18, 224, kSidebarW - 18, 240 };
    DrawTextA(hdc, "Texture Resolution", -1, &resLbl, DT_LEFT | DT_SINGLELINE);

    RECT vsLbl{ 18, 272, kSidebarW - 18, 288 };
    DrawTextA(hdc, "Present Interval", -1, &vsLbl, DT_LEFT | DT_SINGLELINE);

    RECT rtLbl{ 18, 320, kSidebarW - 18, 336 };
    DrawTextA(hdc, "Render Target", -1, &rtLbl, DT_LEFT | DT_SINGLELINE);

    SelectObject(hdc, gApp.monoFont);
    SetTextColor(hdc, RGB(100, 116, 139));
    char outNote[128];
    std::snprintf(outNote, sizeof(outNote), "Out: %s", bcn::VariantResultFilename(gApp.activeApi));
    RECT outR{ 18, ch - 26, kSidebarW - 14, ch - 8 };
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
    (void)ch;
    int yChkForce = 370;
    int yBtn1 = yChkForce + 52;
    int yBtn2 = yBtn1 + 40;
    int yBtn3 = yBtn2 + 40;
    int halfW = (kSidebarW - 36 - 8) / 2;
    if (gApp.comboApi)          MoveWindow(gApp.comboApi,          18, 64,        kSidebarW - 36, 160, TRUE);
    if (gApp.comboScene)        MoveWindow(gApp.comboScene,        18, 194,       kSidebarW - 36, 160, TRUE);
    if (gApp.comboRes)          MoveWindow(gApp.comboRes,          18, 242,       kSidebarW - 36, 160, TRUE);
    if (gApp.comboVsync)        MoveWindow(gApp.comboVsync,        18, 290,       kSidebarW - 36, 160, TRUE);
    if (gApp.comboRt)           MoveWindow(gApp.comboRt,           18, 338,       kSidebarW - 36, 160, TRUE);
    if (gApp.chkForceBc)        MoveWindow(gApp.chkForceBc,        18, yChkForce,      kSidebarW - 36, 20,  TRUE);
    if (gApp.chkDumpPng)        MoveWindow(gApp.chkDumpPng,        18, yChkForce + 24, kSidebarW - 36, 20,  TRUE);
    if (gApp.btnLaunchVerify)   MoveWindow(gApp.btnLaunchVerify,   18, yBtn1,          kSidebarW - 36, 34,  TRUE);
    if (gApp.btnLaunchRun)      MoveWindow(gApp.btnLaunchRun,      18, yBtn2,     kSidebarW - 36, 34,  TRUE);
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
        18, 64, kSidebarW - 36, 160, hWnd, (HMENU)(intptr_t)ID_COMBO_API, hInst, nullptr);
    SendMessageA(gApp.comboApi, CB_ADDSTRING, 0, (LPARAM)"Direct3D 11");
    SendMessageA(gApp.comboApi, CB_ADDSTRING, 0, (LPARAM)"Direct3D 9");
    SendMessageA(gApp.comboApi, CB_ADDSTRING, 0, (LPARAM)"Direct3D 12");
    SendMessageA(gApp.comboApi, CB_SETCURSEL, ApiToComboIdx(gApp.activeApi), 0);
    SendMessageA(gApp.comboApi, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.comboScene = CreateWindowA("COMBOBOX", "",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        18, 194, kSidebarW - 36, 160, hWnd, (HMENU)(intptr_t)ID_COMBO_SCENE, hInst, nullptr);
    SendMessageA(gApp.comboScene, CB_ADDSTRING, 0, (LPARAM)"Classic Cube (PBR Test)");
    SendMessageA(gApp.comboScene, CB_ADDSTRING, 0, (LPARAM)"Temple Courtyard (Game Scene)");
    SendMessageA(gApp.comboScene, CB_SETCURSEL, (gApp.selectedScene == bcn::SCENE_COURTYARD) ? 1 : 0, 0);
    SendMessageA(gApp.comboScene, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.comboRes = CreateWindowA("COMBOBOX", "",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        18, 242, kSidebarW - 36, 160, hWnd, (HMENU)(intptr_t)ID_COMBO_RES, hInst, nullptr);
    SendMessageA(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)"256 x 256 px");
    SendMessageA(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)"512 x 512 px");
    SendMessageA(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)"1024 x 1024 px");
    SendMessageA(gApp.comboRes, CB_SETCURSEL, 0, 0);
    SendMessageA(gApp.comboRes, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.comboVsync = CreateWindowA("COMBOBOX", "",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        18, 290, kSidebarW - 36, 160, hWnd, (HMENU)(intptr_t)ID_COMBO_VSYNC, hInst, nullptr);
    SendMessageA(gApp.comboVsync, CB_ADDSTRING, 0, (LPARAM)"0: Immediate (Uncapped)");
    SendMessageA(gApp.comboVsync, CB_ADDSTRING, 0, (LPARAM)"1: VSync On");
    SendMessageA(gApp.comboVsync, CB_SETCURSEL, (gApp.presentInterval != 0) ? 1 : 0, 0);
    SendMessageA(gApp.comboVsync, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.comboRt = CreateWindowA("COMBOBOX", "",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        18, 338, kSidebarW - 36, 160, hWnd, (HMENU)(intptr_t)ID_COMBO_RT, hInst, nullptr);
    SendMessageA(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)"Auto (f32 > f16 > b8)");
    SendMessageA(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)"f32 (R32G32B32A32_FLOAT)");
    SendMessageA(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)"f16 (R16G16B16A16_FLOAT)");
    SendMessageA(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)"b8 (R8G8B8A8_UNORM)");
    SendMessageA(gApp.comboRt, CB_SETCURSEL, 0, 0);
    SendMessageA(gApp.comboRt, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.chkForceBc = CreateWindowA("BUTTON", "Force BC (bypass caps)",
        WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
        18, 370, kSidebarW - 36, 20, hWnd, (HMENU)(intptr_t)ID_CHK_FORCE_BC, hInst, nullptr);
    SendMessageA(gApp.chkForceBc, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.chkDumpPng = CreateWindowA("BUTTON", "Dump PNG on fail",
        WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
        18, 394, kSidebarW - 36, 20, hWnd, (HMENU)(intptr_t)ID_CHK_DUMP_PNG, hInst, nullptr);
    SendMessageA(gApp.chkDumpPng, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.btnLaunchVerify = CreateWindowA("BUTTON", "Run Verification",
        WS_CHILD | WS_TABSTOP | BS_DEFPUSHBUTTON,
        18, 422, kSidebarW - 36, 34, hWnd, (HMENU)(intptr_t)ID_LAUNCH_VERIFY, hInst, nullptr);
    SendMessageA(gApp.btnLaunchVerify, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnLaunchRun = CreateWindowA("BUTTON", "Run 3D Benchmark",
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        18, 462, kSidebarW - 36, 34, hWnd, (HMENU)(intptr_t)ID_LAUNCH_RUN, hInst, nullptr);
    SendMessageA(gApp.btnLaunchRun, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    int halfW = (kSidebarW - 36 - 8) / 2;
    gApp.btnLaunchCopyCaps = CreateWindowA("BUTTON", "Copy Caps",
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        18, 502, halfW, 32, hWnd, (HMENU)(intptr_t)ID_LAUNCH_COPY_CAPS, hInst, nullptr);
    SendMessageA(gApp.btnLaunchCopyCaps, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.btnLaunchSave = CreateWindowA("BUTTON", "Save Report",
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        18 + halfW + 8, 502, halfW, 32, hWnd, (HMENU)(intptr_t)ID_LAUNCH_SAVE, hInst, nullptr);
    SendMessageA(gApp.btnLaunchSave, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.launcherCtrls = {
        gApp.comboApi, gApp.comboScene, gApp.comboRes, gApp.comboVsync, gApp.comboRt,
        gApp.chkForceBc, gApp.chkDumpPng,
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
            mmi->ptMinTrackSize.y = 620;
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
            } else if (id == ID_COMBO_SCENE && code == CBN_SELCHANGE) {
                int idx = (int)SendMessageA(gApp.comboScene, CB_GETCURSEL, 0, 0);
                gApp.selectedScene = (idx == 1) ? bcn::SCENE_COURTYARD : bcn::SCENE_CUBE;
            } else if (id == ID_COMBO_VSYNC && code == CBN_SELCHANGE) {
                int idx = (int)SendMessageA(gApp.comboVsync, CB_GETCURSEL, 0, 0);
                gApp.presentInterval = (idx == 1) ? 1 : 0;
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
                gApp.angle = 0.0f;
                gApp.sceneTimeSec = 0.0f;
                gApp.lastLoopElapsed = 0.0f;
                gApp.sceneChecksum.clear();
                gApp.benchStepStart = NowMs();
                gApp.telemetry.ResetPass(gApp.benchStepStart);
                gApp.activeMode = bcn::MODE_RAW;
                for (int i = 0; i < bcn::MODE_INTERACTIVE_COUNT; i++) {
                    gApp.benchFps[i] = 0.0;
                    gApp.benchResults[i] = bcn::FormatTelemetrySummary{};
                }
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
    gApp.selectedScene = cliOpt.scene;
    gApp.presentInterval = cliOpt.present_interval;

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
        CW_USEDEFAULT, CW_USEDEFAULT, 1060, 650, nullptr, nullptr, hInst, nullptr);

    CreateUIControls(gApp.hwnd, hInst);
    SwitchSelectedApi(gApp.activeApi);
    ShowWindow(gApp.hwnd, nCmdShow);

    MSG msg{};
    double lastTime = NowMs();

    while (true) {
        if (gApp.viewState == STATE_LAUNCHER) {
            BOOL r = GetMessageA(&msg, nullptr, 0, 0);
            if (r <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
            lastTime = NowMs();
            continue;
        }

        if (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) break;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        } else {
            double now = NowMs();
            double frameMs = std::max(0.05, now - lastTime);
            float dt = (float)(frameMs / 1000.0);
            gApp.lastFrameMs = frameMs;
            gApp.currentFps = 1000.0 / frameMs;
            lastTime = now;

            bool isSeam = RenderBenchmarkFrame(dt);

            if (gApp.benchRunning) {
                bool hudRefresh = gApp.telemetry.RecordFrame(now, frameMs, isSeam);
                if (hudRefresh) UpdateHudText();
            } else if ((now - gApp.telemetry.lastHudRefreshMs) >= bcn::kHudUpdateIntervalMs) {
                gApp.telemetry.lastHudRefreshMs = now;
                UpdateHudText();
            }

            if (gApp.benchRunning) {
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

                        // Deterministic camera-time (t=10.0s) checksum & optional PNG dump
                        std::string pngPath;
                        if (gApp.chkDumpPng && SendMessageA(gApp.chkDumpPng, BM_GETCHECK, 0, 0) == BST_CHECKED) {
                            CreateDirectoryA("BCnBench_Dumps", nullptr);
                            pngPath = std::string("BCnBench_Dumps/") + bcn::ApiTag(gApp.activeApi) + "_" +
                                      bcn::VariantArchTag() + "_" + bcn::SceneTag(gApp.selectedScene) + "_t10s.png";
                        }
                        BenchCaptureChecksum(bcn::kVerifyCameraTimeSec, bcn::MODE_RAW, &gApp.sceneChecksum,
                                             pngPath.empty() ? nullptr : pngPath.c_str());

                        UpdateHudText();
                        const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
                        const auto* br = gApp.benchResults;
                        char summary[1024];
                        std::snprintf(summary, sizeof(summary),
                            "3D Benchmark Complete (%s %s - %s)\n%s (%dx%d | PInt %d | Draws %d | Tris %d)\n\n"
                            "RGBA8: Avg %.1f FPS (%.2f ms) | 1%% Low %.1f FPS | VRAM %.1f KB\n"
                            "BC1  : Avg %.1f FPS (%.2f ms) | 1%% Low %.1f FPS | VRAM %.1f KB\n"
                            "BC3  : Avg %.1f FPS (%.2f ms) | 1%% Low %.1f FPS | VRAM %.1f KB\n"
                            "BC5  : Avg %.1f FPS (%.2f ms) | 1%% Low %.1f FPS | VRAM %.1f KB\n"
                            "BC7  : Avg %.1f FPS (%.2f ms) | 1%% Low %.1f FPS | VRAM %.1f KB\n\n"
                            "Checksum: %s",
                            bcn::ApiDisplayName(gApp.activeApi),
                            bcn::VariantArchTag(),
                            c.gpuName.c_str(),
                            bcn::SceneDisplayName(gApp.selectedScene),
                            gApp.selectedResolution, gApp.selectedResolution,
                            gApp.presentInterval,
                            gApp.activeDraws,
                            gApp.activeTris,
                            br[0].avgFps, br[0].avgMs, br[0].onePercentLowFps, (double)br[0].totalVramBytes / 1024.0,
                            br[1].avgFps, br[1].avgMs, br[1].onePercentLowFps, (double)br[1].totalVramBytes / 1024.0,
                            br[2].avgFps, br[2].avgMs, br[2].onePercentLowFps, (double)br[2].totalVramBytes / 1024.0,
                            br[3].avgFps, br[3].avgMs, br[3].onePercentLowFps, (double)br[3].totalVramBytes / 1024.0,
                            br[4].avgFps, br[4].avgMs, br[4].onePercentLowFps, (double)br[4].totalVramBytes / 1024.0,
                            gApp.sceneChecksum.empty() ? "N/A" : gApp.sceneChecksum.c_str());
                        MessageBoxA(gApp.hwnd, summary, bcn::VariantWindowTitle(gApp.activeApi), MB_OK | MB_ICONINFORMATION);
                    } else {
                        gApp.activeMode = (bcn::TexMode)gApp.benchStep;
                        gApp.benchStepStart = now;
                        gApp.telemetry.ResetPass(now);
                        UpdateHudText();
                    }
                }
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
