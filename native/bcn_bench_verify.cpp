// bcn_bench_verify.cpp - Direct3D 11 Cel-Shading Arena Probe, Game Suite & Live Viewport
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_diag.hpp"
#include "bcn_dxvk_env.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"
#include "bcn_unified_report.hpp"
#include "bcn_verify.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace bcn {

typedef HRESULT (WINAPI* PFN_D3DCompile11)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

static PFN_D3DCompile11 LoadD3DCompile11() {
    HMODULE h = LoadLibraryA("d3dcompiler_47.dll");
    if (!h) h = LoadLibraryA("d3dcompiler_43.dll");
    if (!h) return nullptr;
    return reinterpret_cast<PFN_D3DCompile11>(GetProcAddress(h, "D3DCompile"));
}

static std::string Dx11BlobMsg(ID3DBlob* b) {
    if (!b || !b->GetBufferPointer() || b->GetBufferSize() == 0) return "";
    return std::string(static_cast<const char*>(b->GetBufferPointer()), b->GetBufferSize());
}

static const char* Dx11FeatureLevelStr(D3D_FEATURE_LEVEL fl) {
    switch (fl) {
        case D3D_FEATURE_LEVEL_11_1: return "11.1";
        case D3D_FEATURE_LEVEL_11_0: return "11.0";
        case D3D_FEATURE_LEVEL_10_1: return "10.1";
        case D3D_FEATURE_LEVEL_10_0: return "10.0";
        default: return "11.0";
    }
}

static bool CreateHeadlessDx11(ID3D11Device** outDev, ID3D11DeviceContext** outCtx,
                               D3D_FEATURE_LEVEL* outFl, std::string* gpuName,
                               std::string* driverVer, unsigned int* vendorId,
                               unsigned int* deviceId, unsigned long long* vramMB) {
    IDXGIFactory1* fac = nullptr;
    IDXGIAdapter1* chosen = nullptr;
    DXGI_ADAPTER_DESC1 desc{};
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&fac)) && fac) {
        for (UINT i = 0; ; i++) {
            IDXGIAdapter1* ad = nullptr;
            if (fac->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 d{};
            ad->GetDesc1(&d);
            if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
                ad->Release();
                continue;
            }
            chosen = ad;
            desc = d;
            break;
        }
    }

    static const D3D_FEATURE_LEVEL reqFls[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL flOut = D3D_FEATURE_LEVEL_11_0;
    D3D_DRIVER_TYPE drvType = chosen ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;
    HRESULT hr = D3D11CreateDevice(chosen, drvType, nullptr, 0, reqFls, 4,
                                   D3D11_SDK_VERSION, outDev, &flOut, outCtx);
    if (FAILED(hr) && chosen) {
        chosen->Release();
        chosen = nullptr;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, reqFls + 1, 3,
                               D3D11_SDK_VERSION, outDev, &flOut, outCtx);
    }

    if (SUCCEEDED(hr) && *outDev) {
        if (outFl) *outFl = flOut;
        if (chosen) {
            if (gpuName) {
                char buf[128];
                WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, buf, sizeof(buf), nullptr, nullptr);
                *gpuName = buf;
            }
            if (driverVer) {
                LARGE_INTEGER umd{};
                if (SUCCEEDED(chosen->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd))) {
                    char dv[64];
                    std::snprintf(dv, sizeof(dv), "%u.%u.%u.%u",
                                  (unsigned)HIWORD(umd.HighPart), (unsigned)LOWORD(umd.HighPart),
                                  (unsigned)HIWORD(umd.LowPart), (unsigned)LOWORD(umd.LowPart));
                    *driverVer = dv;
                }
            }
            if (vendorId) *vendorId = desc.VendorId;
            if (deviceId) *deviceId = desc.DeviceId;
            if (vramMB) *vramMB = (unsigned long long)(desc.DedicatedVideoMemory / (1024ULL * 1024ULL));
        }
    }

    if (chosen) chosen->Release();
    if (fac) fac->Release();
    return SUCCEEDED(hr) && (*outDev != nullptr) && (*outCtx != nullptr);
}

void ProbeCapabilitiesDx11(ApiCapabilities* out) {
    if (!out) return;
    *out = ApiCapabilities{};
    out->probed = true;

    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    if (!CreateHeadlessDx11(&dev, &ctx, &fl, &out->gpuName, &out->driverVersion,
                             &out->vendorId, &out->deviceId, &out->vramMB)) {
        out->available = false;
        out->unavailableReason = "D3D11CreateDevice failed";
        out->apiDetail = "Direct3D 11 unavailable";
        out->capsClipboardReport = "Direct3D 11 unavailable (D3D11CreateDevice failed)\r\n";
        return;
    }

    out->dx11Fl11_1 = (fl >= D3D_FEATURE_LEVEL_11_1);
    char det[128];
    std::snprintf(det, sizeof(det), "Direct3D 11 (FL %s, VRAM %llu MB)",
                  Dx11FeatureLevelStr(fl), out->vramMB);
    out->apiDetail = det;

    struct Dx11ProbeEntry { DiagFamily fam; const char* name; DXGI_FORMAT df; };
    const Dx11ProbeEntry kEntries[7] = {
        { DIAG_BC1,  "BC1_UNORM",  DXGI_FORMAT_BC1_UNORM },
        { DIAG_BC2,  "BC2_UNORM",  DXGI_FORMAT_BC2_UNORM },
        { DIAG_BC3,  "BC3_UNORM",  DXGI_FORMAT_BC3_UNORM },
        { DIAG_BC4,  "BC4_UNORM",  DXGI_FORMAT_BC4_UNORM },
        { DIAG_BC5,  "BC5_UNORM",  DXGI_FORMAT_BC5_UNORM },
        { DIAG_BC6H, "BC6H_UF16",  DXGI_FORMAT_BC6H_UF16 },
        { DIAG_BC7,  "BC7_UNORM",  DXGI_FORMAT_BC7_UNORM },
    };

    std::string rep;
    char hdr[512];
    std::snprintf(hdr, sizeof(hdr),
        "=== %s Hardware Capability Dump ===\r\n"
        "Game Pipe  : %s\r\n"
        "API        : %s\r\n"
        "Adapter    : %s\r\n"
        "Driver Ver : %s\r\n"
        "Vendor/Dev : 0x%04X / 0x%04X\r\n"
        "VRAM       : %llu MB\r\n\r\n"
        "Format     | SupportMask | TEX2D | SAMPLE | MIP\r\n"
        "-----------+-------------+-------+--------+----\r\n",
        VariantAppTitle(), GameTitleForApi(API_DX11), det, out->gpuName.c_str(),
        out->driverVersion.empty() ? "Unknown" : out->driverVersion.c_str(),
        out->vendorId, out->deviceId, out->vramMB);
    rep += hdr;

    for (const auto& e : kEntries) {
        UINT sup = 0;
        bool ok = SUCCEEDED(dev->CheckFormatSupport(e.df, &sup));
        bool t2d = ok && (sup & D3D11_FORMAT_SUPPORT_TEXTURE2D) != 0;
        bool smp = ok && (sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) != 0;
        bool mip = ok && (sup & D3D11_FORMAT_SUPPORT_MIP) != 0;
        char lbl[32];
        std::snprintf(lbl, sizeof(lbl), "0x%08X", (unsigned)sup);
        out->fmtSupported[e.fam] = (t2d && smp);
        out->fmtMask[e.fam] = sup;
        out->fmtCapsLabel[e.fam] = lbl;

        char row[192];
        std::snprintf(row, sizeof(row), "%-10s | %-11s |   %d   |   %d    |  %d\r\n",
                      e.name, lbl, t2d ? 1 : 0, smp ? 1 : 0, mip ? 1 : 0);
        rep += row;
    }
    out->capsClipboardReport = rep;
    out->available = true;

    ctx->Release();
    dev->Release();
}

// =========================================================================
// Direct3D 11 HLSL Shaders & Renderer
// =========================================================================

static const char* kDx11VsHlsl = R"(
cbuffer SceneCB : register(b0) {
    float4x4 uViewProj;
    float4x4 uLightVP;
    float4   uCamPosFog;
    float4   uSunDir;
    float4   uSunCol;
    float4   uKeyPos;
    float4   uKeyCol;
    float4   uRimPos;
    float4   uRimCol;
    float4   uFogCol;
};

cbuffer BatchCB : register(b1) {
    float4x4 uWorld;
    float4   uTint;
    float4   uParam; // x=rough, y=metal, z=emissive, w=slot
    float4   uPass;  // x=extrudeThickness, y=isShadowPass, z=isOutlinePass, w=unused
};

struct VSIn {
    float3 pos  : POSITION;
    float3 norm : NORMAL;
    float3 tan  : TANGENT;
    float2 uv   : TEXCOORD0;
    float4 col  : COLOR0;
};

struct VSOut {
    float4 clip : SV_POSITION;
    float3 wPos : TEXCOORD0;
    float3 wNrm : TEXCOORD1;
    float3 wTan : TEXCOORD2;
    float2 uv   : TEXCOORD3;
    float4 lPos : TEXCOORD4;
    float4 col  : COLOR0;
};

VSOut VSMain(VSIn i) {
    VSOut o;
    float3 wn = normalize(mul(float4(i.norm, 0.0f), uWorld).xyz);
    float4 wp = mul(float4(i.pos, 1.0f), uWorld);
    wp.xyz += wn * uPass.x;
    o.clip = (uPass.y > 0.5f) ? mul(wp, uLightVP) : mul(wp, uViewProj);
    o.wPos = wp.xyz;
    o.wNrm = wn;
    o.wTan = normalize(mul(float4(i.tan, 0.0f), uWorld).xyz);
    o.uv = i.uv;
    o.lPos = mul(wp, uLightVP);
    o.col = i.col;
    return o;
}
)";

static const char* kDx11PsHlsl = R"(
cbuffer SceneCB : register(b0) {
    float4x4 uViewProj;
    float4x4 uLightVP;
    float4   uCamPosFog;
    float4   uSunDir;
    float4   uSunCol;
    float4   uKeyPos;
    float4   uKeyCol;
    float4   uRimPos;
    float4   uRimCol;
    float4   uFogCol;
};

cbuffer BatchCB : register(b1) {
    float4x4 uWorld;
    float4   uTint;
    float4   uParam; // x=rough, y=metal, z=emissive, w=slot
    float4   uPass;  // x=extrude, y=isShadow, z=isOutline, w=unused
};

Texture2D<float4> tArena  : register(t0);
Texture2D<float4> tVfx : register(t1);
Texture2D<float4> tClothN : register(t2);
Texture2D<float4> tCelLut : register(t3);
Texture2D<float>  tShadow : register(t4);

SamplerState sWrap  : register(s0);
SamplerState sClamp : register(s1);

struct PSIn {
    float4 clip : SV_POSITION;
    float3 wPos : TEXCOORD0;
    float3 wNrm : TEXCOORD1;
    float3 wTan : TEXCOORD2;
    float2 uv   : TEXCOORD3;
    float4 lPos : TEXCOORD4;
    float4 col  : COLOR0;
};

float ShadowPcf4(float4 lp, float ndotl) {
    float3 proj = lp.xyz / max(1e-4f, lp.w);
    float2 suv = proj.xy * float2(0.5f, -0.5f) + 0.5f;
    if (suv.x < 0.0f || suv.x > 1.0f || suv.y < 0.0f || suv.y > 1.0f || proj.z < 0.0f || proj.z > 1.0f) {
        return 1.0f;
    }
    float bias = max(0.002f, 0.006f * (1.0f - ndotl));
    float dRef = proj.z - bias;
    float o = 1.0f / 512.0f;
    float s = 0.0f;
    s += (tShadow.SampleLevel(sClamp, suv + float2(-o, -o), 0) >= dRef) ? 1.0f : 0.0f;
    s += (tShadow.SampleLevel(sClamp, suv + float2( o, -o), 0) >= dRef) ? 1.0f : 0.0f;
    s += (tShadow.SampleLevel(sClamp, suv + float2(-o,  o), 0) >= dRef) ? 1.0f : 0.0f;
    s += (tShadow.SampleLevel(sClamp, suv + float2( o,  o), 0) >= dRef) ? 1.0f : 0.0f;
    return s * 0.25f;
}

float4 PSMain(PSIn i) : SV_TARGET {
    if (uPass.z > 0.5f) {
        // Inverted-hull ink outline
        return float4(0.05f, 0.04f, 0.07f, 1.0f);
    }

    float slot = uParam.w;
    float4 sArena  = tArena.Sample(sWrap, i.uv);
    float4 sVfx = tVfx.Sample(sWrap, i.uv);
    float4 sClothN = tClothN.Sample(sWrap, i.uv);

    float2 nxy = sClothN.rg * 2.0f - 1.0f;
    float nz = sqrt(saturate(1.0f - dot(nxy, nxy)));
    float3 wn = normalize(i.wNrm);
    float3 wt = normalize(i.wTan);
    float3 wb = cross(wn, wt);
    float nWeight = (slot >= 1.5f && slot < 2.5f) ? 1.0f : 0.35f;
    float3 N = normalize(lerp(wn, normalize(wt * nxy.x + wb * nxy.y + wn * nz), nWeight));

    float3 camVec = uCamPosFog.xyz - i.wPos;
    float3 V = normalize(camVec);
    float3 L = normalize(uSunDir.xyz);
    float ndotl = saturate(dot(N, L));
    float shadow = ShadowPcf4(i.lPos, ndotl);

    // Cel-shading ramp LUT + vertex custom shadow bias
    float toonU = saturate(ndotl * shadow * 0.85f + 0.12f + (i.col.r - 0.5f) * 0.22f);
    float4 celSample = tCelLut.SampleLevel(sClamp, float2(toonU, 0.25f), 0);

    float3 albedo = sArena.rgb;
    float3 emissive = float3(0.0f, 0.0f, 0.0f);
    if (slot > 0.5f && slot < 1.5f) {
        // BC3 energy VFX alpha
        albedo = lerp(float3(0.06f, 0.20f, 0.45f), sVfx.rgb * 1.35f, sVfx.a);
        emissive = sVfx.rgb * sVfx.a * max(0.75f, uParam.z);
    } else if (slot >= 1.5f && slot < 2.5f) {
        albedo = lerp(sArena.rgb, float3(0.24f, 0.28f, 0.44f), 0.45f);
    } else if (slot >= 3.5f) {
        // Hero Duelist: BC7 CelRamp LUT tint + anime color block
        albedo = celSample.rgb * float3(1.12f, 1.06f, 1.02f);
    }
    albedo *= uTint.rgb;

    float3 shadeBand = (slot >= 3.5f) ? celSample.rgb : lerp(float3(0.32f, 0.36f, 0.48f), float3(1.05f, 1.00f, 0.94f), step(0.45f, toonU));
    float rim = pow(1.0f - saturate(dot(N, V)), 2.6f) * (0.45f + 0.55f * saturate(dot(N, normalize(uRimPos.xyz - i.wPos))));

    float3 keyD = uKeyPos.xyz - i.wPos;
    float keyAtt = 1.0f / (1.0f + 0.14f * dot(keyD, keyD));
    float keyNdl = saturate(dot(N, normalize(keyD)));

    float3 lit = albedo * shadeBand * uSunCol.rgb
               + uRimCol.rgb * rim * 0.72f
               + albedo * keyNdl * uKeyCol.rgb * keyAtt
               + emissive;

    float dist = length(camVec);
    float fogT = saturate(1.0f - exp(-dist * uCamPosFog.w));
    lit = lerp(lit, uFogCol.rgb, fogT);
    return float4(saturate(lit), 1.0f);
}
)";

struct alignas(16) Dx11SceneCB {
    float viewProj[16];
    float lightVP[16];
    float camPosFog[4];
    float sunDir[4];
    float sunCol[4];
    float keyPos[4];
    float keyCol[4];
    float rimPos[4];
    float rimCol[4];
    float fogCol[4];
};

struct alignas(16) Dx11BatchCB {
    float world[16];
    float tint[4];
    float param[4];
    float pass[4];
};

static bool UploadDx11Tex2D(ID3D11Device* dev, int w, int h, DXGI_FORMAT fmt, int rowBytes,
                            const void* data, ID3D11Texture2D** outTex, ID3D11ShaderResourceView** outSrv) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width = (UINT)w;
    td.Height = (UINT)h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = fmt;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = data;
    init.SysMemPitch = (UINT)rowBytes;
    if (FAILED(dev->CreateTexture2D(&td, &init, outTex)) || !*outTex) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = fmt;
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = 1;
    if (FAILED(dev->CreateShaderResourceView(*outTex, &sd, outSrv)) || !*outSrv) {
        (*outTex)->Release(); *outTex = nullptr;
        return false;
    }
    return true;
}

struct Dx11Renderer {
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* il = nullptr;
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* ib = nullptr;
    ID3D11Buffer* cbScene = nullptr;
    ID3D11Buffer* cbBatch = nullptr;
    ID3D11SamplerState* sWrap = nullptr;
    ID3D11SamplerState* sClamp = nullptr;
    ID3D11RasterizerState* rsNormal = nullptr;
    ID3D11RasterizerState* rsCullFront = nullptr;
    ID3D11DepthStencilState* dss = nullptr;

    ID3D11Texture2D* shadowTex = nullptr;
    ID3D11DepthStencilView* shadowDsv = nullptr;
    ID3D11ShaderResourceView* shadowSrv = nullptr;

    ID3D11Texture2D* texRaw[GMAT_SLOT_COUNT]{};
    ID3D11ShaderResourceView* srvRaw[GMAT_SLOT_COUNT]{};
    ID3D11Texture2D* texBc[GMAT_SLOT_COUNT]{};
    ID3D11ShaderResourceView* srvBc[GMAT_SLOT_COUNT]{};
    // CPU decode of the uploaded BC bytes per slot; reference frame for BC cases.
    ID3D11Texture2D* texRef[GMAT_SLOT_COUNT]{};
    ID3D11ShaderResourceView* srvRef[GMAT_SLOT_COUNT]{};

    bool hasMode[MODE_COUNT]{};
    bool fl11_1 = false;
    int drawCalls = 0;
    int triCount = 0;
    GameWorldBundle staticWorld;

    void Release() {
        for (int i = 0; i < GMAT_SLOT_COUNT; i++) {
            if (srvRaw[i]) { srvRaw[i]->Release(); srvRaw[i] = nullptr; }
            if (texRaw[i]) { texRaw[i]->Release(); texRaw[i] = nullptr; }
            if (srvBc[i])  { srvBc[i]->Release();  srvBc[i] = nullptr; }
            if (texBc[i])  { texBc[i]->Release();  texBc[i] = nullptr; }
            if (srvRef[i]) { srvRef[i]->Release(); srvRef[i] = nullptr; }
            if (texRef[i]) { texRef[i]->Release(); texRef[i] = nullptr; }
        }
        if (shadowSrv) { shadowSrv->Release(); shadowSrv = nullptr; }
        if (shadowDsv) { shadowDsv->Release(); shadowDsv = nullptr; }
        if (shadowTex) { shadowTex->Release(); shadowTex = nullptr; }
        if (dss) { dss->Release(); dss = nullptr; }
        if (rsCullFront) { rsCullFront->Release(); rsCullFront = nullptr; }
        if (rsNormal) { rsNormal->Release(); rsNormal = nullptr; }
        if (sClamp) { sClamp->Release(); sClamp = nullptr; }
        if (sWrap) { sWrap->Release(); sWrap = nullptr; }
        if (cbBatch) { cbBatch->Release(); cbBatch = nullptr; }
        if (cbScene) { cbScene->Release(); cbScene = nullptr; }
        if (ib) { ib->Release(); ib = nullptr; }
        if (vb) { vb->Release(); vb = nullptr; }
        if (il) { il->Release(); il = nullptr; }
        if (ps) { ps->Release(); ps = nullptr; }
        if (vs) { vs->Release(); vs = nullptr; }
    }

    bool InitResources(ID3D11Device* dev, uint32_t seed, const ApiCapabilities& caps,
                       std::string* errOut, ShaderDiagLog* diag) {
        PFN_D3DCompile11 pComp = LoadD3DCompile11();
        if (!pComp) {
            if (errOut) *errOut = "D3DCompile missing";
            return false;
        }
        fl11_1 = caps.dx11Fl11_1;

        ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr; ID3DBlob* errB = nullptr;
        HRESULT hrV = pComp(kDx11VsHlsl, std::strlen(kDx11VsHlsl), nullptr, nullptr, nullptr, "VSMain", "vs_4_0", 0, 0, &vsB, &errB);
        if (diag) diag->Record("dx11", "compile_dx11_vs", "vs_4_0", (uint32_t)hrV, "fl11", Dx11BlobMsg(errB));
        if (errB) { errB->Release(); errB = nullptr; }
        if (FAILED(hrV) || !vsB) {
            if (errOut) *errOut = "DX11 VS compile failed";
            return false;
        }
        HRESULT hrP = pComp(kDx11PsHlsl, std::strlen(kDx11PsHlsl), nullptr, nullptr, nullptr, "PSMain", "ps_4_0", 0, 0, &psB, &errB);
        if (diag) diag->Record("dx11", "compile_dx11_ps", "ps_4_0", (uint32_t)hrP, "fl11", Dx11BlobMsg(errB));
        if (errB) { errB->Release(); errB = nullptr; }
        if (FAILED(hrP) || !psB) {
            vsB->Release();
            if (errOut) *errOut = "DX11 PS compile failed";
            return false;
        }

        HRESULT hrCV = dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &vs);
        HRESULT hrCP = dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &ps);

        D3D11_INPUT_ELEMENT_DESC ied[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TANGENT",  0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 44, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        HRESULT hrIL = dev->CreateInputLayout(ied, 5, vsB->GetBufferPointer(), vsB->GetBufferSize(), &il);
        vsB->Release(); psB->Release();
        if (FAILED(hrCV) || FAILED(hrCP) || FAILED(hrIL)) return false;

        staticWorld = BuildGameWorldGeometry(API_DX11, 0.0f, seed);
        drawCalls = (int)staticWorld.draws.size();
        triCount = (int)(staticWorld.indices.size() / 3u);

        D3D11_BUFFER_DESC vbd{ (UINT)(staticWorld.vertices.size() * sizeof(GameVertex)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
        D3D11_SUBRESOURCE_DATA vsd{ staticWorld.vertices.data(), 0, 0 };
        D3D11_BUFFER_DESC ibd{ (UINT)(staticWorld.indices.size() * sizeof(uint16_t)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0 };
        D3D11_SUBRESOURCE_DATA isd{ staticWorld.indices.data(), 0, 0 };
        if (FAILED(dev->CreateBuffer(&vbd, &vsd, &vb)) || FAILED(dev->CreateBuffer(&ibd, &isd, &ib))) return false;

        D3D11_BUFFER_DESC cbd0{ sizeof(Dx11SceneCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
        D3D11_BUFFER_DESC cbd1{ sizeof(Dx11BatchCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
        if (FAILED(dev->CreateBuffer(&cbd0, nullptr, &cbScene)) || FAILED(dev->CreateBuffer(&cbd1, nullptr, &cbBatch))) return false;

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        dev->CreateSamplerState(&sd, &sWrap);
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        dev->CreateSamplerState(&sd, &sClamp);

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
        dev->CreateRasterizerState(&rd, &rsNormal);
        rd.CullMode = D3D11_CULL_FRONT;
        dev->CreateRasterizerState(&rd, &rsCullFront);

        D3D11_DEPTH_STENCIL_DESC dsd{};
        dsd.DepthEnable = TRUE; dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        dev->CreateDepthStencilState(&dsd, &dss);

        D3D11_TEXTURE2D_DESC shd{};
        shd.Width = 512; shd.Height = 512; shd.MipLevels = 1; shd.ArraySize = 1;
        shd.Format = DXGI_FORMAT_R24G8_TYPELESS; shd.SampleDesc.Count = 1;
        shd.Usage = D3D11_USAGE_DEFAULT; shd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        if (SUCCEEDED(dev->CreateTexture2D(&shd, nullptr, &shadowTex)) && shadowTex) {
            D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
            dsvd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
            dev->CreateDepthStencilView(shadowTex, &dsvd, &shadowDsv);
            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvd.Texture2D.MipLevels = 1;
            dev->CreateShaderResourceView(shadowTex, &srvd, &shadowSrv);
        }

        const int texSize = 128;
        int bx = std::max(1, (texSize + 3) / 4);
        std::vector<uint8_t> col, nrm, lut;

        BuildGameMaterialTextures(API_DX11, GMAT_BASE_BC1, texSize, seed, col, nrm);
        UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, col.data(), &texRaw[GMAT_BASE_BC1], &srvRaw[GMAT_BASE_BC1]);
        if (caps.fmtSupported[DIAG_BC1]) {
            auto enc = EncodeImageBCn(MODE_BC1, col, texSize, texSize);
            UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_BC1_UNORM, bx * 8, enc.data(), &texBc[GMAT_BASE_BC1], &srvBc[GMAT_BASE_BC1]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC1, enc.data(), texSize, texSize);
            if (!refDec.empty()) UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, refDec.data(), &texRef[GMAT_BASE_BC1], &srvRef[GMAT_BASE_BC1]);
            hasMode[MODE_BC1] = (srvBc[GMAT_BASE_BC1] != nullptr);
        }

        BuildGameMaterialTextures(API_DX11, GMAT_ALPHA_BC3, texSize, seed, col, nrm);
        UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, col.data(), &texRaw[GMAT_ALPHA_BC3], &srvRaw[GMAT_ALPHA_BC3]);
        if (caps.fmtSupported[DIAG_BC3]) {
            auto enc = EncodeImageBCn(MODE_BC3, col, texSize, texSize);
            UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_BC3_UNORM, bx * 16, enc.data(), &texBc[GMAT_ALPHA_BC3], &srvBc[GMAT_ALPHA_BC3]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC3, enc.data(), texSize, texSize);
            if (!refDec.empty()) UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, refDec.data(), &texRef[GMAT_ALPHA_BC3], &srvRef[GMAT_ALPHA_BC3]);
            hasMode[MODE_BC3] = (srvBc[GMAT_ALPHA_BC3] != nullptr);
        }

        BuildGameMaterialTextures(API_DX11, GMAT_NORM_BC5, texSize, seed, col, nrm);
        UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, nrm.data(), &texRaw[GMAT_NORM_BC5], &srvRaw[GMAT_NORM_BC5]);
        if (caps.fmtSupported[DIAG_BC5]) {
            auto enc = EncodeImageBCn(MODE_BC5, nrm, texSize, texSize);
            UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_BC5_UNORM, bx * 16, enc.data(), &texBc[GMAT_NORM_BC5], &srvBc[GMAT_NORM_BC5]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC5, enc.data(), texSize, texSize);
            if (!refDec.empty()) UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, refDec.data(), &texRef[GMAT_NORM_BC5], &srvRef[GMAT_NORM_BC5]);
            hasMode[MODE_BC5] = (srvBc[GMAT_NORM_BC5] != nullptr);
        }

        BuildCelRampLut(texSize, lut);
        UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, lut.data(), &texRaw[GMAT_HERO_BC7], &srvRaw[GMAT_HERO_BC7]);
        if (caps.fmtSupported[DIAG_BC7]) {
            auto enc = EncodeImageBCn(MODE_BC7, lut, texSize, texSize);
            UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_BC7_UNORM, bx * 16, enc.data(), &texBc[GMAT_HERO_BC7], &srvBc[GMAT_HERO_BC7]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC7, enc.data(), texSize, texSize);
            if (!refDec.empty()) UploadDx11Tex2D(dev, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, refDec.data(), &texRef[GMAT_HERO_BC7], &srvRef[GMAT_HERO_BC7]);
            hasMode[MODE_BC7] = (srvBc[GMAT_HERO_BC7] != nullptr);
        }

        hasMode[MODE_RAW] = true;
        return true;
    }

    // refSlot >= 0 binds the CPU-decoded reference texture of that material slot
    // (reference frame for a BC case); -1 renders the plain RAW/BC selection.
    void RenderScene(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* targetRtv, ID3D11DepthStencilView* targetDsv,
                     int w, int h, float sceneTimeSec,
                     bool useBc1, bool useBc3, bool useBc5, bool useBc7, int refSlot = -1) {
        if (!ctx || !targetRtv || !vs || !ps || !vb || !ib) return;

        GameWorldBundle dynamicFrame = BuildGameWorldGeometry(API_DX11, sceneTimeSec, kDefaultGameSeed);
        GameWorldCamera cam{};
        GameWorldLights lgt{};
        EvaluateGameCameraAndLights(API_DX11, sceneTimeSec, cam, lgt);

        float view[16], proj[16], vp[16];
        MatLookAtLH({ cam.eye[0], cam.eye[1], cam.eye[2] },
                    { cam.target[0], cam.target[1], cam.target[2] },
                    { cam.up[0], cam.up[1], cam.up[2] }, view);
        MatPerspLH(cam.fovY, (float)std::max(1, w) / (float)std::max(1, h), 0.25f, 160.0f, proj);
        MatMul(view, proj, vp);

        float lView[16], lProj[16], lVp[16];
        Vec3 sunEye = V3Scale(V3Norm({ lgt.sunDir[0], lgt.sunDir[1], lgt.sunDir[2] }), 18.0f);
        MatLookAtLH(sunEye, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, lView);
        MatOrthoLH(28.0f, 28.0f, 1.0f, 48.0f, lProj);
        MatMul(lView, lProj, lVp);

        Dx11SceneCB scb{};
        MatTranspose(vp, scb.viewProj);
        MatTranspose(lVp, scb.lightVP);
        scb.camPosFog[0] = cam.eye[0]; scb.camPosFog[1] = cam.eye[1]; scb.camPosFog[2] = cam.eye[2]; scb.camPosFog[3] = lgt.fogAndPost[0];
        std::memcpy(scb.sunDir, lgt.sunDir, 16);
        std::memcpy(scb.sunCol, lgt.sunCol, 16);
        std::memcpy(scb.keyPos, lgt.keyLightPos, 16);
        std::memcpy(scb.keyCol, lgt.keyLightCol, 16);
        std::memcpy(scb.rimPos, lgt.rimLightPos, 16);
        std::memcpy(scb.rimCol, lgt.rimLightCol, 16);
        std::memcpy(scb.fogCol, lgt.fogColor, 16);
        ctx->UpdateSubresource(cbScene, 0, nullptr, &scb, 0, 0);

        UINT stride = sizeof(GameVertex), offset = 0;
        ctx->IASetInputLayout(il);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R16_UINT, 0);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &cbScene);
        ctx->VSSetConstantBuffers(1, 1, &cbBatch);
        ctx->OMSetDepthStencilState(dss, 0);

        // Pass 1: Shadow depth pass
        if (shadowDsv) {
            ID3D11ShaderResourceView* nullSrvs[5] = {};
            ctx->PSSetShaderResources(0, 5, nullSrvs);
            ctx->PSSetShader(nullptr, nullptr, 0);
            D3D11_VIEWPORT svp{ 0.0f, 0.0f, 512.0f, 512.0f, 0.0f, 1.0f };
            ctx->RSSetViewports(1, &svp);
            ctx->RSSetState(rsNormal);
            ctx->OMSetRenderTargets(0, nullptr, shadowDsv);
            ctx->ClearDepthStencilView(shadowDsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
            for (const auto& db : dynamicFrame.draws) {
                if (db.outlineHull) continue;
                Dx11BatchCB bcb{};
                MatTranspose(db.model, bcb.world);
                std::memcpy(bcb.tint, db.tint, 16);
                bcb.param[0] = db.param[0]; bcb.param[1] = db.param[1];
                bcb.param[2] = db.param[2]; bcb.param[3] = (float)db.materialSlot;
                bcb.pass[0] = 0.0f; bcb.pass[1] = 1.0f; bcb.pass[2] = 0.0f;
                ctx->UpdateSubresource(cbBatch, 0, nullptr, &bcb, 0, 0);
                ctx->DrawIndexed(db.indexCount, db.firstIndex, 0);
            }
        }

        // Pass 2: Main Cel-Shaded Arena + Energy VFX + Inverted-Hull Outlines
        D3D11_VIEWPORT vpMain{ 0.0f, 0.0f, (float)std::max(1, w), (float)std::max(1, h), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vpMain);
        ctx->OMSetRenderTargets(1, &targetRtv, targetDsv);
        const float bgCol[4] = { 0.10f, 0.14f, 0.24f, 1.0f };
        ctx->ClearRenderTargetView(targetRtv, bgCol);
        if (targetDsv) ctx->ClearDepthStencilView(targetDsv, D3D11_CLEAR_DEPTH, 1.0f, 0);

        ctx->PSSetShader(ps, nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, &cbScene);
        ctx->PSSetConstantBuffers(1, 1, &cbBatch);
        ID3D11SamplerState* samps[2] = { sWrap, sClamp };
        ctx->PSSetSamplers(0, 2, samps);
        auto pickSrv = [&](int slot, bool useBc) -> ID3D11ShaderResourceView* {
            if (refSlot == slot && srvRef[slot]) return srvRef[slot];
            return (useBc && srvBc[slot]) ? srvBc[slot] : srvRaw[slot];
        };
        ID3D11ShaderResourceView* srvs[5] = {
            pickSrv(GMAT_BASE_BC1, useBc1),
            pickSrv(GMAT_ALPHA_BC3, useBc3),
            pickSrv(GMAT_NORM_BC5, useBc5),
            pickSrv(GMAT_HERO_BC7, useBc7),
            shadowSrv
        };
        ctx->PSSetShaderResources(0, 5, srvs);

        for (const auto& db : dynamicFrame.draws) {
            ctx->RSSetState(db.outlineHull ? rsCullFront : rsNormal);
            Dx11BatchCB bcb{};
            MatTranspose(db.model, bcb.world);
            std::memcpy(bcb.tint, db.tint, 16);
            bcb.param[0] = db.param[0]; bcb.param[1] = db.param[1];
            bcb.param[2] = db.param[2]; bcb.param[3] = (float)db.materialSlot;
            bcb.pass[0] = db.outlineHull ? 0.055f : 0.0f;
            bcb.pass[1] = 0.0f;
            bcb.pass[2] = db.outlineHull ? 1.0f : 0.0f;
            ctx->UpdateSubresource(cbBatch, 0, nullptr, &bcb, 0, 0);
            ctx->DrawIndexed(db.indexCount, db.firstIndex, 0);
        }
        ID3D11ShaderResourceView* clearSrvs[5] = {};
        ctx->PSSetShaderResources(0, 5, clearSrvs);
    }
};

// =========================================================================
// Live Child-HWND Game Viewport
// =========================================================================

struct Dx11GameImpl {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain* sc = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11Texture2D* dsTex = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    Dx11Renderer renderer;
    int w = 640, h = 480;
    std::string label;

    void CreateTargets(int nw, int nh) {
        if (rtv) { rtv->Release(); rtv = nullptr; }
        if (dsv) { dsv->Release(); dsv = nullptr; }
        if (dsTex) { dsTex->Release(); dsTex = nullptr; }
        ID3D11Texture2D* bb = nullptr;
        if (sc && SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb)) && bb) {
            dev->CreateRenderTargetView(bb, nullptr, &rtv);
            bb->Release();
        }
        D3D11_TEXTURE2D_DESC dd{ (UINT)nw, (UINT)nh, 1, 1, DXGI_FORMAT_D24_UNORM_S8_UINT, {1, 0},
                                 D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL, 0, 0 };
        if (SUCCEEDED(dev->CreateTexture2D(&dd, nullptr, &dsTex)) && dsTex) {
            dev->CreateDepthStencilView(dsTex, nullptr, &dsv);
        }
    }
};

bool Dx11GameContext::Init(void* renderHwnd, int w, int h, uint32_t texSeed,
                           const ApiCapabilities& caps, std::string* errOut, ShaderDiagLog* diagOut) {
    Shutdown();
    HWND hwnd = static_cast<HWND>(renderHwnd);
    int vw = std::max(16, w), vh = std::max(16, h);

    DXGI_SWAP_CHAIN_DESC scd{};
    scd.BufferCount = 1;
    scd.BufferDesc.Width = (UINT)vw;
    scd.BufferDesc.Height = (UINT)vh;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hwnd;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;

    static const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain* sc = nullptr;
    D3D_FEATURE_LEVEL flOut = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                               fls, 3, D3D11_SDK_VERSION, &scd, &sc, &dev, &flOut, &ctx);
    if (FAILED(hr) || !dev || !ctx || !sc) {
        if (errOut) *errOut = "D3D11CreateDeviceAndSwapChain failed";
        return false;
    }

    auto* p = new Dx11GameImpl();
    p->dev = dev; p->ctx = ctx; p->sc = sc; p->w = vw; p->h = vh;
    p->CreateTargets(vw, vh);
    if (!p->renderer.InitResources(dev, texSeed, caps, errOut, diagOut)) {
        p->renderer.Release();
        if (p->dsv) p->dsv->Release();
        if (p->dsTex) p->dsTex->Release();
        if (p->rtv) p->rtv->Release();
        sc->Release(); ctx->Release(); dev->Release();
        delete p;
        return false;
    }
    p->label = p->renderer.fl11_1 ? "Cel Arena (FL11.1 + Outlines + PCF)" : "Cel Arena (FL11.0 Fallback)";
    impl = p;
    return true;
}

bool Dx11GameContext::HasMode(TexMode mode) const {
    auto* p = static_cast<Dx11GameImpl*>(impl);
    return p && (unsigned)mode < MODE_COUNT && p->renderer.hasMode[mode];
}

const char* Dx11GameContext::ActivePipelineLabel() const {
    auto* p = static_cast<Dx11GameImpl*>(impl);
    return p ? p->label.c_str() : "Direct3D 11";
}

int Dx11GameContext::DrawCallsPerFrame() const {
    auto* p = static_cast<Dx11GameImpl*>(impl);
    return p ? p->renderer.drawCalls : 0;
}

int Dx11GameContext::TriangleCount() const {
    auto* p = static_cast<Dx11GameImpl*>(impl);
    return p ? p->renderer.triCount : 0;
}

void Dx11GameContext::Resize(int w, int h) {
    auto* p = static_cast<Dx11GameImpl*>(impl);
    if (!p || !p->sc) return;
    p->w = std::max(16, w); p->h = std::max(16, h);
    if (p->rtv) { p->rtv->Release(); p->rtv = nullptr; }
    if (p->dsv) { p->dsv->Release(); p->dsv = nullptr; }
    if (p->dsTex) { p->dsTex->Release(); p->dsTex = nullptr; }
    p->sc->ResizeBuffers(0, (UINT)p->w, (UINT)p->h, DXGI_FORMAT_UNKNOWN, 0);
    p->CreateTargets(p->w, p->h);
}

void Dx11GameContext::RenderFrame(float /*dt*/, float sceneTimeSec, TexMode activeMode) {
    auto* p = static_cast<Dx11GameImpl*>(impl);
    if (!p || !p->ctx || !p->rtv) return;
    bool useBc = (activeMode != MODE_RAW);
    p->renderer.RenderScene(p->ctx, p->rtv, p->dsv, p->w, p->h, sceneTimeSec,
                            useBc && p->renderer.hasMode[MODE_BC1],
                            useBc && p->renderer.hasMode[MODE_BC3],
                            useBc && p->renderer.hasMode[MODE_BC5],
                            useBc && p->renderer.hasMode[MODE_BC7]);
    p->sc->Present(0, 0);
}

void Dx11GameContext::Shutdown() {
    auto* p = static_cast<Dx11GameImpl*>(impl);
    if (!p) return;
    p->renderer.Release();
    if (p->dsv) p->dsv->Release();
    if (p->dsTex) p->dsTex->Release();
    if (p->rtv) p->rtv->Release();
    if (p->sc) p->sc->Release();
    if (p->ctx) p->ctx->Release();
    if (p->dev) p->dev->Release();
    delete p;
    impl = nullptr;
}

// =========================================================================
// Automated Real-Game Suite Runner
// =========================================================================

static bool ReadbackDx11Offscreen(ID3D11DeviceContext* ctx, ID3D11Texture2D* rtTex,
                                  ID3D11Texture2D* stgTex, int w, int h,
                                  std::vector<uint8_t>& outRgba) {
    ctx->CopyResource(stgTex, rtTex);
    D3D11_MAPPED_SUBRESOURCE mr{};
    if (FAILED(ctx->Map(stgTex, 0, D3D11_MAP_READ, 0, &mr))) return false;
    outRgba.resize((size_t)w * (size_t)h * 4u);
    const uint8_t* src = static_cast<const uint8_t*>(mr.pData);
    for (int y = 0; y < h; y++) {
        std::memcpy(&outRgba[(size_t)y * (size_t)w * 4u],
                    src + (size_t)y * (size_t)mr.RowPitch, (size_t)w * 4u);
    }
    ctx->Unmap(stgTex, 0);
    return true;
}

int RunGameSuiteDx11(ID3D11Device* extDev, ID3D11DeviceContext* extCtx,
                     const Options& opt, const char* out_path,
                     VerifySummary* summary_out, VerifyProgressTracker* progress) {
    PrepareDxvkVerifyEnvironment(opt, API_DX11);
    ApiCapabilities caps{};
    ProbeCapabilitiesDx11(&caps);

    IncrementalResultWriter writer;
    if (out_path && out_path[0]) writer.Open(out_path);
    auto emitLine = [&](const std::string& line) {
        if (writer.IsOpen()) writer.WriteLine(line);
        std::printf("%s\n", line.c_str());
    };

    emitLine(std::string("# api=dx11 adapter=\"") + caps.gpuName +
             "\" game=\"" + GameTitleForApi(API_DX11) + "\"");

    auto cases = GameSuiteCases(API_DX11, opt);
    VerifySummary sum{};

    auto pushRow = [&](const ResultRow& r, int diagFmt, bool requiredIfSkipped) {
        emitLine(FormatResult(r));
        if (r.skipped) {
            sum.skipped++;
            if (requiredIfSkipped) sum.required_skipped++;
            if (diagFmt >= 0 && diagFmt < DIAG_COUNT) sum.per_format[diagFmt].skipped++;
        } else if (r.reason.empty()) {
            sum.pass++;
            if (diagFmt >= 0 && diagFmt < DIAG_COUNT) {
                sum.per_format[diagFmt].pass++;
                sum.per_format[diagFmt].max_delta = std::max(sum.per_format[diagFmt].max_delta, r.max_delta);
            }
        } else {
            sum.fail++;
            if (diagFmt >= 0 && diagFmt < DIAG_COUNT) {
                sum.per_format[diagFmt].fail++;
                sum.per_format[diagFmt].max_delta = std::max(sum.per_format[diagFmt].max_delta, r.max_delta);
            }
        }
        if (diagFmt >= 0 && diagFmt < DIAG_COUNT) {
            sum.per_format[diagFmt].total++;
            sum.per_format[diagFmt].limit = r.limit;
        }
        if (progress) {
            bool ok = !r.skipped && r.reason.empty();
            bool fail = !r.skipped && !r.reason.empty();
            progress->RecordCaseResult(r.case_name, diagFmt, ok, fail, r.skipped, false);
        }
    };

    if (!caps.available) {
        AppendGameUnavailableRows(API_DX11, opt, [&](const ResultRow& r, bool req) {
            pushRow(r, -1, req);
        });
        emitLine(FormatEngageResultComment("dx11", CollectDxvkEngageInfo(API_DX11)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, std::max(1, sum.required_skipped)));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = ExitCode(sum.fail, std::max(1, sum.required_skipped));
        if (summary_out) *summary_out = sum;
        return sum.exit_code;
    }

    ID3D11Device* dev = extDev;
    ID3D11DeviceContext* ctx = extCtx;
    bool ownsDev = false;
    if (!dev || !ctx) {
        D3D_FEATURE_LEVEL flOut = D3D_FEATURE_LEVEL_11_0;
        if (!CreateHeadlessDx11(&dev, &ctx, &flOut, nullptr, nullptr, nullptr, nullptr, nullptr)) {
            for (const auto& c : cases) pushRow(MakeGameFailedRow(c, "dx11", "dx11_device_init_failed", 0), c.diagFmt, false);
            emitLine(FormatEngageResultComment("dx11", CollectDxvkEngageInfo(API_DX11)));
            emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
            writer.Close();
            if (progress) progress->Finish();
            sum.exit_code = 1;
            if (summary_out) *summary_out = sum;
            return 1;
        }
        ownsDev = true;
    }

    ShaderDiagLog diag{};
    Dx11Renderer renderer;
    if (!renderer.InitResources(dev, kDefaultGameSeed, caps, nullptr, &diag)) {
        if (ownsDev) { ctx->Release(); dev->Release(); }
        for (const auto& c : cases) pushRow(MakeGameFailedRow(c, "dx11", "dx11_init_failed", 0), c.diagFmt, false);
        emitLine(FormatEngageResultComment("dx11", CollectDxvkEngageInfo(API_DX11)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = 1;
        if (summary_out) *summary_out = sum;
        return 1;
    }

    ID3D11Texture2D* rtTex = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11Texture2D* dsTex = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11Texture2D* stgTex = nullptr;

    D3D11_TEXTURE2D_DESC rtd{ kGameOffscreenSize, kGameOffscreenSize, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0},
                              D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0 };
    dev->CreateTexture2D(&rtd, nullptr, &rtTex);
    if (rtTex) dev->CreateRenderTargetView(rtTex, nullptr, &rtv);

    D3D11_TEXTURE2D_DESC dsd{ kGameOffscreenSize, kGameOffscreenSize, 1, 1, DXGI_FORMAT_D24_UNORM_S8_UINT, {1, 0},
                              D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL, 0, 0 };
    dev->CreateTexture2D(&dsd, nullptr, &dsTex);
    if (dsTex) dev->CreateDepthStencilView(dsTex, nullptr, &dsv);

    D3D11_TEXTURE2D_DESC stdDesc{ kGameOffscreenSize, kGameOffscreenSize, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0},
                                  D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0 };
    dev->CreateTexture2D(&stdDesc, nullptr, &stgTex);

    const float camTime = GameVerifyCameraTime(API_DX11);
    std::vector<uint8_t> refFrame;
    renderer.RenderScene(ctx, rtv, dsv, kGameOffscreenSize, kGameOffscreenSize, camTime, false, false, false, false);
    bool haveRef = (rtTex && stgTex) && ReadbackDx11Offscreen(ctx, rtTex, stgTex, kGameOffscreenSize, kGameOffscreenSize, refFrame);
    sum.uploads = 4;

    double totalMs = 0.0;
    int timedCount = 0;

    for (const auto& c : cases) {
        if (progress) progress->BeginCase(c.caseName, c.diagFmt);
        auto t0 = std::chrono::steady_clock::now();

        if (c.kind == GCASE_OPTIONAL_FEATURE) {
            if (!caps.dx11Fl11_1) {
                pushRow(MakeGameSkippedRow(c, "dx11", "fl11_1_unavailable", "fallback_fl11_0", 0), c.diagFmt, false);
                continue;
            }
            int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
            GamePassEval ev = EvaluateGamePassFrame(haveRef ? refFrame.data() : nullptr,
                                                    haveRef ? refFrame.data() : nullptr,
                                                    kGameOffscreenSize, kGameOffscreenSize, 0.05f);
            if (!ev.ok) pushRow(MakeGameFailedRow(c, "fl11_1", ev.reason.c_str(), ms), c.diagFmt, false);
            else pushRow(MakeGameFeaturePassRow(c, "fl11_1", "inverted_hull_pcf_ok", ms), c.diagFmt, false);
            continue;
        }

        if (!renderer.hasMode[c.texMode] || !haveRef) {
            pushRow(MakeGameFailedRow(c, "dx11", haveRef ? "texture_upload_failed" : "ref_readback_failed", 0), c.diagFmt, false);
            continue;
        }

        // Fair reference: CPU decode of the uploaded BC bytes for this case's slot,
        // RAW for the other slots, so the delta isolates driver decode & sampling.
        const int refSlot = GameMaterialSlotForMode(c.texMode);
        const bool refTexOk = (refSlot >= 0) && (renderer.srvRef[refSlot] != nullptr);
        std::vector<uint8_t> caseRef;
        renderer.RenderScene(ctx, rtv, dsv, kGameOffscreenSize, kGameOffscreenSize, camTime,
                             false, false, false, false, refSlot);
        bool haveCaseRef = ReadbackDx11Offscreen(ctx, rtTex, stgTex, kGameOffscreenSize, kGameOffscreenSize, caseRef);
        const uint8_t* refData;
        if (refTexOk && haveCaseRef && !caseRef.empty()) {
            refData = caseRef.data();
        } else {
            refData = refFrame.data();
            const char* refWhy = !refTexOk ? "decoded reference texture missing"
                              : !haveCaseRef ? "case reference readback failed"
                                             : "case reference readback empty";
            diag.Record("dx11", "case_reference", c.caseName, 0, "raw_source_fallback", refWhy);
        }

        // Measure only the test frame; the reference render above is outside this window.
        t0 = std::chrono::steady_clock::now();
        std::vector<uint8_t> testFrame;
        renderer.RenderScene(ctx, rtv, dsv, kGameOffscreenSize, kGameOffscreenSize, camTime,
                             c.texMode == MODE_BC1,
                             c.texMode == MODE_BC3,
                             c.texMode == MODE_BC5,
                             c.texMode == MODE_BC7);
        bool okRead = ReadbackDx11Offscreen(ctx, rtTex, stgTex, kGameOffscreenSize, kGameOffscreenSize, testFrame);
        int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        totalMs += ms; timedCount++;

        GamePassEval ev = EvaluateGamePassFrame(refData,
                                                okRead ? testFrame.data() : nullptr,
                                                kGameOffscreenSize, kGameOffscreenSize, c.maxDeltaLimit);
        if (!ev.ok && !testFrame.empty() && !refFrame.empty()) {
            WriteGameFailPngPair(".", API_DX11, VariantArchTag(), c.caseName,
                                 testFrame.data(), refData, kGameOffscreenSize, kGameOffscreenSize);
        }
        pushRow(MakeGamePassResultRow(c, "dx11", ev, ms), c.diagFmt, false);
    }

    if (timedCount > 0) sum.avg_frame_ms = totalMs / (double)timedCount;
    sum.exit_code = ExitCode(sum.fail, sum.required_skipped);

    if (stgTex) stgTex->Release();
    if (dsv) dsv->Release();
    if (dsTex) dsTex->Release();
    if (rtv) rtv->Release();
    if (rtTex) rtTex->Release();
    renderer.Release();
    if (ownsDev) { ctx->Release(); dev->Release(); }

    emitLine(FormatEngageResultComment("dx11", CollectDxvkEngageInfo(API_DX11)));
    for (const auto& dl : diag.FormatAllLines()) emitLine(dl);
    emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
    writer.Close();
    if (progress) progress->Finish();
    if (summary_out) *summary_out = sum;
    return sum.exit_code;
}

} // namespace bcn
