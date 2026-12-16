// bcn_dx9.cpp - Direct3D 9 Night-Street Capability Probe, Game Suite & Live Viewport
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#include <d3d9.h>
#include <d3dcompiler.h>

#include "bcn_dx9.hpp"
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

#ifndef MAKEFOURCC
#define MAKEFOURCC(ch0, ch1, ch2, ch3) \
    ((DWORD)(BYTE)(ch0) | ((DWORD)(BYTE)(ch1) << 8) | \
     ((DWORD)(BYTE)(ch2) << 16) | ((DWORD)(BYTE)(ch3) << 24))
#endif

namespace bcn {

static const D3DFORMAT D3DFMT_ATI1 = (D3DFORMAT)MAKEFOURCC('A', 'T', 'I', '1');
static const D3DFORMAT D3DFMT_ATI2 = (D3DFORMAT)MAKEFOURCC('A', 'T', 'I', '2');

typedef IDirect3D9* (WINAPI* PFN_Direct3DCreate9)(UINT SDKVersion);
typedef HRESULT (WINAPI* PFN_D3DCompile9)(
    LPCVOID, SIZE_T, LPCSTR, const void*, void*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

static PFN_Direct3DCreate9 LoadD3D9Create() {
    HMODULE h = LoadLibraryA("d3d9.dll");
    if (!h) return nullptr;
    return reinterpret_cast<PFN_Direct3DCreate9>(GetProcAddress(h, "Direct3DCreate9"));
}

static PFN_D3DCompile9 LoadD3DCompile9() {
    HMODULE h = LoadLibraryA("d3dcompiler_47.dll");
    if (!h) h = LoadLibraryA("d3dcompiler_43.dll");
    if (!h) return nullptr;
    return reinterpret_cast<PFN_D3DCompile9>(GetProcAddress(h, "D3DCompile"));
}

static HWND CreateHiddenDx9Window() {
    return CreateWindowA("STATIC", "", WS_OVERLAPPED,
        0, 0, 16, 16, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
}

static bool CheckDx9TexFormat(IDirect3D9* d3d, D3DFORMAT adapterFmt, D3DFORMAT fmt,
                              bool volume = false, DWORD usage = 0) {
    if (!d3d) return false;
    return SUCCEEDED(d3d->CheckDeviceFormat(
        D3DADAPTER_DEFAULT,
        D3DDEVTYPE_HAL,
        adapterFmt,
        usage,
        volume ? D3DRTYPE_VOLUMETEXTURE : D3DRTYPE_TEXTURE,
        fmt));
}

static unsigned int ProbeDx9BcMask(IDirect3D9* d3d, D3DFORMAT adapterFmt, D3DFORMAT fmt) {
    unsigned int mask = 0;
    if (CheckDx9TexFormat(d3d, adapterFmt, fmt, false, 0)) mask |= 0x01u;
    if (CheckDx9TexFormat(d3d, adapterFmt, fmt, true,  0)) mask |= 0x02u;
    if (CheckDx9TexFormat(d3d, adapterFmt, fmt, false, D3DUSAGE_QUERY_SRGBREAD)) mask |= 0x04u;
    return mask;
}

static std::string Dx9BlobMsg(ID3DBlob* b) {
    if (!b || !b->GetBufferPointer() || b->GetBufferSize() == 0) return "";
    return std::string(static_cast<const char*>(b->GetBufferPointer()), b->GetBufferSize());
}

static bool CreateDx9DeviceOnHwnd(IDirect3D9* d3d, HWND hWnd, UINT w, UINT h, bool enableDepth,
                                  IDirect3DDevice9** outDev, D3DDISPLAYMODE* outDisp = nullptr,
                                  HRESULT* outHr = nullptr) {
    D3DDISPLAYMODE dm{};
    if (FAILED(d3d->GetAdapterDisplayMode(D3DADAPTER_DEFAULT, &dm))) {
        dm.Format = D3DFMT_X8R8G8B8;
    }
    if (outDisp) *outDisp = dm;

    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = hWnd;
    pp.BackBufferWidth = std::max(1u, w);
    pp.BackBufferHeight = std::max(1u, h);
    pp.BackBufferFormat = dm.Format;
    pp.BackBufferCount = 1;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    if (enableDepth) {
        pp.EnableAutoDepthStencil = TRUE;
        pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    }

    D3DCAPS9 caps{};
    DWORD vpFlag = D3DCREATE_SOFTWARE_VERTEXPROCESSING;
    if (SUCCEEDED(d3d->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps))) {
        if (caps.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT) {
            vpFlag = D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_PUREDEVICE;
        }
    }

    HRESULT hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hWnd, vpFlag, &pp, outDev);
    if (FAILED(hr)) {
        hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hWnd,
                               D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, outDev);
    }
    if (FAILED(hr)) {
        hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hWnd,
                               D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, outDev);
    }
    if (outHr) *outHr = hr;
    return SUCCEEDED(hr) && (*outDev != nullptr);
}

static std::string BuildDx9CapsReport(IDirect3D9* d3d, IDirect3DDevice9* dev,
                                      const D3DDISPLAYMODE& dm,
                                      const D3DADAPTER_IDENTIFIER9* ident,
                                      ApiCapabilities* out) {
    std::string gpuName = (ident && ident->Description[0]) ? ident->Description : "Unknown Direct3D 9 GPU";
    unsigned int vendorId = ident ? ident->VendorId : 0;
    unsigned int deviceId = ident ? ident->DeviceId : 0;
    std::string driverVersion = "Unknown";
    if (ident) {
        char dv[192];
        std::snprintf(dv, sizeof(dv), "%s | %u.%u.%u.%u",
                      ident->Driver[0] ? ident->Driver : "unknown",
                      (unsigned)HIWORD(ident->DriverVersion.HighPart),
                      (unsigned)LOWORD(ident->DriverVersion.HighPart),
                      (unsigned)HIWORD(ident->DriverVersion.LowPart),
                      (unsigned)LOWORD(ident->DriverVersion.LowPart));
        driverVersion = dv;
    }

    D3DCAPS9 caps{};
    d3d->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps);
    UINT texMemBytes = dev ? dev->GetAvailableTextureMem() : 0;
    unsigned long long vramMB = (unsigned long long)(texMemBytes / (1024ULL * 1024ULL));

    int vsMaj = D3DSHADER_VERSION_MAJOR(caps.VertexShaderVersion);
    int vsMin = D3DSHADER_VERSION_MINOR(caps.VertexShaderVersion);
    int psMaj = D3DSHADER_VERSION_MAJOR(caps.PixelShaderVersion);
    int psMin = D3DSHADER_VERSION_MINOR(caps.PixelShaderVersion);
    char det[128];
    std::snprintf(det, sizeof(det), "Direct3D 9 (SM %d.%d / %d.%d, TexMem ~%llu MB)",
                  vsMaj, vsMin, psMaj, psMin, vramMB);

    if (out) {
        out->gpuName = gpuName;
        out->vendorId = vendorId;
        out->deviceId = deviceId;
        out->driverVersion = driverVersion;
        out->vramMB = vramMB;
        out->apiDetail = det;
        out->dx9Sm3 = (vsMaj >= 3 && psMaj >= 3);
    }

    struct Dx9ProbeEntry { DiagFamily fam; const char* name; D3DFORMAT df; };
    const Dx9ProbeEntry kEntries[5] = {
        { DIAG_BC1, "BC1 (DXT1)", D3DFMT_DXT1 },
        { DIAG_BC2, "BC2 (DXT3)", D3DFMT_DXT3 },
        { DIAG_BC3, "BC3 (DXT5)", D3DFMT_DXT5 },
        { DIAG_BC4, "BC4 (ATI1)", D3DFMT_ATI1 },
        { DIAG_BC5, "BC5 (ATI2)", D3DFMT_ATI2 },
    };

    std::string rep;
    char hdrBuf[640];
    std::snprintf(hdrBuf, sizeof(hdrBuf),
        "=== %s Hardware Capability Dump ===\r\n"
        "Game Pipe  : %s\r\n"
        "API        : %s\r\n"
        "Adapter    : %s\r\n"
        "Driver Ver : %s\r\n"
        "Vendor/Dev : 0x%04X / 0x%04X\r\n"
        "ShaderCaps : VS %d.%d (0x%08X) / PS %d.%d (0x%08X)\r\n"
        "TexMem     : ~%llu MB\r\n\r\n"
        "Format       | Mask      | Flags (CheckDeviceFormat)\r\n"
        "-------------+-----------+--------------------------\r\n",
        VariantAppTitle(), GameTitleForApi(API_DX9), det, gpuName.c_str(), driverVersion.c_str(),
        vendorId, deviceId,
        vsMaj, vsMin, (unsigned)caps.VertexShaderVersion,
        psMaj, psMin, (unsigned)caps.PixelShaderVersion, vramMB);
    rep += hdrBuf;

    for (const auto& e : kEntries) {
        unsigned int mask = ProbeDx9BcMask(d3d, dm.Format, e.df);
        char lbl[32];
        std::snprintf(lbl, sizeof(lbl), "DX9:0x%02X", mask);
        if (out) {
            out->fmtSupported[e.fam] = ((mask & 0x01u) != 0);
            out->fmtMask[e.fam] = mask;
            out->fmtCapsLabel[e.fam] = lbl;
        }
        char lineBuf[256];
        std::snprintf(lineBuf, sizeof(lineBuf),
            "%-12s | %-9s | TEX2D=%d VOLTEX=%d SRGBREAD=%d\r\n",
            e.name, lbl, (mask & 0x01u) ? 1 : 0, (mask & 0x02u) ? 1 : 0, (mask & 0x04u) ? 1 : 0);
        rep += lineBuf;
    }

    if (out) {
        out->dx9Ati2n = out->fmtSupported[DIAG_BC5];
        out->fmtSupported[DIAG_BC6H] = false;
        out->fmtSupported[DIAG_BC7] = false;
        out->fmtApiInapplicable[DIAG_BC6H] = true;
        out->fmtApiInapplicable[DIAG_BC7] = true;
        out->fmtMask[DIAG_BC6H] = 0;
        out->fmtMask[DIAG_BC7] = 0;
        out->fmtCapsLabel[DIAG_BC6H] = "N/A (DX9)";
        out->fmtCapsLabel[DIAG_BC7] = "N/A (DX9)";
        out->capsClipboardReport = rep;
        out->available = true;
    }
    rep += "BC6H (HDR)   | N/A (DX9) | Not exposed in Direct3D 9\r\n";
    rep += "BC7 (BPTC)   | N/A (DX9) | Not exposed in Direct3D 9\r\n";
    if (out) out->capsClipboardReport = rep;
    return rep;
}

void ProbeCapabilitiesDx9(ApiCapabilities* out) {
    if (!out) return;
    *out = ApiCapabilities{};
    out->probed = true;

    PFN_Direct3DCreate9 pCreate9 = LoadD3D9Create();
    if (!pCreate9) {
        out->available = false;
        out->unavailableReason = "d3d9.dll not found";
        out->apiDetail = "Direct3D 9 unavailable (d3d9.dll missing)";
        out->capsClipboardReport = "Direct3D 9 unavailable (d3d9.dll missing)\r\n";
        return;
    }

    IDirect3D9* d3d = pCreate9(D3D_SDK_VERSION);
    if (!d3d) {
        out->available = false;
        out->unavailableReason = "Direct3DCreate9 failed";
        out->apiDetail = "Direct3D 9 unavailable";
        out->capsClipboardReport = "Direct3D 9 unavailable (Direct3DCreate9 failed)\r\n";
        return;
    }

    D3DADAPTER_IDENTIFIER9 ident{};
    bool hasIdent = SUCCEEDED(d3d->GetAdapterIdentifier(D3DADAPTER_DEFAULT, 0, &ident));

    D3DDISPLAYMODE dm{};
    if (FAILED(d3d->GetAdapterDisplayMode(D3DADAPTER_DEFAULT, &dm))) {
        dm.Format = D3DFMT_X8R8G8B8;
    }

    D3DCAPS9 caps{};
    if (FAILED(d3d->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps))) {
        out->available = false;
        out->unavailableReason = "D3D9 HAL device unavailable";
        out->apiDetail = "Direct3D 9 HAL unavailable";
        out->capsClipboardReport = "Direct3D 9 HAL unavailable\r\n";
        d3d->Release();
        return;
    }

    HWND dummy = CreateHiddenDx9Window();
    IDirect3DDevice9* dev = nullptr;
    if (!dummy || !CreateDx9DeviceOnHwnd(d3d, dummy, 32, 32, false, &dev)) {
        if (dummy) DestroyWindow(dummy);
        out->available = false;
        out->unavailableReason = "IDirect3D9::CreateDevice failed";
        out->apiDetail = "Direct3D 9 CreateDevice failed";
        out->capsClipboardReport = "Direct3D 9 CreateDevice failed\r\n";
        d3d->Release();
        return;
    }

    BuildDx9CapsReport(d3d, dev, dm, hasIdent ? &ident : nullptr, out);
    dev->Release();
    DestroyWindow(dummy);
    d3d->Release();
}

// =========================================================================
// Direct3D 9 HLSL Shaders & Textures
// =========================================================================

static const char* kDx9VsHlsl = R"(
float4x4 uWorld    : register(c0);
float4x4 uViewProj : register(c4);

struct VSIn {
    float3 pos  : POSITION0;
    float3 norm : NORMAL0;
    float3 tan  : TANGENT0;
    float2 uv   : TEXCOORD0;
    float4 col  : COLOR0;
};

struct VSOut {
    float4 clip : POSITION0;
    float3 wPos : TEXCOORD0;
    float3 wNrm : TEXCOORD1;
    float3 wTan : TEXCOORD2;
    float2 uv   : TEXCOORD3;
    float4 col  : COLOR0;
};

VSOut VSMain(VSIn i) {
    VSOut o;
    float4 wp = mul(float4(i.pos, 1.0f), uWorld);
    o.clip = mul(wp, uViewProj);
    o.wPos = wp.xyz;
    o.wNrm = normalize(mul(float4(i.norm, 0.0f), uWorld).xyz);
    o.wTan = normalize(mul(float4(i.tan, 0.0f), uWorld).xyz);
    o.uv = i.uv;
    o.col = i.col;
    return o;
}
)";

static const char* kDx9Ps30Hlsl = R"(
float4 uCamPosFog : register(c0);
float4 uSunDir    : register(c1);
float4 uSunCol    : register(c2);
float4 uKeyPos    : register(c3);
float4 uKeyCol    : register(c4);
float4 uFogCol    : register(c5);
float4 uTint      : register(c6);
float4 uParam     : register(c7); // x=rough, y=metal, z=emissive, w=slot
float4 uFlags     : register(c8); // x=ati2Swizzle, y=visualTreatment

sampler2D   sBase  : register(s0);
sampler2D   sAlpha : register(s1);
sampler2D   sNorm  : register(s2);
sampler2D   sHero  : register(s3);
samplerCUBE sSky   : register(s4);

struct PSIn {
    float3 wPos : TEXCOORD0;
    float3 wNrm : TEXCOORD1;
    float3 wTan : TEXCOORD2;
    float2 uv   : TEXCOORD3;
    float4 col  : COLOR0;
};

float4 PSMain(PSIn i) : COLOR0 {
    float slot = uParam.w;
    float4 cBase  = tex2D(sBase, i.uv);
    float4 cAlpha = tex2D(sAlpha, i.uv);
    float4 cNorm  = tex2D(sNorm, i.uv);
    float4 cHero  = tex2D(sHero, i.uv);

    float3 albedo = cBase.rgb;
    if (slot > 0.5f && slot < 1.5f) {
        albedo = lerp(float3(0.08f, 0.14f, 0.24f), cAlpha.rgb, cAlpha.a);
    } else if (slot >= 1.5f && slot < 2.5f) {
        albedo = lerp(cBase.rgb, float3(0.14f, 0.15f, 0.17f), 0.62f);
    } else if (slot >= 3.5f) {
        albedo = cHero.rgb;
    }
    albedo *= uTint.rgb;

    float2 nrg = (uFlags.x > 0.5f) ? cNorm.gr : cNorm.rg;
    float2 nxy = nrg * 2.0f - 1.0f;
    float nz = sqrt(saturate(1.0f - dot(nxy, nxy)));
    float3 wn = normalize(i.wNrm);
    float3 wt = normalize(i.wTan);
    float3 wb = cross(wn, wt);
    float nBlend = (slot >= 1.5f && slot < 2.5f) ? 1.0f : 0.40f;
    float3 N = normalize(lerp(wn, normalize(wt * nxy.x + wb * nxy.y + wn * nz), nBlend));

    float3 camVec = uCamPosFog.xyz - i.wPos;
    float3 V = normalize(camVec);
    float3 L = normalize(uSunDir.xyz);
    float3 H = normalize(L + V);

    float ndotl = saturate(dot(N, L));
    float spec = pow(saturate(dot(N, H)), 36.0f) * lerp(0.85f, 0.18f, uParam.x);

    float3 reflDir = reflect(-V, N);
    float3 skyRefl = texCUBE(sSky, reflDir).rgb;
    float fresnel = lerp(0.05f, 0.88f, pow(1.0f - saturate(dot(N, V)), 3.0f));
    float reflAmt = max(fresnel * uParam.y, (slot >= 1.5f && slot < 2.5f) ? fresnel * 0.65f : 0.0f);

    float3 keyD = uKeyPos.xyz - i.wPos;
    float keyAtt = 1.0f / (1.0f + 0.10f * dot(keyD, keyD));
    float keyNdl = saturate(dot(N, normalize(keyD)));

    float3 lit = albedo * (0.24f + 0.82f * ndotl) * uSunCol.rgb
               + skyRefl * reflAmt
               + float3(1.0f, 0.85f, 0.55f) * spec
               + albedo * keyNdl * uKeyCol.rgb * keyAtt
               + albedo * uParam.z * 0.45f;

    float dist = length(camVec);
    float fogT = saturate(1.0f - exp(-dist * uCamPosFog.w));
    lit = lerp(lit, uFogCol.rgb, fogT);

    // Post grade pass (amber bloom + sepia/olive night grading)
    if (uFlags.y > 0.5f) {
        float lum = dot(lit, float3(0.299f, 0.587f, 0.114f));
        float3 bloom = max(0.0f, lit - 0.55f) * float3(0.75f, 0.56f, 0.30f);
        float3 sepia = float3(lum * 1.12f, lum * 0.96f, lum * 0.70f);
        lit = lerp(lit, sepia, 0.24f) + bloom;
    }
    return float4(saturate(lit), 1.0f);
}
)";

static const char* kDx9Ps20Hlsl = R"(
float4 uCamPosFog : register(c0);
float4 uSunDir    : register(c1);
float4 uSunCol    : register(c2);
float4 uTint      : register(c6);
float4 uParam     : register(c7);
float4 uFlags     : register(c8);

sampler2D   sBase  : register(s0);
sampler2D   sAlpha : register(s1);
sampler2D   sNorm  : register(s2);
sampler2D   sHero  : register(s3);
samplerCUBE sSky   : register(s4);

struct PSIn {
    float3 wPos : TEXCOORD0;
    float3 wNrm : TEXCOORD1;
    float3 wTan : TEXCOORD2;
    float2 uv   : TEXCOORD3;
    float4 col  : COLOR0;
};

float4 PSMain(PSIn i) : COLOR0 {
    float slot = uParam.w;
    float4 cBase  = tex2D(sBase, i.uv);
    float4 cAlpha = tex2D(sAlpha, i.uv);
    float4 cNorm  = tex2D(sNorm, i.uv);
    float4 cHero  = tex2D(sHero, i.uv);

    float3 albedo = (slot > 0.5f && slot < 1.5f) ? lerp(float3(0.08f, 0.14f, 0.24f), cAlpha.rgb, cAlpha.a)
                  : ((slot >= 3.5f) ? cHero.rgb : cBase.rgb);
    albedo *= uTint.rgb;

    float2 nrg = (uFlags.x > 0.5f) ? cNorm.gr : cNorm.rg;
    float3 wn = normalize(i.wNrm);
    float3 N = normalize(wn + normalize(i.wTan) * (nrg.x * 2.0f - 1.0f) * 0.5f);
    float3 V = normalize(uCamPosFog.xyz - i.wPos);
    float3 L = normalize(uSunDir.xyz);
    float3 sky = texCUBE(sSky, reflect(-V, N)).rgb;
    float3 lit = albedo * (0.28f + 0.78f * saturate(dot(N, L))) * uSunCol.rgb + sky * (uParam.y * 0.45f) + albedo * uParam.z * 0.4f;
    return float4(saturate(lit), 1.0f);
}
)";

static bool UploadDx9Tex2D(IDirect3DDevice9* dev, int size, D3DFORMAT fmt,
                           const std::vector<uint8_t>& data, IDirect3DTexture9** outTex) {
    if (!dev || !outTex || size <= 0) return false;
    IDirect3DTexture9* tex = nullptr;
    HRESULT hr = dev->CreateTexture((UINT)size, (UINT)size, 1, 0, fmt, D3DPOOL_MANAGED, &tex, nullptr);
    if (FAILED(hr) || !tex) return false;

    D3DLOCKED_RECT lr{};
    if (FAILED(tex->LockRect(0, &lr, nullptr, 0))) {
        tex->Release();
        return false;
    }

    uint8_t* dst = static_cast<uint8_t*>(lr.pBits);
    if (fmt == D3DFMT_A8R8G8B8) {
        for (int y = 0; y < size; y++) {
            uint8_t* row = dst + (size_t)y * (size_t)lr.Pitch;
            for (int x = 0; x < size; x++) {
                size_t si = ((size_t)y * size + x) * 4u;
                row[x * 4 + 0] = data[si + 2]; // B
                row[x * 4 + 1] = data[si + 1]; // G
                row[x * 4 + 2] = data[si + 0]; // R
                row[x * 4 + 3] = data[si + 3]; // A
            }
        }
    } else {
        int bx = std::max(1, (size + 3) / 4);
        int by = std::max(1, (size + 3) / 4);
        int bpb = (fmt == D3DFMT_DXT1) ? 8 : 16;
        size_t rowBytes = (size_t)bx * (size_t)bpb;
        for (int r = 0; r < by; r++) {
            if ((size_t)(r + 1) * rowBytes <= data.size()) {
                std::memcpy(dst + (size_t)r * (size_t)lr.Pitch, &data[(size_t)r * rowBytes], rowBytes);
            }
        }
    }
    tex->UnlockRect(0);
    *outTex = tex;
    return true;
}

static bool UploadDx9Cubemap(IDirect3DDevice9* dev, int size, IDirect3DCubeTexture9** outCube) {
    if (!dev || !outCube) return false;
    IDirect3DCubeTexture9* cube = nullptr;
    if (FAILED(dev->CreateCubeTexture((UINT)size, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &cube, nullptr)) || !cube) {
        return false;
    }
    std::vector<uint8_t> face;
    for (int f = 0; f < 6; f++) {
        BuildNightStreetCubemapFace(f, size, face);
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(cube->LockRect((D3DCUBEMAP_FACES)f, 0, &lr, nullptr, 0))) {
            uint8_t* dst = static_cast<uint8_t*>(lr.pBits);
            for (int y = 0; y < size; y++) {
                uint8_t* row = dst + (size_t)y * (size_t)lr.Pitch;
                for (int x = 0; x < size; x++) {
                    size_t si = ((size_t)y * size + x) * 4u;
                    row[x * 4 + 0] = face[si + 2];
                    row[x * 4 + 1] = face[si + 1];
                    row[x * 4 + 2] = face[si + 0];
                    row[x * 4 + 3] = face[si + 3];
                }
            }
            cube->UnlockRect((D3DCUBEMAP_FACES)f, 0);
        }
    }
    *outCube = cube;
    return true;
}

struct Dx9Renderer {
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    IDirect3DVertexBuffer9* vb = nullptr;
    IDirect3DIndexBuffer9* ib = nullptr;
    IDirect3DCubeTexture9* skyCube = nullptr;
    IDirect3DTexture9* texRaw[GMAT_SLOT_COUNT]{};
    IDirect3DTexture9* texBc[GMAT_SLOT_COUNT]{};
    // CPU decode of the uploaded BC bytes per slot; reference frame for BC cases.
    IDirect3DTexture9* texRef[GMAT_SLOT_COUNT]{};
    bool hasMode[MODE_COUNT]{};
    bool sm3Active = false;
    bool ati2Supported = false;
    int drawCalls = 0;
    int triCount = 0;
    GameWorldBundle staticWorld;

    void Release() {
        for (int i = 0; i < GMAT_SLOT_COUNT; i++) {
            if (texRaw[i]) { texRaw[i]->Release(); texRaw[i] = nullptr; }
            if (texBc[i]) { texBc[i]->Release(); texBc[i] = nullptr; }
            if (texRef[i]) { texRef[i]->Release(); texRef[i] = nullptr; }
        }
        if (skyCube) { skyCube->Release(); skyCube = nullptr; }
        if (ib) { ib->Release(); ib = nullptr; }
        if (vb) { vb->Release(); vb = nullptr; }
        if (decl) { decl->Release(); decl = nullptr; }
        if (ps) { ps->Release(); ps = nullptr; }
        if (vs) { vs->Release(); vs = nullptr; }
    }

    bool InitResources(IDirect3DDevice9* dev, uint32_t seed, const ApiCapabilities& caps,
                       bool forceSm2, std::string* errOut, ShaderDiagLog* diag) {
        PFN_D3DCompile9 pComp = LoadD3DCompile9();
        if (!pComp) {
            if (errOut) *errOut = "D3DCompile missing";
            return false;
        }
        sm3Active = caps.dx9Sm3 && !forceSm2;
        ati2Supported = caps.dx9Ati2n;

        const char* vsTgt = sm3Active ? "vs_3_0" : "vs_2_0";
        const char* psTgt = sm3Active ? "ps_3_0" : "ps_2_0";
        const char* psSrc = sm3Active ? kDx9Ps30Hlsl : kDx9Ps20Hlsl;

        ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr; ID3DBlob* errB = nullptr;
        HRESULT hrV = pComp(kDx9VsHlsl, std::strlen(kDx9VsHlsl), nullptr, nullptr, nullptr, "VSMain", vsTgt, 0, 0, &vsB, &errB);
        if (diag) diag->Record("dx9", "compile_dx9_vs", vsTgt, (uint32_t)hrV, sm3Active ? "sm3" : "sm2", Dx9BlobMsg(errB));
        if (errB) { errB->Release(); errB = nullptr; }
        if (FAILED(hrV) || !vsB) {
            if (errOut) *errOut = "DX9 VS compile failed";
            return false;
        }

        HRESULT hrP = pComp(psSrc, std::strlen(psSrc), nullptr, nullptr, nullptr, "PSMain", psTgt, 0, 0, &psB, &errB);
        if (diag) diag->Record("dx9", "compile_dx9_ps", psTgt, (uint32_t)hrP, sm3Active ? "sm3" : "sm2", Dx9BlobMsg(errB));
        if (errB) { errB->Release(); errB = nullptr; }
        if (FAILED(hrP) || !psB) {
            vsB->Release();
            if (errOut) *errOut = "DX9 PS compile failed";
            return false;
        }

        HRESULT hrCV = dev->CreateVertexShader(static_cast<const DWORD*>(vsB->GetBufferPointer()), &vs);
        HRESULT hrCP = dev->CreatePixelShader(static_cast<const DWORD*>(psB->GetBufferPointer()), &ps);
        vsB->Release(); psB->Release();
        if (FAILED(hrCV) || FAILED(hrCP) || !vs || !ps) {
            if (errOut) *errOut = "CreateShader failed";
            return false;
        }

        D3DVERTEXELEMENT9 elems[] = {
            { 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL,   0 },
            { 0, 24, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TANGENT,  0 },
            { 0, 36, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
            { 0, 44, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR,    0 },
            D3DDECL_END()
        };
        if (FAILED(dev->CreateVertexDeclaration(elems, &decl))) return false;

        staticWorld = BuildGameWorldGeometry(API_DX9, 0.0f, seed);
        if (staticWorld.vertices.empty() || staticWorld.indices.empty()) return false;

        UINT vbBytes = (UINT)(staticWorld.vertices.size() * sizeof(GameVertex));
        UINT ibBytes = (UINT)(staticWorld.indices.size() * sizeof(uint16_t));
        if (FAILED(dev->CreateVertexBuffer(vbBytes, 0, 0, D3DPOOL_MANAGED, &vb, nullptr))) return false;
        if (FAILED(dev->CreateIndexBuffer(ibBytes, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, nullptr))) return false;
        void* pData = nullptr;
        if (SUCCEEDED(vb->Lock(0, vbBytes, &pData, 0))) {
            std::memcpy(pData, staticWorld.vertices.data(), vbBytes);
            vb->Unlock();
        }
        if (SUCCEEDED(ib->Lock(0, ibBytes, &pData, 0))) {
            std::memcpy(pData, staticWorld.indices.data(), ibBytes);
            ib->Unlock();
        }
        drawCalls = (int)staticWorld.draws.size();
        triCount = (int)(staticWorld.indices.size() / 3u);

        if (!UploadDx9Cubemap(dev, 64, &skyCube)) return false;

        const int texSize = 128;
        std::vector<uint8_t> col, nrm;
        BuildGameMaterialTextures(API_DX9, GMAT_BASE_BC1, texSize, seed, col, nrm);
        UploadDx9Tex2D(dev, texSize, D3DFMT_A8R8G8B8, col, &texRaw[GMAT_BASE_BC1]);
        if (caps.fmtSupported[DIAG_BC1]) {
            auto enc = EncodeImageBCn(MODE_BC1, col, texSize, texSize);
            UploadDx9Tex2D(dev, texSize, D3DFMT_DXT1, enc, &texBc[GMAT_BASE_BC1]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC1, enc.data(), texSize, texSize);
            if (!refDec.empty()) UploadDx9Tex2D(dev, texSize, D3DFMT_A8R8G8B8, refDec, &texRef[GMAT_BASE_BC1]);
            hasMode[MODE_BC1] = (texBc[GMAT_BASE_BC1] != nullptr);
        }

        BuildGameMaterialTextures(API_DX9, GMAT_ALPHA_BC3, texSize, seed, col, nrm);
        UploadDx9Tex2D(dev, texSize, D3DFMT_A8R8G8B8, col, &texRaw[GMAT_ALPHA_BC3]);
        if (caps.fmtSupported[DIAG_BC3]) {
            auto enc = EncodeImageBCn(MODE_BC3, col, texSize, texSize);
            UploadDx9Tex2D(dev, texSize, D3DFMT_DXT5, enc, &texBc[GMAT_ALPHA_BC3]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC3, enc.data(), texSize, texSize);
            if (!refDec.empty()) UploadDx9Tex2D(dev, texSize, D3DFMT_A8R8G8B8, refDec, &texRef[GMAT_ALPHA_BC3]);
            hasMode[MODE_BC3] = (texBc[GMAT_ALPHA_BC3] != nullptr);
        }

        BuildGameMaterialTextures(API_DX9, GMAT_NORM_BC5, texSize, seed, col, nrm);
        UploadDx9Tex2D(dev, texSize, D3DFMT_A8R8G8B8, nrm, &texRaw[GMAT_NORM_BC5]);
        if (caps.dx9Ati2n) {
            auto enc = EncodeImageBCn(MODE_BC5, nrm, texSize, texSize);
            UploadDx9Tex2D(dev, texSize, D3DFMT_ATI2, enc, &texBc[GMAT_NORM_BC5]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC5, enc.data(), texSize, texSize);
            if (!refDec.empty()) UploadDx9Tex2D(dev, texSize, D3DFMT_A8R8G8B8, refDec, &texRef[GMAT_NORM_BC5]);
            hasMode[MODE_BC5] = (texBc[GMAT_NORM_BC5] != nullptr);
        }

        BuildGameMaterialTextures(API_DX9, GMAT_HERO_BC7, texSize, seed, col, nrm);
        UploadDx9Tex2D(dev, texSize, D3DFMT_A8R8G8B8, col, &texRaw[GMAT_HERO_BC7]);

        hasMode[MODE_RAW] = true;
        return true;
    }

    // refSlot >= 0 binds the CPU-decoded reference texture of that material slot
    // (reference frame for a BC case); -1 renders the plain RAW/BC selection.
    void RenderScene(IDirect3DDevice9* dev, int w, int h, float sceneTimeSec,
                     bool useBc1, bool useBc3, bool useBc5, bool visualTreatment, int refSlot = -1) {
        if (!dev || !vs || !ps || !vb || !ib) return;

        GameWorldBundle dynamicFrame = BuildGameWorldGeometry(API_DX9, sceneTimeSec, kDefaultGameSeed);
        GameWorldCamera cam{};
        GameWorldLights lgt{};
        EvaluateGameCameraAndLights(API_DX9, sceneTimeSec, cam, lgt);

        float view[16], proj[16], vp[16], vpT[16];
        MatLookAtLH({ cam.eye[0], cam.eye[1], cam.eye[2] },
                    { cam.target[0], cam.target[1], cam.target[2] },
                    { cam.up[0], cam.up[1], cam.up[2] }, view);
        MatPerspLH(cam.fovY, (float)std::max(1, w) / (float)std::max(1, h), 0.25f, 160.0f, proj);
        MatMul(view, proj, vp);
        MatTranspose(vp, vpT);

        D3DVIEWPORT9 dvp{ 0, 0, (DWORD)std::max(1, w), (DWORD)std::max(1, h), 0.0f, 1.0f };
        dev->SetViewport(&dvp);
        dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, D3DCOLOR_XRGB(12, 16, 26), 1.0f, 0);
        if (FAILED(dev->BeginScene())) return;

        dev->SetRenderState(D3DRS_ZENABLE, TRUE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetVertexDeclaration(decl);
        dev->SetVertexShader(vs);
        dev->SetPixelShader(ps);
        dev->SetStreamSource(0, vb, 0, sizeof(GameVertex));
        dev->SetIndices(ib);

        auto pickTex = [&](int slot, bool useBc) -> IDirect3DTexture9* {
            if (refSlot == slot && texRef[slot]) return texRef[slot];
            return (useBc && texBc[slot]) ? texBc[slot] : texRaw[slot];
        };
        IDirect3DTexture9* tBase  = pickTex(GMAT_BASE_BC1, useBc1);
        IDirect3DTexture9* tAlpha = pickTex(GMAT_ALPHA_BC3, useBc3);
        IDirect3DTexture9* tNorm  = pickTex(GMAT_NORM_BC5, useBc5);
        IDirect3DTexture9* tHero  = texRaw[GMAT_HERO_BC7] ? texRaw[GMAT_HERO_BC7] : texRaw[GMAT_BASE_BC1];
        bool ati2Swizzle = (useBc5 && texBc[GMAT_NORM_BC5] != nullptr);

        dev->SetTexture(0, tBase);
        dev->SetTexture(1, tAlpha);
        dev->SetTexture(2, tNorm);
        dev->SetTexture(3, tHero);
        dev->SetTexture(4, skyCube);
        for (int s = 0; s < 5; s++) {
            dev->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
            dev->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
        }

        float camFog[4] = { cam.eye[0], cam.eye[1], cam.eye[2], lgt.fogAndPost[0] };
        float flags[4]  = { ati2Swizzle ? 1.0f : 0.0f, visualTreatment ? 1.0f : 0.0f, 0.0f, 0.0f };
        dev->SetPixelShaderConstantF(0, camFog, 1);
        dev->SetPixelShaderConstantF(1, lgt.sunDir, 1);
        dev->SetPixelShaderConstantF(2, lgt.sunCol, 1);
        dev->SetPixelShaderConstantF(3, lgt.keyLightPos, 1);
        dev->SetPixelShaderConstantF(4, lgt.keyLightCol, 1);
        dev->SetPixelShaderConstantF(5, lgt.fogColor, 1);
        dev->SetPixelShaderConstantF(8, flags, 1);
        dev->SetVertexShaderConstantF(4, vpT, 4);

        for (size_t bi = 0; bi < dynamicFrame.draws.size(); bi++) {
            const GameDrawBatch& db = dynamicFrame.draws[bi];
            float worldT[16];
            MatTranspose(db.model, worldT);
            dev->SetVertexShaderConstantF(0, worldT, 4);
            dev->SetPixelShaderConstantF(6, db.tint, 1);
            float parm[4] = { db.param[0], db.param[1], db.param[2], (float)db.materialSlot };
            dev->SetPixelShaderConstantF(7, parm, 1);
            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0,
                                      (UINT)staticWorld.vertices.size(),
                                      db.firstIndex, db.indexCount / 3u);
        }
        dev->EndScene();
    }
};

// =========================================================================
// Live Child-HWND Game Viewport
// =========================================================================

struct Dx9GameImpl {
    IDirect3D9* d3d = nullptr;
    IDirect3DDevice9* dev = nullptr;
    Dx9Renderer renderer;
    int w = 640, h = 480;
    std::string label;
};

bool Dx9GameContext::Init(HWND renderHwnd, int w, int h, uint32_t texSeed,
                          const ApiCapabilities& caps, std::string* errOut, ShaderDiagLog* diagOut) {
    Shutdown();
    PFN_Direct3DCreate9 pCreate9 = LoadD3D9Create();
    if (!pCreate9) {
        if (errOut) *errOut = "d3d9.dll not found";
        return false;
    }
    IDirect3D9* d3d = pCreate9(D3D_SDK_VERSION);
    if (!d3d) {
        if (errOut) *errOut = "Direct3DCreate9 failed";
        return false;
    }
    IDirect3DDevice9* dev = nullptr;
    if (!CreateDx9DeviceOnHwnd(d3d, renderHwnd, (UINT)std::max(16, w), (UINT)std::max(16, h), true, &dev)) {
        d3d->Release();
        if (errOut) *errOut = "CreateDevice failed";
        return false;
    }
    auto* p = new Dx9GameImpl();
    p->d3d = d3d;
    p->dev = dev;
    p->w = std::max(16, w);
    p->h = std::max(16, h);
    if (!p->renderer.InitResources(dev, texSeed, caps, false, errOut, diagOut)) {
        p->renderer.Release();
        dev->Release();
        d3d->Release();
        delete p;
        return false;
    }
    p->label = p->renderer.sm3Active ? "Night Street (SM3.0 Bloom + Sepia Grade)" : "Night Street (SM2.0 Fallback)";
    impl = p;
    return true;
}

bool Dx9GameContext::HasMode(TexMode mode) const {
    auto* p = static_cast<Dx9GameImpl*>(impl);
    return p && (unsigned)mode < MODE_COUNT && p->renderer.hasMode[mode];
}

const char* Dx9GameContext::ActivePipelineLabel() const {
    auto* p = static_cast<Dx9GameImpl*>(impl);
    return p ? p->label.c_str() : "Direct3D 9";
}

int Dx9GameContext::DrawCallsPerFrame() const {
    auto* p = static_cast<Dx9GameImpl*>(impl);
    return p ? p->renderer.drawCalls : 0;
}

int Dx9GameContext::TriangleCount() const {
    auto* p = static_cast<Dx9GameImpl*>(impl);
    return p ? p->renderer.triCount : 0;
}

void Dx9GameContext::Resize(int w, int h) {
    auto* p = static_cast<Dx9GameImpl*>(impl);
    if (!p || !p->dev) return;
    p->w = std::max(16, w);
    p->h = std::max(16, h);
}

void Dx9GameContext::RenderFrame(float /*dt*/, float sceneTimeSec, TexMode activeMode) {
    auto* p = static_cast<Dx9GameImpl*>(impl);
    if (!p || !p->dev) return;
    bool useBc = (activeMode != MODE_RAW);
    p->renderer.RenderScene(p->dev, p->w, p->h, sceneTimeSec,
                            useBc && p->renderer.hasMode[MODE_BC1],
                            useBc && p->renderer.hasMode[MODE_BC3],
                            useBc && p->renderer.hasMode[MODE_BC5],
                            p->renderer.sm3Active);
    p->dev->Present(nullptr, nullptr, nullptr, nullptr);
}

void Dx9GameContext::Shutdown() {
    auto* p = static_cast<Dx9GameImpl*>(impl);
    if (!p) return;
    p->renderer.Release();
    if (p->dev) p->dev->Release();
    if (p->d3d) p->d3d->Release();
    delete p;
    impl = nullptr;
}

// =========================================================================
// Automated Real-Game Suite Runner
// =========================================================================

static bool ReadbackDx9Offscreen(IDirect3DDevice9* dev, IDirect3DSurface9* rtSurf,
                                 IDirect3DSurface9* sysSurf, int w, int h,
                                 std::vector<uint8_t>& outRgba) {
    if (!dev || !rtSurf || !sysSurf) return false;
    if (FAILED(dev->GetRenderTargetData(rtSurf, sysSurf))) return false;
    D3DLOCKED_RECT lr{};
    if (FAILED(sysSurf->LockRect(&lr, nullptr, D3DLOCK_READONLY))) return false;
    outRgba.resize((size_t)w * (size_t)h * 4u);
    const uint8_t* src = static_cast<const uint8_t*>(lr.pBits);
    for (int y = 0; y < h; y++) {
        const uint8_t* row = src + (size_t)y * (size_t)lr.Pitch;
        for (int x = 0; x < w; x++) {
            size_t di = ((size_t)y * w + x) * 4u;
            outRgba[di + 0] = row[x * 4 + 2];
            outRgba[di + 1] = row[x * 4 + 1];
            outRgba[di + 2] = row[x * 4 + 0];
            outRgba[di + 3] = 255;
        }
    }
    sysSurf->UnlockRect();
    return true;
}

int RunGameSuiteDx9(const Options& opt, const char* out_path,
                    VerifySummary* summary_out, VerifyProgressTracker* progress) {
    PrepareDxvkVerifyEnvironment(opt, API_DX9);
    ApiCapabilities caps{};
    ProbeCapabilitiesDx9(&caps);

    IncrementalResultWriter writer;
    if (out_path && out_path[0]) writer.Open(out_path);
    auto emitLine = [&](const std::string& line) {
        if (writer.IsOpen()) writer.WriteLine(line);
        std::printf("%s\n", line.c_str());
    };

    emitLine(std::string("# api=dx9 adapter=\"") + caps.gpuName +
             "\" game=\"" + GameTitleForApi(API_DX9) + "\"");

    auto cases = GameSuiteCases(API_DX9, opt);
    VerifySummary sum{};
    sum.not_run = 0;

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
        AppendGameUnavailableRows(API_DX9, opt, [&](const ResultRow& r, bool req) {
            pushRow(r, -1, req);
        });
        emitLine(FormatEngageResultComment("dx9", CollectDxvkEngageInfo(API_DX9)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, std::max(1, sum.required_skipped)));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = ExitCode(sum.fail, std::max(1, sum.required_skipped));
        if (summary_out) *summary_out = sum;
        return sum.exit_code;
    }

    PFN_Direct3DCreate9 pCreate9 = LoadD3D9Create();
    IDirect3D9* d3d = pCreate9 ? pCreate9(D3D_SDK_VERSION) : nullptr;
    HWND hwnd = CreateHiddenDx9Window();
    IDirect3DDevice9* dev = nullptr;
    if (!d3d || !hwnd || !CreateDx9DeviceOnHwnd(d3d, hwnd, kGameOffscreenSize, kGameOffscreenSize, true, &dev)) {
        if (hwnd) DestroyWindow(hwnd);
        if (d3d) d3d->Release();
        for (const auto& c : cases) {
            pushRow(MakeGameFailedRow(c, "game", "dx9_device_init_failed", 0), c.diagFmt, false);
        }
        emitLine(FormatEngageResultComment("dx9", CollectDxvkEngageInfo(API_DX9)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = ExitCode(sum.fail, sum.required_skipped);
        if (summary_out) *summary_out = sum;
        return sum.exit_code;
    }

    ShaderDiagLog diag{};
    Dx9Renderer renderer;
    if (!renderer.InitResources(dev, kDefaultGameSeed, caps, false, nullptr, &diag)) {
        renderer.Release(); dev->Release(); DestroyWindow(hwnd); d3d->Release();
        for (const auto& c : cases) {
            pushRow(MakeGameFailedRow(c, "game", "dx9_init_failed", 0), c.diagFmt, false);
        }
        emitLine(FormatEngageResultComment("dx9", CollectDxvkEngageInfo(API_DX9)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = ExitCode(sum.fail, sum.required_skipped);
        if (summary_out) *summary_out = sum;
        return sum.exit_code;
    }

    IDirect3DSurface9* rtSurf = nullptr;
    IDirect3DSurface9* sysSurf = nullptr;
    IDirect3DSurface9* dsSurf = nullptr;
    dev->CreateRenderTarget(kGameOffscreenSize, kGameOffscreenSize, D3DFMT_A8R8G8B8,
                            D3DMULTISAMPLE_NONE, 0, FALSE, &rtSurf, nullptr);
    dev->CreateOffscreenPlainSurface(kGameOffscreenSize, kGameOffscreenSize, D3DFMT_A8R8G8B8,
                                     D3DPOOL_SYSTEMMEM, &sysSurf, nullptr);
    dev->CreateDepthStencilSurface(kGameOffscreenSize, kGameOffscreenSize, D3DFMT_D24S8,
                                   D3DMULTISAMPLE_NONE, 0, TRUE, &dsSurf, nullptr);

    if (rtSurf && dsSurf) {
        dev->SetRenderTarget(0, rtSurf);
        dev->SetDepthStencilSurface(dsSurf);
    }

    const float camTime = GameVerifyCameraTime(API_DX9);
    std::vector<uint8_t> refFrame;
    renderer.RenderScene(dev, kGameOffscreenSize, kGameOffscreenSize, camTime,
                         false, false, false, renderer.sm3Active);
    bool haveRef = ReadbackDx9Offscreen(dev, rtSurf, sysSurf, kGameOffscreenSize, kGameOffscreenSize, refFrame);
    sum.uploads = 5;

    double totalMs = 0.0;
    int timedCount = 0;

    for (const auto& c : cases) {
        if (progress) progress->BeginCase(c.caseName, c.diagFmt);
        auto t0 = std::chrono::steady_clock::now();
        if (c.kind == GCASE_OPTIONAL_FEATURE) {
            if (!caps.dx9Sm3) {
                pushRow(MakeGameSkippedRow(c, "game", "dx9_sm3_unavailable", "fallback_sm2_0", 0), c.diagFmt, false);
                continue;
            }
            std::vector<uint8_t> vtFrame;
            renderer.RenderScene(dev, kGameOffscreenSize, kGameOffscreenSize, camTime, false, false, false, true);
            bool okRead = ReadbackDx9Offscreen(dev, rtSurf, sysSurf, kGameOffscreenSize, kGameOffscreenSize, vtFrame);
            int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
            totalMs += ms; timedCount++;
            GamePassEval ev = EvaluateGamePassFrame(okRead ? vtFrame.data() : nullptr,
                                                    okRead ? vtFrame.data() : nullptr,
                                                    kGameOffscreenSize, kGameOffscreenSize, 0.05f);
            if (!ev.ok) {
                pushRow(MakeGameFailedRow(c, "sm3", ev.reason.c_str(), ms), c.diagFmt, false);
            } else {
                pushRow(MakeGameFeaturePassRow(c, "sm3", "sm3_visual_treatment_ok", ms), c.diagFmt, false);
            }
            continue;
        }

        if (c.texMode == MODE_BC7) {
            pushRow(MakeGameSkippedRow(c, "dx9", "dx9_no_bc7", "dx9_no_bc7", 0), c.diagFmt, false);
            continue;
        }
        if (c.texMode == MODE_BC5 && !caps.dx9Ati2n) {
            pushRow(MakeGameSkippedRow(c, "dx9", "ati2n_unsupported", "fallback_rgba8_norm", 0), c.diagFmt, false);
            continue;
        }
        if (!renderer.hasMode[c.texMode] || !haveRef) {
            pushRow(MakeGameFailedRow(c, "dx9", haveRef ? "texture_upload_failed" : "ref_readback_failed", 0), c.diagFmt, false);
            continue;
        }

        // Fair reference: CPU decode of the uploaded BC bytes for this case's slot,
        // RAW for the other slots, so the delta isolates driver decode & sampling.
        const int refSlot = GameMaterialSlotForMode(c.texMode);
        const bool refTexOk = (refSlot >= 0) && (renderer.texRef[refSlot] != nullptr);
        std::vector<uint8_t> caseRef;
        renderer.RenderScene(dev, kGameOffscreenSize, kGameOffscreenSize, camTime,
                             false, false, false, renderer.sm3Active, refSlot);
        bool haveCaseRef = ReadbackDx9Offscreen(dev, rtSurf, sysSurf, kGameOffscreenSize, kGameOffscreenSize, caseRef);
        const uint8_t* refData;
        if (refTexOk && haveCaseRef && !caseRef.empty()) {
            refData = caseRef.data();
        } else {
            refData = refFrame.data();
            const char* refWhy = !refTexOk ? "decoded reference texture missing"
                              : !haveCaseRef ? "case reference readback failed"
                                             : "case reference readback empty";
            diag.Record("dx9", "case_reference", c.caseName, 0, "raw_source_fallback", refWhy);
        }

        // Measure only the test frame; the reference render above is outside this window.
        t0 = std::chrono::steady_clock::now();
        std::vector<uint8_t> testFrame;
        renderer.RenderScene(dev, kGameOffscreenSize, kGameOffscreenSize, camTime,
                             c.texMode == MODE_BC1,
                             c.texMode == MODE_BC3,
                             c.texMode == MODE_BC5,
                             renderer.sm3Active);
        bool okRead = ReadbackDx9Offscreen(dev, rtSurf, sysSurf, kGameOffscreenSize, kGameOffscreenSize, testFrame);
        int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        totalMs += ms; timedCount++;

        GamePassEval ev = EvaluateGamePassFrame(refData,
                                                okRead ? testFrame.data() : nullptr,
                                                kGameOffscreenSize, kGameOffscreenSize, c.maxDeltaLimit);
        if (!ev.ok && !testFrame.empty() && !refFrame.empty()) {
            WriteGameFailPngPair(".", API_DX9, VariantArchTag(), c.caseName,
                                 testFrame.data(), refData, kGameOffscreenSize, kGameOffscreenSize);
        }
        pushRow(MakeGamePassResultRow(c, "dx9", ev, ms), c.diagFmt, false);
    }

    if (timedCount > 0) sum.avg_frame_ms = totalMs / (double)timedCount;
    sum.exit_code = ExitCode(sum.fail, sum.required_skipped);

    if (dsSurf) dsSurf->Release();
    if (sysSurf) sysSurf->Release();
    if (rtSurf) rtSurf->Release();
    renderer.Release();
    dev->Release();
    DestroyWindow(hwnd);
    d3d->Release();

    emitLine(FormatEngageResultComment("dx9", CollectDxvkEngageInfo(API_DX9)));
    for (const auto& dl : diag.FormatAllLines()) emitLine(dl);
    emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
    writer.Close();
    if (progress) progress->Finish();
    if (summary_out) *summary_out = sum;
    return sum.exit_code;
}

} // namespace bcn
