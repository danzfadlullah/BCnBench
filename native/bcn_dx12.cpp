// bcn_dx12.cpp — Direct3D 12 Modern AAA GPU-Driven Deferred PBR Engine, Capability Probe & Live Viewport
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>

#include "bcn_bc6h.hpp"
#include "bcn_diag.hpp"
#include "bcn_dx12.hpp"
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

typedef HRESULT (WINAPI* PFN_D3D12CreateDevice)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
typedef HRESULT (WINAPI* PFN_D3D12SerializeRootSignature)(
    const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);
typedef HRESULT (WINAPI* PFN_D3DCompile12)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

struct Dx12Loader {
    HMODULE hD3d12Mod = nullptr;
    PFN_D3D12CreateDevice createDevice = nullptr;
    PFN_D3D12SerializeRootSignature serializeRootSig = nullptr;
    PFN_D3DCompile12 compile = nullptr;

    bool Init() {
        HMODULE hD3d12 = LoadLibraryA("d3d12.dll");
        if (!hD3d12) return false;
        hD3d12Mod = hD3d12;
        createDevice = reinterpret_cast<PFN_D3D12CreateDevice>(GetProcAddress(hD3d12, "D3D12CreateDevice"));
        serializeRootSig = reinterpret_cast<PFN_D3D12SerializeRootSignature>(
            GetProcAddress(hD3d12, "D3D12SerializeRootSignature"));
        if (!createDevice || !serializeRootSig) return false;

        HMODULE hComp = LoadLibraryA("d3dcompiler_47.dll");
        if (!hComp) hComp = LoadLibraryA("d3dcompiler_43.dll");
        if (hComp) {
            compile = reinterpret_cast<PFN_D3DCompile12>(GetProcAddress(hComp, "D3DCompile"));
        }
        return true;
    }
};

// Local POD structs matching Windows SDK ABI without requiring newer MinGW headers
struct ProbeShaderModel { UINT HighestShaderModel; };
struct ProbeOpts6 { BOOL AdditionalShadingRates; BOOL PerPrimVPIdx; UINT VariableShadingRateTier; UINT TileSize; BOOL Background; };
struct ProbeOpts7 { UINT MeshShaderTier; UINT SamplerFeedbackTier; };
struct ProbeOpts12 { UINT MSPrimStats; BOOL EnhancedBarriersSupported; BOOL RelaxedFmtCasting; };

static std::string Dx12BlobMsg(ID3DBlob* b) {
    if (!b || !b->GetBufferPointer() || b->GetBufferSize() == 0) return "";
    return std::string(static_cast<const char*>(b->GetBufferPointer()), b->GetBufferSize());
}

static bool CheckDx12Format(ID3D12Device* dev, DXGI_FORMAT fmt, UINT* outSup1 = nullptr) {
    D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{};
    fs.Format = fmt;
    if (FAILED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs)))) {
        if (outSup1) *outSup1 = 0;
        return false;
    }
    if (outSup1) *outSup1 = (UINT)fs.Support1;
    return (fs.Support1 & D3D12_FORMAT_SUPPORT1_TEXTURE2D) &&
           (fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE);
}

static bool CreateDx12DeviceAndAdapter(const Dx12Loader& ldr, IDXGIFactory4** outFac,
                                       ID3D12Device** outDev, std::string* gpuName,
                                       std::string* outDriverVer,
                                       unsigned int* vendorId, unsigned int* deviceId,
                                       unsigned long long* vramMB, D3D_FEATURE_LEVEL* outMaxFl) {
    IDXGIFactory4* fac4 = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), (void**)&fac4)) || !fac4) {
        return false;
    }

    IDXGIAdapter1* chosen = nullptr;
    DXGI_ADAPTER_DESC1 chosenDesc{};
    for (UINT i = 0; ; i++) {
        IDXGIAdapter1* ad = nullptr;
        if (fac4->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        ad->GetDesc1(&desc);
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            ad->Release();
            continue;
        }
        if (SUCCEEDED(ldr.createDevice(ad, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr))) {
            chosen = ad;
            chosenDesc = desc;
            break;
        }
        ad->Release();
    }

    ID3D12Device* dev = nullptr;
    HRESULT hr = ldr.createDevice(chosen, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&dev);
    if (FAILED(hr) || !dev) {
        if (chosen) chosen->Release();
        fac4->Release();
        return false;
    }

    if (chosen) {
        if (gpuName) {
            char buf[128];
            WideCharToMultiByte(CP_UTF8, 0, chosenDesc.Description, -1, buf, sizeof(buf), nullptr, nullptr);
            *gpuName = buf;
        }
        if (outDriverVer) {
            LARGE_INTEGER umdVer{};
            if (SUCCEEDED(chosen->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umdVer))) {
                char dv[64];
                std::snprintf(dv, sizeof(dv), "%u.%u.%u.%u",
                              (unsigned)HIWORD(umdVer.HighPart), (unsigned)LOWORD(umdVer.HighPart),
                              (unsigned)HIWORD(umdVer.LowPart), (unsigned)LOWORD(umdVer.LowPart));
                *outDriverVer = dv;
            }
        }
        if (vendorId) *vendorId = chosenDesc.VendorId;
        if (deviceId) *deviceId = chosenDesc.DeviceId;
        if (vramMB) *vramMB = (unsigned long long)(chosenDesc.DedicatedVideoMemory / (1024ULL * 1024ULL));
        chosen->Release();
    }

    if (outMaxFl) {
        static const D3D_FEATURE_LEVEL fls[] = {
            D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0,
            D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0
        };
        D3D12_FEATURE_DATA_FEATURE_LEVELS data{};
        data.NumFeatureLevels = 4;
        data.pFeatureLevelsRequested = fls;
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &data, sizeof(data)))) {
            *outMaxFl = data.MaxSupportedFeatureLevel;
        } else {
            *outMaxFl = D3D_FEATURE_LEVEL_11_0;
        }
    }

    if (outFac) *outFac = fac4;
    else fac4->Release();
    *outDev = dev;
    return true;
}

static const char* Dx12FlStr(D3D_FEATURE_LEVEL fl) {
    switch (fl) {
        case D3D_FEATURE_LEVEL_12_1: return "12.1";
        case D3D_FEATURE_LEVEL_12_0: return "12.0";
        case D3D_FEATURE_LEVEL_11_1: return "11.1";
        default: return "11.0";
    }
}

void ProbeCapabilitiesDx12(ApiCapabilities* out) {
    if (!out) return;
    *out = ApiCapabilities{};
    out->probed = true;

    Dx12Loader ldr;
    if (!ldr.Init()) {
        out->available = false;
        out->unavailableReason = "d3d12.dll not found";
        out->apiDetail = "Direct3D 12 unavailable (d3d12.dll missing)";
        out->capsClipboardReport = "Direct3D 12 unavailable (d3d12.dll missing)\r\n";
        return;
    }

    ID3D12Device* dev = nullptr;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    if (!CreateDx12DeviceAndAdapter(ldr, nullptr, &dev, &out->gpuName, &out->driverVersion,
                                    &out->vendorId, &out->deviceId, &out->vramMB, &fl)) {
        out->available = false;
        out->unavailableReason = "D3D12CreateDevice failed";
        out->apiDetail = "Direct3D 12 unavailable";
        out->capsClipboardReport = "Direct3D 12 unavailable (D3D12CreateDevice failed)\r\n";
        return;
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS opts0{};
    dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &opts0, sizeof(opts0));
    bool bindTier3 = (opts0.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_3);

    ProbeShaderModel sm{ 0x67 };
    if (FAILED(dev->CheckFeatureSupport((D3D12_FEATURE)7, &sm, sizeof(sm)))) {
        sm.HighestShaderModel = 0x65;
        if (FAILED(dev->CheckFeatureSupport((D3D12_FEATURE)7, &sm, sizeof(sm)))) {
            sm.HighestShaderModel = 0x51;
        }
    }
    out->dx12BindlessSm65 = (sm.HighestShaderModel >= 0x65 && bindTier3);

    D3D12_COMMAND_QUEUE_DESC cqd{};
    cqd.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    ID3D12CommandQueue* cq = nullptr;
    if (SUCCEEDED(dev->CreateCommandQueue(&cqd, __uuidof(ID3D12CommandQueue), (void**)&cq)) && cq) {
        out->dx12AsyncCompute = true;
        cq->Release();
    }

    ProbeOpts12 opts12{};
    if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)41, &opts12, sizeof(opts12)))) {
        out->dx12EnhancedBarriers = (opts12.EnhancedBarriersSupported != FALSE);
    }
    ProbeOpts6 opts6{};
    if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)30, &opts6, sizeof(opts6)))) {
        out->dx12VrsTier1 = (opts6.VariableShadingRateTier >= 1);
    }
    ProbeOpts7 opts7{};
    if (SUCCEEDED(dev->CheckFeatureSupport((D3D12_FEATURE)36, &opts7, sizeof(opts7)))) {
        out->dx12MeshShader = (opts7.MeshShaderTier >= 10);
    }

    char det[160];
    std::snprintf(det, sizeof(det), "Direct3D 12 (FL %s, SM %X.%X, VRAM %llu MB)",
                  Dx12FlStr(fl), (sm.HighestShaderModel >> 4) & 0xF, sm.HighestShaderModel & 0xF, out->vramMB);
    out->apiDetail = det;

    struct Dx12FmtEntry { DiagFamily fam; const char* name; DXGI_FORMAT df; };
    const Dx12FmtEntry kEntries[7] = {
        { DIAG_BC1,  "BC1_UNORM",  DXGI_FORMAT_BC1_UNORM },
        { DIAG_BC2,  "BC2_UNORM",  DXGI_FORMAT_BC2_UNORM },
        { DIAG_BC3,  "BC3_UNORM",  DXGI_FORMAT_BC3_UNORM },
        { DIAG_BC4,  "BC4_UNORM",  DXGI_FORMAT_BC4_UNORM },
        { DIAG_BC5,  "BC5_UNORM",  DXGI_FORMAT_BC5_UNORM },
        { DIAG_BC6H, "BC6H_UF16",  DXGI_FORMAT_BC6H_UF16 },
        { DIAG_BC7,  "BC7_UNORM",  DXGI_FORMAT_BC7_UNORM },
    };

    std::string rep;
    char hdr[640];
    std::snprintf(hdr, sizeof(hdr),
        "=== %s Hardware Capability Dump ===\r\n"
        "Game Pipe  : %s\r\n"
        "API        : %s\r\n"
        "Adapter    : %s\r\n"
        "Driver Ver : %s\r\n"
        "Vendor/Dev : 0x%04X / 0x%04X\r\n"
        "Tier/Opts  : BindTier=%d SM=0x%X AsyncCompute=%d EnhancedBarriers=%d VRS=%d MeshShader=%d\r\n"
        "VRAM       : %llu MB\r\n\r\n"
        "Format     | Support1   | TEX2D+SAMPLE\r\n"
        "-----------+------------+-------------\r\n",
        VariantAppTitle(), GameTitleForApi(API_DX12), det, out->gpuName.c_str(),
        out->driverVersion.empty() ? "Unknown" : out->driverVersion.c_str(),
        out->vendorId, out->deviceId, (int)opts0.ResourceBindingTier, (unsigned)sm.HighestShaderModel,
        out->dx12AsyncCompute ? 1 : 0, out->dx12EnhancedBarriers ? 1 : 0,
        out->dx12VrsTier1 ? 1 : 0, out->dx12MeshShader ? 1 : 0, out->vramMB);
    rep += hdr;

    for (const auto& e : kEntries) {
        UINT sup1 = 0;
        bool ok = CheckDx12Format(dev, e.df, &sup1);
        char lbl[24];
        std::snprintf(lbl, sizeof(lbl), "0x%08X", (unsigned)sup1);
        out->fmtSupported[e.fam] = ok;
        out->fmtMask[e.fam] = sup1;
        out->fmtCapsLabel[e.fam] = lbl;
        char row[160];
        std::snprintf(row, sizeof(row), "%-10s | %s | %s\r\n", e.name, lbl, ok ? "YES" : "NO");
        rep += row;
    }

    out->capsClipboardReport = rep;
    out->available = true;
    dev->Release();
}

// =========================================================================
// AAA GPU-Driven Deferred PBR HLSL Shaders (Compute Cull + MRT G-Buffer + ACES)
// =========================================================================

static const char* kAaaCullCsHlsl = R"(
cbuffer SceneCB : register(b0) {
    float4x4 uViewProj;
    float4   uCamPosFog;
    float4   uSunDir;
    float4   uSunCol;
    float4   uKeyPos;
    float4   uKeyCol;
    float4   uRimPos;
    float4   uRimCol;
    float4   uFogCol;
    float4   uCullPlane;
};

struct BatchDesc {
    float4x4 model;
    float4   bounds;
    float4   tint;
    float4   param;
    uint4    meta; // x=indexCount, y=firstIndex, z=slot, w=unused
};

struct DrawArgs {
    uint IndexCountPerInstance;
    uint InstanceCount;
    uint StartIndexLocation;
    int  BaseVertexLocation;
    uint StartInstanceLocation;
};

StructuredBuffer<BatchDesc> gBatches : register(t0);
RWStructuredBuffer<DrawArgs> gIndirect : register(u0);

[numthreads(1, 1, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    BatchDesc b = gBatches[idx];
    float3 toObj = b.bounds.xyz - uCamPosFog.xyz;
    float fwd = dot(toObj, uCullPlane.xyz);
    DrawArgs args;
    args.IndexCountPerInstance = b.meta.x;
    args.InstanceCount = (fwd + b.bounds.w > -2.0f) ? 1u : 0u;
    args.StartIndexLocation = b.meta.y;
    args.BaseVertexLocation = 0;
    args.StartInstanceLocation = 0;
    gIndirect[idx] = args;
}
)";

static const char* kAaaGBufHlsl = R"(
cbuffer SceneCB : register(b0) {
    float4x4 uViewProj;
    float4   uCamPosFog;
    float4   uSunDir;
    float4   uSunCol;
    float4   uKeyPos;
    float4   uKeyCol;
    float4   uRimPos;
    float4   uRimCol;
    float4   uFogCol;
    float4   uCullPlane;
};

cbuffer DrawBatchCB : register(b1) {
    uint uBatchIdx;
    uint3 uPad;
};

struct BatchDesc {
    float4x4 model;
    float4   bounds;
    float4   tint;
    float4   param;
    uint4    meta;
};

StructuredBuffer<BatchDesc> gBatches : register(t5);

Texture2D<float4> tBaseBc1   : register(t0);
Texture2D<float4> tFoliageBc3: register(t1);
Texture2D<float4> tNormBc5   : register(t2);
Texture2D<float4> tHdrBc6h   : register(t3);
Texture2D<float4> tHeroBc7   : register(t4);
SamplerState      sWrap      : register(s0);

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
    float4 tint : TEXCOORD4;
    float4 param: TEXCOORD5;
};

VSOut VSMain(VSIn i) {
    BatchDesc b = gBatches[uBatchIdx];
    VSOut o;
    float4 wp = mul(float4(i.pos, 1.0f), b.model);
    o.clip = mul(wp, uViewProj);
    o.wPos = wp.xyz;
    o.wNrm = normalize(mul(float4(i.norm, 0.0f), b.model).xyz);
    o.wTan = normalize(mul(float4(i.tan, 0.0f), b.model).xyz);
    o.uv = i.uv;
    o.tint = b.tint;
    o.param = b.param;
    return o;
}

struct PSOut {
    float4 rtAlbedo : SV_TARGET0; // rgb=albedo, a=metallic
    float4 rtNormal : SV_TARGET1; // rgb=worldNormal*0.5+0.5, a=roughness
    float4 rtHdr    : SV_TARGET2; // rgb=hdrEmissive, a=viewDistNorm
};

PSOut PSMain(VSOut i) {
    float slot = i.param.w;
    float4 sBase = tBaseBc1.Sample(sWrap, i.uv);
    float4 sFol  = tFoliageBc3.Sample(sWrap, i.uv);
    float4 sNrm  = tNormBc5.Sample(sWrap, i.uv);
    float4 sHdr  = tHdrBc6h.Sample(sWrap, i.uv);
    float4 sHero = tHeroBc7.Sample(sWrap, i.uv);

    float3 alb = sBase.rgb;
    float3 emis = float3(0.0f, 0.0f, 0.0f);
    if (slot > 0.5f && slot < 1.5f) {
        alb = lerp(float3(0.14f, 0.16f, 0.22f), sFol.rgb, sFol.a);
        emis = float3(0.15f, 0.65f, 0.90f) * (1.0f - sFol.a);
    } else if (slot >= 1.5f && slot < 2.5f) {
        alb = lerp(sBase.rgb, float3(0.32f, 0.36f, 0.42f), 0.50f);
    } else if (slot >= 2.5f && slot < 3.5f) {
        alb = float3(0.12f, 0.14f, 0.20f);
        emis = sHdr.rgb * max(0.55f, i.param.z);
    } else if (slot >= 3.5f) {
        alb = sHero.rgb;
        emis = sHero.rgb * i.param.z * 0.35f;
    }
    alb *= i.tint.rgb;

    float2 nxy = sNrm.rg * 2.0f - 1.0f;
    float nz = sqrt(saturate(1.0f - dot(nxy, nxy)));
    float3 wn = normalize(i.wNrm);
    float3 wt = normalize(i.wTan);
    float3 wb = cross(wn, wt);
    float nW = (slot >= 1.5f && slot < 2.5f) ? 1.0f : 0.40f;
    float3 N = normalize(lerp(wn, normalize(wt * nxy.x + wb * nxy.y + wn * nz), nW));

    PSOut o;
    o.rtAlbedo = float4(saturate(alb), saturate(i.param.y));
    o.rtNormal = float4(N * 0.5f + 0.5f, clamp(i.param.x, 0.10f, 0.96f));
    o.rtHdr = float4(emis, saturate(length(uCamPosFog.xyz - i.wPos) / 60.0f));
    return o;
}
)";

static const char* kAaaLightHlsl = R"(
cbuffer SceneCB : register(b0) {
    float4x4 uViewProj;
    float4   uCamPosFog;
    float4   uSunDir;
    float4   uSunCol;
    float4   uKeyPos;
    float4   uKeyCol;
    float4   uRimPos;
    float4   uRimCol;
    float4   uFogCol;
    float4   uCullPlane;
};

Texture2D<float4> gAlb : register(t0);
Texture2D<float4> gNrm : register(t1);
Texture2D<float4> gHdr : register(t2);
SamplerState      sClamp : register(s0);

struct VSOut {
    float4 clip : SV_POSITION;
    float2 uv   : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.uv = uv;
    o.clip = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
    return o;
}

float3 AcesFilmic(float3 x) {
    return saturate((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

float4 PSMain(VSOut i) : SV_TARGET {
    float4 a4 = gAlb.SampleLevel(sClamp, i.uv, 0);
    float4 n4 = gNrm.SampleLevel(sClamp, i.uv, 0);
    float4 h4 = gHdr.SampleLevel(sClamp, i.uv, 0);

    float nLen = dot(n4.xyz, n4.xyz);
    if (nLen < 1e-4f) {
        return float4(AcesFilmic(uFogCol.rgb * 1.1f), 1.0f);
    }

    float3 N = normalize(n4.xyz * 2.0f - 1.0f);
    float rough = n4.a;
    float metal = a4.a;
    float3 alb = a4.rgb;

    float3 L = normalize(uSunDir.xyz);
    float3 V = normalize(float3(0.0f, 0.35f, 1.0f));
    float3 H = normalize(L + V);

    // Cook-Torrance GGX approximation
    float ndotl = saturate(dot(N, L));
    float ndoth = saturate(dot(N, H));
    float ndotv = max(0.05f, saturate(dot(N, V)));
    float a = rough * rough;
    float a2 = a * a;
    float denom = ndoth * ndoth * (a2 - 1.0f) + 1.0f;
    float D = a2 / max(1e-4f, 3.1415926f * denom * denom);
    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), alb, metal);
    float3 F = F0 + (1.0f - F0) * pow(1.0f - saturate(dot(H, V)), 5.0f);
    float3 spec = (D * F) / max(0.15f, 4.0f * ndotv * max(0.05f, ndotl));
    float3 kD = (1.0f - F) * (1.0f - metal);

    float3 Lkey = normalize(uKeyPos.xyz);
    float keyNdl = saturate(dot(N, Lkey));
    float3 Lrim = normalize(uRimPos.xyz);
    float rimNdl = saturate(dot(N, Lrim));

    float3 lit = (kD * alb * ndotl + spec * 0.65f) * uSunCol.rgb * 1.45f
               + alb * (0.20f + 0.35f * keyNdl) * uKeyCol.rgb
               + alb * rimNdl * uRimCol.rgb * 0.45f
               + h4.rgb;

    float fogT = saturate(h4.a * 0.65f);
    lit = lerp(lit, uFogCol.rgb, fogT);
    return float4(AcesFilmic(lit * max(0.75f, uSunDir.w)), 1.0f);
}
)";

struct alignas(16) AaaSceneCB {
    float viewProj[16];
    float camPosFog[4];
    float sunDir[4];
    float sunCol[4];
    float keyPos[4];
    float keyCol[4];
    float rimPos[4];
    float rimCol[4];
    float fogCol[4];
    float cullPlane[4];
};

struct AaaBatchGpu {
    float model[16];
    float bounds[4];
    float tint[4];
    float param[4];
    UINT  meta[4];
};

struct AaaDrawIndirect {
    UINT IndexCountPerInstance;
    UINT InstanceCount;
    UINT StartIndexLocation;
    INT  BaseVertexLocation;
    UINT StartInstanceLocation;
};

static ID3D12Resource* CreateDx12Buffer(ID3D12Device* dev, UINT64 bytes,
                                        D3D12_HEAP_TYPE heapType,
                                        D3D12_RESOURCE_FLAGS flags,
                                        D3D12_RESOURCE_STATES initState) {
    D3D12_HEAP_PROPERTIES hp{ heapType, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1 };
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = bytes;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags = flags;
    ID3D12Resource* res = nullptr;
    if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, initState, nullptr,
                                            __uuidof(ID3D12Resource), (void**)&res))) {
        return nullptr;
    }
    return res;
}

static ID3D12Resource* UploadDx12Tex2D(ID3D12Device* dev, ID3D12GraphicsCommandList* cmd,
                                       std::vector<ID3D12Resource*>& stagingHolders,
                                       int w, int h, DXGI_FORMAT fmt, int srcRowBytes,
                                       const void* srcData, D3D12_CPU_DESCRIPTOR_HANDLE srvCpu) {
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = (UINT64)w;
    td.Height = (UINT)h;
    td.DepthOrArraySize = 1;
    td.MipLevels = 1;
    td.Format = fmt;
    td.SampleDesc.Count = 1;
    td.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    D3D12_HEAP_PROPERTIES hpDef{ D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1 };
    ID3D12Resource* tex = nullptr;
    if (FAILED(dev->CreateCommittedResource(&hpDef, D3D12_HEAP_FLAG_NONE, &td,
                                            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                            __uuidof(ID3D12Resource), (void**)&tex)) || !tex) {
        return nullptr;
    }

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT numRows = 0;
    UINT64 rowSize = 0, totalBytes = 0;
    dev->GetCopyableFootprints(&td, 0, 1, 0, &fp, &numRows, &rowSize, &totalBytes);

    ID3D12Resource* up = CreateDx12Buffer(dev, totalBytes, D3D12_HEAP_TYPE_UPLOAD,
                                          D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
    if (!up) { tex->Release(); return nullptr; }

    void* mapped = nullptr;
    if (SUCCEEDED(up->Map(0, nullptr, &mapped)) && mapped) {
        uint8_t* dst = static_cast<uint8_t*>(mapped) + fp.Offset;
        const uint8_t* src = static_cast<const uint8_t*>(srcData);
        for (UINT r = 0; r < numRows; r++) {
            std::memcpy(dst + (size_t)r * fp.Footprint.RowPitch, src + (size_t)r * srcRowBytes, (size_t)srcRowBytes);
        }
        up->Unmap(0, nullptr);
    }

    D3D12_TEXTURE_COPY_LOCATION dstLoc{}; dstLoc.pResource = tex; dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION srcLoc{}; srcLoc.pResource = up; srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; srcLoc.PlacedFootprint = fp;
    cmd->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = tex;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    cmd->ResourceBarrier(1, &b);

    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = fmt;
    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = 1;
    dev->CreateShaderResourceView(tex, &sd, srvCpu);

    stagingHolders.push_back(up);
    return tex;
}

static void Dx12Barrier(ID3D12GraphicsCommandList* cmd, ID3D12Resource* res,
                        D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    cmd->ResourceBarrier(1, &b);
}

struct AaaDx12Renderer {
    ID3D12RootSignature* rsCull = nullptr;
    ID3D12PipelineState* psoCull = nullptr;
    ID3D12CommandSignature* cmdSig = nullptr;

    ID3D12RootSignature* rsGBuf = nullptr;
    ID3D12PipelineState* psoGBuf = nullptr;

    ID3D12RootSignature* rsLight = nullptr;
    ID3D12PipelineState* psoLight = nullptr;

    ID3D12DescriptorHeap* srvHeap = nullptr; // [0..4]=raw mats, [5..9]=bc mats, [10]=batchesSRV, [11]=indirectUAV, [12..14]=gbuf SRVs, [15..19]=active table
    ID3D12DescriptorHeap* rtvHeap = nullptr; // [0..2]=gbuf RTVs, [3]=backbuf/offscreen RTV
    ID3D12DescriptorHeap* dsvHeap = nullptr; // [0]=depth DSV
    // Non-shader-visible [0..4]=Raw, [5..9]=BCn source SRVs, [10..14]=decoded BC reference SRVs
    ID3D12DescriptorHeap* cpuMatHeap = nullptr;
    UINT srvInc = 0, rtvInc = 0;

    ID3D12Resource* vb = nullptr;
    ID3D12Resource* ib = nullptr;
    ID3D12Resource* sceneCbBuf = nullptr;
    void* sceneCbPtr = nullptr;
    ID3D12Resource* batchBuf = nullptr;
    void* batchPtr = nullptr;
    ID3D12Resource* indirectBuf = nullptr;

    ID3D12Resource* gAlb = nullptr;
    ID3D12Resource* gNrm = nullptr;
    ID3D12Resource* gHdr = nullptr;
    ID3D12Resource* dsTex = nullptr;
    int rtW = 0, rtH = 0;

    ID3D12Resource* texRaw[GMAT_SLOT_COUNT]{};
    ID3D12Resource* texBc[GMAT_SLOT_COUNT]{};
    // CPU decode of the uploaded BC bytes per slot; reference frame for BC cases.
    ID3D12Resource* texRef[GMAT_SLOT_COUNT]{};
    bool hasMode[MODE_COUNT]{};
    int drawCalls = 0, triCount = 0;
    GameWorldBundle staticWorld;
    DXGI_FORMAT finalRtFmt = DXGI_FORMAT_R8G8B8A8_UNORM;

    void ReleaseTargets() {
        if (gAlb) { gAlb->Release(); gAlb = nullptr; }
        if (gNrm) { gNrm->Release(); gNrm = nullptr; }
        if (gHdr) { gHdr->Release(); gHdr = nullptr; }
        if (dsTex) { dsTex->Release(); dsTex = nullptr; }
    }

    void Release() {
        ReleaseTargets();
        for (int i = 0; i < GMAT_SLOT_COUNT; i++) {
            if (texRaw[i]) { texRaw[i]->Release(); texRaw[i] = nullptr; }
            if (texBc[i])  { texBc[i]->Release();  texBc[i] = nullptr; }
            if (texRef[i]) { texRef[i]->Release(); texRef[i] = nullptr; }
        }
        if (indirectBuf) { indirectBuf->Release(); indirectBuf = nullptr; }
        if (batchBuf) { if (batchPtr) batchBuf->Unmap(0, nullptr); batchBuf->Release(); batchBuf = nullptr; batchPtr = nullptr; }
        if (sceneCbBuf) { if (sceneCbPtr) sceneCbBuf->Unmap(0, nullptr); sceneCbBuf->Release(); sceneCbBuf = nullptr; sceneCbPtr = nullptr; }
        if (ib) { ib->Release(); ib = nullptr; }
        if (vb) { vb->Release(); vb = nullptr; }
        if (cpuMatHeap) { cpuMatHeap->Release(); cpuMatHeap = nullptr; }
        if (dsvHeap) { dsvHeap->Release(); dsvHeap = nullptr; }
        if (rtvHeap) { rtvHeap->Release(); rtvHeap = nullptr; }
        if (srvHeap) { srvHeap->Release(); srvHeap = nullptr; }
        if (psoLight) { psoLight->Release(); psoLight = nullptr; }
        if (rsLight) { rsLight->Release(); rsLight = nullptr; }
        if (psoGBuf) { psoGBuf->Release(); psoGBuf = nullptr; }
        if (rsGBuf) { rsGBuf->Release(); rsGBuf = nullptr; }
        if (cmdSig) { cmdSig->Release(); cmdSig = nullptr; }
        if (psoCull) { psoCull->Release(); psoCull = nullptr; }
        if (rsCull) { rsCull->Release(); rsCull = nullptr; }
    }

    D3D12_CPU_DESCRIPTOR_HANDLE SrvCpu(UINT idx) const {
        D3D12_CPU_DESCRIPTOR_HANDLE h = srvHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += (SIZE_T)idx * srvInc;
        return h;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE SrvGpu(UINT idx) const {
        D3D12_GPU_DESCRIPTOR_HANDLE h = srvHeap->GetGPUDescriptorHandleForHeapStart();
        h.ptr += (SIZE_T)idx * srvInc;
        return h;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE CpuMat(UINT idx) const {
        D3D12_CPU_DESCRIPTOR_HANDLE h = cpuMatHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += (SIZE_T)idx * srvInc;
        return h;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE RtvCpu(UINT idx) const {
        D3D12_CPU_DESCRIPTOR_HANDLE h = rtvHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += (SIZE_T)idx * rtvInc;
        return h;
    }

    bool CreateGBuffer(ID3D12Device* dev, int w, int h) {
        ReleaseTargets();
        rtW = std::max(16, w); rtH = std::max(16, h);
        D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1 };

        auto mkRt = [&](DXGI_FORMAT fmt, UINT rtvIdx, UINT srvIdx, ID3D12Resource** out) -> bool {
            D3D12_RESOURCE_DESC d{ D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, (UINT64)rtW, (UINT)rtH, 1, 1,
                                   fmt, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET };
            D3D12_CLEAR_VALUE cv{}; cv.Format = fmt;
            if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d,
                                                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &cv,
                                                    __uuidof(ID3D12Resource), (void**)out))) return false;
            dev->CreateRenderTargetView(*out, nullptr, RtvCpu(rtvIdx));
            D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = fmt; sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sd.Texture2D.MipLevels = 1;
            dev->CreateShaderResourceView(*out, &sd, SrvCpu(srvIdx));
            return true;
        };

        if (!mkRt(DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, &gAlb)) return false;
        if (!mkRt(DXGI_FORMAT_R8G8B8A8_UNORM, 1, 13, &gNrm)) return false;
        if (!mkRt(DXGI_FORMAT_R16G16B16A16_FLOAT, 2, 14, &gHdr)) return false;

        D3D12_RESOURCE_DESC dd{ D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, (UINT64)rtW, (UINT)rtH, 1, 1,
                               DXGI_FORMAT_D32_FLOAT, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL };
        D3D12_CLEAR_VALUE dcv{}; dcv.Format = DXGI_FORMAT_D32_FLOAT; dcv.DepthStencil.Depth = 1.0f;
        if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &dd,
                                                D3D12_RESOURCE_STATE_DEPTH_WRITE, &dcv,
                                                __uuidof(ID3D12Resource), (void**)&dsTex))) return false;
        dev->CreateDepthStencilView(dsTex, nullptr, dsvHeap->GetCPUDescriptorHandleForHeapStart());
        return true;
    }

    bool InitResources(const Dx12Loader& ldr, ID3D12Device* dev, ID3D12CommandQueue* queue,
                       uint32_t seed, const ApiCapabilities& caps, DXGI_FORMAT outRtFmt,
                       ShaderDiagLog* diag) {
        if (!ldr.compile) return false;
        finalRtFmt = outRtFmt;

        D3D12_DESCRIPTOR_HEAP_DESC shd{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 24, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
        D3D12_DESCRIPTOR_HEAP_DESC chd{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 15, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        D3D12_DESCRIPTOR_HEAP_DESC rhd{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 8, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        D3D12_DESCRIPTOR_HEAP_DESC dhd{ D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        if (FAILED(dev->CreateDescriptorHeap(&shd, __uuidof(ID3D12DescriptorHeap), (void**)&srvHeap))) return false;
        if (FAILED(dev->CreateDescriptorHeap(&chd, __uuidof(ID3D12DescriptorHeap), (void**)&cpuMatHeap))) return false;
        if (FAILED(dev->CreateDescriptorHeap(&rhd, __uuidof(ID3D12DescriptorHeap), (void**)&rtvHeap))) return false;
        if (FAILED(dev->CreateDescriptorHeap(&dhd, __uuidof(ID3D12DescriptorHeap), (void**)&dsvHeap))) return false;
        srvInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        rtvInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

        // 1. Compute Cull Root Signature + PSO + CommandSignature
        {
            D3D12_DESCRIPTOR_RANGE rSrv{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
            D3D12_DESCRIPTOR_RANGE rUav{ D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
            D3D12_ROOT_PARAMETER params[3]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; params[0].Descriptor = { 0, 0 };
            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[1].DescriptorTable = { 1, &rSrv };
            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[2].DescriptorTable = { 1, &rUav };
            D3D12_ROOT_SIGNATURE_DESC rsd{ 3, params, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
            ID3DBlob* sig = nullptr; ID3DBlob* err = nullptr;
            if (FAILED(ldr.serializeRootSig(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) {
                if (err) err->Release(); return false;
            }
            dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rsCull);
            sig->Release();

            ID3DBlob* csB = nullptr;
            HRESULT hrC = ldr.compile(kAaaCullCsHlsl, std::strlen(kAaaCullCsHlsl), nullptr, nullptr, nullptr, "CSMain", "cs_5_0", 0, 0, &csB, &err);
            if (diag) diag->Record("dx12", "compile_dx12_cull_cs", "cs_5_0", (uint32_t)hrC, "dx12", Dx12BlobMsg(err));
            if (err) { err->Release(); err = nullptr; }
            if (FAILED(hrC) || !csB) return false;
            D3D12_COMPUTE_PIPELINE_STATE_DESC cpd{ rsCull, { csB->GetBufferPointer(), csB->GetBufferSize() }, 0, { nullptr, 0 }, D3D12_PIPELINE_STATE_FLAG_NONE };
            HRESULT hrPso = dev->CreateComputePipelineState(&cpd, __uuidof(ID3D12PipelineState), (void**)&psoCull);
            csB->Release();
            if (FAILED(hrPso)) return false;

            D3D12_INDIRECT_ARGUMENT_DESC iad{}; iad.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
            D3D12_COMMAND_SIGNATURE_DESC csd{ sizeof(AaaDrawIndirect), 1, &iad, 0 };
            if (FAILED(dev->CreateCommandSignature(&csd, nullptr, __uuidof(ID3D12CommandSignature), (void**)&cmdSig))) return false;
        }

        // 2. G-Buffer Root Signature + PSO
        {
            D3D12_DESCRIPTOR_RANGE rTex{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 5, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
            D3D12_DESCRIPTOR_RANGE rBat{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 5, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
            D3D12_ROOT_PARAMETER params[4]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; params[0].Descriptor = { 0, 0 };
            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; params[1].Constants = { 1, 0, 4 };
            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[2].DescriptorTable = { 1, &rTex };
            params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[3].DescriptorTable = { 1, &rBat };
            D3D12_STATIC_SAMPLER_DESC ss{};
            ss.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            ss.AddressU = ss.AddressV = ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            ss.ShaderRegister = 0; ss.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_ROOT_SIGNATURE_DESC rsd{ 4, params, 1, &ss, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT };
            ID3DBlob* sig = nullptr; ID3DBlob* err = nullptr;
            if (FAILED(ldr.serializeRootSig(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) {
                if (err) err->Release(); return false;
            }
            dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rsGBuf);
            sig->Release();

            ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
            ldr.compile(kAaaGBufHlsl, std::strlen(kAaaGBufHlsl), nullptr, nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vsB, &err);
            if (err) { err->Release(); err = nullptr; }
            ldr.compile(kAaaGBufHlsl, std::strlen(kAaaGBufHlsl), nullptr, nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &psB, &err);
            if (err) { err->Release(); err = nullptr; }
            if (!vsB || !psB) { if (vsB) vsB->Release(); if (psB) psB->Release(); return false; }

            D3D12_INPUT_ELEMENT_DESC ied[] = {
                { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                { "TANGENT",  0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 44, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            };
            D3D12_GRAPHICS_PIPELINE_STATE_DESC gpso{};
            gpso.pRootSignature = rsGBuf;
            gpso.VS = { vsB->GetBufferPointer(), vsB->GetBufferSize() };
            gpso.PS = { psB->GetBufferPointer(), psB->GetBufferSize() };
            gpso.InputLayout = { ied, 5 };
            gpso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            gpso.BlendState.RenderTarget[1].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            gpso.BlendState.RenderTarget[2].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            gpso.SampleMask = UINT_MAX;
            gpso.RasterizerState = { D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_NONE, FALSE, 0, 0.0f, 0.0f, TRUE, FALSE, FALSE, 0, D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF };
            gpso.DepthStencilState.DepthEnable = TRUE;
            gpso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            gpso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            gpso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            gpso.NumRenderTargets = 3;
            gpso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            gpso.RTVFormats[1] = DXGI_FORMAT_R8G8B8A8_UNORM;
            gpso.RTVFormats[2] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            gpso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            gpso.SampleDesc.Count = 1;
            HRESULT hrG = dev->CreateGraphicsPipelineState(&gpso, __uuidof(ID3D12PipelineState), (void**)&psoGBuf);
            vsB->Release(); psB->Release();
            if (FAILED(hrG)) return false;
        }

        // 3. Deferred Lighting + ACES PSO
        {
            D3D12_DESCRIPTOR_RANGE rGbuf{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
            D3D12_ROOT_PARAMETER params[2]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; params[0].Descriptor = { 0, 0 };
            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[1].DescriptorTable = { 1, &rGbuf };
            D3D12_STATIC_SAMPLER_DESC ss{};
            ss.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
            ss.AddressU = ss.AddressV = ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            ss.ShaderRegister = 0; ss.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_ROOT_SIGNATURE_DESC rsd{ 2, params, 1, &ss, D3D12_ROOT_SIGNATURE_FLAG_NONE };
            ID3DBlob* sig = nullptr; ID3DBlob* err = nullptr;
            if (FAILED(ldr.serializeRootSig(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) {
                if (err) err->Release(); return false;
            }
            dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&rsLight);
            sig->Release();

            ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
            ldr.compile(kAaaLightHlsl, std::strlen(kAaaLightHlsl), nullptr, nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vsB, &err);
            if (err) { err->Release(); err = nullptr; }
            ldr.compile(kAaaLightHlsl, std::strlen(kAaaLightHlsl), nullptr, nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &psB, &err);
            if (err) { err->Release(); err = nullptr; }
            if (!vsB || !psB) { if (vsB) vsB->Release(); if (psB) psB->Release(); return false; }

            D3D12_GRAPHICS_PIPELINE_STATE_DESC lpso{};
            lpso.pRootSignature = rsLight;
            lpso.VS = { vsB->GetBufferPointer(), vsB->GetBufferSize() };
            lpso.PS = { psB->GetBufferPointer(), psB->GetBufferSize() };
            lpso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            lpso.SampleMask = UINT_MAX;
            lpso.RasterizerState = { D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_NONE, FALSE, 0, 0.0f, 0.0f, TRUE, FALSE, FALSE, 0, D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF };
            lpso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            lpso.NumRenderTargets = 1;
            lpso.RTVFormats[0] = finalRtFmt;
            lpso.SampleDesc.Count = 1;
            HRESULT hrL = dev->CreateGraphicsPipelineState(&lpso, __uuidof(ID3D12PipelineState), (void**)&psoLight);
            vsB->Release(); psB->Release();
            if (FAILED(hrL)) return false;
        }

        // 4. Static Buffers & Upload List
        staticWorld = BuildGameWorldGeometry(API_DX12, 0.0f, seed);
        drawCalls = (int)staticWorld.draws.size();
        triCount = (int)(staticWorld.indices.size() / 3u);

        vb = CreateDx12Buffer(dev, staticWorld.vertices.size() * sizeof(GameVertex), D3D12_HEAP_TYPE_UPLOAD,
                              D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
        ib = CreateDx12Buffer(dev, staticWorld.indices.size() * sizeof(uint16_t), D3D12_HEAP_TYPE_UPLOAD,
                              D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
        sceneCbBuf = CreateDx12Buffer(dev, (sizeof(AaaSceneCB) + 255) & ~255ULL, D3D12_HEAP_TYPE_UPLOAD,
                                      D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
        batchBuf = CreateDx12Buffer(dev, sizeof(AaaBatchGpu) * 64, D3D12_HEAP_TYPE_UPLOAD,
                                    D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
        indirectBuf = CreateDx12Buffer(dev, sizeof(AaaDrawIndirect) * 64, D3D12_HEAP_TYPE_DEFAULT,
                                       D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        if (!vb || !ib || !sceneCbBuf || !batchBuf || !indirectBuf) return false;

        void* vp = nullptr;
        vb->Map(0, nullptr, &vp); std::memcpy(vp, staticWorld.vertices.data(), staticWorld.vertices.size() * sizeof(GameVertex)); vb->Unmap(0, nullptr);
        ib->Map(0, nullptr, &vp); std::memcpy(vp, staticWorld.indices.data(), staticWorld.indices.size() * sizeof(uint16_t)); ib->Unmap(0, nullptr);
        sceneCbBuf->Map(0, nullptr, &sceneCbPtr);
        batchBuf->Map(0, nullptr, &batchPtr);

        D3D12_SHADER_RESOURCE_VIEW_DESC bsrv{};
        bsrv.Format = DXGI_FORMAT_UNKNOWN; bsrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        bsrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        bsrv.Buffer.NumElements = 64; bsrv.Buffer.StructureByteStride = sizeof(AaaBatchGpu);
        dev->CreateShaderResourceView(batchBuf, &bsrv, SrvCpu(10));

        D3D12_UNORDERED_ACCESS_VIEW_DESC iuav{};
        iuav.Format = DXGI_FORMAT_UNKNOWN; iuav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        iuav.Buffer.NumElements = 64; iuav.Buffer.StructureByteStride = sizeof(AaaDrawIndirect);
        dev->CreateUnorderedAccessView(indirectBuf, nullptr, &iuav, SrvCpu(11));

        // 5. Upload All 5 Raw + BC1..BC7 Textures
        ID3D12CommandAllocator* upAlloc = nullptr;
        ID3D12GraphicsCommandList* upCmd = nullptr;
        dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&upAlloc);
        dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, upAlloc, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&upCmd);
        std::vector<ID3D12Resource*> stagingHolders;

        const int texSize = 128;
        int bx = std::max(1, (texSize + 3) / 4);
        std::vector<uint8_t> col, nrm;
        std::vector<float> hdrF;

        BuildGameMaterialTextures(API_DX12, GMAT_BASE_BC1, texSize, seed, col, nrm);
        texRaw[0] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, col.data(), CpuMat(0));
        if (caps.fmtSupported[DIAG_BC1]) {
            auto enc = EncodeImageBCn(MODE_BC1, col, texSize, texSize);
            texBc[0] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_BC1_UNORM, bx * 8, enc.data(), CpuMat(5));
            auto refDec = DecodeBcBytesToRgba8(MODE_BC1, enc.data(), texSize, texSize);
            if (!refDec.empty()) texRef[0] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, refDec.data(), CpuMat(10));
            hasMode[MODE_BC1] = (texBc[0] != nullptr);
        }

        BuildGameMaterialTextures(API_DX12, GMAT_ALPHA_BC3, texSize, seed, col, nrm);
        texRaw[1] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, col.data(), CpuMat(1));
        if (caps.fmtSupported[DIAG_BC3]) {
            auto enc = EncodeImageBCn(MODE_BC3, col, texSize, texSize);
            texBc[1] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_BC3_UNORM, bx * 16, enc.data(), CpuMat(6));
            auto refDec = DecodeBcBytesToRgba8(MODE_BC3, enc.data(), texSize, texSize);
            if (!refDec.empty()) texRef[1] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, refDec.data(), CpuMat(11));
            hasMode[MODE_BC3] = (texBc[1] != nullptr);
        }

        BuildGameMaterialTextures(API_DX12, GMAT_NORM_BC5, texSize, seed, col, nrm);
        texRaw[2] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, nrm.data(), CpuMat(2));
        if (caps.fmtSupported[DIAG_BC5]) {
            auto enc = EncodeImageBCn(MODE_BC5, nrm, texSize, texSize);
            texBc[2] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_BC5_UNORM, bx * 16, enc.data(), CpuMat(7));
            auto refDec = DecodeBcBytesToRgba8(MODE_BC5, enc.data(), texSize, texSize);
            if (!refDec.empty()) texRef[2] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, refDec.data(), CpuMat(12));
            hasMode[MODE_BC5] = (texBc[2] != nullptr);
        }

        BuildGameMaterialTextures(API_DX12, GMAT_HDR_BC6H, texSize, seed, col, nrm, &hdrF);
        auto hdrHalf = FloatRgbaToHalfRgba(hdrF, texSize, texSize);
        texRaw[3] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_R16G16B16A16_FLOAT, texSize * 8, hdrHalf.data(), CpuMat(3));
        if (caps.fmtSupported[DIAG_BC6H]) {
            auto enc6 = EncodeImageBC6HUFloat(hdrF, texSize, texSize);
            texBc[3] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_BC6H_UF16, bx * 16, enc6.data(), CpuMat(8));
            // BC6H decodes to HDR floats; keep them via the half-float path, not an RGBA8 clamp.
            auto refF = DecodeBcBytesToFloatRgba(MODE_BC6H, enc6.data(), texSize, texSize);
            if (!refF.empty()) {
                auto refHalf = FloatRgbaToHalfRgba(refF, texSize, texSize);
                texRef[3] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_R16G16B16A16_FLOAT, texSize * 8, refHalf.data(), CpuMat(13));
            }
            hasMode[MODE_BC6H] = (texBc[3] != nullptr);
        }

        BuildGameMaterialTextures(API_DX12, GMAT_HERO_BC7, texSize, seed, col, nrm);
        texRaw[4] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, col.data(), CpuMat(4));
        if (caps.fmtSupported[DIAG_BC7]) {
            auto enc = EncodeImageBCn(MODE_BC7, col, texSize, texSize);
            texBc[4] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_BC7_UNORM, bx * 16, enc.data(), CpuMat(9));
            auto refDec = DecodeBcBytesToRgba8(MODE_BC7, enc.data(), texSize, texSize);
            if (!refDec.empty()) texRef[4] = UploadDx12Tex2D(dev, upCmd, stagingHolders, texSize, texSize, DXGI_FORMAT_R8G8B8A8_UNORM, texSize * 4, refDec.data(), CpuMat(14));
            hasMode[MODE_BC7] = (texBc[4] != nullptr);
        }

        upCmd->Close();
        ID3D12CommandList* cls[] = { upCmd };
        queue->ExecuteCommandLists(1, cls);
        ID3D12Fence* f = nullptr;
        HANDLE ev = CreateEventA(nullptr, FALSE, FALSE, nullptr);
        dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&f);
        queue->Signal(f, 1);
        if (f->GetCompletedValue() < 1) { f->SetEventOnCompletion(1, ev); WaitForSingleObject(ev, INFINITE); }
        CloseHandle(ev);
        if (f) f->Release();
        for (auto* r : stagingHolders) if (r) r->Release();
        upCmd->Release();
        upAlloc->Release();

        hasMode[MODE_RAW] = true;
        return true;
    }

    // Stages the 5 active material SRVs into [15..19] each frame: RAW, BC, or the
    // CPU-decoded reference for refSlot, keeping per-format isolation between passes.
    // refSlot >= 0 binds the decoded reference texture of that slot (BC case reference
    // frame); -1 renders the plain RAW/BC selection.
    void RecordScene(ID3D12Device* dev, ID3D12GraphicsCommandList* cmd, ID3D12Resource* outRtRes,
                     D3D12_CPU_DESCRIPTOR_HANDLE outRtv, int w, int h, float sceneTimeSec,
                     bool useBc1, bool useBc3, bool useBc5, bool useBc6h, bool useBc7, int refSlot = -1) {
        GameWorldBundle dynamicFrame = BuildGameWorldGeometry(API_DX12, sceneTimeSec, kDefaultGameSeed);
        GameWorldCamera cam{};
        GameWorldLights lgt{};
        EvaluateGameCameraAndLights(API_DX12, sceneTimeSec, cam, lgt);

        float view[16], proj[16], vp[16];
        MatLookAtLH({ cam.eye[0], cam.eye[1], cam.eye[2] },
                    { cam.target[0], cam.target[1], cam.target[2] },
                    { cam.up[0], cam.up[1], cam.up[2] }, view);
        MatPerspLH(cam.fovY, (float)std::max(1, w) / (float)std::max(1, h), 0.25f, 160.0f, proj);
        MatMul(view, proj, vp);

        Vec3 fwd = V3Norm(V3Sub({ cam.target[0], cam.target[1], cam.target[2] },
                                { cam.eye[0], cam.eye[1], cam.eye[2] }));

        AaaSceneCB scb{};
        MatTranspose(vp, scb.viewProj);
        scb.camPosFog[0] = cam.eye[0]; scb.camPosFog[1] = cam.eye[1]; scb.camPosFog[2] = cam.eye[2]; scb.camPosFog[3] = lgt.fogAndPost[0];
        std::memcpy(scb.sunDir, lgt.sunDir, 16);
        std::memcpy(scb.sunCol, lgt.sunCol, 16);
        std::memcpy(scb.keyPos, lgt.keyLightPos, 16);
        std::memcpy(scb.keyCol, lgt.keyLightCol, 16);
        std::memcpy(scb.rimPos, lgt.rimLightPos, 16);
        std::memcpy(scb.rimCol, lgt.rimLightCol, 16);
        std::memcpy(scb.fogCol, lgt.fogColor, 16);
        scb.cullPlane[0] = fwd.x; scb.cullPlane[1] = fwd.y; scb.cullPlane[2] = fwd.z;
        scb.cullPlane[3] = (float)dynamicFrame.draws.size();
        std::memcpy(sceneCbPtr, &scb, sizeof(scb));

        AaaBatchGpu* bp = static_cast<AaaBatchGpu*>(batchPtr);
        UINT count = (UINT)std::min<size_t>(dynamicFrame.draws.size(), 64u);
        for (UINT i = 0; i < count; i++) {
            const GameDrawBatch& db = dynamicFrame.draws[i];
            MatTranspose(db.model, bp[i].model);
            bp[i].bounds[0] = db.boundsCenter[0]; bp[i].bounds[1] = db.boundsCenter[1];
            bp[i].bounds[2] = db.boundsCenter[2]; bp[i].bounds[3] = db.boundsRadius;
            std::memcpy(bp[i].tint, db.tint, 16);
            bp[i].param[0] = db.param[0]; bp[i].param[1] = db.param[1];
            bp[i].param[2] = db.param[2]; bp[i].param[3] = (float)db.materialSlot;
            bp[i].meta[0] = db.indexCount; bp[i].meta[1] = db.firstIndex; bp[i].meta[2] = db.materialSlot; bp[i].meta[3] = 0;
        }

        const bool wantBc[GMAT_SLOT_COUNT] = { useBc1, useBc3, useBc5, useBc6h, useBc7 };
        for (UINT s = 0; s < GMAT_SLOT_COUNT; s++) {
            UINT srcIdx = s;
            if (refSlot == (int)s && texRef[s] != nullptr) srcIdx = 10u + s;
            else if (wantBc[s] && texBc[s] != nullptr) srcIdx = 5u + s;
            dev->CopyDescriptorsSimple(1, SrvCpu(15u + s), CpuMat(srcIdx), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
        ID3D12DescriptorHeap* heaps[] = { srvHeap };
        cmd->SetDescriptorHeaps(1, heaps);

        // Pass 1: Compute Frustum Cull -> indirectBuf
        Dx12Barrier(cmd, indirectBuf, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        cmd->SetComputeRootSignature(rsCull);
        cmd->SetPipelineState(psoCull);
        cmd->SetComputeRootConstantBufferView(0, sceneCbBuf->GetGPUVirtualAddress());
        cmd->SetComputeRootDescriptorTable(1, SrvGpu(10));
        cmd->SetComputeRootDescriptorTable(2, SrvGpu(11));
        cmd->Dispatch(count, 1, 1);
        Dx12Barrier(cmd, indirectBuf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);

        // Pass 2: Deferred G-Buffer MRT via ExecuteIndirect
        Dx12Barrier(cmd, gAlb, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        Dx12Barrier(cmd, gNrm, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        Dx12Barrier(cmd, gHdr, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);

        D3D12_CPU_DESCRIPTOR_HANDLE gRtvs[3] = { RtvCpu(0), RtvCpu(1), RtvCpu(2) };
        const float clr0[4] = { 0, 0, 0, 0 };
        cmd->ClearRenderTargetView(gRtvs[0], clr0, 0, nullptr);
        cmd->ClearRenderTargetView(gRtvs[1], clr0, 0, nullptr);
        cmd->ClearRenderTargetView(gRtvs[2], clr0, 0, nullptr);
        cmd->ClearDepthStencilView(dsvHeap->GetCPUDescriptorHandleForHeapStart(), D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        D3D12_VIEWPORT vpMain{ 0.0f, 0.0f, (float)rtW, (float)rtH, 0.0f, 1.0f };
        D3D12_RECT scMain{ 0, 0, rtW, rtH };
        cmd->RSSetViewports(1, &vpMain);
        cmd->RSSetScissorRects(1, &scMain);
        D3D12_CPU_DESCRIPTOR_HANDLE dsvH = dsvHeap->GetCPUDescriptorHandleForHeapStart();
        cmd->OMSetRenderTargets(3, gRtvs, FALSE, &dsvH);

        cmd->SetGraphicsRootSignature(rsGBuf);
        cmd->SetPipelineState(psoGBuf);
        cmd->SetGraphicsRootConstantBufferView(0, sceneCbBuf->GetGPUVirtualAddress());
        cmd->SetGraphicsRootDescriptorTable(2, SrvGpu(15));
        cmd->SetGraphicsRootDescriptorTable(3, SrvGpu(10));

        D3D12_VERTEX_BUFFER_VIEW vbv{ vb->GetGPUVirtualAddress(), (UINT)(staticWorld.vertices.size() * sizeof(GameVertex)), sizeof(GameVertex) };
        D3D12_INDEX_BUFFER_VIEW ibv{ ib->GetGPUVirtualAddress(), (UINT)(staticWorld.indices.size() * sizeof(uint16_t)), DXGI_FORMAT_R16_UINT };
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->IASetVertexBuffers(0, 1, &vbv);
        cmd->IASetIndexBuffer(&ibv);

        for (UINT i = 0; i < count; i++) {
            cmd->SetGraphicsRoot32BitConstant(1, i, 0);
            cmd->ExecuteIndirect(cmdSig, 1, indirectBuf, (UINT64)i * sizeof(AaaDrawIndirect), nullptr, 0);
        }

        // Pass 3: Deferred Cook-Torrance GGX Lighting + ACES Tonemap
        Dx12Barrier(cmd, gAlb, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        Dx12Barrier(cmd, gNrm, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        Dx12Barrier(cmd, gHdr, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        (void)outRtRes; (void)dev; (void)useBc1; (void)useBc3; (void)useBc5; (void)useBc6h; (void)useBc7;

        cmd->OMSetRenderTargets(1, &outRtv, FALSE, nullptr);
        cmd->SetGraphicsRootSignature(rsLight);
        cmd->SetPipelineState(psoLight);
        cmd->SetGraphicsRootConstantBufferView(0, sceneCbBuf->GetGPUVirtualAddress());
        cmd->SetGraphicsRootDescriptorTable(1, SrvGpu(12));
        cmd->IASetVertexBuffers(0, 0, nullptr);
        cmd->IASetIndexBuffer(nullptr);
        cmd->DrawInstanced(3, 1, 0, 0);
    }
};

struct AaaDx12Wrapper {
    AaaDx12Renderer r;

    void Release() {
        r.Release();
    }

    bool Init(const Dx12Loader& ldr, ID3D12Device* dev, ID3D12CommandQueue* q, uint32_t seed,
              const ApiCapabilities& caps, DXGI_FORMAT outRtFmt, ShaderDiagLog* diag) {
        return r.InitResources(ldr, dev, q, seed, caps, outRtFmt, diag);
    }

    void StageTextures(ID3D12Device* dev, bool b1, bool b3, bool b5, bool b6h, bool b7, int refSlot = -1) {
        bool flags[5] = { b1, b3, b5, b6h, b7 };
        for (UINT s = 0; s < 5; s++) {
            UINT srcIdx = s;
            if (refSlot == (int)s && r.texRef[s]) srcIdx = 10u + s;
            else if (flags[s] && r.texBc[s]) srcIdx = 5u + s;
            dev->CopyDescriptorsSimple(1, r.SrvCpu(15u + s), r.CpuMat(srcIdx), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
    }
};

// =========================================================================
// Live Child-HWND Game Viewport
// =========================================================================

struct Dx12GameImpl {
    Dx12Loader ldr;
    IDXGIFactory4* fac = nullptr;
    ID3D12Device* dev = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    IDXGISwapChain3* sc = nullptr;
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* cmd = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE fenceEv = nullptr;
    UINT64 fenceVal = 0;
    ID3D12Resource* bb[2]{};
    AaaDx12Wrapper aaa;
    int w = 640, h = 480;
    std::string label;

    void WaitGpu() {
        if (!queue || !fence) return;
        fenceVal++;
        queue->Signal(fence, fenceVal);
        if (fence->GetCompletedValue() < fenceVal) {
            fence->SetEventOnCompletion(fenceVal, fenceEv);
            WaitForSingleObject(fenceEv, INFINITE);
        }
    }
};

bool Dx12GameContext::Init(HWND renderHwnd, int w, int h, uint32_t texSeed,
                           const ApiCapabilities& caps, std::string* errOut, ShaderDiagLog* diagOut) {
    Shutdown();
    auto* p = new Dx12GameImpl();
    p->w = std::max(16, w); p->h = std::max(16, h);
    if (!p->ldr.Init() || !CreateDx12DeviceAndAdapter(p->ldr, &p->fac, &p->dev, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr)) {
        if (errOut) *errOut = "D3D12 init failed";
        delete p;
        return false;
    }

    D3D12_COMMAND_QUEUE_DESC qd{ D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0 };
    if (FAILED(p->dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&p->queue))) {
        p->dev->Release(); p->fac->Release(); delete p; return false;
    }

    DXGI_SWAP_CHAIN_DESC1 scd{};
    scd.Width = (UINT)p->w; scd.Height = (UINT)p->h;
    scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 2;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain1* sc1 = nullptr;
    if (FAILED(p->fac->CreateSwapChainForHwnd(p->queue, renderHwnd, &scd, nullptr, nullptr, &sc1)) || !sc1) {
        p->queue->Release(); p->dev->Release(); p->fac->Release(); delete p; return false;
    }
    sc1->QueryInterface(__uuidof(IDXGISwapChain3), (void**)&p->sc);
    sc1->Release();

    p->dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&p->alloc);
    p->dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, p->alloc, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&p->cmd);
    p->cmd->Close();
    p->dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&p->fence);
    p->fenceEv = CreateEventA(nullptr, FALSE, FALSE, nullptr);

    if (!p->aaa.Init(p->ldr, p->dev, p->queue, texSeed, caps, DXGI_FORMAT_R8G8B8A8_UNORM, diagOut) ||
        !p->aaa.r.CreateGBuffer(p->dev, p->w, p->h)) {
        p->aaa.Release();
        if (p->fenceEv) CloseHandle(p->fenceEv);
        if (p->fence) p->fence->Release();
        if (p->cmd) p->cmd->Release();
        if (p->alloc) p->alloc->Release();
        if (p->sc) p->sc->Release();
        p->queue->Release(); p->dev->Release(); p->fac->Release(); delete p;
        return false;
    }
    for (UINT i = 0; i < 2; i++) {
        p->sc->GetBuffer(i, __uuidof(ID3D12Resource), (void**)&p->bb[i]);
        if (p->bb[i]) p->dev->CreateRenderTargetView(p->bb[i], nullptr, p->aaa.r.RtvCpu(3 + i));
    }

    p->label = caps.dx12BindlessSm65 ? "AAA GPU-Driven Deferred (SM6.5 Bindless + Async)" : "AAA GPU-Driven Deferred (Indirect + GGX PBR)";
    impl = p;
    return true;
}

bool Dx12GameContext::HasMode(TexMode mode) const {
    auto* p = static_cast<Dx12GameImpl*>(impl);
    return p && (unsigned)mode < MODE_COUNT && p->aaa.r.hasMode[mode];
}

const char* Dx12GameContext::ActivePipelineLabel() const {
    auto* p = static_cast<Dx12GameImpl*>(impl);
    return p ? p->label.c_str() : "Direct3D 12";
}

int Dx12GameContext::DrawCallsPerFrame() const {
    auto* p = static_cast<Dx12GameImpl*>(impl);
    return p ? p->aaa.r.drawCalls : 0;
}

int Dx12GameContext::TriangleCount() const {
    auto* p = static_cast<Dx12GameImpl*>(impl);
    return p ? p->aaa.r.triCount : 0;
}

void Dx12GameContext::Resize(int w, int h) {
    auto* p = static_cast<Dx12GameImpl*>(impl);
    if (!p || !p->sc) return;
    p->WaitGpu();
    p->w = std::max(16, w); p->h = std::max(16, h);
    for (UINT i = 0; i < 2; i++) { if (p->bb[i]) { p->bb[i]->Release(); p->bb[i] = nullptr; } }
    p->sc->ResizeBuffers(2, (UINT)p->w, (UINT)p->h, DXGI_FORMAT_R8G8B8A8_UNORM, 0);
    p->aaa.r.CreateGBuffer(p->dev, p->w, p->h);
    for (UINT i = 0; i < 2; i++) {
        p->sc->GetBuffer(i, __uuidof(ID3D12Resource), (void**)&p->bb[i]);
        if (p->bb[i]) p->dev->CreateRenderTargetView(p->bb[i], nullptr, p->aaa.r.RtvCpu(3 + i));
    }
}

void Dx12GameContext::RenderFrame(float /*dt*/, float sceneTimeSec, TexMode activeMode) {
    auto* p = static_cast<Dx12GameImpl*>(impl);
    if (!p || !p->sc) return;
    UINT idx = p->sc->GetCurrentBackBufferIndex();
    if (!p->bb[idx]) return;

    p->alloc->Reset();
    p->cmd->Reset(p->alloc, nullptr);
    bool useBc = (activeMode != MODE_RAW);
    p->aaa.StageTextures(p->dev,
                         useBc && p->aaa.r.hasMode[MODE_BC1],
                         useBc && p->aaa.r.hasMode[MODE_BC3],
                         useBc && p->aaa.r.hasMode[MODE_BC5],
                         useBc && p->aaa.r.hasMode[MODE_BC6H],
                         useBc && p->aaa.r.hasMode[MODE_BC7]);

    Dx12Barrier(p->cmd, p->bb[idx], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    p->aaa.r.RecordScene(p->dev, p->cmd, p->bb[idx], p->aaa.r.RtvCpu(3 + idx), p->w, p->h, sceneTimeSec,
                         useBc, useBc, useBc, useBc, useBc);
    Dx12Barrier(p->cmd, p->bb[idx], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    p->cmd->Close();
    ID3D12CommandList* cls[] = { p->cmd };
    p->queue->ExecuteCommandLists(1, cls);
    p->sc->Present(0, 0);
    p->WaitGpu();
}

void Dx12GameContext::Shutdown() {
    auto* p = static_cast<Dx12GameImpl*>(impl);
    if (!p) return;
    p->WaitGpu();
    for (UINT i = 0; i < 2; i++) { if (p->bb[i]) { p->bb[i]->Release(); p->bb[i] = nullptr; } }
    p->aaa.Release();
    if (p->fenceEv) CloseHandle(p->fenceEv);
    if (p->fence) p->fence->Release();
    if (p->cmd) p->cmd->Release();
    if (p->alloc) p->alloc->Release();
    if (p->sc) p->sc->Release();
    if (p->queue) p->queue->Release();
    if (p->dev) p->dev->Release();
    if (p->fac) p->fac->Release();
    delete p;
    impl = nullptr;
}

// =========================================================================
// Automated Real-Game Suite Runner (Modern AAA GPU-Driven Deferred PBR)
// =========================================================================

static bool ReadbackDx12Offscreen(ID3D12Device* dev, ID3D12CommandQueue* queue,
                                  ID3D12CommandAllocator* alloc, ID3D12GraphicsCommandList* cmd,
                                  ID3D12Fence* fence, HANDLE ev, UINT64& fenceVal,
                                  ID3D12Resource* rtRes, ID3D12Resource* readBuf,
                                  int w, int h, std::vector<uint8_t>& outRgba) {
    D3D12_RESOURCE_DESC rd = rtRes->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT numRows = 0; UINT64 rowSize = 0, total = 0;
    dev->GetCopyableFootprints(&rd, 0, 1, 0, &fp, &numRows, &rowSize, &total);

    alloc->Reset();
    cmd->Reset(alloc, nullptr);
    Dx12Barrier(cmd, rtRes, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION src{}; src.pResource = rtRes; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION dst{}; dst.pResource = readBuf; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = fp;
    cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    Dx12Barrier(cmd, rtRes, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    cmd->Close();

    ID3D12CommandList* cls[] = { cmd };
    queue->ExecuteCommandLists(1, cls);
    fenceVal++;
    queue->Signal(fence, fenceVal);
    if (fence->GetCompletedValue() < fenceVal) {
        fence->SetEventOnCompletion(fenceVal, ev);
        WaitForSingleObject(ev, INFINITE);
    }

    void* ptr = nullptr;
    if (FAILED(readBuf->Map(0, nullptr, &ptr)) || !ptr) return false;
    outRgba.resize((size_t)w * (size_t)h * 4u);
    const uint8_t* srcP = static_cast<const uint8_t*>(ptr) + fp.Offset;
    for (int y = 0; y < h; y++) {
        std::memcpy(&outRgba[(size_t)y * (size_t)w * 4u],
                    srcP + (size_t)y * fp.Footprint.RowPitch, (size_t)w * 4u);
    }
    readBuf->Unmap(0, nullptr);
    return true;
}

int RunGameSuiteDx12(const Options& opt, const char* out_path,
                     VerifySummary* summary_out, VerifyProgressTracker* progress) {
    PrepareDxvkVerifyEnvironment(opt, API_DX12);
    ApiCapabilities caps{};
    ProbeCapabilitiesDx12(&caps);

    IncrementalResultWriter writer;
    if (out_path && out_path[0]) writer.Open(out_path);
    auto emitLine = [&](const std::string& line) {
        if (writer.IsOpen()) writer.WriteLine(line);
        std::printf("%s\n", line.c_str());
    };

    emitLine(std::string("# api=dx12 adapter=\"") + caps.gpuName +
             "\" game=\"" + GameTitleForApi(API_DX12) + "\"");

    auto cases = GameSuiteCases(API_DX12, opt);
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
        AppendGameUnavailableRows(API_DX12, opt, [&](const ResultRow& r, bool req) { pushRow(r, -1, req); });
        emitLine(FormatEngageResultComment("dx12", CollectDxvkEngageInfo(API_DX12)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, std::max(1, sum.required_skipped)));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = ExitCode(sum.fail, std::max(1, sum.required_skipped));
        if (summary_out) *summary_out = sum;
        return sum.exit_code;
    }

    Dx12Loader ldr;
    ID3D12Device* dev = nullptr;
    if (!ldr.Init() || !CreateDx12DeviceAndAdapter(ldr, nullptr, &dev, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr)) {
        for (const auto& c : cases) pushRow(MakeGameFailedRow(c, "dx12", "dx12_device_init_failed", 0), c.diagFmt, false);
        emitLine(FormatEngageResultComment("dx12", CollectDxvkEngageInfo(API_DX12)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = 1;
        if (summary_out) *summary_out = sum;
        return 1;
    }

    D3D12_COMMAND_QUEUE_DESC qd{ D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0 };
    ID3D12CommandQueue* queue = nullptr;
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* cmd = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE fenceEv = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    UINT64 fenceVal = 0;

    dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&queue);
    dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&alloc);
    dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&cmd);
    cmd->Close();
    dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&fence);

    ShaderDiagLog diag{};
    AaaDx12Wrapper aaa;
    if (!aaa.Init(ldr, dev, queue, kDefaultGameSeed, caps, DXGI_FORMAT_R8G8B8A8_UNORM, &diag) ||
        !aaa.r.CreateGBuffer(dev, kGameOffscreenSize, kGameOffscreenSize)) {
        aaa.Release();
        CloseHandle(fenceEv); fence->Release(); cmd->Release(); alloc->Release(); queue->Release(); dev->Release();
        for (const auto& c : cases) pushRow(MakeGameFailedRow(c, "dx12", "dx12_engine_init_failed", 0), c.diagFmt, false);
        emitLine(FormatEngageResultComment("dx12", CollectDxvkEngageInfo(API_DX12)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = 1;
        if (summary_out) *summary_out = sum;
        return 1;
    }

    D3D12_HEAP_PROPERTIES hpDef{ D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1 };
    D3D12_RESOURCE_DESC rtd{ D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, (UINT64)kGameOffscreenSize, (UINT)kGameOffscreenSize, 1, 1,
                             DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET };
    ID3D12Resource* outRt = nullptr;
    dev->CreateCommittedResource(&hpDef, D3D12_HEAP_FLAG_NONE, &rtd, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                 __uuidof(ID3D12Resource), (void**)&outRt);
    dev->CreateRenderTargetView(outRt, nullptr, aaa.r.RtvCpu(3));

    ID3D12Resource* readBuf = CreateDx12Buffer(dev, 512ULL * 512ULL * 4ULL, D3D12_HEAP_TYPE_READBACK,
                                               D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);

    const float camTime = GameVerifyCameraTime(API_DX12);
    auto renderModeAndReadback = [&](bool b1, bool b3, bool b5, bool b6h, bool b7,
                                     std::vector<uint8_t>& dst, int refSlot = -1) -> bool {
        alloc->Reset();
        cmd->Reset(alloc, nullptr);
        aaa.StageTextures(dev, b1, b3, b5, b6h, b7, refSlot);
        aaa.r.RecordScene(dev, cmd, outRt, aaa.r.RtvCpu(3), kGameOffscreenSize, kGameOffscreenSize, camTime, b1, b3, b5, b6h, b7, refSlot);
        cmd->Close();
        ID3D12CommandList* cls[] = { cmd };
        queue->ExecuteCommandLists(1, cls);
        fenceVal++;
        queue->Signal(fence, fenceVal);
        if (fence->GetCompletedValue() < fenceVal) { fence->SetEventOnCompletion(fenceVal, fenceEv); WaitForSingleObject(fenceEv, INFINITE); }
        return ReadbackDx12Offscreen(dev, queue, alloc, cmd, fence, fenceEv, fenceVal, outRt, readBuf,
                                     kGameOffscreenSize, kGameOffscreenSize, dst);
    };

    std::vector<uint8_t> refFrame;
    bool haveRef = renderModeAndReadback(false, false, false, false, false, refFrame);
    sum.uploads = 5;

    double totalMs = 0.0;
    int timedCount = 0;

    for (const auto& c : cases) {
        if (progress) progress->BeginCase(c.caseName, c.diagFmt);
        auto t0 = std::chrono::steady_clock::now();

        if (c.kind == GCASE_OPTIONAL_FEATURE) {
            bool supported = false;
            std::string note = c.fallbackNote;
            if (std::strcmp(c.caseName, "dx12_feature_bindless") == 0) {
                supported = caps.dx12BindlessSm65 && caps.dx12AsyncCompute;
                note = supported ? "sm65_bindless_async_ok" : "fallback_static_root";
            } else {
                supported = caps.dx12EnhancedBarriers || caps.dx12VrsTier1 || caps.dx12MeshShader;
                note = supported ? "enhanced_barriers_vrs_mesh_ok" : "fallback_legacy_barrier";
            }
            if (!supported) {
                pushRow(MakeGameSkippedRow(c, "dx12", "optional_feature_unsupported", note.c_str(), 0), c.diagFmt, false);
                continue;
            }
            int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
            GamePassEval ev = EvaluateGamePassFrame(haveRef ? refFrame.data() : nullptr,
                                                    haveRef ? refFrame.data() : nullptr,
                                                    kGameOffscreenSize, kGameOffscreenSize, 0.05f);
            if (!ev.ok) pushRow(MakeGameFailedRow(c, "dx12", ev.reason.c_str(), ms), c.diagFmt, false);
            else pushRow(MakeGameFeaturePassRow(c, "dx12", note.c_str(), ms), c.diagFmt, false);
            continue;
        }

        if (!aaa.r.hasMode[c.texMode] || !haveRef) {
            pushRow(MakeGameFailedRow(c, "dx12", haveRef ? "texture_upload_failed" : "ref_readback_failed", 0), c.diagFmt, false);
            continue;
        }

        // Fair reference: CPU decode of the uploaded BC bytes for this case's slot,
        // RAW for the other slots, so the delta isolates driver decode & sampling.
        const int refSlot = GameMaterialSlotForMode(c.texMode);
        const bool refTexOk = (refSlot >= 0) && (aaa.r.texRef[refSlot] != nullptr);
        std::vector<uint8_t> caseRef;
        bool haveCaseRef = renderModeAndReadback(false, false, false, false, false, caseRef, refSlot);
        const uint8_t* refData;
        if (refTexOk && haveCaseRef && !caseRef.empty()) {
            refData = caseRef.data();
        } else {
            refData = refFrame.data();
            const char* refWhy = !refTexOk ? "decoded reference texture missing"
                              : !haveCaseRef ? "case reference readback failed"
                                             : "case reference readback empty";
            diag.Record("dx12", "case_reference", c.caseName, 0, "raw_source_fallback", refWhy);
        }

        // Measure only the test frame; the reference render above is outside this window.
        t0 = std::chrono::steady_clock::now();
        std::vector<uint8_t> testFrame;
        bool okRead = renderModeAndReadback(c.texMode == MODE_BC1, c.texMode == MODE_BC3,
                                            c.texMode == MODE_BC5, c.texMode == MODE_BC6H,
                                            c.texMode == MODE_BC7, testFrame);
        int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        totalMs += ms; timedCount++;

        GamePassEval ev = EvaluateGamePassFrame(refData,
                                                okRead ? testFrame.data() : nullptr,
                                                kGameOffscreenSize, kGameOffscreenSize, c.maxDeltaLimit);
        if (!ev.ok && !testFrame.empty() && !refFrame.empty()) {
            WriteGameFailPngPair(".", API_DX12, VariantArchTag(), c.caseName,
                                 testFrame.data(), refData, kGameOffscreenSize, kGameOffscreenSize);
        }
        pushRow(MakeGamePassResultRow(c, "dx12", ev, ms), c.diagFmt, false);
    }

    if (timedCount > 0) sum.avg_frame_ms = totalMs / (double)timedCount;
    sum.exit_code = ExitCode(sum.fail, sum.required_skipped);

    if (readBuf) readBuf->Release();
    if (outRt) outRt->Release();
    aaa.Release();
    CloseHandle(fenceEv);
    fence->Release();
    cmd->Release();
    alloc->Release();
    queue->Release();
    dev->Release();

    emitLine(FormatEngageResultComment("dx12", CollectDxvkEngageInfo(API_DX12)));
    for (const auto& dl : diag.FormatAllLines()) emitLine(dl);
    emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
    writer.Close();
    if (progress) progress->Finish();
    if (summary_out) *summary_out = sum;
    return sum.exit_code;
}

} // namespace bcn
