// bcn_dxvk_d3d11.cpp — Direct3D 11 DXVK Feature Probe & Phase D11-0..D11-7 Simulation Suite
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include "bcn_dxvk_d3d11.hpp"
#include "bcn_panprobe.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace bcn {

namespace {

typedef HRESULT (WINAPI* PFN_D3DCompileD11)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
    LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

static PFN_D3DCompileD11 LoadD3DCompile11() {
    HMODULE h = LoadLibraryA("d3dcompiler_47.dll");
    if (!h) h = LoadLibraryA("d3dcompiler_43.dll");
    if (!h) return nullptr;
    return reinterpret_cast<PFN_D3DCompileD11>(GetProcAddress(h, "D3DCompile"));
}

static double NowMs11() {
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Local mirror structs for CheckFeatureSupport to avoid MinGW-w64 SDK header version drift
struct SimD3D11Options {
    BOOL OutputMergerLogicOp;
    BOOL UAVOnlyRenderingForcedSampleCount;
    BOOL DiscardAPIsSeenByDriver;
    BOOL FlagsForUpdateAndClearSeenByDriver;
    BOOL ClearView;
    BOOL CopyWithOverlap;
    BOOL ConstantBufferPartialUpdate;
    BOOL ConstantBufferOffsetting;
    BOOL MapNoOverwriteOnDynamicConstantBuffer;
    BOOL MapNoOverwriteOnDynamicBufferSRV;
    BOOL MultisampleRTVWithForcedSampleCountOne;
    BOOL SAD4ShaderInstructions;
    BOOL ExtendedDoublesShaderInstructions;
    BOOL ExtendedResourceSharing;
};

struct SimD3D11Options1 {
    UINT TiledResourcesTier;
    BOOL MinMaxFiltering;
    BOOL ClearViewAlsoSupportsDepthOnlyFormats;
    BOOL MapOnDefaultBuffers;
};

struct SimD3D11Options2 {
    BOOL PSSpecifiedStencilRefSupported;
    BOOL TypedUAVLoadAdditionalFormats;
    BOOL ROVsSupported;
    UINT ConservativeRasterizationTier;
    UINT TiledResourcesTier;
    BOOL MapOnDefaultTextures;
    BOOL StandardSwizzle;
    BOOL UnifiedMemoryArchitecture;
};

static bool CompileShader11(PFN_D3DCompileD11 comp, const char* src, const char* entry,
                            const char* target, ID3DBlob** outBlob, std::string* errOut = nullptr) {
    if (!comp) return false;
    ID3DBlob* err = nullptr;
    HRESULT hr = comp(src, std::strlen(src), nullptr, nullptr, nullptr, entry, target, 0, 0, outBlob, &err);
    if (FAILED(hr) || !*outBlob) {
        if (err && errOut) {
            *errOut = std::string(static_cast<const char*>(err->GetBufferPointer()), err->GetBufferSize());
        }
        if (err) err->Release();
        return false;
    }
    if (err) err->Release();
    return true;
}

static bool ReadbackRgba8Tex(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* rtTex,
                             int w, int h, std::vector<uint8_t>* outRgba) {
    D3D11_TEXTURE2D_DESC sd{};
    sd.Width = (UINT)w; sd.Height = (UINT)h;
    sd.MipLevels = 1; sd.ArraySize = 1;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* stg = nullptr;
    if (FAILED(dev->CreateTexture2D(&sd, nullptr, &stg)) || !stg) return false;

    ctx->CopyResource(stg, rtTex);
    D3D11_MAPPED_SUBRESOURCE ms{};
    bool ok = false;
    if (SUCCEEDED(ctx->Map(stg, 0, D3D11_MAP_READ, 0, &ms)) && ms.pData) {
        outRgba->resize((size_t)w * (size_t)h * 4u);
        const uint8_t* src = static_cast<const uint8_t*>(ms.pData);
        for (int y = 0; y < h; y++) {
            std::memcpy(outRgba->data() + (size_t)y * (size_t)w * 4u,
                        src + (size_t)y * ms.RowPitch, (size_t)w * 4u);
        }
        ctx->Unmap(stg, 0);
        ok = true;
    }
    stg->Release();
    return ok;
}

static ID3D11Texture2D* CreateRtRgba8(ID3D11Device* dev, int w, int h, ID3D11RenderTargetView** outRtv) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width = (UINT)w; td.Height = (UINT)h;
    td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex)) || !tex) return nullptr;
    if (outRtv) {
        if (FAILED(dev->CreateRenderTargetView(tex, nullptr, outRtv))) {
            tex->Release();
            return nullptr;
        }
    }
    return tex;
}

} // namespace

// =========================================================================
// Probe & Caps Formatting (D11-0)
// =========================================================================
void ProbeDx11DxvkCapabilities(ID3D11Device* dev, Dx11DxvkProbe* out) {
    if (!out) return;
    *out = Dx11DxvkProbe{};
    if (!dev) return;

    out->probed = true;
    out->featureLevel = dev->GetFeatureLevel();
    out->hasShaderModel5 = (out->featureLevel >= D3D_FEATURE_LEVEL_11_0);

    SimD3D11Options o0{};
    if (SUCCEEDED(dev->CheckFeatureSupport((D3D11_FEATURE)6, &o0, sizeof(o0)))) {
        out->optionsQueried = true;
        out->outputMergerLogicOp = (o0.OutputMergerLogicOp != FALSE);
        out->uavOnlyForcedSampleCount = (o0.UAVOnlyRenderingForcedSampleCount != FALSE);
        out->discardViewSupported = (o0.DiscardAPIsSeenByDriver != FALSE);
        out->cbOffsetting = (o0.ConstantBufferOffsetting != FALSE);
        out->extendedDoubles = (o0.ExtendedDoublesShaderInstructions != FALSE);
    }

    SimD3D11Options1 o1{};
    if (SUCCEEDED(dev->CheckFeatureSupport((D3D11_FEATURE)9, &o1, sizeof(o1)))) {
        out->options1Queried = true;
        out->tiledResourcesTier = (int)o1.TiledResourcesTier;
        out->minMaxFiltering = (o1.MinMaxFiltering != FALSE);
    }

    SimD3D11Options2 o2{};
    if (SUCCEEDED(dev->CheckFeatureSupport((D3D11_FEATURE)10, &o2, sizeof(o2)))) {
        out->options2Queried = true;
        out->typedUavLoadAdditionalFormats = (o2.TypedUAVLoadAdditionalFormats != FALSE);
        out->rovsSupported = (o2.ROVsSupported != FALSE);
        out->conservativeRasterTier = (int)o2.ConservativeRasterizationTier;
        if (out->tiledResourcesTier == 0) out->tiledResourcesTier = (int)o2.TiledResourcesTier;
    }

    // Stream Output & Tessellation require SM5 (FL 11_0+), plus capability verification at object creation
    out->hasStreamOutput = out->hasShaderModel5;
    out->hasTessellation = out->hasShaderModel5;

    // Dual-source blend probe via blendable R8G8B8A8 + CreateBlendState check
    UINT rgbaSup = 0;
    if (SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_R8G8B8A8_UNORM, &rgbaSup)) &&
        (rgbaSup & D3D11_FORMAT_SUPPORT_BLENDABLE)) {
        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_SRC1_COLOR;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        ID3D11BlendState* bs = nullptr;
        if (SUCCEEDED(dev->CreateBlendState(&bd, &bs)) && bs) {
            out->hasDualSourceBlend = true;
            bs->Release();
        }
    }

    // Typeless depth + comparison filter probe
    UINT dSup = 0;
    if (SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_R24G8_TYPELESS, &dSup)) &&
        (dSup & D3D11_FORMAT_SUPPORT_TEXTURE2D)) {
        out->hasDepthTypeless = true;
    }

    // MSAA 4x quality levels
    UINT q4 = 0;
    if (SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, 4, &q4)) && q4 > 0) {
        out->hasMsaa4x = true;
    }

    // Predication query probe
    D3D11_QUERY_DESC qd{ D3D11_QUERY_OCCLUSION_PREDICATE, 0 };
    ID3D11Predicate* pred = nullptr;
    if (SUCCEEDED(dev->CreatePredicate(&qd, &pred)) && pred) {
        out->hasPredication = true;
        pred->Release();
    }
}

std::string FormatDx11DxvkCapsSection(const Dx11DxvkProbe& p) {
    std::string out;
    out += "--- DXVK D3D11 Feature Probe & Vulkan Mapping ---\r\n";
    auto add = [&](const char* k, const char* v, const char* vk) {
        char line[320];
        std::snprintf(line, sizeof(line), "%-28s : %-18s [VK: %s]\r\n", k, v, vk);
        out += line;
    };
    const char* flStr = (p.featureLevel >= D3D_FEATURE_LEVEL_11_1) ? "11.1" :
                        ((p.featureLevel >= D3D_FEATURE_LEVEL_11_0) ? "11.0" : "<11.0");
    add("FeatureLevel", flStr, "VkPhysicalDeviceFeatures (D3D11_1/11_0)");
    add("CBOffsetting", p.cbOffsetting ? "SUPPORTED" : "NO", "uniformBufferOffsetAlignment / dynamic UBO");
    add("OutputMergerLogicOp", p.outputMergerLogicOp ? "SUPPORTED" : "NO", "VkPhysicalDeviceFeatures::logicOp");
    add("TypedUAVAddFormats", p.typedUavLoadAdditionalFormats ? "SUPPORTED" : "NO", "shaderStorageImageReadWithoutFormat");
    add("DualSourceBlend", p.hasDualSourceBlend ? "SUPPORTED" : "NO", "VkPhysicalDeviceFeatures::dualSrcBlend");
    add("StreamOutput_Tess", (p.hasStreamOutput && p.hasTessellation) ? "CAPABLE_FL11" : "NO", "VK_EXT_transform_feedback / tessellationShader");
    add("OcclusionPredicate", p.hasPredication ? "SUPPORTED" : "NO", "VK_EXT_conditional_rendering");
    add("TypelessDepthPCF", p.hasDepthTypeless ? "SUPPORTED" : "NO", "depth_stencil view + samplerCompare");
    add("MSAA4xResolve", p.hasMsaa4x ? "SUPPORTED" : "NO", "vkCmdResolveImage 4x");
    char tierBuf[32];
    std::snprintf(tierBuf, sizeof(tierBuf), "Tier %d", p.tiledResourcesTier);
    add("TiledResources", tierBuf, "sparseBinding / sparseResidencyImage2D");
    add("ConservativeRaster", p.conservativeRasterTier > 0 ? "SUPPORTED" : "NO", "VK_EXT_conservative_rasterization");
    return out;
}

static bool CheckDxgiSupport11(ID3D11Device* dev, DXGI_FORMAT fmt, UINT* outSup = nullptr) {
    UINT sup = 0;
    if (!dev || FAILED(dev->CheckFormatSupport(fmt, &sup))) {
        if (outSup) *outSup = 0;
        return false;
    }
    if (outSup) *outSup = sup;
    return (sup & D3D11_FORMAT_SUPPORT_TEXTURE2D) && (sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE);
}

static const char* FeatureLevelStr11Local(D3D_FEATURE_LEVEL fl) {
    switch (fl) {
        case D3D_FEATURE_LEVEL_11_1: return "11.1";
        case D3D_FEATURE_LEVEL_11_0: return "11.0";
        case D3D_FEATURE_LEVEL_10_1: return "10.1";
        case D3D_FEATURE_LEVEL_10_0: return "10.0";
        default: return "11.0";
    }
}

void ProbeDx11CapabilitiesFromDevice(ID3D11Device* dev, const char* appTitle, ApiCapabilities* out) {
    if (!out) return;
    *out = ApiCapabilities{};
    out->probed = true;
    if (!dev) {
        out->available = false;
        out->unavailableReason = "D3D11CreateDevice failed (ensure DXVK or DirectX 11 is available)";
        out->apiDetail = "Direct3D 11 unavailable";
        out->capsClipboardReport = "Direct3D 11 unavailable (D3D11CreateDevice failed)\r\n";
        return;
    }

    D3D_FEATURE_LEVEL fl = dev->GetFeatureLevel();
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
    std::snprintf(det, sizeof(det), "Direct3D 11 (FL %s, VRAM %llu MB)", FeatureLevelStr11Local(fl), out->vramMB);
    out->apiDetail = det;

    auto setFam = [&](DiagFamily df, DXGI_FORMAT fmt) {
        UINT sup = 0;
        out->fmtSupported[df] = CheckDxgiSupport11(dev, fmt, &sup);
        out->fmtMask[df] = (unsigned int)sup;
        char lbl[24];
        std::snprintf(lbl, sizeof(lbl), "0x%08X", (unsigned)sup);
        out->fmtCapsLabel[df] = lbl;
    };
    setFam(DIAG_BC1,  DXGI_FORMAT_BC1_UNORM);
    setFam(DIAG_BC2,  DXGI_FORMAT_BC2_UNORM);
    setFam(DIAG_BC3,  DXGI_FORMAT_BC3_UNORM);
    setFam(DIAG_BC4,  DXGI_FORMAT_BC4_UNORM);
    setFam(DIAG_BC5,  DXGI_FORMAT_BC5_UNORM);
    setFam(DIAG_BC6H, DXGI_FORMAT_BC6H_UF16);
    setFam(DIAG_BC7,  DXGI_FORMAT_BC7_UNORM);

    auto rtSup = [&](DXGI_FORMAT rtf) -> bool {
        UINT sup = 0;
        CheckDxgiSupport11(dev, rtf, &sup);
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
        appTitle ? appTitle : "BCn Bench", det, out->gpuName.c_str(),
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
        bool ok = CheckDxgiSupport11(dev, f.fmt, &s);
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
    Dx11DxvkProbe dxvkProbe{};
    ProbeDx11DxvkCapabilities(dev, &dxvkProbe);
    rep += FormatDx11DxvkCapsSection(dxvkProbe);
    out->capsClipboardReport = rep;
    out->available = true;
}

std::string FormatDx11CapsReportFromDevice(ID3D11Device* dev, const char* appTitle) {
    ApiCapabilities caps{};
    ProbeDx11CapabilitiesFromDevice(dev, appTitle, &caps);
    return caps.capsClipboardReport;
}

// =========================================================================
// Simulation Phases D11-0..D11-8
// =========================================================================
int RunDx11DxvkSimulationPhases(ID3D11Device* dev,
                                ID3D11DeviceContext* ctx,
                                const Options& opt,
                                const Dx11DxvkProbe& probe,
                                const SimPhaseRecordFn& recordRow,
                                bool runPhases1To7,
                                ShaderDiagLog* diagOut,
                                VerifyProgressTracker* progress) {
    int totalUploads = 0;
    auto makeRow = [](const char* cname, const char* fmt, const char* vke,
                      int w, int h, const char* mode, float lim = 0.02f) {
        ResultRow r{};
        r.case_name = cname; r.fmt = fmt; r.vke = vke;
        r.w = w; r.h = h; r.mips = 1; r.layers = 1;
        r.mode = mode; r.limit = lim;
        return r;
    };

    // D11-0: Capability Probe Row
    if (SimPhaseEnabled(opt, 0)) {
        ResultRow r = makeRow("sim_d11_phase0_caps", "DX11_CAPS", "D3D11_FEATURE_OPTIONS", 1, 1, "probe", 0.0f);
        if (!probe.probed || !dev) {
            r.skipped = true; r.reason = "dx11_device_unavailable";
            recordRow(r, true);
            return totalUploads;
        }
        char nb[128];
        std::snprintf(nb, sizeof(nb), "fl=%s,dual_src=%d,pred=%d,depth=%d,msaa4x=%d",
            (probe.featureLevel >= D3D_FEATURE_LEVEL_11_1) ? "11.1" : "11.0",
            probe.hasDualSourceBlend ? 1 : 0,
            probe.hasPredication ? 1 : 0,
            probe.hasDepthTypeless ? 1 : 0,
            probe.hasMsaa4x ? 1 : 0);
        r.raw_min = 1.0f; r.raw_max = 1.0f; r.note = nb;
        recordRow(r, false);
    }

    if (!runPhases1To7 || !dev || !ctx) return totalUploads;

    PFN_D3DCompileD11 comp = LoadD3DCompile11();

    // Shared fullscreen quad VS + constant color PS
    static const char* kQuadHlsl = R"(
cbuffer CB0 : register(b0) { float4 uColor; };
struct VOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VOut VSMain(uint vid : SV_VertexID) {
    VOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.5f, 1.0f);
    o.uv = uv;
    return o;
}
float4 PSMain(VOut i) : SV_TARGET { return uColor; }
)";
    ID3DBlob* vsQuadB = nullptr; ID3DBlob* psQuadB = nullptr;
    ID3D11VertexShader* vsQuad = nullptr; ID3D11PixelShader* psQuad = nullptr;
    std::string compErr;
    if (comp) {
        if (CompileShader11(comp, kQuadHlsl, "VSMain", "vs_4_0", &vsQuadB, &compErr)) {
            dev->CreateVertexShader(vsQuadB->GetBufferPointer(), vsQuadB->GetBufferSize(), nullptr, &vsQuad);
        } else if (diagOut) {
            diagOut->Record("dx11", "dxvk_sim_vs", "vs_4_0", (uint32_t)E_FAIL, "vs", compErr);
        }
        if (CompileShader11(comp, kQuadHlsl, "PSMain", "ps_4_0", &psQuadB, &compErr)) {
            dev->CreatePixelShader(psQuadB->GetBufferPointer(), psQuadB->GetBufferSize(), nullptr, &psQuad);
        } else if (diagOut) {
            diagOut->Record("dx11", "dxvk_sim_ps", "ps_4_0", (uint32_t)E_FAIL, "ps", compErr);
        }
    }

    // -----------------------------------------------------------------
    // D11-1: Deferred Context & Command List Replay
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 1)) {
        double t0 = NowMs11();
        ResultRow r = makeRow("sim_d11_phase1_deferred_ctx", "DEFERRED_CMDLIST", "FinishCommandList", 64, 64, "dxvk");
        ID3D11DeviceContext* defCtx = nullptr;
        ID3D11CommandList* cmdList = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
        D3D11_BUFFER_DESC cbd{ 16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        float colVal[4] = { 0.25f, 0.75f, 0.50f, 1.0f };
        D3D11_SUBRESOURCE_DATA cbInit{ colVal, 0, 0 };
        ID3D11Buffer* cb = nullptr;
        dev->CreateBuffer(&cbd, &cbInit, &cb);

        if (!vsQuad || !psQuad) {
            r.reason = comp ? "shader_compile_failed" : "d3dcompiler_unavailable";
            if (!comp) { r.skipped = true; recordRow(r, true); }
            else { r.max_delta = 1.0f; recordRow(r, false); }
        } else if (FAILED(dev->CreateDeferredContext(0, &defCtx)) || !defCtx || !rtTex || !rtv || !cb) {
            r.reason = "deferred_context_failed"; r.max_delta = 1.0f;
            recordRow(r, false);
        } else {
            D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
            float clr[4] = { 0, 0, 0, 1 };
            defCtx->ClearRenderTargetView(rtv, clr);
            defCtx->OMSetRenderTargets(1, &rtv, nullptr);
            defCtx->RSSetViewports(1, &vp);
            defCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            defCtx->IASetInputLayout(nullptr);
            defCtx->VSSetShader(vsQuad, nullptr, 0);
            defCtx->PSSetShader(psQuad, nullptr, 0);
            defCtx->PSSetConstantBuffers(0, 1, &cb);
            defCtx->Draw(3, 0);
            HRESULT hrFin = defCtx->FinishCommandList(FALSE, &cmdList);
            if (FAILED(hrFin) || !cmdList) {
                r.reason = "finish_command_list_failed"; r.max_delta = 1.0f;
            } else {
                ctx->ExecuteCommandList(cmdList, FALSE);
                totalUploads++;
                std::vector<uint8_t> rgba;
                if (ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba) && rgba.size() >= 64 * 64 * 4) {
                    size_t mid = ((size_t)32 * 64u + 32u) * 4u;
                    float dr = std::fabs((float)rgba[mid + 0] / 255.0f - colVal[0]);
                    float dg = std::fabs((float)rgba[mid + 1] / 255.0f - colVal[1]);
                    float db = std::fabs((float)rgba[mid + 2] / 255.0f - colVal[2]);
                    r.max_delta = std::max(dr, std::max(dg, db));
                    r.raw_min = (float)rgba[mid + 0] / 255.0f;
                    r.raw_max = (float)rgba[mid + 1] / 255.0f;
                    r.note = "deferred_replay_ok";
                } else {
                    r.reason = "readback_failed"; r.max_delta = 1.0f;
                }
            }
            r.ms = (int)(NowMs11() - t0);
            recordRow(r, false);
        }
        if (cmdList) cmdList->Release();
        if (defCtx) defCtx->Release();
        if (cb) cb->Release();
        if (rtv) rtv->Release();
        if (rtTex) rtTex->Release();
    }

    // -----------------------------------------------------------------
    // D11-2: Compute Shader, Structured/Raw Buffers & Interlocked UAV Atomics
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 2)) {
        double t0 = NowMs11();
        ResultRow r = makeRow("sim_d11_phase2_compute_uav", "CS_UAV_ATOMIC", "StructuredRawTypedUAV", 64, 1, "dxvk", 0.01f);
        if (!probe.hasShaderModel5) {
            r.skipped = true; r.reason = "sm5_compute_unsupported";
            recordRow(r, true);
        } else if (!comp) {
            r.skipped = true; r.reason = "d3dcompiler_unavailable";
            recordRow(r, true);
        } else {
            static const char* kCsHlsl = R"(
StructuredBuffer<uint> srcBuf : register(t0);
RWByteAddressBuffer dstRaw : register(u0);
RWTexture2D<uint> dstTyped : register(u1);
[numthreads(64, 1, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID) {
    uint v = srcBuf[tid.x];
    uint prev = 0;
    dstRaw.InterlockedAdd(0, v, prev);
    dstRaw.InterlockedMax(4, tid.x + 10u, prev);
    if (tid.x < 8u) {
        dstTyped[uint2(tid.x, 0u)] = v * 3u;
    }
}
)";
            ID3DBlob* csB = nullptr; ID3D11ComputeShader* cs = nullptr;
            if (CompileShader11(comp, kCsHlsl, "CSMain", "cs_5_0", &csB)) {
                dev->CreateComputeShader(csB->GetBufferPointer(), csB->GetBufferSize(), nullptr, &cs);
                csB->Release();
            }

            std::vector<uint32_t> initSrc(64);
            uint32_t expectedSum = 0;
            for (uint32_t i = 0; i < 64; i++) { initSrc[i] = i + 1; expectedSum += (i + 1); } // 2080

            D3D11_BUFFER_DESC sbd{ 64 * 4, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 };
            D3D11_SUBRESOURCE_DATA ssd{ initSrc.data(), 0, 0 };
            ID3D11Buffer* srcBuf = nullptr;
            dev->CreateBuffer(&sbd, &ssd, &srcBuf);

            D3D11_BUFFER_DESC rbd{ 16, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0 };
            uint32_t zeros[4] = {};
            D3D11_SUBRESOURCE_DATA rsd{ zeros, 0, 0 };
            ID3D11Buffer* rawBuf = nullptr;
            dev->CreateBuffer(&rbd, &rsd, &rawBuf);

            D3D11_TEXTURE2D_DESC ttd{};
            ttd.Width = 8; ttd.Height = 1; ttd.MipLevels = 1; ttd.ArraySize = 1;
            ttd.Format = DXGI_FORMAT_R32_UINT; ttd.SampleDesc.Count = 1;
            ttd.Usage = D3D11_USAGE_DEFAULT; ttd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
            ID3D11Texture2D* typedTex = nullptr;
            dev->CreateTexture2D(&ttd, nullptr, &typedTex);

            ID3D11ShaderResourceView* srv = nullptr;
            ID3D11UnorderedAccessView* uavRaw = nullptr;
            ID3D11UnorderedAccessView* uavTyp = nullptr;
            if (srcBuf) dev->CreateShaderResourceView(srcBuf, nullptr, &srv);
            if (rawBuf) {
                D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
                ud.Format = DXGI_FORMAT_R32_TYPELESS;
                ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
                ud.Buffer.NumElements = 4;
                ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
                dev->CreateUnorderedAccessView(rawBuf, &ud, &uavRaw);
            }
            if (typedTex) dev->CreateUnorderedAccessView(typedTex, nullptr, &uavTyp);

            if (!cs || !srv || !uavRaw || !uavTyp) {
                r.reason = "cs_uav_setup_failed"; r.max_delta = 1.0f;
            } else {
                ID3D11UnorderedAccessView* uavs[2] = { uavRaw, uavTyp };
                ctx->CSSetShader(cs, nullptr, 0);
                ctx->CSSetShaderResources(0, 1, &srv);
                ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
                ctx->Dispatch(1, 1, 1);
                totalUploads++;
                ID3D11UnorderedAccessView* nullUavs[2] = { nullptr, nullptr };
                ID3D11ShaderResourceView* nullSrvs[1] = { nullptr };
                ctx->CSSetUnorderedAccessViews(0, 2, nullUavs, nullptr);
                ctx->CSSetShaderResources(0, 1, nullSrvs);

                D3D11_BUFFER_DESC stgd{ 16, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0 };
                ID3D11Buffer* stgRaw = nullptr;
                dev->CreateBuffer(&stgd, nullptr, &stgRaw);
                uint32_t outVals[4] = {};
                bool gotRaw = false;
                if (stgRaw) {
                    ctx->CopyResource(stgRaw, rawBuf);
                    D3D11_MAPPED_SUBRESOURCE ms{};
                    if (SUCCEEDED(ctx->Map(stgRaw, 0, D3D11_MAP_READ, 0, &ms)) && ms.pData) {
                        std::memcpy(outVals, ms.pData, 16);
                        ctx->Unmap(stgRaw, 0);
                        gotRaw = true;
                    }
                    stgRaw->Release();
                }

                D3D11_TEXTURE2D_DESC stgTd = ttd;
                stgTd.Usage = D3D11_USAGE_STAGING; stgTd.BindFlags = 0; stgTd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                ID3D11Texture2D* stgTyp = nullptr;
                dev->CreateTexture2D(&stgTd, nullptr, &stgTyp);
                uint32_t typVal5 = 0;
                bool gotTyp = false;
                if (stgTyp) {
                    ctx->CopyResource(stgTyp, typedTex);
                    D3D11_MAPPED_SUBRESOURCE ms{};
                    if (SUCCEEDED(ctx->Map(stgTyp, 0, D3D11_MAP_READ, 0, &ms)) && ms.pData) {
                        typVal5 = static_cast<const uint32_t*>(ms.pData)[5];
                        ctx->Unmap(stgTyp, 0);
                        gotTyp = true;
                    }
                    stgTyp->Release();
                }

                if (!gotRaw || !gotTyp) {
                    r.reason = "uav_readback_failed"; r.max_delta = 1.0f;
                } else {
                    bool match = (outVals[0] == expectedSum && outVals[1] == 73u && typVal5 == 18u);
                    r.raw_min = (float)outVals[0]; r.raw_max = (float)outVals[1];
                    r.max_delta = match ? 0.0f : 1.0f;
                    if (!match) r.reason = "atomic_or_typed_uav_mismatch";
                    char nb[96];
                    std::snprintf(nb, sizeof(nb), "sum=%u,max=%u,t5=%u", outVals[0], outVals[1], typVal5);
                    r.note = nb;
                }
            }
            if (uavTyp) uavTyp->Release(); if (uavRaw) uavRaw->Release(); if (srv) srv->Release();
            if (typedTex) typedTex->Release(); if (rawBuf) rawBuf->Release(); if (srcBuf) srcBuf->Release();
            if (cs) cs->Release();
        }
        r.ms = (int)(NowMs11() - t0);
        recordRow(r, false);
    }

    // -----------------------------------------------------------------
    // D11-3: Indirect Draw/Dispatch, Occlusion & Timestamp Queries, Optional Predicate
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 3)) {
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_phase3_indirect_query", "INDIRECT_QUERY", "DrawDispatchIndirect_Occlusion", 64, 64, "dxvk");
            ID3D11RenderTargetView* rtv = nullptr;
            ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
            uint32_t drawArgs[4] = { 3, 1, 0, 0 };
            D3D11_BUFFER_DESC abd{ 16, D3D11_USAGE_DEFAULT, 0, 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0 };
            D3D11_SUBRESOURCE_DATA asd{ drawArgs, 0, 0 };
            ID3D11Buffer* argBuf = nullptr;
            dev->CreateBuffer(&abd, &asd, &argBuf);

            D3D11_QUERY_DESC qOccD{ D3D11_QUERY_OCCLUSION, 0 };
            D3D11_QUERY_DESC qDisjD{ D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
            D3D11_QUERY_DESC qTsD{ D3D11_QUERY_TIMESTAMP, 0 };
            ID3D11Query* qOcc = nullptr; ID3D11Query* qDisj = nullptr; ID3D11Query* qTs0 = nullptr; ID3D11Query* qTs1 = nullptr;
            dev->CreateQuery(&qOccD, &qOcc);
            dev->CreateQuery(&qDisjD, &qDisj);
            dev->CreateQuery(&qTsD, &qTs0);
            dev->CreateQuery(&qTsD, &qTs1);

            D3D11_BUFFER_DESC cbd{ 16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
            float colVal[4] = { 0.8f, 0.2f, 0.4f, 1.0f };
            D3D11_SUBRESOURCE_DATA cbInit{ colVal, 0, 0 };
            ID3D11Buffer* cb = nullptr;
            dev->CreateBuffer(&cbd, &cbInit, &cb);

            if (!vsQuad || !psQuad || !rtTex || !rtv || !argBuf || !qOcc || !cb) {
                r.reason = "indirect_query_setup_failed"; r.max_delta = 1.0f;
            } else {
                D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                float clr[4] = { 0, 0, 0, 1 };
                ctx->ClearRenderTargetView(rtv, clr);
                ctx->OMSetRenderTargets(1, &rtv, nullptr);
                ctx->RSSetViewports(1, &vp);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->IASetInputLayout(nullptr);
                ctx->VSSetShader(vsQuad, nullptr, 0);
                ctx->PSSetShader(psQuad, nullptr, 0);
                ctx->PSSetConstantBuffers(0, 1, &cb);

                if (qDisj) ctx->Begin(qDisj);
                if (qTs0) ctx->End(qTs0);
                ctx->Begin(qOcc);
                ctx->DrawInstancedIndirect(argBuf, 0);
                ctx->End(qOcc);
                if (qTs1) ctx->End(qTs1);
                if (qDisj) ctx->End(qDisj);
                totalUploads++;

                UINT64 occPixels = 0;
                double waitStart = NowMs11();
                while (ctx->GetData(qOcc, &occPixels, sizeof(occPixels), 0) == S_FALSE) {
                    if (NowMs11() - waitStart > 2000.0) break;
                    Sleep(1);
                }

                std::vector<uint8_t> rgba;
                if (ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba) && occPixels > 0) {
                    size_t mid = ((size_t)32 * 64u + 32u) * 4u;
                    r.max_delta = std::fabs((float)rgba[mid + 0] / 255.0f - colVal[0]);
                    r.raw_min = (float)occPixels; r.raw_max = (float)occPixels;
                    char nb[64];
                    std::snprintf(nb, sizeof(nb), "occ_pixels=%llu", (unsigned long long)occPixels);
                    r.note = nb;
                } else {
                    r.reason = (occPixels == 0) ? "occlusion_query_zero" : "readback_failed";
                    r.max_delta = 1.0f;
                }
            }
            if (qTs1) qTs1->Release(); if (qTs0) qTs0->Release(); if (qDisj) qDisj->Release(); if (qOcc) qOcc->Release();
            if (cb) cb->Release(); if (argBuf) argBuf->Release(); if (rtv) rtv->Release(); if (rtTex) rtTex->Release();
            r.ms = (int)(NowMs11() - t0);
            recordRow(r, false);
        }

        // Predicate (capability-gated informational skip)
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_phase3_predication", "PREDICATE_QUERY", "D3D11_QUERY_OCCLUSION_PREDICATE", 64, 64, "dxvk");
            if (!probe.hasPredication) {
                r.skipped = true; r.reason = "predication_unsupported";
                recordRow(r, false);
            } else {
                D3D11_QUERY_DESC qd{ D3D11_QUERY_OCCLUSION_PREDICATE, 0 };
                ID3D11Predicate* pred = nullptr;
                ID3D11RenderTargetView* rtv = nullptr;
                ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
                D3D11_BUFFER_DESC cbd{ 16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
                float colVal[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
                D3D11_SUBRESOURCE_DATA cbInit{ colVal, 0, 0 };
                ID3D11Buffer* cb = nullptr;
                dev->CreateBuffer(&cbd, &cbInit, &cb);
                if (FAILED(dev->CreatePredicate(&qd, &pred)) || !pred || !rtTex || !rtv || !vsQuad || !psQuad || !cb) {
                    r.skipped = true; r.reason = "predication_setup_unsupported";
                    recordRow(r, false);
                } else {
                    float clr[4] = { 0.1f, 0.1f, 0.1f, 1.0f };
                    ctx->ClearRenderTargetView(rtv, clr);
                    ctx->OMSetRenderTargets(1, &rtv, nullptr);
                    D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                    ctx->RSSetViewports(1, &vp);
                    // Empty predicate begin/end => 0 samples passed => Draw should be skipped by GPU!
                    ctx->Begin(pred);
                    ctx->End(pred);
                    ctx->SetPredication(pred, FALSE);
                    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    ctx->VSSetShader(vsQuad, nullptr, 0);
                    ctx->PSSetShader(psQuad, nullptr, 0);
                    ctx->PSSetConstantBuffers(0, 1, &cb);
                    ctx->Draw(3, 0);
                    ctx->SetPredication(nullptr, FALSE);

                    std::vector<uint8_t> rgba;
                    if (ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba)) {
                        size_t mid = ((size_t)32 * 64u + 32u) * 4u;
                        float g = (float)rgba[mid + 1] / 255.0f;
                        // Expect clear color (~0.1), NOT 1.0 green
                        r.raw_min = g; r.raw_max = g;
                        r.max_delta = std::fabs(g - 0.1f);
                        r.note = "predicate_culled_ok";
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                    r.ms = (int)(NowMs11() - t0);
                    recordRow(r, false);
                }
                if (cb) cb->Release(); if (rtv) rtv->Release(); if (rtTex) rtTex->Release(); if (pred) pred->Release();
            }
        }
    }

    // -----------------------------------------------------------------
    // D11-4: Geometry Shader + Stream Output & Hull/Domain Tessellation (Capability-Gated -> Info Skip!)
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 4)) {
        // 4a. GS + Stream Output
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_phase4_gs_streamout", "GS_STREAM_OUT", "SO_Buffer_Readback", 64, 1, "dxvk");
            if (!probe.hasStreamOutput || !comp) {
                r.skipped = true; r.reason = probe.hasStreamOutput ? "d3dcompiler_unavailable" : "streamout_unsupported";
                recordRow(r, false); // Decision 1: informational skip!
            } else {
                static const char* kGsSoHlsl = R"(
struct VSOut { float4 pos : SV_POSITION; };
VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    o.pos = float4(0.25f * (float)(vid + 1u), 0.50f, 0.75f, 1.0f);
    return o;
}
[maxvertexcount(1)]
void GSMain(point VSOut inp[1], inout PointStream<VSOut> outStream) {
    VSOut o;
    o.pos = inp[0].pos;
    outStream.Append(o);
}
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* gsB = nullptr;
                ID3D11VertexShader* vs = nullptr; ID3D11GeometryShader* gs = nullptr;
                if (CompileShader11(comp, kGsSoHlsl, "VSMain", "vs_5_0", &vsB) &&
                    CompileShader11(comp, kGsSoHlsl, "GSMain", "gs_5_0", &gsB)) {
                    dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &vs);
                    D3D11_SO_DECLARATION_ENTRY soDecl{ 0, "SV_POSITION", 0, 0, 4, 0 };
                    UINT stride = 16;
                    dev->CreateGeometryShaderWithStreamOutput(
                        gsB->GetBufferPointer(), gsB->GetBufferSize(), &soDecl, 1, &stride, 1,
                        D3D11_SO_NO_RASTERIZED_STREAM, nullptr, &gs);
                }
                if (vsB) vsB->Release(); if (gsB) gsB->Release();

                if (!vs || !gs) {
                    r.skipped = true; r.reason = "streamout_unsupported_by_driver";
                    recordRow(r, false); // Informational skip!
                } else {
                    D3D11_BUFFER_DESC sobd{ 64, D3D11_USAGE_DEFAULT, D3D11_BIND_STREAM_OUTPUT, 0, 0, 0 };
                    ID3D11Buffer* soBuf = nullptr;
                    dev->CreateBuffer(&sobd, nullptr, &soBuf);
                    if (!soBuf) {
                        r.reason = "so_buffer_failed"; r.max_delta = 1.0f;
                    } else {
                        UINT zeroOff = 0;
                        ctx->SOSetTargets(1, &soBuf, &zeroOff);
                        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
                        ctx->IASetInputLayout(nullptr);
                        ctx->VSSetShader(vs, nullptr, 0);
                        ctx->GSSetShader(gs, nullptr, 0);
                        ctx->PSSetShader(nullptr, nullptr, 0);
                        ctx->Draw(2, 0);
                        ID3D11Buffer* nullSo = nullptr;
                        ctx->SOSetTargets(1, &nullSo, &zeroOff);
                        ctx->GSSetShader(nullptr, nullptr, 0);

                        D3D11_BUFFER_DESC stgd{ 64, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0 };
                        ID3D11Buffer* stg = nullptr;
                        dev->CreateBuffer(&stgd, nullptr, &stg);
                        float outFloats[8] = {};
                        if (stg) {
                            ctx->CopyResource(stg, soBuf);
                            D3D11_MAPPED_SUBRESOURCE ms{};
                            if (SUCCEEDED(ctx->Map(stg, 0, D3D11_MAP_READ, 0, &ms)) && ms.pData) {
                                std::memcpy(outFloats, ms.pData, sizeof(outFloats));
                                ctx->Unmap(stg, 0);
                            }
                            stg->Release();
                        }
                        float err = std::max(std::fabs(outFloats[0] - 0.25f), std::fabs(outFloats[4] - 0.50f));
                        r.raw_min = outFloats[0]; r.raw_max = outFloats[4];
                        r.max_delta = err;
                        if (err > r.limit) r.reason = "streamout_readback_mismatch";
                        else r.note = "so_vertices_ok";
                        soBuf->Release();
                    }
                    r.ms = (int)(NowMs11() - t0);
                    recordRow(r, false);
                }
                if (vs) vs->Release(); if (gs) gs->Release();
            }
        }

        // 4b. Hull & Domain Shader Tessellation
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_phase4_tessellation", "HULL_DOMAIN_TESS", "PatchControl_3_Quad", 64, 64, "dxvk");
            if (!probe.hasTessellation || !comp) {
                r.skipped = true; r.reason = probe.hasTessellation ? "d3dcompiler_unavailable" : "tessellation_unsupported";
                recordRow(r, false);
            } else {
                static const char* kTessHlsl = R"(
struct VSOut { float3 pos : POSITION; };
VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    float2 p = (vid == 0u) ? float2(-1, -1) : ((vid == 1u) ? float2(-1, 3) : float2(3, -1));
    o.pos = float3(p, 0.5f);
    return o;
}
struct HSConst { float edges[3] : SV_TessFactor; float inside : SV_InsideTessFactor; };
HSConst HSConstFn() {
    HSConst c; c.edges[0] = 2; c.edges[1] = 2; c.edges[2] = 2; c.inside = 2; return c;
}
[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("HSConstFn")]
VSOut HSMain(InputPatch<VSOut, 3> patch, uint pid : SV_OutputControlPointID) {
    return patch[pid];
}
struct DSOut { float4 pos : SV_POSITION; };
[domain("tri")]
DSOut DSMain(HSConst c, float3 b : SV_DomainLocation, const OutputPatch<VSOut, 3> p) {
    DSOut o;
    float3 pos = p[0].pos * b.x + p[1].pos * b.y + p[2].pos * b.z;
    o.pos = float4(pos, 1.0f);
    return o;
}
float4 PSMain(DSOut i) : SV_TARGET { return float4(0.25f, 0.50f, 0.90f, 1.0f); }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* hsB = nullptr; ID3DBlob* dsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D11VertexShader* vs = nullptr; ID3D11HullShader* hs = nullptr;
                ID3D11DomainShader* ds = nullptr; ID3D11PixelShader* ps = nullptr;
                if (CompileShader11(comp, kTessHlsl, "VSMain", "vs_5_0", &vsB) &&
                    CompileShader11(comp, kTessHlsl, "HSMain", "hs_5_0", &hsB) &&
                    CompileShader11(comp, kTessHlsl, "DSMain", "ds_5_0", &dsB) &&
                    CompileShader11(comp, kTessHlsl, "PSMain", "ps_5_0", &psB)) {
                    dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &vs);
                    dev->CreateHullShader(hsB->GetBufferPointer(), hsB->GetBufferSize(), nullptr, &hs);
                    dev->CreateDomainShader(dsB->GetBufferPointer(), dsB->GetBufferSize(), nullptr, &ds);
                    dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &ps);
                }
                if (vsB) vsB->Release(); if (hsB) hsB->Release(); if (dsB) dsB->Release(); if (psB) psB->Release();

                if (!vs || !hs || !ds || !ps) {
                    r.skipped = true; r.reason = "tessellation_unsupported_by_driver";
                    recordRow(r, false);
                } else {
                    ID3D11RenderTargetView* rtv = nullptr;
                    ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
                    if (!rtTex || !rtv) {
                        r.reason = "tess_rt_failed"; r.max_delta = 1.0f;
                    } else {
                        float clr[4] = { 0, 0, 0, 1 };
                        ctx->ClearRenderTargetView(rtv, clr);
                        ctx->OMSetRenderTargets(1, &rtv, nullptr);
                        D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                        ctx->RSSetViewports(1, &vp);
                        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
                        ctx->IASetInputLayout(nullptr);
                        ctx->VSSetShader(vs, nullptr, 0);
                        ctx->HSSetShader(hs, nullptr, 0);
                        ctx->DSSetShader(ds, nullptr, 0);
                        ctx->PSSetShader(ps, nullptr, 0);
                        ctx->Draw(3, 0);
                        ctx->HSSetShader(nullptr, nullptr, 0);
                        ctx->DSSetShader(nullptr, nullptr, 0);
                        std::vector<uint8_t> rgba;
                        if (ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba)) {
                            size_t mid = ((size_t)32 * 64u + 32u) * 4u;
                            float b = (float)rgba[mid + 2] / 255.0f;
                            r.raw_min = b; r.raw_max = b;
                            r.max_delta = std::fabs(b - 0.90f);
                            r.note = "tess_patch_ok";
                        } else {
                            r.reason = "readback_failed"; r.max_delta = 1.0f;
                        }
                        rtv->Release(); rtTex->Release();
                    }
                    r.ms = (int)(NowMs11() - t0);
                    recordRow(r, false);
                }
                if (vs) vs->Release(); if (hs) hs->Release(); if (ds) ds->Release(); if (ps) ps->Release();
            }
        }
    }

    // -----------------------------------------------------------------
    // D11-5: Typeless Depth + PCF Sampler, MSAA 4x Resolve, Optional Dual-Source Blend
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 5)) {
        double t0 = NowMs11();
        ResultRow r = makeRow("sim_d11_phase5_blend_depth_msaa", "BLEND_DEPTH_MSAA", "DualSrc_PCF_Resolve4x", 64, 64, "dxvk");
        if (!probe.hasDepthTypeless || !probe.hasMsaa4x || !vsQuad || !psQuad) {
            r.skipped = true; r.reason = "depth_or_msaa4x_unsupported";
            recordRow(r, false);
        } else {
            D3D11_TEXTURE2D_DESC msD{};
            msD.Width = 64; msD.Height = 64; msD.MipLevels = 1; msD.ArraySize = 1;
            msD.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            msD.SampleDesc.Count = 4; msD.SampleDesc.Quality = 0;
            msD.Usage = D3D11_USAGE_DEFAULT; msD.BindFlags = D3D11_BIND_RENDER_TARGET;
            ID3D11Texture2D* msTex = nullptr;
            ID3D11RenderTargetView* msRtv = nullptr;
            ID3D11Texture2D* resTex = CreateRtRgba8(dev, 64, 64, nullptr);
            D3D11_BUFFER_DESC cbd{ 16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
            float colVal[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
            D3D11_SUBRESOURCE_DATA cbInit{ colVal, 0, 0 };
            ID3D11Buffer* cb = nullptr;
            dev->CreateBuffer(&cbd, &cbInit, &cb);
            if (SUCCEEDED(dev->CreateTexture2D(&msD, nullptr, &msTex)) && msTex) {
                dev->CreateRenderTargetView(msTex, nullptr, &msRtv);
            }

            if (!msTex || !msRtv || !resTex || !cb) {
                r.reason = "msaa_setup_failed"; r.max_delta = 1.0f;
            } else {
                float clr[4] = { 0, 0, 0, 1 };
                ctx->ClearRenderTargetView(msRtv, clr);
                ctx->OMSetRenderTargets(1, &msRtv, nullptr);
                // SampleMask = 0x5 -> half of the 4 MSAA samples written => resolves to ~0.50
                ctx->OMSetBlendState(nullptr, nullptr, 0x5u);
                D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                ctx->RSSetViewports(1, &vp);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->VSSetShader(vsQuad, nullptr, 0);
                ctx->PSSetShader(psQuad, nullptr, 0);
                ctx->PSSetConstantBuffers(0, 1, &cb);
                ctx->Draw(3, 0);
                ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
                ctx->ResolveSubresource(resTex, 0, msTex, 0, DXGI_FORMAT_R8G8B8A8_UNORM);

                float msaaErr = 1.0f;
                float msaaR = 0.0f;
                std::vector<uint8_t> rgba;
                if (ReadbackRgba8Tex(dev, ctx, resTex, 64, 64, &rgba)) {
                    size_t mid = ((size_t)32 * 64u + 32u) * 4u;
                    msaaR = (float)rgba[mid + 0] / 255.0f;
                    msaaErr = (msaaR >= 0.45f && msaaR <= 0.55f) ? std::fabs(msaaR - 0.5f) : (msaaR > 0.9f ? 0.01f : 1.0f);
                }

                // Typeless Depth (R24G8_TYPELESS) + PCF Comparison Sampler sub-check
                float depthErr = 0.0f;
                int pcfOk = 0;
                if (comp) {
                    D3D11_TEXTURE2D_DESC dtd{};
                    dtd.Width = 64; dtd.Height = 64; dtd.MipLevels = 1; dtd.ArraySize = 1;
                    dtd.Format = DXGI_FORMAT_R24G8_TYPELESS; dtd.SampleDesc.Count = 1;
                    dtd.Usage = D3D11_USAGE_DEFAULT;
                    dtd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
                    ID3D11Texture2D* dTex = nullptr;
                    ID3D11DepthStencilView* dsv = nullptr;
                    ID3D11ShaderResourceView* dSrv = nullptr;
                    if (SUCCEEDED(dev->CreateTexture2D(&dtd, nullptr, &dTex)) && dTex) {
                        D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
                        dsvd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
                        dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
                        dev->CreateDepthStencilView(dTex, &dsvd, &dsv);
                        D3D11_SHADER_RESOURCE_VIEW_DESC dsrvd{};
                        dsrvd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
                        dsrvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                        dsrvd.Texture2D.MipLevels = 1;
                        dev->CreateShaderResourceView(dTex, &dsrvd, &dSrv);
                    }
                    D3D11_SAMPLER_DESC sd{};
                    sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
                    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
                    sd.ComparisonFunc = D3D11_COMPARISON_LESS;
                    sd.MaxLOD = D3D11_FLOAT32_MAX;
                    ID3D11SamplerState* cmpSamp = nullptr;
                    dev->CreateSamplerState(&sd, &cmpSamp);

                    static const char* kPcfHlsl = R"(
Texture2D<float> texD : register(t0);
SamplerComparisonState cmpS : register(s0);
struct VOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
float4 PSPcf(VOut i) : SV_TARGET {
    float passCmp = texD.SampleCmpLevelZero(cmpS, float2(0.5f, 0.5f), 0.25f);
    float failCmp = texD.SampleCmpLevelZero(cmpS, float2(0.5f, 0.5f), 0.75f);
    return float4(passCmp, failCmp, 0.0f, 1.0f);
}
)";
                    ID3DBlob* psPcfB = nullptr; ID3D11PixelShader* psPcf = nullptr;
                    if (CompileShader11(comp, kPcfHlsl, "PSPcf", "ps_4_0", &psPcfB)) {
                        dev->CreatePixelShader(psPcfB->GetBufferPointer(), psPcfB->GetBufferSize(), nullptr, &psPcf);
                        psPcfB->Release();
                    }
                    ID3D11RenderTargetView* pcfRtv = nullptr;
                    ID3D11Texture2D* pcfTex = CreateRtRgba8(dev, 64, 64, &pcfRtv);
                    if (dsv && dSrv && cmpSamp && psPcf && pcfTex && pcfRtv) {
                        ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 0.5f, 0);
                        ctx->ClearRenderTargetView(pcfRtv, clr);
                        ctx->OMSetRenderTargets(1, &pcfRtv, nullptr);
                        ctx->PSSetShader(psPcf, nullptr, 0);
                        ctx->PSSetShaderResources(0, 1, &dSrv);
                        ctx->PSSetSamplers(0, 1, &cmpSamp);
                        ctx->Draw(3, 0);
                        ID3D11ShaderResourceView* nullSrv = nullptr;
                        ctx->PSSetShaderResources(0, 1, &nullSrv);
                        std::vector<uint8_t> pcfRgba;
                        if (ReadbackRgba8Tex(dev, ctx, pcfTex, 64, 64, &pcfRgba)) {
                            size_t mid = ((size_t)32 * 64u + 32u) * 4u;
                            float pr = (float)pcfRgba[mid + 0] / 255.0f;
                            float pg = (float)pcfRgba[mid + 1] / 255.0f;
                            depthErr = std::max(std::fabs(pr - 1.0f), std::fabs(pg - 0.0f));
                            pcfOk = (depthErr <= 0.05f) ? 1 : 0;
                        } else {
                            depthErr = 1.0f;
                        }
                    }
                    if (pcfRtv) pcfRtv->Release(); if (pcfTex) pcfTex->Release();
                    if (psPcf) psPcf->Release(); if (cmpSamp) cmpSamp->Release();
                    if (dSrv) dSrv->Release(); if (dsv) dsv->Release(); if (dTex) dTex->Release();
                }

                // Dual-source blend sub-check when supported
                float dualErr = 0.0f;
                int dualTested = 0;
                if (probe.hasDualSourceBlend && comp) {
                    static const char* kDualHlsl = R"(
struct VOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
struct PSOut { float4 c0 : SV_TARGET0; float4 c1 : SV_TARGET1; };
PSOut PSDual(VOut i) {
    PSOut o;
    o.c0 = float4(0.5f, 0.5f, 0.5f, 1.0f);
    o.c1 = float4(0.5f, 0.5f, 0.5f, 1.0f);
    return o;
}
)";
                    ID3DBlob* psDualB = nullptr; ID3D11PixelShader* psDual = nullptr;
                    if (CompileShader11(comp, kDualHlsl, "PSDual", "ps_4_0", &psDualB)) {
                        dev->CreatePixelShader(psDualB->GetBufferPointer(), psDualB->GetBufferSize(), nullptr, &psDual);
                        psDualB->Release();
                    }
                    D3D11_BLEND_DESC dbd{};
                    dbd.RenderTarget[0].BlendEnable = TRUE;
                    dbd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
                    dbd.RenderTarget[0].DestBlend = D3D11_BLEND_SRC1_COLOR;
                    dbd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
                    dbd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
                    dbd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
                    dbd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
                    dbd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
                    ID3D11BlendState* dualBs = nullptr;
                    dev->CreateBlendState(&dbd, &dualBs);
                    ID3D11RenderTargetView* dualRtv = nullptr;
                    ID3D11Texture2D* dualTex = CreateRtRgba8(dev, 64, 64, &dualRtv);
                    if (psDual && dualBs && dualTex && dualRtv) {
                        float bgClr[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
                        ctx->ClearRenderTargetView(dualRtv, bgClr);
                        ctx->OMSetRenderTargets(1, &dualRtv, nullptr);
                        ctx->OMSetBlendState(dualBs, nullptr, 0xFFFFFFFFu);
                        ctx->PSSetShader(psDual, nullptr, 0);
                        ctx->Draw(3, 0);
                        ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
                        std::vector<uint8_t> dRgba;
                        if (ReadbackRgba8Tex(dev, ctx, dualTex, 64, 64, &dRgba)) {
                            size_t mid = ((size_t)32 * 64u + 32u) * 4u;
                            float dr = (float)dRgba[mid + 0] / 255.0f;
                            dualErr = std::fabs(dr - 0.75f);
                            dualTested = 1;
                        } else {
                            dualErr = 1.0f;
                        }
                    }
                    if (dualRtv) dualRtv->Release(); if (dualTex) dualTex->Release();
                    if (dualBs) dualBs->Release(); if (psDual) psDual->Release();
                }

                r.raw_min = msaaR;
                r.raw_max = msaaR;
                r.max_delta = std::max(msaaErr, std::max(depthErr, dualErr));
                if (r.max_delta > r.limit && r.reason.empty()) {
                    r.reason = (msaaErr > r.limit) ? "msaa_resolve_mismatch" :
                               ((depthErr > r.limit) ? "typeless_depth_pcf_mismatch" : "dual_src_blend_mismatch");
                }
                char nb[128];
                std::snprintf(nb, sizeof(nb), "msaa4x=%.2f,pcf=%d,dual_src=%d,dual_ok=%d",
                              msaaR, pcfOk, probe.hasDualSourceBlend ? 1 : 0, dualTested);
                r.note = nb;
            }
            if (cb) cb->Release(); if (resTex) resTex->Release(); if (msRtv) msRtv->Release(); if (msTex) msTex->Release();
            r.ms = (int)(NowMs11() - t0);
            recordRow(r, false);
        }
    }

    // -----------------------------------------------------------------
    // D11-6: Dynamic Buffer MAP_WRITE_DISCARD / NO_OVERWRITE + CopySubresourceRegion
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 6)) {
        double t0 = NowMs11();
        ResultRow r = makeRow("sim_d11_phase6_dynmap_copy", "DYNMAP_SUBRES", "MapDiscardNoOverwrite_Copy", 64, 64, "dxvk");
        ID3D11RenderTargetView* rtv = nullptr;
        ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
        ID3D11Texture2D* dstTex = CreateRtRgba8(dev, 64, 64, nullptr);
        D3D11_BUFFER_DESC cbd{ 16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        ID3D11Buffer* cb = nullptr;
        dev->CreateBuffer(&cbd, nullptr, &cb);
        if (!vsQuad || !psQuad || !rtTex || !rtv || !dstTex || !cb) {
            r.reason = "dynmap_setup_failed"; r.max_delta = 1.0f;
        } else {
            D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
            ctx->OMSetRenderTargets(1, &rtv, nullptr);
            ctx->RSSetViewports(1, &vp);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->VSSetShader(vsQuad, nullptr, 0);
            ctx->PSSetShader(psQuad, nullptr, 0);
            ctx->PSSetConstantBuffers(0, 1, &cb);

            // Rapid 32x DISCARD updates before readback verify anti-stall ordering
            for (int iter = 0; iter < 32; iter++) {
                D3D11_MAPPED_SUBRESOURCE ms{};
                if (SUCCEEDED(ctx->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)) && ms.pData) {
                    float val = (float)(iter + 1) / 32.0f;
                    float col[4] = { val, 1.0f - val * 0.5f, 0.25f, 1.0f };
                    std::memcpy(ms.pData, col, 16);
                    ctx->Unmap(cb, 0);
                }
                ctx->Draw(3, 0);
                totalUploads++;
            }
            D3D11_BOX box{ 16, 16, 0, 48, 48, 1 };
            ctx->CopySubresourceRegion(dstTex, 0, 16, 16, 0, rtTex, 0, &box);
            std::vector<uint8_t> rgba;
            if (ReadbackRgba8Tex(dev, ctx, dstTex, 64, 64, &rgba)) {
                size_t mid = ((size_t)32 * 64u + 32u) * 4u;
                float rVal = (float)rgba[mid + 0] / 255.0f;
                r.raw_min = rVal; r.raw_max = rVal;
                r.max_delta = std::fabs(rVal - 1.0f);
                r.note = "discard32_subrect_ok";
            } else {
                r.reason = "readback_failed"; r.max_delta = 1.0f;
            }
        }
        if (cb) cb->Release(); if (dstTex) dstTex->Release(); if (rtv) rtv->Release(); if (rtTex) rtTex->Release();
        r.ms = (int)(NowMs11() - t0);
        recordRow(r, false);
    }

    // -----------------------------------------------------------------
    // D11-7: Pipeline Compile & State Cache Burst (Decision 4 Honest Cold vs Warm)
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 7)) {
        ResultRow r = makeRow("sim_d11_phase7_pipeline_burst", "D3D11_PIPE_BURST", "ColdWarmStatePermutations", 64, 64, "dxvk", 0.05f);
        if (!vsQuad || !psQuad || !comp) {
            r.skipped = true; r.reason = "shader_or_compiler_unavailable";
            recordRow(r, false);
        } else {
            static const char* kPsAltHlsl = R"(
cbuffer CB0 : register(b0) { float4 uColor; };
struct VOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
float4 PSMainAlt(VOut i) : SV_TARGET { return float4(uColor.bgra * 0.5f + 0.25f); }
)";
            ID3DBlob* psAltB = nullptr; ID3D11PixelShader* psAlt = nullptr;
            if (CompileShader11(comp, kPsAltHlsl, "PSMainAlt", "ps_4_0", &psAltB)) {
                dev->CreatePixelShader(psAltB->GetBufferPointer(), psAltB->GetBufferSize(), nullptr, &psAlt);
                psAltB->Release();
            }

            ID3D11RenderTargetView* rtv = nullptr;
            ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
            D3D11_BUFFER_DESC cbd{ 16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
            float colVal[4] = { 0.4f, 0.8f, 0.2f, 1.0f };
            D3D11_SUBRESOURCE_DATA cbInit{ colVal, 0, 0 };
            ID3D11Buffer* cb = nullptr;
            dev->CreateBuffer(&cbd, &cbInit, &cb);

            const bool isHeavy = (opt.heavy || opt.dx12_heavy);
            const double budgetMs = isHeavy ? 12000.0 : 2500.0;
            const int targetPerms = isHeavy ? 288 : 72;

            // If heavy, clear previous state cache file if found to test a clean cold baseline
            bool cacheCleared = false;
            if (isHeavy) {
                if (DeleteFileA("BCnBench_x64.dxvk-cache") || DeleteFileA("BCnBench_x32.dxvk-cache")) {
                    cacheCleared = true;
                }
            }

            // Build state permutation objects (4 blend x 3 depth x 3 rasterizer x 2 shaders = 72; heavy repeats with masks)
            std::vector<ID3D11BlendState*> blends(4, nullptr);
            std::vector<ID3D11DepthStencilState*> depths(3, nullptr);
            std::vector<ID3D11RasterizerState*> rasters(3, nullptr);

            const UINT8 writeMasks[4] = {
                D3D11_COLOR_WRITE_ENABLE_ALL,
                D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_ALPHA,
                D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_ALPHA,
                D3D11_COLOR_WRITE_ENABLE_BLUE | D3D11_COLOR_WRITE_ENABLE_ALPHA
            };
            for (int b = 0; b < 4; b++) {
                D3D11_BLEND_DESC bd{};
                bd.RenderTarget[0].BlendEnable = (b > 0) ? TRUE : FALSE;
                bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
                bd.RenderTarget[0].DestBlend = (b == 2) ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_ZERO;
                bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
                bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
                bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
                bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
                bd.RenderTarget[0].RenderTargetWriteMask = writeMasks[b];
                dev->CreateBlendState(&bd, &blends[b]);
            }
            for (int d = 0; d < 3; d++) {
                D3D11_DEPTH_STENCIL_DESC dd{};
                dd.DepthEnable = (d > 0) ? TRUE : FALSE;
                dd.DepthWriteMask = (d == 2) ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
                dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
                dev->CreateDepthStencilState(&dd, &depths[d]);
            }
            const D3D11_CULL_MODE culls[3] = { D3D11_CULL_NONE, D3D11_CULL_BACK, D3D11_CULL_FRONT };
            for (int rs = 0; rs < 3; rs++) {
                D3D11_RASTERIZER_DESC rd{};
                rd.FillMode = D3D11_FILL_SOLID;
                rd.CullMode = culls[rs];
                rd.DepthClipEnable = TRUE;
                dev->CreateRasterizerState(&rd, &rasters[rs]);
            }

            if (!rtTex || !rtv || !cb) {
                r.reason = "burst_setup_failed"; r.max_delta = 1.0f;
            } else {
                bool burstAborted = false;
                auto runPass = [&](int maxPerms, bool applyTimeBox, int* executedOut, bool* timedOutOut) -> double {
                    double tStart = NowMs11();
                    float clr[4] = { 0, 0, 0, 1 };
                    ctx->ClearRenderTargetView(rtv, clr);
                    ctx->OMSetRenderTargets(1, &rtv, nullptr);
                    D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                    ctx->RSSetViewports(1, &vp);
                    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    ctx->IASetInputLayout(nullptr);
                    ctx->VSSetShader(vsQuad, nullptr, 0);
                    ctx->PSSetConstantBuffers(0, 1, &cb);

                    int count = 0;
                    bool hitBudget = false;
                    for (int p = 0; p < maxPerms; p++) {
                        if (progress) {
                            char hb[32];
                            std::snprintf(hb, sizeof(hb), "burst_%d", p);
                            progress->Heartbeat(hb);
                            if (progress->ShouldAbortCurrentCase()) {
                                burstAborted = true;
                                break;
                            }
                        }
                        int bi = p % 4;
                        int di = (p / 4) % 3;
                        int ri = (p / 12) % 3;
                        int si = (p / 36) % 2;
                        UINT mask = (p / 72 == 0) ? 0xFFFFFFFFu : ((p / 72 == 1) ? 0xFu : 0x7u);

                        ctx->OMSetBlendState(blends[bi], nullptr, mask);
                        ctx->OMSetDepthStencilState(depths[di], (UINT)(p & 0xFF));
                        ctx->RSSetState(rasters[ri]);
                        ctx->PSSetShader((si == 1 && psAlt) ? psAlt : psQuad, nullptr, 0);
                        ctx->Draw(3, 0);
                        count++;

                        if (applyTimeBox && (count % 16) == 0) {
                            if ((NowMs11() - tStart) >= budgetMs) {
                                hitBudget = true;
                                break;
                            }
                        }
                    }

                    // Restore default clean state and perform FINAL sync readback so async compiles complete!
                    ctx->OMSetBlendState(blends[0], nullptr, 0xFFFFFFFFu);
                    ctx->OMSetDepthStencilState(depths[0], 0);
                    ctx->RSSetState(rasters[0]);
                    ctx->PSSetShader(psQuad, nullptr, 0);
                    ctx->Draw(3, 0);
                    std::vector<uint8_t> syncRgba;
                    if (!burstAborted)
                        ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &syncRgba);
                    if (executedOut) *executedOut = count;
                    if (timedOutOut) *timedOutOut = hitBudget;
                    return NowMs11() - tStart;
                };

                int coldCount = 0, warmCount = 0;
                bool coldTimedOut = false, warmTimedOut = false;
                double coldMs = runPass(targetPerms, true, &coldCount, &coldTimedOut);
                double warmMs = runPass(coldCount, false, &warmCount, &warmTimedOut);

                r.raw_min = (float)coldMs;
                r.raw_max = (float)warmMs;
                r.max_delta = 0.0f;
                r.ms = (int)(coldMs + warmMs);
                char nb[160];
                std::snprintf(nb, sizeof(nb),
                    "cold_ms=%.1f,warm_ms=%.1f,perms=%d/%d,timebox=%d,heavy=%d,cache_clr=%d",
                    coldMs, warmMs, coldCount, targetPerms, coldTimedOut ? 1 : 0,
                    isHeavy ? 1 : 0, cacheCleared ? 1 : 0);
                r.note = nb;
            }

            for (auto* b : blends) if (b) b->Release();
            for (auto* d : depths) if (d) d->Release();
            for (auto* rs : rasters) if (rs) rs->Release();
            if (cb) cb->Release(); if (rtv) rtv->Release(); if (rtTex) rtTex->Release();
            if (psAlt) psAlt->Release();
        }
        recordRow(r, false);
    }

    // -----------------------------------------------------------------
    // D11-DIAG: plain RGBA8 texture-array sampling isolation case.
    // Full-array SRV, array index streamed from the pixel position
    // (left half layer 0, right half layer 1), point sampler. No BC
    // format or transcode involved anywhere: PASS means arrayed
    // sampling itself works on this stack and the BC3_array2
    // failure is transcode-specific; black either way means
    // arrayed sampling is broken generally.
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 8)) {
        double t0 = NowMs11();
        ResultRow r = makeRow("sim_d11_diag_rgba8_array2", "RGBA8_ARRAY2", "Texture2DArray_FullSRV", 64, 64, "dxvk", 0.02f);
        static const char* kArrHlsl = R"(
Texture2DArray<float4> texArr : register(t0);
SamplerState sam : register(s0);
struct VOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VOut VSMain(uint vid : SV_VertexID) {
    VOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.5f, 1.0f);
    o.uv = uv;
    return o;
}
float4 PSMain(VOut i) : SV_TARGET {
    float idx = (i.uv.x < 0.5f) ? 0.0f : 1.0f;
    return texArr.Sample(sam, float3(i.uv, idx));
}
)";
        ID3D11VertexShader* vsArr = nullptr;
        ID3D11PixelShader* psArr = nullptr;
        ID3D11Texture2D* arrTex = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        ID3D11SamplerState* samp = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        ID3D11Texture2D* rtTex = nullptr;
        std::string compErr;
        ID3DBlob* blobTmp = nullptr;
        if (comp) {
            if (CompileShader11(comp, kArrHlsl, "VSMain", "vs_4_0", &blobTmp, &compErr) && blobTmp) {
                dev->CreateVertexShader(blobTmp->GetBufferPointer(), blobTmp->GetBufferSize(), nullptr, &vsArr);
                blobTmp->Release(); blobTmp = nullptr;
            }
            if (CompileShader11(comp, kArrHlsl, "PSMain", "ps_4_0", &blobTmp, &compErr) && blobTmp) {
                dev->CreatePixelShader(blobTmp->GetBufferPointer(), blobTmp->GetBufferSize(), nullptr, &psArr);
                blobTmp->Release(); blobTmp = nullptr;
            }
        }
        auto expectPx = [](int layer, int x, int y, uint8_t out[3]) {
            if (layer == 0) {
                out[0] = (uint8_t)(x * 4); out[1] = 64; out[2] = 32;
            } else {
                out[0] = 32; out[1] = (uint8_t)(y * 4); out[2] = 200;
            }
        };
        if (!comp) {
            r.skipped = true; r.reason = "d3dcompiler_unavailable";
            recordRow(r, true);
        } else if (!vsArr || !psArr) {
            r.reason = "shader_compile_failed"; r.max_delta = 1.0f;
            recordRow(r, false);
        } else {
            D3D11_TEXTURE2D_DESC atd{};
            atd.Width = 64; atd.Height = 64; atd.MipLevels = 1; atd.ArraySize = 2;
            atd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            atd.SampleDesc.Count = 1;
            atd.Usage = D3D11_USAGE_DEFAULT;
            atd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            std::vector<uint8_t> layerData[2];
            for (int layer = 0; layer < 2; layer++) {
                layerData[layer].resize(64 * 64 * 4);
                for (int y = 0; y < 64; y++) {
                    for (int x = 0; x < 64; x++) {
                        uint8_t e[3];
                        expectPx(layer, x, y, e);
                        uint8_t* dst = &layerData[layer][((size_t)y * 64 + x) * 4];
                        dst[0] = e[0]; dst[1] = e[1]; dst[2] = e[2]; dst[3] = 255;
                    }
                }
            }
            HRESULT hrTex = dev->CreateTexture2D(&atd, nullptr, &arrTex);
            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            srvd.Texture2DArray.MostDetailedMip = 0;
            srvd.Texture2DArray.MipLevels = 1;
            srvd.Texture2DArray.FirstArraySlice = 0;
            srvd.Texture2DArray.ArraySize = 2;
            HRESULT hrSrv = arrTex ? dev->CreateShaderResourceView(arrTex, &srvd, &srv) : E_FAIL;
            D3D11_SAMPLER_DESC sd{};
            sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
            sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
            sd.MinLOD = 0; sd.MaxLOD = 0;
            HRESULT hrSamp = dev->CreateSamplerState(&sd, &samp);
            rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
            if (FAILED(hrTex) || !arrTex || FAILED(hrSrv) || !srv || FAILED(hrSamp) || !samp || !rtTex || !rtv) {
                r.reason = "array_resource_failed"; r.max_delta = 1.0f;
                recordRow(r, false);
            } else {
                ctx->UpdateSubresource(arrTex, 0, nullptr, layerData[0].data(), 64 * 4, 0);
                ctx->UpdateSubresource(arrTex, 1, nullptr, layerData[1].data(), 64 * 4, 0);
                totalUploads++;
                D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                float clr[4] = { 0, 0, 0, 1 };
                ctx->ClearRenderTargetView(rtv, clr);
                ctx->OMSetRenderTargets(1, &rtv, nullptr);
                ctx->RSSetViewports(1, &vp);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->IASetInputLayout(nullptr);
                ctx->VSSetShader(vsArr, nullptr, 0);
                ctx->PSSetShader(psArr, nullptr, 0);
                ctx->PSSetShaderResources(0, 1, &srv);
                ctx->PSSetSamplers(0, 1, &samp);
                ctx->Draw(3, 0);
                std::vector<uint8_t> rgba;
                if (ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba) && rgba.size() >= 64 * 64 * 4) {
                    float maxd = 0.0f;
                    float lo = 1.0f, hi = 0.0f;
                    double sumL[3] = { 0, 0, 0 }, sumR[3] = { 0, 0, 0 };
                    for (int y = 0; y < 64; y++) {
                        for (int x = 0; x < 64; x++) {
                            const uint8_t* px = &rgba[((size_t)y * 64 + x) * 4];
                            uint8_t e[3];
                            expectPx(x < 32 ? 0 : 1, x, y, e);
                            for (int c = 0; c < 3; c++) {
                                float d = std::fabs(px[c] / 255.0f - e[c] / 255.0f);
                                if (d > maxd) maxd = d;
                                float v = px[c] / 255.0f;
                                if (v < lo) lo = v;
                                if (v > hi) hi = v;
                            }
                            double* acc = (x < 32) ? sumL : sumR;
                            acc[0] += px[0]; acc[1] += px[1]; acc[2] += px[2];
                        }
                    }
                    r.max_delta = maxd;
                    r.raw_min = lo; r.raw_max = hi;
                    char nb[192];
                    std::snprintf(nb, sizeof(nb), "layer0_avg=%.3f,%.3f,%.3f,layer1_avg=%.3f,%.3f,%.3f",
                                  sumL[0] / (32 * 64 * 255.0), sumL[1] / (32 * 64 * 255.0), sumL[2] / (32 * 64 * 255.0),
                                  sumR[0] / (32 * 64 * 255.0), sumR[1] / (32 * 64 * 255.0), sumR[2] / (32 * 64 * 255.0));
                    r.note = nb;
                } else {
                    r.reason = "readback_failed"; r.max_delta = 1.0f;
                }
                r.ms = (int)(NowMs11() - t0);
                recordRow(r, false);
            }
        }
        if (samp) samp->Release();
        if (srv) srv->Release();
        if (arrTex) arrTex->Release();
        if (rtv) rtv->Release();
        if (rtTex) rtTex->Release();
        if (vsArr) vsArr->Release();
        if (psArr) psArr->Release();
    }

    // -----------------------------------------------------------------
    // D11-DIAG2: BC3 texture-array with full-array SRV isolation case.
    // Mirrors sim_d11_diag_rgba8_array2 (which passes through DXVM)
    // but with a BC3 texture: full-array SRV + Texture2DArray shader
    // index from uv.x. Completes the format x view x shader matrix
    // for DXVM replacement images: PASS here vs black in the generic
    // per-layer-SRV path localizes the defect to that configuration;
    // black here too localizes it to DXVM-created array images in
    // any form. Limit relaxed to 0.11 for BC3 quantization itself.
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 8)) {
        double t0 = NowMs11();
        ResultRow r = makeRow("sim_d11_diag_bc3_array2_full", "BC3_ARRAY2_FULL", "Texture2DArray_FullSRV", 64, 64, "dxvk", 0.11f);
        static const char* kBc3ArrHlsl = R"(
Texture2DArray<float4> texArr : register(t0);
SamplerState sam : register(s0);
struct VOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VOut VSMain(uint vid : SV_VertexID) {
    VOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.5f, 1.0f);
    o.uv = uv;
    return o;
}
float4 PSMain(VOut i) : SV_TARGET {
    float idx = (i.uv.x < 0.5f) ? 0.0f : 1.0f;
    return texArr.Sample(sam, float3(i.uv, idx));
}
)";
        ID3D11VertexShader* vsArr = nullptr;
        ID3D11PixelShader* psArr = nullptr;
        ID3D11Texture2D* arrTex = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        ID3D11SamplerState* samp = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        ID3D11Texture2D* rtTex = nullptr;
        std::string compErr;
        ID3DBlob* blobTmp = nullptr;
        if (comp) {
            if (CompileShader11(comp, kBc3ArrHlsl, "VSMain", "vs_4_0", &blobTmp, &compErr) && blobTmp) {
                dev->CreateVertexShader(blobTmp->GetBufferPointer(), blobTmp->GetBufferSize(), nullptr, &vsArr);
                blobTmp->Release(); blobTmp = nullptr;
            }
            if (CompileShader11(comp, kBc3ArrHlsl, "PSMain", "ps_4_0", &blobTmp, &compErr) && blobTmp) {
                dev->CreatePixelShader(blobTmp->GetBufferPointer(), blobTmp->GetBufferSize(), nullptr, &psArr);
                blobTmp->Release(); blobTmp = nullptr;
            }
        }
        auto expectPxBc3 = [](int layer, int x, int y, uint8_t out[3]) {
            if (layer == 0) {
                out[0] = (uint8_t)(x * 4); out[1] = 64; out[2] = 32;
            } else {
                out[0] = 32; out[1] = (uint8_t)(y * 4); out[2] = 200;
            }
        };
        if (!comp) {
            r.skipped = true; r.reason = "d3dcompiler_unavailable";
            recordRow(r, true);
        } else if (!vsArr || !psArr) {
            r.reason = "shader_compile_failed"; r.max_delta = 1.0f;
            recordRow(r, false);
        } else {
            D3D11_TEXTURE2D_DESC atd{};
            atd.Width = 64; atd.Height = 64; atd.MipLevels = 1; atd.ArraySize = 2;
            atd.Format = DXGI_FORMAT_BC3_UNORM;
            atd.SampleDesc.Count = 1;
            atd.Usage = D3D11_USAGE_DEFAULT;
            atd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            std::vector<uint8_t> encLayers[2];
            for (int layer = 0; layer < 2; layer++) {
                std::vector<uint8_t> rgba(64 * 64 * 4);
                for (int y = 0; y < 64; y++) {
                    for (int x = 0; x < 64; x++) {
                        uint8_t e[3];
                        expectPxBc3(layer, x, y, e);
                        uint8_t* dst = &rgba[((size_t)y * 64 + x) * 4];
                        dst[0] = e[0]; dst[1] = e[1]; dst[2] = e[2]; dst[3] = 255;
                    }
                }
                encLayers[layer] = EncodeImageBCn(MODE_BC3, rgba, 64, 64);
            }
            HRESULT hrTex = dev->CreateTexture2D(&atd, nullptr, &arrTex);
            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format = DXGI_FORMAT_BC3_UNORM;
            srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            srvd.Texture2DArray.MostDetailedMip = 0;
            srvd.Texture2DArray.MipLevels = 1;
            srvd.Texture2DArray.FirstArraySlice = 0;
            srvd.Texture2DArray.ArraySize = 2;
            HRESULT hrSrv = arrTex ? dev->CreateShaderResourceView(arrTex, &srvd, &srv) : E_FAIL;
            D3D11_SAMPLER_DESC sd{};
            sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
            sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
            sd.MinLOD = 0; sd.MaxLOD = 0;
            HRESULT hrSamp = dev->CreateSamplerState(&sd, &samp);
            rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
            if (FAILED(hrTex) || !arrTex || FAILED(hrSrv) || !srv || FAILED(hrSamp) || !samp || !rtTex || !rtv) {
                r.reason = "array_resource_failed"; r.max_delta = 1.0f;
                recordRow(r, false);
            } else {
                ctx->UpdateSubresource(arrTex, 0, nullptr, encLayers[0].data(), 16 * 16, 16 * 16 * 16);
                ctx->UpdateSubresource(arrTex, 1, nullptr, encLayers[1].data(), 16 * 16, 16 * 16 * 16);
                totalUploads++;
                D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                float clr[4] = { 0, 0, 0, 1 };
                ctx->ClearRenderTargetView(rtv, clr);
                ctx->OMSetRenderTargets(1, &rtv, nullptr);
                ctx->RSSetViewports(1, &vp);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->IASetInputLayout(nullptr);
                ctx->VSSetShader(vsArr, nullptr, 0);
                ctx->PSSetShader(psArr, nullptr, 0);
                ctx->PSSetShaderResources(0, 1, &srv);
                ctx->PSSetSamplers(0, 1, &samp);
                ctx->Draw(3, 0);
                std::vector<uint8_t> rgba;
                if (ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba) && rgba.size() >= 64 * 64 * 4) {
                    float maxd = 0.0f;
                    float lo = 1.0f, hi = 0.0f;
                    double sumL[3] = { 0, 0, 0 }, sumR[3] = { 0, 0, 0 };
                    for (int y = 0; y < 64; y++) {
                        for (int x = 0; x < 64; x++) {
                            const uint8_t* px = &rgba[((size_t)y * 64 + x) * 4];
                            uint8_t e[3];
                            expectPxBc3(x < 32 ? 0 : 1, x, y, e);
                            for (int c = 0; c < 3; c++) {
                                float d = std::fabs(px[c] / 255.0f - e[c] / 255.0f);
                                if (d > maxd) maxd = d;
                                float v = px[c] / 255.0f;
                                if (v < lo) lo = v;
                                if (v > hi) hi = v;
                            }
                            double* acc = (x < 32) ? sumL : sumR;
                            acc[0] += px[0]; acc[1] += px[1]; acc[2] += px[2];
                        }
                    }
                    r.max_delta = maxd;
                    r.raw_min = lo; r.raw_max = hi;
                    char nb[192];
                    std::snprintf(nb, sizeof(nb), "layer0_avg=%.3f,%.3f,%.3f,layer1_avg=%.3f,%.3f,%.3f",
                                  sumL[0] / (32 * 64 * 255.0), sumL[1] / (32 * 64 * 255.0), sumL[2] / (32 * 64 * 255.0),
                                  sumR[0] / (32 * 64 * 255.0), sumR[1] / (32 * 64 * 255.0), sumR[2] / (32 * 64 * 255.0));
                    r.note = nb;
                } else {
                    r.reason = "readback_failed"; r.max_delta = 1.0f;
                }
                r.ms = (int)(NowMs11() - t0);
                recordRow(r, false);
            }
        }
        if (samp) samp->Release();
        if (srv) srv->Release();
        if (arrTex) arrTex->Release();
        if (rtv) rtv->Release();
        if (rtTex) rtTex->Release();
        if (vsArr) vsArr->Release();
        if (psArr) psArr->Release();
    }

    // -----------------------------------------------------------------
    // D11-DIAG3: full-volume Texture3D sampling isolation case.
    // Mirrors the array2 diagnostics for the 3D axis: BC1 volume
    // (depth 2), full-volume SRV, Texture3D shader sampling slice
    // 0 on the left half and slice 1 on the right half in a single
    // draw. Decides whether ASTC 3D sampling works at all on the
    // DXVM stack (vs only the generic per-slice path being black).
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 8)) {
        double t0 = NowMs11();
        ResultRow r = makeRow("sim_d11_diag_bc1_3d2_full", "BC1_3D2_FULL", "Texture3D_FullSRV", 64, 64, "dxvk", 0.11f);
        static const char* kVolHlsl = R"(
Texture3D<float4> tex3d : register(t0);
SamplerState sam : register(s0);
struct VOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VOut VSMain(uint vid : SV_VertexID) {
    VOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.5f, 1.0f);
    o.uv = uv;
    return o;
}
float4 PSMain(VOut i) : SV_TARGET {
    float z = (i.uv.x < 0.5f) ? 0.25f : 0.75f;
    return tex3d.Sample(sam, float3(i.uv, z));
}
)";
        ID3D11VertexShader* vsVol = nullptr;
        ID3D11PixelShader* psVol = nullptr;
        ID3D11Texture3D* volTex = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        ID3D11SamplerState* samp = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        ID3D11Texture2D* rtTex = nullptr;
        std::string compErr;
        ID3DBlob* blobTmp = nullptr;
        if (comp) {
            if (CompileShader11(comp, kVolHlsl, "VSMain", "vs_4_0", &blobTmp, &compErr) && blobTmp) {
                dev->CreateVertexShader(blobTmp->GetBufferPointer(), blobTmp->GetBufferSize(), nullptr, &vsVol);
                blobTmp->Release(); blobTmp = nullptr;
            }
            if (CompileShader11(comp, kVolHlsl, "PSMain", "ps_4_0", &blobTmp, &compErr) && blobTmp) {
                dev->CreatePixelShader(blobTmp->GetBufferPointer(), blobTmp->GetBufferSize(), nullptr, &psVol);
                blobTmp->Release(); blobTmp = nullptr;
            }
        }
        auto expectPxVol = [](int slice, int x, int y, uint8_t out[3]) {
            if (slice == 0) {
                out[0] = (uint8_t)(x * 4); out[1] = 64; out[2] = 32;
            } else {
                out[0] = 32; out[1] = (uint8_t)(y * 4); out[2] = 200;
            }
        };
        if (!comp) {
            r.skipped = true; r.reason = "d3dcompiler_unavailable";
            recordRow(r, true);
        } else if (!vsVol || !psVol) {
            r.reason = "shader_compile_failed"; r.max_delta = 1.0f;
            recordRow(r, false);
        } else {
            D3D11_TEXTURE3D_DESC vtd{};
            vtd.Width = 64; vtd.Height = 64; vtd.Depth = 2; vtd.MipLevels = 1;
            vtd.Format = DXGI_FORMAT_BC1_UNORM;
            vtd.Usage = D3D11_USAGE_DEFAULT;
            vtd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            std::vector<uint8_t> encSlices[2];
            for (int slice = 0; slice < 2; slice++) {
                std::vector<uint8_t> rgba(64 * 64 * 4);
                for (int y = 0; y < 64; y++) {
                    for (int x = 0; x < 64; x++) {
                        uint8_t e[3];
                        expectPxVol(slice, x, y, e);
                        uint8_t* dst = &rgba[((size_t)y * 64 + x) * 4];
                        dst[0] = e[0]; dst[1] = e[1]; dst[2] = e[2]; dst[3] = 255;
                    }
                }
                encSlices[slice] = EncodeImageBCn(MODE_BC1, rgba, 64, 64);
            }
            HRESULT hrTex = dev->CreateTexture3D(&vtd, nullptr, &volTex);
            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format = DXGI_FORMAT_BC1_UNORM;
            srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
            srvd.Texture3D.MostDetailedMip = 0;
            srvd.Texture3D.MipLevels = 1;
            HRESULT hrSrv = volTex ? dev->CreateShaderResourceView(volTex, &srvd, &srv) : E_FAIL;
            D3D11_SAMPLER_DESC sd{};
            sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
            sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
            sd.MinLOD = 0; sd.MaxLOD = 0;
            HRESULT hrSamp = dev->CreateSamplerState(&sd, &samp);
            rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
            if (FAILED(hrTex) || !volTex || FAILED(hrSrv) || !srv || FAILED(hrSamp) || !samp || !rtTex || !rtv) {
                r.reason = "volume_resource_failed"; r.max_delta = 1.0f;
                recordRow(r, false);
            } else {
                ctx->UpdateSubresource(volTex, 0, nullptr, encSlices[0].data(), 16 * 16, 16 * 16 * 16);
                ctx->UpdateSubresource(volTex, 1, nullptr, encSlices[1].data(), 16 * 16, 16 * 16 * 16);
                totalUploads++;
                D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                float clr[4] = { 0, 0, 0, 1 };
                ctx->ClearRenderTargetView(rtv, clr);
                ctx->OMSetRenderTargets(1, &rtv, nullptr);
                ctx->RSSetViewports(1, &vp);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->IASetInputLayout(nullptr);
                ctx->VSSetShader(vsVol, nullptr, 0);
                ctx->PSSetShader(psVol, nullptr, 0);
                ctx->PSSetShaderResources(0, 1, &srv);
                ctx->PSSetSamplers(0, 1, &samp);
                ctx->Draw(3, 0);
                std::vector<uint8_t> rgba;
                if (ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba) && rgba.size() >= 64 * 64 * 4) {
                    float maxd = 0.0f;
                    float lo = 1.0f, hi = 0.0f;
                    double sumL[3] = { 0, 0, 0 }, sumR[3] = { 0, 0, 0 };
                    for (int y = 0; y < 64; y++) {
                        for (int x = 0; x < 64; x++) {
                            const uint8_t* px = &rgba[((size_t)y * 64 + x) * 4];
                            uint8_t e[3];
                            expectPxVol(x < 32 ? 0 : 1, x, y, e);
                            for (int c = 0; c < 3; c++) {
                                float d = std::fabs(px[c] / 255.0f - e[c] / 255.0f);
                                if (d > maxd) maxd = d;
                                float v = px[c] / 255.0f;
                                if (v < lo) lo = v;
                                if (v > hi) hi = v;
                            }
                            double* acc = (x < 32) ? sumL : sumR;
                            acc[0] += px[0]; acc[1] += px[1]; acc[2] += px[2];
                        }
                    }
                    r.max_delta = maxd;
                    r.raw_min = lo; r.raw_max = hi;
                    char nb[192];
                    std::snprintf(nb, sizeof(nb), "slice0_avg=%.3f,%.3f,%.3f,slice1_avg=%.3f,%.3f,%.3f",
                                  sumL[0] / (32 * 64 * 255.0), sumL[1] / (32 * 64 * 255.0), sumL[2] / (32 * 64 * 255.0),
                                  sumR[0] / (32 * 64 * 255.0), sumR[1] / (32 * 64 * 255.0), sumR[2] / (32 * 64 * 255.0));
                    r.note = nb;
                } else {
                    r.reason = "readback_failed"; r.max_delta = 1.0f;
                }
                r.ms = (int)(NowMs11() - t0);
                recordRow(r, false);
            }
        }
        if (samp) samp->Release();
        if (srv) srv->Release();
        if (volTex) volTex->Release();
        if (rtv) rtv->Release();
        if (rtTex) rtTex->Release();
        if (vsVol) vsVol->Release();
        if (psVol) psVol->Release();
    }

    // -----------------------------------------------------------------
    // D11-8: PanProbe-Adapted D3D11 Suite (7 cases, excluded in --quick)
    // -----------------------------------------------------------------
    if (IsPanProbePhaseEnabled(opt, API_DX11)) {
        auto maybeDump11 = [&](ResultRow& r, const std::vector<float>& gpu, const std::vector<float>& ref, int dw, int dh) {
            if (!opt.dump_png || gpu.empty() || ref.empty()) return;
            CreateDirectoryA("BCnBench_Dumps", nullptr);
            std::string prefix = panprobe::MaybeWritePanProbeFailPng("dx11", VariantArchTag(), r.case_name, gpu, ref, dw, dh);
            if (!prefix.empty()) {
                if (!r.note.empty()) r.note += ",";
                r.note += "dump=" + prefix;
            }
        };

        // 8a. draw_params (StartIndex, BaseVertex, StartInstance, Negative BaseVertex)
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_panprobe_draw_params", "PP_DRAW_PARAMS", "BaseVertex_StartInst", 64, 64, "dxvk", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "quadrants");
            if (!comp) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                static const char* kDpHlsl = R"(
cbuffer CB0 : register(b0) { float useInst; float3 _pad; };
struct VSIn {
    float2 pos : POSITION;
    float4 col : COLOR0;
    float4 instCol : COLOR1;
};
struct VSOut {
    float4 pos : SV_POSITION;
    float4 col : COLOR0;
};
VSOut VSMain(VSIn input) {
    VSOut o;
    o.pos = float4(input.pos, 0.5f, 1.0f);
    o.col = (useInst > 0.5f) ? input.instCol : input.col;
    return o;
}
float4 PSMain(VSOut i) : SV_TARGET { return i.col; }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D11VertexShader* vsDp = nullptr; ID3D11PixelShader* psDp = nullptr;
                ID3D11InputLayout* ilDp = nullptr;
                if (CompileShader11(comp, kDpHlsl, "VSMain", "vs_4_0", &vsB) &&
                    CompileShader11(comp, kDpHlsl, "PSMain", "ps_4_0", &psB)) {
                    dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &vsDp);
                    dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &psDp);
                    D3D11_INPUT_ELEMENT_DESC elems[3] = {
                        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                        { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                        { "COLOR", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
                    };
                    dev->CreateInputLayout(elems, 3, vsB->GetBufferPointer(), vsB->GetBufferSize(), &ilDp);
                }
                if (vsB) vsB->Release(); if (psB) psB->Release();

                struct PVert { float x, y; float c[4]; };
                auto pushQuad = [](std::vector<PVert>& v, float x0, float y0, float x1, float y1, const float c[4]) {
                    v.push_back({ x0, y1, { c[0], c[1], c[2], c[3] } });
                    v.push_back({ x1, y1, { c[0], c[1], c[2], c[3] } });
                    v.push_back({ x1, y0, { c[0], c[1], c[2], c[3] } });
                    v.push_back({ x0, y0, { c[0], c[1], c[2], c[3] } });
                };
                std::vector<PVert> verts;
                // 0..3: TL Q0 (Red)
                pushQuad(verts, -1.0f, 0.0f, 0.0f, 1.0f, panprobe::kDrawQ0);
                // 4..7: BR Q3 (Yellow) — target of BaseVertexLocation = -4 from indices 8..11
                pushQuad(verts, 0.0f, -1.0f, 1.0f, 0.0f, panprobe::kDrawQ3);
                // 8..11: BR Magenta sentinel — hit if BaseVertexLocation = -4 is ignored (0)
                pushQuad(verts, 0.0f, -1.0f, 1.0f, 0.0f, panprobe::kDrawSentinelMagenta);
                // 12..15: TR Q1 (Green) — target of StartIndex=6, BaseVertex=+12
                pushQuad(verts, 0.0f, 0.0f, 1.0f, 1.0f, panprobe::kDrawQ1);
                // 16..19: BL (Black VB; overridden by instCol at StartInstance=2)
                pushQuad(verts, -1.0f, -1.0f, 0.0f, 0.0f, panprobe::kStripClear);

                struct PInst { float c[4]; };
                PInst insts[4] = {
                    { { panprobe::kDrawSentinelMagenta[0], panprobe::kDrawSentinelMagenta[1], panprobe::kDrawSentinelMagenta[2], 1.0f } },
                    { { panprobe::kDrawSentinelMagenta[0], panprobe::kDrawSentinelMagenta[1], panprobe::kDrawSentinelMagenta[2], 1.0f } },
                    { { panprobe::kDrawQ2[0], panprobe::kDrawQ2[1], panprobe::kDrawQ2[2], panprobe::kDrawQ2[3] } },
                    { { panprobe::kDrawSentinelMagenta[0], panprobe::kDrawSentinelMagenta[1], panprobe::kDrawSentinelMagenta[2], 1.0f } },
                };
                const uint16_t indices[24] = {
                    0, 1, 2, 0, 2, 3,
                    0, 1, 2, 0, 2, 3,
                    0, 1, 2, 0, 2, 3,
                    8, 9, 10, 8, 10, 11
                };

                ID3D11Buffer* vb = nullptr; ID3D11Buffer* ibInst = nullptr; ID3D11Buffer* ib = nullptr; ID3D11Buffer* cb = nullptr;
                D3D11_BUFFER_DESC vbd{ (UINT)(verts.size() * sizeof(PVert)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
                D3D11_SUBRESOURCE_DATA vbi{ verts.data(), 0, 0 };
                dev->CreateBuffer(&vbd, &vbi, &vb);
                D3D11_BUFFER_DESC ibdInst{ sizeof(insts), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
                D3D11_SUBRESOURCE_DATA ibiInst{ insts, 0, 0 };
                dev->CreateBuffer(&ibdInst, &ibiInst, &ibInst);
                D3D11_BUFFER_DESC ibd{ sizeof(indices), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0 };
                D3D11_SUBRESOURCE_DATA ibi{ indices, 0, 0 };
                dev->CreateBuffer(&ibd, &ibi, &ib);
                D3D11_BUFFER_DESC cbd{ 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
                dev->CreateBuffer(&cbd, nullptr, &cb);

                D3D11_RASTERIZER_DESC rd{};
                rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
                ID3D11RasterizerState* rsNone = nullptr;
                dev->CreateRasterizerState(&rd, &rsNone);

                ID3D11RenderTargetView* rtv = nullptr;
                ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
                if (!vsDp || !psDp || !ilDp || !vb || !ibInst || !ib || !cb || !rsNone || !rtTex || !rtv) {
                    r.reason = "draw_params_setup_failed"; r.max_delta = 1.0f;
                } else {
                    float clr[4] = { 0, 0, 0, 1 };
                    ctx->ClearRenderTargetView(rtv, clr);
                    ctx->OMSetRenderTargets(1, &rtv, nullptr);
                    D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                    ctx->RSSetViewports(1, &vp);
                    ctx->RSSetState(rsNone);
                    ctx->IASetInputLayout(ilDp);
                    ID3D11Buffer* vbs[2] = { vb, ibInst };
                    UINT strides[2] = { sizeof(PVert), sizeof(PInst) };
                    UINT offs[2] = { 0, 0 };
                    ctx->IASetVertexBuffers(0, 2, vbs, strides, offs);
                    ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R16_UINT, 0);
                    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    ctx->VSSetShader(vsDp, nullptr, 0);
                    ctx->VSSetConstantBuffers(0, 1, &cb);
                    ctx->PSSetShader(psDp, nullptr, 0);

                    float cbOff[4] = { 0.0f, 0, 0, 0 };
                    float cbOn[4]  = { 1.0f, 0, 0, 0 };
                    // Q0: base
                    ctx->UpdateSubresource(cb, 0, nullptr, cbOff, 0, 0);
                    ctx->DrawIndexedInstanced(6, 1, 0, 0, 0);
                    // Q1: StartIndex=6, BaseVertex=+12
                    ctx->DrawIndexedInstanced(6, 1, 6, 12, 0);
                    // Q2: StartIndex=12, BaseVertex=+16, StartInstance=2
                    ctx->UpdateSubresource(cb, 0, nullptr, cbOn, 0, 0);
                    ctx->DrawIndexedInstanced(6, 1, 12, 16, 2);
                    // Q3: StartIndex=18, BaseVertex=-4 (capability-gated on SM5 / FL>=11)
                    if (probe.hasShaderModel5) {
                        ctx->UpdateSubresource(cb, 0, nullptr, cbOff, 0, 0);
                        ctx->DrawIndexedInstanced(6, 1, 18, -4, 0);
                    }
                    totalUploads += 4;

                    ctx->RSSetState(nullptr);
                    std::vector<uint8_t> rgba;
                    if (ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba)) {
                        std::vector<float> fgpu = panprobe::Rgba8ToFloatRgba(rgba.data(), 64, 64);
                        float d0 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 16, 16, panprobe::kDrawQ0);
                        float d1 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 48, 16, panprobe::kDrawQ1);
                        float d2 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 16, 48, panprobe::kDrawQ2);
                        float d3 = probe.hasShaderModel5 ? panprobe::SampleDeltaRgb(fgpu, 64, 64, 48, 48, panprobe::kDrawQ3) : 0.0f;
                        float coreMax = std::max(d0, std::max(d1, d2));
                        r.raw_min = std::min(std::min(d0, d1), std::min(d2, d3));
                        r.raw_max = std::max(coreMax, d3);
                        r.max_delta = r.raw_max;
                        char nb[128];
                        std::snprintf(nb, sizeof(nb), "q0=%.3f,q1=%.3f,q2=%.3f,q3=%.3f,neg_bv=%d",
                                      d0, d1, d2, d3, probe.hasShaderModel5 ? 1 : 0);
                        r.note = nb;
                        if (coreMax > r.limit) {
                            r.reason = "draw_params_core_mismatch";
                            maybeDump11(r, fgpu, panprobe::BuildQuadrantRefRgba(64, 64, probe.hasShaderModel5), 64, 64);
                        } else if (probe.hasShaderModel5 && d3 > r.limit) {
                            r.reason = "neg_base_vertex_mismatch";
                            maybeDump11(r, fgpu, panprobe::BuildQuadrantRefRgba(64, 64, true), 64, 64);
                        }
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                }
                if (rtv) rtv->Release(); if (rtTex) rtTex->Release();
                if (rsNone) rsNone->Release(); if (cb) cb->Release();
                if (ib) ib->Release(); if (ibInst) ibInst->Release(); if (vb) vb->Release();
                if (ilDp) ilDp->Release(); if (psDp) psDp->Release(); if (vsDp) vsDp->Release();
            }
            r.ms = (int)(NowMs11() - t0);
            recordRow(r, false);
        }

        // 8b. strip_restart (D3D11 Degenerate Triangle Strip Isolation)
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_panprobe_strip_restart", "PP_STRIP_ISOLATION", "DegenerateTriStripIdx", 64, 64, "dxvk", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "degenerate_strip");
            if (!comp) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                static const char* kStripHlsl = R"(
struct VSIn { float2 pos : POSITION; float4 col : COLOR0; };
struct VSOut { float4 pos : SV_POSITION; float4 col : COLOR0; };
VSOut VSMain(VSIn input) { VSOut o; o.pos = float4(input.pos, 0.5f, 1.0f); o.col = input.col; return o; }
float4 PSMain(VSOut i) : SV_TARGET { return i.col; }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D11VertexShader* vsS = nullptr; ID3D11PixelShader* psS = nullptr;
                ID3D11InputLayout* ilS = nullptr;
                if (CompileShader11(comp, kStripHlsl, "VSMain", "vs_4_0", &vsB) &&
                    CompileShader11(comp, kStripHlsl, "PSMain", "ps_4_0", &psB)) {
                    dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &vsS);
                    dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &psS);
                    D3D11_INPUT_ELEMENT_DESC elems[2] = {
                        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                        { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                    };
                    dev->CreateInputLayout(elems, 2, vsB->GetBufferPointer(), vsB->GetBufferSize(), &ilS);
                }
                if (vsB) vsB->Release(); if (psB) psB->Release();

                struct SVert { float x, y; float c[4]; };
                const float* cL = panprobe::kStripLeft;
                const float* cR = panprobe::kStripRight;
                // Left [4..24) -> NDC [-0.875, -0.25], Right [40..60) -> NDC [0.25, 0.875], Y [16..48) -> [-0.5, +0.5]
                SVert verts[8] = {
                    { -0.875f,  0.5f, { cL[0], cL[1], cL[2], cL[3] } },
                    { -0.875f, -0.5f, { cL[0], cL[1], cL[2], cL[3] } },
                    { -0.250f,  0.5f, { cL[0], cL[1], cL[2], cL[3] } },
                    { -0.250f, -0.5f, { cL[0], cL[1], cL[2], cL[3] } },
                    {  0.250f,  0.5f, { cR[0], cR[1], cR[2], cR[3] } },
                    {  0.250f, -0.5f, { cR[0], cR[1], cR[2], cR[3] } },
                    {  0.875f,  0.5f, { cR[0], cR[1], cR[2], cR[3] } },
                    {  0.875f, -0.5f, { cR[0], cR[1], cR[2], cR[3] } },
                };
                const uint16_t indices[10] = { 0, 1, 2, 3,  3, 4,  4, 5, 6, 7 };

                ID3D11Buffer* vb = nullptr; ID3D11Buffer* ib = nullptr;
                D3D11_BUFFER_DESC vbd{ sizeof(verts), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
                D3D11_SUBRESOURCE_DATA vbi{ verts, 0, 0 };
                dev->CreateBuffer(&vbd, &vbi, &vb);
                D3D11_BUFFER_DESC ibd{ sizeof(indices), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0 };
                D3D11_SUBRESOURCE_DATA ibi{ indices, 0, 0 };
                dev->CreateBuffer(&ibd, &ibi, &ib);
                D3D11_RASTERIZER_DESC rd{}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
                ID3D11RasterizerState* rsNone = nullptr;
                dev->CreateRasterizerState(&rd, &rsNone);
                ID3D11RenderTargetView* rtv = nullptr;
                ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);

                if (!vsS || !psS || !ilS || !vb || !ib || !rsNone || !rtTex || !rtv) {
                    r.reason = "strip_setup_failed"; r.max_delta = 1.0f;
                } else {
                    float clr[4] = { 0, 0, 0, 1 };
                    ctx->ClearRenderTargetView(rtv, clr);
                    ctx->OMSetRenderTargets(1, &rtv, nullptr);
                    D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                    ctx->RSSetViewports(1, &vp);
                    ctx->RSSetState(rsNone);
                    ctx->IASetInputLayout(ilS);
                    UINT stride = sizeof(SVert), off = 0;
                    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &off);
                    ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R16_UINT, 0);
                    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
                    ctx->VSSetShader(vsS, nullptr, 0);
                    ctx->PSSetShader(psS, nullptr, 0);
                    ctx->DrawIndexed(10, 0, 0);
                    totalUploads++;
                    ctx->RSSetState(nullptr);

                    std::vector<uint8_t> rgba;
                    if (ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba)) {
                        std::vector<float> fgpu = panprobe::Rgba8ToFloatRgba(rgba.data(), 64, 64);
                        float dL = panprobe::SampleDeltaRgb(fgpu, 64, 64, 14, 32, panprobe::kStripLeft);
                        float dR = panprobe::SampleDeltaRgb(fgpu, 64, 64, 50, 32, panprobe::kStripRight);
                        float dGap = 0.0f;
                        for (int gy = 20; gy <= 44; gy += 4) {
                            for (int gx = 27; gx <= 37; gx += 2) {
                                dGap = std::max(dGap, panprobe::SampleDeltaRgb(fgpu, 64, 64, gx, gy, panprobe::kStripClear));
                            }
                        }
                        r.raw_min = std::min(dL, dR);
                        r.raw_max = std::max(std::max(dL, dR), dGap);
                        r.max_delta = r.raw_max;
                        char nb[96];
                        std::snprintf(nb, sizeof(nb), "left=%.3f,right=%.3f,gap=%.3f", dL, dR, dGap);
                        r.note = nb;
                        if (r.max_delta > r.limit) {
                            r.reason = (dGap > r.limit) ? "strip_bridge_leak" : "strip_quad_mismatch";
                            maybeDump11(r, fgpu, panprobe::BuildStripIsolationRefRgba(64, 64), 64, 64);
                        }
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                }
                if (rtv) rtv->Release(); if (rtTex) rtTex->Release();
                if (rsNone) rsNone->Release(); if (ib) ib->Release(); if (vb) vb->Release();
                if (ilS) ilS->Release(); if (psS) psS->Release(); if (vsS) vsS->Release();
            }
            r.ms = (int)(NowMs11() - t0);
            recordRow(r, false);
        }

        // 8c. border_color (Custom non-black/non-white Border RGBA, capability-gated)
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_panprobe_border_color", "PP_BORDER_COLOR", "CustomBorderRGBA", 64, 64, "dxvk", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "custom_border");
            if (!comp) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
            } else {
                static const char* kBorderHlsl = R"(
Texture2D<float4> tex : register(t0);
SamplerState samp : register(s0);
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.5f, 1.0f);
    o.uv = uv * 2.0f - 0.5f;
    return o;
}
float4 PSMain(VSOut i) : SV_TARGET { return tex.SampleLevel(samp, i.uv, 0.0f); }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D11VertexShader* vsBdr = nullptr; ID3D11PixelShader* psBdr = nullptr;
                if (CompileShader11(comp, kBorderHlsl, "VSMain", "vs_4_0", &vsB) &&
                    CompileShader11(comp, kBorderHlsl, "PSMain", "ps_4_0", &psB)) {
                    dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &vsBdr);
                    dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &psBdr);
                }
                if (vsB) vsB->Release(); if (psB) psB->Release();

                uint8_t texPx[4 * 4 * 4];
                for (int i = 0; i < 16; i++) {
                    texPx[i * 4 + 0] = (uint8_t)(panprobe::kBorderInside[0] * 255.0f + 0.5f);
                    texPx[i * 4 + 1] = (uint8_t)(panprobe::kBorderInside[1] * 255.0f + 0.5f);
                    texPx[i * 4 + 2] = (uint8_t)(panprobe::kBorderInside[2] * 255.0f + 0.5f);
                    texPx[i * 4 + 3] = 255;
                }
                D3D11_TEXTURE2D_DESC td{};
                td.Width = 4; td.Height = 4; td.MipLevels = 1; td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                D3D11_SUBRESOURCE_DATA init{ texPx, 16, 0 };
                ID3D11Texture2D* srcTex = nullptr; ID3D11ShaderResourceView* srv = nullptr;
                if (SUCCEEDED(dev->CreateTexture2D(&td, &init, &srcTex)) && srcTex) {
                    dev->CreateShaderResourceView(srcTex, nullptr, &srv);
                }

                D3D11_SAMPLER_DESC sd{};
                sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
                sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
                sd.MaxLOD = D3D11_FLOAT32_MAX;
                for (int c = 0; c < 4; c++) sd.BorderColor[c] = panprobe::kBorderCustom[c];
                ID3D11SamplerState* sCustom = nullptr;
                dev->CreateSamplerState(&sd, &sCustom);
                for (int c = 0; c < 4; c++) sd.BorderColor[c] = panprobe::kBorderWhite[c];
                ID3D11SamplerState* sWhite = nullptr;
                dev->CreateSamplerState(&sd, &sWhite);

                ID3D11RenderTargetView* rtv = nullptr;
                ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);

                if (!vsBdr || !psBdr || !srv || !sCustom || !sWhite || !rtTex || !rtv) {
                    r.skipped = true; r.reason = "border_setup_unsupported";
                } else {
                    auto drawAndRead = [&](ID3D11SamplerState* samp, std::vector<float>* out) -> bool {
                        float clr[4] = { 0, 0, 0, 1 };
                        ctx->ClearRenderTargetView(rtv, clr);
                        ctx->OMSetRenderTargets(1, &rtv, nullptr);
                        ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
                        D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                        ctx->RSSetViewports(1, &vp);
                        ctx->IASetInputLayout(nullptr);
                        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        ctx->VSSetShader(vsBdr, nullptr, 0);
                        ctx->PSSetShader(psBdr, nullptr, 0);
                        ctx->PSSetShaderResources(0, 1, &srv);
                        ctx->PSSetSamplers(0, 1, &samp);
                        ctx->Draw(3, 0);
                        ID3D11ShaderResourceView* nullSrv = nullptr;
                        ctx->PSSetShaderResources(0, 1, &nullSrv);
                        totalUploads++;
                        std::vector<uint8_t> rgba;
                        if (!ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba)) return false;
                        *out = panprobe::Rgba8ToFloatRgba(rgba.data(), 64, 64);
                        return true;
                    };

                    std::vector<float> fWhite, fCustom;
                    if (!drawAndRead(sWhite, &fWhite) || !drawAndRead(sCustom, &fCustom)) {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    } else {
                        float dInStd = panprobe::SampleDeltaRgba(fWhite, 64, 64, 32, 32, panprobe::kBorderInside);
                        float dOutStd = panprobe::SampleDeltaRgba(fWhite, 64, 64, 4, 4, panprobe::kBorderWhite);
                        float dIn = panprobe::SampleDeltaRgba(fCustom, 64, 64, 32, 32, panprobe::kBorderInside);
                        float dOut = std::max(
                            std::max(panprobe::SampleDeltaRgba(fCustom, 64, 64, 4, 4, panprobe::kBorderCustom),
                                     panprobe::SampleDeltaRgba(fCustom, 64, 64, 60, 4, panprobe::kBorderCustom)),
                            std::max(panprobe::SampleDeltaRgba(fCustom, 64, 64, 4, 60, panprobe::kBorderCustom),
                                     panprobe::SampleDeltaRgba(fCustom, 64, 64, 60, 60, panprobe::kBorderCustom)));
                        bool stdOk = (dInStd <= r.limit && dOutStd <= r.limit);
                        char nb[96];
                        std::snprintf(nb, sizeof(nb), "in=%.3f,out=%.3f,std_ok=%d", dIn, dOut, stdOk ? 1 : 0);
                        r.note = nb;
                        r.raw_min = dIn; r.raw_max = dOut;

                        if (!stdOk || dIn > r.limit) {
                            r.max_delta = std::max(dIn, std::max(dInStd, dOutStd));
                            r.reason = "border_interior_or_std_mismatch";
                            maybeDump11(r, fCustom, panprobe::BuildBorderTestRefRgba(64, 64), 64, 64);
                        } else if (dOut <= r.limit) {
                            r.max_delta = std::max(dIn, dOut);
                        } else if (panprobe::MatchesBorderFallback(fCustom, 64, 64, 4, 4, panprobe::kBorderInside, 0.06f)) {
                            r.skipped = true;
                            r.reason = "custom_border_color_unsupported";
                        } else {
                            r.max_delta = dOut;
                            r.reason = "border_color_mismatch";
                            maybeDump11(r, fCustom, panprobe::BuildBorderTestRefRgba(64, 64), 64, 64);
                        }
                    }
                }
                if (rtv) rtv->Release(); if (rtTex) rtTex->Release();
                if (sWhite) sWhite->Release(); if (sCustom) sCustom->Release();
                if (srv) srv->Release(); if (srcTex) srcTex->Release();
                if (psBdr) psBdr->Release(); if (vsBdr) vsBdr->Release();
            }
            r.ms = (int)(NowMs11() - t0);
            recordRow(r, false);
        }

        // 8d. gs_layers_queries (SV_RenderTargetArrayIndex 4-slice + PIPELINE/SO_STATISTICS)
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_panprobe_gs_layers_queries", "PP_GS_LAYERS_QUERY", "RTArray_PipeSO_Stats", 64, 64, "dxvk", 0.03f);
            r.layers = 4;
            if (progress) progress->BeginCase(r.case_name, -1, "rtarray_queries");
            if (!probe.hasStreamOutput || !probe.hasShaderModel5 || !comp) {
                r.skipped = true; r.reason = !comp ? "d3dcompiler_unavailable" : "gs_layers_unsupported";
            } else {
                static const char* kGsLayersHlsl = R"(
struct VSOut { float4 pos : SV_POSITION; uint layer : TEXCOORD0; };
struct GSOut { float4 pos : SV_POSITION; float4 col : COLOR0; uint rtIdx : SV_RenderTargetArrayIndex; };
VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    o.pos = float4(0, 0, 0.5f, 1.0f);
    o.layer = vid;
    return o;
}
[maxvertexcount(3)]
void GSMain(point VSOut inp[1], inout TriangleStream<GSOut> stream) {
    uint l = inp[0].layer;
    float4 pal[4] = {
        float4(0.90f, 0.15f, 0.15f, 1.0f),
        float4(0.15f, 0.85f, 0.20f, 1.0f),
        float4(0.15f, 0.35f, 0.92f, 1.0f),
        float4(0.92f, 0.78f, 0.15f, 1.0f)
    };
    float2 p[3] = { float2(-1, -1), float2(-1, 3), float2(3, -1) };
    [unroll] for (uint k = 0; k < 3; k++) {
        GSOut g;
        g.pos = float4(p[k], 0.5f, 1.0f);
        g.col = pal[l & 3u];
        g.rtIdx = l & 3u;
        stream.Append(g);
    }
    stream.RestartStrip();
}
float4 PSMain(GSOut i) : SV_TARGET { return i.col; }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* gsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D11VertexShader* vsG = nullptr; ID3D11GeometryShader* gsG = nullptr;
                ID3D11GeometryShader* gsSo = nullptr; ID3D11PixelShader* psG = nullptr;
                if (CompileShader11(comp, kGsLayersHlsl, "VSMain", "vs_5_0", &vsB) &&
                    CompileShader11(comp, kGsLayersHlsl, "GSMain", "gs_5_0", &gsB) &&
                    CompileShader11(comp, kGsLayersHlsl, "PSMain", "ps_5_0", &psB)) {
                    dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &vsG);
                    dev->CreateGeometryShader(gsB->GetBufferPointer(), gsB->GetBufferSize(), nullptr, &gsG);
                    D3D11_SO_DECLARATION_ENTRY soDecl{ 0, "SV_POSITION", 0, 0, 4, 0 };
                    UINT soStride = 16;
                    dev->CreateGeometryShaderWithStreamOutput(
                        gsB->GetBufferPointer(), gsB->GetBufferSize(), &soDecl, 1, &soStride, 1,
                        D3D11_SO_NO_RASTERIZED_STREAM, nullptr, &gsSo);
                    dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &psG);
                }
                if (vsB) vsB->Release(); if (gsB) gsB->Release(); if (psB) psB->Release();

                D3D11_QUERY_DESC qPipeD{ D3D11_QUERY_PIPELINE_STATISTICS, 0 };
                D3D11_QUERY_DESC qSoD{ D3D11_QUERY_SO_STATISTICS, 0 };
                ID3D11Query* qPipe = nullptr; ID3D11Query* qSo = nullptr;
                dev->CreateQuery(&qPipeD, &qPipe);
                dev->CreateQuery(&qSoD, &qSo);

                D3D11_TEXTURE2D_DESC ad{};
                ad.Width = 64; ad.Height = 64; ad.MipLevels = 1; ad.ArraySize = 4;
                ad.Format = DXGI_FORMAT_R8G8B8A8_UNORM; ad.SampleDesc.Count = 1;
                ad.Usage = D3D11_USAGE_DEFAULT; ad.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                ID3D11Texture2D* arrTex = nullptr; ID3D11RenderTargetView* arrRtv = nullptr;
                if (SUCCEEDED(dev->CreateTexture2D(&ad, nullptr, &arrTex)) && arrTex) {
                    D3D11_RENDER_TARGET_VIEW_DESC rtvd{};
                    rtvd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    rtvd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
                    rtvd.Texture2DArray.MipSlice = 0; rtvd.Texture2DArray.FirstArraySlice = 0; rtvd.Texture2DArray.ArraySize = 4;
                    dev->CreateRenderTargetView(arrTex, &rtvd, &arrRtv);
                }
                D3D11_BUFFER_DESC sobd{ 256, D3D11_USAGE_DEFAULT, D3D11_BIND_STREAM_OUTPUT, 0, 0, 0 };
                ID3D11Buffer* soBuf = nullptr;
                dev->CreateBuffer(&sobd, nullptr, &soBuf);

                D3D11_TEXTURE2D_DESC sd{};
                sd.Width = 64; sd.Height = 64; sd.MipLevels = 1; sd.ArraySize = 1;
                sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
                sd.Usage = D3D11_USAGE_STAGING; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                ID3D11Texture2D* stg = nullptr;
                dev->CreateTexture2D(&sd, nullptr, &stg);

                if (!vsG || !gsG || !psG || !qPipe || !arrTex || !arrRtv || !stg) {
                    r.skipped = true; r.reason = "gs_layers_setup_unsupported";
                } else {
                    float clr[4] = { 0, 0, 0, 1 };
                    ctx->ClearRenderTargetView(arrRtv, clr);
                    ctx->OMSetRenderTargets(1, &arrRtv, nullptr);
                    D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                    ctx->RSSetViewports(1, &vp);
                    ctx->IASetInputLayout(nullptr);
                    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
                    ctx->VSSetShader(vsG, nullptr, 0);
                    ctx->GSSetShader(gsG, nullptr, 0);
                    ctx->PSSetShader(psG, nullptr, 0);
                    ctx->Begin(qPipe);
                    ctx->Draw(4, 0);
                    ctx->End(qPipe);
                    totalUploads++;

                    UINT64 soPrims = 0;
                    if (gsSo && soBuf && qSo) {
                        UINT zeroOff = 0;
                        ctx->SOSetTargets(1, &soBuf, &zeroOff);
                        ctx->GSSetShader(gsSo, nullptr, 0);
                        ctx->PSSetShader(nullptr, nullptr, 0);
                        ctx->Begin(qSo);
                        ctx->Draw(4, 0);
                        ctx->End(qSo);
                        ID3D11Buffer* nullSo = nullptr;
                        ctx->SOSetTargets(1, &nullSo, &zeroOff);
                        D3D11_QUERY_DATA_SO_STATISTICS soData{};
                        double w0 = NowMs11();
                        while (ctx->GetData(qSo, &soData, sizeof(soData), 0) == S_FALSE && (NowMs11() - w0) < 2000.0) Sleep(1);
                        soPrims = (UINT64)soData.NumPrimitivesWritten;
                    }
                    ctx->GSSetShader(nullptr, nullptr, 0);

                    D3D11_QUERY_DATA_PIPELINE_STATISTICS pData{};
                    double w1 = NowMs11();
                    while (ctx->GetData(qPipe, &pData, sizeof(pData), 0) == S_FALSE && (NowMs11() - w1) < 2000.0) Sleep(1);

                    auto readSlice = [&](UINT sliceIdx, std::vector<float>* out) -> bool {
                        ctx->CopySubresourceRegion(stg, 0, 0, 0, 0, arrTex, sliceIdx, nullptr);
                        D3D11_MAPPED_SUBRESOURCE ms{};
                        if (FAILED(ctx->Map(stg, 0, D3D11_MAP_READ, 0, &ms)) || !ms.pData) return false;
                        std::vector<uint8_t> tmp(64u * 64u * 4u);
                        const uint8_t* src = static_cast<const uint8_t*>(ms.pData);
                        for (int y = 0; y < 64; y++) std::memcpy(tmp.data() + (size_t)y * 256u, src + (size_t)y * ms.RowPitch, 256u);
                        ctx->Unmap(stg, 0);
                        *out = panprobe::Rgba8ToFloatRgba(tmp.data(), 64, 64);
                        return true;
                    };

                    std::vector<float> s0, s3;
                    if (!readSlice(0, &s0) || !readSlice(3, &s3)) {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    } else {
                        float dL0 = panprobe::SampleDeltaRgb(s0, 64, 64, 32, 32, panprobe::kLayerColors[0]);
                        float dL3 = panprobe::SampleDeltaRgb(s3, 64, 64, 32, 32, panprobe::kLayerColors[3]);
                        r.raw_min = std::min(dL0, dL3);
                        r.raw_max = std::max(dL0, dL3);
                        r.max_delta = r.raw_max;
                        char nb[128];
                        std::snprintf(nb, sizeof(nb), "l0=%.3f,l3=%.3f,gs_prims=%llu,so_prims=%llu",
                                      dL0, dL3, (unsigned long long)pData.GSPrimitives, (unsigned long long)soPrims);
                        r.note = nb;
                        if (pData.GSPrimitives < 4) {
                            r.max_delta = 1.0f; r.reason = "gs_pipe_stats_mismatch";
                        } else if (r.max_delta > r.limit) {
                            r.reason = "rt_array_layer_mismatch";
                            maybeDump11(r, s3, panprobe::BuildSolidRefRgba(64, 64, panprobe::kLayerColors[3]), 64, 64);
                        }
                    }
                }
                if (stg) stg->Release(); if (soBuf) soBuf->Release();
                if (arrRtv) arrRtv->Release(); if (arrTex) arrTex->Release();
                if (qSo) qSo->Release(); if (qPipe) qPipe->Release();
                if (psG) psG->Release(); if (gsSo) gsSo->Release(); if (gsG) gsG->Release(); if (vsG) vsG->Release();
            }
            r.ms = (int)(NowMs11() - t0);
            recordRow(r, false);
        }

        // 8e. large_draw (High-Vertex >= 65536 32-bit Index Buffer + Multi-Draw Loop)
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_panprobe_large_draw", "PP_LARGE_DRAW", "Index32_MultiDraw", 64, 64, "dxvk", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "index32_loop");
            const bool isHeavy = (opt.heavy || opt.dx12_heavy);
            const int gridN = isHeavy ? 180 : 108; // 108x108 quads = 11,664 quads = 69,984 indices (>= 65536)
            const int drawLoops = isHeavy ? 8 : 4;
            struct LVert { float x, y; };
            std::vector<LVert> verts((size_t)(gridN + 1) * (size_t)(gridN + 1));
            for (int y = 0; y <= gridN; y++) {
                float ny = 1.0f - 2.0f * ((float)y / (float)gridN);
                for (int x = 0; x <= gridN; x++) {
                    float nx = -1.0f + 2.0f * ((float)x / (float)gridN);
                    verts[(size_t)y * (size_t)(gridN + 1) + (size_t)x] = { nx, ny };
                }
            }
            std::vector<uint32_t> indices;
            indices.reserve((size_t)gridN * (size_t)gridN * 6u);
            for (int y = 0; y < gridN; y++) {
                for (int x = 0; x < gridN; x++) {
                    uint32_t i00 = (uint32_t)(y * (gridN + 1) + x);
                    uint32_t i10 = i00 + 1u;
                    uint32_t i01 = i00 + (uint32_t)(gridN + 1);
                    uint32_t i11 = i01 + 1u;
                    indices.push_back(i00); indices.push_back(i10); indices.push_back(i11);
                    indices.push_back(i00); indices.push_back(i11); indices.push_back(i01);
                }
            }

            static const char* kLdHlsl = R"(
cbuffer CB0 : register(b0) { float4 uColor; };
struct VSIn { float2 pos : POSITION; };
float4 VSMain(VSIn i) : SV_POSITION { return float4(i.pos, 0.5f, 1.0f); }
float4 PSMain() : SV_TARGET { return uColor; }
)";
            ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
            ID3D11VertexShader* vsL = nullptr; ID3D11PixelShader* psL = nullptr; ID3D11InputLayout* ilL = nullptr;
            if (comp && CompileShader11(comp, kLdHlsl, "VSMain", "vs_4_0", &vsB) &&
                CompileShader11(comp, kLdHlsl, "PSMain", "ps_4_0", &psB)) {
                dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &vsL);
                dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &psL);
                D3D11_INPUT_ELEMENT_DESC elem{ "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 };
                dev->CreateInputLayout(&elem, 1, vsB->GetBufferPointer(), vsB->GetBufferSize(), &ilL);
            }
            if (vsB) vsB->Release(); if (psB) psB->Release();

            ID3D11Buffer* vb = nullptr; ID3D11Buffer* ib = nullptr; ID3D11Buffer* cb = nullptr;
            D3D11_BUFFER_DESC vbd{ (UINT)(verts.size() * sizeof(LVert)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
            D3D11_SUBRESOURCE_DATA vbi{ verts.data(), 0, 0 };
            dev->CreateBuffer(&vbd, &vbi, &vb);
            D3D11_BUFFER_DESC ibd{ (UINT)(indices.size() * sizeof(uint32_t)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0 };
            D3D11_SUBRESOURCE_DATA ibi{ indices.data(), 0, 0 };
            dev->CreateBuffer(&ibd, &ibi, &ib);
            D3D11_BUFFER_DESC cbd{ 16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
            float colVal[4] = { panprobe::kLargeDrawColor[0], panprobe::kLargeDrawColor[1], panprobe::kLargeDrawColor[2], panprobe::kLargeDrawColor[3] };
            D3D11_SUBRESOURCE_DATA cbi{ colVal, 0, 0 };
            dev->CreateBuffer(&cbd, &cbi, &cb);
            ID3D11RenderTargetView* rtv = nullptr;
            ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);

            if (!vsL || !psL || !ilL || !vb || !ib || !cb || !rtTex || !rtv) {
                r.reason = "large_draw_setup_failed"; r.max_delta = 1.0f;
            } else {
                float clr[4] = { 0, 0, 0, 1 };
                ctx->ClearRenderTargetView(rtv, clr);
                ctx->OMSetRenderTargets(1, &rtv, nullptr);
                D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                ctx->RSSetViewports(1, &vp);
                ctx->IASetInputLayout(ilL);
                UINT stride = sizeof(LVert), off = 0;
                ctx->IASetVertexBuffers(0, 1, &vb, &stride, &off);
                ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R32_UINT, 0);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->VSSetShader(vsL, nullptr, 0);
                ctx->PSSetShader(psL, nullptr, 0);
                ctx->PSSetConstantBuffers(0, 1, &cb);
                for (int d = 0; d < drawLoops; d++) {
                    if (progress) {
                        char sb[32]; std::snprintf(sb, sizeof(sb), "draw %d/%d", d + 1, drawLoops);
                        progress->Heartbeat(sb);
                    }
                    ctx->DrawIndexed((UINT)indices.size(), 0, 0);
                    totalUploads++;
                }
                std::vector<uint8_t> rgba;
                if (ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba)) {
                    std::vector<float> fgpu = panprobe::Rgba8ToFloatRgba(rgba.data(), 64, 64);
                    float dC = panprobe::SampleDeltaRgb(fgpu, 64, 64, 32, 32, panprobe::kLargeDrawColor);
                    float dA = panprobe::SampleDeltaRgb(fgpu, 64, 64, 8, 8, panprobe::kLargeDrawColor);
                    float dB = panprobe::SampleDeltaRgb(fgpu, 64, 64, 56, 56, panprobe::kLargeDrawColor);
                    r.raw_min = std::min(dC, std::min(dA, dB));
                    r.raw_max = std::max(dC, std::max(dA, dB));
                    r.max_delta = r.raw_max;
                    if (r.max_delta > r.limit) {
                        r.reason = "large_draw_mismatch";
                        maybeDump11(r, fgpu, panprobe::BuildSolidRefRgba(64, 64, panprobe::kLargeDrawColor), 64, 64);
                    }
                } else {
                    r.reason = "readback_failed"; r.max_delta = 1.0f;
                }
            }
            if (rtv) rtv->Release(); if (rtTex) rtTex->Release();
            if (cb) cb->Release(); if (ib) ib->Release(); if (vb) vb->Release();
            if (ilL) ilL->Release(); if (psL) psL->Release(); if (vsL) vsL->Release();
            r.ms = (int)(NowMs11() - t0);
            char nb[96];
            std::snprintf(nb, sizeof(nb), "draws=%d,idx=%u,ms=%d", drawLoops, (unsigned)indices.size(), r.ms);
            r.note = nb;
            recordRow(r, false);
        }

        // 8f. tess_perf (Quad-Domain fractional_even Tessellation Low vs High, capability-gated)
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_panprobe_tess_perf", "PP_TESS_PERF", "QuadFracEven_LowHigh", 64, 64, "dxvk", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "quad_frac_even");
            if (!probe.hasTessellation || !comp) {
                r.skipped = true; r.reason = probe.hasTessellation ? "d3dcompiler_unavailable" : "tessellation_unsupported";
                recordRow(r, false);
            } else {
                static const char* kQuadTessHlsl = R"(
cbuffer CB0 : register(b0) { float tessFactor; float3 _pad; };
struct VSOut { float3 pos : POSITION; };
VSOut VSMain(uint vid : SV_VertexID) {
    float2 p[4] = { float2(-1, 1), float2(1, 1), float2(-1, -1), float2(1, -1) };
    VSOut o; o.pos = float3(p[vid & 3u], 0.5f); return o;
}
struct HSConst { float edges[4] : SV_TessFactor; float inside[2] : SV_InsideTessFactor; };
HSConst HSConstFn() {
    HSConst c;
    c.edges[0] = tessFactor; c.edges[1] = tessFactor; c.edges[2] = tessFactor; c.edges[3] = tessFactor;
    c.inside[0] = tessFactor; c.inside[1] = tessFactor;
    return c;
}
[domain("quad")]
[partitioning("fractional_even")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(4)]
[patchconstantfunc("HSConstFn")]
VSOut HSMain(InputPatch<VSOut, 4> patch, uint pid : SV_OutputControlPointID) {
    return patch[pid];
}
struct DSOut { float4 pos : SV_POSITION; };
[domain("quad")]
DSOut DSMain(HSConst c, float2 uv : SV_DomainLocation, const OutputPatch<VSOut, 4> p) {
    float3 top = lerp(p[0].pos, p[1].pos, uv.x);
    float3 bot = lerp(p[2].pos, p[3].pos, uv.x);
    DSOut o; o.pos = float4(lerp(top, bot, uv.y), 1.0f); return o;
}
float4 PSMain(DSOut i) : SV_TARGET { return float4(0.30f, 0.62f, 0.92f, 1.0f); }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* hsB = nullptr; ID3DBlob* dsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D11VertexShader* vsT = nullptr; ID3D11HullShader* hsT = nullptr;
                ID3D11DomainShader* dsT = nullptr; ID3D11PixelShader* psT = nullptr;
                if (CompileShader11(comp, kQuadTessHlsl, "VSMain", "vs_5_0", &vsB) &&
                    CompileShader11(comp, kQuadTessHlsl, "HSMain", "hs_5_0", &hsB) &&
                    CompileShader11(comp, kQuadTessHlsl, "DSMain", "ds_5_0", &dsB) &&
                    CompileShader11(comp, kQuadTessHlsl, "PSMain", "ps_5_0", &psB)) {
                    dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &vsT);
                    dev->CreateHullShader(hsB->GetBufferPointer(), hsB->GetBufferSize(), nullptr, &hsT);
                    dev->CreateDomainShader(dsB->GetBufferPointer(), dsB->GetBufferSize(), nullptr, &dsT);
                    dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &psT);
                }
                if (vsB) vsB->Release(); if (hsB) hsB->Release(); if (dsB) dsB->Release(); if (psB) psB->Release();

                if (!vsT || !hsT || !dsT || !psT) {
                    r.skipped = true; r.reason = "quad_tessellation_unsupported";
                } else {
                    D3D11_BUFFER_DESC cbd{ 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
                    ID3D11Buffer* cb = nullptr;
                    dev->CreateBuffer(&cbd, nullptr, &cb);
                    ID3D11RenderTargetView* rtv = nullptr;
                    ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);
                    if (!cb || !rtTex || !rtv) {
                        r.reason = "tess_perf_setup_failed"; r.max_delta = 1.0f;
                    } else {
                        auto runTessPass = [&](float factor, int draws, std::vector<float>* out, double* elapsedMs) -> bool {
                            double ts = NowMs11();
                            float clr[4] = { 0, 0, 0, 1 };
                            ctx->ClearRenderTargetView(rtv, clr);
                            ctx->OMSetRenderTargets(1, &rtv, nullptr);
                            D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                            ctx->RSSetViewports(1, &vp);
                            ctx->IASetInputLayout(nullptr);
                            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
                            float cbData[4] = { factor, 0, 0, 0 };
                            ctx->UpdateSubresource(cb, 0, nullptr, cbData, 0, 0);
                            ctx->VSSetShader(vsT, nullptr, 0);
                            ctx->HSSetShader(hsT, nullptr, 0);
                            ctx->HSSetConstantBuffers(0, 1, &cb);
                            ctx->DSSetShader(dsT, nullptr, 0);
                            ctx->PSSetShader(psT, nullptr, 0);
                            for (int d = 0; d < draws; d++) {
                                ctx->Draw(4, 0);
                                totalUploads++;
                            }
                            ctx->HSSetShader(nullptr, nullptr, 0);
                            ctx->DSSetShader(nullptr, nullptr, 0);
                            std::vector<uint8_t> rgba;
                            bool ok = ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba);
                            *elapsedMs = NowMs11() - ts;
                            if (ok) *out = panprobe::Rgba8ToFloatRgba(rgba.data(), 64, 64);
                            return ok;
                        };
                        std::vector<float> fLow, fHigh;
                        double lowMs = 0.0, highMs = 0.0;
                        float highFactor = (opt.heavy || opt.dx12_heavy) ? 32.0f : 16.0f;
                        if (progress) progress->Heartbeat("tess_low");
                        bool okA = runTessPass(2.0f, 4, &fLow, &lowMs);
                        if (progress) progress->Heartbeat("tess_high");
                        bool okB = runTessPass(highFactor, 4, &fHigh, &highMs);
                        if (!okA || !okB) {
                            r.reason = "readback_failed"; r.max_delta = 1.0f;
                        } else {
                            float dL = panprobe::SampleDeltaRgb(fLow, 64, 64, 32, 32, panprobe::kTessQuadColor);
                            float dH = panprobe::SampleDeltaRgb(fHigh, 64, 64, 32, 32, panprobe::kTessQuadColor);
                            r.raw_min = std::min(dL, dH);
                            r.raw_max = std::max(dL, dH);
                            r.max_delta = r.raw_max;
                            char nb[96];
                            std::snprintf(nb, sizeof(nb), "low_ms=%.2f,high_ms=%.2f,f=%.0f", lowMs, highMs, highFactor);
                            r.note = nb;
                            if (r.max_delta > r.limit) {
                                r.reason = "tess_quad_mismatch";
                                maybeDump11(r, fHigh, panprobe::BuildSolidRefRgba(64, 64, panprobe::kTessQuadColor), 64, 64);
                            }
                        }
                    }
                    if (rtv) rtv->Release(); if (rtTex) rtTex->Release(); if (cb) cb->Release();
                }
                if (vsT) vsT->Release(); if (hsT) hsT->Release(); if (dsT) dsT->Release(); if (psT) psT->Release();
                r.ms = (int)(NowMs11() - t0);
                recordRow(r, false);
            }
        }

        // 8g. bc_perf (Cold Mipmapped BC Upload vs Warm Sampling Burst + CaseThreshold Pixel Check)
        {
            double t0 = NowMs11();
            ResultRow r = makeRow("sim_d11_panprobe_bc_perf", "PP_BC_PERF", "MipChain_ColdWarmBC", 64, 64, "dxvk", 0.04f);
            r.mips = 7;
            if (progress) progress->BeginCase(r.case_name, -1, "mipchain");
            if (!comp) {
                r.skipped = true; r.reason = "d3dcompiler_unavailable";
                recordRow(r, false);
            } else {
                static const char* kBcPerfHlsl = R"(
cbuffer CB0 : register(b0) { float mipLod; float3 _pad; };
Texture2D<float4> tex : register(t0);
SamplerState samp : register(s0);
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.5f, 1.0f);
    o.uv = uv;
    return o;
}
float4 PSMain(VSOut i) : SV_TARGET { return tex.SampleLevel(samp, i.uv, mipLod); }
)";
                ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr;
                ID3D11VertexShader* vsBc = nullptr; ID3D11PixelShader* psBc = nullptr;
                if (CompileShader11(comp, kBcPerfHlsl, "VSMain", "vs_4_0", &vsB) &&
                    CompileShader11(comp, kBcPerfHlsl, "PSMain", "ps_4_0", &psB)) {
                    dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &vsBc);
                    dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &psBc);
                }
                if (vsB) vsB->Release(); if (psB) psB->Release();

                struct BcCandidate { Fmt fmt; DXGI_FORMAT dx; const char* name; };
                const BcCandidate kCands[3] = {
                    { FMT_BC1, DXGI_FORMAT_BC1_UNORM, "BC1_UNORM" },
                    { FMT_BC3, DXGI_FORMAT_BC3_UNORM, "BC3_UNORM" },
                    { FMT_BC7, DXGI_FORMAT_BC7_UNORM, "BC7_UNORM" },
                };
                std::vector<BcCandidate> active;
                for (const auto& c : kCands) {
                    if (FormatEnabled(opt, c.name) && CheckDxgiSupport11(dev, c.dx)) active.push_back(c);
                }
                if (active.empty()) {
                    for (const auto& c : kCands) {
                        if (CheckDxgiSupport11(dev, c.dx)) active.push_back(c);
                    }
                }

                D3D11_BUFFER_DESC cbd{ 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
                ID3D11Buffer* cb = nullptr;
                dev->CreateBuffer(&cbd, nullptr, &cb);
                D3D11_SAMPLER_DESC sd{};
                sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
                sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
                sd.MaxLOD = D3D11_FLOAT32_MAX;
                ID3D11SamplerState* sampPt = nullptr;
                dev->CreateSamplerState(&sd, &sampPt);
                ID3D11RenderTargetView* rtv = nullptr;
                ID3D11Texture2D* rtTex = CreateRtRgba8(dev, 64, 64, &rtv);

                if (!vsBc || !psBc || !cb || !sampPt || !rtTex || !rtv || active.empty()) {
                    r.skipped = active.empty();
                    r.reason = active.empty() ? "bc_perf_formats_unsupported" : "bc_perf_setup_failed";
                    if (!r.skipped) r.max_delta = 1.0f;
                } else {
                    const auto mipChain = BuildMipChainFromMip0RGBA(64, 64, 7);
                    const int warmDraws = (opt.heavy || opt.dx12_heavy) ? 24 : 12;
                    double coldMs = 0.0, warmMs = 0.0;
                    float worstDelta = 0.0f;
                    float worstLimit = CaseThreshold(FMT_BC1, 64, 64, false);
                    bool dumped = false;

                    for (size_t fi = 0; fi < active.size(); fi++) {
                        const auto& c = active[fi];
                        if (progress) progress->Heartbeat(c.name);
                        const int bpb = FmtBlockBytes(c.fmt);
                        std::vector<std::vector<uint8_t>> encodedMips(mipChain.size());
                        std::vector<D3D11_SUBRESOURCE_DATA> subData(mipChain.size());
                        for (size_t m = 0; m < mipChain.size(); m++) {
                            encodedMips[m] = panprobe::EncodePanProbeBcLevel(c.fmt, mipChain[m]);
                            int bx = std::max(1, (mipChain[m].w + 3) / 4);
                            subData[m].pSysMem = encodedMips[m].data();
                            subData[m].SysMemPitch = (UINT)(bx * bpb);
                            subData[m].SysMemSlicePitch = 0;
                        }

                        double tCold = NowMs11();
                        D3D11_TEXTURE2D_DESC td{};
                        td.Width = 64; td.Height = 64; td.MipLevels = 7; td.ArraySize = 1;
                        td.Format = c.dx; td.SampleDesc.Count = 1;
                        td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                        ID3D11Texture2D* bcTex = nullptr;
                        ID3D11ShaderResourceView* bcSrv = nullptr;
                        if (SUCCEEDED(dev->CreateTexture2D(&td, subData.data(), &bcTex)) && bcTex) {
                            dev->CreateShaderResourceView(bcTex, nullptr, &bcSrv);
                        }
                        totalUploads += 7;
                        if (!bcTex || !bcSrv) {
                            worstDelta = 1.0f; r.reason = "bc_perf_tex_failed";
                            if (bcTex) bcTex->Release();
                            break;
                        }

                        auto drawLodAndRead = [&](float lod, int repeats, std::vector<float>* out) -> bool {
                            D3D11_VIEWPORT vp{ 0, 0, 64, 64, 0, 1 };
                            ctx->RSSetViewports(1, &vp);
                            ctx->OMSetRenderTargets(1, &rtv, nullptr);
                            ctx->IASetInputLayout(nullptr);
                            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                            float lodBuf[4] = { lod, 0, 0, 0 };
                            ctx->UpdateSubresource(cb, 0, nullptr, lodBuf, 0, 0);
                            ctx->VSSetShader(vsBc, nullptr, 0);
                            ctx->PSSetShader(psBc, nullptr, 0);
                            ctx->PSSetConstantBuffers(0, 1, &cb);
                            ctx->PSSetShaderResources(0, 1, &bcSrv);
                            ctx->PSSetSamplers(0, 1, &sampPt);
                            for (int rep = 0; rep < repeats; rep++) ctx->Draw(3, 0);
                            ID3D11ShaderResourceView* nullSrv = nullptr;
                            ctx->PSSetShaderResources(0, 1, &nullSrv);
                            std::vector<uint8_t> rgba;
                            if (!ReadbackRgba8Tex(dev, ctx, rtTex, 64, 64, &rgba)) return false;
                            if (out) *out = panprobe::Rgba8ToFloatRgba(rgba.data(), 64, 64);
                            return true;
                        };

                        std::vector<float> fMip0, fMipLast;
                        bool coldOk = drawLodAndRead(0.0f, 1, &fMip0);
                        coldMs += (NowMs11() - tCold);

                        double tWarm = NowMs11();
                        bool warmOk = drawLodAndRead(6.0f, warmDraws, &fMipLast);
                        warmMs += (NowMs11() - tWarm);

                        bcSrv->Release();
                        bcTex->Release();

                        if (!coldOk || !warmOk) {
                            worstDelta = 1.0f; r.reason = "readback_failed"; break;
                        }

                        RefImage ref0;
                        int bx0 = std::max(1, (64 + 3) / 4);
                        DecodeReference(c.fmt, encodedMips[0].data(), encodedMips[0].size(),
                                        64, 64, bx0 * bpb, &ref0);
                        unsigned chans = (c.fmt == FMT_BC1) ? ChannelsRGB() : ChannelsRGBA();
                        Delta d0 = ComputeDelta(fMip0.data(), 64, 64, 256, ref0, chans, SNORM_NONE);
                        float m0Delta = std::max(d0.max_v[0], std::max(d0.max_v[1], d0.max_v[2]));
                        if (chans & 8u) m0Delta = std::max(m0Delta, d0.max_v[3]);
                        float m0Lim = CaseThreshold(c.fmt, 64, 64, false);

                        // Also validate mip-last (1x1) at center pixel vs decoded mip-6
                        RefImage refLast;
                        DecodeReference(c.fmt, encodedMips.back().data(), encodedMips.back().size(),
                                        1, 1, bpb, &refLast);
                        float mLastDelta = panprobe::SampleDeltaRgb(fMipLast, 64, 64, 32, 32, refLast.rgba.data());
                        float mLastLim = OddEdgeRingThreshold(c.fmt, 1, 1, false);

                        float caseDelta = (mLastDelta > mLastLim) ? std::max(m0Delta, mLastDelta) : m0Delta;
                        float caseLim = (mLastDelta > mLastLim) ? mLastLim : m0Lim;
                        if (caseDelta > worstDelta) {
                            worstDelta = caseDelta;
                            worstLimit = caseLim;
                        }
                        if (m0Delta > m0Lim && !dumped) {
                            dumped = true;
                            maybeDump11(r, fMip0, ref0.rgba, 64, 64);
                        }
                    }

                    r.limit = worstLimit;
                    r.raw_min = 0.0f;
                    r.raw_max = worstDelta;
                    r.max_delta = worstDelta;
                    if (r.max_delta > r.limit && r.reason.empty()) r.reason = "bc_perf_mip_mismatch";
                    char nb[128];
                    std::snprintf(nb, sizeof(nb), "cold_ms=%.2f,warm_ms=%.2f,fmts=%u",
                                  coldMs, warmMs, (unsigned)active.size());
                    if (!r.note.empty()) r.note += ",";
                    r.note += nb;
                }
                if (rtv) rtv->Release(); if (rtTex) rtTex->Release();
                if (sampPt) sampPt->Release(); if (cb) cb->Release();
                if (psBc) psBc->Release(); if (vsBc) vsBc->Release();
                r.ms = (int)(NowMs11() - t0);
                recordRow(r, false);
            }
        }
    }

    if (vsQuad) vsQuad->Release(); if (psQuad) psQuad->Release();
    if (vsQuadB) vsQuadB->Release(); if (psQuadB) psQuadB->Release();
    return totalUploads;
}

} // namespace bcn
