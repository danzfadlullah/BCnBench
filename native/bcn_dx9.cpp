// bcn_dx9.cpp — Direct3D 9 Capability Probe, Readback Verification & Child-HWND 3D Benchmark
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#include <d3d9.h>
#include <d3dcompiler.h>

#include "bcn_dx9.hpp"
#include "bcn_courtyard_verify.hpp"
#include "bcn_diag.hpp"
#include "bcn_dxvk_d3d9.hpp"
#include "bcn_dxvk_env.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"
#include "bcn_unified_report.hpp"
#include "bcdec.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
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
    if (CheckDx9TexFormat(d3d, adapterFmt, fmt, false, 0)) mask |= 0x01u; // TEX2D
    if (CheckDx9TexFormat(d3d, adapterFmt, fmt, true,  0)) mask |= 0x02u; // VOLTEX
    if (CheckDx9TexFormat(d3d, adapterFmt, fmt, false, D3DUSAGE_QUERY_SRGBREAD)) mask |= 0x04u; // SRGBREAD
    return mask;
}

static std::string Dx9BlobMsg(ID3DBlob* b) {
    if (!b || !b->GetBufferPointer() || b->GetBufferSize() == 0) return "";
    return std::string(static_cast<const char*>(b->GetBufferPointer()), b->GetBufferSize());
}

static bool CreateDx9DeviceOnHwnd(IDirect3D9* d3d, HWND hWnd, UINT w, UINT h, bool enableDepth,
                                  IDirect3DDevice9** outDev, D3DDISPLAYMODE* outDisp = nullptr,
                                  HRESULT* outHr = nullptr, int presentInterval = 0) {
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
    pp.PresentationInterval = (presentInterval != 0) ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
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

static void WriteDx9TextFile(const char* path, const std::string& text) {
    if (!path || path[0] == '\0') return;
    HANDLE hf = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hf, text.data(), (DWORD)text.size(), &written, nullptr);
        FlushFileBuffers(hf);
        CloseHandle(hf);
    }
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
        "API        : %s\r\n"
        "Adapter    : %s\r\n"
        "Driver Ver : %s\r\n"
        "Vendor/Dev : 0x%04X / 0x%04X\r\n"
        "ShaderCaps : VS %d.%d (0x%08X) / PS %d.%d (0x%08X)\r\n"
        "TexMem     : ~%llu MB\r\n",
        VariantAppTitle(),
        det,
        gpuName.c_str(),
        driverVersion.c_str(),
        vendorId, deviceId,
        vsMaj, vsMin, (unsigned)caps.VertexShaderVersion,
        psMaj, psMin, (unsigned)caps.PixelShaderVersion,
        vramMB);
    rep += hdrBuf;

    auto rtOk = [&](D3DFORMAT rtf) -> bool {
        return SUCCEEDED(d3d->CheckDeviceFormat(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, dm.Format,
                                                D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE, rtf));
    };
    char rtBuf[256];
    std::snprintf(rtBuf, sizeof(rtBuf),
        "RT Support : A32B32G32R32F=%s | A16B16G16R16F=%s | A8R8G8B8=%s\r\n\r\n"
        "Format       | Mask      | Flags (CheckDeviceFormat)\r\n"
        "-------------+-----------+--------------------------\r\n",
        rtOk(D3DFMT_A32B32G32R32F) ? "YES" : "NO",
        rtOk(D3DFMT_A16B16G16R16F) ? "YES" : "NO",
        rtOk(D3DFMT_A8R8G8B8) ? "YES" : "NO");
    rep += rtBuf;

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
            e.name, lbl,
            (mask & 0x01u) ? 1 : 0,
            (mask & 0x02u) ? 1 : 0,
            (mask & 0x04u) ? 1 : 0);
        rep += lineBuf;
    }

    if (out) {
        out->fmtSupported[DIAG_BC6H] = false;
        out->fmtSupported[DIAG_BC7] = false;
        out->fmtApiInapplicable[DIAG_BC6H] = true;
        out->fmtApiInapplicable[DIAG_BC7] = true;
        out->fmtMask[DIAG_BC6H] = 0;
        out->fmtMask[DIAG_BC7] = 0;
        out->fmtCapsLabel[DIAG_BC6H] = "N/A (DX9)";
        out->fmtCapsLabel[DIAG_BC7] = "N/A (DX9)";
    }
    rep += "BC6H (HDR)   | N/A (DX9) | Not exposed in Direct3D 9\r\n";
    rep += "BC7 (BPTC)   | N/A (DX9) | Not exposed in Direct3D 9\r\n";
    rep += "\r\nLegend: 0x01=TEX2D (D3DRTYPE_TEXTURE), 0x02=VOLTEX (D3DRTYPE_VOLUMETEXTURE), 0x04=SRGBREAD (D3DUSAGE_QUERY_SRGBREAD)\r\n";
    Dx9DxvkProbe dxvkProbe{};
    ProbeDx9DxvkCapabilities(d3d, dm.Format, &dxvkProbe);
    rep += FormatDx9DxvkCapsSection(dxvkProbe);
    if (out) {
        out->capsClipboardReport = rep;
        out->available = true;
    }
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
    HRESULT capHr = d3d->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps);
    if (FAILED(capHr)) {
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
// Direct3D 9 Readback Verification Harness
// =========================================================================

static const char* kDx9VerifyVsHlsl = R"(
float4 texParam : register(c0); // xy = texSize

struct VSIn {
    float2 pos : POSITION0;
    float2 uv  : TEXCOORD0;
};

struct VSOut {
    float4 pos : POSITION0;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(VSIn input) {
    VSOut o;
    // Direct3D 9 pixel-center adjustment: shift clip-space by (-1/w, +1/h)
    float2 adj = float2(-1.0f / max(1.0f, texParam.x), 1.0f / max(1.0f, texParam.y));
    o.pos = float4(input.pos + adj, 0.0f, 1.0f);
    o.uv = input.uv;
    return o;
}
)";

static const char* kDx9VerifyPs2dHlsl = R"(
float4 chanParam : register(c1); // x = 0: passthrough, 1: BC4 (r,r,r,1), 2: BC5 (g,r,0,1) ATI2-swapped
sampler2D s2d : register(s0);

struct VSOut {
    float4 pos : POSITION0;
    float2 uv  : TEXCOORD0;
};

float4 PSMain(VSOut input) : COLOR0 {
    float4 s = tex2D(s2d, input.uv);
    return (chanParam.x > 1.5f) ? float4(s.g, s.r, 0.0f, 1.0f)
         : ((chanParam.x > 0.5f) ? float4(s.r, s.r, s.r, 1.0f) : s);
}
)";

static const char* kDx9VerifyPs3dHlsl = R"(
float4 texParam : register(c0); // w = sliceW
float4 chanParam : register(c1); // x = 0: passthrough, 1: BC4 (r,r,r,1), 2: BC5 (g,r,0,1) ATI2-swapped
sampler3D s3d : register(s1);

struct VSOut {
    float4 pos : POSITION0;
    float2 uv  : TEXCOORD0;
};

float4 PSMain(VSOut input) : COLOR0 {
    float4 s = tex3D(s3d, float3(input.uv, texParam.w));
    return (chanParam.x > 1.5f) ? float4(s.g, s.r, 0.0f, 1.0f)
         : ((chanParam.x > 0.5f) ? float4(s.r, s.r, s.r, 1.0f) : s);
}
)";

static double Dx9NowMs() {
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static uint32_t Dx9Fnv1aUpdate(uint32_t h, const void* data, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t Dx9Fnv1aStr(uint32_t h, const char* s) {
    return s ? Dx9Fnv1aUpdate(h, s, std::strlen(s)) : h;
}

static D3DFORMAT MapDx9Format(Fmt fmt) {
    switch (fmt) {
        case FMT_BC1:  return D3DFMT_DXT1;
        case FMT_BC2:  return D3DFMT_DXT3;
        case FMT_BC3:  return D3DFMT_DXT5;
        case FMT_BC4U: return D3DFMT_ATI1;
        case FMT_BC5U: return D3DFMT_ATI2;
        default:       return D3DFMT_UNKNOWN;
    }
}

static const char* Dx9VkeName(Fmt fmt, bool srgb) {
    switch (fmt) {
        case FMT_BC1:  return srgb ? "BC1_RGBA_SRGB_BLOCK" : "BC1_RGBA_UNORM_BLOCK";
        case FMT_BC2:  return srgb ? "BC2_SRGB_BLOCK" : "BC2_UNORM_BLOCK";
        case FMT_BC3:  return srgb ? "BC3_SRGB_BLOCK" : "BC3_UNORM_BLOCK";
        case FMT_BC4U: return "BC4_UNORM_BLOCK";
        case FMT_BC4S: return "BC4_SNORM_BLOCK";
        case FMT_BC5U: return "BC5_UNORM_BLOCK";
        case FMT_BC5S: return "BC5_SNORM_BLOCK";
        case FMT_BC6HU:return "BC6H_UFLOAT_BLOCK";
        case FMT_BC6HS:return "BC6H_SFLOAT_BLOCK";
        case FMT_BC7:  return srgb ? "BC7_SRGB_BLOCK" : "BC7_UNORM_BLOCK";
        default:       return "UNKNOWN";
    }
}

static TexMode Dx9FmtToTexMode(Fmt fmt) {
    switch (fmt) {
        case FMT_BC1:  return MODE_BC1;
        case FMT_BC2:  return MODE_BC2;
        case FMT_BC3:  return MODE_BC3;
        case FMT_BC4U: return MODE_BC4;
        case FMT_BC5U: return MODE_BC5;
        default:       return MODE_BC1;
    }
}

static unsigned Dx9CaseChannels(Fmt fmt) {
    switch (fmt) {
        case FMT_BC4U: return ChannelsR();
        case FMT_BC5U: return ChannelsRG();
        case FMT_BC2:
        case FMT_BC3:  return ChannelsRGBA();
        default:       return ChannelsRGB();
    }
}

static int Dx9ChanNormMode(Fmt fmt) {
    if (fmt == FMT_BC4U || fmt == FMT_BC4S) return 1;
    if (fmt == FMT_BC5U || fmt == FMT_BC5S) return 2;
    return 0;
}

static float Dx9HalfToFloat(uint16_t hbits) {
    uint32_t s = ((uint32_t)(hbits & 0x8000u)) << 16;
    uint32_t e = (hbits >> 10) & 0x1Fu;
    uint32_t m = hbits & 0x3FFu;
    uint32_t f = 0;
    if (e == 0) {
        if (m == 0) f = s;
        else {
            e = 1;
            while ((m & 0x400u) == 0) { m <<= 1; e--; }
            m &= 0x3FFu;
            f = s | ((e + (127 - 15)) << 23) | (m << 13);
        }
    } else if (e == 31) {
        f = s | 0x7F800000u | (m << 13);
    } else {
        f = s | ((e + (127 - 15)) << 23) | (m << 13);
    }
    float res = 0.0f;
    std::memcpy(&res, &f, sizeof(res));
    return res;
}

struct Dx9QuadVert {
    float x, y;
    float u, v;
};

struct Dx9VerifyPipe {
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9* ps2d = nullptr;
    IDirect3DPixelShader9* ps3d = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    D3DFORMAT rtFmt = D3DFMT_A8R8G8B8;
    bool rtUnsupported = false;

    ~Dx9VerifyPipe() {
        if (decl) decl->Release();
        if (ps3d) ps3d->Release();
        if (ps2d) ps2d->Release();
        if (vs) vs->Release();
    }

    bool Init(IDirect3D9* d3d, IDirect3DDevice9* dev, D3DFORMAT adapterFmt, RenderTargetPref rtPref, ShaderDiagLog* diag) {
        D3DCAPS9 caps{};
        dev->GetDeviceCaps(&caps);
        int vsMaj = D3DSHADER_VERSION_MAJOR(caps.VertexShaderVersion);
        int vsMin = D3DSHADER_VERSION_MINOR(caps.VertexShaderVersion);
        int psMaj = D3DSHADER_VERSION_MAJOR(caps.PixelShaderVersion);
        int psMin = D3DSHADER_VERSION_MINOR(caps.PixelShaderVersion);
        char capsBuf[64];
        std::snprintf(capsBuf, sizeof(capsBuf), "vs=%d.%d,ps=%d.%d", vsMaj, vsMin, psMaj, psMin);
        std::string capsStr(capsBuf);

        auto rec = [&](const char* stage, const char* target, HRESULT hr, const std::string& msg) {
            if (diag) diag->Record("dx9", stage, target, (uint32_t)hr, capsStr, msg);
        };

        PFN_D3DCompile9 pCompile = LoadD3DCompile9();
        if (!pCompile) {
            rec("d3dcompiler_load", "D3DCompile", (HRESULT)E_FAIL, "d3dcompiler dll or D3DCompile missing");
            return false;
        }

        const char* vsTarget = (vsMaj >= 3) ? "vs_3_0" : "vs_2_0";
        const char* psTarget = (psMaj >= 3) ? "ps_3_0" : "ps_2_0";

        ID3DBlob* vsBlob = nullptr;
        ID3DBlob* ps2dBlob = nullptr;
        ID3DBlob* errBlob = nullptr;
        HRESULT hrVsComp = pCompile(kDx9VerifyVsHlsl, std::strlen(kDx9VerifyVsHlsl), nullptr, nullptr, nullptr,
                                    "VSMain", vsTarget, 0, 0, &vsBlob, &errBlob);
        rec("compile_vs", vsTarget, hrVsComp, Dx9BlobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }
        if (FAILED(hrVsComp) || !vsBlob) {
            if (vsBlob) vsBlob->Release();
            return false;
        }

        HRESULT hrPs2dComp = pCompile(kDx9VerifyPs2dHlsl, std::strlen(kDx9VerifyPs2dHlsl), nullptr, nullptr, nullptr,
                                      "PSMain", psTarget, 0, 0, &ps2dBlob, &errBlob);
        rec("compile_ps2d", psTarget, hrPs2dComp, Dx9BlobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }
        if (FAILED(hrPs2dComp) || !ps2dBlob) {
            vsBlob->Release();
            if (ps2dBlob) ps2dBlob->Release();
            return false;
        }

        HRESULT hr1 = dev->CreateVertexShader(reinterpret_cast<const DWORD*>(vsBlob->GetBufferPointer()), &vs);
        rec("create_vs", vsTarget, hr1, FAILED(hr1) ? "CreateVertexShader failed" : "");
        HRESULT hr2 = dev->CreatePixelShader(reinterpret_cast<const DWORD*>(ps2dBlob->GetBufferPointer()), &ps2d);
        rec("create_ps2d", psTarget, hr2, FAILED(hr2) ? "CreatePixelShader(2D) failed" : "");
        vsBlob->Release();
        ps2dBlob->Release();
        if (FAILED(hr1) || FAILED(hr2) || !vs || !ps2d) return false;

        // 3D PS is compiled separately & non-fatally so tex3D failures never block 2D BC1-BC5 verification
        ID3DBlob* ps3dBlob = nullptr;
        HRESULT hrPs3dComp = pCompile(kDx9VerifyPs3dHlsl, std::strlen(kDx9VerifyPs3dHlsl), nullptr, nullptr, nullptr,
                                      "PSMain", psTarget, 0, 0, &ps3dBlob, &errBlob);
        rec("compile_ps3d", psTarget, hrPs3dComp, Dx9BlobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }
        if (SUCCEEDED(hrPs3dComp) && ps3dBlob) {
            HRESULT hr3 = dev->CreatePixelShader(reinterpret_cast<const DWORD*>(ps3dBlob->GetBufferPointer()), &ps3d);
            rec("create_ps3d", psTarget, hr3, FAILED(hr3) ? "CreatePixelShader(3D) failed" : "");
            ps3dBlob->Release();
            if (FAILED(hr3) && ps3d) { ps3d->Release(); ps3d = nullptr; }
        } else if (ps3dBlob) {
            ps3dBlob->Release();
        }

        D3DVERTEXELEMENT9 elems[] = {
            { 0, 0,  D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 8,  D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
            D3DDECL_END()
        };
        HRESULT hrDecl = dev->CreateVertexDeclaration(elems, &decl);
        rec("create_vdecl", "pos2_uv2", hrDecl, FAILED(hrDecl) ? "CreateVertexDeclaration failed" : "");
        if (FAILED(hrDecl) || !decl) return false;

        auto tryRt = [&](D3DFORMAT f) -> bool {
            return SUCCEEDED(d3d->CheckDeviceFormat(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, adapterFmt,
                                                    D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE, f));
        };
        if (rtPref == RT_AUTO) {
            if (tryRt(D3DFMT_A32B32G32R32F)) {
                rtFmt = D3DFMT_A32B32G32R32F;
                rec("rt_probe", "A32B32G32R32F", S_OK, "");
            } else if (tryRt(D3DFMT_A16B16G16R16F)) {
                rtFmt = D3DFMT_A16B16G16R16F;
                rec("rt_probe", "A16B16G16R16F", S_OK, "");
            } else if (tryRt(D3DFMT_A8R8G8B8)) {
                rtFmt = D3DFMT_A8R8G8B8;
                rec("rt_probe", "A8R8G8B8", S_OK, "");
            } else {
                rtUnsupported = true;
                rec("rt_probe", "auto", (HRESULT)D3DERR_NOTAVAILABLE, "no supported DX9 RT format");
                return false;
            }
        } else {
            D3DFORMAT wanted = D3DFMT_A32B32G32R32F;
            const char* wantedName = "A32B32G32R32F";
            if (rtPref == RT_F16) { wanted = D3DFMT_A16B16G16R16F; wantedName = "A16B16G16R16F"; }
            else if (rtPref == RT_B8) { wanted = D3DFMT_A8R8G8B8; wantedName = "A8R8G8B8"; }

            if (!tryRt(wanted)) {
                rtUnsupported = true;
                rec("rt_select", wantedName, (HRESULT)D3DERR_NOTAVAILABLE, "explicit RT format rejected (no silent fallback)");
                return false;
            }
            rtFmt = wanted;
            rec("rt_select", wantedName, S_OK, "");
        }
        return true;
    }
};

static bool Dx9RenderAndReadback(IDirect3DDevice9* dev, Dx9VerifyPipe& pipe,
                                 IDirect3DBaseTexture9* tex, bool is3D, float sliceW,
                                 bool srgbSample, UINT maxMipLevel,
                                 int w, int h, bool doReadback,
                                 std::vector<float>* outRgba,
                                 int chanNormMode = 0) {
    IDirect3DPixelShader9* activePs = is3D ? pipe.ps3d : pipe.ps2d;
    if (!pipe.vs || !activePs) return false;

    IDirect3DSurface9* rtSurf = nullptr;
    if (FAILED(dev->CreateRenderTarget((UINT)w, (UINT)h, pipe.rtFmt,
                                       D3DMULTISAMPLE_NONE, 0, FALSE, &rtSurf, nullptr))) {
        return false;
    }

    IDirect3DSurface9* prevRt = nullptr;
    dev->GetRenderTarget(0, &prevRt);
    dev->SetRenderTarget(0, rtSurf);

    D3DVIEWPORT9 vp{ 0, 0, (DWORD)w, (DWORD)h, 0.0f, 1.0f };
    dev->SetViewport(&vp);
    dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0x00000000u, 1.0f, 0);

    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);

    const UINT slot = is3D ? 1u : 0u;
    dev->SetTexture(0, is3D ? nullptr : tex);
    dev->SetTexture(1, is3D ? tex : nullptr);
    dev->SetSamplerState(slot, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(slot, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(slot, D3DSAMP_MIPFILTER, maxMipLevel > 0 ? D3DTEXF_POINT : D3DTEXF_NONE);
    dev->SetSamplerState(slot, D3DSAMP_MAXMIPLEVEL, maxMipLevel);
    dev->SetSamplerState(slot, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(slot, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(slot, D3DSAMP_ADDRESSW, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(slot, D3DSAMP_SRGBTEXTURE, srgbSample ? TRUE : FALSE);

    float c0[4] = { (float)w, (float)h, is3D ? 2.0f : 0.0f, sliceW };
    float c1[4] = { (float)chanNormMode, 0.0f, 0.0f, 0.0f };
    dev->SetVertexShaderConstantF(0, c0, 1);
    dev->SetPixelShaderConstantF(0, c0, 1);
    dev->SetPixelShaderConstantF(1, c1, 1);
    dev->SetVertexDeclaration(pipe.decl);
    dev->SetVertexShader(pipe.vs);
    dev->SetPixelShader(activePs);

    const Dx9QuadVert quad[4] = {
        { -1.0f,  1.0f, 0.0f, 0.0f },
        {  1.0f,  1.0f, 1.0f, 0.0f },
        { -1.0f, -1.0f, 0.0f, 1.0f },
        {  1.0f, -1.0f, 1.0f, 1.0f },
    };

    dev->BeginScene();
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Dx9QuadVert));
    dev->EndScene();

    dev->SetTexture(0, nullptr);
    dev->SetTexture(1, nullptr);
    if (prevRt) {
        dev->SetRenderTarget(0, prevRt);
        prevRt->Release();
    }

    if (!doReadback) {
        rtSurf->Release();
        return true;
    }

    IDirect3DSurface9* sysSurf = nullptr;
    if (FAILED(dev->CreateOffscreenPlainSurface((UINT)w, (UINT)h, pipe.rtFmt, D3DPOOL_SYSTEMMEM, &sysSurf, nullptr))) {
        rtSurf->Release();
        return false;
    }
    bool ok = false;
    if (SUCCEEDED(dev->GetRenderTargetData(rtSurf, sysSurf))) {
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(sysSurf->LockRect(&lr, nullptr, D3DLOCK_READONLY)) && lr.pBits) {
            outRgba->resize((size_t)w * (size_t)h * 4);
            const uint8_t* srcBase = static_cast<const uint8_t*>(lr.pBits);
            if (pipe.rtFmt == D3DFMT_A32B32G32R32F) {
                for (int y = 0; y < h; y++) {
                    const float* row = reinterpret_cast<const float*>(srcBase + (size_t)y * lr.Pitch);
                    std::memcpy(outRgba->data() + (size_t)y * (size_t)w * 4, row, (size_t)w * 4 * sizeof(float));
                }
            } else if (pipe.rtFmt == D3DFMT_A16B16G16R16F) {
                for (int y = 0; y < h; y++) {
                    const uint16_t* row = reinterpret_cast<const uint16_t*>(srcBase + (size_t)y * lr.Pitch);
                    float* dst = outRgba->data() + (size_t)y * (size_t)w * 4;
                    for (int x = 0; x < w * 4; x++) dst[x] = Dx9HalfToFloat(row[x]);
                }
            } else {
                // D3DFMT_A8R8G8B8: BGRA byte order in memory
                for (int y = 0; y < h; y++) {
                    const uint8_t* row = srcBase + (size_t)y * lr.Pitch;
                    float* dst = outRgba->data() + (size_t)y * (size_t)w * 4;
                    for (int x = 0; x < w; x++) {
                        dst[x * 4 + 0] = row[x * 4 + 2] / 255.0f;
                        dst[x * 4 + 1] = row[x * 4 + 1] / 255.0f;
                        dst[x * 4 + 2] = row[x * 4 + 0] / 255.0f;
                        dst[x * 4 + 3] = row[x * 4 + 3] / 255.0f;
                    }
                }
            }
            sysSurf->UnlockRect();
            ok = true;
        }
    }

    sysSurf->Release();
    rtSurf->Release();
    return ok;
}

static bool UploadDx9Tex2DMip(IDirect3DTexture9* tex, UINT level, const uint8_t* blocks,
                              int tightPitch, int by,
                              int* outLockPitch = nullptr, int* outPitchStatus = nullptr) {
    D3DLOCKED_RECT lr{};
    if (FAILED(tex->LockRect(level, &lr, nullptr, 0)) || !lr.pBits) return false;
    if (outLockPitch) *outLockPitch = lr.Pitch;
    if (lr.Pitch <= 0) {
        if (outPitchStatus) *outPitchStatus = 2;
        tex->UnlockRect(level);
        return false;
    }
    uint8_t* dst = static_cast<uint8_t*>(lr.pBits);
    if (lr.Pitch >= tightPitch) {
        if (outPitchStatus) *outPitchStatus = 0;
        for (int r = 0; r < by; r++) {
            std::memcpy(dst + (size_t)r * lr.Pitch, blocks + (size_t)r * tightPitch, (size_t)tightPitch);
        }
    } else if (lr.Pitch > 0 && tightPitch % lr.Pitch == 0 && by > 1) {
        if (outPitchStatus) *outPitchStatus = 1;
        std::memcpy(dst, blocks, (size_t)by * (size_t)tightPitch);
    } else {
        if (outPitchStatus) *outPitchStatus = 2;
        const size_t copyBytes = (size_t)std::min(tightPitch, lr.Pitch);
        for (int r = 0; r < by; r++) {
            std::memcpy(dst + (size_t)r * lr.Pitch, blocks + (size_t)r * tightPitch, copyBytes);
        }
    }
    tex->UnlockRect(level);
    return true;
}

static void RunDx9CourtyardValidation(IDirect3D9* d3d, IDirect3DDevice9* dev, D3DFORMAT adapterFmt,
                                      const Options& opt, uint32_t* contentHash, int* totalUploads,
                                      std::function<void(ResultRow, bool)> recordRow,
                                      VerifyProgressTracker* progress);

int RunVerificationDx9(const Options& opt, const char* out_path,
                       VerifySummary* summary_out,
                       VerifyProgressTracker* progress) {
    const bool ownsProgress = (progress && progress->Snapshot().state != VERIFY_RUNNING);
    if (ownsProgress) {
        int estTotal = 0;
        int estFmt[DIAG_COUNT]{};
        EstimateVerificationTotals(opt, API_DX9, &estTotal, estFmt);
        progress->Start(0, "DX9", estTotal, estFmt);
    }
    if (progress) progress->SetActiveLabel("dx9_init", "probe");

    // Configure DXVK logs and opt-in DXVK_CONFIG BEFORE first D3D9 device creation (Decision 4 & 6)
    PrepareDxvkVerifyEnvironment(opt, API_DX9);

    IncrementalResultWriter writer;
    writer.Open(out_path);
    auto emitLine = [&](const std::string& s) {
        writer.WriteLine(s);
        OutputDebugStringA((s + "\n").c_str());
    };

    ShaderDiagLog diag;
    uint32_t contentHash = 2166136261u;
    int passCount = 0;
    int failCount = 0;
    int skippedCount = 0;
    int requiredSkippedCount = 0;
    int infoSkippedCount = 0;
    int notRunCount = 0;
    int limitedCount = 0;
    int totalUploads = 0;
    FormatDiagStats perFmt[DIAG_COUNT]{};

    auto mapDiagFamily = [](const std::string& fmtStr) -> int {
        if (fmtStr.rfind("BC1", 0) == 0) return DIAG_BC1;
        if (fmtStr.rfind("BC2", 0) == 0) return DIAG_BC2;
        if (fmtStr.rfind("BC3", 0) == 0) return DIAG_BC3;
        if (fmtStr.rfind("BC4", 0) == 0) return DIAG_BC4;
        if (fmtStr.rfind("BC5", 0) == 0) return DIAG_BC5;
        if (fmtStr.rfind("BC6H", 0) == 0) return DIAG_BC6H;
        if (fmtStr.rfind("BC7", 0) == 0) return DIAG_BC7;
        return -1;
    };

    auto recordRow = [&](ResultRow r, bool requiredIfSkipped) {
        if (progress && progress->TakeAbortRequest()) {
            r.skipped = true;
            r.reason = "stall_timeout_60s";
        }
        emitLine(FormatResult(r));
        if (r.not_run) {
            notRunCount++;
            if (progress) progress->RecordCaseResult(r.case_name, -1, false, false, false, true);
            return;
        }
        int df = mapDiagFamily(r.fmt);
        if (df >= 0 && df < DIAG_COUNT) {
            perFmt[df].total++;
            if (!r.skipped) {
                if (r.max_delta > perFmt[df].max_delta) perFmt[df].max_delta = r.max_delta;
                if (r.limit > perFmt[df].limit) perFmt[df].limit = r.limit;
            }
        }
        if (r.skipped) {
            skippedCount++;
            if (requiredIfSkipped) requiredSkippedCount++;
            else infoSkippedCount++;
            if (df >= 0 && df < DIAG_COUNT) perFmt[df].skipped++;
            if (progress) progress->RecordCaseResult(r.case_name, df, false, false, true, false);
        } else {
            bool ok = (r.max_delta <= r.limit && r.reason.empty());
            if (ok) {
                passCount++;
                if (df >= 0 && df < DIAG_COUNT) perFmt[df].pass++;
            } else {
                failCount++;
                if (df >= 0 && df < DIAG_COUNT) perFmt[df].fail++;
            }
            if (progress) progress->RecordCaseResult(r.case_name, df, ok, !ok, false, false);
        }
        if (r.known_limitation || r.forced) limitedCount++;
    };

    bool headerEmitted = false;
    auto emitHeader = [&](const std::string& adpName) {
        if (headerEmitted) return;
        headerEmitted = true;
        char hdr[512];
        std::snprintf(hdr, sizeof(hdr),
            "%s 1.0.0 api=dx9 arch=%s adapter=%s mode=%s rt=%s%s%s%s%s%s",
            VariantAppTitle(),
            VariantArchTag(),
            adpName.c_str(),
            opt.quick ? "quick" : "full",
            RtPrefName(opt.rt_pref),
            opt.legacy ? " legacy=1" : "",
            opt.force_bc ? " force_bc=1" : "",
            opt.dump_png ? " dump_png=1" : "",
            opt.heavy ? " heavy=1" : "",
            opt.sim.empty() ? "" : (std::string(" sim=") + opt.sim).c_str());
        emitLine(hdr);
    };

    auto failExit = [&](const char* reason, const std::string& adpName) -> int {
        WriteDx9TextFile(VariantCapsFilename(API_DX9),
            std::string("Direct3D 9 unavailable (") + (reason ? reason : "unknown") + ")\r\n");
        emitHeader(adpName);
        AppendDx9DeviceUnavailableRows(opt, recordRow);
        emitLine(FormatEngageResultComment("dx9", CollectDxvkEngageInfo(API_DX9)));
        for (const auto& dl : diag.FormatAllLines()) {
            emitLine(dl);
        }
        emitLine(std::string("# error=") + reason);
        int effReqSkip = std::max(1, requiredSkippedCount);
        emitLine(FormatSummary(passCount, failCount, skippedCount, limitedCount,
                               totalUploads, effReqSkip));
        writer.Close();
        if (progress) progress->Finish();
        int ec = ExitCode(failCount, effReqSkip);
        if (summary_out) {
            *summary_out = VerifySummary{
                passCount, failCount, skippedCount, effReqSkip,
                limitedCount, totalUploads, ec, {}, notRunCount, infoSkippedCount
            };
            for (int i = 0; i < DIAG_COUNT; i++) summary_out->per_format[i] = perFmt[i];
        }
        return ec;
    };

    PFN_Direct3DCreate9 pCreate9 = LoadD3D9Create();
    if (!pCreate9) {
        diag.Record("dx9", "d3d9_load", "d3d9.dll", (uint32_t)HRESULT_FROM_WIN32(GetLastError()), "none", "LoadLibrary(d3d9.dll) failed");
        return failExit("d3d9_dll_missing", "Unknown D3D9 Adapter");
    }
    IDirect3D9* d3d = pCreate9(D3D_SDK_VERSION);
    if (!d3d) {
        diag.Record("dx9", "d3d9_create", "D3D_SDK_VERSION", (uint32_t)E_FAIL, "none", "Direct3DCreate9 returned null");
        return failExit("Direct3DCreate9_failed", "Unknown D3D9 Adapter");
    }

    std::string adapterName = "Unknown D3D9 Adapter";
    D3DADAPTER_IDENTIFIER9 ident{};
    bool hasIdent = SUCCEEDED(d3d->GetAdapterIdentifier(D3DADAPTER_DEFAULT, 0, &ident));
    if (hasIdent && ident.Description[0]) {
        adapterName = ident.Description;
    }

    HWND dummy = CreateHiddenDx9Window();
    IDirect3DDevice9* dev = nullptr;
    D3DDISPLAYMODE dm{};
    HRESULT devHr = S_OK;
    if (!dummy || !CreateDx9DeviceOnHwnd(d3d, dummy, 64, 64, false, &dev, &dm, &devHr)) {
        diag.Record("dx9", "create_device", "HAL", (uint32_t)devHr, "none",
                    !dummy ? "CreateWindowA failed" : "IDirect3D9::CreateDevice failed");
        if (dummy) DestroyWindow(dummy);
        d3d->Release();
        return failExit("d3d9_create_device_failed", adapterName);
    }

    emitHeader(adapterName);
    WriteDx9TextFile(VariantCapsFilename(API_DX9),
        BuildDx9CapsReport(d3d, dev, dm, hasIdent ? &ident : nullptr, nullptr));

    Dx9VerifyPipe pipe;
    if (opt.sim.empty()) {
        if (!pipe.Init(d3d, dev, dm.Format, opt.rt_pref, &diag)) {
            dev->Release();
            DestroyWindow(dummy);
            d3d->Release();
            return failExit(pipe.rtUnsupported ? "rt_format_unsupported" : "d3d9_shader_init_failed", adapterName);
        }
    }

    auto computeRangeAndDelta = [](const float* rgba, int w, int h, unsigned chans, const RefImage& ref,
                                   float* rawMinOut, float* rawMaxOut,
                                   SplitDelta* splitOut = nullptr) -> float {
        float mn = 1e30f, mx = -1e30f;
        for (int i = 0; i < w * h; i++) {
            for (int c = 0; c < 4; c++) {
                if ((chans & (1u << c)) == 0) continue;
                float v = rgba[i * 4 + c];
                if (std::isfinite(v)) {
                    mn = std::min(mn, v);
                    mx = std::max(mx, v);
                }
            }
        }
        if (mn <= mx) {
            *rawMinOut = std::min(*rawMinOut, mn);
            *rawMaxOut = std::max(*rawMaxOut, mx);
        }
        auto maxCh = [&](const Delta& d) -> float {
            float wmax = 0.0f;
            for (int c = 0; c < 4; c++) {
                if ((chans & (1u << c)) != 0) wmax = std::max(wmax, d.max_v[c]);
            }
            return wmax;
        };
        if (splitOut) {
            *splitOut = ComputeSplitDelta(rgba, w, h, w * 4, ref, chans, SNORM_NONE);
            return maxCh(splitOut->full);
        }
        Delta d = ComputeDelta(rgba, w, h, w * 4, ref, chans, SNORM_NONE);
        return maxCh(d);
    };

    const auto& cases = opt.sim.empty() ? VerificationCases(opt) : std::vector<VerifyCase>{};
    for (const auto& vc : cases) {
        if (progress) progress->BeginCase(vc.name, DiagFamilyFromFmt(vc.fmt));
        contentHash = Dx9Fnv1aStr(contentHash, vc.name);
        ResultRow row{};
        row.case_name = vc.name;
        row.fmt = std::string(FmtName(vc.fmt)) + (vc.srgb ? "_SRGB" :
                  ((vc.fmt == FMT_BC1 || vc.fmt == FMT_BC2 || vc.fmt == FMT_BC3 || vc.fmt == FMT_BC7) ? "_UNORM" : ""));
        row.vke = Dx9VkeName(vc.fmt, vc.srgb);
        row.w = vc.w;
        row.h = vc.h;
        row.mips = vc.mips;
        row.layers = vc.layers;
        row.mode = opt.quick ? "visual" : "shader";
        row.limit = CaseThreshold(vc.fmt, vc.w, vc.h, vc.srgb);
        if (vc.fmt == FMT_BC1 && vc.mips > 1) {
            for (int m = 0; m < vc.mips; m++) {
                int mw = std::max(1, vc.w >> m);
                int mh = std::max(1, vc.h >> m);
                row.limit = std::max(row.limit, CaseThreshold(vc.fmt, mw, mh, vc.srgb));
            }
        }
        if (vc.mips > 1)
            row.limit = std::max(row.limit, 12.0f / 255.0f);

        if (vc.subrect_skipped) {
            row.skipped = true;
            row.reason = "d3d9_no_subrect_update";
            recordRow(row, false);
            continue;
        }
        if (vc.layers > 1) {
            row.skipped = true;
            row.reason = "dx9_no_tex2d_array";
            recordRow(row, false);
            continue;
        }

        D3DFORMAT d3dFmt = MapDx9Format(vc.fmt);
        if (d3dFmt == D3DFMT_UNKNOWN) {
            row.skipped = true;
            row.reason = "dx9_unsupported_format";
            recordRow(row, false);
            continue;
        }

        bool is3D = (vc.depth > 1);
        bool capOk = CheckDx9TexFormat(d3d, dm.Format, d3dFmt, is3D);
        if (!capOk && !opt.force_bc) {
            row.skipped = true;
            row.reason = is3D ? "dx9_volume_bcn_unsupported" : "format_unsupported";
            recordRow(row, !is3D);
            continue;
        }
        if (!capOk) {
            row.forced = true;
        }

        double t0 = Dx9NowMs();
        int blockBytes = FmtBlockBytes(vc.fmt);
        float worstDelta = 0.0f;
        int worstMip = -1;
        float globalRawMin = 1e30f;
        float globalRawMax = -1e30f;
        std::string extraNote = row.forced ? "forced_cap_bypass" : "";
        std::string extraReason;
        bool dumpedThisRow = false;
        auto appendNote = [&](const std::string& tok) {
            if (tok.empty()) return;
            if (!extraNote.empty()) extraNote += ",";
            extraNote += tok;
        };
        auto maybeDumpRowPng = [&](const float* gpuPtr, const RefImage& refImg, int dw, int dh,
                                   bool gpuSigned, bool refSigned) {
            if (!opt.dump_png || dumpedThisRow || !gpuPtr) return;
            CreateDirectoryA("BCnBench_Dumps", nullptr);
            std::string prefix = WriteFailPngPair(
                "dx9", VariantArchTag(), row.case_name,
                gpuPtr, refImg.rgba.data(), dw, dh, gpuSigned, refSigned);
            if (!prefix.empty()) {
                dumpedThisRow = true;
                appendNote(std::string("dump=") + prefix);
            }
        };

        if (is3D) {
            if (!pipe.ps3d) {
                row.skipped = true;
                row.reason = "dx9_ps3d_unavailable";
                recordRow(row, false);
                continue;
            }
            IDirect3DVolumeTexture9* vtex = nullptr;
            if (FAILED(dev->CreateVolumeTexture((UINT)vc.w, (UINT)vc.h, (UINT)vc.depth, 1, 0,
                                                d3dFmt, D3DPOOL_MANAGED, &vtex, nullptr))) {
                if (row.forced) {
                    row.reason = "dx9_create_voltex_failed";
                    row.note = extraNote;
                    row.max_delta = 1.0f;
                    row.ms = (int)(Dx9NowMs() - t0);
                } else {
                    row.skipped = true;
                    row.reason = "dx9_create_voltex_failed";
                }
                recordRow(row, false);
                continue;
            }
            int bx = std::max(1, (vc.w + 3) / 4);
            int by = std::max(1, (vc.h + 3) / 4);
            int tightPitch = bx * blockBytes;
            size_t sliceBytes = (size_t)tightPitch * (size_t)by;
            std::vector<uint8_t> volBlocks(sliceBytes * (size_t)vc.depth);

            D3DLOCKED_BOX lb{};
            if (SUCCEEDED(vtex->LockBox(0, &lb, nullptr, 0)) && lb.pBits) {
                uint8_t* dstVol = static_cast<uint8_t*>(lb.pBits);
                for (int z = 0; z < vc.depth; z++) {
                    std::vector<uint8_t> rgba = MakeTestImageRGBA(vc.w, vc.h);
                    std::vector<uint8_t> sb = EncodeImageBCn(Dx9FmtToTexMode(vc.fmt), rgba, vc.w, vc.h);
                    if (z > 0) {
                        for (size_t k = 0; k < sb.size(); k += (size_t)blockBytes) sb[k] ^= (uint8_t)(z * 0x11);
                    }
                    std::memcpy(volBlocks.data() + (size_t)z * sliceBytes, sb.data(), sliceBytes);
                    for (int r = 0; r < by; r++) {
                        std::memcpy(dstVol + (size_t)z * lb.SlicePitch + (size_t)r * lb.RowPitch,
                                    sb.data() + (size_t)r * tightPitch, (size_t)tightPitch);
                    }
                }
                vtex->UnlockBox(0);
                totalUploads++;
            } else {
                extraReason = "lockbox_failed";
                worstDelta = 1.0f;
            }
            contentHash = Dx9Fnv1aUpdate(contentHash, volBlocks.data(), volBlocks.size());

            if (extraReason.empty()) {
                for (int z = 0; z < vc.depth; z++) {
                    if (progress) {
                        char sbuf[32];
                        std::snprintf(sbuf, sizeof(sbuf), "slice %d/%d", z + 1, vc.depth);
                        progress->Heartbeat(sbuf);
                    }
                    float sliceW = ((float)z + 0.5f) / (float)vc.depth;
                    std::vector<float> gpuRgba;
                    if (!Dx9RenderAndReadback(dev, pipe, vtex, true, sliceW, vc.srgb, 0,
                                              vc.w, vc.h, !opt.quick, &gpuRgba,
                                              Dx9ChanNormMode(vc.fmt))) {
                        extraReason = "readback_failed";
                        worstDelta = 1.0f;
                        break;
                    }
                    if (!opt.quick) {
                        RefImage ref;
                        DecodeReference(vc.fmt, volBlocks.data() + (size_t)z * sliceBytes, sliceBytes,
                                        vc.w, vc.h, tightPitch, &ref);
                        if (vc.srgb) LinearizeSrgb(&ref);
                        float sliceDelta = computeRangeAndDelta(
                            gpuRgba.data(), vc.w, vc.h, Dx9CaseChannels(vc.fmt),
                            ref, &globalRawMin, &globalRawMax);
                        worstDelta = std::max(worstDelta, sliceDelta);
                        if (z == 0) {
                            appendNote(FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), vc.w, vc.h, false)));
                        }
                        if (sliceDelta > row.limit) {
                            maybeDumpRowPng(gpuRgba.data(), ref, vc.w, vc.h, false, ref.snorm);
                        }
                    }
                }
            }
            vtex->Release();
        } else {
            IDirect3DTexture9* tex = nullptr;
            if (FAILED(dev->CreateTexture((UINT)vc.w, (UINT)vc.h, (UINT)vc.mips, 0,
                                          d3dFmt, D3DPOOL_MANAGED, &tex, nullptr))) {
                if (TryClassifyDx9Non4pxBcSkip(vc.w, vc.h, row)) {
                    row.ms = (int)(Dx9NowMs() - t0);
                    recordRow(row, false);
                    continue;
                }
                row.reason = "create_tex2d_failed";
                row.max_delta = 1.0f;
                row.ms = (int)(Dx9NowMs() - t0);
                recordRow(row, false);
                continue;
            }

            std::vector<RgbaMipLevel> mipChain;
            if (vc.mips > 1 && vc.fmt != FMT_BC4S && vc.fmt != FMT_BC5S) {
                mipChain = BuildMipChainFromMip0RGBA(vc.w, vc.h, vc.mips);
            }

            const int chanNormMode = Dx9ChanNormMode(vc.fmt);
            const unsigned chans = Dx9CaseChannels(vc.fmt);
            auto evalMipDelta = [&](const float* gpuPtr, int mw, int mh, const RefImage& ref) -> float {
                const bool isOddSize = ((mw % 4) != 0) || ((mh % 4) != 0);
                if (isOddSize) {
                    SplitDelta sd{};
                    float fullD = computeRangeAndDelta(gpuPtr, mw, mh, chans, ref,
                                                       &globalRawMin, &globalRawMax, &sd);
                    if (sd.interior_pixels > 0) {
                        auto maxCh = [&](const Delta& d) -> float {
                            float wmax = 0.0f;
                            for (int c = 0; c < 4; c++) {
                                if ((chans & (1u << c)) != 0) wmax = std::max(wmax, d.max_v[c]);
                            }
                            return wmax;
                        };
                        float intDelta = maxCh(sd.interior);
                        float edgeDelta = maxCh(sd.edge);
                        float edgeLim = OddEdgeRingThreshold(vc.fmt, mw, mh, vc.srgb);
                        char ebuf[96];
                        std::snprintf(ebuf, sizeof(ebuf), "int_delta=%.4f,edge_delta=%.4f,edge_px=%d",
                                      intDelta, edgeDelta, sd.edge_pixels);
                        appendNote(ebuf);
                        return (edgeDelta > edgeLim) ? std::max(intDelta, edgeDelta) : intDelta;
                    }
                    return fullD;
                }
                return computeRangeAndDelta(gpuPtr, mw, mh, chans, ref, &globalRawMin, &globalRawMax);
            };

            for (int m = 0; m < vc.mips; m++) {
                if (progress && vc.mips > 1) {
                    char sbuf[32];
                    std::snprintf(sbuf, sizeof(sbuf), "mip %d/%d", m + 1, vc.mips);
                    progress->Heartbeat(sbuf);
                }
                int mw = std::max(1, vc.w >> m);
                int mh = std::max(1, vc.h >> m);
                int bx = std::max(1, (mw + 3) / 4);
                int by = std::max(1, (mh + 3) / 4);
                int tightPitch = bx * blockBytes;
                std::vector<uint8_t> rgba = (vc.mips > 1 && m < (int)mipChain.size())
                    ? mipChain[m].rgba
                    : MakeTestImageRGBA(mw, mh);
                std::vector<uint8_t> blocks = EncodeImageBCn(Dx9FmtToTexMode(vc.fmt), rgba, mw, mh);
                contentHash = Dx9Fnv1aUpdate(contentHash, blocks.data(), blocks.size());

                int lockPitch = 0;
                int pitchStatus = 0;
                if (!UploadDx9Tex2DMip(tex, (UINT)m, blocks.data(), tightPitch, by,
                                       &lockPitch, &pitchStatus)) {
                    extraReason = "lockrect_failed";
                    worstDelta = 1.0f;
                    break;
                }
                if ((m == 0 && (vc.fmt == FMT_BC4U || vc.fmt == FMT_BC5U)) ||
                    lockPitch != tightPitch || pitchStatus != 0) {
                    char pbuf[96];
                    std::snprintf(pbuf, sizeof(pbuf), "lock_pitch=%d,tight_pitch=%d,by=%d",
                                  lockPitch, tightPitch, by);
                    appendNote(pbuf);
                    if (pitchStatus == 1) appendNote("pitch_fix=contiguous");
                    else if (pitchStatus == 2) appendNote("pitch_mismatch=1");
                }
                totalUploads++;

                if (vc.mips == 1) {
                    std::vector<float> gpuRgba;
                    if (!Dx9RenderAndReadback(dev, pipe, tex, false, 0.0f, vc.srgb, 0,
                                              mw, mh, !opt.quick, &gpuRgba, chanNormMode)) {
                        extraReason = "readback_failed";
                        worstDelta = 1.0f;
                        break;
                    }
                    if (!opt.quick) {
                        RefImage ref;
                        DecodeReference(vc.fmt, blocks.data(), blocks.size(), mw, mh, tightPitch, &ref);
                        if (vc.srgb) LinearizeSrgb(&ref);
                        appendNote(FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), mw, mh, false)));
                        float mipDelta = evalMipDelta(gpuRgba.data(), mw, mh, ref);
                        if (vc.mips > 1 && m >= 3) {
                                char mbuf[64];
                                std::snprintf(mbuf, sizeof(mbuf), "mip%d_delta=%.4f(info)", m, mipDelta);
                                appendNote(mbuf);
                            } else {
                                if (mipDelta > worstDelta) worstMip = m;
                                worstDelta = std::max(worstDelta, mipDelta);
                                if (mipDelta > row.limit) {
                                    maybeDumpRowPng(gpuRgba.data(), ref, mw, mh, false, ref.snorm);
                                }
                            }
                    }
                } else if (!opt.quick) {
                    // For mipmapped textures, also sample each level cleanly via single-level upload or MAXMIPLEVEL
                    std::vector<float> gpuRgba;
                    if (!Dx9RenderAndReadback(dev, pipe, tex, false, 0.0f, vc.srgb, (UINT)m,
                                              mw, mh, true, &gpuRgba, chanNormMode)) {
                        extraReason = "readback_failed";
                        worstDelta = 1.0f;
                        break;
                    }
                    RefImage ref;
                    DecodeReference(vc.fmt, blocks.data(), blocks.size(), mw, mh, tightPitch, &ref);
                    if (vc.srgb) LinearizeSrgb(&ref);
                    if (m == 0) {
                        appendNote(FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), mw, mh, false)));
                    }
                    float mipDelta = evalMipDelta(gpuRgba.data(), mw, mh, ref);
                    if (vc.mips > 1 && m >= 3) {
                                char mbuf[64];
                                std::snprintf(mbuf, sizeof(mbuf), "mip%d_delta=%.4f(info)", m, mipDelta);
                                appendNote(mbuf);
                            } else {
                                if (mipDelta > worstDelta) worstMip = m;
                                worstDelta = std::max(worstDelta, mipDelta);
                                if (mipDelta > row.limit) {
                                    maybeDumpRowPng(gpuRgba.data(), ref, mw, mh, false, ref.snorm);
                                }
                            }
                }
            }
            if (vc.mips > 1 && opt.quick && extraReason.empty()) {
                std::vector<float> dummyRgba;
                Dx9RenderAndReadback(dev, pipe, tex, false, 0.0f, vc.srgb, 0, vc.w, vc.h, false,
                                     &dummyRgba, chanNormMode);
            }
            tex->Release();
        }

        if (globalRawMin > globalRawMax) { globalRawMin = 0.0f; globalRawMax = 0.0f; }
        row.raw_min = globalRawMin;
        row.raw_max = globalRawMax;
        if (worstMip >= 0 && vc.mips > 1) {
            char wbuf[40];
            std::snprintf(wbuf, sizeof(wbuf), "worst_mip=%d", worstMip);
            appendNote(wbuf);
        }
        row.max_delta = worstDelta;
        row.note = extraNote;
        row.reason = extraReason;
        row.ms = (int)(Dx9NowMs() - t0);
        recordRow(row, false);
    }

    if (!opt.quick && opt.sim.empty()) {
        if (FormatEnabled(opt, "viewformat_dual")) {
            if (progress) progress->BeginCase("viewformat_dual", DIAG_BC1);
            ResultRow r{};
            r.case_name = "viewformat_dual";
            r.fmt = "BC1_TYPELESS";
            r.vke = "BC1_RGBA_UNORM_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.skipped = true;
            r.reason = "dx9_no_typeless_views";
            recordRow(r, false);
        }

        if (FormatEnabled(opt, "srgb_vs_unorm")) {
            if (progress) progress->BeginCase("srgb_vs_unorm", DIAG_BC1);
            ResultRow r{};
            r.case_name = "srgb_vs_unorm";
            r.fmt = "BC1_SRGB";
            r.vke = "BC1_RGBA_SRGB_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC1, 64, 64, true);
            double t0 = Dx9NowMs();

            std::vector<uint8_t> rgba = MakeTestImageRGBA(64, 64);
            std::vector<uint8_t> blocks = EncodeImageBCn(MODE_BC1, rgba, 64, 64);
            RefImage linRef;
            DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &linRef);
            LinearizeSrgb(&linRef);

            IDirect3DTexture9* tex = nullptr;
            if (SUCCEEDED(dev->CreateTexture(64, 64, 1, 0, D3DFMT_DXT1, D3DPOOL_MANAGED, &tex, nullptr)) &&
                UploadDx9Tex2DMip(tex, 0, blocks.data(), 16 * 8, 16)) {
                totalUploads++;
                std::vector<float> gpuU, gpuS;
                bool uOk = Dx9RenderAndReadback(dev, pipe, tex, false, 0.0f, false, 0, 64, 64, true, &gpuU);
                bool sOk = Dx9RenderAndReadback(dev, pipe, tex, false, 0.0f, true,  0, 64, 64, true, &gpuS);
                float dU = 1.0f, dS = 1.0f, mn = 1e30f, mx = -1e30f;
                if (uOk) {
                    float dummyMn = 1e30f, dummyMx = -1e30f;
                    dU = computeRangeAndDelta(gpuU.data(), 64, 64, ChannelsRGB(), linRef, &dummyMn, &dummyMx);
                }
                if (sOk) {
                    dS = computeRangeAndDelta(gpuS.data(), 64, 64, ChannelsRGB(), linRef, &mn, &mx);
                    if (mn <= mx) { r.raw_min = mn; r.raw_max = mx; }
                }
                r.max_delta = (uOk && sOk) ? dS : 1.0f;
                if (!uOk || !sOk) r.reason = "readback_failed";
                std::string dumpNote;
                if (uOk && sOk && !gpuS.empty()) {
                    dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuS.data(), 64, 64, false));
                    if (opt.dump_png && r.max_delta > r.limit) {
                        CreateDirectoryA("BCnBench_Dumps", nullptr);
                        std::string prefix = WriteFailPngPair(
                            "dx9", VariantArchTag(), r.case_name,
                            gpuS.data(), linRef.rgba.data(), 64, 64, false, false);
                        if (!prefix.empty()) dumpNote += std::string(",dump=") + prefix;
                    }
                }
                char nbuf[256];
                std::snprintf(nbuf, sizeof(nbuf), "unorm_delta=%.4f,srgb_delta=%.4f%s", dU, dS, dumpNote.c_str());
                r.note = nbuf;
                tex->Release();
            } else {
                r.reason = "create_failed";
                r.max_delta = 1.0f;
            }
            r.ms = (int)(Dx9NowMs() - t0);
            recordRow(r, false);
        }

        if (FormatEnabled(opt, "lifecycle")) {
            if (progress) progress->BeginCase("lifecycle", DIAG_BC3, "alloc 0/200");
            ResultRow r{};
            r.case_name = "lifecycle";
            r.fmt = "BC3_UNORM";
            r.vke = "BC3_UNORM_BLOCK";
            r.w = 1024; r.h = 1024; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = std::max(CaseThreshold(FMT_BC3, 1024, 1024, false), 10.0f / 255.0f);
            double t0 = Dx9NowMs();

            int created = 0, released = 0;
            std::vector<uint8_t> smallRgba = MakeTestImageRGBA(16, 16);
            std::vector<uint8_t> smallBlocks = EncodeImageBCn(MODE_BC1, smallRgba, 16, 16);
            for (int i = 0; i < 200; i++) {
                if (progress && (i % 25) == 0) {
                    char sbuf[32];
                    std::snprintf(sbuf, sizeof(sbuf), "alloc %d/200", i + 1);
                    progress->Heartbeat(sbuf);
                }
                IDirect3DTexture9* st = nullptr;
                if (SUCCEEDED(dev->CreateTexture(16, 16, 1, 0, D3DFMT_DXT1, D3DPOOL_MANAGED, &st, nullptr))) {
                    created++;
                    if (UploadDx9Tex2DMip(st, 0, smallBlocks.data(), 4 * 8, 4)) totalUploads++;
                    st->Release();
                    released++;
                }
            }

            std::vector<uint8_t> bigRgba = MakeTestImageRGBA(1024, 1024);
            std::vector<uint8_t> bigBlocks = EncodeImageBCn(MODE_BC3, bigRgba, 1024, 1024);
            IDirect3DTexture9* bigTex = nullptr;
            std::string dumpNote;
            if (SUCCEEDED(dev->CreateTexture(1024, 1024, 1, 0, D3DFMT_DXT5, D3DPOOL_MANAGED, &bigTex, nullptr)) &&
                UploadDx9Tex2DMip(bigTex, 0, bigBlocks.data(), 256 * 16, 256)) {
                totalUploads++;
                std::vector<float> gpuRgba;
                if (Dx9RenderAndReadback(dev, pipe, bigTex, false, 0.0f, false, 0, 1024, 1024, true, &gpuRgba)) {
                    RefImage ref;
                    DecodeReference(FMT_BC3, bigBlocks.data(), bigBlocks.size(), 1024, 1024, 256 * 16, &ref);
                    float mn = 1e30f, mx = -1e30f;
                    r.max_delta = computeRangeAndDelta(gpuRgba.data(), 1024, 1024, ChannelsRGBA(), ref, &mn, &mx);
                    if (mn <= mx) { r.raw_min = mn; r.raw_max = mx; }
                    dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 1024, 1024, false));
                    if (opt.dump_png && r.max_delta > r.limit) {
                        CreateDirectoryA("BCnBench_Dumps", nullptr);
                        std::string prefix = WriteFailPngPair(
                            "dx9", VariantArchTag(), r.case_name,
                            gpuRgba.data(), ref.rgba.data(), 1024, 1024, false, false);
                        if (!prefix.empty()) dumpNote += std::string(",dump=") + prefix;
                    }
                } else {
                    r.reason = "readback_failed"; r.max_delta = 1.0f;
                }
                bigTex->Release();
            } else {
                r.reason = "create_failed"; r.max_delta = 1.0f;
            }
            char nbuf[256];
            std::snprintf(nbuf, sizeof(nbuf), "created=%d,released=%d%s", created, released, dumpNote.c_str());
            r.note = nbuf;
            r.ms = (int)(Dx9NowMs() - t0);
            recordRow(r, false);
        }

        if (FormatEnabled(opt, "image_to_image")) {
            if (progress) progress->BeginCase("image_to_image", DIAG_BC1);
            ResultRow r{};
            r.case_name = "image_to_image";
            r.fmt = "BC1_UNORM";
            r.vke = "BC1_RGBA_UNORM_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC1, 64, 64, false);
            double t0 = Dx9NowMs();

            std::vector<uint8_t> rgba = MakeTestImageRGBA(64, 64);
            std::vector<uint8_t> blocks = EncodeImageBCn(MODE_BC1, rgba, 64, 64);
            IDirect3DTexture9* texSys = nullptr;
            IDirect3DTexture9* texDef = nullptr;
            if (SUCCEEDED(dev->CreateTexture(64, 64, 1, 0, D3DFMT_DXT1, D3DPOOL_SYSTEMMEM, &texSys, nullptr)) &&
                SUCCEEDED(dev->CreateTexture(64, 64, 1, 0, D3DFMT_DXT1, D3DPOOL_DEFAULT, &texDef, nullptr)) &&
                UploadDx9Tex2DMip(texSys, 0, blocks.data(), 16 * 8, 16) &&
                SUCCEEDED(dev->UpdateTexture(texSys, texDef))) {
                totalUploads++;
                std::vector<float> gpuRgba;
                if (Dx9RenderAndReadback(dev, pipe, texDef, false, 0.0f, false, 0, 64, 64, true, &gpuRgba)) {
                    RefImage ref;
                    DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &ref);
                    float mn = 1e30f, mx = -1e30f;
                    r.max_delta = computeRangeAndDelta(gpuRgba.data(), 64, 64, ChannelsRGB(), ref, &mn, &mx);
                    if (mn <= mx) { r.raw_min = mn; r.raw_max = mx; }
                    r.note = FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 64, 64, false));
                    if (opt.dump_png && r.max_delta > r.limit) {
                        CreateDirectoryA("BCnBench_Dumps", nullptr);
                        std::string prefix = WriteFailPngPair(
                            "dx9", VariantArchTag(), r.case_name,
                            gpuRgba.data(), ref.rgba.data(), 64, 64, false, false);
                        if (!prefix.empty()) r.note += std::string(",dump=") + prefix;
                    }
                } else {
                    r.reason = "readback_failed"; r.max_delta = 1.0f;
                }
            } else {
                r.reason = "update_texture_failed"; r.max_delta = 1.0f;
            }
            if (texSys) texSys->Release();
            if (texDef) texDef->Release();
            r.ms = (int)(Dx9NowMs() - t0);
            recordRow(r, false);
        }

        if (FormatEnabled(opt, "capability")) {
            if (progress) progress->BeginCase("capability", -1);
            struct Cap9 { const char* name; D3DFORMAT fmt; bool required; };
            const Cap9 kCaps[5] = {
                { "DXT1_BC1",  D3DFMT_DXT1, true },
                { "DXT3_BC2",  D3DFMT_DXT3, true },
                { "DXT5_BC3",  D3DFMT_DXT5, true },
                { "ATI1_BC4",  D3DFMT_ATI1, false },
                { "ATI2_BC5",  D3DFMT_ATI2, false },
            };
            int reqUnsupported = 0;
            int supportedCnt = 0;
            for (const auto& c : kCaps) {
                bool ok = CheckDx9TexFormat(d3d, dm.Format, c.fmt);
                if (ok) supportedCnt++;
                else if (c.required) reqUnsupported++;
                char cbuf[96];
                std::snprintf(cbuf, sizeof(cbuf), "CAP fmt=%s sup=%d", c.name, ok ? 1 : 0);
                emitLine(cbuf);
            }
            ResultRow r{};
            r.case_name = "capability";
            r.fmt = "DX9_5";
            r.vke = "CHECK_DEVICE_FORMAT";
            r.w = 1; r.h = 1; r.mips = 1; r.layers = 1;
            r.mode = "cap";
            if (reqUnsupported > 0) {
                r.skipped = true;
                r.reason = "required_dx9_format_unsupported";
                recordRow(r, true);
            } else {
                char nbuf[32];
                std::snprintf(nbuf, sizeof(nbuf), "%d_of_5_ok", supportedCnt);
                r.note = nbuf;
                recordRow(r, false);
            }
        }
    }

    // D3D9 DXVK Feature Suite (D9-0..D9-6; D9-4 runs last)
    if (progress) progress->BeginCase("dxvk_sim", -1, opt.sim.empty() ? "phases" : opt.sim);
    Dx9DxvkProbe dxvkProbe{};
    ProbeDx9DxvkCapabilities(d3d, dm.Format, &dxvkProbe);
    totalUploads += RunDx9DxvkSimulationPhases(
        d3d, dev, dm.Format, opt, dxvkProbe, recordRow,
        /*runPhases1To5=*/(!opt.quick || !opt.sim.empty()),
        &diag,
        progress);

    RunDx9CourtyardValidation(d3d, dev, dm.Format, opt, &contentHash, &totalUploads, recordRow, progress);

    char metaBuf[128];
    std::snprintf(metaBuf, sizeof(metaBuf), "# content=fnv1a:%08x uploads=%d", (unsigned)contentHash, totalUploads);
    emitLine(metaBuf);
    emitLine(FormatEngageResultComment("dx9", CollectDxvkEngageInfo(API_DX9)));

    for (const auto& dl : diag.FormatAllLines()) {
        emitLine(dl);
    }

    std::string sumLine = FormatSummary(passCount, failCount, skippedCount, limitedCount,
                                        totalUploads, requiredSkippedCount);
    emitLine(sumLine);
    writer.Close();
    if (progress) progress->Finish();

    int exitCode = ExitCode(failCount, requiredSkippedCount);
    if (summary_out) {
        summary_out->pass = passCount;
        summary_out->fail = failCount;
        summary_out->skipped = skippedCount;
        summary_out->required_skipped = requiredSkippedCount;
        summary_out->limited = limitedCount;
        summary_out->uploads = totalUploads;
        summary_out->exit_code = exitCode;
        summary_out->not_run = notRunCount;
        summary_out->info_skipped = infoSkippedCount;
        for (int i = 0; i < DIAG_COUNT; i++) summary_out->per_format[i] = perFmt[i];
    }

    dev->Release();
    DestroyWindow(dummy);
    d3d->Release();
    return exitCode;
}

// =========================================================================
// Direct3D 9 Interactive 3D Benchmark (targets child renderHwnd only)
// =========================================================================

static const char* kDx9CubeHlsl = R"(
float4x4 mvp : register(c0);
float4x4 model : register(c4);
float4 lightDirMode : register(c8);

sampler2D texDiffuse : register(s0);
sampler2D texNormal  : register(s1);

struct VSIn {
    float3 pos  : POSITION0;
    float3 norm : NORMAL0;
    float3 tan  : TANGENT0;
    float2 uv   : TEXCOORD0;
};

struct VSOut {
    float4 svPos  : POSITION0;
    float3 worldN : TEXCOORD0;
    float3 worldT : TEXCOORD1;
    float3 worldB : TEXCOORD2;
    float2 uv     : TEXCOORD3;
};

VSOut VSMain(VSIn input) {
    VSOut o;
    o.svPos = mul(float4(input.pos, 1.0f), mvp);
    o.worldN = normalize(mul(input.norm, (float3x3)model));
    o.worldT = normalize(mul(input.tan, (float3x3)model));
    o.worldB = cross(o.worldN, o.worldT);
    o.uv = input.uv;
    return o;
}

float4 PSMain(VSOut input) : COLOR0 {
    float4 albedo = tex2D(texDiffuse, input.uv);
    float2 nXY = tex2D(texNormal, input.uv).xy * 2.0f - 1.0f;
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

static const char* kDx9CourtyardShadowHlsl = R"(
float4x4 lightMvp : register(c0);

struct ShadowVSIn {
    float3 pos  : POSITION0;
    float3 norm : NORMAL0;
    float3 tan  : TANGENT0;
    float2 uv   : TEXCOORD0;
};

struct ShadowVSOut {
    float4 svPos : POSITION0;
    float2 zw    : TEXCOORD0;
};

ShadowVSOut ShadowVSMain(ShadowVSIn input) {
    ShadowVSOut o;
    float4 lp = mul(float4(input.pos, 1.0f), lightMvp);
    o.svPos = lp;
    o.zw = float2(lp.z, lp.w);
    return o;
}

float4 ShadowPSMain(ShadowVSOut input) : COLOR0 {
    float d = saturate(input.zw.x / max(1e-4f, input.zw.y));
    return float4(d, d, d, 1.0f);
}
)";

static const char* kDx9CourtyardSm3Hlsl = R"(
float4x4 mvp      : register(c0);
float4x4 model    : register(c4);
float4x4 lightMvp : register(c8);
float4 camPosMet  : register(c12); // xyz = camPos, w = metallic
float4 matParam   : register(c13); // xyz = tint, w = roughness
float4 emisShadow : register(c14); // x = emissive, y = shadowEnabled, z = invShadowSize
float4 sunDirFog  : register(c15); // xyz = sunDir, w = fogDensity
float4 sunCol     : register(c16); // rgb
float4 pt0Pos     : register(c17); // xyz
float4 pt0Col     : register(c18); // rgb
float4 pt1Pos     : register(c19); // xyz
float4 pt1Col     : register(c20); // rgb
float4 fogCol     : register(c21); // rgb

sampler2D texDiffuse : register(s0);
sampler2D texNormal  : register(s1);
sampler2D texShadow  : register(s2);

struct VSIn {
    float3 pos  : POSITION0;
    float3 norm : NORMAL0;
    float3 tan  : TANGENT0;
    float2 uv   : TEXCOORD0;
};

struct VSOut {
    float4 svPos    : POSITION0;
    float3 worldPos : TEXCOORD0;
    float3 worldN   : TEXCOORD1;
    float3 worldT   : TEXCOORD2;
    float3 worldB   : TEXCOORD3;
    float4 lightPos : TEXCOORD4;
    float2 uv       : TEXCOORD5;
};

VSOut VSMain(VSIn input) {
    VSOut o;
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
    if (emisShadow.y < 0.5f) return 1.0f;
    float3 ndc = lp.xyz / max(1e-4f, lp.w);
    float2 suv = float2(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f);
    if (suv.x < 0.0f || suv.x > 1.0f || suv.y < 0.0f || suv.y > 1.0f || ndc.z > 1.0f) return 1.0f;
    float bias = max(0.0018f, 0.0055f * (1.0f - ndotl));
    float dRef = ndc.z - bias;
    float o = emisShadow.z * 1.25f;
    float s0 = (tex2D(texShadow, suv + float2(-o, -o)).r >= dRef) ? 1.0f : 0.0f;
    float s1 = (tex2D(texShadow, suv + float2( o, -o)).r >= dRef) ? 1.0f : 0.0f;
    float s2 = (tex2D(texShadow, suv + float2(-o,  o)).r >= dRef) ? 1.0f : 0.0f;
    float s3 = (tex2D(texShadow, suv + float2( o,  o)).r >= dRef) ? 1.0f : 0.0f;
    return 0.25f * (s0 + s1 + s2 + s3);
}

float4 PSMain(VSOut input) : COLOR0 {
    float3 albedo = tex2D(texDiffuse, input.uv).rgb * matParam.xyz;
    float2 nXY = tex2D(texNormal, input.uv).xy * 2.0f - 1.0f;
    float nZ = sqrt(saturate(1.0f - dot(nXY, nXY)));
    float3 N = normalize(input.worldT * nXY.x + input.worldB * nXY.y + input.worldN * nZ);
    float3 V = normalize(camPosMet.xyz - input.worldPos);

    float metal = camPosMet.w;
    float rough = clamp(matParam.w, 0.12f, 0.96f);
    float shininess = lerp(72.0f, 8.0f, rough);
    float3 diffCol = albedo * (1.0f - 0.85f * metal);
    float3 specCol = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metal);

    float3 Ls = normalize(sunDirFog.xyz);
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

    float runeGlow = saturate((albedo.b - albedo.r) * 1.8f) * emisShadow.x;
    lit += albedo * (runeGlow * 1.45f + max(0.0f, emisShadow.x - 0.9f) * 0.5f);

    float dist = length(camPosMet.xyz - input.worldPos);
    float fogT = 1.0f - exp(-pow(dist * sunDirFog.w, 1.4f));
    lit = lerp(lit, fogCol.rgb, saturate(fogT));
    return float4(saturate(lit), 1.0f);
}
)";

static const char* kDx9CourtyardSm2Hlsl = R"(
float4x4 mvp      : register(c0);
float4x4 model    : register(c4);
float4 camPosMet  : register(c12);
float4 matParam   : register(c13);
float4 emisShadow : register(c14);
float4 sunDirFog  : register(c15);
float4 sunCol     : register(c16);
float4 pt0Pos     : register(c17);
float4 pt0Col     : register(c18);
float4 pt1Pos     : register(c19);
float4 pt1Col     : register(c20);
float4 fogCol     : register(c21);

sampler2D texDiffuse : register(s0);
sampler2D texNormal  : register(s1);

struct VSIn {
    float3 pos  : POSITION0;
    float3 norm : NORMAL0;
    float3 tan  : TANGENT0;
    float2 uv   : TEXCOORD0;
};

struct VSOut {
    float4 svPos    : POSITION0;
    float3 worldPos : TEXCOORD0;
    float3 worldN   : TEXCOORD1;
    float3 worldT   : TEXCOORD2;
    float3 worldB   : TEXCOORD3;
    float2 uv       : TEXCOORD4;
};

VSOut VSMain(VSIn input) {
    VSOut o;
    o.svPos = mul(float4(input.pos, 1.0f), mvp);
    o.worldPos = mul(float4(input.pos, 1.0f), model).xyz;
    o.worldN = normalize(mul(input.norm, (float3x3)model));
    o.worldT = normalize(mul(input.tan, (float3x3)model));
    o.worldB = cross(o.worldN, o.worldT);
    o.uv = input.uv;
    return o;
}

float4 PSMain(VSOut input) : COLOR0 {
    float3 albedo = tex2D(texDiffuse, input.uv).rgb * matParam.xyz;
    float2 nXY = tex2D(texNormal, input.uv).xy * 2.0f - 1.0f;
    float nZ = sqrt(saturate(1.0f - dot(nXY, nXY)));
    float3 N = normalize(input.worldT * nXY.x + input.worldB * nXY.y + input.worldN * nZ);
    float3 V = normalize(camPosMet.xyz - input.worldPos);

    float metal = camPosMet.w;
    float rough = clamp(matParam.w, 0.12f, 0.96f);
    float3 diffCol = albedo * (1.0f - 0.8f * metal);
    float3 specCol = lerp(float3(0.05f, 0.05f, 0.05f), albedo, metal);

    float3 Ls = normalize(sunDirFog.xyz);
    float ndotlS = saturate(dot(N, Ls));
    float hDotS = saturate(dot(N, normalize(Ls + V)));
    float h2 = hDotS * hDotS;
    float h4 = h2 * h2;
    float specS = h4 * h4 * lerp(0.8f, 0.12f, rough);
    float3 lit = (diffCol * ndotlS + specCol * specS) * sunCol.rgb;

    float3 d0 = pt0Pos.xyz - input.worldPos;
    float att0 = 1.0f / (1.0f + 0.18f * dot(d0, d0));
    lit += diffCol * saturate(dot(N, normalize(d0))) * pt0Col.rgb * att0;

    float3 d1 = pt1Pos.xyz - input.worldPos;
    float att1 = 1.0f / (1.0f + 0.22f * dot(d1, d1));
    lit += diffCol * saturate(dot(N, normalize(d1))) * pt1Col.rgb * att1;

    lit += diffCol * 0.12f;
    float runeGlow = saturate((albedo.b - albedo.r) * 1.8f) * emisShadow.x;
    lit += albedo * (runeGlow * 1.35f + max(0.0f, emisShadow.x - 0.9f) * 0.4f);

    float dist = length(camPosMet.xyz - input.worldPos);
    float fogT = saturate(1.0f - exp(-dist * sunDirFog.w * 1.25f));
    lit = lerp(lit, fogCol.rgb, fogT);
    return float4(saturate(lit), 1.0f);
}
)";

struct Dx9CubeVert {
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;
    float u, v;
};

struct Dx9BenchImpl {
    IDirect3D9* d3d = nullptr;
    IDirect3DDevice9* dev = nullptr;
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
    IDirect3DVertexShader9* shadowVs = nullptr;
    IDirect3DPixelShader9* shadowPs = nullptr;
    IDirect3DTexture9* shadowTex = nullptr;
    IDirect3DSurface9* shadowSurf = nullptr;
    IDirect3DSurface9* shadowDepth = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    IDirect3DVertexBuffer9* vb = nullptr;
    IDirect3DIndexBuffer9* ib = nullptr;

    // Classic Cube textures
    IDirect3DTexture9* texs[MODE_INTERACTIVE_COUNT]{};
    size_t vram[MODE_INTERACTIVE_COUNT]{};

    // Temple Courtyard material textures: 4 materials x 5 modes
    IDirect3DTexture9* ctDiff[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    IDirect3DTexture9* ctNorm[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    size_t ctDiffVram[MODE_INTERACTIVE_COUNT]{};
    size_t ctNormVram[MODE_INTERACTIVE_COUNT]{};

    CourtyardMeshBundle courtyardMesh;
    std::vector<SceneDrawBatch> courtyardDraws;
    CourtyardLights courtyardLights{};

    BenchScene scene = SCENE_CUBE;
    int presentInterval = 0;
    uint32_t texSeed = kDefaultTexSeed;
    std::string shaderModelLabel = "SM2";
    bool useSm3Shadow = false;
    static constexpr int kShadowSize = 1024;
    int drawCallsPerFrame = 1;
    int triangleCount = 12;

    HWND hwnd = nullptr;
    int width = 1;
    int height = 1;
};

static bool UploadDx9Rgba8Tex(IDirect3DDevice9* dev, int size, const std::vector<uint8_t>& rgba,
                              IDirect3DTexture9** outTex) {
    IDirect3DTexture9* t = nullptr;
    if (FAILED(dev->CreateTexture((UINT)size, (UINT)size, 1, 0,
                                  D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr))) {
        return false;
    }
    D3DLOCKED_RECT lr{};
    if (SUCCEEDED(t->LockRect(0, &lr, nullptr, 0)) && lr.pBits) {
        uint8_t* dstBase = static_cast<uint8_t*>(lr.pBits);
        for (int y = 0; y < size; y++) {
            uint8_t* dst = dstBase + (size_t)y * lr.Pitch;
            const uint8_t* src = &rgba[(size_t)y * size * 4];
            for (int x = 0; x < size; x++) {
                dst[x * 4 + 0] = src[x * 4 + 2];
                dst[x * 4 + 1] = src[x * 4 + 1];
                dst[x * 4 + 2] = src[x * 4 + 0];
                dst[x * 4 + 3] = src[x * 4 + 3];
            }
        }
        t->UnlockRect(0);
        *outTex = t;
        return true;
    }
    t->Release();
    return false;
}

static bool UploadDx9BcTex(IDirect3DDevice9* dev, int size, TexMode mode, D3DFORMAT df,
                           const std::vector<uint8_t>& src, int bpb,
                           IDirect3DTexture9** outTex, size_t* outBytes) {
    std::vector<uint8_t> enc = EncodeImageBCn(mode, src, size, size);
    IDirect3DTexture9* t = nullptr;
    if (FAILED(dev->CreateTexture((UINT)size, (UINT)size, 1, 0,
                                  df, D3DPOOL_MANAGED, &t, nullptr))) {
        return false;
    }
    int tightPitch = (size / 4) * bpb;
    if (UploadDx9Tex2DMip(t, 0, enc.data(), tightPitch, size / 4)) {
        *outTex = t;
        if (outBytes) *outBytes = enc.size();
        return true;
    }
    t->Release();
    return false;
}

static void Dx9RenderCubeInternal(Dx9BenchImpl* m, float angle, TexMode activeMode) {
    m->dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF0B0E14u, 1.0f, 0);

    float rx[16], ry[16], model[16], view[16], proj[16], mv[16], mvp[16];
    MatRotX(0.42f, rx);
    MatRotY(angle, ry);
    MatMul(ry, rx, model);
    MatTrans(0.0f, 0.0f, 3.6f, view);
    MatPerspLH(0.85f, (float)m->width / (float)std::max(1, m->height), 0.1f, 100.0f, proj);
    MatMul(model, view, mv);
    MatMul(mv, proj, mvp);

    float mvpT[16], modelT[16];
    MatTranspose(mvp, mvpT);
    MatTranspose(model, modelT);
    float lightDirMode[4] = { 0.6f, 0.8f, -0.6f, (activeMode == MODE_BC5) ? 1.0f : 0.0f };

    m->dev->BeginScene();
    m->dev->SetRenderState(D3DRS_ZENABLE, TRUE);
    m->dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    m->dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
    m->dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);

    m->dev->SetVertexDeclaration(m->decl);
    m->dev->SetVertexShader(m->vs);
    m->dev->SetPixelShader(m->ps);
    m->dev->SetVertexShaderConstantF(0, mvpT, 4);
    m->dev->SetVertexShaderConstantF(4, modelT, 4);
    m->dev->SetPixelShaderConstantF(8, lightDirMode, 1);

    for (DWORD s = 0; s < 2; s++) {
        m->dev->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        m->dev->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        m->dev->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
        m->dev->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    }

    IDirect3DTexture9* diff = m->texs[activeMode] ? m->texs[activeMode] : m->texs[MODE_RAW];
    IDirect3DTexture9* norm = m->texs[MODE_BC5] ? m->texs[MODE_BC5] : m->texs[MODE_RAW];
    m->dev->SetTexture(0, diff);
    m->dev->SetTexture(1, norm);

    m->dev->SetStreamSource(0, m->vb, 0, sizeof(Dx9CubeVert));
    m->dev->SetIndices(m->ib);
    m->dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 24, 0, 12);
    m->dev->EndScene();
}

static void Dx9RenderCourtyardInternal(Dx9BenchImpl* m, float sceneTimeSec, TexMode activeMode,
                                       IDirect3DSurface9* mainRt, IDirect3DSurface9* mainDs) {
    BuildCourtyardDrawList(m->courtyardMesh, sceneTimeSec, m->courtyardDraws, m->courtyardLights);

    float eye[3], tgt[3], up[3];
    EvaluateCourtyardCamera(sceneTimeSec, eye, tgt, up);

    float view[16], proj[16], vpMat[16];
    MatLookAtLH({ eye[0], eye[1], eye[2] }, { tgt[0], tgt[1], tgt[2] }, { up[0], up[1], up[2] }, view);
    MatPerspLH(0.82f, (float)m->width / (float)std::max(1, m->height), 0.15f, 90.0f, proj);
    MatMul(view, proj, vpMat);

    // Light view-projection for directional sun shadow map
    Vec3 sunDir = V3Norm({ m->courtyardLights.sunDir[0], m->courtyardLights.sunDir[1], m->courtyardLights.sunDir[2] });
    Vec3 lightEye = V3Scale(sunDir, 20.0f);
    float lightView[16], lightProj[16], lightVP[16];
    MatLookAtLH(lightEye, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, lightView);
    MatOrthoLH(22.0f, 22.0f, 1.0f, 45.0f, lightProj);
    MatMul(lightView, lightProj, lightVP);

    const UINT vCount = (UINT)m->courtyardMesh.vertices.size();

    m->dev->BeginScene();
    m->dev->SetVertexDeclaration(m->decl);
    m->dev->SetStreamSource(0, m->vb, 0, sizeof(SceneVertex));
    m->dev->SetIndices(m->ib);
    m->dev->SetRenderState(D3DRS_ZENABLE, TRUE);
    m->dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    m->dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);

    // 1. Optional SM3 Shadow Map Pass
    bool shadowReady = m->useSm3Shadow && m->shadowSurf && m->shadowDepth && m->shadowVs && m->shadowPs;
    if (shadowReady) {
        m->dev->SetRenderTarget(0, m->shadowSurf);
        m->dev->SetDepthStencilSurface(m->shadowDepth);
        D3DVIEWPORT9 svp{ 0, 0, (DWORD)Dx9BenchImpl::kShadowSize, (DWORD)Dx9BenchImpl::kShadowSize, 0.0f, 1.0f };
        m->dev->SetViewport(&svp);
        m->dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFFFFFFFFu, 1.0f, 0);
        m->dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
        m->dev->SetVertexShader(m->shadowVs);
        m->dev->SetPixelShader(m->shadowPs);
        for (const auto& d : m->courtyardDraws) {
            if (!d.castShadow) continue;
            float lmvp[16], lmvpT[16];
            MatMul(d.model, lightVP, lmvp);
            MatTranspose(lmvp, lmvpT);
            m->dev->SetVertexShaderConstantF(0, lmvpT, 4);
            m->dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, vCount,
                                         d.indexOffset, d.indexCount / 3);
        }
    }

    // 2. Main Courtyard Forward Pass
    m->dev->SetRenderTarget(0, mainRt);
    m->dev->SetDepthStencilSurface(mainDs);
    D3DVIEWPORT9 vp{ 0, 0, (DWORD)m->width, (DWORD)m->height, 0.0f, 1.0f };
    m->dev->SetViewport(&vp);
    m->dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF0B0E14u, 1.0f, 0);
    m->dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);

    m->dev->SetVertexShader(m->vs);
    m->dev->SetPixelShader(m->ps);

    for (DWORD s = 0; s < 2; s++) {
        m->dev->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        m->dev->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        m->dev->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
        m->dev->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    }
    if (shadowReady) {
        m->dev->SetTexture(2, m->shadowTex);
        m->dev->SetSamplerState(2, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        m->dev->SetSamplerState(2, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        m->dev->SetSamplerState(2, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        m->dev->SetSamplerState(2, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }

    float sunDirFog[4] = { m->courtyardLights.sunDir[0], m->courtyardLights.sunDir[1],
                           m->courtyardLights.sunDir[2], m->courtyardLights.fogDensity };
    float sunCol[4]    = { m->courtyardLights.sunColor[0], m->courtyardLights.sunColor[1], m->courtyardLights.sunColor[2], 1.0f };
    float pt0Pos[4]    = { m->courtyardLights.pt0Pos[0], m->courtyardLights.pt0Pos[1], m->courtyardLights.pt0Pos[2], 1.0f };
    float pt0Col[4]    = { m->courtyardLights.pt0Color[0], m->courtyardLights.pt0Color[1], m->courtyardLights.pt0Color[2], 1.0f };
    float pt1Pos[4]    = { m->courtyardLights.pt1Pos[0], m->courtyardLights.pt1Pos[1], m->courtyardLights.pt1Pos[2], 1.0f };
    float pt1Col[4]    = { m->courtyardLights.pt1Color[0], m->courtyardLights.pt1Color[1], m->courtyardLights.pt1Color[2], 1.0f };
    float fogCol[4]    = { m->courtyardLights.fogColor[0], m->courtyardLights.fogColor[1], m->courtyardLights.fogColor[2], 1.0f };

    m->dev->SetPixelShaderConstantF(15, sunDirFog, 1);
    m->dev->SetPixelShaderConstantF(16, sunCol, 1);
    m->dev->SetPixelShaderConstantF(17, pt0Pos, 1);
    m->dev->SetPixelShaderConstantF(18, pt0Col, 1);
    m->dev->SetPixelShaderConstantF(19, pt1Pos, 1);
    m->dev->SetPixelShaderConstantF(20, pt1Col, 1);
    m->dev->SetPixelShaderConstantF(21, fogCol, 1);

    for (const auto& d : m->courtyardDraws) {
        float mvp[16], lmvp[16], mvpT[16], modelT[16], lmvpT[16];
        MatMul(d.model, vpMat, mvp);
        MatMul(d.model, lightVP, lmvp);
        MatTranspose(mvp, mvpT);
        MatTranspose(d.model, modelT);
        MatTranspose(lmvp, lmvpT);

        m->dev->SetVertexShaderConstantF(0, mvpT, 4);
        m->dev->SetVertexShaderConstantF(4, modelT, 4);
        if (shadowReady) {
            m->dev->SetVertexShaderConstantF(8, lmvpT, 4);
        }

        float camPosMet[4] = { eye[0], eye[1], eye[2], d.metallic };
        float matParam[4]  = { d.tint[0], d.tint[1], d.tint[2], d.roughness };
        float emisShad[4]  = { d.emissive, shadowReady ? 1.0f : 0.0f, 1.0f / (float)Dx9BenchImpl::kShadowSize, 0.0f };
        m->dev->SetPixelShaderConstantF(12, camPosMet, 1);
        m->dev->SetPixelShaderConstantF(13, matParam, 1);
        m->dev->SetPixelShaderConstantF(14, emisShad, 1);

        // MODE_BC5 keeps RGBA8 diffuse + ATI2 normal (fallback if ATI2 unavailable)
        IDirect3DTexture9* diff = (activeMode == MODE_BC5)
            ? m->ctDiff[d.mat][MODE_RAW]
            : (m->ctDiff[d.mat][activeMode] ? m->ctDiff[d.mat][activeMode] : m->ctDiff[d.mat][MODE_RAW]);
        IDirect3DTexture9* norm = (activeMode == MODE_BC5 && m->ctNorm[d.mat][MODE_BC5])
            ? m->ctNorm[d.mat][MODE_BC5]
            : m->ctNorm[d.mat][MODE_RAW];

        m->dev->SetTexture(0, diff);
        m->dev->SetTexture(1, norm);

        m->dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, vCount,
                                     d.indexOffset, d.indexCount / 3);
    }
    if (shadowReady) m->dev->SetTexture(2, nullptr);
    m->dev->SetTexture(0, nullptr);
    m->dev->SetTexture(1, nullptr);
    m->dev->EndScene();
}

static void RunDx9CourtyardValidation(IDirect3D9* d3d, IDirect3DDevice9* dev, D3DFORMAT adapterFmt,
                                      const Options& opt, uint32_t* contentHash, int* totalUploads,
                                      std::function<void(ResultRow, bool)> recordRow,
                                      VerifyProgressTracker* progress) {
    if (!IsCourtyardVerifyEnabled(opt) || !d3d || !dev) return;

    const auto& specs = CourtyardVerifySpecs();
    bool anyRunnable = false;
    bool needMode[MODE_INTERACTIVE_COUNT]{};
    bool capOkMode[MODE_INTERACTIVE_COUNT]{};
    auto dx9FmtForMode = [&](TexMode mode) -> D3DFORMAT {
        switch (mode) {
            case MODE_BC1: return D3DFMT_DXT1;
            case MODE_BC3: return D3DFMT_DXT5;
            case MODE_BC5: return D3DFMT_ATI2;
            default:       return D3DFMT_UNKNOWN;
        }
    };

    for (const auto& sp : specs) {
        if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
        if (sp.texMode == MODE_BC7) {
            if (progress) progress->BeginCase(sp.caseName, sp.diagFmt, "courtyard");
            recordRow(MakeCourtyardSkippedRow(sp, "dx9_unsupported_format"), false);
            continue;
        }
        bool capOk = CheckDx9TexFormat(d3d, adapterFmt, dx9FmtForMode(sp.texMode), false);
        capOkMode[sp.texMode] = capOk;
        if (!capOk && !opt.force_bc) {
            if (progress) progress->BeginCase(sp.caseName, sp.diagFmt, "courtyard");
            recordRow(MakeCourtyardFailedRow(sp, "required_format_unsupported"), true);
        } else {
            needMode[sp.texMode] = true;
            anyRunnable = true;
        }
    }
    if (!anyRunnable) return;

    if (progress) progress->BeginCase("courtyard_ref", -1, "init");

    Dx9BenchImpl m{};
    m.d3d = d3d;
    m.dev = dev;
    m.scene = SCENE_COURTYARD;
    m.width = kCourtyardVerifyW;
    m.height = kCourtyardVerifyH;
    m.texSeed = kDefaultTexSeed;

    IDirect3DSurface9* rtSurf = nullptr;
    IDirect3DSurface9* dsSurf = nullptr;
    IDirect3DSurface9* sysSurf = nullptr;
    IDirect3DSurface9* prevRt = nullptr;
    IDirect3DSurface9* prevDs = nullptr;
    dev->GetRenderTarget(0, &prevRt);
    dev->GetDepthStencilSurface(&prevDs);

    PFN_D3DCompile9 pCompile = LoadD3DCompile9();
    bool setupOk = (pCompile != nullptr) &&
        SUCCEEDED(dev->CreateRenderTarget((UINT)kCourtyardVerifyW, (UINT)kCourtyardVerifyH, D3DFMT_A8R8G8B8,
                                          D3DMULTISAMPLE_NONE, 0, FALSE, &rtSurf, nullptr)) &&
        SUCCEEDED(dev->CreateDepthStencilSurface((UINT)kCourtyardVerifyW, (UINT)kCourtyardVerifyH, D3DFMT_D24S8,
                                                 D3DMULTISAMPLE_NONE, 0, TRUE, &dsSurf, nullptr)) &&
        SUCCEEDED(dev->CreateOffscreenPlainSurface((UINT)kCourtyardVerifyW, (UINT)kCourtyardVerifyH, D3DFMT_A8R8G8B8,
                                                   D3DPOOL_SYSTEMMEM, &sysSurf, nullptr));

    D3DCAPS9 devCaps{};
    if (setupOk) d3d->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &devCaps);
    bool canSm3 = setupOk &&
        (D3DSHADER_VERSION_MAJOR(devCaps.VertexShaderVersion) >= 3) &&
        (D3DSHADER_VERSION_MAJOR(devCaps.PixelShaderVersion) >= 3);
    D3DFORMAT chosenShadowFmt = D3DFMT_UNKNOWN;
    if (canSm3) {
        auto trySh = [&](D3DFORMAT rf) -> bool {
            return SUCCEEDED(d3d->CheckDeviceFormat(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, adapterFmt,
                                                    D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE, rf));
        };
        if (trySh(D3DFMT_R32F)) chosenShadowFmt = D3DFMT_R32F;
        else if (trySh(D3DFMT_G16R16F)) chosenShadowFmt = D3DFMT_G16R16F;
        else if (trySh(D3DFMT_A8R8G8B8)) chosenShadowFmt = D3DFMT_A8R8G8B8;
    }
    bool useSm3 = canSm3 && (chosenShadowFmt != D3DFMT_UNKNOWN);
    if (setupOk) {
        const char* hlslSrc = useSm3 ? kDx9CourtyardSm3Hlsl : kDx9CourtyardSm2Hlsl;
        const char* vsTgt = useSm3 ? "vs_3_0" : "vs_2_0";
        const char* psTgt = useSm3 ? "ps_3_0" : "ps_2_0";
        ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr; ID3DBlob* errB = nullptr;
        HRESULT hVs = pCompile(hlslSrc, std::strlen(hlslSrc), nullptr, nullptr, nullptr, "VSMain", vsTgt, 0, 0, &vsB, &errB);
        if (errB) { errB->Release(); errB = nullptr; }
        HRESULT hPs = pCompile(hlslSrc, std::strlen(hlslSrc), nullptr, nullptr, nullptr, "PSMain", psTgt, 0, 0, &psB, &errB);
        if (errB) { errB->Release(); errB = nullptr; }
        D3DVERTEXELEMENT9 elems[] = {
            { 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL,   0 },
            { 0, 24, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TANGENT,  0 },
            { 0, 36, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
            D3DDECL_END()
        };
        if (FAILED(hVs) || !vsB || FAILED(hPs) || !psB ||
            FAILED(dev->CreateVertexShader(reinterpret_cast<const DWORD*>(vsB->GetBufferPointer()), &m.vs)) ||
            FAILED(dev->CreatePixelShader(reinterpret_cast<const DWORD*>(psB->GetBufferPointer()), &m.ps)) ||
            FAILED(dev->CreateVertexDeclaration(elems, &m.decl))) {
            setupOk = false;
        }
        if (vsB) vsB->Release();
        if (psB) psB->Release();
    }

    if (setupOk && useSm3) {
        ID3DBlob* svsB = nullptr; ID3DBlob* spsB = nullptr; ID3DBlob* errB = nullptr;
        HRESULT h1 = pCompile(kDx9CourtyardShadowHlsl, std::strlen(kDx9CourtyardShadowHlsl), nullptr, nullptr, nullptr,
                              "ShadowVSMain", "vs_3_0", 0, 0, &svsB, &errB);
        if (errB) { errB->Release(); errB = nullptr; }
        HRESULT h2 = pCompile(kDx9CourtyardShadowHlsl, std::strlen(kDx9CourtyardShadowHlsl), nullptr, nullptr, nullptr,
                              "ShadowPSMain", "ps_3_0", 0, 0, &spsB, &errB);
        if (errB) { errB->Release(); errB = nullptr; }
        m.useSm3Shadow = SUCCEEDED(h1) && svsB && SUCCEEDED(h2) && spsB &&
            SUCCEEDED(dev->CreateVertexShader(reinterpret_cast<const DWORD*>(svsB->GetBufferPointer()), &m.shadowVs)) &&
            SUCCEEDED(dev->CreatePixelShader(reinterpret_cast<const DWORD*>(spsB->GetBufferPointer()), &m.shadowPs)) &&
            SUCCEEDED(dev->CreateTexture((UINT)kCourtyardVerifyShadowRes, (UINT)kCourtyardVerifyShadowRes,
                                         1, D3DUSAGE_RENDERTARGET, chosenShadowFmt, D3DPOOL_DEFAULT, &m.shadowTex, nullptr)) &&
            SUCCEEDED(m.shadowTex->GetSurfaceLevel(0, &m.shadowSurf)) &&
            SUCCEEDED(dev->CreateDepthStencilSurface((UINT)kCourtyardVerifyShadowRes, (UINT)kCourtyardVerifyShadowRes,
                                                     D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &m.shadowDepth, nullptr));
        if (svsB) svsB->Release();
        if (spsB) spsB->Release();
    }

    if (setupOk) {
        m.courtyardMesh = BuildCourtyardStaticGeometry(kDefaultTexSeed);
        UINT vbSize = (UINT)(m.courtyardMesh.vertices.size() * sizeof(SceneVertex));
        UINT ibSize = (UINT)(m.courtyardMesh.indices.size() * sizeof(uint16_t));
        if (FAILED(dev->CreateVertexBuffer(vbSize, 0, 0, D3DPOOL_MANAGED, &m.vb, nullptr)) ||
            FAILED(dev->CreateIndexBuffer(ibSize, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &m.ib, nullptr))) {
            setupOk = false;
        } else {
            void* p = nullptr;
            if (SUCCEEDED(m.vb->Lock(0, vbSize, &p, 0)) && p) {
                std::memcpy(p, m.courtyardMesh.vertices.data(), vbSize);
                m.vb->Unlock();
            } else setupOk = false;
            if (SUCCEEDED(m.ib->Lock(0, ibSize, &p, 0)) && p) {
                std::memcpy(p, m.courtyardMesh.indices.data(), ibSize);
                m.ib->Unlock();
            } else setupOk = false;
        }
    }

    if (setupOk) {
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            std::vector<uint8_t> albedo, normal;
            BuildCourtyardMaterialTextures((CourtyardMaterialId)mat, kCourtyardVerifyTexRes, kDefaultTexSeed, albedo, normal);
            if (!UploadDx9Rgba8Tex(dev, kCourtyardVerifyTexRes, albedo, &m.ctDiff[mat][MODE_RAW]) ||
                !UploadDx9Rgba8Tex(dev, kCourtyardVerifyTexRes, normal, &m.ctNorm[mat][MODE_RAW])) {
                setupOk = false;
                break;
            }
            if (totalUploads) *totalUploads += 2;
            size_t sz = 0;
            if (needMode[MODE_BC1] && UploadDx9BcTex(dev, kCourtyardVerifyTexRes, MODE_BC1, D3DFMT_DXT1, albedo, 8,  &m.ctDiff[mat][MODE_BC1], &sz) && totalUploads) (*totalUploads)++;
            if (needMode[MODE_BC3] && UploadDx9BcTex(dev, kCourtyardVerifyTexRes, MODE_BC3, D3DFMT_DXT5, albedo, 16, &m.ctDiff[mat][MODE_BC3], &sz) && totalUploads) (*totalUploads)++;
            if (needMode[MODE_BC5]) {
                // DXVK's ATI2 view swizzles sampled channels to (G,R,1,1), so
                // encode the normal with R/G pre-swapped for the courtyard
                // shader to read (nx,ny) back via .xy.  This is the same
                // compensation the classic verify shader applies for BC5.
                std::vector<uint8_t> swapped = normal;
                for (size_t i = 0; i + 1 < swapped.size(); i += 4) std::swap(swapped[i], swapped[i + 1]);
                if (UploadDx9BcTex(dev, kCourtyardVerifyTexRes, MODE_BC5, D3DFMT_ATI2, swapped, 16, &m.ctNorm[mat][MODE_BC5], &sz) && totalUploads) (*totalUploads)++;
            }
        }
    }

    auto renderDx9Courtyard = [&](TexMode mode, std::vector<float>* outRgba) -> bool {
        if (!setupOk) return false;
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            if (mode == MODE_BC5) {
                if (!m.ctDiff[mat][MODE_RAW] || !m.ctNorm[mat][MODE_BC5]) return false;
            } else if (mode != MODE_RAW) {
                if (!m.ctDiff[mat][mode] || !m.ctNorm[mat][MODE_RAW]) return false;
            } else {
                if (!m.ctDiff[mat][MODE_RAW] || !m.ctNorm[mat][MODE_RAW]) return false;
            }
        }
        dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0Fu);
        dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
        dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        for (DWORD s = 0; s < 3; s++) {
            dev->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, FALSE);
        }

        dev->SetRenderTarget(0, rtSurf);
        dev->SetDepthStencilSurface(dsSurf);
        D3DVIEWPORT9 vp{ 0, 0, (DWORD)kCourtyardVerifyW, (DWORD)kCourtyardVerifyH, 0.0f, 1.0f };
        dev->SetViewport(&vp);
        Dx9RenderCourtyardInternal(&m, kVerifyCameraTimeSec, mode, rtSurf, dsSurf);

        if (FAILED(dev->GetRenderTargetData(rtSurf, sysSurf))) return false;
        D3DLOCKED_RECT lr{};
        if (FAILED(sysSurf->LockRect(&lr, nullptr, D3DLOCK_READONLY)) || !lr.pBits) return false;
        *outRgba = Bgra8BytesToFloatRgba(static_cast<const uint8_t*>(lr.pBits),
                                         kCourtyardVerifyW, kCourtyardVerifyH, lr.Pitch);
        sysSurf->UnlockRect();
        return !outRgba->empty();
    };

    // Reference renders use textures decoded on the CPU from the exact encoded
    // bytes uploaded to the GPU, so the comparison isolates GPU BC decoding
    // from encoder loss.  This matters most for BC5 normals: small xy errors
    // change the normal-dependent shadow bias and flip lit/shadow regions,
    // which swamped the DX9 BC5 scene delta even though BC5 quad sampling
    // verified correctly.
    auto decodeBcToRgba = [&](TexMode mode, const std::vector<uint8_t>& src) -> std::vector<uint8_t> {
        const int sz = kCourtyardVerifyTexRes;
        // BC5 reference bytes must match the GPU upload, which pre-swaps R/G
        // for DXVK's ATI2 view swizzle (see the validation upload below).
        std::vector<uint8_t> swappedSrc;
        const std::vector<uint8_t>* encSrc = &src;
        if (mode == MODE_BC5) {
            swappedSrc = src;
            for (size_t i = 0; i + 1 < swappedSrc.size(); i += 4) std::swap(swappedSrc[i], swappedSrc[i + 1]);
            encSrc = &swappedSrc;
        }
        std::vector<uint8_t> enc = EncodeImageBCn(mode, *encSrc, sz, sz);
        const int bpb = (mode == MODE_BC1) ? 8 : 16;
        if ((int)enc.size() < ((sz / 4) * bpb) * (sz / 4)) return {};
        std::vector<uint8_t> out((size_t)sz * sz * 4, 0);
        for (int y = 0; y < sz; y += 4) {
            for (int x = 0; x < sz; x += 4) {
                const uint8_t* blk = enc.data() + (size_t)(y / 4) * ((sz / 4) * bpb) + (size_t)(x / 4) * bpb;
                if (mode == MODE_BC5) {
                    uint8_t rg[16 * 2];
                    bcdec_bc5(blk, rg, 8);
                    for (int i = 0; i < 16; i++) {
                        uint8_t* px = &out[((size_t)(y + i / 4) * sz + (x + i % 4)) * 4];
                        // Undo the R/G pre-swap so the reference texture holds
                        // (nx,ny) in RG, matching the RAW normal layout.
                        px[0] = rg[i * 2 + 1];
                        px[1] = rg[i * 2 + 0];
                        px[2] = 0;
                        px[3] = 255;
                    }
                } else {
                    uint8_t tmp[16 * 4];
                    if (mode == MODE_BC1) bcdec_bc1(blk, tmp, 16);
                    else if (mode == MODE_BC3) bcdec_bc3(blk, tmp, 16);
                    else bcdec_bc7(blk, tmp, 16);
                    for (int i = 0; i < 16; i++) {
                        uint8_t* px = &out[((size_t)(y + i / 4) * sz + (x + i % 4)) * 4];
                        std::memcpy(px, &tmp[i * 4], 4);
                    }
                }
            }
        }
        return out;
    };

    auto renderDx9CourtyardDecodedRef = [&](TexMode mode, std::vector<float>* outRgba) -> bool {
        IDirect3DTexture9* swappedDiff[MAT_COUNT] = {};
        IDirect3DTexture9* swappedNorm[MAT_COUNT] = {};
        IDirect3DTexture9* decodedTex[MAT_COUNT] = {};
        bool ok = setupOk;
        for (int mat = 0; ok && mat < MAT_COUNT; mat++) {
            std::vector<uint8_t> albedo, normal;
            BuildCourtyardMaterialTextures((CourtyardMaterialId)mat, kCourtyardVerifyTexRes, kDefaultTexSeed, albedo, normal);
            std::vector<uint8_t> decoded = decodeBcToRgba(mode, (mode == MODE_BC5) ? normal : albedo);
            if (decoded.empty() || !UploadDx9Rgba8Tex(dev, kCourtyardVerifyTexRes, decoded, &decodedTex[mat])) {
                ok = false;
                break;
            }
            if (mode == MODE_BC5) {
                swappedNorm[mat] = m.ctNorm[mat][MODE_RAW];
                m.ctNorm[mat][MODE_RAW] = decodedTex[mat];
            } else {
                swappedDiff[mat] = m.ctDiff[mat][MODE_RAW];
                m.ctDiff[mat][MODE_RAW] = decodedTex[mat];
            }
        }
        bool rendered = ok && renderDx9Courtyard(MODE_RAW, outRgba);
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            if (swappedDiff[mat]) m.ctDiff[mat][MODE_RAW] = swappedDiff[mat];
            if (swappedNorm[mat]) m.ctNorm[mat][MODE_RAW] = swappedNorm[mat];
            if (decodedTex[mat]) decodedTex[mat]->Release();
        }
        return rendered;
    };

    for (const auto& sp : specs) {
        if (!needMode[sp.texMode]) continue;
        if (progress) progress->BeginCase(sp.caseName, sp.diagFmt, "courtyard");
        if (contentHash) *contentHash = Dx9Fnv1aStr(*contentHash, sp.caseName);
        double t0 = CourtyardSteadyNowMs();
        std::vector<float> refRgba;
        bool refOk = renderDx9CourtyardDecodedRef(sp.texMode, &refRgba);
        if (!refOk) {
            recordRow(MakeCourtyardFailedRow(sp, "courtyard_render_failed", (int)(CourtyardSteadyNowMs() - t0)), false);
            continue;
        }
        std::vector<float> gpuRgba;
        bool gpuOk = renderDx9Courtyard(sp.texMode, &gpuRgba);
        int ms = (int)(CourtyardSteadyNowMs() - t0);
        if (!gpuOk) {
            recordRow(MakeCourtyardFailedRow(sp, "courtyard_render_failed", ms), false);
            continue;
        }
        ResultRow r = EvaluateCourtyardComparison(
            sp, refRgba.data(), gpuRgba.data(),
            kCourtyardVerifyW, kCourtyardVerifyH, ms,
            "dx9", VariantArchTag(), opt.dump_png);
        if (!capOkMode[sp.texMode]) r.forced = true;
        recordRow(r, false);
    }

    dev->SetRenderTarget(0, prevRt);
    dev->SetDepthStencilSurface(prevDs);
    if (prevRt) prevRt->Release();
    if (prevDs) prevDs->Release();

    for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            if (m.ctDiff[mat][i]) m.ctDiff[mat][i]->Release();
            if (m.ctNorm[mat][i]) m.ctNorm[mat][i]->Release();
        }
    }
    if (m.shadowSurf)  m.shadowSurf->Release();
    if (m.shadowTex)   m.shadowTex->Release();
    if (m.shadowDepth) m.shadowDepth->Release();
    if (m.shadowPs)    m.shadowPs->Release();
    if (m.shadowVs)    m.shadowVs->Release();
    if (m.ib)   m.ib->Release();
    if (m.vb)   m.vb->Release();
    if (m.decl) m.decl->Release();
    if (m.ps)   m.ps->Release();
    if (m.vs)   m.vs->Release();
    if (sysSurf) sysSurf->Release();
    if (dsSurf)  dsSurf->Release();
    if (rtSurf)  rtSurf->Release();
}

bool Dx9BenchContext::Init(HWND renderHwnd, int w, int h, BenchScene scene, TexPreset preset, int resolution,
                           int presentInterval, uint32_t texSeed,
                           const ApiCapabilities& caps, std::string* errOut, ShaderDiagLog* diagOut) {
    Shutdown();
    ShaderDiagLog localDiag;
    ShaderDiagLog* diag = diagOut ? diagOut : &localDiag;
    diag->Clear();

    PFN_Direct3DCreate9 pCreate9 = LoadD3D9Create();
    PFN_D3DCompile9 pCompile = LoadD3DCompile9();
    if (!pCreate9 || !pCompile) {
        diag->Record("dx9", "loader", "d3d9/d3dcompiler", (uint32_t)E_FAIL, "none",
                     !pCreate9 ? "d3d9.dll unavailable" : "d3dcompiler_47.dll unavailable");
        if (errOut) *errOut = diag->BuildErrorSummary();
        return false;
    }

    auto* m = new Dx9BenchImpl();
    m->hwnd = renderHwnd;
    m->width = std::max(1, w);
    m->height = std::max(1, h);
    m->scene = scene;
    m->presentInterval = presentInterval;
    m->texSeed = texSeed;
    m->d3d = pCreate9(D3D_SDK_VERSION);
    HRESULT devHr = S_OK;
    if (!m->d3d || !CreateDx9DeviceOnHwnd(m->d3d, renderHwnd, (UINT)m->width, (UINT)m->height, true, &m->dev, nullptr, &devHr, presentInterval)) {
        diag->Record("dx9", "bench_create_device", "HAL", (uint32_t)(m->d3d ? devHr : E_FAIL), "none",
                     "Failed to create Direct3D 9 swapchain device on viewport");
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    D3DCAPS9 devCaps{};
    m->dev->GetDeviceCaps(&devCaps);
    int vsMaj = D3DSHADER_VERSION_MAJOR(devCaps.VertexShaderVersion);
    int vsMin = D3DSHADER_VERSION_MINOR(devCaps.VertexShaderVersion);
    int psMaj = D3DSHADER_VERSION_MAJOR(devCaps.PixelShaderVersion);
    int psMin = D3DSHADER_VERSION_MINOR(devCaps.PixelShaderVersion);
    char capsBuf[64];
    std::snprintf(capsBuf, sizeof(capsBuf), "vs=%d.%d,ps=%d.%d", vsMaj, vsMin, psMaj, psMin);
    std::string capsStr(capsBuf);

    bool canSm3 = (vsMaj >= 3 && psMaj >= 3);
    const char* vsTarget = canSm3 ? "vs_3_0" : "vs_2_0";
    const char* psTarget = canSm3 ? "ps_3_0" : "ps_2_0";
    m->shaderModelLabel = canSm3 ? "SM3 (vs_3_0/ps_3_0)" : "SM2 (vs_2_0/ps_2_0)";

    // Probe SM3 shadow RT format when Courtyard + SM3
    D3DDISPLAYMODE dm{};
    if (FAILED(m->d3d->GetAdapterDisplayMode(D3DADAPTER_DEFAULT, &dm))) dm.Format = D3DFMT_X8R8G8B8;
    D3DFORMAT chosenShadowFmt = D3DFMT_UNKNOWN;
    if (scene == SCENE_COURTYARD && canSm3) {
        auto tryShRt = [&](D3DFORMAT rf) -> bool {
            return SUCCEEDED(m->d3d->CheckDeviceFormat(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, dm.Format,
                                                       D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE, rf));
        };
        if (tryShRt(D3DFMT_R32F)) chosenShadowFmt = D3DFMT_R32F;
        else if (tryShRt(D3DFMT_G16R16F)) chosenShadowFmt = D3DFMT_G16R16F;
        else if (tryShRt(D3DFMT_A8R8G8B8)) chosenShadowFmt = D3DFMT_A8R8G8B8;
    }
    bool useCourtyardSm3 = (scene == SCENE_COURTYARD && canSm3 && chosenShadowFmt != D3DFMT_UNKNOWN);
    if (scene == SCENE_COURTYARD && canSm3 && !useCourtyardSm3) {
        m->shaderModelLabel = "SM2 (vs_2_0/ps_2_0 fallback, no shadow RT)";
        vsTarget = "vs_2_0";
        psTarget = "ps_2_0";
    }

    const char* hlslSrc = (scene == SCENE_CUBE)
        ? kDx9CubeHlsl
        : (useCourtyardSm3 ? kDx9CourtyardSm3Hlsl : kDx9CourtyardSm2Hlsl);

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    ID3DBlob* errBlob = nullptr;

    HRESULT hrVsC = pCompile(hlslSrc, std::strlen(hlslSrc), nullptr, nullptr, nullptr,
                             "VSMain", vsTarget, 0, 0, &vsBlob, &errBlob);
    diag->Record("dx9", "bench_compile_vs", vsTarget, (uint32_t)hrVsC, capsStr, Dx9BlobMsg(errBlob));
    if (errBlob) { errBlob->Release(); errBlob = nullptr; }

    HRESULT hrPsC = pCompile(hlslSrc, std::strlen(hlslSrc), nullptr, nullptr, nullptr,
                             "PSMain", psTarget, 0, 0, &psBlob, &errBlob);
    diag->Record("dx9", "bench_compile_ps", psTarget, (uint32_t)hrPsC, capsStr, Dx9BlobMsg(errBlob));
    if (errBlob) { errBlob->Release(); errBlob = nullptr; }

    if (FAILED(hrVsC) || !vsBlob || FAILED(hrPsC) || !psBlob) {
        if (vsBlob) vsBlob->Release();
        if (psBlob) psBlob->Release();
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    HRESULT hrVs = m->dev->CreateVertexShader(reinterpret_cast<const DWORD*>(vsBlob->GetBufferPointer()), &m->vs);
    diag->Record("dx9", "bench_create_vs", vsTarget, (uint32_t)hrVs, capsStr, FAILED(hrVs) ? "CreateVertexShader failed" : "");
    HRESULT hrPs = m->dev->CreatePixelShader(reinterpret_cast<const DWORD*>(psBlob->GetBufferPointer()), &m->ps);
    diag->Record("dx9", "bench_create_ps", psTarget, (uint32_t)hrPs, capsStr, FAILED(hrPs) ? "CreatePixelShader failed" : "");
    vsBlob->Release();
    psBlob->Release();

    // Optional SM3 shadow pass setup for Courtyard
    if (useCourtyardSm3) {
        ID3DBlob* svsB = nullptr;
        ID3DBlob* spsB = nullptr;
        HRESULT hr1 = pCompile(kDx9CourtyardShadowHlsl, std::strlen(kDx9CourtyardShadowHlsl), nullptr, nullptr, nullptr,
                               "ShadowVSMain", "vs_3_0", 0, 0, &svsB, &errBlob);
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }
        HRESULT hr2 = pCompile(kDx9CourtyardShadowHlsl, std::strlen(kDx9CourtyardShadowHlsl), nullptr, nullptr, nullptr,
                               "ShadowPSMain", "ps_3_0", 0, 0, &spsB, &errBlob);
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }

        bool shOk = SUCCEEDED(hr1) && svsB && SUCCEEDED(hr2) && spsB &&
                    SUCCEEDED(m->dev->CreateVertexShader(reinterpret_cast<const DWORD*>(svsB->GetBufferPointer()), &m->shadowVs)) &&
                    SUCCEEDED(m->dev->CreatePixelShader(reinterpret_cast<const DWORD*>(spsB->GetBufferPointer()), &m->shadowPs)) &&
                    SUCCEEDED(m->dev->CreateTexture((UINT)Dx9BenchImpl::kShadowSize, (UINT)Dx9BenchImpl::kShadowSize,
                                                    1, D3DUSAGE_RENDERTARGET, chosenShadowFmt, D3DPOOL_DEFAULT, &m->shadowTex, nullptr)) &&
                    SUCCEEDED(m->shadowTex->GetSurfaceLevel(0, &m->shadowSurf)) &&
                    SUCCEEDED(m->dev->CreateDepthStencilSurface((UINT)Dx9BenchImpl::kShadowSize, (UINT)Dx9BenchImpl::kShadowSize,
                                                                D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &m->shadowDepth, nullptr));
        if (svsB) svsB->Release();
        if (spsB) spsB->Release();
        m->useSm3Shadow = shOk;
        if (!shOk) {
            diag->Record("dx9", "bench_shadow_setup", "vs_3_0/ps_3_0", (uint32_t)E_FAIL, capsStr, "Shadow RT fallback disabled");
        }
    }

    D3DVERTEXELEMENT9 elems[] = {
        { 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 12, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL,   0 },
        { 0, 24, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TANGENT,  0 },
        { 0, 36, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        D3DDECL_END()
    };
    HRESULT hrDecl = m->dev->CreateVertexDeclaration(elems, &m->decl);
    diag->Record("dx9", "bench_create_vdecl", "mesh", (uint32_t)hrDecl, capsStr, FAILED(hrDecl) ? "CreateVertexDeclaration failed" : "");

    if (FAILED(hrVs) || !m->vs || FAILED(hrPs) || !m->ps || FAILED(hrDecl) || !m->decl) {
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    const void* vbPtr = nullptr;
    UINT vbSize = 0;
    const void* ibPtr = nullptr;
    UINT ibSize = 0;

    static const Dx9CubeVert kCubeVerts[] = {
        {-1,-1,-1,  0,0,-1, 1,0,0, 0,1}, {-1, 1,-1,  0,0,-1, 1,0,0, 0,0}, { 1, 1,-1,  0,0,-1, 1,0,0, 1,0}, { 1,-1,-1,  0,0,-1, 1,0,0, 1,1},
        { 1,-1, 1,  0,0, 1,-1,0,0, 0,1}, { 1, 1, 1,  0,0, 1,-1,0,0, 0,0}, {-1, 1, 1,  0,0, 1,-1,0,0, 1,0}, {-1,-1, 1,  0,0, 1,-1,0,0, 1,1},
        {-1,-1, 1, -1,0, 0, 0,0,-1, 0,1}, {-1, 1, 1, -1,0, 0, 0,0,-1, 0,0}, {-1, 1,-1, -1,0, 0, 0,0,-1, 1,0}, {-1,-1,-1, -1,0, 0, 0,0,-1, 1,1},
        { 1,-1,-1,  1,0, 0, 0,0, 1, 0,1}, { 1, 1,-1,  1,0, 0, 0,0, 1, 0,0}, { 1, 1, 1,  1,0, 0, 0,0, 1, 1,0}, { 1,-1, 1,  1,0, 0, 0,0, 1, 1,1},
        {-1, 1,-1,  0,1, 0, 1,0,0, 0,1}, {-1, 1, 1,  0,1, 0, 1,0,0, 0,0}, { 1, 1, 1,  0,1, 0, 1,0,0, 1,0}, { 1, 1,-1,  0,1, 0, 1,0,0, 1,1},
        {-1,-1, 1,  0,-1,0, 1,0,0, 0,1}, {-1,-1,-1,  0,-1,0, 1,0,0, 0,0}, { 1,-1,-1,  0,-1,0, 1,0,0, 1,0}, { 1,-1, 1,  0,-1,0, 1,0,0, 1,1},
    };
    static const uint16_t kCubeInds[] = {
        0,1,2, 0,2,3, 4,5,6, 4,6,7, 8,9,10, 8,10,11,
        12,13,14, 12,14,15, 16,17,18, 16,18,19, 20,21,22, 20,22,23
    };

    if (scene == SCENE_CUBE) {
        vbPtr = kCubeVerts;
        vbSize = (UINT)sizeof(kCubeVerts);
        ibPtr = kCubeInds;
        ibSize = (UINT)sizeof(kCubeInds);
        m->drawCallsPerFrame = 1;
        m->triangleCount = 12;
    } else {
        m->courtyardMesh = BuildCourtyardStaticGeometry(texSeed);
        vbPtr = m->courtyardMesh.vertices.data();
        vbSize = (UINT)(m->courtyardMesh.vertices.size() * sizeof(SceneVertex));
        ibPtr = m->courtyardMesh.indices.data();
        ibSize = (UINT)(m->courtyardMesh.indices.size() * sizeof(uint16_t));
        BuildCourtyardDrawList(m->courtyardMesh, 0.0f, m->courtyardDraws, m->courtyardLights);
        m->drawCallsPerFrame = (int)m->courtyardDraws.size();
        int tris = 0;
        for (const auto& d : m->courtyardDraws) tris += (int)(d.indexCount / 3);
        m->triangleCount = tris;
    }

    HRESULT hrVb = m->dev->CreateVertexBuffer(vbSize, 0, 0, D3DPOOL_MANAGED, &m->vb, nullptr);
    diag->Record("dx9", "bench_create_vb", "mesh", (uint32_t)hrVb, capsStr, FAILED(hrVb) ? "CreateVertexBuffer failed" : "");
    if (SUCCEEDED(hrVb) && m->vb) {
        void* p = nullptr;
        if (SUCCEEDED(m->vb->Lock(0, vbSize, &p, 0))) {
            std::memcpy(p, vbPtr, vbSize);
            m->vb->Unlock();
        }
    }
    HRESULT hrIb = m->dev->CreateIndexBuffer(ibSize, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &m->ib, nullptr);
    diag->Record("dx9", "bench_create_ib", "mesh", (uint32_t)hrIb, capsStr, FAILED(hrIb) ? "CreateIndexBuffer failed" : "");
    if (SUCCEEDED(hrIb) && m->ib) {
        void* p = nullptr;
        if (SUCCEEDED(m->ib->Lock(0, ibSize, &p, 0))) {
            std::memcpy(p, ibPtr, ibSize);
            m->ib->Unlock();
        }
    }
    if (FAILED(hrVb) || !m->vb || FAILED(hrIb) || !m->ib) {
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    impl = m;
    if (!BuildTextures(preset, resolution, texSeed, caps)) {
        if (errOut) *errOut = "Failed to build Direct3D 9 baseline RGBA8 texture";
        Shutdown();
        return false;
    }
    return true;
}

bool Dx9BenchContext::BuildTextures(TexPreset preset, int resolution, uint32_t texSeed, const ApiCapabilities& caps) {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    if (!m || !m->dev) return false;
    m->texSeed = texSeed;

    for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
        if (m->texs[i]) { m->texs[i]->Release(); m->texs[i] = nullptr; }
        m->vram[i] = 0;
        m->ctDiffVram[i] = 0;
        m->ctNormVram[i] = 0;
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            if (m->ctDiff[mat][i]) { m->ctDiff[mat][i]->Release(); m->ctDiff[mat][i] = nullptr; }
            if (m->ctNorm[mat][i]) { m->ctNorm[mat][i]->Release(); m->ctNorm[mat][i] = nullptr; }
        }
    }

    if (m->scene == SCENE_CUBE) {
        std::vector<uint8_t> albedo, normal;
        BuildProceduralGameTextures(preset, resolution, albedo, normal);

        if (UploadDx9Rgba8Tex(m->dev, resolution, albedo, &m->texs[MODE_RAW])) {
            m->vram[MODE_RAW] = albedo.size();
        }
        size_t sz = 0;
        if (caps.fmtSupported[DIAG_BC1] && UploadDx9BcTex(m->dev, resolution, MODE_BC1, D3DFMT_DXT1, albedo, 8, &m->texs[MODE_BC1], &sz)) {
            m->vram[MODE_BC1] = sz;
        }
        if (caps.fmtSupported[DIAG_BC3] && UploadDx9BcTex(m->dev, resolution, MODE_BC3, D3DFMT_DXT5, albedo, 16, &m->texs[MODE_BC3], &sz)) {
            m->vram[MODE_BC3] = sz;
        }
        if (caps.fmtSupported[DIAG_BC5] && UploadDx9BcTex(m->dev, resolution, MODE_BC5, D3DFMT_ATI2, normal, 16, &m->texs[MODE_BC5], &sz)) {
            m->vram[MODE_BC5] = sz;
        }
        return m->texs[MODE_RAW] != nullptr;
    }

    // Temple Courtyard: 4 seeded materials; BC5 step keeps RGBA8 diffuse + ATI2 normal
    for (int mat = 0; mat < MAT_COUNT; mat++) {
        std::vector<uint8_t> albedo, normal;
        BuildCourtyardMaterialTextures((CourtyardMaterialId)mat, resolution, texSeed, albedo, normal);

        if (!UploadDx9Rgba8Tex(m->dev, resolution, albedo, &m->ctDiff[mat][MODE_RAW])) return false;
        if (!UploadDx9Rgba8Tex(m->dev, resolution, normal, &m->ctNorm[mat][MODE_RAW])) return false;
        m->ctDiffVram[MODE_RAW] += albedo.size();
        m->ctNormVram[MODE_RAW] += normal.size();

        size_t sz = 0;
        if (caps.fmtSupported[DIAG_BC1] &&
            UploadDx9BcTex(m->dev, resolution, MODE_BC1, D3DFMT_DXT1, albedo, 8, &m->ctDiff[mat][MODE_BC1], &sz)) {
            m->ctDiffVram[MODE_BC1] += sz;
        }
        if (caps.fmtSupported[DIAG_BC3] &&
            UploadDx9BcTex(m->dev, resolution, MODE_BC3, D3DFMT_DXT5, albedo, 16, &m->ctDiff[mat][MODE_BC3], &sz)) {
            m->ctDiffVram[MODE_BC3] += sz;
        }
        if (caps.fmtSupported[DIAG_BC5]) {
            // Pre-swap R/G for DXVK's ATI2 (G,R,1,1) view swizzle; see the
            // courtyard validation upload for the full note.
            std::vector<uint8_t> swapped = normal;
            for (size_t i = 0; i + 1 < swapped.size(); i += 4) std::swap(swapped[i], swapped[i + 1]);
            if (UploadDx9BcTex(m->dev, resolution, MODE_BC5, D3DFMT_ATI2, swapped, 16, &m->ctNorm[mat][MODE_BC5], &sz)) {
                m->ctNormVram[MODE_BC5] += sz;
            }
        }
    }
    if (m->ctDiffVram[MODE_BC1] > 0) m->ctNormVram[MODE_BC1] = m->ctNormVram[MODE_RAW];
    if (m->ctDiffVram[MODE_BC3] > 0) m->ctNormVram[MODE_BC3] = m->ctNormVram[MODE_RAW];
    if (m->ctNormVram[MODE_BC5] > 0) m->ctDiffVram[MODE_BC5] = m->ctDiffVram[MODE_RAW];
    return m->ctDiff[0][MODE_RAW] != nullptr;
}

bool Dx9BenchContext::HasMode(TexMode mode) const {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    if (!m || mode < 0 || mode >= MODE_INTERACTIVE_COUNT) return false;
    if (m->scene == SCENE_CUBE) return m->texs[mode] != nullptr;
    if (mode == MODE_BC5) return m->ctNorm[0][MODE_BC5] != nullptr && m->ctDiff[0][MODE_RAW] != nullptr;
    return m->ctDiff[0][mode] != nullptr;
}

size_t Dx9BenchContext::ModeDiffVramBytes(TexMode mode) const {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    if (!m || mode < 0 || mode >= MODE_INTERACTIVE_COUNT) return 0;
    if (m->scene == SCENE_CUBE) return (mode == MODE_BC5) ? 0 : m->vram[mode];
    return m->ctDiffVram[mode];
}

size_t Dx9BenchContext::ModeNormVramBytes(TexMode mode) const {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    if (!m || mode < 0 || mode >= MODE_INTERACTIVE_COUNT) return 0;
    if (m->scene == SCENE_CUBE) return (mode == MODE_BC5) ? m->vram[mode] : 0;
    return m->ctNormVram[mode];
}

size_t Dx9BenchContext::ModeVramBytes(TexMode mode) const {
    return ModeDiffVramBytes(mode) + ModeNormVramBytes(mode);
}

const char* Dx9BenchContext::ActiveShaderModel() const {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    return m ? m->shaderModelLabel.c_str() : "Unknown";
}

int Dx9BenchContext::DrawCallsPerFrame() const {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    return m ? m->drawCallsPerFrame : 1;
}

int Dx9BenchContext::TriangleCount() const {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    return m ? m->triangleCount : 12;
}

void Dx9BenchContext::Resize(int w, int h) {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    if (!m || !m->dev || w < 1 || h < 1) return;
    if (m->width == w && m->height == h) return;
    m->width = w;
    m->height = h;
    // Release D3DPOOL_DEFAULT shadow resources across Reset, then recreate if needed
    if (m->shadowSurf)  { m->shadowSurf->Release();  m->shadowSurf = nullptr; }
    if (m->shadowTex)   { m->shadowTex->Release();   m->shadowTex = nullptr; }
    if (m->shadowDepth) { m->shadowDepth->Release(); m->shadowDepth = nullptr; }

    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = m->hwnd;
    pp.BackBufferWidth = (UINT)w;
    pp.BackBufferHeight = (UINT)h;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    pp.PresentationInterval = (m->presentInterval != 0) ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
    if (SUCCEEDED(m->dev->Reset(&pp)) && m->useSm3Shadow) {
        D3DFORMAT chosenShadowFmt = D3DFMT_R32F;
        if (FAILED(m->dev->CreateTexture((UINT)Dx9BenchImpl::kShadowSize, (UINT)Dx9BenchImpl::kShadowSize,
                                         1, D3DUSAGE_RENDERTARGET, chosenShadowFmt, D3DPOOL_DEFAULT, &m->shadowTex, nullptr))) {
            chosenShadowFmt = D3DFMT_A8R8G8B8;
            if (FAILED(m->dev->CreateTexture((UINT)Dx9BenchImpl::kShadowSize, (UINT)Dx9BenchImpl::kShadowSize,
                                             1, D3DUSAGE_RENDERTARGET, chosenShadowFmt, D3DPOOL_DEFAULT, &m->shadowTex, nullptr))) {
                m->shadowTex = nullptr;
            }
        }
        bool ok = m->shadowTex &&
                  SUCCEEDED(m->shadowTex->GetSurfaceLevel(0, &m->shadowSurf)) &&
                  SUCCEEDED(m->dev->CreateDepthStencilSurface((UINT)Dx9BenchImpl::kShadowSize, (UINT)Dx9BenchImpl::kShadowSize,
                                                              D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &m->shadowDepth, nullptr));
        if (!ok) {
            if (m->shadowSurf) { m->shadowSurf->Release(); m->shadowSurf = nullptr; }
            if (m->shadowTex)  { m->shadowTex->Release();  m->shadowTex = nullptr; }
            if (m->shadowDepth){ m->shadowDepth->Release();m->shadowDepth = nullptr; }
            m->useSm3Shadow = false;
        }
    }
}

void Dx9BenchContext::RenderFrame(float /*dt*/, float angle, float sceneTimeSec, TexMode activeMode) {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    if (!m || !m->dev) return;

    D3DVIEWPORT9 vp{ 0, 0, (DWORD)m->width, (DWORD)m->height, 0.0f, 1.0f };
    m->dev->SetViewport(&vp);

    if (m->scene == SCENE_CUBE) {
        Dx9RenderCubeInternal(m, angle, activeMode);
    } else {
        IDirect3DSurface9* mainRt = nullptr;
        IDirect3DSurface9* mainDs = nullptr;
        m->dev->GetRenderTarget(0, &mainRt);
        m->dev->GetDepthStencilSurface(&mainDs);
        Dx9RenderCourtyardInternal(m, sceneTimeSec, activeMode, mainRt, mainDs);
        if (mainRt) mainRt->Release();
        if (mainDs) mainDs->Release();
    }

    m->dev->Present(nullptr, nullptr, nullptr, nullptr);
}

bool Dx9BenchContext::CaptureCameraChecksum(float cameraTimeSec, TexMode activeMode,
                                            std::string* outToken, const char* optionalPngPath) {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    if (!m || !m->dev || !outToken) return false;

    const int cw = std::max(1, m->width);
    const int ch = std::max(1, m->height);
    IDirect3DSurface9* rtSurf = nullptr;
    IDirect3DSurface9* dsSurf = nullptr;
    IDirect3DSurface9* sysSurf = nullptr;
    if (FAILED(m->dev->CreateRenderTarget((UINT)cw, (UINT)ch, D3DFMT_A8R8G8B8,
                                          D3DMULTISAMPLE_NONE, 0, FALSE, &rtSurf, nullptr)) ||
        FAILED(m->dev->CreateDepthStencilSurface((UINT)cw, (UINT)ch, D3DFMT_D24S8,
                                                   D3DMULTISAMPLE_NONE, 0, TRUE, &dsSurf, nullptr)) ||
        FAILED(m->dev->CreateOffscreenPlainSurface((UINT)cw, (UINT)ch, D3DFMT_A8R8G8B8,
                                                   D3DPOOL_SYSTEMMEM, &sysSurf, nullptr))) {
        if (rtSurf) rtSurf->Release();
        if (dsSurf) dsSurf->Release();
        if (sysSurf) sysSurf->Release();
        return false;
    }

    IDirect3DSurface9* prevRt = nullptr;
    IDirect3DSurface9* prevDs = nullptr;
    m->dev->GetRenderTarget(0, &prevRt);
    m->dev->GetDepthStencilSurface(&prevDs);

    m->dev->SetRenderTarget(0, rtSurf);
    m->dev->SetDepthStencilSurface(dsSurf);
    D3DVIEWPORT9 vp{ 0, 0, (DWORD)cw, (DWORD)ch, 0.0f, 1.0f };
    m->dev->SetViewport(&vp);

    if (m->scene == SCENE_CUBE) {
        Dx9RenderCubeInternal(m, cameraTimeSec * 0.75f, activeMode);
    } else {
        Dx9RenderCourtyardInternal(m, cameraTimeSec, activeMode, rtSurf, dsSurf);
    }

    m->dev->SetRenderTarget(0, prevRt);
    m->dev->SetDepthStencilSurface(prevDs);
    if (prevRt) prevRt->Release();
    if (prevDs) prevDs->Release();

    bool ok = false;
    if (SUCCEEDED(m->dev->GetRenderTargetData(rtSurf, sysSurf))) {
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(sysSurf->LockRect(&lr, nullptr, D3DLOCK_READONLY)) && lr.pBits) {
            std::vector<uint8_t> rgba((size_t)cw * (size_t)ch * 4u);
            const uint8_t* srcBase = static_cast<const uint8_t*>(lr.pBits);
            for (int y = 0; y < ch; y++) {
                const uint8_t* src = srcBase + (size_t)y * lr.Pitch;
                uint8_t* dst = rgba.data() + (size_t)y * (size_t)cw * 4u;
                for (int x = 0; x < cw; x++) {
                    dst[x * 4 + 0] = src[x * 4 + 2];
                    dst[x * 4 + 1] = src[x * 4 + 1];
                    dst[x * 4 + 2] = src[x * 4 + 0];
                    dst[x * 4 + 3] = 255u;
                }
            }
            sysSurf->UnlockRect();
            RgbaChecksum cs = ComputeRgba8Checksum(rgba.data(), cw, ch);
            char prefix[64];
            std::snprintf(prefix, sizeof(prefix), "t=%.2fs (%s): ", cameraTimeSec, kModeNames[activeMode]);
            *outToken = std::string(prefix) + FormatRgbaChecksumToken(cs);
            if (optionalPngPath && optionalPngPath[0]) {
                WritePngBytes(optionalPngPath, rgba.data(), cw, ch, 4);
            }
            ok = true;
        }
    }

    sysSurf->Release();
    dsSurf->Release();
    rtSurf->Release();
    return ok;
}

void Dx9BenchContext::Shutdown() {
    auto* m = static_cast<Dx9BenchImpl*>(impl);
    if (!m) return;
    for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
        if (m->texs[i]) m->texs[i]->Release();
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            if (m->ctDiff[mat][i]) m->ctDiff[mat][i]->Release();
            if (m->ctNorm[mat][i]) m->ctNorm[mat][i]->Release();
        }
    }
    if (m->shadowSurf)  m->shadowSurf->Release();
    if (m->shadowTex)   m->shadowTex->Release();
    if (m->shadowDepth) m->shadowDepth->Release();
    if (m->shadowPs)    m->shadowPs->Release();
    if (m->shadowVs)    m->shadowVs->Release();
    if (m->ib) m->ib->Release();
    if (m->vb) m->vb->Release();
    if (m->decl) m->decl->Release();
    if (m->ps) m->ps->Release();
    if (m->vs) m->vs->Release();
    if (m->dev) m->dev->Release();
    if (m->d3d) m->d3d->Release();
    delete m;
    impl = nullptr;
}

} // namespace bcn
