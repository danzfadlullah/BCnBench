// BCnBench.cpp — Classic Light Win32 Launcher & Unified Direct3D 9 / 11 / 12 Benchmark
// Supports both x64 (x86_64-w64-mingw32-g++) and x32 (i686-w64-mingw32-g++) builds.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <atomic>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_diag.hpp"
#include "bcn_dx9.hpp"
#include "bcn_dx12.hpp"
#include "bcn_dxvk_d3d11.hpp"
#include "bcn_dxvk_env.hpp"
#include "bcn_gl.hpp"
#include "bcn_vk.hpp"
#include "bcn_i18n.hpp"
#include "bcn_options.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"
#include "bcn_scene.hpp"
#include "bcn_unified_report.hpp"
#include "bcn_verify_progress.hpp"
#include "bcn_zip_bundle.hpp"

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

    bcn::ProbeDx11CapabilitiesFromDevice(dev, bcn::VariantAppTitle(), out);

    if (ctx) ctx->Release();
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
    ID_BTN_BACK          = 100,
    ID_BTN_RAW           = 101,
    ID_BTN_BC1           = 102,
    ID_BTN_BC3           = 103,
    ID_BTN_BC5           = 104,
    ID_BTN_BC7           = 105,
    ID_BTN_RERUN         = 106,
    ID_BTN_SAVE          = 107,
    ID_TAB_DX9           = 201,
    ID_TAB_DX11          = 202,
    ID_TAB_DX12          = 203,
    ID_COMBO_LANG        = 204,
    ID_LAUNCH_VERIFY     = 205,
    ID_TOGGLE_TECH       = 206,
    ID_LAUNCH_RUN        = 207,
    ID_TOGGLE_ADV        = 208,
    ID_COMBO_SCENE       = 209,
    ID_COMBO_RES         = 210,
    ID_COMBO_VSYNC       = 211,
    ID_COMBO_RT          = 212,
    ID_CHK_FORCE_BC      = 213,
    ID_CHK_DUMP_PNG      = 214,
    ID_CHK_DX12_HEAVY    = 215,
    ID_LAUNCH_COPY_CAPS  = 216,
    ID_LAUNCH_SAVE       = 217,
    ID_LAUNCH_RUN_ALL    = 218,
    ID_TAB_OVERVIEW      = 219,
    ID_TAB_GL            = 220,
    ID_TAB_VK            = 221,
    ID_OVERVIEW_COPY     = 222,
    ID_EXIT_APP          = 223,
    ID_CHK_DX12_PIPELIB  = 224,
    ID_CHK_DX12_PSO_BURST = 225
};

static constexpr int kTopBarH = 46;
static constexpr int kToolbarH = 64;

struct AppState {
    HINSTANCE hInst = nullptr;
    HWND hwnd = nullptr;
    HWND renderHwnd = nullptr;

    HFONT uiFont = nullptr;
    HFONT uiBoldFont = nullptr;
    HFONT titleFont = nullptr;
    HFONT monoFont = nullptr;

    // Classic Light theme brushes
    HBRUSH bgBrush = nullptr;
    HBRUSH sidebarBrush = nullptr;
    HBRUSH cardBrush = nullptr;
    HBRUSH topBarBrush = nullptr;

    std::vector<HWND> launcherCtrls;
    HWND btnTabDx9 = nullptr;
    HWND btnTabDx11 = nullptr;
    HWND btnTabDx12 = nullptr;
    HWND btnTabOverview = nullptr;
    HWND btnTabGl = nullptr;
    HWND btnTabVk = nullptr;
    HWND btnOverviewCopy = nullptr;
    HWND btnExitApp = nullptr;
    HWND comboLang = nullptr;
    HWND btnLaunchVerify = nullptr;
    HWND btnToggleTech = nullptr;
    HWND btnLaunchRun = nullptr;
    HWND btnToggleAdv = nullptr;
    HWND comboScene = nullptr;
    HWND comboRes = nullptr;
    HWND comboVsync = nullptr;
    HWND comboRt = nullptr;
    HWND chkForceBc = nullptr;
    HWND chkDumpPng = nullptr;
    HWND chkDx12Heavy = nullptr;
    HWND chkDx12Pipelib = nullptr;
    HWND chkDx12PsoBurst = nullptr;
    HWND btnLaunchCopyCaps = nullptr;
    HWND btnLaunchSave = nullptr;
    HWND btnLaunchRunAll = nullptr;

    bool showTechDetails = false;
    bool showAdvanced = false;

    std::vector<HWND> benchCtrls;
    HWND btnModes[bcn::MODE_INTERACTIVE_COUNT]{};
    HWND hudLabel = nullptr;

    bcn::GraphicsApi activeApi = bcn::API_DX11;
    bool viewOverview = true;
    bool viewSummary = false; // Run All Summary panel (shown automatically when a suite finishes)
    int ovScrollVk = 0;
    int ovScrollGl = 0;
    RECT ovVkView{}, ovVkTrack{}, ovVkThumb{};
    RECT ovGlView{}, ovGlTrack{}, ovGlThumb{};
    int ovVkMaxScroll = 0, ovGlMaxScroll = 0;
    int ovVkViewH = 0, ovGlViewH = 0;
    bool ovDragging = false;
    bool ovDragIsGl = false;
    int ovDragGrab = 0;
    bool suiteFollowApi = false; // follow the running API panel during a Run All started from Overview
    bool glProbePending = false;
    std::atomic<bool> glProbeAbandoned{false};
    bcn::ApiCapabilities caps[bcn::API_COUNT]{};
    bool hasVerifySummary[bcn::API_COUNT]{};
    bcn::VerifySummary lastVerify[bcn::API_COUNT]{};

    Dx11BenchContext dx11Bench;
    bcn::Dx9BenchContext dx9Bench;
    bcn::Dx12BenchContext dx12Bench;
    bcn::VkBenchContext vkBench;
    bcn::GlBenchContext glBench;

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
    bool verifyIsSuite = false;
    bool verifyClosing = false;
    int verifyAnimTick = 0;
    HANDLE verifyThread = nullptr;
    std::string lastBenchDiagErr;
    std::vector<std::string> lastBenchDiagLines;
    std::string statusText = "Ready - click Run Verification or Run 3D Benchmark.";
};

static constexpr UINT_PTR ID_TIMER_VERIFY_ANIM = 1001;
static constexpr UINT WM_APP_VERIFY_DONE = WM_APP + 10;
static constexpr UINT WM_APP_GLPROBE = WM_APP + 12;
static constexpr UINT_PTR IDT_GL_PROBE = 7702;
static constexpr UINT WM_APP_RUNALL_DONE = WM_APP + 11;

static AppState gApp;
static bcn::VerifyProgressTracker gVerifyProgress;

static double NowMs() {
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void EnsureApiProbed(bcn::GraphicsApi api) {
    if (gApp.caps[api].probed) return;
    if (api == bcn::API_DX9) bcn::ProbeCapabilitiesDx9(&gApp.caps[api]);
    else if (api == bcn::API_DX12) bcn::ProbeCapabilitiesDx12(&gApp.caps[api]);
    else if (api == bcn::API_GL) bcn::ProbeCapabilitiesGl(&gApp.caps[api]);
    else if (api == bcn::API_VK) bcn::ProbeCapabilitiesVk(&gApp.caps[api]);
    else ProbeCapabilitiesDx11(&gApp.caps[api]);
}

static void SyncLanguageUI() {
    bcn::UiLanguage l = bcn::GetCurrentLanguage();
    SetWindowTextW(gApp.hwnd, bcn::Utf8ToWide(bcn::VariantWindowTitle(gApp.activeApi)).c_str());
    if (gApp.btnTabDx9)  SetWindowTextW(gApp.btnTabDx9,  bcn::TrW(bcn::STR_TAB_DX9, l).c_str());
    if (gApp.btnTabDx11) SetWindowTextW(gApp.btnTabDx11, bcn::TrW(bcn::STR_TAB_DX11, l).c_str());
    if (gApp.btnTabDx12) SetWindowTextW(gApp.btnTabDx12, bcn::TrW(bcn::STR_TAB_DX12, l).c_str());
    if (gApp.btnTabOverview) SetWindowTextW(gApp.btnTabOverview, bcn::TrW(bcn::STR_TAB_OVERVIEW, l).c_str());
    if (gApp.btnTabGl) SetWindowTextW(gApp.btnTabGl, bcn::TrW(bcn::STR_TAB_GL, l).c_str());
    if (gApp.btnTabVk) SetWindowTextW(gApp.btnTabVk, bcn::TrW(bcn::STR_TAB_VK, l).c_str());
    if (gApp.btnOverviewCopy) SetWindowTextW(gApp.btnOverviewCopy, bcn::TrW(bcn::STR_OVERVIEW_COPY_INFO, l).c_str());
    if (gApp.btnExitApp) SetWindowTextW(gApp.btnExitApp, bcn::TrW(bcn::STR_BTN_EXIT, l).c_str());

    if (gApp.btnLaunchVerify)   SetWindowTextW(gApp.btnLaunchVerify,   bcn::TrW(bcn::STR_BTN_RUN_VERIFY, l).c_str());
    if (gApp.btnLaunchRunAll)   SetWindowTextW(gApp.btnLaunchRunAll,   bcn::TrW(bcn::STR_BTN_RUN_ALL, l).c_str());
    if (gApp.btnToggleTech)     SetWindowTextW(gApp.btnToggleTech, gApp.showTechDetails ? bcn::TrW(bcn::STR_BTN_TECH_DETAILS_HIDE, l).c_str() : bcn::TrW(bcn::STR_BTN_TECH_DETAILS_SHOW, l).c_str());

    if (gApp.btnLaunchRun) SetWindowTextW(gApp.btnLaunchRun, bcn::TrW(bcn::STR_BTN_RUN_BENCH, l).c_str());
    if (gApp.btnToggleAdv) SetWindowTextW(gApp.btnToggleAdv, gApp.showAdvanced ? bcn::TrW(bcn::STR_BTN_ADV_OPTIONS_HIDE, l).c_str() : bcn::TrW(bcn::STR_BTN_ADV_OPTIONS_SHOW, l).c_str());

    if (gApp.comboScene) {
        int cur = (int)SendMessageW(gApp.comboScene, CB_GETCURSEL, 0, 0);
        SendMessageW(gApp.comboScene, CB_RESETCONTENT, 0, 0);
        SendMessageW(gApp.comboScene, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_SCENE_CUBE, l).c_str());
        SendMessageW(gApp.comboScene, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_SCENE_COURTYARD, l).c_str());
        SendMessageW(gApp.comboScene, CB_SETCURSEL, cur >= 0 ? cur : 0, 0);
    }
    if (gApp.comboVsync) {
        int cur = (int)SendMessageW(gApp.comboVsync, CB_GETCURSEL, 0, 0);
        SendMessageW(gApp.comboVsync, CB_RESETCONTENT, 0, 0);
        SendMessageW(gApp.comboVsync, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_VSYNC_0, l).c_str());
        SendMessageW(gApp.comboVsync, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_VSYNC_1, l).c_str());
        SendMessageW(gApp.comboVsync, CB_SETCURSEL, cur >= 0 ? cur : 0, 0);
    }
    if (gApp.comboRt) {
        int cur = (int)SendMessageW(gApp.comboRt, CB_GETCURSEL, 0, 0);
        SendMessageW(gApp.comboRt, CB_RESETCONTENT, 0, 0);
        SendMessageW(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_RT_AUTO, l).c_str());
        SendMessageW(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_RT_F32, l).c_str());
        SendMessageW(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_RT_F16, l).c_str());
        SendMessageW(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_RT_B8, l).c_str());
        SendMessageW(gApp.comboRt, CB_SETCURSEL, cur >= 0 ? cur : 0, 0);
    }
    if (gApp.chkForceBc)   SetWindowTextW(gApp.chkForceBc,   bcn::TrW(bcn::STR_CHK_FORCE_BC, l).c_str());
    if (gApp.chkDumpPng)   SetWindowTextW(gApp.chkDumpPng,   bcn::TrW(bcn::STR_CHK_DUMP_PNG, l).c_str());
    if (gApp.chkDx12Heavy) SetWindowTextW(gApp.chkDx12Heavy, bcn::TrW(bcn::STR_CHK_DX12_HEAVY, l).c_str());
    if (gApp.chkDx12Pipelib) SetWindowTextW(gApp.chkDx12Pipelib, bcn::TrW(bcn::STR_CHK_DX12_PIPELIB, l).c_str());
    if (gApp.chkDx12PsoBurst) SetWindowTextW(gApp.chkDx12PsoBurst, bcn::TrW(bcn::STR_CHK_DX12_PSO_BURST, l).c_str());

    if (gApp.btnLaunchCopyCaps) SetWindowTextW(gApp.btnLaunchCopyCaps, bcn::TrW(bcn::STR_BTN_COPY_CAPS, l).c_str());
    if (gApp.btnLaunchSave)     SetWindowTextW(gApp.btnLaunchSave,     bcn::TrW(bcn::STR_BTN_SAVE_REPORT, l).c_str());
}

static void SyncLauncherButtons() {
    const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
    BOOL canRun = (c.available && !gApp.verifyRunning) ? TRUE : FALSE;
    if (gApp.btnLaunchVerify)   EnableWindow(gApp.btnLaunchVerify, canRun);
    if (gApp.btnLaunchRunAll)   EnableWindow(gApp.btnLaunchRunAll, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnLaunchRun)      EnableWindow(gApp.btnLaunchRun, canRun);
    if (gApp.btnLaunchCopyCaps) EnableWindow(gApp.btnLaunchCopyCaps, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnLaunchSave)     EnableWindow(gApp.btnLaunchSave, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnTabDx9)         EnableWindow(gApp.btnTabDx9, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnTabDx11)        EnableWindow(gApp.btnTabDx11, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnTabDx12)        EnableWindow(gApp.btnTabDx12, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnTabOverview)  EnableWindow(gApp.btnTabOverview, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnTabGl)        EnableWindow(gApp.btnTabGl, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnTabVk)        EnableWindow(gApp.btnTabVk, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnOverviewCopy) EnableWindow(gApp.btnOverviewCopy, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.btnExitApp)      EnableWindow(gApp.btnExitApp, TRUE);
    if (gApp.comboLang)         EnableWindow(gApp.comboLang, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.comboScene)        EnableWindow(gApp.comboScene, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.comboRes)          EnableWindow(gApp.comboRes, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.comboVsync)        EnableWindow(gApp.comboVsync, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.comboRt)           EnableWindow(gApp.comboRt, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.chkForceBc)        EnableWindow(gApp.chkForceBc, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.chkDumpPng)        EnableWindow(gApp.chkDumpPng, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.chkDx12Heavy)      EnableWindow(gApp.chkDx12Heavy, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.chkDx12Pipelib)    EnableWindow(gApp.chkDx12Pipelib, gApp.verifyRunning ? FALSE : TRUE);
    if (gApp.chkDx12PsoBurst)   EnableWindow(gApp.chkDx12PsoBurst, gApp.verifyRunning ? FALSE : TRUE);
}

static bool BenchHasMode(bcn::TexMode m) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.HasMode(m);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.HasMode(m);
    if (gApp.activeApi == bcn::API_GL) return gApp.glBench.HasMode(m);
    if (gApp.activeApi == bcn::API_VK) return gApp.vkBench.HasMode(m);
    return gApp.dx11Bench.HasMode(m);
}

static size_t BenchModeDiffVram(bcn::TexMode m) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.ModeDiffVramBytes(m);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.ModeDiffVramBytes(m);
    if (gApp.activeApi == bcn::API_GL) return gApp.glBench.ModeDiffVramBytes(m);
    if (gApp.activeApi == bcn::API_VK) return gApp.vkBench.ModeDiffVramBytes(m);
    return gApp.dx11Bench.ModeDiffVramBytes(m);
}

static size_t BenchModeNormVram(bcn::TexMode m) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.ModeNormVramBytes(m);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.ModeNormVramBytes(m);
    if (gApp.activeApi == bcn::API_GL) return gApp.glBench.ModeNormVramBytes(m);
    if (gApp.activeApi == bcn::API_VK) return gApp.vkBench.ModeNormVramBytes(m);
    return gApp.dx11Bench.ModeNormVramBytes(m);
}

static size_t BenchModeVram(bcn::TexMode m) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.ModeVramBytes(m);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.ModeVramBytes(m);
    if (gApp.activeApi == bcn::API_GL) return gApp.glBench.ModeVramBytes(m);
    if (gApp.activeApi == bcn::API_VK) return gApp.vkBench.ModeVramBytes(m);
    return gApp.dx11Bench.ModeVramBytes(m);
}

static const char* BenchActiveShaderModel() {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.ActiveShaderModel();
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.ActiveShaderModel();
    if (gApp.activeApi == bcn::API_GL) return gApp.glBench.ActiveShaderModel();
    if (gApp.activeApi == bcn::API_VK) return gApp.vkBench.ActiveShaderModel();
    return gApp.dx11Bench.ActiveShaderModel();
}

static int BenchDrawCalls() {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.DrawCallsPerFrame();
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.DrawCallsPerFrame();
    if (gApp.activeApi == bcn::API_GL) return gApp.glBench.DrawCallsPerFrame();
    if (gApp.activeApi == bcn::API_VK) return gApp.vkBench.DrawCallsPerFrame();
    return gApp.dx11Bench.DrawCallsPerFrame();
}

static int BenchTriangles() {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.TriangleCount();
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.TriangleCount();
    if (gApp.activeApi == bcn::API_GL) return gApp.glBench.TriangleCount();
    if (gApp.activeApi == bcn::API_VK) return gApp.vkBench.TriangleCount();
    return gApp.dx11Bench.TriangleCount();
}

static bool BenchCaptureChecksum(float tSec, bcn::TexMode m, std::string* outToken, const char* optionalPngPath) {
    if (gApp.activeApi == bcn::API_DX9) return gApp.dx9Bench.CaptureCameraChecksum(tSec, m, outToken, optionalPngPath);
    if (gApp.activeApi == bcn::API_DX12) return gApp.dx12Bench.CaptureCameraChecksum(tSec, m, outToken, optionalPngPath);
    if (gApp.activeApi == bcn::API_GL) return gApp.glBench.CaptureCameraChecksum(tSec, m, outToken, optionalPngPath);
    if (gApp.activeApi == bcn::API_VK) return gApp.vkBench.CaptureCameraChecksum(tSec, m, outToken, optionalPngPath);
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
    gApp.glBench.Shutdown();
    gApp.vkBench.Shutdown();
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

static void SetApiCardsVisible(bool show) {
    HWND ctrls[] = { gApp.btnLaunchVerify, gApp.btnToggleTech, gApp.comboScene, gApp.comboRes,
                     gApp.comboVsync, gApp.comboRt, gApp.chkForceBc, gApp.chkDumpPng,
                     gApp.btnLaunchRun, gApp.btnToggleAdv, gApp.btnLaunchCopyCaps, gApp.btnLaunchSave };
    for (HWND h : ctrls) {
        if (h) ShowWindow(h, show ? SW_SHOW : SW_HIDE);
    }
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
        if (hw) PostMessageW(hw, WM_APP_GLPROBE, 0, reinterpret_cast<LPARAM>(pending));
        else delete pending;
    }).detach();
}

static void SwitchToOverview() {
    gApp.viewOverview = true;
    gApp.viewSummary = false;
    gApp.ovScrollVk = 0;
    gApp.ovScrollGl = 0;
    EnsureApiProbed(bcn::API_VK);
    StartGlProbeAsync();
    SetApiCardsVisible(false);
    if (gApp.chkDx12Heavy) ShowWindow(gApp.chkDx12Heavy, SW_HIDE);
    if (gApp.chkDx12Pipelib) ShowWindow(gApp.chkDx12Pipelib, SW_HIDE);
    if (gApp.chkDx12PsoBurst) ShowWindow(gApp.chkDx12PsoBurst, SW_HIDE);
    if (gApp.btnOverviewCopy) ShowWindow(gApp.btnOverviewCopy, SW_SHOW);
    gApp.statusText = bcn::Tr(bcn::STR_OVERVIEW_STATUS_READY);
    if (gApp.hwnd) InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void SwitchToSummary() {
    gApp.viewSummary = true;
    gApp.viewOverview = false;
    SetApiCardsVisible(false);
    if (gApp.chkDx12Heavy) ShowWindow(gApp.chkDx12Heavy, SW_HIDE);
    if (gApp.chkDx12Pipelib) ShowWindow(gApp.chkDx12Pipelib, SW_HIDE);
    if (gApp.chkDx12PsoBurst) ShowWindow(gApp.chkDx12PsoBurst, SW_HIDE);
    if (gApp.btnOverviewCopy) ShowWindow(gApp.btnOverviewCopy, SW_HIDE);
    if (gApp.hwnd) InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void CopyOverviewInfoToClipboard() {
    EnsureApiProbed(bcn::API_VK);
    const bcn::ApiCapabilities& vk = gApp.caps[bcn::API_VK];
    const bcn::ApiCapabilities& gl = gApp.caps[bcn::API_GL];
    std::string text;
    if (!vk.capsClipboardReport.empty()) {
        text += vk.capsClipboardReport;
    } else if (vk.available) {
        text += "Vulkan Info\r\n" + vk.gpuName + " | Vulkan " + vk.vkApiVersion + " | " +
                vk.vkDriverName + " " + vk.vkDriverInfo + "\r\n";
    } else {
        text += "Vulkan Info\r\n" + vk.unavailableReason + "\r\n";
    }
    text += "\r\nOpenGL Info\r\n";
    if (!gl.capsClipboardReport.empty()) {
        text += gl.capsClipboardReport;
    } else if (gl.available) {
        text += gl.glVendor + " | " + gl.glRenderer + " | " + gl.glVersion +
                " | GLSL " + gl.glSlVersion + "\r\n";
    } else {
        text += (gl.probed ? gl.unavailableReason : std::string("not probed yet")) + "\r\n";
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
    gApp.statusText = clipOk ? "Overview info copied to clipboard" : "clipboard unavailable";
    if (gApp.hwnd) InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void SwitchSelectedApi(bcn::GraphicsApi nextApi) {
    gApp.activeApi = nextApi;
    gApp.viewOverview = false;
    gApp.viewSummary = false;
    SetApiCardsVisible(true);
    if (gApp.btnOverviewCopy) ShowWindow(gApp.btnOverviewCopy, SW_HIDE);
    EnsureApiProbed(nextApi);
    if (gApp.hwnd) {
        SetWindowTextW(gApp.hwnd, bcn::Utf8ToWide(bcn::VariantWindowTitle(nextApi)).c_str());
    }

    if (gApp.chkDx12Heavy) {
        ShowWindow(gApp.chkDx12Heavy, (nextApi == bcn::API_DX12 && gApp.showAdvanced) ? SW_SHOW : SW_HIDE);
    }
    if (gApp.chkDx12Pipelib) {
        ShowWindow(gApp.chkDx12Pipelib, (nextApi == bcn::API_DX12 && gApp.showAdvanced) ? SW_SHOW : SW_HIDE);
    }
    if (gApp.chkDx12PsoBurst) {
        ShowWindow(gApp.chkDx12PsoBurst, (nextApi == bcn::API_DX12 && gApp.showAdvanced) ? SW_SHOW : SW_HIDE);
    }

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
    if (gApp.hwnd) {
        InvalidateRect(gApp.hwnd, nullptr, FALSE);
    }
}

static int EmitDx11DeviceUnavailableResult(const bcn::Options& opt, const char* outPath, bcn::VerifySummary* summaryOut) {
    {
        FILE* cf = std::fopen(bcn::VariantCapsFilename(bcn::API_DX11), "wb");
        if (cf) {
            const char* msg = "Direct3D 11 unavailable (D3D11CreateDevice failed)\r\n";
            std::fwrite(msg, 1, std::strlen(msg), cf);
            std::fclose(cf);
        }
    }
    bcn::IncrementalResultWriter writer;
    writer.Open(outPath);
    int passCount = 0, failCount = 0, skippedCount = 0, requiredSkippedCount = 0;
    int infoSkippedCount = 0, notRunCount = 0, limitedCount = 0;
    auto emit = [&](const std::string& s) {
        writer.WriteLine(s);
        OutputDebugStringA((s + "\n").c_str());
    };
    char hdr[512];
    std::snprintf(hdr, sizeof(hdr),
        "%s 1.0.0 api=dx11 arch=%s adapter=Unknown D3D11 Adapter mode=%s rt=%s%s%s%s%s%s",
        bcn::VariantAppTitle(),
        bcn::VariantArchTag(),
        opt.quick ? "quick" : "full",
        bcn::RtPrefName(opt.rt_pref),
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
    bcn::AppendDx11DeviceUnavailableRows(opt, recordRow);
    emit(bcn::FormatEngageResultComment("dx11", bcn::CollectDxvkEngageInfo(bcn::API_DX11)));
    emit("# error=d3d11_create_device_failed");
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
    if (baseOpt.heavy) cmd += " --heavy";
    if (baseOpt.dx12_heavy) cmd += " --dx12-heavy";
    if (baseOpt.dx12_pipelib) cmd += " --dx12-pipelib";
    if (baseOpt.dx12_pso_burst) cmd += " --dx12-pso-burst";
    if (baseOpt.force_bc) cmd += " --force-bc";
    if (baseOpt.dump_png) cmd += " --dump-png";
    else cmd += " --no-dump-png";
    if (baseOpt.rt_pref != bcn::RT_AUTO) cmd += std::string(" --rt=") + bcn::RtPrefName(baseOpt.rt_pref);
    if (!baseOpt.sim.empty()) cmd += std::string(" --sim=") + baseOpt.sim;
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
            progress->RecordCaseResult(cname, df, ok, failed, skipped, notRun);
            if (parsedResult) *parsedResult = true;
        } else if (line.rfind("CAP ", 0) == 0) {
            progress->Heartbeat("cap_probe");
        } else if (!line.empty() && line[0] != '#') {
            progress->Heartbeat();
        }
    };
    auto pollOutFile = [&](bool flushTail) {
        if (!progress || !outFile || !outFile[0]) return;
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
                    if (!parsedResult) progress->Heartbeat();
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

static void RefreshUnifiedReportFromDisk(bool heavyMode) {
    const bcn::GraphicsApi apis[bcn::API_COUNT] = { bcn::API_DX9, bcn::API_DX11, bcn::API_DX12, bcn::API_GL, bcn::API_VK };
    const char* tags[bcn::API_COUNT] = { "DX9", "DX11", "DX12", "GL", "VK" };
    std::vector<bcn::ParsedApiResult> entries;
    for (int i = 0; i < (int)bcn::API_COUNT; i++) {
        const char* rp = bcn::VariantResultFilename(apis[i]);
        bcn::ParsedApiResult pr = bcn::LoadAndParseApiResultFile(tags[i], rp, false, 0);
        if (pr.fileFound) entries.push_back(pr);
    }
    if (!entries.empty()) {
        bcn::WriteUnifiedSuiteReportFile(
            bcn::UnifiedReportFilename(bcn::VariantArchTag()),
            entries, bcn::VariantArchTag(), heavyMode);
    }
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
            // Remove immediately so the next API subprocess does not delete or mix logs.
            DeleteFileA(full.c_str());
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }
}

static int RunUnifiedAllApis(const bcn::Options& opt, bool /*fromGui*/, bcn::VerifySummary perApiOut[bcn::API_COUNT],
                             bool* outBundledZip = nullptr,
                             bcn::VerifyProgressTracker* progress = nullptr) {
    const bcn::GraphicsApi apis[bcn::API_COUNT] = { bcn::API_DX9, bcn::API_DX11, bcn::API_DX12, bcn::API_GL, bcn::API_VK };
    const char* tags[bcn::API_COUNT] = { "DX9", "DX11", "DX12", "GL", "VK" };
    const std::string exePfx = bcn::CurrentExeLogPrefix();
    const char* archTag = bcn::VariantArchTag();
    const char* unifiedReportName = bcn::UnifiedReportFilename(archTag);
    const char* bundleZipName = bcn::UnifiedBundleFilename(archTag);

    // Clear stale single-file artifacts before starting Run All so the bundle reflects only this run.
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
            bcn::EstimateVerificationTotals(opt, api, &estTotal, estFmt);
            progress->BeginApiStep((int)api, tags[i], estTotal, estFmt, i + 1, (int)bcn::API_COUNT);
            progress->SetActiveLabel(std::string(tags[i]) + "_init", "starting");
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

    if (progress) {
        progress->SetActiveLabel("zip_bundle", "packaging");
    }

    // Include any PNG/image dumps in BCnBench_Dumps/ if present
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

    const bool heavyMode = (opt.heavy || opt.dx12_heavy);
    std::string unifiedBody = bcn::FormatUnifiedSuiteReport(entries, archTag, heavyMode);

    std::vector<std::string> manifestPaths;
    manifestPaths.reserve(collectedEntries.size() + 1);
    manifestPaths.push_back(unifiedReportName);
    for (const auto& ce : collectedEntries) {
        manifestPaths.push_back(ce.archivePath);
    }
    std::string finalReportBody = bcn::AppendBundleManifestSection(unifiedBody, manifestPaths);

    std::vector<bcn::ZipBundleEntry> finalZipEntries;
    finalZipEntries.reserve(collectedEntries.size() + 1);
    bcn::AddTextZipEntry(finalZipEntries, unifiedReportName, finalReportBody);
    for (auto& ce : collectedEntries) {
        finalZipEntries.push_back(std::move(ce));
    }

    bool bundledOk = bcn::WriteZipArchiveAtomic(bundleZipName, finalZipEntries);
    if (bundledOk) {
        for (const auto& lp : looseFilesToDelete) {
            DeleteFileA(lp.c_str());
        }
        CleanupWrapperLogsInKnownDirs(exePfx);
        for (const auto& dp : dumpFilesToDelete) {
            DeleteFileA(dp.c_str());
        }
        if (!dumpFilesToDelete.empty()) {
            RemoveDirectoryA("BCnBench_Dumps");
        }
    } else {
        // Fallback: keep all loose files and write unified plain-text report to disk.
        std::FILE* fp = std::fopen(unifiedReportName, "wb");
        if (fp) {
            std::fwrite(finalReportBody.data(), 1, finalReportBody.size(), fp);
            std::fflush(fp);
            std::fclose(fp);
        }
    }
    if (outBundledZip) *outBundledZip = bundledOk;

    if (totalFail > 0 || anyDied) return 1;
    if (totalReqSkip > 0) return 2;
    return 0;
}

static bcn::Options CollectLauncherVerifyOptions(bcn::GraphicsApi api) {
    bcn::Options opt{};
    opt.full = true;
    opt.verify = true;
    opt.api = api;
    int rtIdx = gApp.comboRt ? (int)SendMessageW(gApp.comboRt, CB_GETCURSEL, 0, 0) : 0;
    if (rtIdx == 1) opt.rt_pref = bcn::RT_F32;
    else if (rtIdx == 2) opt.rt_pref = bcn::RT_F16;
    else if (rtIdx == 3) opt.rt_pref = bcn::RT_B8;
    else opt.rt_pref = bcn::RT_AUTO;
    opt.force_bc = (gApp.chkForceBc && SendMessageW(gApp.chkForceBc, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opt.dump_png = (gApp.chkDumpPng && SendMessageW(gApp.chkDumpPng, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opt.dx12_heavy = (gApp.chkDx12Heavy && SendMessageW(gApp.chkDx12Heavy, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opt.dx12_pipelib = (gApp.chkDx12Pipelib && SendMessageW(gApp.chkDx12Pipelib, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opt.dx12_pso_burst = (gApp.chkDx12PsoBurst && SendMessageW(gApp.chkDx12PsoBurst, BM_GETCHECK, 0, 0) == BST_CHECKED);
    if (opt.dx12_heavy) opt.heavy = true;
    return opt;
}

struct VerifyWorkerArgs {
    HWND hwnd = nullptr;
    bcn::Options opt{};
    bcn::GraphicsApi api = bcn::API_DX11;
};

struct VerifyWorkerResult {
    bcn::GraphicsApi api = bcn::API_DX11;
    bcn::VerifySummary summary{};
    int exitCode = 2;
};

static DWORD WINAPI VerifyWorkerProc(LPVOID param) {
    VerifyWorkerArgs* argsPtr = static_cast<VerifyWorkerArgs*>(param);
    VerifyWorkerArgs args = *argsPtr;
    delete argsPtr;

    VerifyWorkerResult* res = new VerifyWorkerResult{};
    res->api = args.api;
    const char* outPath = bcn::VariantResultFilename(args.api);

    if (args.api == bcn::API_DX9) {
        res->exitCode = bcn::RunVerificationDx9(args.opt, outPath, &res->summary, &gVerifyProgress);
    } else if (args.api == bcn::API_DX12) {
        res->exitCode = bcn::RunVerificationDx12(args.opt, outPath, &res->summary, &gVerifyProgress);
    } else if (args.api == bcn::API_GL) {
        res->exitCode = bcn::RunVerificationGl(args.opt, outPath, &res->summary, &gVerifyProgress, &gApp.caps[bcn::API_GL]);
    } else if (args.api == bcn::API_VK) {
        res->exitCode = bcn::RunVerificationVk(args.opt, outPath, &res->summary, &gVerifyProgress, &gApp.caps[bcn::API_VK]);
    } else {
        bcn::PrepareDxvkVerifyEnvironment(args.opt, bcn::API_DX11);
        D3D_FEATURE_LEVEL reqLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
        D3D_FEATURE_LEVEL fl{};
        ID3D11Device* offDev = nullptr;
        ID3D11DeviceContext* offCtx = nullptr;
        if (SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                        reqLevels, 3, D3D11_SDK_VERSION, &offDev, &fl, &offCtx))) {
            res->exitCode = bcn::RunVerification(offDev, offCtx, args.opt, outPath, &res->summary, &gVerifyProgress);
            offCtx->Release();
            offDev->Release();
        } else {
            res->exitCode = EmitDx11DeviceUnavailableResult(args.opt, outPath, &res->summary);
        }
    }

    RefreshUnifiedReportFromDisk(args.opt.heavy || args.opt.dx12_heavy);
    gVerifyProgress.Finish();

    if (!gApp.verifyClosing && IsWindow(args.hwnd)) {
        if (!PostMessageW(args.hwnd, WM_APP_VERIFY_DONE, 0, reinterpret_cast<LPARAM>(res))) {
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

    RunAllWorkerResult* res = new RunAllWorkerResult{};
    res->exitCode = RunUnifiedAllApis(args.opt, true, res->perApi, &res->bundledZip, &gVerifyProgress);
    gVerifyProgress.Finish();

    if (!gApp.verifyClosing && IsWindow(args.hwnd)) {
        if (!PostMessageW(args.hwnd, WM_APP_RUNALL_DONE, 0, reinterpret_cast<LPARAM>(res))) {
            delete res;
        }
    } else {
        delete res;
    }
    return 0;
}

static std::string BuildLiveVerifyStatusText(const bcn::VerifyProgressSnapshot& snap) {
    const std::string dur = bcn::FormatDurationCompact(snap.elapsed_ms());
    char buf[256];
    const char* caseStr = snap.active_case.empty() ? "initializing" : snap.active_case.c_str();
    if (snap.is_stalled(bcn::kDefaultVerifyStallMs)) {
        double stallSec = (double)snap.stalled_ms() / 1000.0;
        std::snprintf(buf, sizeof(buf),
            "[!] STALL %.1fs (%s %d/%d) on %s | elapsed %s",
            stallSec, snap.api_tag.c_str(), snap.completed_cases, snap.total_cases, caseStr, dur.c_str());
    } else if (snap.is_suite) {
        std::snprintf(buf, sizeof(buf),
            "Suite [%d/%d %s] %d/%d: %s | elapsed %s",
            snap.suite_step, snap.suite_total, snap.api_tag.c_str(),
            snap.completed_cases, snap.total_cases, caseStr, dur.c_str());
    } else {
        std::snprintf(buf, sizeof(buf),
            "Verifying %s %d/%d: %s | elapsed %s",
            snap.api_tag.c_str(), snap.completed_cases, snap.total_cases, caseStr, dur.c_str());
    }
    return std::string(buf);
}

static void RunVerificationFromLauncher() {
    if (gApp.verifyRunning) return;
    bcn::GraphicsApi api = gApp.activeApi;
    EnsureApiProbed(api);
    if (!gApp.caps[api].available) {
        SyncLauncherButtons();
        return;
    }

    bcn::Options opt = CollectLauncherVerifyOptions(api);
    int estTotal = 0;
    int estFmt[bcn::DIAG_COUNT]{};
    bcn::EstimateVerificationTotals(opt, api, &estTotal, estFmt);
    gVerifyProgress.Start((int)api, bcn::ApiDisplayName(api), estTotal, estFmt, 0, false, 1, 1);

    gApp.verifyRunning = true;
    gApp.verifyIsSuite = false;
    gApp.verifyAnimTick = 0;
    gApp.statusText = BuildLiveVerifyStatusText(gVerifyProgress.Snapshot());
    SyncLauncherButtons();

    VerifyWorkerArgs* wargs = new VerifyWorkerArgs{ gApp.hwnd, opt, api };
    HANDLE hThread = CreateThread(nullptr, 0, VerifyWorkerProc, wargs, 0, nullptr);
    if (!hThread) {
        delete wargs;
        gVerifyProgress.Finish();
        gApp.verifyRunning = false;
        SyncLauncherButtons();
        gApp.statusText = "Failed to start verification worker thread.";
        InvalidateRect(gApp.hwnd, nullptr, FALSE);
        return;
    }
    gApp.verifyThread = hThread;
    SetTimer(gApp.hwnd, ID_TIMER_VERIFY_ANIM, 85, nullptr);
    InvalidateRect(gApp.hwnd, nullptr, FALSE);
}

static void RunAllSuiteFromLauncher() {
    if (gApp.verifyRunning) return;
    bcn::Options opt = CollectLauncherVerifyOptions(bcn::API_DX11);
    opt.api_all = true;

    int estTotal = 0;
    int estFmt[bcn::DIAG_COUNT]{};
    bcn::EstimateVerificationTotals(opt, bcn::API_DX9, &estTotal, estFmt);
    gVerifyProgress.Start(0, "DX9", estTotal, estFmt, 0, true, 1, 3);

    // Always follow the suite from the first API's panel so the running
    // case stays visible, wherever Run All was pressed from.
    gApp.suiteFollowApi = true;
    if (gApp.viewOverview || gApp.activeApi != bcn::API_DX9) SwitchSelectedApi(bcn::API_DX9);

    gApp.verifyRunning = true;
    gApp.verifyIsSuite = true;
    gApp.verifyAnimTick = 0;
    gApp.statusText = BuildLiveVerifyStatusText(gVerifyProgress.Snapshot());
    SyncLauncherButtons();

    RunAllWorkerArgs* wargs = new RunAllWorkerArgs{ gApp.hwnd, opt };
    HANDLE hThread = CreateThread(nullptr, 0, RunAllWorkerProc, wargs, 0, nullptr);
    if (!hThread) {
        delete wargs;
        gVerifyProgress.Finish();
        gApp.verifyRunning = false;
        gApp.verifyIsSuite = false;
        gApp.suiteFollowApi = false;
        SyncLauncherButtons();
        gApp.statusText = "Failed to start Run All worker thread.";
        InvalidateRect(gApp.hwnd, nullptr, FALSE);
        return;
    }
    gApp.verifyThread = hThread;
    SetTimer(gApp.hwnd, ID_TIMER_VERIFY_ANIM, 85, nullptr);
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
        } else if (api == bcn::API_GL) {
            initOk = gApp.glBench.Init(gApp.renderHwnd, cw, ch, gApp.selectedScene, gApp.selectedPreset,
                                       gApp.selectedResolution, gApp.presentInterval, gApp.texSeed,
                                       gApp.caps[api], &err, &benchDiag);
        } else if (api == bcn::API_VK) {
            initOk = gApp.vkBench.Init(gApp.renderHwnd, cw, ch, gApp.selectedScene, gApp.selectedPreset,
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
    } else if (gApp.activeApi == bcn::API_GL) {
        gApp.glBench.RenderFrame(dt, gApp.angle, gApp.sceneTimeSec, gApp.activeMode);
    } else if (gApp.activeApi == bcn::API_VK) {
        gApp.vkBench.RenderFrame(dt, gApp.angle, gApp.sceneTimeSec, gApp.activeMode);
    } else {
        gApp.dx11Bench.RenderFrame(dt, gApp.angle, gApp.sceneTimeSec, gApp.activeMode);
    }
    return isSeam;
}

static void DrawGdiSpinner(HDC hdc, int cx, int cy, int radius, int tick, COLORREF col, COLORREF bgCol) {
    constexpr double kPi = 3.14159265358979323846;
    const int r = (int)GetRValue(col), g = (int)GetGValue(col), b = (int)GetBValue(col);
    const int bgR = (int)GetRValue(bgCol), bgG = (int)GetGValue(bgCol), bgB = (int)GetBValue(bgCol);
    for (int s = 0; s < 8; s++) {
        int age = (tick - s) & 7;
        double alpha = 1.0 - (double)age * 0.11;
        if (alpha < 0.18) alpha = 0.18;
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

static void DrawSummaryCards(HDC hdc, int cw, int ch, bcn::UiLanguage lang, bool rtl) {
    int yCards = kTopBarH + 12;
    int cardPad = 18;
    int cardW = cw - 2 * cardPad;
    int cardH = ch - yCards - 38;
    UINT txtAlign = (rtl ? (DT_RIGHT | DT_RTLREADING) : DT_LEFT);

    DrawSolidBorderRect(hdc, cardPad, yCards, cardW, cardH, RGB(255, 255, 255), RGB(203, 213, 225));
    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    RECT titleR{ cardPad + 16, yCards + 12, cardPad + cardW - 16, yCards + 38 };
    DrawTextW(hdc, bcn::TrW(bcn::STR_RUNALL_SUMMARY_TITLE, lang).c_str(), -1, &titleR, txtAlign | DT_SINGLELINE);

    SelectObject(hdc, gApp.uiFont);
    int totalPass = 0, totalFail = 0, totalSkip = 0;
    int rowY = yCards + 54;
    for (int i = 0; i < (int)bcn::API_COUNT; i++) {
        bcn::GraphicsApi api = (bcn::GraphicsApi)i;
        const bcn::VerifySummary& ssum = gApp.lastVerify[i];
        bool has = gApp.hasVerifySummary[i];
        if (has) {
            totalPass += ssum.pass;
            totalFail += ssum.fail;
            totalSkip += ssum.skipped;
        }
        char line[256];
        if (has) {
            std::snprintf(line, sizeof(line), "%s: PASS %d | FAIL %d | SKIP %d",
                          bcn::ApiDisplayName(api), ssum.pass, ssum.fail, ssum.skipped);
            if (ssum.limited > 0) {
                std::snprintf(line + std::strlen(line), sizeof(line) - std::strlen(line), " | LIMITED %d", ssum.limited);
            }
            if (ssum.exit_code != 0) {
                std::snprintf(line + std::strlen(line), sizeof(line) - std::strlen(line), " (exit=%d)", ssum.exit_code);
            }
        } else {
            std::snprintf(line, sizeof(line), "%s: -", bcn::ApiDisplayName(api));
        }
        SetTextColor(hdc, (has && ssum.fail > 0) ? RGB(185, 28, 28) : RGB(15, 23, 42));
        RECT rowR{ cardPad + 16, rowY, cardPad + cardW - 16, rowY + 26 };
        DrawTextW(hdc, bcn::Utf8ToWide(line).c_str(), -1, &rowR, txtAlign | DT_SINGLELINE);
        rowY += 34;
    }

    char tot[256];
    std::snprintf(tot, sizeof(tot), "TOTAL: PASS %d | FAIL %d | SKIP %d", totalPass, totalFail, totalSkip);
    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, totalFail > 0 ? RGB(185, 28, 28) : RGB(15, 23, 42));
    RECT totR{ cardPad + 16, rowY + 8, cardPad + cardW - 16, rowY + 34 };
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
        const char* labels[7] = { "BC1", "BC2", "BC3", "BC4", "BC5", "BC6H", "BC7" };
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

    // Vulkan Info card
    DrawSolidBorderRect(hdc, cardAx, yCards, cardW, cardH, RGB(255, 255, 255), RGB(203, 213, 225));
    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    RECT vtR{ cardAx + 16, yCards + 12, cardAx + cardW - 16, yCards + 36 };
    DrawTextW(hdc, bcn::TrW(bcn::STR_OVERVIEW_VK_CARD, lang).c_str(), -1, &vtR, txtAlign | DT_SINGLELINE);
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
        body += L"CustomBorder: " + std::wstring(yn(vk.vkCustomBorderColor)) + L"\r\n";
        body += L"MirrorClamp: " + std::wstring(yn(vk.vkSamplerMirrorClamp)) + L"\r\n";
        body += L"DrawParams: " + std::wstring(yn(vk.vkDrawParams)) + L"\r\n";
        body += L"GeomShader: " + std::wstring(yn(vk.vkGeomShader)) + L"\r\n";
        body += L"TessShader: " + std::wstring(yn(vk.vkTessShader)) + L"\r\n";
        body += L"Anisotropy: " + std::wstring(yn(vk.vkSamplerAniso)) + L"\r\n";
        body += L"PipelineStats: " + std::wstring(yn(vk.vkPipelineStats)) + L"\r\n";
        body += L"TexCompBC: " + std::wstring(yn(vk.vkTexCompBC)) + L"\r\n";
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

    // OpenGL Info card
    DrawSolidBorderRect(hdc, cardBx, yCards, cardW, cardH, RGB(255, 255, 255), RGB(203, 213, 225));
    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    RECT gtR{ cardBx + 16, yCards + 12, cardBx + cardW - 16, yCards + 36 };
    DrawTextW(hdc, bcn::TrW(bcn::STR_OVERVIEW_GL_CARD, lang).c_str(), -1, &gtR, txtAlign | DT_SINGLELINE);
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
        body += L"S3TC: " + std::wstring(yn(gl.glS3tc)) + L"\r\n";
        body += L"RGTC: " + std::wstring(yn(gl.glRgtc)) + L"\r\n";
        body += L"BPTC: " + std::wstring(yn(gl.glBptc)) + L"\r\n";
        body += L"BaseVertex: " + std::wstring(yn(gl.glBaseVertex)) + L"\r\n";
        body += L"BaseInstance: " + std::wstring(yn(gl.glBaseInstance)) + L"\r\n";
        body += L"Tessellation: " + std::wstring(yn(gl.glTessShader)) + L"\r\n";
        body += L"GeometryShader: " + std::wstring(yn(gl.glGeomShader)) + L"\r\n";
        body += L"PrimitiveRestart: " + std::wstring(yn(gl.glPrimRestart)) + L"\r\n";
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

    bcn::UiLanguage lang = bcn::GetCurrentLanguage();
    bool rtl = bcn::IsRtl(lang);
    const bcn::ApiCapabilities& c = gApp.caps[gApp.activeApi];
    const bool hasVerify = gApp.hasVerifySummary[gApp.activeApi];
    const bcn::VerifySummary& vs = gApp.lastVerify[gApp.activeApi];
    const bcn::VerifyProgressSnapshot liveSnap = gApp.verifyRunning
        ? gVerifyProgress.Snapshot()
        : bcn::VerifyProgressSnapshot{};
    const bool liveStalled = gApp.verifyRunning && liveSnap.is_stalled(bcn::kDefaultVerifyStallMs);

    FillRect(hdc, &full, gApp.bgBrush);

    // --- Top Bar (Tabs + Language Switcher) ---
    RECT topBarR{ 0, 0, cw, kTopBarH };
    FillRect(hdc, &topBarR, gApp.topBarBrush ? gApp.topBarBrush : gApp.sidebarBrush);
    HPEN topDivPen = CreatePen(PS_SOLID, 1, RGB(203, 213, 225));
    HGDIOBJ oldP = SelectObject(hdc, topDivPen);
    MoveToEx(hdc, 0, kTopBarH - 1, nullptr);
    LineTo(hdc, cw, kTopBarH - 1);
    SelectObject(hdc, oldP);
    DeleteObject(topDivPen);

    // Active Tab accent underline (3px)
    int tabW = std::min(110, std::max(72, (cw - 36 - 200 - 14 - 104 - 178 - 6 * 5) / 6));
    int tabGap = 6;
    int activeTabIdx = gApp.viewOverview ? 0 : (1 + (int)gApp.activeApi);
    int actX = 0;
    int actW = tabW;
    if (gApp.viewSummary) {
        actW = 200;
        actX = !rtl ? (18 + tabW * 6 + tabGap * 5 + 14)
                    : (cw - 18 - tabW * 6 - tabGap * 5 - 14 - 200);
    } else if (!rtl) {
        actX = 18 + activeTabIdx * (tabW + tabGap);
    } else {
        actX = cw - 18 - (activeTabIdx + 1) * tabW - activeTabIdx * tabGap;
    }
    RECT actR{ actX, kTopBarH - 3, actX + actW, kTopBarH };
    HBRUSH actBr = CreateSolidBrush(RGB(2, 132, 199));
    FillRect(hdc, &actR, actBr);
    DeleteObject(actBr);

    // Language label in Top Bar
    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    SetBkMode(hdc, TRANSPARENT);
    RECT langLblR;
    if (!rtl) {
        langLblR = { cw - 290, 8, cw - 184, 38 };
        DrawTextW(hdc, bcn::TrW(bcn::STR_LANGUAGE, lang).c_str(), -1, &langLblR, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    } else {
        langLblR = { 184, 8, 290, 38 };
        DrawTextW(hdc, bcn::TrW(bcn::STR_LANGUAGE, lang).c_str(), -1, &langLblR, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_RTLREADING);
    }

    // --- Two-Card Dashboard Layout ---
    int yCards = kTopBarH + 12;
    int cardPad = 18;
    int cardGap = 16;
    int cardW = std::max(380, (cw - 2 * cardPad - cardGap) / 2);
    int cardH = ch - yCards - 38;
    int cardAx = !rtl ? cardPad : (cardPad + cardW + cardGap);
    int cardBx = !rtl ? (cardPad + cardW + cardGap) : cardPad;

    UINT txtAlign = (rtl ? (DT_RIGHT | DT_RTLREADING) : DT_LEFT) | DT_SINGLELINE;

    if (gApp.viewSummary) {
        DrawSummaryCards(hdc, cw, ch, lang, rtl);
    } else if (gApp.viewOverview) {
        DrawOverviewCards(hdc, cw, ch, lang, rtl);
    } else {
    // ==========================================
    // CARD A: Direct3D Compatibility & Verification
    // ==========================================
    DrawSolidBorderRect(hdc, cardAx, yCards, cardW, cardH, RGB(255, 255, 255), RGB(203, 213, 225));

    // Card A Title
    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    std::wstring cardATitle = bcn::Utf8ToWide(bcn::ApiDisplayName(gApp.activeApi)) + L" " + bcn::TrW(bcn::STR_SEC_COMPAT, lang);
    RECT aTitleR{ cardAx + 16, yCards + 12, cardAx + cardW - 16, yCards + 36 };
    DrawTextW(hdc, cardATitle.c_str(), -1, &aTitleR, txtAlign);

    // Status Banner (Live animated / Stall alert / Pass / Fail)
    int bannerY = yCards + 42;
    int bannerH = 56;
    int bannerX = cardAx + 16;
    int bannerW = cardW - 32;

    COLORREF banBg, banBorder, banText;
    std::wstring banTitle, banSub;
    if (gApp.verifyRunning) {
        std::string durStr = bcn::FormatDurationCompact(liveSnap.elapsed_ms());
        std::string activeCase = liveSnap.active_case.empty() ? "initializing" : liveSnap.active_case;
        if (!liveSnap.active_substep.empty()) {
            activeCase += " (" + liveSnap.active_substep + ")";
        }
        char subBuf[256];
        if (liveStalled) {
            banBg = RGB(255, 251, 235);
            banBorder = ((gApp.verifyAnimTick / 4) & 1) == 0 ? RGB(245, 158, 11) : RGB(217, 119, 6);
            banText = RGB(180, 83, 9);
            banTitle = bcn::TrW(bcn::STR_CARD_STALL_TITLE, lang);
            double stallSec = (double)liveSnap.stalled_ms() / 1000.0;
            std::snprintf(subBuf, sizeof(subBuf), "%.1fs no progress on %s | %s %d/%d | %s",
                          stallSec, activeCase.c_str(), liveSnap.api_tag.c_str(),
                          liveSnap.completed_cases, liveSnap.total_cases, durStr.c_str());
        } else {
            banBg = RGB(239, 246, 255);
            banBorder = RGB(147, 197, 253);
            banText = RGB(30, 64, 175);
            banTitle = bcn::TrW(bcn::STR_CARD_RUNNING_TITLE, lang) + L": " + bcn::Utf8ToWide(activeCase);
            if (liveSnap.is_suite) {
                std::snprintf(subBuf, sizeof(subBuf), "[%d/%d %s] %d/%d - %s | %s",
                              liveSnap.suite_step, liveSnap.suite_total, liveSnap.api_tag.c_str(),
                              liveSnap.completed_cases, liveSnap.total_cases,
                              activeCase.c_str(), durStr.c_str());
            } else {
                std::snprintf(subBuf, sizeof(subBuf), "%s %d/%d - %s | %s",
                              liveSnap.api_tag.c_str(),
                              liveSnap.completed_cases, liveSnap.total_cases,
                              activeCase.c_str(), durStr.c_str());
            }
        }
        banSub = bcn::Utf8ToWide(subBuf);
    } else if (!c.available) {
        banBg = RGB(254, 242, 242); banBorder = RGB(254, 202, 202); banText = RGB(153, 27, 27);
        banTitle = bcn::TrW(bcn::STR_CARD_UNAVAIL_TITLE, lang);
        banSub = bcn::Utf8ToWide(c.unavailableReason);
    } else if (hasVerify) {
        if (vs.fail == 0) {
            banBg = RGB(240, 253, 244); banBorder = RGB(187, 247, 208); banText = RGB(22, 101, 52);
            banTitle = bcn::TrW(bcn::STR_CARD_ALL_PASSED_TITLE, lang);
            banSub = std::to_wstring(vs.pass) + L" " + bcn::TrW(bcn::STR_STAT_PASS, lang) + L" (" + std::to_wstring(vs.skipped) + L" " + bcn::TrW(bcn::STR_STAT_SKIP, lang) + L")";
        } else {
            banBg = RGB(254, 242, 242); banBorder = RGB(254, 202, 202); banText = RGB(153, 27, 27);
            banTitle = bcn::TrW(bcn::STR_CARD_FAIL_TITLE, lang);
            banSub = std::to_wstring(vs.fail) + L" " + bcn::TrW(bcn::STR_STAT_FAIL, lang) + L" / " + std::to_wstring(vs.pass) + L" " + bcn::TrW(bcn::STR_STAT_PASS, lang);
        }
    } else {
        banBg = RGB(240, 249, 255); banBorder = RGB(186, 230, 253); banText = RGB(3, 105, 161);
        banTitle = bcn::TrW(bcn::STR_CARD_READY_TITLE, lang);
        banSub = bcn::TrW(bcn::STR_CARD_READY_SUB, lang);
    }
    DrawSolidBorderRect(hdc, bannerX, bannerY, bannerW, bannerH, banBg, banBorder);

    int textLeft = bannerX + 12;
    int textRight = bannerX + bannerW - 12;
    if (gApp.verifyRunning) {
        int iconCx = !rtl ? (bannerX + 24) : (bannerX + bannerW - 24);
        int iconCy = bannerY + 25;
        if (liveStalled) {
            DrawGdiStallWarningIcon(hdc, iconCx, iconCy, 10, gApp.verifyAnimTick);
        } else {
            DrawGdiSpinner(hdc, iconCx, iconCy, 10, gApp.verifyAnimTick, RGB(2, 132, 199), banBg);
        }
        if (!rtl) textLeft += 28;
        else textRight -= 28;
    }

    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, banText);
    RECT btr{ textLeft, bannerY + 5, textRight, bannerY + 26 };
    DrawTextW(hdc, banTitle.c_str(), -1, &btr, txtAlign);
    SelectObject(hdc, gApp.uiFont);
    RECT bsr{ textLeft, bannerY + 26, textRight, bannerY + 46 };
    DrawTextW(hdc, banSub.c_str(), -1, &bsr, txtAlign | DT_END_ELLIPSIS);

    if (gApp.verifyRunning) {
        int barX0 = bannerX + 1;
        int barX1 = bannerX + bannerW - 1;
        int barW0 = std::max(10, barX1 - barX0);
        int barY0 = bannerY + bannerH - 6;
        int barY1 = bannerY + bannerH - 1;
        RECT trackR{ barX0, barY0, barX1, barY1 };
        HBRUSH trBr = CreateSolidBrush(liveStalled ? RGB(253, 230, 138) : RGB(219, 234, 254));
        FillRect(hdc, &trackR, trBr);
        DeleteObject(trBr);

        float frac = liveSnap.fraction();
        int fillW = (int)(barW0 * std::max(0.0f, std::min(1.0f, frac)));
        if (fillW < 18) fillW = std::min(barW0, 18);
        RECT fillR{ !rtl ? barX0 : (barX1 - fillW), barY0, !rtl ? (barX0 + fillW) : barX1, barY1 };
        COLORREF baseFillC = liveStalled
            ? (((gApp.verifyAnimTick / 4) & 1) == 0 ? RGB(245, 158, 11) : RGB(217, 119, 6))
            : RGB(2, 132, 199);
        HBRUSH fBr = CreateSolidBrush(baseFillC);
        FillRect(hdc, &fillR, fBr);
        DeleteObject(fBr);

        if (!liveStalled && barW0 > 36) {
            int sweepSpan = 36;
            int sweepX = barX0 + ((gApp.verifyAnimTick * 9) % (barW0 - sweepSpan));
            RECT swR{ sweepX, barY0, std::min(barX1, sweepX + sweepSpan), barY1 };
            HBRUSH swBr = CreateSolidBrush(RGB(56, 189, 248));
            FillRect(hdc, &swR, swBr);
            DeleteObject(swBr);
        }
    }

    // Beginner Format Badges Row (BC1..BC7)
    int badgeY = bannerY + bannerH + 8;
    int badgeCount = bcn::DIAG_COUNT;
    int bGap = 4;
    int bW = (bannerW - (badgeCount - 1) * bGap) / badgeCount;

    struct RowSpec { const char* label; bool hw; bool na; bcn::DiagFamily fam; const char* limit; };
    const RowSpec specs[bcn::DIAG_COUNT] = {
        { "BC1",  c.fmtSupported[bcn::DIAG_BC1],  c.fmtApiInapplicable[bcn::DIAG_BC1],  bcn::DIAG_BC1, "0.0300*" },
        { "BC2",  c.fmtSupported[bcn::DIAG_BC2],  c.fmtApiInapplicable[bcn::DIAG_BC2],  bcn::DIAG_BC2, "0.0235" },
        { "BC3",  c.fmtSupported[bcn::DIAG_BC3],  c.fmtApiInapplicable[bcn::DIAG_BC3],  bcn::DIAG_BC3, "0.0235" },
        { "BC4",  c.fmtSupported[bcn::DIAG_BC4],  c.fmtApiInapplicable[bcn::DIAG_BC4],  bcn::DIAG_BC4, "0.0400*" },
        { "BC5",  c.fmtSupported[bcn::DIAG_BC5],  c.fmtApiInapplicable[bcn::DIAG_BC5],  bcn::DIAG_BC5, "0.0400*" },
        { "BC6H", c.fmtSupported[bcn::DIAG_BC6H], c.fmtApiInapplicable[bcn::DIAG_BC6H], bcn::DIAG_BC6H, "HDR Tol" },
        { "BC7",  c.fmtSupported[bcn::DIAG_BC7],  c.fmtApiInapplicable[bcn::DIAG_BC7],  bcn::DIAG_BC7, "0.0235" }
    };

    const bool liveMatchesTab = gApp.verifyRunning && (liveSnap.api == (int)gApp.activeApi);
    for (int i = 0; i < badgeCount; i++) {
        int bi = !rtl ? i : (badgeCount - 1 - i);
        const RowSpec& sp = specs[bi];
        const bcn::FormatDiagStats& st = vs.per_format[sp.fam];
        int bx = bannerX + i * (bW + bGap);
        COLORREF bBg, bBrd, bTxt;
        std::wstring bStat;
        if (gApp.verifyRunning && liveMatchesTab && !sp.na && c.available && sp.hw) {
            int fTot = liveSnap.fmt_total[sp.fam];
            int fDone = liveSnap.fmt_done[sp.fam];
            int fFail = liveSnap.fmt_fail[sp.fam];
            bool isActiveFmt = (liveSnap.active_fmt == (int)sp.fam);
            if (isActiveFmt && liveStalled) {
                bBg = RGB(255, 251, 235); bBrd = RGB(245, 158, 11); bTxt = RGB(180, 83, 9);
                bStat = L"STALL";
            } else if (fTot > 0 && fDone >= fTot && !isActiveFmt) {
                if (fFail > 0) {
                    bBg = RGB(254, 242, 242); bBrd = RGB(254, 202, 202); bTxt = RGB(220, 38, 38); bStat = L"FAIL";
                } else {
                    bBg = RGB(240, 253, 244); bBrd = RGB(187, 247, 208); bTxt = RGB(22, 101, 52); bStat = L"PASS";
                }
            } else if (isActiveFmt) {
                bool pulse = ((gApp.verifyAnimTick / 3) & 1) == 0;
                bBg = pulse ? RGB(219, 234, 254) : RGB(239, 246, 255);
                bBrd = RGB(2, 132, 199);
                bTxt = RGB(3, 105, 161);
                bStat = L"RUN";
            } else {
                bBg = RGB(241, 245, 249); bBrd = RGB(203, 213, 225); bTxt = RGB(100, 116, 139);
                bStat = L"WAIT";
            }
        } else if (sp.na) {
            bBg = RGB(241, 245, 249); bBrd = RGB(226, 232, 240); bTxt = RGB(148, 163, 184); bStat = L"N/A";
        } else if (!c.available || !sp.hw) {
            bBg = RGB(254, 242, 242); bBrd = RGB(254, 202, 202); bTxt = RGB(220, 38, 38); bStat = L"NO";
        } else if (hasVerify && st.total > 0) {
            if (st.fail > 0) {
                bBg = RGB(254, 242, 242); bBrd = RGB(254, 202, 202); bTxt = RGB(220, 38, 38); bStat = L"FAIL";
            } else {
                bBg = RGB(240, 253, 244); bBrd = RGB(187, 247, 208); bTxt = RGB(22, 101, 52); bStat = L"PASS";
            }
        } else {
            bBg = RGB(241, 245, 249); bBrd = RGB(203, 213, 225); bTxt = RGB(30, 41, 59); bStat = L"OK";
        }
        DrawSolidBorderRect(hdc, bx, badgeY, bW, 30, bBg, bBrd);
        SelectObject(hdc, gApp.uiBoldFont);
        SetTextColor(hdc, bTxt);
        RECT bLblR{ bx, badgeY + 1, bx + bW, badgeY + 15 };
        DrawTextA(hdc, sp.label, -1, &bLblR, DT_CENTER | DT_SINGLELINE);
        SelectObject(hdc, gApp.monoFont);
        RECT bStR{ bx, badgeY + 15, bx + bW, badgeY + 28 };
        DrawTextW(hdc, bStat.c_str(), -1, &bStR, DT_CENTER | DT_SINGLELINE);
    }

    // Detail Panel: 6-Column Grid when showTechDetails == true, else simplified card
    int dtY = yCards + 192;
    int dtW = cardW - 32;
    int dtH = cardH - 240;

    if (gApp.showTechDetails) {
        // Detailed 6-Column Table
        int hdrH = 26;
        int rowH = std::max(20, (dtH - hdrH - (gApp.activeApi == bcn::API_DX12 ? 26 : 8)) / bcn::DIAG_COUNT);
        int tblH = hdrH + rowH * bcn::DIAG_COUNT;
        DrawSolidBorderRect(hdc, bannerX, dtY, dtW, tblH, RGB(255, 255, 255), RGB(203, 213, 225));
        DrawSolidBorderRect(hdc, bannerX, dtY, dtW, hdrH, RGB(241, 245, 249), RGB(203, 213, 225));

        int cFmtX  = bannerX + 8;
        int cStatX = bannerX + (int)(dtW * 0.16);
        int cCapsX = bannerX + (int)(dtW * 0.32);
        int cDelX  = bannerX + (int)(dtW * 0.52);
        int cLimX  = bannerX + (int)(dtW * 0.68);
        int cBarX  = bannerX + (int)(dtW * 0.82);
        int cBarW  = bannerX + dtW - 8 - cBarX;

        SelectObject(hdc, gApp.uiBoldFont);
        SetTextColor(hdc, RGB(51, 65, 85));
        auto drawHdrCol = [&](int x, int w, bcn::StringId sid) {
            RECT hr{ x, dtY, x + w, dtY + hdrH };
            DrawTextW(hdc, bcn::TrW(sid, lang).c_str(), -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        };
        drawHdrCol(cFmtX,  60,  bcn::STR_TBL_FORMAT);
        drawHdrCol(cStatX, 70,  bcn::STR_TBL_STATUS);
        drawHdrCol(cCapsX, 85,  bcn::STR_TBL_CAPS);
        drawHdrCol(cDelX,  75,  bcn::STR_TBL_DELTA);
        drawHdrCol(cLimX,  70,  bcn::STR_TBL_LIMIT);
        drawHdrCol(cBarX,  cBarW, bcn::STR_TBL_PROGRESS);

        HPEN rowPen = CreatePen(PS_SOLID, 1, RGB(226, 232, 240));
        for (int i = 0; i < bcn::DIAG_COUNT; i++) {
            int ry = dtY + hdrH + i * rowH;
            if (i > 0) {
                HGDIOBJ op = SelectObject(hdc, rowPen);
                MoveToEx(hdc, bannerX + 1, ry, nullptr);
                LineTo(hdc, bannerX + dtW - 1, ry);
                SelectObject(hdc, op);
            }
            const RowSpec& sp = specs[i];
            const bcn::FormatDiagStats& st = vs.per_format[sp.fam];

            SelectObject(hdc, gApp.uiBoldFont);
            SetTextColor(hdc, RGB(15, 23, 42));
            RECT fr{ cFmtX, ry, cStatX - 4, ry + rowH };
            DrawTextA(hdc, sp.label, -1, &fr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            std::wstring statusLabel = bcn::TrW(bcn::STR_STAT_READY, lang);
            COLORREF statusCol = RGB(2, 132, 199);
            COLORREF barCol = RGB(148, 163, 184);
            float fillFrac = 1.0f;
            bool rowShimmer = false;
            char deltaStr[32] = "--";
            char limitStr[32];
            std::snprintf(limitStr, sizeof(limitStr), "%s", sp.limit);

            if (sp.na) {
                statusLabel = bcn::TrW(bcn::STR_STAT_NA, lang);
                statusCol = RGB(100, 116, 139);
                barCol = RGB(203, 213, 225);
                fillFrac = 0.0f;
                std::snprintf(limitStr, sizeof(limitStr), "--");
            } else if (!c.available || !sp.hw) {
                statusLabel = bcn::TrW(bcn::STR_STAT_UNAVAIL, lang);
                statusCol = RGB(220, 38, 38);
                barCol = RGB(239, 68, 68);
                fillFrac = 0.2f;
            }

            if (gApp.verifyRunning && !sp.na && c.available && sp.hw) {
                if (liveMatchesTab) {
                    int fTot = liveSnap.fmt_total[sp.fam];
                    int fDone = liveSnap.fmt_done[sp.fam];
                    int fFail = liveSnap.fmt_fail[sp.fam];
                    bool isActiveFmt = (liveSnap.active_fmt == (int)sp.fam);
                    if (isActiveFmt && liveStalled) {
                        statusLabel = bcn::TrW(bcn::STR_STAT_STALL, lang);
                        statusCol = RGB(180, 83, 9);
                        barCol = ((gApp.verifyAnimTick / 4) & 1) == 0 ? RGB(245, 158, 11) : RGB(217, 119, 6);
                        fillFrac = (fTot > 0) ? std::max(0.15f, (float)fDone / (float)fTot) : 0.5f;
                    } else if (fTot > 0 && fDone >= fTot && !isActiveFmt) {
                        if (fFail > 0) {
                            statusLabel = bcn::TrW(bcn::STR_STAT_FAIL, lang);
                            statusCol = RGB(220, 38, 38);
                            barCol = RGB(220, 38, 38);
                            fillFrac = std::max(0.25f, (float)liveSnap.fmt_pass[sp.fam] / (float)std::max(1, fDone));
                        } else {
                            statusLabel = bcn::TrW(bcn::STR_STAT_PASS, lang);
                            statusCol = RGB(5, 150, 105);
                            barCol = RGB(16, 185, 129);
                            fillFrac = 1.0f;
                        }
                    } else if (isActiveFmt) {
                        statusLabel = bcn::TrW(bcn::STR_STAT_TESTING, lang);
                        statusCol = RGB(2, 132, 199);
                        barCol = RGB(2, 132, 199);
                        fillFrac = (fTot > 0) ? std::max(0.15f, (float)fDone / (float)fTot) : 0.45f;
                        rowShimmer = true;
                    } else {
                        statusLabel = bcn::TrW(bcn::STR_STAT_READY, lang);
                        statusCol = RGB(100, 116, 139);
                        barCol = RGB(203, 213, 225);
                        fillFrac = 0.08f;
                    }
                } else {
                    statusLabel = bcn::TrW(bcn::STR_STAT_TESTING, lang);
                    statusCol = RGB(217, 119, 6);
                    barCol = RGB(245, 158, 11);
                    fillFrac = 0.5f;
                    rowShimmer = true;
                }
            } else if (hasVerify && st.total > 0 && !sp.na) {
                if (st.fail > 0) {
                    statusLabel = bcn::TrW(bcn::STR_STAT_FAIL, lang);
                    statusCol = RGB(220, 38, 38);
                    barCol = RGB(220, 38, 38);
                    fillFrac = std::max(0.25f, (float)st.pass / (float)std::max(1, st.pass + st.fail));
                } else if (st.pass > 0) {
                    statusLabel = bcn::TrW(bcn::STR_STAT_PASS, lang);
                    statusCol = RGB(5, 150, 105);
                    barCol = RGB(16, 185, 129);
                    fillFrac = 1.0f;
                } else {
                    statusLabel = bcn::TrW(bcn::STR_STAT_SKIP, lang);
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
            RECT sr{ cStatX, ry, cCapsX - 4, ry + rowH };
            DrawTextW(hdc, statusLabel.c_str(), -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            SelectObject(hdc, gApp.monoFont);
            SetTextColor(hdc, sp.na ? RGB(100, 116, 139) : RGB(51, 65, 85));
            const char* capsLbl = c.fmtCapsLabel[sp.fam].empty() ? "--" : c.fmtCapsLabel[sp.fam].c_str();
            RECT cr{ cCapsX, ry, cDelX - 4, ry + rowH };
            DrawTextA(hdc, capsLbl, -1, &cr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            SetTextColor(hdc, RGB(15, 23, 42));
            RECT dr{ cDelX, ry, cLimX - 4, ry + rowH };
            DrawTextA(hdc, deltaStr, -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            SetTextColor(hdc, RGB(100, 116, 139));
            RECT lr{ cLimX, ry, cBarX - 6, ry + rowH };
            DrawTextA(hdc, limitStr, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            int barH = 8;
            int barTop = ry + (rowH - barH) / 2;
            int trackW = std::max(20, cBarW);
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
            if (rowShimmer && trackW > 14) {
                int shW = std::min(14, trackW / 3);
                int shOff = (gApp.verifyAnimTick * 5) % std::max(1, trackW - shW);
                RECT shR{ cBarX + shOff, barTop, cBarX + shOff + shW, barTop + barH };
                HBRUSH shBr = CreateSolidBrush(RGB(56, 189, 248));
                FillRect(hdc, &shR, shBr);
                DeleteObject(shBr);
            }
        }
        DeleteObject(rowPen);

        if (gApp.activeApi == bcn::API_DX12) {
            SelectObject(hdc, gApp.monoFont);
            SetTextColor(hdc, RGB(71, 85, 105));
            RECT simR{ bannerX, dtY + tblH + 4, bannerX + dtW, dtY + tblH + 22 };
            DrawTextA(hdc, "VKD3D/DX12 Sim: Phase 0..9 (Heaps, Indirect, Mesh, VRS, Barriers, Cache)", -1, &simR, DT_LEFT | DT_SINGLELINE);
        }
    } else {
        // Simplified Beginner Guidance Card
        DrawSolidBorderRect(hdc, bannerX, dtY, dtW, dtH, RGB(248, 250, 252), RGB(226, 232, 240));
        SelectObject(hdc, gApp.uiBoldFont);
        SetTextColor(hdc, RGB(30, 41, 59));
        RECT g1{ bannerX + 16, dtY + 16, bannerX + dtW - 16, dtY + 36 };
        DrawTextW(hdc, (bcn::Utf8ToWide(bcn::ApiDisplayName(gApp.activeApi)) + L": " + bcn::TrW(bcn::STR_SEC_COMPAT, lang)).c_str(), -1, &g1, txtAlign);

        SelectObject(hdc, gApp.uiFont);
        SetTextColor(hdc, RGB(71, 85, 105));
        RECT g2{ bannerX + 16, dtY + 42, bannerX + dtW - 16, dtY + 110 };
        const wchar_t* introTxt = (gApp.activeApi == bcn::API_DX9)
            ? L"Direct3D 9 Texture Compression Diagnostic.\nTests hardware decoding for legacy BC1, BC2, and BC3 formats with full ASTC fidelity verification."
            : (gApp.activeApi == bcn::API_DX12
                ? L"Direct3D 12 Advanced Compression & Emulation Suite.\nValidates modern BC1-BC7 formats, Root Signatures, Tile Pools, 1M Heap stress, and SM 6.5 DXIL shaders."
                : L"Direct3D 11 Core Compression Suite.\nValidates BC1-BC7 block compression, mipmap chains, cubemaps, 3D volume textures, and ASTC limits.");
        DrawTextW(hdc, introTxt, -1, &g2, (rtl ? (DT_RIGHT | DT_RTLREADING) : DT_LEFT) | DT_WORDBREAK);

        RECT g3{ bannerX + 16, dtY + 120, bannerX + dtW - 16, dtY + 160 };
        SetTextColor(hdc, RGB(100, 116, 139));
        DrawTextW(hdc, bcn::TrW(bcn::STR_CARD_READY_SUB, lang).c_str(), -1, &g3, (rtl ? (DT_RIGHT | DT_RTLREADING) : DT_LEFT) | DT_WORDBREAK);
    }

    // ==========================================
    // CARD B: 3D Game Benchmark
    // ==========================================
    DrawSolidBorderRect(hdc, cardBx, yCards, cardW, cardH, RGB(255, 255, 255), RGB(203, 213, 225));

    // Card B Title
    SelectObject(hdc, gApp.titleFont);
    SetTextColor(hdc, RGB(15, 23, 42));
    std::wstring cardBTitle = bcn::Utf8ToWide(bcn::ApiDisplayName(gApp.activeApi)) + L" " + bcn::TrW(bcn::STR_SEC_BENCH, lang);
    RECT bTitleR{ cardBx + 16, yCards + 12, cardBx + cardW - 16, yCards + 36 };
    DrawTextW(hdc, cardBTitle.c_str(), -1, &bTitleR, txtAlign);

    // GPU Summary Box
    int gpuY = yCards + 42;
    int gpuW = cardW - 32;
    int gpuH = 52;
    DrawSolidBorderRect(hdc, cardBx + 16, gpuY, gpuW, gpuH, RGB(248, 250, 252), RGB(226, 232, 240));
    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, c.available ? RGB(15, 23, 42) : RGB(185, 28, 28));
    RECT gpuNameR{ cardBx + 24, gpuY + 6, cardBx + cardW - 24, gpuY + 26 };
    DrawTextA(hdc, c.gpuName.c_str(), -1, &gpuNameR, txtAlign | DT_END_ELLIPSIS);
    SelectObject(hdc, gApp.monoFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    char drvBuf[128];
    std::snprintf(drvBuf, sizeof(drvBuf), "%s | Drv: %s | Dev: 0x%04X:0x%04X",
        c.apiDetail.c_str(), c.driverVersion.empty() ? "--" : c.driverVersion.c_str(), c.vendorId, c.deviceId);
    RECT drvR{ cardBx + 24, gpuY + 28, cardBx + cardW - 24, gpuY + 48 };
    DrawTextA(hdc, drvBuf, -1, &drvR, txtAlign | DT_END_ELLIPSIS);

    // Dropdown Labels
    SelectObject(hdc, gApp.uiBoldFont);
    SetTextColor(hdc, RGB(71, 85, 105));
    RECT scnR{ cardBx + 16, yCards + 102, cardBx + cardW - 16, yCards + 118 };
    DrawTextW(hdc, bcn::TrW(bcn::STR_LBL_SCENE, lang).c_str(), -1, &scnR, txtAlign);

    RECT resR{ cardBx + 16, yCards + 152, cardBx + cardW - 16, yCards + 168 };
    DrawTextW(hdc, bcn::TrW(bcn::STR_LBL_RES, lang).c_str(), -1, &resR, txtAlign);

    RECT vsR{ cardBx + 16, yCards + 202, cardBx + cardW - 16, yCards + 218 };
    DrawTextW(hdc, bcn::TrW(bcn::STR_LBL_VSYNC, lang).c_str(), -1, &vsR, txtAlign);

    // Advanced Options Box (when showAdvanced == true)
    if (gApp.showAdvanced) {
        int advBoxY = yCards + 292;
        int advBoxH = cardH - 302;
        DrawSolidBorderRect(hdc, cardBx + 16, advBoxY, cardW - 32, advBoxH, RGB(248, 250, 252), RGB(226, 232, 240));
        SelectObject(hdc, gApp.uiBoldFont);
        SetTextColor(hdc, RGB(51, 65, 85));
        RECT rtLblR{ cardBx + 24, advBoxY + 8, cardBx + cardW - 24, advBoxY + 26 };
        DrawTextW(hdc, bcn::TrW(bcn::STR_LBL_RT, lang).c_str(), -1, &rtLblR, txtAlign);
    }

    } // else API cards

    // --- Bottom Status Bar ---
    SelectObject(hdc, gApp.uiFont);
    COLORREF stCol = RGB(30, 41, 59);
    if (liveStalled) stCol = RGB(180, 83, 9);
    else if (gApp.verifyRunning) stCol = RGB(2, 132, 199);
    else if (!c.available || (hasVerify && vs.fail > 0)) stCol = RGB(185, 28, 28);
    SetTextColor(hdc, stCol);
    RECT stR{ 20, ch - 30, cw - 180, ch - 8 };
    DrawTextW(hdc, bcn::Utf8ToWide(gApp.statusText).c_str(), -1, &stR, txtAlign | DT_END_ELLIPSIS);

    SelectObject(hdc, gApp.monoFont);
    SetTextColor(hdc, RGB(100, 116, 139));
    char outNote[64];
    std::snprintf(outNote, sizeof(outNote), "Out: %s", bcn::VariantResultFilename(gApp.activeApi));
    RECT outR{ cw - 170, ch - 30, cw - 20, ch - 8 };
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

static void LayoutLauncherControls(int cw, int ch) {
    bcn::UiLanguage lang = bcn::GetCurrentLanguage();
    bool rtl = bcn::IsRtl(lang);

    // Top Bar tabs + Run All suite button
    int tabW = 110;
    int tabH = 30;
    int tabGap = 6;
    int runAllW = 200;
    int runAllGap = 14;
    tabW = std::min(110, std::max(72, (cw - 36 - runAllW - runAllGap - 104 - 178 - tabGap * 5) / 6));
    if (!rtl) {
        if (gApp.btnTabOverview)  MoveWindow(gApp.btnTabOverview, 18, 8, tabW, tabH, TRUE);
        if (gApp.btnTabDx9)       MoveWindow(gApp.btnTabDx9,  18 + (tabW + tabGap) * 1, 8, tabW, tabH, TRUE);
        if (gApp.btnTabDx11)      MoveWindow(gApp.btnTabDx11, 18 + (tabW + tabGap) * 2, 8, tabW, tabH, TRUE);
        if (gApp.btnTabDx12)      MoveWindow(gApp.btnTabDx12, 18 + (tabW + tabGap) * 3, 8, tabW, tabH, TRUE);
        if (gApp.btnTabGl)        MoveWindow(gApp.btnTabGl, 18 + (tabW + tabGap) * 4, 8, tabW, tabH, TRUE);
        if (gApp.btnTabVk)        MoveWindow(gApp.btnTabVk, 18 + (tabW + tabGap) * 5, 8, tabW, tabH, TRUE);
        if (gApp.btnLaunchRunAll) MoveWindow(gApp.btnLaunchRunAll, 18 + tabW * 6 + tabGap * 5 + runAllGap, 8, runAllW, tabH, TRUE);
        if (gApp.btnExitApp)      MoveWindow(gApp.btnExitApp, 18 + tabW * 6 + tabGap * 5 + runAllGap + runAllW + 14, 8, 90, tabH, TRUE);
        if (gApp.comboLang)       MoveWindow(gApp.comboLang,  cw - 178, 8, 160, 160, TRUE);
    } else {
        if (gApp.btnTabOverview)  MoveWindow(gApp.btnTabOverview, cw - 18 - tabW, 8, tabW, tabH, TRUE);
        if (gApp.btnTabDx9)       MoveWindow(gApp.btnTabDx9,  cw - 18 - tabW * 2 - tabGap, 8, tabW, tabH, TRUE);
        if (gApp.btnTabDx11)      MoveWindow(gApp.btnTabDx11, cw - 18 - tabW * 3 - tabGap * 2, 8, tabW, tabH, TRUE);
        if (gApp.btnTabDx12)      MoveWindow(gApp.btnTabDx12, cw - 18 - tabW * 4 - tabGap * 3, 8, tabW, tabH, TRUE);
        if (gApp.btnTabGl)        MoveWindow(gApp.btnTabGl, cw - 18 - tabW * 5 - tabGap * 4, 8, tabW, tabH, TRUE);
        if (gApp.btnTabVk)        MoveWindow(gApp.btnTabVk, cw - 18 - tabW * 6 - tabGap * 5, 8, tabW, tabH, TRUE);
        if (gApp.btnLaunchRunAll) MoveWindow(gApp.btnLaunchRunAll, cw - 18 - tabW * 6 - tabGap * 5 - runAllGap - runAllW, 8, runAllW, tabH, TRUE);
        if (gApp.btnExitApp)      MoveWindow(gApp.btnExitApp, cw - 18 - tabW * 6 - tabGap * 5 - runAllGap - runAllW - 14 - 90, 8, 90, tabH, TRUE);
        if (gApp.comboLang)       MoveWindow(gApp.comboLang,  18, 8, 160, 160, TRUE);
    }

    int yCards = kTopBarH + 12;
    int cardPad = 18;
    int cardGap = 16;
    int cardW = std::max(380, (cw - 2 * cardPad - cardGap) / 2);
    int cardH = ch - yCards - 38;
    int cardAx = !rtl ? cardPad : (cardPad + cardW + cardGap);
    int cardBx = !rtl ? (cardPad + cardW + cardGap) : cardPad;

    // Card A controls
    int btnW = (cardW - 40) / 2;
    int btnH = 32;
    int yBtnA = yCards + 152;
    if (gApp.btnLaunchVerify)   MoveWindow(gApp.btnLaunchVerify,   cardAx + 16, yBtnA, btnW, btnH, TRUE);
    if (gApp.btnOverviewCopy)  MoveWindow(gApp.btnOverviewCopy,  cardAx + 16, yCards + cardH - 42, 230, 30, TRUE);
    if (gApp.btnToggleTech)     MoveWindow(gApp.btnToggleTech,     cardAx + 16 + btnW + 8, yBtnA, btnW, btnH, TRUE);
    int yBotA = yCards + cardH - 38;
    if (gApp.btnLaunchCopyCaps) MoveWindow(gApp.btnLaunchCopyCaps, cardAx + 16, yBotA, btnW, 28, TRUE);
    if (gApp.btnLaunchSave)     MoveWindow(gApp.btnLaunchSave,     cardAx + 16 + btnW + 8, yBotA, btnW, 28, TRUE);

    // Card B controls
    int ctrlW = cardW - 32;
    if (gApp.comboScene)  MoveWindow(gApp.comboScene,  cardBx + 16, yCards + 120, ctrlW, 140, TRUE);
    if (gApp.comboRes)    MoveWindow(gApp.comboRes,    cardBx + 16, yCards + 170, ctrlW, 140, TRUE);
    if (gApp.comboVsync)  MoveWindow(gApp.comboVsync,  cardBx + 16, yCards + 220, ctrlW, 140, TRUE);

    int yBtnB = yCards + 252;
    if (gApp.btnLaunchRun) MoveWindow(gApp.btnLaunchRun, cardBx + 16, yBtnB, btnW, btnH, TRUE);
    if (gApp.btnToggleAdv) MoveWindow(gApp.btnToggleAdv, cardBx + 16 + btnW + 8, yBtnB, btnW, btnH, TRUE);

    // Advanced options controls (visible when showAdvanced == true)
    int showAdvCmd = gApp.showAdvanced ? SW_SHOW : SW_HIDE;
    int yAdv = yCards + 316;
    if (gApp.comboRt) {
        MoveWindow(gApp.comboRt, cardBx + 24, yAdv, ctrlW - 16, 140, TRUE);
        ShowWindow(gApp.comboRt, showAdvCmd);
    }
    if (gApp.chkForceBc) {
        MoveWindow(gApp.chkForceBc, cardBx + 24, yAdv + 28, ctrlW - 16, 20, TRUE);
        ShowWindow(gApp.chkForceBc, showAdvCmd);
    }
    if (gApp.chkDumpPng) {
        MoveWindow(gApp.chkDumpPng, cardBx + 24, yAdv + 50, ctrlW - 16, 20, TRUE);
        ShowWindow(gApp.chkDumpPng, showAdvCmd);
    }
    if (gApp.chkDx12Heavy) {
        MoveWindow(gApp.chkDx12Heavy, cardBx + 24, yAdv + 72, ctrlW - 16, 20, TRUE);
        ShowWindow(gApp.chkDx12Heavy, (gApp.showAdvanced && gApp.activeApi == bcn::API_DX12) ? SW_SHOW : SW_HIDE);
    }
    if (gApp.chkDx12Pipelib) {
        MoveWindow(gApp.chkDx12Pipelib, cardBx + 24, yAdv + 94, ctrlW - 16, 20, TRUE);
        ShowWindow(gApp.chkDx12Pipelib, (gApp.showAdvanced && gApp.activeApi == bcn::API_DX12) ? SW_SHOW : SW_HIDE);
    }
    if (gApp.chkDx12PsoBurst) {
        MoveWindow(gApp.chkDx12PsoBurst, cardBx + 24, yAdv + 116, ctrlW - 16, 20, TRUE);
        ShowWindow(gApp.chkDx12PsoBurst, (gApp.showAdvanced && gApp.activeApi == bcn::API_DX12) ? SW_SHOW : SW_HIDE);
    }
}

static void CreateUIControls(HWND hWnd, HINSTANCE hInst) {
    HDC scr = GetDC(nullptr);
    int logY = scr ? GetDeviceCaps(scr, LOGPIXELSY) : 96;
    if (scr) ReleaseDC(nullptr, scr);
    if (logY <= 0) logY = 96;

    gApp.uiFont = CreateFontW(-MulDiv(9, logY, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    if (!gApp.uiFont) {
        gApp.uiFont = CreateFontW(-MulDiv(9, logY, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"MS Shell Dlg 2");
    }
    gApp.uiBoldFont = CreateFontW(-MulDiv(9, logY, 72), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    if (!gApp.uiBoldFont) {
        gApp.uiBoldFont = CreateFontW(-MulDiv(9, logY, 72), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"MS Shell Dlg 2");
    }
    gApp.titleFont = CreateFontW(-MulDiv(12, logY, 72), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    if (!gApp.titleFont) {
        gApp.titleFont = CreateFontW(-MulDiv(12, logY, 72), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"MS Shell Dlg 2");
    }
    gApp.monoFont = CreateFontW(-MulDiv(8, logY, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FIXED_PITCH, L"Courier New");

    gApp.bgBrush      = CreateSolidBrush(RGB(248, 250, 252));
    gApp.sidebarBrush = CreateSolidBrush(RGB(240, 244, 248));
    gApp.cardBrush    = CreateSolidBrush(RGB(255, 255, 255));
    gApp.topBarBrush  = CreateSolidBrush(RGB(241, 245, 249));

    // Top API Tabs
    gApp.btnTabDx9 = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_TAB_DX9).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_TAB_DX9, hInst, nullptr);
    SendMessageW(gApp.btnTabDx9, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnTabDx11 = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_TAB_DX11).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_TAB_DX11, hInst, nullptr);
    SendMessageW(gApp.btnTabDx11, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnTabDx12 = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_TAB_DX12).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_TAB_DX12, hInst, nullptr);
    SendMessageW(gApp.btnTabDx12, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnTabOverview = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_TAB_OVERVIEW).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_TAB_OVERVIEW, hInst, nullptr);
    SendMessageW(gApp.btnTabOverview, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnTabGl = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_TAB_GL).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_TAB_GL, hInst, nullptr);
    SendMessageW(gApp.btnTabGl, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnTabVk = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_TAB_VK).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_TAB_VK, hInst, nullptr);
    SendMessageW(gApp.btnTabVk, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnOverviewCopy = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_OVERVIEW_COPY_INFO).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_OVERVIEW_COPY, hInst, nullptr);
    SendMessageW(gApp.btnOverviewCopy, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.btnExitApp = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_BTN_EXIT).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_EXIT_APP, hInst, nullptr);
    SendMessageW(gApp.btnExitApp, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnLaunchRunAll = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_BTN_RUN_ALL).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_LAUNCH_RUN_ALL, hInst, nullptr);
    SendMessageW(gApp.btnLaunchRunAll, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    // Language selector combo
    gApp.comboLang = CreateWindowW(L"COMBOBOX", L"",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_COMBO_LANG, hInst, nullptr);
    SendMessageW(gApp.comboLang, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);
    for (int i = 0; i < bcn::LANG_COUNT; i++) {
        std::wstring wname = bcn::Utf8ToWide(bcn::LanguageName((bcn::UiLanguage)i));
        SendMessageW(gApp.comboLang, CB_ADDSTRING, 0, (LPARAM)wname.c_str());
    }
    SendMessageW(gApp.comboLang, CB_SETCURSEL, (WPARAM)bcn::GetCurrentLanguage(), 0);

    // Card A controls
    gApp.btnLaunchVerify = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_BTN_RUN_VERIFY).c_str(),
        WS_CHILD | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_LAUNCH_VERIFY, hInst, nullptr);
    SendMessageW(gApp.btnLaunchVerify, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnToggleTech = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_BTN_TECH_DETAILS_SHOW).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_TOGGLE_TECH, hInst, nullptr);
    SendMessageW(gApp.btnToggleTech, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.btnLaunchCopyCaps = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_BTN_COPY_CAPS).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_LAUNCH_COPY_CAPS, hInst, nullptr);
    SendMessageW(gApp.btnLaunchCopyCaps, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.btnLaunchSave = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_BTN_SAVE_REPORT).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_LAUNCH_SAVE, hInst, nullptr);
    SendMessageW(gApp.btnLaunchSave, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    // Card B controls
    gApp.comboScene = CreateWindowW(L"COMBOBOX", L"",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_COMBO_SCENE, hInst, nullptr);
    SendMessageW(gApp.comboScene, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_SCENE_CUBE).c_str());
    SendMessageW(gApp.comboScene, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_SCENE_COURTYARD).c_str());
    SendMessageW(gApp.comboScene, CB_SETCURSEL, (gApp.selectedScene == bcn::SCENE_COURTYARD) ? 1 : 0, 0);
    SendMessageW(gApp.comboScene, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.comboRes = CreateWindowW(L"COMBOBOX", L"",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_COMBO_RES, hInst, nullptr);
    SendMessageW(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)L"256 x 256 px");
    SendMessageW(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)L"512 x 512 px");
    SendMessageW(gApp.comboRes, CB_ADDSTRING, 0, (LPARAM)L"1024 x 1024 px");
    SendMessageW(gApp.comboRes, CB_SETCURSEL, 0, 0);
    SendMessageW(gApp.comboRes, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.comboVsync = CreateWindowW(L"COMBOBOX", L"",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_COMBO_VSYNC, hInst, nullptr);
    SendMessageW(gApp.comboVsync, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_VSYNC_0).c_str());
    SendMessageW(gApp.comboVsync, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_VSYNC_1).c_str());
    SendMessageW(gApp.comboVsync, CB_SETCURSEL, (gApp.presentInterval != 0) ? 1 : 0, 0);
    SendMessageW(gApp.comboVsync, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.btnLaunchRun = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_BTN_RUN_BENCH).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_LAUNCH_RUN, hInst, nullptr);
    SendMessageW(gApp.btnLaunchRun, WM_SETFONT, (WPARAM)gApp.uiBoldFont, TRUE);

    gApp.btnToggleAdv = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_BTN_ADV_OPTIONS_SHOW).c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_TOGGLE_ADV, hInst, nullptr);
    SendMessageW(gApp.btnToggleAdv, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    // Advanced options controls
    gApp.comboRt = CreateWindowW(L"COMBOBOX", L"",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_COMBO_RT, hInst, nullptr);
    SendMessageW(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_RT_AUTO).c_str());
    SendMessageW(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_RT_F32).c_str());
    SendMessageW(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_RT_F16).c_str());
    SendMessageW(gApp.comboRt, CB_ADDSTRING, 0, (LPARAM)bcn::TrW(bcn::STR_RT_B8).c_str());
    SendMessageW(gApp.comboRt, CB_SETCURSEL, 0, 0);
    SendMessageW(gApp.comboRt, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.chkForceBc = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_CHK_FORCE_BC).c_str(),
        WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_CHK_FORCE_BC, hInst, nullptr);
    SendMessageW(gApp.chkForceBc, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.chkDumpPng = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_CHK_DUMP_PNG).c_str(),
        WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_CHK_DUMP_PNG, hInst, nullptr);
    SendMessageW(gApp.chkDumpPng, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.chkDx12Heavy = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_CHK_DX12_HEAVY).c_str(),
        WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_CHK_DX12_HEAVY, hInst, nullptr);
    SendMessageW(gApp.chkDx12Heavy, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.chkDx12Pipelib = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_CHK_DX12_PIPELIB).c_str(),
        WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_CHK_DX12_PIPELIB, hInst, nullptr);
    SendMessageW(gApp.chkDx12Pipelib, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.chkDx12PsoBurst = CreateWindowW(L"BUTTON", bcn::TrW(bcn::STR_CHK_DX12_PSO_BURST).c_str(),
        WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 0, 0, hWnd, (HMENU)(intptr_t)ID_CHK_DX12_PSO_BURST, hInst, nullptr);
    SendMessageW(gApp.chkDx12PsoBurst, WM_SETFONT, (WPARAM)gApp.uiFont, TRUE);

    gApp.launcherCtrls = {
        gApp.btnTabDx9, gApp.btnTabDx11, gApp.btnTabDx12, gApp.btnTabOverview, gApp.btnTabGl, gApp.btnTabVk, gApp.btnLaunchRunAll, gApp.btnExitApp, gApp.comboLang,
        gApp.btnLaunchVerify, gApp.btnToggleTech, gApp.btnLaunchCopyCaps, gApp.btnLaunchSave,
        gApp.comboScene, gApp.comboRes, gApp.comboVsync,
        gApp.btnLaunchRun, gApp.btnToggleAdv,
        gApp.comboRt, gApp.chkForceBc, gApp.chkDumpPng, gApp.chkDx12Heavy, gApp.chkDx12Pipelib, gApp.chkDx12PsoBurst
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
    SyncLanguageUI();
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
            SetBkColor(hdc, RGB(255, 255, 255));
            return (LRESULT)gApp.cardBrush;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (id == ID_TAB_DX9) {
                SwitchSelectedApi(bcn::API_DX9);
            } else if (id == ID_TAB_DX11) {
                SwitchSelectedApi(bcn::API_DX11);
            } else if (id == ID_TAB_DX12) {
                SwitchSelectedApi(bcn::API_DX12);
            } else if (id == ID_TAB_OVERVIEW) {
                SwitchToOverview();
            } else if (id == ID_TAB_GL) {
                SwitchSelectedApi(bcn::API_GL);
            } else if (id == ID_TAB_VK) {
                SwitchSelectedApi(bcn::API_VK);
            } else if (id == ID_OVERVIEW_COPY) {
                CopyOverviewInfoToClipboard();
            } else if (id == ID_EXIT_APP) {
                PostMessageW(hWnd, WM_CLOSE, 0, 0);
            } else if (id == ID_COMBO_LANG && code == CBN_SELCHANGE) {
                int idx = (int)SendMessageW(gApp.comboLang, CB_GETCURSEL, 0, 0);
                if (idx >= 0 && idx < bcn::LANG_COUNT) {
                    bcn::SetCurrentLanguage((bcn::UiLanguage)idx);
                    SyncLanguageUI();
                    RECT rc{}; GetClientRect(hWnd, &rc);
                    LayoutLauncherControls(std::max(1, (int)(rc.right - rc.left)), std::max(1, (int)(rc.bottom - rc.top)));
                    InvalidateRect(hWnd, nullptr, TRUE);
                }
            } else if (id == ID_TOGGLE_TECH) {
                gApp.showTechDetails = !gApp.showTechDetails;
                SyncLanguageUI();
                RECT rc{}; GetClientRect(hWnd, &rc);
                LayoutLauncherControls(std::max(1, (int)(rc.right - rc.left)), std::max(1, (int)(rc.bottom - rc.top)));
                InvalidateRect(hWnd, nullptr, TRUE);
            } else if (id == ID_TOGGLE_ADV) {
                gApp.showAdvanced = !gApp.showAdvanced;
                SyncLanguageUI();
                RECT rc{}; GetClientRect(hWnd, &rc);
                LayoutLauncherControls(std::max(1, (int)(rc.right - rc.left)), std::max(1, (int)(rc.bottom - rc.top)));
                InvalidateRect(hWnd, nullptr, TRUE);
            } else if (id == ID_CHK_DX12_PIPELIB && code == BN_CLICKED) {
                if (gApp.chkDx12Pipelib) {
                    bool nowChecked = SendMessageW(gApp.chkDx12Pipelib, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    std::wstring body = bcn::TrW(nowChecked ? bcn::STR_PIPELIB_WARN_ENABLE : bcn::STR_PIPELIB_WARN_DISABLE);
                    std::wstring title = bcn::TrW(bcn::STR_CHK_DX12_PIPELIB);
                    int r = MessageBoxW(hWnd, body.c_str(), title.c_str(), MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
                    if (r != IDYES) {
                        SendMessageW(gApp.chkDx12Pipelib, BM_SETCHECK, nowChecked ? BST_UNCHECKED : BST_CHECKED, 0);
                    }
                }
            } else if (id == ID_CHK_DX12_PSO_BURST && code == BN_CLICKED) {
                if (gApp.chkDx12PsoBurst) {
                    bool nowChecked = SendMessageW(gApp.chkDx12PsoBurst, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    std::wstring body = bcn::TrW(nowChecked ? bcn::STR_PSO_BURST_WARN_ENABLE : bcn::STR_PSO_BURST_WARN_DISABLE);
                    std::wstring title = bcn::TrW(bcn::STR_CHK_DX12_PSO_BURST);
                    int r = MessageBoxW(hWnd, body.c_str(), title.c_str(), MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
                    if (r != IDYES) {
                        SendMessageW(gApp.chkDx12PsoBurst, BM_SETCHECK, nowChecked ? BST_UNCHECKED : BST_CHECKED, 0);
                    }
                }
            } else if (id == ID_COMBO_SCENE && code == CBN_SELCHANGE) {
                int idx = (int)SendMessageW(gApp.comboScene, CB_GETCURSEL, 0, 0);
                gApp.selectedScene = (idx == 1) ? bcn::SCENE_COURTYARD : bcn::SCENE_CUBE;
            } else if (id == ID_COMBO_VSYNC && code == CBN_SELCHANGE) {
                int idx = (int)SendMessageW(gApp.comboVsync, CB_GETCURSEL, 0, 0);
                gApp.presentInterval = (idx == 1) ? 1 : 0;
            } else if (id == ID_LAUNCH_RUN) {
                StartBenchmarkFromLauncher();
            } else if (id == ID_LAUNCH_VERIFY) {
                RunVerificationFromLauncher();
            } else if (id == ID_LAUNCH_RUN_ALL) {
                RunAllSuiteFromLauncher();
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
                LayoutLauncherControls(cw, ch);
                if (gApp.hudLabel) MoveWindow(gApp.hudLabel, 8, 38, std::max(200, cw - 16), 20, TRUE);
                if (gApp.renderHwnd) {
                    int vh = std::max(1, ch - kToolbarH);
                    MoveWindow(gApp.renderHwnd, 0, kToolbarH, cw, vh, TRUE);
                    if (gApp.activeApi == bcn::API_DX9) gApp.dx9Bench.Resize(cw, vh);
                    else if (gApp.activeApi == bcn::API_DX12) gApp.dx12Bench.Resize(cw, vh);
                    else if (gApp.activeApi == bcn::API_GL) gApp.glBench.Resize(cw, vh);
                    else if (gApp.activeApi == bcn::API_VK) gApp.vkBench.Resize(cw, vh);
                    else gApp.dx11Bench.Resize(cw, vh);
                }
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
            if (wp == ID_TIMER_VERIFY_ANIM && gApp.verifyRunning) {
                gApp.verifyAnimTick++;
                bcn::VerifyProgressSnapshot snap = gVerifyProgress.Snapshot();
                if (gApp.suiteFollowApi && snap.is_suite && snap.state == bcn::VERIFY_RUNNING &&
                    snap.api >= 0 && snap.api < (int)bcn::API_COUNT &&
                    (bcn::GraphicsApi)snap.api != gApp.activeApi) {
                    SwitchSelectedApi((bcn::GraphicsApi)snap.api);
                }
                gApp.statusText = BuildLiveVerifyStatusText(snap);
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            return 0;
        case WM_APP_GLPROBE: {
            auto* pending = reinterpret_cast<bcn::ApiCapabilities*>(lp);
            KillTimer(hWnd, IDT_GL_PROBE);
            if (pending) {
                if (!gApp.glProbeAbandoned.load()) {
                    gApp.caps[bcn::API_GL] = *pending;
                }
                delete pending;
            }
            gApp.glProbePending = false;
            InvalidateRect(hWnd, nullptr, FALSE);
            return 0;
        }
        case WM_APP_VERIFY_DONE: {
            VerifyWorkerResult* res = reinterpret_cast<VerifyWorkerResult*>(lp);
            KillTimer(hWnd, ID_TIMER_VERIFY_ANIM);
            if (gApp.verifyThread) {
                WaitForSingleObject(gApp.verifyThread, 2000);
                CloseHandle(gApp.verifyThread);
                gApp.verifyThread = nullptr;
            }
            gApp.verifyRunning = false;
            gApp.verifyIsSuite = false;
            if (res) {
                gApp.hasVerifySummary[res->api] = true;
                gApp.lastVerify[res->api] = res->summary;
                char sbuf[256];
                std::snprintf(sbuf, sizeof(sbuf),
                    "Verification (%s): %d PASS | %d FAIL | %d SKIP -> %s (exit=%d)",
                    bcn::ApiDisplayName(res->api), res->summary.pass, res->summary.fail,
                    res->summary.skipped, bcn::VariantResultFilename(res->api), res->exitCode);
                gApp.statusText = sbuf;
                delete res;
            }
            SyncLauncherButtons();
            InvalidateRect(hWnd, nullptr, FALSE);
            return 0;
        }
        case WM_APP_RUNALL_DONE: {
            RunAllWorkerResult* res = reinterpret_cast<RunAllWorkerResult*>(lp);
            KillTimer(hWnd, ID_TIMER_VERIFY_ANIM);
            if (gApp.verifyThread) {
                WaitForSingleObject(gApp.verifyThread, 2000);
                CloseHandle(gApp.verifyThread);
                gApp.verifyThread = nullptr;
            }
            gApp.verifyRunning = false;
            gApp.verifyIsSuite = false;
            gApp.suiteFollowApi = false;
            if (res) {
                int totalPass = 0, totalFail = 0, totalSkip = 0;
                for (int i = 0; i < (int)bcn::API_COUNT; i++) {
                    gApp.hasVerifySummary[i] = true;
                    gApp.lastVerify[i] = res->perApi[i];
                    totalPass += res->perApi[i].pass;
                    totalFail += res->perApi[i].fail;
                    totalSkip += res->perApi[i].skipped;
                }
                char sbuf[256];
                std::snprintf(sbuf, sizeof(sbuf),
                    "All Suite (DXVK+VKD3D): %d PASS | %d FAIL | %d SKIP -> %s (exit=%d)",
                    totalPass, totalFail, totalSkip,
                    res->bundledZip ? bcn::UnifiedBundleFilename(bcn::VariantArchTag())
                                    : bcn::UnifiedReportFilename(bcn::VariantArchTag()),
                    res->exitCode);
                gApp.statusText = sbuf;
                SwitchToSummary();
                delete res;
            }
            SyncLauncherButtons();
            InvalidateRect(hWnd, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (gApp.viewState == STATE_LAUNCHER && gApp.viewOverview && !gApp.viewSummary) {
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
            if (gApp.viewState == STATE_LAUNCHER && gApp.viewOverview && !gApp.viewSummary) {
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
                        int& mx = isGl ? gApp.ovGlMaxScroll : gApp.ovVkMaxScroll;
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
        case WM_LBUTTONUP: {
            if (gApp.ovDragging) {
                gApp.ovDragging = false;
                if (GetCapture() == hWnd) ReleaseCapture();
            }
            break;
        }
        case WM_DESTROY:
            gApp.verifyClosing = true;
            KillTimer(hWnd, ID_TIMER_VERIFY_ANIM);
            if (gApp.verifyThread) {
                WaitForSingleObject(gApp.verifyThread, 500);
                CloseHandle(gApp.verifyThread);
                gApp.verifyThread = nullptr;
            }
            ShutdownActiveBench();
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
    CliMonitorCtx* ctx = static_cast<CliMonitorCtx*>(param);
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
            if (stalled != wasStalled ||
                snap.suite_step != lastSuiteStep ||
                (snap.now_ms - lastPrintMs) >= 5000ull) {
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

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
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
                bcn::EstimateVerificationTotals(cliOpt, bcn::API_DX9, &estTotal, estFmt);
                gVerifyProgress.Start(0, "DX9", estTotal, estFmt, 0, true, 1, 3);
            } else {
                int estTotal = 0;
                int estFmt[bcn::DIAG_COUNT]{};
                bcn::EstimateVerificationTotals(cliOpt, cliOpt.api, &estTotal, estFmt);
                gVerifyProgress.Start((int)cliOpt.api, bcn::ApiDisplayName(cliOpt.api), estTotal, estFmt);
            }

            stopEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
            if (stopEvent) {
                monCtx.stopEvent = stopEvent;
                monCtx.tracker = &gVerifyProgress;
                monCtx.isTty = cliIsTty;
                monThread = CreateThread(nullptr, 0, CliMonitorProc, &monCtx, 0, nullptr);
            }
        }

        int exitCode = 2;
        if (cliOpt.api_all) {
            exitCode = RunUnifiedAllApis(cliOpt, false, nullptr, nullptr, showCliProgress ? &gVerifyProgress : nullptr);
        } else {
            const char* outPath = bcn::VariantResultFilename(cliOpt.api);
            if (cliOpt.api == bcn::API_DX9) {
                exitCode = bcn::RunVerificationDx9(cliOpt, outPath, nullptr, showCliProgress ? &gVerifyProgress : nullptr);
            } else if (cliOpt.api == bcn::API_DX12) {
                exitCode = bcn::RunVerificationDx12(cliOpt, outPath, nullptr, showCliProgress ? &gVerifyProgress : nullptr);
            } else if (cliOpt.api == bcn::API_GL) {
                exitCode = bcn::RunVerificationGl(cliOpt, outPath, nullptr, showCliProgress ? &gVerifyProgress : nullptr);
            } else if (cliOpt.api == bcn::API_VK) {
                exitCode = bcn::RunVerificationVk(cliOpt, outPath, nullptr, showCliProgress ? &gVerifyProgress : nullptr);
            } else {
                bcn::PrepareDxvkVerifyEnvironment(cliOpt, bcn::API_DX11);
                D3D_FEATURE_LEVEL reqLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
                D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
                ID3D11Device* offDev = nullptr;
                ID3D11DeviceContext* offCtx = nullptr;
                if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                             reqLevels, 3, D3D11_SDK_VERSION, &offDev, &fl, &offCtx))) {
                    exitCode = EmitDx11DeviceUnavailableResult(cliOpt, outPath, nullptr);
                } else {
                    exitCode = bcn::RunVerification(offDev, offCtx, cliOpt, outPath, nullptr,
                                                    showCliProgress ? &gVerifyProgress : nullptr);
                    offCtx->Release();
                    offDev->Release();
                }
            }
        }

        if (showCliProgress) {
            gVerifyProgress.Finish();
            if (stopEvent) SetEvent(stopEvent);
            if (monThread) {
                WaitForSingleObject(monThread, 1000);
                CloseHandle(monThread);
            }
            if (stopEvent) CloseHandle(stopEvent);
            std::string finLine = bcn::FormatCliProgressLine(gVerifyProgress.Snapshot(), 0);
            if (cliIsTty) std::fprintf(stderr, "\r%-78s\n", finLine.c_str());
            else std::fprintf(stderr, "%s\n", finLine.c_str());
            std::fflush(stderr);
        }
        ExitProcess((UINT)exitCode);
    }

    gApp.hInst = hInst;
    gApp.activeApi = cliOpt.api;
    gApp.selectedScene = cliOpt.scene;
    gApp.presentInterval = cliOpt.present_interval;

    bcn::SetCurrentLanguage(bcn::DetectSystemLanguage());

    // Register viewport child window class (no swapchain until Run 3D Benchmark is clicked)
    WNDCLASSA vwc{};
    vwc.style = CS_OWNDC;
    vwc.lpfnWndProc = DefWindowProcA;
    vwc.hInstance = hInst;
    vwc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    vwc.hbrBackground = nullptr;
    vwc.lpszClassName = "BCnBenchViewportClass";
    RegisterClassA(&vwc);

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"BCnBenchWindowClass";
    RegisterClassW(&wc);

    // Headless capability probe only (ZERO swapchains on Launcher startup!)
    EnsureApiProbed(gApp.activeApi);

    // Always fullscreen: borderless popup covering the virtual screen.
    const int fsX = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int fsY = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int fsW = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    const int fsH = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
    gApp.hwnd = CreateWindowW(wc.lpszClassName, bcn::Utf8ToWide(bcn::VariantWindowTitle(gApp.activeApi)).c_str(),
        WS_POPUP | WS_CLIPCHILDREN,
        fsX, fsY, fsW, fsH, nullptr, nullptr, hInst, nullptr);

    CreateUIControls(gApp.hwnd, hInst);
    if (gApp.chkDumpPng) {
        bool initChecked = (cliOpt.dump_png_explicit != 0);
        SendMessageW(gApp.chkDumpPng, BM_SETCHECK, initChecked ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    SwitchToOverview();
    // Controls are created at 0x0 and only positioned by LayoutLauncherControls
    // (normally from WM_SIZE). The fullscreen SetWindowPos below re-uses the
    // creation rect, so no second WM_SIZE is guaranteed (observed under Wine:
    // every child control stayed 0x0/invisible). Lay out explicitly once now
    // that the controls exist; later WM_SIZE messages re-layout as before.
    {
        RECT clientRc{};
        GetClientRect(gApp.hwnd, &clientRc);
        LayoutLauncherControls(std::max(1, (int)(clientRc.right - clientRc.left)),
                               std::max(1, (int)(clientRc.bottom - clientRc.top)));
    }
    SetWindowPos(gApp.hwnd, HWND_TOP, fsX, fsY, fsW, fsH, SWP_FRAMECHANGED | SWP_SHOWWINDOW);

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
                        if (gApp.chkDumpPng && SendMessageW(gApp.chkDumpPng, BM_GETCHECK, 0, 0) == BST_CHECKED) {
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
    if (gApp.topBarBrush) DeleteObject(gApp.topBarBrush);
    return 0;
}
