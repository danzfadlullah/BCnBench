// bcn_dx12.cpp — Direct3D 12 Capability Probe, Readback Verification & Child-HWND 3D Benchmark
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>

#include "bcn_bc6h.hpp"
#include "bcn_courtyard_verify.hpp"
#include "bcn_diag.hpp"
#include "bcn_dx12.hpp"
#include "bcn_dx12_sim.hpp"
#include "bcn_dxvk_env.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"
#include "bcn_unified_report.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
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

static bool CheckDx12Format(ID3D12Device* dev, DXGI_FORMAT fmt, UINT* outSup1 = nullptr, UINT* outSup2 = nullptr) {
    D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{};
    fs.Format = fmt;
    if (FAILED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs)))) {
        if (outSup1) *outSup1 = 0;
        if (outSup2) *outSup2 = 0;
        return false;
    }
    if (outSup1) *outSup1 = (UINT)fs.Support1;
    if (outSup2) *outSup2 = (UINT)fs.Support2;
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
                              (unsigned)HIWORD(umdVer.HighPart),
                              (unsigned)LOWORD(umdVer.HighPart),
                              (unsigned)HIWORD(umdVer.LowPart),
                              (unsigned)LOWORD(umdVer.LowPart));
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

static const char* Dx12FeatureLevelName(D3D_FEATURE_LEVEL fl) {
    switch (fl) {
        case D3D_FEATURE_LEVEL_12_1: return "12.1";
        case D3D_FEATURE_LEVEL_12_0: return "12.0";
        case D3D_FEATURE_LEVEL_11_1: return "11.1";
        case D3D_FEATURE_LEVEL_11_0: return "11.0";
        default: return "12";
    }
}

void ProbeCapabilitiesDx12(ApiCapabilities* out) {
    if (!out) return;
    *out = ApiCapabilities{};
    out->probed = true;

    Dx12Loader ldr;
    bool dllOk = ldr.Init();
    Dx12ProbeReport rep = ProbeDx12CapabilitiesFull(dllOk ? ldr.createDevice : nullptr);
    out->capsClipboardReport = FormatDx12CapsReport(rep, VariantAppTitle());

    if (!dllOk) {
        out->available = false;
        out->unavailableReason = "d3d12.dll not found";
        out->apiDetail = "Direct3D 12 unavailable (d3d12.dll missing)";
        return;
    }

    if (!rep.deviceCreated) {
        out->available = false;
        out->unavailableReason = "D3D12CreateDevice failed (no DX12 / VKD3D adapter)";
        out->apiDetail = "Direct3D 12 unavailable";
        return;
    }

    out->gpuName = rep.adapterName;
    out->driverVersion = rep.driverVersion;
    out->vendorId = rep.vendorId;
    out->deviceId = rep.deviceId;
    out->vramMB = rep.vramMB;

    char det[128];
    std::snprintf(det, sizeof(det), "Direct3D 12 (FL %s, VRAM %llu MB)",
                  FeatureLevelLabel(rep.negotiatedFeatureLevel).c_str(), out->vramMB);
    out->apiDetail = det;

    auto setFamFromProbe = [&](DiagFamily df, const char* fmtName) {
        for (const auto& fr : rep.bcnFormats) {
            if (fr.name == fmtName) {
                out->fmtSupported[df] = fr.tex2dSample;
                out->fmtMask[df] = fr.support1;
                char lbl[24];
                std::snprintf(lbl, sizeof(lbl), "0x%08X", (unsigned)fr.support1);
                out->fmtCapsLabel[df] = lbl;
                return;
            }
        }
    };
    setFamFromProbe(DIAG_BC1, "BC1_UNORM");
    setFamFromProbe(DIAG_BC2, "BC2_UNORM");
    setFamFromProbe(DIAG_BC3, "BC3_UNORM");
    setFamFromProbe(DIAG_BC4, "BC4_UNORM");
    setFamFromProbe(DIAG_BC5, "BC5_UNORM");
    setFamFromProbe(DIAG_BC6H, "BC6H_UF16");
    setFamFromProbe(DIAG_BC7, "BC7_UNORM");
    out->available = true;
}

// =========================================================================
// Direct3D 12 Headless Readback Verification Harness
// =========================================================================

static double Dx12NowMs() {
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static uint32_t Dx12Fnv1aUpdate(uint32_t h, const void* data, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t Dx12Fnv1aStr(uint32_t h, const char* s) {
    return s ? Dx12Fnv1aUpdate(h, s, std::strlen(s)) : h;
}

static DXGI_FORMAT Dx12MapFormat(Fmt fmt, bool srgb) {
    switch (fmt) {
        case FMT_BC1:   return srgb ? DXGI_FORMAT_BC1_UNORM_SRGB : DXGI_FORMAT_BC1_UNORM;
        case FMT_BC2:   return srgb ? DXGI_FORMAT_BC2_UNORM_SRGB : DXGI_FORMAT_BC2_UNORM;
        case FMT_BC3:   return srgb ? DXGI_FORMAT_BC3_UNORM_SRGB : DXGI_FORMAT_BC3_UNORM;
        case FMT_BC4U:  return DXGI_FORMAT_BC4_UNORM;
        case FMT_BC4S:  return DXGI_FORMAT_BC4_SNORM;
        case FMT_BC5U:  return DXGI_FORMAT_BC5_UNORM;
        case FMT_BC5S:  return DXGI_FORMAT_BC5_SNORM;
        case FMT_BC6HU: return DXGI_FORMAT_BC6H_UF16;
        case FMT_BC6HS: return DXGI_FORMAT_BC6H_SF16;
        case FMT_BC7:   return srgb ? DXGI_FORMAT_BC7_UNORM_SRGB : DXGI_FORMAT_BC7_UNORM;
        default:        return DXGI_FORMAT_UNKNOWN;
    }
}

static const char* Dx12VkeName(Fmt fmt, bool srgb) {
    switch (fmt) {
        case FMT_BC1:   return srgb ? "BC1_RGBA_SRGB_BLOCK" : "BC1_RGBA_UNORM_BLOCK";
        case FMT_BC2:   return srgb ? "BC2_SRGB_BLOCK" : "BC2_UNORM_BLOCK";
        case FMT_BC3:   return srgb ? "BC3_SRGB_BLOCK" : "BC3_UNORM_BLOCK";
        case FMT_BC4U:  return "BC4_UNORM_BLOCK";
        case FMT_BC4S:  return "BC4_SNORM_BLOCK";
        case FMT_BC5U:  return "BC5_UNORM_BLOCK";
        case FMT_BC5S:  return "BC5_SNORM_BLOCK";
        case FMT_BC6HU: return "BC6H_UFLOAT_BLOCK";
        case FMT_BC6HS: return "BC6H_SFLOAT_BLOCK";
        case FMT_BC7:   return srgb ? "BC7_SRGB_BLOCK" : "BC7_UNORM_BLOCK";
        default:        return "UNKNOWN";
    }
}

static TexMode Dx12FmtToTexMode(Fmt fmt) {
    switch (fmt) {
        case FMT_BC1:  return MODE_BC1;
        case FMT_BC2:  return MODE_BC2;
        case FMT_BC3:  return MODE_BC3;
        case FMT_BC4U: return MODE_BC4;
        case FMT_BC4S: return MODE_BC4_SNORM;
        case FMT_BC5U: return MODE_BC5;
        case FMT_BC5S: return MODE_BC5_SNORM;
        case FMT_BC7:  return MODE_BC7;
        default:       return MODE_BC1;
    }
}

static std::vector<uint8_t> Dx12EncodeBlocksForCase(Fmt fmt, int w, int h) {
    if (fmt == FMT_BC4S) {
        std::vector<int8_t> ch = MakeTestImageSNORM(w, h);
        return EncodeBC4SignedImage(ch, w, h, 1);
    }
    if (fmt == FMT_BC5S) {
        std::vector<int8_t> chR = MakeTestImageSNORM(w, h);
        std::vector<int8_t> chG = MakeTestImageSNORM(w, h);
        for (size_t i = 0; i < chG.size(); i++) chG[i] = (int8_t)(-chG[i]);
        return EncodeBC5SignedImage(chR, chG, w, h);
    }
    std::vector<uint8_t> rgba = MakeTestImageRGBA(w, h);
    return EncodeImageBCn(Dx12FmtToTexMode(fmt), rgba, w, h);
}

static unsigned Dx12CaseChannels(Fmt fmt) {
    switch (fmt) {
        case FMT_BC4U:
        case FMT_BC4S: return ChannelsR();
        case FMT_BC5U:
        case FMT_BC5S: return ChannelsRG();
        case FMT_BC2:
        case FMT_BC3:
        case FMT_BC7:  return ChannelsRGBA();
        default:       return ChannelsRGB();
    }
}

static float Dx12HalfToFloat(uint16_t hbits) {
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

static void Dx12ComputeRawRange(const float* rgba, int w, int h, unsigned channels,
                                float* rawMinOut, float* rawMaxOut) {
    float mn = 1e30f, mx = -1e30f;
    int total = w * h;
    for (int i = 0; i < total; i++) {
        for (int c = 0; c < 4; c++) {
            if ((channels & (1u << c)) == 0) continue;
            float v = rgba[i * 4 + c];
            if (std::isfinite(v)) {
                mn = std::min(mn, v);
                mx = std::max(mx, v);
            }
        }
    }
    if (mn > mx) { mn = 0.0f; mx = 0.0f; }
    *rawMinOut = mn;
    *rawMaxOut = mx;
}

static float Dx12MaxDeltaAcrossChannels(const Delta& d, unsigned channels) {
    float m = 0.0f;
    for (int c = 0; c < 4; c++) {
        if ((channels & (1u << c)) == 0) continue;
        m = std::max(m, d.max_v[c]);
    }
    return m;
}

static D3D12_HEAP_PROPERTIES MakeHeapProps(D3D12_HEAP_TYPE type) {
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = type;
    hp.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    hp.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    return hp;
}

static D3D12_RESOURCE_DESC MakeBufferDesc(UINT64 bytes) {
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = bytes;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_UNKNOWN;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return rd;
}

static void AddTransitionBarrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* res,
                                 D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    if (before == after) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    cl->ResourceBarrier(1, &b);
}

struct Dx12VerifyRuntime {
    ID3D12Device* dev = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* cl = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE fenceEvent = nullptr;
    UINT64 fenceVal = 0;

    ID3D12RootSignature* rootSig = nullptr;
    ID3D12PipelineState* psoF32 = nullptr;
    ID3D12PipelineState* psoF16 = nullptr;
    ID3D12PipelineState* psoB8 = nullptr;
    ID3D12DescriptorHeap* srvHeap = nullptr;
    ID3D12DescriptorHeap* rtvHeap = nullptr;
    UINT srvInc = 0;

    ~Dx12VerifyRuntime() {
        if (rtvHeap) rtvHeap->Release();
        if (srvHeap) srvHeap->Release();
        if (psoB8) psoB8->Release();
        if (psoF16) psoF16->Release();
        if (psoF32) psoF32->Release();
        if (rootSig) rootSig->Release();
        if (fenceEvent) CloseHandle(fenceEvent);
        if (fence) fence->Release();
        if (cl) cl->Release();
        if (alloc) alloc->Release();
        if (queue) queue->Release();
        if (dev) dev->Release();
    }

    static std::string BlobMsg(ID3DBlob* b) {
        if (!b || !b->GetBufferPointer() || b->GetBufferSize() == 0) return "";
        return std::string(static_cast<const char*>(b->GetBufferPointer()), b->GetBufferSize());
    }

    bool Init(const Dx12Loader& ldr, ShaderDiagLog* diag) {
        std::string capsStr = "fl=11.0";
        auto rec = [&](const char* stage, const char* target, HRESULT hr, const std::string& msg) {
            if (diag) diag->Record("dx12", stage, target, (uint32_t)hr, capsStr, msg);
        };

        if (!ldr.compile) {
            rec("d3dcompiler_load", "D3DCompile", (HRESULT)E_FAIL, "d3dcompiler_47.dll unavailable");
            return false;
        }
        D3D_FEATURE_LEVEL maxFl = D3D_FEATURE_LEVEL_11_0;
        if (!CreateDx12DeviceAndAdapter(ldr, nullptr, &dev, nullptr, nullptr, nullptr, nullptr, nullptr, &maxFl)) {
            rec("create_device", "FL_11_0", (HRESULT)E_FAIL, "D3D12CreateDevice failed");
            return false;
        }
        capsStr = std::string("fl=") + Dx12FeatureLevelName(maxFl);
        rec("create_device", "ID3D12Device", S_OK, "");

        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        HRESULT hrQ = dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&queue);
        rec("create_cmdqueue", "DIRECT", hrQ, FAILED(hrQ) ? "CreateCommandQueue failed" : "");
        if (FAILED(hrQ)) return false;

        HRESULT hrA = dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                  __uuidof(ID3D12CommandAllocator), (void**)&alloc);
        rec("create_alloc", "DIRECT", hrA, FAILED(hrA) ? "CreateCommandAllocator failed" : "");
        if (FAILED(hrA)) return false;

        HRESULT hrCl = dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr,
                                              __uuidof(ID3D12GraphicsCommandList), (void**)&cl);
        rec("create_cmdlist", "DIRECT", hrCl, FAILED(hrCl) ? "CreateCommandList failed" : "");
        if (FAILED(hrCl)) return false;
        cl->Close();

        HRESULT hrF = dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&fence);
        rec("create_fence", "FENCE", hrF, FAILED(hrF) ? "CreateFence failed" : "");
        if (FAILED(hrF)) return false;
        fenceEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);
        if (!fenceEvent) {
            rec("create_event", "HANDLE", (HRESULT)E_FAIL, "CreateEventA failed");
            return false;
        }

        // Root signature: [0]=8 Root Constants (b0), [1]=3-SRV Descriptor Table (t0..t2), Static Point Sampler s0
        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 3;
        srvRange.BaseShaderRegister = 0;
        srvRange.OffsetInDescriptorsFromTableStart = 0;

        D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants.ShaderRegister = 0;
        params[0].Constants.Num32BitValues = 8;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable.NumDescriptorRanges = 1;
        params[1].DescriptorTable.pDescriptorRanges = &srvRange;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC samp{};
        samp.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samp.MaxLOD = D3D12_FLOAT32_MAX;
        samp.ShaderRegister = 0;
        samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC rsd{};
        rsd.NumParameters = 2;
        rsd.pParameters = params;
        rsd.NumStaticSamplers = 1;
        rsd.pStaticSamplers = &samp;
        rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

        ID3DBlob* rsBlob = nullptr;
        ID3DBlob* errBlob = nullptr;
        HRESULT hrSer = ldr.serializeRootSig(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errBlob);
        rec("serialize_rootsig", "v1", hrSer, BlobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }
        if (FAILED(hrSer) || !rsBlob) {
            if (rsBlob) rsBlob->Release();
            return false;
        }
        HRESULT rsHr = dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                                                __uuidof(ID3D12RootSignature), (void**)&rootSig);
        rsBlob->Release();
        rec("create_rootsig", "v1", rsHr, FAILED(rsHr) ? "CreateRootSignature failed" : "");
        if (FAILED(rsHr)) return false;

        const char* src = PsSource();
        ID3DBlob* vsBlob = nullptr;
        ID3DBlob* psBlob = nullptr;
        HRESULT hrVsC = ldr.compile(src, std::strlen(src), nullptr, nullptr, nullptr,
                                    "VSMain", "vs_5_0", 0, 0, &vsBlob, &errBlob);
        rec("compile_vs", "vs_5_0", hrVsC, BlobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }
        if (FAILED(hrVsC) || !vsBlob) {
            if (vsBlob) vsBlob->Release();
            return false;
        }

        HRESULT hrPsC = ldr.compile(src, std::strlen(src), nullptr, nullptr, nullptr,
                                    "PSMain", "ps_5_0", 0, 0, &psBlob, &errBlob);
        rec("compile_ps", "ps_5_0", hrPsC, BlobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }
        if (FAILED(hrPsC) || !psBlob) {
            vsBlob->Release();
            if (psBlob) psBlob->Release();
            return false;
        }

        auto makePso = [&](DXGI_FORMAT rtFmt, const char* tag, ID3D12PipelineState** outPso) -> bool {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
            pso.pRootSignature = rootSig;
            pso.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
            pso.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pso.SampleMask = UINT_MAX;
            pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pso.RasterizerState.DepthClipEnable = TRUE;
            pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.NumRenderTargets = 1;
            pso.RTVFormats[0] = rtFmt;
            pso.SampleDesc.Count = 1;
            HRESULT hrPso = dev->CreateGraphicsPipelineState(&pso, __uuidof(ID3D12PipelineState), (void**)outPso);
            rec("create_pso", tag, hrPso, FAILED(hrPso) ? "CreateGraphicsPipelineState failed" : "");
            return SUCCEEDED(hrPso);
        };

        bool ok32 = makePso(DXGI_FORMAT_R32G32B32A32_FLOAT, "pso_f32", &psoF32);
        bool ok16 = makePso(DXGI_FORMAT_R16G16B16A16_FLOAT, "pso_f16", &psoF16);
        bool ok8  = makePso(DXGI_FORMAT_R8G8B8A8_UNORM,     "pso_b8",  &psoB8);
        vsBlob->Release();
        psBlob->Release();
        if (!ok32 && !ok16 && !ok8) return false;

        D3D12_DESCRIPTOR_HEAP_DESC shd{};
        shd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        shd.NumDescriptors = 3;
        shd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        HRESULT hrSh = dev->CreateDescriptorHeap(&shd, __uuidof(ID3D12DescriptorHeap), (void**)&srvHeap);
        rec("create_srvheap", "3", hrSh, FAILED(hrSh) ? "CreateDescriptorHeap(SRV) failed" : "");
        if (FAILED(hrSh)) return false;
        srvInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_DESCRIPTOR_HEAP_DESC rhd{};
        rhd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rhd.NumDescriptors = 1;
        HRESULT hrRh = dev->CreateDescriptorHeap(&rhd, __uuidof(ID3D12DescriptorHeap), (void**)&rtvHeap);
        rec("create_rtvheap", "1", hrRh, FAILED(hrRh) ? "CreateDescriptorHeap(RTV) failed" : "");
        if (FAILED(hrRh)) return false;

        return true;
    }

    bool FlushAndWait() {
        cl->Close();
        ID3D12CommandList* cls[] = { cl };
        queue->ExecuteCommandLists(1, cls);
        fenceVal++;
        if (FAILED(queue->Signal(fence, fenceVal))) return false;
        if (fence->GetCompletedValue() < fenceVal) {
            fence->SetEventOnCompletion(fenceVal, fenceEvent);
            WaitForSingleObject(fenceEvent, INFINITE);
        }
        return true;
    }

    bool BeginCmd() {
        alloc->Reset();
        return SUCCEEDED(cl->Reset(alloc, nullptr));
    }

    bool UploadSubresource2DOrArray(ID3D12Resource* tex, DXGI_FORMAT fmt, int w, int h, UINT subres,
                                   const uint8_t* blocks, int tightPitch, int by,
                                   int srcPadPitch, int blockBytes) {
        D3D12_RESOURCE_DESC desc = tex->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
        UINT numRows = 0;
        UINT64 rowSize = 0, totalBytes = 0;
        dev->GetCopyableFootprints(&desc, subres, 1, 0, &fp, &numRows, &rowSize, &totalBytes);

        D3D12_HEAP_PROPERTIES upHeap = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
        D3D12_RESOURCE_DESC upDesc = MakeBufferDesc(totalBytes);
        ID3D12Resource* upBuf = nullptr;
        if (FAILED(dev->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
                                                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                __uuidof(ID3D12Resource), (void**)&upBuf))) {
            return false;
        }

        void* mapped = nullptr;
        if (SUCCEEDED(upBuf->Map(0, nullptr, &mapped)) && mapped) {
            uint8_t* dst = static_cast<uint8_t*>(mapped) + fp.Offset;
            for (int r = 0; r < by; r++) {
                std::memcpy(dst + (size_t)r * fp.Footprint.RowPitch,
                            blocks + (size_t)r * (tightPitch + srcPadPitch),
                            (size_t)tightPitch);
            }
            upBuf->Unmap(0, nullptr);
        } else {
            upBuf->Release();
            return false;
        }
        (void)fmt; (void)w; (void)h; (void)blockBytes;

        BeginCmd();
        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource = tex;
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dstLoc.SubresourceIndex = subres;

        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource = upBuf;
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        srcLoc.PlacedFootprint = fp;

        cl->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
        AddTransitionBarrier(cl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        bool ok = FlushAndWait();
        upBuf->Release();
        return ok;
    }

    bool RenderAndReadback(ID3D12Resource* tex, const D3D12_SHADER_RESOURCE_VIEW_DESC& srvDesc,
                           UINT shaderMode, UINT slice, float sliceW,
                           int w, int h, DXGI_FORMAT rtFmt, bool doReadback,
                           std::vector<float>* outRgba) {
        // Populate 3 SRVs: active slot gets tex + srvDesc, others get valid null descriptors
        D3D12_CPU_DESCRIPTOR_HANDLE heapCpu = srvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC null2d{};
        null2d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        null2d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        null2d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        null2d.Texture2D.MipLevels = 1;
        D3D12_SHADER_RESOURCE_VIEW_DESC nullArr{};
        nullArr.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        nullArr.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        nullArr.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        nullArr.Texture2DArray.MipLevels = 1;
        nullArr.Texture2DArray.ArraySize = 1;
        D3D12_SHADER_RESOURCE_VIEW_DESC null3d{};
        null3d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        null3d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
        null3d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        null3d.Texture3D.MipLevels = 1;

        for (UINT slot = 0; slot < 3; slot++) {
            D3D12_CPU_DESCRIPTOR_HANDLE hSlot = heapCpu;
            hSlot.ptr += (SIZE_T)slot * srvInc;
            if (slot == shaderMode) {
                dev->CreateShaderResourceView(tex, &srvDesc, hSlot);
            } else if (slot == 0) {
                dev->CreateShaderResourceView(nullptr, &null2d, hSlot);
            } else if (slot == 1) {
                dev->CreateShaderResourceView(nullptr, &nullArr, hSlot);
            } else {
                dev->CreateShaderResourceView(nullptr, &null3d, hSlot);
            }
        }

        D3D12_HEAP_PROPERTIES defHeap = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
        D3D12_RESOURCE_DESC rtDesc{};
        rtDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        rtDesc.Width = (UINT64)w;
        rtDesc.Height = (UINT)h;
        rtDesc.DepthOrArraySize = 1;
        rtDesc.MipLevels = 1;
        rtDesc.Format = rtFmt;
        rtDesc.SampleDesc.Count = 1;
        rtDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        ID3D12Resource* rtTex = nullptr;
        D3D12_CLEAR_VALUE cv{};
        cv.Format = rtFmt;
        if (FAILED(dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &rtDesc,
                                                D3D12_RESOURCE_STATE_RENDER_TARGET, &cv,
                                                __uuidof(ID3D12Resource), (void**)&rtTex))) {
            return false;
        }
        D3D12_CPU_DESCRIPTOR_HANDLE rtvCpu = rtvHeap->GetCPUDescriptorHandleForHeapStart();
        dev->CreateRenderTargetView(rtTex, nullptr, rtvCpu);

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT rbFp{};
        UINT64 rbBytes = 0;
        dev->GetCopyableFootprints(&rtDesc, 0, 1, 0, &rbFp, nullptr, nullptr, &rbBytes);
        ID3D12Resource* rbBuf = nullptr;
        if (doReadback) {
            D3D12_HEAP_PROPERTIES rbHeap = MakeHeapProps(D3D12_HEAP_TYPE_READBACK);
            D3D12_RESOURCE_DESC rbDesc = MakeBufferDesc(rbBytes);
            if (FAILED(dev->CreateCommittedResource(&rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                                                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                    __uuidof(ID3D12Resource), (void**)&rbBuf))) {
                rtTex->Release();
                return false;
            }
        }

        BeginCmd();
        D3D12_VIEWPORT vp{ 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
        D3D12_RECT sc{ 0, 0, w, h };
        cl->RSSetViewports(1, &vp);
        cl->RSSetScissorRects(1, &sc);
        cl->OMSetRenderTargets(1, &rtvCpu, FALSE, nullptr);
        const float clearCol[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        cl->ClearRenderTargetView(rtvCpu, clearCol, 0, nullptr);

        cl->SetGraphicsRootSignature(rootSig);
        ID3D12PipelineState* chosenPso = psoF32;
        if (rtFmt == DXGI_FORMAT_R16G16B16A16_FLOAT) chosenPso = psoF16;
        else if (rtFmt == DXGI_FORMAT_R8G8B8A8_UNORM) chosenPso = psoB8;
        if (!chosenPso) {
            rtTex->Release();
            if (rbBuf) rbBuf->Release();
            return false;
        }
        cl->SetPipelineState(chosenPso);
        ID3D12DescriptorHeap* heaps[] = { srvHeap };
        cl->SetDescriptorHeaps(1, heaps);

        struct RootConsts {
            UINT texSize[2];
            UINT mode;
            UINT slice;
            float sliceW;
            float _pad[3];
        } rc{};
        rc.texSize[0] = (UINT)w;
        rc.texSize[1] = (UINT)h;
        rc.mode = shaderMode;
        rc.slice = slice;
        rc.sliceW = sliceW;
        cl->SetGraphicsRoot32BitConstants(0, 8, &rc, 0);
        cl->SetGraphicsRootDescriptorTable(1, srvHeap->GetGPUDescriptorHandleForHeapStart());
        cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cl->DrawInstanced(3, 1, 0, 0);

        if (doReadback) {
            AddTransitionBarrier(cl, rtTex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource = rbBuf;
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dstLoc.PlacedFootprint = rbFp;
            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = rtTex;
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            srcLoc.SubresourceIndex = 0;
            cl->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
        }

        bool ok = FlushAndWait();
        if (ok && doReadback) {
            void* p = nullptr;
            D3D12_RANGE range{ 0, (SIZE_T)rbBytes };
            if (SUCCEEDED(rbBuf->Map(0, &range, &p)) && p) {
                outRgba->resize((size_t)w * (size_t)h * 4);
                const uint8_t* srcBase = static_cast<const uint8_t*>(p) + rbFp.Offset;
                if (rtFmt == DXGI_FORMAT_R32G32B32A32_FLOAT) {
                    for (int y = 0; y < h; y++) {
                        const float* row = reinterpret_cast<const float*>(srcBase + (size_t)y * rbFp.Footprint.RowPitch);
                        std::memcpy(outRgba->data() + (size_t)y * (size_t)w * 4, row, (size_t)w * 4 * sizeof(float));
                    }
                } else if (rtFmt == DXGI_FORMAT_R8G8B8A8_UNORM) {
                    for (int y = 0; y < h; y++) {
                        const uint8_t* row = srcBase + (size_t)y * rbFp.Footprint.RowPitch;
                        float* dst = outRgba->data() + (size_t)y * (size_t)w * 4;
                        for (int x = 0; x < w * 4; x++) dst[x] = row[x] / 255.0f;
                    }
                } else {
                    for (int y = 0; y < h; y++) {
                        const uint16_t* row = reinterpret_cast<const uint16_t*>(srcBase + (size_t)y * rbFp.Footprint.RowPitch);
                        float* dst = outRgba->data() + (size_t)y * (size_t)w * 4;
                        for (int x = 0; x < w * 4; x++) dst[x] = Dx12HalfToFloat(row[x]);
                    }
                }
                D3D12_RANGE empty{ 0, 0 };
                rbBuf->Unmap(0, &empty);
            } else {
                ok = false;
            }
        }

        if (rbBuf) rbBuf->Release();
        rtTex->Release();
        return ok;
    }
};

static void RunDx12CourtyardValidation(const Dx12Loader& ldr, ID3D12Device* dev,
                                       const Options& opt, uint32_t* contentHash, int* totalUploads,
                                       std::function<void(ResultRow, bool)> recordRow,
                                       VerifyProgressTracker* progress);

int RunVerificationDx12(const Options& opt, const char* out_path,
                        VerifySummary* summary_out,
                        VerifyProgressTracker* progress) {
    const bool ownsProgress = (progress && progress->Snapshot().state != VERIFY_RUNNING);
    if (ownsProgress) {
        int estTotal = 0;
        int estFmt[DIAG_COUNT]{};
        EstimateVerificationTotals(opt, API_DX12, &estTotal, estFmt);
        progress->Start(2, "DX12", estTotal, estFmt);
    }
    if (progress) progress->SetActiveLabel("dx12_init", "probe");

    // Configure VKD3D/DXVK logs and opt-in VKD3D_CONFIG BEFORE device/probe creation (Decision 4 & 6)
    PrepareDxvkVerifyEnvironment(opt, API_DX12);

    IncrementalResultWriter writer;
    writer.Open(out_path);
    auto emitLine = [&](const std::string& s) {
        writer.WriteLine(s);
        OutputDebugStringA((s + "\n").c_str());
    };

    ShaderDiagLog diag;
    auto writeOutText = [&](const char* path, const std::string& text) {
        HANDLE hf = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(hf, text.data(), (DWORD)text.size(), &written, nullptr);
            FlushFileBuffers(hf);
            CloseHandle(hf);
        }
    };

    Dx12Loader ldr;
    bool dllOk = ldr.Init();
    if (!dllOk) {
        diag.Record("dx12", "d3d12_load", "d3d12.dll", (uint32_t)HRESULT_FROM_WIN32(GetLastError()), "none", "d3d12.dll unavailable");
    }

    Dx12ProbeReport probe = ProbeDx12CapabilitiesFull(dllOk ? ldr.createDevice : nullptr);
    writeOutText(VariantCapsFilename(API_DX12), FormatDx12CapsReport(probe, VariantAppTitle()));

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
            "%s 1.0.0 api=dx12 arch=%s adapter=%s mode=%s rt=%s%s%s%s%s%s%s",
            VariantAppTitle(),
            VariantArchTag(),
            adpName.c_str(),
            opt.quick ? "quick" : "full",
            RtPrefName(opt.rt_pref),
            opt.legacy ? " legacy=1" : "",
            opt.force_bc ? " force_bc=1" : "",
            opt.dump_png ? " dump_png=1" : "",
            opt.heavy ? " heavy=1" : "",
            opt.dx12_heavy ? " dx12_heavy=1" : "",
            opt.sim.empty() ? "" : (std::string(" sim=") + opt.sim).c_str());
        emitLine(hdr);
    };

    auto failExitWithSchema = [&](const char* reason) {
        emitHeader(probe.adapterName.empty() ? "Unknown D3D12 Adapter" : probe.adapterName);
        AppendDeviceUnavailableSimRows(opt, probe, recordRow);
        emitLine(FormatEngageResultComment("dx12", CollectDxvkEngageInfo(API_DX12)));
        for (const auto& dl : diag.FormatAllLines()) {
            emitLine(dl);
        }
        emitLine(std::string("# error=") + reason);
        emitLine(FormatSummary(passCount, failCount, skippedCount, limitedCount,
                               totalUploads, requiredSkippedCount));
        writer.Close();
        if (progress) progress->Finish();
        int ec = ExitCode(failCount, requiredSkippedCount);
        if (ec == 0) ec = 2;
        if (summary_out) {
            summary_out->pass = passCount;
            summary_out->fail = failCount;
            summary_out->skipped = skippedCount;
            summary_out->required_skipped = requiredSkippedCount;
            summary_out->limited = limitedCount;
            summary_out->uploads = totalUploads;
            summary_out->exit_code = ec;
            summary_out->not_run = notRunCount;
            summary_out->info_skipped = infoSkippedCount;
            for (int i = 0; i < DIAG_COUNT; i++) summary_out->per_format[i] = perFmt[i];
        }
        return ec;
    };

    if (!dllOk) return failExitWithSchema("d3d12_dll_missing");
    if (!probe.deviceCreated) {
        diag.Record("dx12", "create_device", "D3D_FEATURE_LEVEL_12_0", probe.fl12_0Hresult,
                    "fl12_0", "D3D12CreateDevice failed");
        return failExitWithSchema("device_unavailable");
    }

    std::string adapterName = probe.adapterName;
    emitHeader(adapterName);
    Dx12VerifyRuntime rt;
    if (!rt.Init(ldr, &diag)) return failExitWithSchema("d3d12_init_failed");

    auto dx12RtOk = [&](DXGI_FORMAT f, ID3D12PipelineState* pso) -> bool {
        UINT s1 = 0;
        CheckDx12Format(rt.dev, f, &s1, nullptr);
        return pso != nullptr && (s1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) != 0;
    };
    DXGI_FORMAT selectedRtFmt = DXGI_FORMAT_R32G32B32A32_FLOAT;
    DXGI_FORMAT selectedBc6RtFmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
    if (opt.sim.empty()) {
        if (opt.rt_pref == RT_AUTO) {
            if (dx12RtOk(DXGI_FORMAT_R32G32B32A32_FLOAT, rt.psoF32)) {
                selectedRtFmt = DXGI_FORMAT_R32G32B32A32_FLOAT;
                diag.Record("dx12", "rt_probe", "R32G32B32A32_FLOAT", S_OK, "auto", "");
            } else if (dx12RtOk(DXGI_FORMAT_R16G16B16A16_FLOAT, rt.psoF16)) {
                selectedRtFmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
                diag.Record("dx12", "rt_probe", "R16G16B16A16_FLOAT", S_OK, "auto", "");
            } else if (dx12RtOk(DXGI_FORMAT_R8G8B8A8_UNORM, rt.psoB8)) {
                selectedRtFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
                diag.Record("dx12", "rt_probe", "R8G8B8A8_UNORM", S_OK, "auto", "");
            } else {
                diag.Record("dx12", "rt_probe", "auto", (HRESULT)E_FAIL, "auto", "no supported DX12 RT format");
                return failExitWithSchema("rt_format_unsupported");
            }
            selectedBc6RtFmt = dx12RtOk(DXGI_FORMAT_R16G16B16A16_FLOAT, rt.psoF16)
                ? DXGI_FORMAT_R16G16B16A16_FLOAT : selectedRtFmt;
        } else {
            DXGI_FORMAT wanted = DXGI_FORMAT_R32G32B32A32_FLOAT;
            ID3D12PipelineState* wantedPso = rt.psoF32;
            const char* rtName = "R32G32B32A32_FLOAT";
            if (opt.rt_pref == RT_F16) { wanted = DXGI_FORMAT_R16G16B16A16_FLOAT; wantedPso = rt.psoF16; rtName = "R16G16B16A16_FLOAT"; }
            else if (opt.rt_pref == RT_B8) { wanted = DXGI_FORMAT_R8G8B8A8_UNORM; wantedPso = rt.psoB8; rtName = "R8G8B8A8_UNORM"; }
            if (!dx12RtOk(wanted, wantedPso)) {
                diag.Record("dx12", "rt_select", rtName, (HRESULT)DXGI_ERROR_UNSUPPORTED, RtPrefName(opt.rt_pref),
                            "explicit RT format rejected (no silent fallback)");
                return failExitWithSchema("rt_format_unsupported");
            }
            diag.Record("dx12", "rt_select", rtName, S_OK, RtPrefName(opt.rt_pref), "");
            selectedRtFmt = wanted;
            selectedBc6RtFmt = wanted;
        }
    }

    D3D12_HEAP_PROPERTIES defHeap = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);

    const auto& cases = opt.sim.empty() ? VerificationCases(opt) : std::vector<VerifyCase>{};
    for (const auto& vc : cases) {
        if (progress) progress->BeginCase(vc.name, DiagFamilyFromFmt(vc.fmt));
        contentHash = Dx12Fnv1aStr(contentHash, vc.name);
        ResultRow row{};
        row.case_name = vc.name;
        row.fmt = std::string(FmtName(vc.fmt)) + (vc.srgb ? "_SRGB" :
                  ((vc.fmt == FMT_BC1 || vc.fmt == FMT_BC2 || vc.fmt == FMT_BC3 || vc.fmt == FMT_BC7) ? "_UNORM" : ""));
        row.vke = Dx12VkeName(vc.fmt, vc.srgb);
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
            row.reason = "d3d12_no_subrect_update";
            recordRow(row, false);
            continue;
        }

        double t0 = Dx12NowMs();
        DXGI_FORMAT dxFmt = Dx12MapFormat(vc.fmt, vc.srgb);
        bool is3D = (vc.depth > 1);
        UINT sup1 = 0;
        CheckDx12Format(rt.dev, dxFmt, &sup1, nullptr);
        UINT reqDim = is3D ? D3D12_FORMAT_SUPPORT1_TEXTURE3D : D3D12_FORMAT_SUPPORT1_TEXTURE2D;
        bool capOk = (sup1 & reqDim) != 0 && (sup1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE) != 0;
        if (!capOk && !opt.force_bc) {
            row.skipped = true;
            row.reason = "format_unsupported";
            recordRow(row, true);
            continue;
        }
        if (!capOk) {
            row.forced = true;
        }

        D3D12_RESOURCE_DESC td{};
        td.Dimension = is3D ? D3D12_RESOURCE_DIMENSION_TEXTURE3D : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        td.Width = (UINT64)vc.w;
        td.Height = (UINT)vc.h;
        td.DepthOrArraySize = (UINT16)(is3D ? vc.depth : vc.layers);
        td.MipLevels = (UINT16)vc.mips;
        td.Format = dxFmt;
        td.SampleDesc.Count = 1;

        ID3D12Resource* tex = nullptr;
        if (FAILED(rt.dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &td,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   __uuidof(ID3D12Resource), (void**)&tex))) {
            row.reason = is3D ? "create_tex3d_failed" : "create_tex2d_failed";
            row.note = row.forced ? "forced_cap_bypass" : "";
            row.max_delta = 1.0f;
            row.ms = (int)(Dx12NowMs() - t0);
            recordRow(row, false);
            continue;
        }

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
                "dx12", VariantArchTag(), row.case_name,
                gpuPtr, refImg.rgba.data(), dw, dh, gpuSigned, refSigned);
            if (!prefix.empty()) {
                dumpedThisRow = true;
                appendNote(std::string("dump=") + prefix);
            }
        };

        if (is3D) {
            int bx = std::max(1, (vc.w + 3) / 4);
            int by = std::max(1, (vc.h + 3) / 4);
            int tightPitch = bx * blockBytes;
            size_t sliceBytes = (size_t)tightPitch * (size_t)by;
            std::vector<uint8_t> volBlocks(sliceBytes * (size_t)vc.depth);
            for (int z = 0; z < vc.depth; z++) {
                std::vector<uint8_t> sb = Dx12EncodeBlocksForCase(vc.fmt, vc.w, vc.h);
                if (z > 0) {
                    for (size_t k = 0; k < sb.size(); k += (size_t)blockBytes) sb[k] ^= (uint8_t)(z * 0x11);
                }
                std::memcpy(volBlocks.data() + (size_t)z * sliceBytes, sb.data(), sliceBytes);
            }
            contentHash = Dx12Fnv1aUpdate(contentHash, volBlocks.data(), volBlocks.size());

            D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
            UINT numRows = 0;
            UINT64 rowSize = 0, totalBytes = 0;
            rt.dev->GetCopyableFootprints(&td, 0, 1, 0, &fp, &numRows, &rowSize, &totalBytes);

            D3D12_HEAP_PROPERTIES upHeap = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
            D3D12_RESOURCE_DESC upDesc = MakeBufferDesc(totalBytes);
            ID3D12Resource* upBuf = nullptr;
            if (SUCCEEDED(rt.dev->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
                                                          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                          __uuidof(ID3D12Resource), (void**)&upBuf))) {
                void* mapped = nullptr;
                if (SUCCEEDED(upBuf->Map(0, nullptr, &mapped)) && mapped) {
                    uint8_t* dst = static_cast<uint8_t*>(mapped) + fp.Offset;
                    for (int z = 0; z < vc.depth; z++) {
                        uint8_t* dstSlice = dst + (size_t)z * fp.Footprint.RowPitch * by;
                        const uint8_t* srcSlice = volBlocks.data() + (size_t)z * sliceBytes;
                        for (int r = 0; r < by; r++) {
                            std::memcpy(dstSlice + (size_t)r * fp.Footprint.RowPitch,
                                        srcSlice + (size_t)r * tightPitch, (size_t)tightPitch);
                        }
                    }
                    upBuf->Unmap(0, nullptr);
                }
                rt.BeginCmd();
                D3D12_TEXTURE_COPY_LOCATION dstLoc{};
                dstLoc.pResource = tex;
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dstLoc.SubresourceIndex = 0;
                D3D12_TEXTURE_COPY_LOCATION srcLoc{};
                srcLoc.pResource = upBuf;
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                srcLoc.PlacedFootprint = fp;
                rt.cl->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
                AddTransitionBarrier(rt.cl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                rt.FlushAndWait();
                upBuf->Release();
                totalUploads++;

                D3D12_SHADER_RESOURCE_VIEW_DESC srvd{};
                srvd.Format = dxFmt;
                srvd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                srvd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvd.Texture3D.MipLevels = 1;

                for (int z = 0; z < vc.depth; z++) {
                    if (progress) {
                        char sbuf[32];
                        std::snprintf(sbuf, sizeof(sbuf), "slice %d/%d", z + 1, vc.depth);
                        progress->Heartbeat(sbuf);
                    }
                    float sliceW = ((float)z + 0.5f) / (float)vc.depth;
                    std::vector<float> gpuRgba;
                    if (!rt.RenderAndReadback(tex, srvd, 2u, 0u, sliceW, vc.w, vc.h,
                                              selectedRtFmt, !opt.quick, &gpuRgba)) {
                        extraReason = "readback_failed";
                        worstDelta = 1.0f;
                        break;
                    }
                    if (!opt.quick) {
                        RefImage ref;
                        DecodeReference(vc.fmt, volBlocks.data() + (size_t)z * sliceBytes, sliceBytes,
                                        vc.w, vc.h, tightPitch, &ref);
                        unsigned chans = Dx12CaseChannels(vc.fmt);
                        float rmn = 0, rmx = 0;
                        Dx12ComputeRawRange(gpuRgba.data(), vc.w, vc.h, chans, &rmn, &rmx);
                        globalRawMin = std::min(globalRawMin, rmn);
                        globalRawMax = std::max(globalRawMax, rmx);
                        Delta d = ComputeDelta(gpuRgba.data(), vc.w, vc.h, vc.w * 4, ref, chans, SNORM_NONE);
                        float sliceDelta = Dx12MaxDeltaAcrossChannels(d, chans);
                        worstDelta = std::max(worstDelta, sliceDelta);
                        if (z == 0) {
                            appendNote(FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), vc.w, vc.h, false)));
                        }
                        if (sliceDelta > row.limit) {
                            maybeDumpRowPng(gpuRgba.data(), ref, vc.w, vc.h, false, ref.snorm);
                        }
                    }
                }
            } else {
                extraReason = "upload_alloc_failed";
                worstDelta = 1.0f;
            }
        } else {
            D3D12_RESOURCE_STATES curState = D3D12_RESOURCE_STATE_COPY_DEST;
            std::vector<RgbaMipLevel> mipChain;
            if (vc.mips > 1 && vc.fmt != FMT_BC4S && vc.fmt != FMT_BC5S) {
                mipChain = BuildMipChainFromMip0RGBA(vc.w, vc.h, vc.mips);
            }
            for (int layer = 0; layer < vc.layers; layer++) {
                for (int m = 0; m < vc.mips; m++) {
                    if (progress && (vc.mips > 1 || vc.layers > 1)) {
                        char sbuf[40];
                        if (vc.layers > 1) std::snprintf(sbuf, sizeof(sbuf), "layer %d/%d", layer + 1, vc.layers);
                        else std::snprintf(sbuf, sizeof(sbuf), "mip %d/%d", m + 1, vc.mips);
                        progress->Heartbeat(sbuf);
                    }
                    int mw = std::max(1, vc.w >> m);
                    int mh = std::max(1, vc.h >> m);
                    int bx = std::max(1, (mw + 3) / 4);
                    int by = std::max(1, (mh + 3) / 4);
                    int tightPitch = bx * blockBytes;
                    int uploadPitch = tightPitch + vc.src_row_pitch_pad;

                    std::vector<uint8_t> tightBlocks = (!mipChain.empty() && (size_t)m < mipChain.size())
                        ? EncodeImageBCn(Dx12FmtToTexMode(vc.fmt), mipChain[m].rgba, mw, mh)
                        : Dx12EncodeBlocksForCase(vc.fmt, mw, mh);
                    std::vector<uint8_t> srcData;
                    const uint8_t* srcPtr = tightBlocks.data();
                    if (vc.src_row_pitch_pad > 0) {
                        srcData.assign((size_t)by * (size_t)uploadPitch, 0xAA);
                        for (int r = 0; r < by; r++) {
                            std::memcpy(srcData.data() + (size_t)r * uploadPitch,
                                        tightBlocks.data() + (size_t)r * tightPitch, (size_t)tightPitch);
                        }
                        srcPtr = srcData.data();
                        char pbuf[64];
                        std::snprintf(pbuf, sizeof(pbuf), "srcpitch=%d", uploadPitch);
                        appendNote(pbuf);
                    }
                    contentHash = Dx12Fnv1aUpdate(contentHash, tightBlocks.data(), tightBlocks.size());

                    if (curState != D3D12_RESOURCE_STATE_COPY_DEST) {
                        rt.BeginCmd();
                        AddTransitionBarrier(rt.cl, tex, curState, D3D12_RESOURCE_STATE_COPY_DEST);
                        rt.FlushAndWait();
                        curState = D3D12_RESOURCE_STATE_COPY_DEST;
                    }

                    UINT subres = (UINT)(m + layer * vc.mips);
                    if (!rt.UploadSubresource2DOrArray(tex, dxFmt, mw, mh, subres, srcPtr,
                                                       tightPitch, by, vc.src_row_pitch_pad, blockBytes)) {
                        extraReason = "upload_failed";
                        worstDelta = 1.0f;
                        break;
                    }
                    curState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    totalUploads++;

                    D3D12_SHADER_RESOURCE_VIEW_DESC srvd{};
                    srvd.Format = dxFmt;
                    srvd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    if (vc.layers > 1) {
                        srvd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                        srvd.Texture2DArray.MostDetailedMip = (UINT)m;
                        srvd.Texture2DArray.MipLevels = 1;
                        srvd.Texture2DArray.FirstArraySlice = (UINT)layer;
                        srvd.Texture2DArray.ArraySize = 1;
                    } else {
                        srvd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                        srvd.Texture2D.MostDetailedMip = (UINT)m;
                        srvd.Texture2D.MipLevels = 1;
                    }

                    std::vector<float> gpuRgba;
                    UINT smode = (vc.layers > 1) ? 1u : 0u;
                    if (!rt.RenderAndReadback(tex, srvd, smode, 0u, 0.0f, mw, mh,
                                              selectedRtFmt, !opt.quick, &gpuRgba)) {
                        extraReason = "readback_failed";
                        worstDelta = 1.0f;
                        break;
                    }

                    if (!opt.quick) {
                        RefImage ref;
                        DecodeReference(vc.fmt, tightBlocks.data(), tightBlocks.size(), mw, mh, tightPitch, &ref);
                        if (vc.srgb) LinearizeSrgb(&ref);

                        unsigned chans = Dx12CaseChannels(vc.fmt);
                        float rmn = 0, rmx = 0;
                        Dx12ComputeRawRange(gpuRgba.data(), mw, mh, chans, &rmn, &rmx);
                        globalRawMin = std::min(globalRawMin, rmn);
                        globalRawMax = std::max(globalRawMax, rmx);

                        SnormMode snMode = SNORM_NONE;
                        if (vc.fmt == FMT_BC4S || vc.fmt == FMT_BC5S) {
                            if (rmn >= -1e-4f && rmx <= 1.0f + 1e-4f) {
                                snMode = SNORM_REMAP_2U_MINUS_1;
                                appendNote("snorm_path=remap");
                            } else if (rmn >= -1.0f - 1e-4f && rmx <= 1.0f + 1e-4f && rmn < -1e-4f) {
                                snMode = SNORM_NONE;
                                appendNote("snorm_path=native");
                            } else {
                                extraReason = "snorm_range";
                                appendNote("snorm_path=invalid");
                                worstDelta = 9.9f;
                            }
                        }

                        if (extraReason.empty()) {
                            if (layer == 0 && m == 0) {
                                appendNote(FormatRgbaChecksumToken(ComputeRgbaChecksum(
                                    gpuRgba.data(), mw, mh, ref.snorm && snMode == SNORM_NONE)));
                            }
                            float mipDelta = 0.0f;
                            const bool isOddSize = ((mw % 4) != 0) || ((mh % 4) != 0);
                            if (isOddSize) {
                                SplitDelta sd = ComputeSplitDelta(gpuRgba.data(), mw, mh, mw * 4, ref, chans, snMode);
                                if (sd.interior_pixels > 0) {
                                    float intDelta = Dx12MaxDeltaAcrossChannels(sd.interior, chans);
                                    float edgeDelta = Dx12MaxDeltaAcrossChannels(sd.edge, chans);
                                    float edgeLim = OddEdgeRingThreshold(vc.fmt, mw, mh, vc.srgb);
                                    mipDelta = (edgeDelta > edgeLim) ? std::max(intDelta, edgeDelta) : intDelta;
                                    char ebuf[96];
                                    std::snprintf(ebuf, sizeof(ebuf), "int_delta=%.4f,edge_delta=%.4f,edge_px=%d",
                                                  intDelta, edgeDelta, sd.edge_pixels);
                                    appendNote(ebuf);
                                } else {
                                    mipDelta = Dx12MaxDeltaAcrossChannels(sd.full, chans);
                                }
                            } else {
                                Delta d = ComputeDelta(gpuRgba.data(), mw, mh, mw * 4, ref, chans, snMode);
                                mipDelta = Dx12MaxDeltaAcrossChannels(d, chans);
                            }
                            if (vc.mips > 1 && m >= 3) {
                                char mbuf[64];
                                std::snprintf(mbuf, sizeof(mbuf), "mip%d_delta=%.4f(info)", m, mipDelta);
                                appendNote(mbuf);
                            } else {
                                if (mipDelta > worstDelta) worstMip = m;
                                worstDelta = std::max(worstDelta, mipDelta);
                                if (mipDelta > row.limit) {
                                    maybeDumpRowPng(gpuRgba.data(), ref, mw, mh,
                                                    ref.snorm && snMode == SNORM_NONE, ref.snorm);
                                }
                            }
                        } else if (extraReason == "snorm_range") {
                            maybeDumpRowPng(gpuRgba.data(), ref, mw, mh, ref.snorm, ref.snorm);
                        }
                    }
                }
            }
        }

        tex->Release();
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
        row.ms = (int)(Dx12NowMs() - t0);
        recordRow(row, false);
    }

    if (!opt.quick && opt.sim.empty()) {
        if (FormatEnabled(opt, "BC1_RGB")) {
            ResultRow r{};
            r.case_name = "BC1_RGB";
            r.fmt = "BC1_RGB";
            r.vke = "BC1_RGB_UNORM_BLOCK";
            r.w = 256; r.h = 256; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.skipped = true;
            r.reason = "d3d12_maps_bc1_to_rgba";
            recordRow(r, false);
        }

        const float kBc6Vals[] = { 0.0f, 0.05f, 0.25f, 1.0f, 4.0f, 16.0f, 64.0f, 256.0f, 1024.0f };
        const float kBc6Neg[]  = { -1.0f, -16.0f, -256.0f };
        auto runBc6Case = [&](bool isSigned, float val) {
            Fmt fmt = isSigned ? FMT_BC6HS : FMT_BC6HU;
            char cname[64];
            std::snprintf(cname, sizeof(cname), "%s_%.2f", isSigned ? "BC6H_SF16" : "BC6H_UF16", val);
            if (!FormatEnabled(opt, cname) && !FormatEnabled(opt, isSigned ? "BC6H_SF16" : "BC6H_UF16")) return;
            if (progress) progress->BeginCase(cname, DIAG_BC6H);

            ResultRow r{};
            r.case_name = cname;
            r.fmt = isSigned ? "BC6H_SF16" : "BC6H_UF16";
            r.vke = isSigned ? "BC6H_SFLOAT_BLOCK" : "BC6H_UFLOAT_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "blockconst";
            r.note = "block_average";
            r.limit = std::max(1.0f / 1024.0f, 0.05f * std::max(std::fabs(val), 1.0f));

            double t0 = Dx12NowMs();
            DXGI_FORMAT dxFmt = Dx12MapFormat(fmt, false);
            bool bc6Cap = CheckDx12Format(rt.dev, dxFmt);
            if (!bc6Cap && !opt.force_bc) {
                r.skipped = true; r.reason = "format_unsupported";
                recordRow(r, true);
                return;
            }
            if (!bc6Cap) {
                r.forced = true;
                r.note = "block_average,forced_cap_bypass";
            }

            auto blk = MakeConstantBc6hBlock(val, isSigned);
            std::vector<uint8_t> blocks(16u * 16u * 16u);
            for (int i = 0; i < 256; i++) std::memcpy(&blocks[(size_t)i * 16], blk.data(), 16);
            contentHash = Dx12Fnv1aStr(contentHash, cname);
            contentHash = Dx12Fnv1aUpdate(contentHash, blocks.data(), blocks.size());

            D3D12_RESOURCE_DESC td{};
            td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            td.Width = 64; td.Height = 64; td.DepthOrArraySize = 1; td.MipLevels = 1;
            td.Format = dxFmt; td.SampleDesc.Count = 1;
            ID3D12Resource* tex = nullptr;
            if (FAILED(rt.dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &td,
                                                       D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                       __uuidof(ID3D12Resource), (void**)&tex))) {
                r.reason = "create_failed"; r.max_delta = 1.0f;
                recordRow(r, false);
                return;
            }
            if (rt.UploadSubresource2DOrArray(tex, dxFmt, 64, 64, 0, blocks.data(), 16 * 16, 16, 0, 16)) {
                totalUploads++;
                D3D12_SHADER_RESOURCE_VIEW_DESC srvd{};
                srvd.Format = dxFmt;
                srvd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvd.Texture2D.MipLevels = 1;
                std::vector<float> gpuRgba;
                if (rt.RenderAndReadback(tex, srvd, 0u, 0u, 0.0f, 64, 64, selectedBc6RtFmt, true, &gpuRgba)) {
                    RefImage ref;
                    DecodeReference(fmt, blocks.data(), blocks.size(), 64, 64, 16 * 16, &ref);
                    Dx12ComputeRawRange(gpuRgba.data(), 64, 64, ChannelsRGB(), &r.raw_min, &r.raw_max);
                    Delta d = ComputeDelta(gpuRgba.data(), 64, 64, 64 * 4, ref, ChannelsRGB(), SNORM_NONE);
                    r.max_delta = Dx12MaxDeltaAcrossChannels(d, ChannelsRGB());
                    r.note += std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 64, 64, false));
                    if (opt.dump_png && r.max_delta > r.limit) {
                        CreateDirectoryA("BCnBench_Dumps", nullptr);
                        std::string prefix = WriteFailPngPair(
                            "dx12", VariantArchTag(), r.case_name,
                            gpuRgba.data(), ref.rgba.data(), 64, 64, false, false);
                        if (!prefix.empty()) r.note += std::string(",dump=") + prefix;
                    }
                } else {
                    r.reason = "readback_failed"; r.max_delta = 1.0f;
                }
            } else {
                r.reason = "upload_failed"; r.max_delta = 1.0f;
            }
            tex->Release();
            r.ms = (int)(Dx12NowMs() - t0);
            recordRow(r, false);
        };
        for (float v : kBc6Vals) { runBc6Case(false, v); runBc6Case(true, v); }
        for (float v : kBc6Neg)  { runBc6Case(true, v); }

        if (FormatEnabled(opt, "viewformat_dual")) {
            if (progress) progress->BeginCase("viewformat_dual", DIAG_BC1);
            ResultRow r{};
            r.case_name = "viewformat_dual";
            r.fmt = "BC1_TYPELESS";
            r.vke = "BC1_RGBA_UNORM_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC1, 64, 64, false);
            double t0 = Dx12NowMs();

            auto blocks = Dx12EncodeBlocksForCase(FMT_BC1, 64, 64);
            D3D12_RESOURCE_DESC td{};
            td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            td.Width = 64; td.Height = 64; td.DepthOrArraySize = 1; td.MipLevels = 1;
            td.Format = DXGI_FORMAT_BC1_TYPELESS; td.SampleDesc.Count = 1;
            ID3D12Resource* tex = nullptr;
            bool unormOk = false, srgbOk = false;
            if (SUCCEEDED(rt.dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &td,
                                                          D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                          __uuidof(ID3D12Resource), (void**)&tex))) {
                if (rt.UploadSubresource2DOrArray(tex, DXGI_FORMAT_BC1_TYPELESS, 64, 64, 0,
                                                  blocks.data(), 16 * 8, 16, 0, 8)) {
                    totalUploads++;
                    D3D12_SHADER_RESOURCE_VIEW_DESC sdU{}, sdS{};
                    sdU.Format = DXGI_FORMAT_BC1_UNORM;
                    sdU.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    sdU.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    sdU.Texture2D.MipLevels = 1;
                    sdS = sdU;
                    sdS.Format = DXGI_FORMAT_BC1_UNORM_SRGB;

                    std::vector<float> gpuU, gpuS;
                    std::string dumpNote;
                    if (rt.RenderAndReadback(tex, sdU, 0u, 0u, 0.0f, 64, 64, selectedRtFmt, true, &gpuU)) {
                        RefImage ref;
                        DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &ref);
                        Dx12ComputeRawRange(gpuU.data(), 64, 64, ChannelsRGB(), &r.raw_min, &r.raw_max);
                        Delta d = ComputeDelta(gpuU.data(), 64, 64, 64 * 4, ref, ChannelsRGB(), SNORM_NONE);
                        r.max_delta = Dx12MaxDeltaAcrossChannels(d, ChannelsRGB());
                        unormOk = (r.max_delta <= r.limit);
                        dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuU.data(), 64, 64, false));
                        if (!unormOk && opt.dump_png) {
                            CreateDirectoryA("BCnBench_Dumps", nullptr);
                            std::string prefix = WriteFailPngPair(
                                "dx12", VariantArchTag(), r.case_name,
                                gpuU.data(), ref.rgba.data(), 64, 64, false, false);
                            if (!prefix.empty()) dumpNote += std::string(",dump=") + prefix;
                        }
                    }
                    srgbOk = rt.RenderAndReadback(tex, sdS, 0u, 0u, 0.0f, 64, 64, selectedRtFmt, true, &gpuS);
                    tex->Release();
                    if (!unormOk) { r.reason = "srv_unorm_err"; r.max_delta = std::max(r.max_delta, 1.0f); }
                    char nbuf[256];
                    std::snprintf(nbuf, sizeof(nbuf), "srv_unorm=%s,srv_srgb=%s%s",
                                  unormOk ? "ok" : "err", srgbOk ? "ok" : "err", dumpNote.c_str());
                    r.note = nbuf;
                } else {
                    tex->Release();
                    r.reason = "srv_unorm_err"; r.max_delta = 1.0f;
                    r.note = "srv_unorm=err,srv_srgb=err";
                }
            } else {
                r.reason = "srv_unorm_err"; r.max_delta = 1.0f;
                r.note = "srv_unorm=err,srv_srgb=err";
            }
            r.ms = (int)(Dx12NowMs() - t0);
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
            double t0 = Dx12NowMs();

            auto blocks = Dx12EncodeBlocksForCase(FMT_BC1, 64, 64);
            RefImage linRef;
            DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &linRef);
            LinearizeSrgb(&linRef);

            std::vector<float> lastGpuSrgb;
            auto sampleOnce = [&](DXGI_FORMAT fmt, float* deltaOut, float* rmn, float* rmx,
                                  std::vector<float>* outImg) -> bool {
                D3D12_RESOURCE_DESC td{};
                td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                td.Width = 64; td.Height = 64; td.DepthOrArraySize = 1; td.MipLevels = 1;
                td.Format = fmt; td.SampleDesc.Count = 1;
                ID3D12Resource* tex = nullptr;
                if (FAILED(rt.dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &td,
                                                           D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                           __uuidof(ID3D12Resource), (void**)&tex))) return false;
                bool ok = false;
                if (rt.UploadSubresource2DOrArray(tex, fmt, 64, 64, 0, blocks.data(), 16 * 8, 16, 0, 8)) {
                    totalUploads++;
                    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
                    sd.Format = fmt; sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    sd.Texture2D.MipLevels = 1;
                    std::vector<float> gpuRgba;
                    if (rt.RenderAndReadback(tex, sd, 0u, 0u, 0.0f, 64, 64, selectedRtFmt, true, &gpuRgba)) {
                        Dx12ComputeRawRange(gpuRgba.data(), 64, 64, ChannelsRGB(), rmn, rmx);
                        Delta d = ComputeDelta(gpuRgba.data(), 64, 64, 64 * 4, linRef, ChannelsRGB(), SNORM_NONE);
                        *deltaOut = Dx12MaxDeltaAcrossChannels(d, ChannelsRGB());
                        if (outImg) *outImg = std::move(gpuRgba);
                        ok = true;
                    }
                }
                tex->Release();
                return ok;
            };

            float dU = 1.0f, dS = 1.0f, mn = 0.0f, mx = 0.0f;
            bool uOk = sampleOnce(DXGI_FORMAT_BC1_UNORM, &dU, &mn, &mx, nullptr);
            bool sOk = sampleOnce(DXGI_FORMAT_BC1_UNORM_SRGB, &dS, &r.raw_min, &r.raw_max, &lastGpuSrgb);
            r.max_delta = (uOk && sOk) ? dS : 1.0f;
            if (!uOk || !sOk) r.reason = "readback_failed";
            std::string dumpNote;
            if (uOk && sOk && !lastGpuSrgb.empty()) {
                dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(lastGpuSrgb.data(), 64, 64, false));
                if (opt.dump_png && r.max_delta > r.limit) {
                    CreateDirectoryA("BCnBench_Dumps", nullptr);
                    std::string prefix = WriteFailPngPair(
                        "dx12", VariantArchTag(), r.case_name,
                        lastGpuSrgb.data(), linRef.rgba.data(), 64, 64, false, false);
                    if (!prefix.empty()) dumpNote += std::string(",dump=") + prefix;
                }
            }
            char nbuf[256];
            std::snprintf(nbuf, sizeof(nbuf), "unorm_delta=%.4f,srgb_delta=%.4f%s", dU, dS, dumpNote.c_str());
            r.note = nbuf;
            r.ms = (int)(Dx12NowMs() - t0);
            recordRow(r, false);
        }

        if (FormatEnabled(opt, "lifecycle")) {
            if (progress) progress->BeginCase("lifecycle", DIAG_BC7, "alloc 0/200");
            ResultRow r{};
            r.case_name = "lifecycle";
            r.fmt = "BC7_UNORM";
            r.vke = "BC7_UNORM_BLOCK";
            r.w = 1024; r.h = 1024; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC7, 1024, 1024, false);
            double t0 = Dx12NowMs();

            int created = 0, released = 0;
            auto smallBlocks = Dx12EncodeBlocksForCase(FMT_BC1, 16, 16);
            for (int i = 0; i < 200; i++) {
                if (progress && (i % 25) == 0) {
                    char sbuf[32];
                    std::snprintf(sbuf, sizeof(sbuf), "alloc %d/200", i + 1);
                    progress->Heartbeat(sbuf);
                }
                D3D12_RESOURCE_DESC td{};
                td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                td.Width = 16; td.Height = 16; td.DepthOrArraySize = 1; td.MipLevels = 1;
                td.Format = DXGI_FORMAT_BC1_UNORM; td.SampleDesc.Count = 1;
                ID3D12Resource* st = nullptr;
                if (SUCCEEDED(rt.dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &td,
                                                              D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                              __uuidof(ID3D12Resource), (void**)&st))) {
                    created++;
                    if (rt.UploadSubresource2DOrArray(st, DXGI_FORMAT_BC1_UNORM, 16, 16, 0,
                                                      smallBlocks.data(), 4 * 8, 4, 0, 8)) totalUploads++;
                    st->Release();
                    released++;
                }
            }

            auto bigBlocks = Dx12EncodeBlocksForCase(FMT_BC7, 1024, 1024);
            D3D12_RESOURCE_DESC btd{};
            btd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            btd.Width = 1024; btd.Height = 1024; btd.DepthOrArraySize = 1; btd.MipLevels = 1;
            btd.Format = DXGI_FORMAT_BC7_UNORM; btd.SampleDesc.Count = 1;
            ID3D12Resource* bigTex = nullptr;
            std::string dumpNote;
            if (SUCCEEDED(rt.dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &btd,
                                                          D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                          __uuidof(ID3D12Resource), (void**)&bigTex))) {
                if (rt.UploadSubresource2DOrArray(bigTex, DXGI_FORMAT_BC7_UNORM, 1024, 1024, 0,
                                                  bigBlocks.data(), 256 * 16, 256, 0, 16)) {
                    totalUploads++;
                    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
                    sd.Format = DXGI_FORMAT_BC7_UNORM;
                    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    sd.Texture2D.MipLevels = 1;
                    std::vector<float> gpuRgba;
                    if (rt.RenderAndReadback(bigTex, sd, 0u, 0u, 0.0f, 1024, 1024, selectedRtFmt, true, &gpuRgba)) {
                        RefImage ref;
                        DecodeReference(FMT_BC7, bigBlocks.data(), bigBlocks.size(), 1024, 1024, 256 * 16, &ref);
                        Dx12ComputeRawRange(gpuRgba.data(), 1024, 1024, ChannelsRGBA(), &r.raw_min, &r.raw_max);
                        Delta d = ComputeDelta(gpuRgba.data(), 1024, 1024, 1024 * 4, ref, ChannelsRGBA(), SNORM_NONE);
                        r.max_delta = Dx12MaxDeltaAcrossChannels(d, ChannelsRGBA());
                        dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 1024, 1024, false));
                        if (opt.dump_png && r.max_delta > r.limit) {
                            CreateDirectoryA("BCnBench_Dumps", nullptr);
                            std::string prefix = WriteFailPngPair(
                                "dx12", VariantArchTag(), r.case_name,
                                gpuRgba.data(), ref.rgba.data(), 1024, 1024, false, false);
                            if (!prefix.empty()) dumpNote += std::string(",dump=") + prefix;
                        }
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                } else {
                    r.reason = "upload_failed"; r.max_delta = 1.0f;
                }
                bigTex->Release();
            } else {
                r.reason = "create_failed"; r.max_delta = 1.0f;
            }
            char nbuf[256];
            std::snprintf(nbuf, sizeof(nbuf), "created=%d,released=%d%s", created, released, dumpNote.c_str());
            r.note = nbuf;
            r.ms = (int)(Dx12NowMs() - t0);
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
            double t0 = Dx12NowMs();

            auto blocks = Dx12EncodeBlocksForCase(FMT_BC1, 64, 64);
            D3D12_RESOURCE_DESC td{};
            td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            td.Width = 64; td.Height = 64; td.DepthOrArraySize = 1; td.MipLevels = 1;
            td.Format = DXGI_FORMAT_BC1_UNORM; td.SampleDesc.Count = 1;
            ID3D12Resource* texA = nullptr;
            ID3D12Resource* texB = nullptr;
            if (SUCCEEDED(rt.dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &td,
                                                          D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                          __uuidof(ID3D12Resource), (void**)&texA)) &&
                SUCCEEDED(rt.dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &td,
                                                          D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                          __uuidof(ID3D12Resource), (void**)&texB))) {
                if (rt.UploadSubresource2DOrArray(texA, DXGI_FORMAT_BC1_UNORM, 64, 64, 0,
                                                  blocks.data(), 16 * 8, 16, 0, 8)) {
                    totalUploads++;
                    rt.BeginCmd();
                    AddTransitionBarrier(rt.cl, texA, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION dstLoc{ texB, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    D3D12_TEXTURE_COPY_LOCATION srcLoc{ texA, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
                    rt.cl->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
                    AddTransitionBarrier(rt.cl, texB, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    rt.FlushAndWait();

                    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
                    sd.Format = DXGI_FORMAT_BC1_UNORM;
                    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    sd.Texture2D.MipLevels = 1;
                    std::vector<float> gpuRgba;
                    if (rt.RenderAndReadback(texB, sd, 0u, 0u, 0.0f, 64, 64, selectedRtFmt, true, &gpuRgba)) {
                        RefImage ref;
                        DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &ref);
                        Dx12ComputeRawRange(gpuRgba.data(), 64, 64, ChannelsRGB(), &r.raw_min, &r.raw_max);
                        Delta d = ComputeDelta(gpuRgba.data(), 64, 64, 64 * 4, ref, ChannelsRGB(), SNORM_NONE);
                        r.max_delta = Dx12MaxDeltaAcrossChannels(d, ChannelsRGB());
                        r.note = FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 64, 64, false));
                        if (opt.dump_png && r.max_delta > r.limit) {
                            CreateDirectoryA("BCnBench_Dumps", nullptr);
                            std::string prefix = WriteFailPngPair(
                                "dx12", VariantArchTag(), r.case_name,
                                gpuRgba.data(), ref.rgba.data(), 64, 64, false, false);
                            if (!prefix.empty()) r.note += std::string(",dump=") + prefix;
                        }
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                } else {
                    r.reason = "upload_failed"; r.max_delta = 1.0f;
                }
            } else {
                r.reason = "create_failed"; r.max_delta = 1.0f;
            }
            if (texA) texA->Release();
            if (texB) texB->Release();
            r.ms = (int)(Dx12NowMs() - t0);
            recordRow(r, false);
        }

        if (FormatEnabled(opt, "capability")) {
            if (progress) progress->BeginCase("capability", -1);
            struct Cap12 { const char* name; DXGI_FORMAT dx; };
            const Cap12 kCaps[14] = {
                { "BC1_UNORM",     DXGI_FORMAT_BC1_UNORM },
                { "BC1_SRGB",      DXGI_FORMAT_BC1_UNORM_SRGB },
                { "BC2_UNORM",     DXGI_FORMAT_BC2_UNORM },
                { "BC2_SRGB",      DXGI_FORMAT_BC2_UNORM_SRGB },
                { "BC3_UNORM",     DXGI_FORMAT_BC3_UNORM },
                { "BC3_SRGB",      DXGI_FORMAT_BC3_UNORM_SRGB },
                { "BC4_UNORM",     DXGI_FORMAT_BC4_UNORM },
                { "BC4_SNORM",     DXGI_FORMAT_BC4_SNORM },
                { "BC5_UNORM",     DXGI_FORMAT_BC5_UNORM },
                { "BC5_SNORM",     DXGI_FORMAT_BC5_SNORM },
                { "BC6H_UF16",     DXGI_FORMAT_BC6H_UF16 },
                { "BC6H_SF16",     DXGI_FORMAT_BC6H_SF16 },
                { "BC7_UNORM",     DXGI_FORMAT_BC7_UNORM },
                { "BC7_SRGB",      DXGI_FORMAT_BC7_UNORM_SRGB },
            };
            int unsupported = 0;
            for (const auto& cf : kCaps) {
                D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{};
                fs.Format = cf.dx;
                HRESULT hr = rt.dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs));
                bool ok = SUCCEEDED(hr) &&
                          (fs.Support1 & D3D12_FORMAT_SUPPORT1_TEXTURE2D) &&
                          (fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE);
                if (!ok) unsupported++;
                char cbuf[128];
                std::snprintf(cbuf, sizeof(cbuf), "CAP fmt=%s sup=0x%x", cf.name, (unsigned)fs.Support1);
                emitLine(cbuf);
            }
            ResultRow r{};
            r.case_name = "capability";
            r.fmt = "ALL_14";
            r.vke = "CHECK_FORMAT_SUPPORT";
            r.w = 1; r.h = 1; r.mips = 1; r.layers = 1;
            r.mode = "cap";
            if (unsupported > 0) {
                r.skipped = true; r.reason = "required_format_unsupported";
                recordRow(r, true);
            } else {
                r.note = "14_of_14_ok";
                recordRow(r, false);
            }
        }
    }

    // DX12 Real-Game Workload Simulation Suite (Phases 0-10)
    if (progress) progress->BeginCase("vkd3d_sim", -1, opt.sim.empty() ? "phases" : opt.sim);
    totalUploads += RunDx12SimulationPhases(
        rt.dev,
        ldr.serializeRootSig,
        ldr.compile,
        ldr.hD3d12Mod,
        opt,
        probe,
        recordRow,
        /*runPhase0Row=*/true,
        /*runPhases1To7=*/(!opt.quick || !opt.sim.empty()),
        /*runPhase8Probes=*/true,
        progress,
        [&](const std::string& s) { emitLine(s); });

    RunDx12CourtyardValidation(ldr, rt.dev, opt, &contentHash, &totalUploads, recordRow, progress);

    char metaBuf[128];
    std::snprintf(metaBuf, sizeof(metaBuf), "# content=fnv1a:%08x uploads=%d", (unsigned)contentHash, totalUploads);
    emitLine(metaBuf);
    emitLine(FormatEngageResultComment("dx12", CollectDxvkEngageInfo(API_DX12)));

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
    return exitCode;
}

// =========================================================================
// Direct3D 12 Interactive 3D Benchmark (targets child renderHwnd only)
// =========================================================================

static const char* kDx12CubeHlsl = R"(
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

struct Dx12CubeVert {
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;
    float u, v;
};

struct Dx12FrameCB {
    float mvp[16];
    float model[16];
    float lightDirMode[4];
};

static const char* kDx12CourtyardShadowHlsl = R"(
cbuffer ShadowObjCB : register(b1) {
    float4x4 mvp;
    float4x4 model;
    float4x4 lightMvp;
    float4 matParam;
    float4 tintEmissive;
};

float4 ShadowVSMain(float3 pos : POSITION) : SV_POSITION {
    return mul(float4(pos, 1.0f), lightMvp);
}
)";

static const char* kDx12CourtyardHlsl = R"(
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

struct Dx12SceneCBData {
    float camPosFog[4];
    float sunDir[4];
    float sunCol[4];
    float pt0Pos[4];
    float pt0Col[4];
    float pt1Pos[4];
    float pt1Col[4];
    float fogCol[4];
};

struct Dx12ObjCBData {
    float mvp[16];
    float model[16];
    float lightMvp[16];
    float matParam[4];
    float tintEmissive[4];
};

// Local IDXGIFactory5 ABI wrapper for tearing probe without requiring dxgi1_5.h in older MinGW
struct BcnIDXGIFactory5 : public IDXGIFactory4 {
    virtual HRESULT STDMETHODCALLTYPE CheckFeatureSupport(
        UINT Feature, void* pFeatureSupportData, UINT FeatureSupportDataSize) = 0;
};
static const GUID kIidIDXGIFactory5 = { 0x7632e1f5u, 0xee65u, 0x4dcau, { 0x87u, 0xfdu, 0x84u, 0xcdu, 0x75u, 0xf8u, 0x83u, 0x8du } };
static constexpr UINT kDxgiFlagAllowTearing = 2048u;
static constexpr UINT kDxgiPresentAllowTearing = 0x00000200u;

static constexpr int kDx12BackBuffers = 2;
static constexpr int kDx12ShadowSize = 1024;
static constexpr int kDx12MaxObjPerFrame = 96;
static constexpr int kDx12ShadowSrvSlot = MAT_COUNT * MODE_INTERACTIVE_COUNT * 2; // slot 40

struct Dx12BenchImpl {
    IDXGIFactory4* fac = nullptr;
    ID3D12Device* dev = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    IDXGISwapChain3* sc = nullptr;
    ID3D12DescriptorHeap* rtvHeap = nullptr;
    ID3D12DescriptorHeap* dsvHeap = nullptr;
    ID3D12DescriptorHeap* srvHeap = nullptr;
    UINT rtvInc = 0;
    UINT dsvInc = 0;
    UINT srvInc = 0;
    ID3D12Resource* backBufs[kDx12BackBuffers]{};
    ID3D12Resource* depthBuf = nullptr;
    ID3D12Resource* shadowBuf = nullptr;
    ID3D12CommandAllocator* allocs[kDx12BackBuffers]{};
    ID3D12GraphicsCommandList* cl = nullptr;
    ID3D12RootSignature* rootSig = nullptr;
    ID3D12PipelineState* pso = nullptr;
    ID3D12PipelineState* shadowPso = nullptr;
    ID3D12Resource* vb = nullptr;
    ID3D12Resource* ib = nullptr;
    ID3D12Resource* cbBuf = nullptr;
    ID3D12Resource* objCbBuf = nullptr;
    uint8_t* cbMapped = nullptr;
    uint8_t* objCbMapped = nullptr;
    D3D12_VERTEX_BUFFER_VIEW vbv{};
    D3D12_INDEX_BUFFER_VIEW ibv{};

    ID3D12Fence* fence = nullptr;
    HANDLE fenceEvent = nullptr;
    UINT64 fenceVals[kDx12BackBuffers]{};
    UINT64 nextFenceVal = 1;

    // Classic Cube textures
    ID3D12Resource* texs[MODE_INTERACTIVE_COUNT]{};
    DXGI_FORMAT texFmts[MODE_INTERACTIVE_COUNT]{};
    size_t vram[MODE_INTERACTIVE_COUNT]{};

    // Temple Courtyard textures (4 materials x 5 modes)
    ID3D12Resource* ctDiff[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    ID3D12Resource* ctNorm[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    DXGI_FORMAT ctDiffFmts[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    DXGI_FORMAT ctNormFmts[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    size_t ctDiffVram[MODE_INTERACTIVE_COUNT]{};
    size_t ctNormVram[MODE_INTERACTIVE_COUNT]{};

    CourtyardMeshBundle courtyardMesh;
    std::vector<SceneDrawBatch> courtyardDraws;
    CourtyardLights courtyardLights{};

    BenchScene scene = SCENE_CUBE;
    int presentInterval = 0;
    bool allowTearing = false;
    uint32_t texSeed = kDefaultTexSeed;
    std::string shaderModelLabel = "SM5.0";
    int drawCallsPerFrame = 1;
    int triangleCount = 12;

    int width = 1;
    int height = 1;

    void WaitForGpu() {
        if (!queue || !fence || !fenceEvent) return;
        UINT64 v = nextFenceVal++;
        if (SUCCEEDED(queue->Signal(fence, v))) {
            if (fence->GetCompletedValue() < v) {
                fence->SetEventOnCompletion(v, fenceEvent);
                WaitForSingleObject(fenceEvent, INFINITE);
            }
        }
    }

    void CreateBackAndDepth(int w, int h) {
        D3D12_CPU_DESCRIPTOR_HANDLE rtvH = rtvHeap->GetCPUDescriptorHandleForHeapStart();
        for (int i = 0; i < kDx12BackBuffers; i++) {
            if (SUCCEEDED(sc->GetBuffer((UINT)i, __uuidof(ID3D12Resource), (void**)&backBufs[i]))) {
                dev->CreateRenderTargetView(backBufs[i], nullptr, rtvH);
            }
            rtvH.ptr += rtvInc;
        }

        D3D12_HEAP_PROPERTIES dh = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
        D3D12_RESOURCE_DESC dd{};
        dd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        dd.Width = (UINT64)w;
        dd.Height = (UINT)h;
        dd.DepthOrArraySize = 1;
        dd.MipLevels = 1;
        dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dd.SampleDesc.Count = 1;
        dd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE cv{};
        cv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        cv.DepthStencil.Depth = 1.0f;
        if (SUCCEEDED(dev->CreateCommittedResource(&dh, D3D12_HEAP_FLAG_NONE, &dd,
                                                   D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv,
                                                   __uuidof(ID3D12Resource), (void**)&depthBuf))) {
            dev->CreateDepthStencilView(depthBuf, nullptr, dsvHeap->GetCPUDescriptorHandleForHeapStart());
        }
    }
};

static void RecordDx12CubeCommands(Dx12BenchImpl* m, UINT cbSlot, float angle, TexMode activeMode,
                                   ID3D12Resource* targetRt, D3D12_RESOURCE_STATES startState, D3D12_RESOURCE_STATES endState,
                                   D3D12_CPU_DESCRIPTOR_HANDLE rtvH, D3D12_CPU_DESCRIPTOR_HANDLE dsvH) {
    float rx[16], ry[16], model[16], view[16], proj[16], mv[16], mvp[16];
    MatRotX(0.42f, rx);
    MatRotY(angle, ry);
    MatMul(ry, rx, model);
    MatTrans(0.0f, 0.0f, 3.6f, view);
    MatPerspLH(0.85f, (float)m->width / (float)std::max(1, m->height), 0.1f, 100.0f, proj);
    MatMul(model, view, mv);
    MatMul(mv, proj, mvp);

    Dx12FrameCB cb{};
    MatTranspose(mvp, cb.mvp);
    MatTranspose(model, cb.model);
    cb.lightDirMode[0] = 0.6f; cb.lightDirMode[1] = 0.8f; cb.lightDirMode[2] = -0.6f;
    cb.lightDirMode[3] = (activeMode == MODE_BC5) ? 1.0f : 0.0f;
    std::memcpy(m->cbMapped + cbSlot * 256u, &cb, sizeof(cb));

    D3D12_VIEWPORT vp{ 0.0f, 0.0f, (float)m->width, (float)m->height, 0.0f, 1.0f };
    D3D12_RECT sc{ 0, 0, m->width, m->height };
    m->cl->RSSetViewports(1, &vp);
    m->cl->RSSetScissorRects(1, &sc);

    if (startState != D3D12_RESOURCE_STATE_RENDER_TARGET) {
        AddTransitionBarrier(m->cl, targetRt, startState, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }

    m->cl->OMSetRenderTargets(1, &rtvH, FALSE, &dsvH);
    const float clearCol[4] = { 0.043f, 0.055f, 0.078f, 1.0f };
    m->cl->ClearRenderTargetView(rtvH, clearCol, 0, nullptr);
    m->cl->ClearDepthStencilView(dsvH, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

    m->cl->SetGraphicsRootSignature(m->rootSig);
    ID3D12DescriptorHeap* heaps[] = { m->srvHeap };
    m->cl->SetDescriptorHeaps(1, heaps);
    m->cl->SetGraphicsRootConstantBufferView(0, m->cbBuf->GetGPUVirtualAddress() + (UINT64)cbSlot * 256u);

    int slotIdx = (activeMode >= 0 && activeMode < MODE_INTERACTIVE_COUNT) ? (int)activeMode : 0;
    D3D12_GPU_DESCRIPTOR_HANDLE srvGpu = m->srvHeap->GetGPUDescriptorHandleForHeapStart();
    srvGpu.ptr += (UINT64)(slotIdx * 2) * m->srvInc;
    m->cl->SetGraphicsRootDescriptorTable(1, srvGpu);

    m->cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m->cl->IASetVertexBuffers(0, 1, &m->vbv);
    m->cl->IASetIndexBuffer(&m->ibv);
    m->cl->DrawIndexedInstanced(36, 1, 0, 0, 0);

    if (endState != D3D12_RESOURCE_STATE_RENDER_TARGET) {
        AddTransitionBarrier(m->cl, targetRt, D3D12_RESOURCE_STATE_RENDER_TARGET, endState);
    }
}

static void RecordDx12CourtyardCommands(Dx12BenchImpl* m, UINT frameSlot, float sceneTimeSec, TexMode activeMode,
                                        ID3D12Resource* targetRt, D3D12_RESOURCE_STATES startState, D3D12_RESOURCE_STATES endState,
                                        D3D12_CPU_DESCRIPTOR_HANDLE rtvH, D3D12_CPU_DESCRIPTOR_HANDLE dsvH) {
    BuildCourtyardDrawList(m->courtyardMesh, sceneTimeSec, m->courtyardDraws, m->courtyardLights);

    float eye[3], tgt[3], up[3];
    EvaluateCourtyardCamera(sceneTimeSec, eye, tgt, up);

    float view[16], proj[16], vpMat[16];
    MatLookAtLH({ eye[0], eye[1], eye[2] }, { tgt[0], tgt[1], tgt[2] }, { up[0], up[1], up[2] }, view);
    MatPerspLH(0.82f, (float)m->width / (float)std::max(1, m->height), 0.15f, 90.0f, proj);
    MatMul(view, proj, vpMat);

    Vec3 sunDir = V3Norm({ m->courtyardLights.sunDir[0], m->courtyardLights.sunDir[1], m->courtyardLights.sunDir[2] });
    Vec3 lightEye = V3Scale(sunDir, 20.0f);
    float lightView[16], lightProj[16], lightVP[16];
    MatLookAtLH(lightEye, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, lightView);
    MatOrthoLH(22.0f, 22.0f, 1.0f, 45.0f, lightProj);
    MatMul(lightView, lightProj, lightVP);

    Dx12SceneCBData scb{};
    scb.camPosFog[0] = eye[0]; scb.camPosFog[1] = eye[1]; scb.camPosFog[2] = eye[2]; scb.camPosFog[3] = m->courtyardLights.fogDensity;
    scb.sunDir[0] = m->courtyardLights.sunDir[0]; scb.sunDir[1] = m->courtyardLights.sunDir[1]; scb.sunDir[2] = m->courtyardLights.sunDir[2];
    scb.sunCol[0] = m->courtyardLights.sunColor[0]; scb.sunCol[1] = m->courtyardLights.sunColor[1]; scb.sunCol[2] = m->courtyardLights.sunColor[2];
    scb.pt0Pos[0] = m->courtyardLights.pt0Pos[0]; scb.pt0Pos[1] = m->courtyardLights.pt0Pos[1]; scb.pt0Pos[2] = m->courtyardLights.pt0Pos[2];
    scb.pt0Col[0] = m->courtyardLights.pt0Color[0]; scb.pt0Col[1] = m->courtyardLights.pt0Color[1]; scb.pt0Col[2] = m->courtyardLights.pt0Color[2];
    scb.pt1Pos[0] = m->courtyardLights.pt1Pos[0]; scb.pt1Pos[1] = m->courtyardLights.pt1Pos[1]; scb.pt1Pos[2] = m->courtyardLights.pt1Pos[2];
    scb.pt1Col[0] = m->courtyardLights.pt1Color[0]; scb.pt1Col[1] = m->courtyardLights.pt1Color[1]; scb.pt1Col[2] = m->courtyardLights.pt1Color[2];
    scb.fogCol[0] = m->courtyardLights.fogColor[0]; scb.fogCol[1] = m->courtyardLights.fogColor[1]; scb.fogCol[2] = m->courtyardLights.fogColor[2];
    std::memcpy(m->cbMapped + frameSlot * 256u, &scb, sizeof(scb));

    const size_t drawCnt = std::min(m->courtyardDraws.size(), (size_t)kDx12MaxObjPerFrame);
    const D3D12_GPU_VIRTUAL_ADDRESS objBaseGpu = m->objCbBuf->GetGPUVirtualAddress() + (UINT64)(frameSlot * kDx12MaxObjPerFrame) * 256u;
    uint8_t* objBaseCpu = m->objCbMapped + (size_t)(frameSlot * kDx12MaxObjPerFrame) * 256u;
    const bool hasShadow = (m->shadowBuf != nullptr && m->shadowPso != nullptr);

    for (size_t i = 0; i < drawCnt; i++) {
        const auto& d = m->courtyardDraws[i];
        float mvp[16], lmvp[16];
        MatMul(d.model, vpMat, mvp);
        MatMul(d.model, lightVP, lmvp);
        Dx12ObjCBData ocb{};
        MatTranspose(mvp, ocb.mvp);
        MatTranspose(d.model, ocb.model);
        MatTranspose(lmvp, ocb.lightMvp);
        ocb.matParam[0] = d.roughness;
        ocb.matParam[1] = d.metallic;
        ocb.matParam[2] = (float)kDx12ShadowSize;
        ocb.matParam[3] = hasShadow ? 1.0f : 0.0f;
        ocb.tintEmissive[0] = d.tint[0];
        ocb.tintEmissive[1] = d.tint[1];
        ocb.tintEmissive[2] = d.tint[2];
        ocb.tintEmissive[3] = d.emissive;
        std::memcpy(objBaseCpu + i * 256u, &ocb, sizeof(ocb));
    }

    m->cl->SetGraphicsRootSignature(m->rootSig);
    ID3D12DescriptorHeap* heaps[] = { m->srvHeap };
    m->cl->SetDescriptorHeaps(1, heaps);
    m->cl->SetGraphicsRootConstantBufferView(0, m->cbBuf->GetGPUVirtualAddress() + (UINT64)frameSlot * 256u);
    m->cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m->cl->IASetVertexBuffers(0, 1, &m->vbv);
    m->cl->IASetIndexBuffer(&m->ibv);

    // 1. Shadow Depth Pass
    if (hasShadow) {
        AddTransitionBarrier(m->cl, m->shadowBuf, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        D3D12_CPU_DESCRIPTOR_HANDLE shDsv = m->dsvHeap->GetCPUDescriptorHandleForHeapStart();
        shDsv.ptr += m->dsvInc;
        D3D12_VIEWPORT svp{ 0.0f, 0.0f, (float)kDx12ShadowSize, (float)kDx12ShadowSize, 0.0f, 1.0f };
        D3D12_RECT ssc{ 0, 0, kDx12ShadowSize, kDx12ShadowSize };
        m->cl->SetPipelineState(m->shadowPso);
        m->cl->RSSetViewports(1, &svp);
        m->cl->RSSetScissorRects(1, &ssc);
        m->cl->OMSetRenderTargets(0, nullptr, FALSE, &shDsv);
        m->cl->ClearDepthStencilView(shDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        for (size_t i = 0; i < drawCnt; i++) {
            const auto& d = m->courtyardDraws[i];
            if (!d.castShadow) continue;
            m->cl->SetGraphicsRootConstantBufferView(1, objBaseGpu + (UINT64)i * 256u);
            m->cl->DrawIndexedInstanced(d.indexCount, 1, d.indexOffset, 0, 0);
        }
        AddTransitionBarrier(m->cl, m->shadowBuf, D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }

    // 2. Main Forward Pass
    m->cl->SetPipelineState(m->pso);
    D3D12_VIEWPORT vp{ 0.0f, 0.0f, (float)m->width, (float)m->height, 0.0f, 1.0f };
    D3D12_RECT sc{ 0, 0, m->width, m->height };
    m->cl->RSSetViewports(1, &vp);
    m->cl->RSSetScissorRects(1, &sc);

    if (startState != D3D12_RESOURCE_STATE_RENDER_TARGET) {
        AddTransitionBarrier(m->cl, targetRt, startState, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    m->cl->OMSetRenderTargets(1, &rtvH, FALSE, &dsvH);
    const float clearCol[4] = { 0.043f, 0.055f, 0.078f, 1.0f };
    m->cl->ClearRenderTargetView(rtvH, clearCol, 0, nullptr);
    m->cl->ClearDepthStencilView(dsvH, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

    D3D12_GPU_DESCRIPTOR_HANDLE shSrv = m->srvHeap->GetGPUDescriptorHandleForHeapStart();
    shSrv.ptr += (UINT64)kDx12ShadowSrvSlot * m->srvInc;
    m->cl->SetGraphicsRootDescriptorTable(3, shSrv);

    int mIdx = (activeMode >= 0 && activeMode < MODE_INTERACTIVE_COUNT) ? (int)activeMode : 0;
    for (size_t i = 0; i < drawCnt; i++) {
        const auto& d = m->courtyardDraws[i];
        m->cl->SetGraphicsRootConstantBufferView(1, objBaseGpu + (UINT64)i * 256u);
        UINT pairSlot = (UINT)(d.mat * MODE_INTERACTIVE_COUNT + mIdx) * 2u;
        D3D12_GPU_DESCRIPTOR_HANDLE texSrv = m->srvHeap->GetGPUDescriptorHandleForHeapStart();
        texSrv.ptr += (UINT64)pairSlot * m->srvInc;
        m->cl->SetGraphicsRootDescriptorTable(2, texSrv);
        m->cl->DrawIndexedInstanced(d.indexCount, 1, d.indexOffset, 0, 0);
    }

    if (endState != D3D12_RESOURCE_STATE_RENDER_TARGET) {
        AddTransitionBarrier(m->cl, targetRt, D3D12_RESOURCE_STATE_RENDER_TARGET, endState);
    }
}

static void RunDx12CourtyardValidation(const Dx12Loader& ldr, ID3D12Device* dev,
                                       const Options& opt, uint32_t* contentHash, int* totalUploads,
                                       std::function<void(ResultRow, bool)> recordRow,
                                       VerifyProgressTracker* progress) {
    if (!IsCourtyardVerifyEnabled(opt) || !dev) return;

    const auto& specs = CourtyardVerifySpecs();
    bool anyRunnable = false;
    bool needMode[MODE_INTERACTIVE_COUNT]{};
    bool capOkMode[MODE_INTERACTIVE_COUNT]{};
    auto dxgiForMode = [&](TexMode mode) -> DXGI_FORMAT {
        switch (mode) {
            case MODE_BC1: return DXGI_FORMAT_BC1_UNORM;
            case MODE_BC3: return DXGI_FORMAT_BC3_UNORM;
            case MODE_BC5: return DXGI_FORMAT_BC5_UNORM;
            case MODE_BC7: return DXGI_FORMAT_BC7_UNORM;
            default:       return DXGI_FORMAT_R8G8B8A8_UNORM;
        }
    };

    for (const auto& sp : specs) {
        if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
        bool capOk = CheckDx12Format(dev, dxgiForMode(sp.texMode));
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

    Dx12BenchImpl m{};
    m.dev = dev;
    m.scene = SCENE_COURTYARD;
    m.width = kCourtyardVerifyW;
    m.height = kCourtyardVerifyH;
    m.texSeed = kDefaultTexSeed;

    ID3D12Resource* offRt = nullptr;
    ID3D12Resource* rbBuf = nullptr;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT rbFp{};
    UINT64 rbBytes = 0;
    D3D12_RESOURCE_STATES offRtState = D3D12_RESOURCE_STATE_RENDER_TARGET;

    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    bool setupOk = ldr.compile && ldr.serializeRootSig &&
        SUCCEEDED(dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&m.queue));

    if (setupOk) {
        D3D12_DESCRIPTOR_HEAP_DESC rhd{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        D3D12_DESCRIPTOR_HEAP_DESC dhd{ D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        D3D12_DESCRIPTOR_HEAP_DESC shd{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, (UINT)(kDx12ShadowSrvSlot + 4),
                                       D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
        m.rtvInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        m.dsvInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        m.srvInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        if (FAILED(dev->CreateDescriptorHeap(&rhd, __uuidof(ID3D12DescriptorHeap), (void**)&m.rtvHeap)) ||
            FAILED(dev->CreateDescriptorHeap(&dhd, __uuidof(ID3D12DescriptorHeap), (void**)&m.dsvHeap)) ||
            FAILED(dev->CreateDescriptorHeap(&shd, __uuidof(ID3D12DescriptorHeap), (void**)&m.srvHeap)) ||
            FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&m.allocs[0])) ||
            FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m.allocs[0], nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&m.cl)) ||
            FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&m.fence))) {
            setupOk = false;
        } else {
            m.cl->Close();
            m.fenceEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);
            if (!m.fenceEvent) setupOk = false;
        }
    }

    D3D12_HEAP_PROPERTIES defHeap = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
    D3D12_HEAP_PROPERTIES upHeap  = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
    D3D12_HEAP_PROPERTIES rbHeap  = MakeHeapProps(D3D12_HEAP_TYPE_READBACK);

    if (setupOk) {
        D3D12_RESOURCE_DESC rtd{};
        rtd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        rtd.Width = (UINT64)kCourtyardVerifyW; rtd.Height = (UINT)kCourtyardVerifyH;
        rtd.DepthOrArraySize = 1; rtd.MipLevels = 1;
        rtd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        rtd.SampleDesc.Count = 1;
        rtd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE cv{};
        cv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        cv.Color[0] = 0.043f; cv.Color[1] = 0.055f; cv.Color[2] = 0.078f; cv.Color[3] = 1.0f;

        D3D12_RESOURCE_DESC dsd = rtd;
        dsd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dsd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE dcv{};
        dcv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dcv.DepthStencil.Depth = 1.0f;

        D3D12_RESOURCE_DESC shd = rtd;
        shd.Width = (UINT64)kCourtyardVerifyShadowRes; shd.Height = (UINT)kCourtyardVerifyShadowRes;
        shd.Format = DXGI_FORMAT_R32_TYPELESS;
        shd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE scv{};
        scv.Format = DXGI_FORMAT_D32_FLOAT;
        scv.DepthStencil.Depth = 1.0f;

        UINT numRows = 0; UINT64 rowSize = 0;
        dev->GetCopyableFootprints(&rtd, 0, 1, 0, &rbFp, &numRows, &rowSize, &rbBytes);
        D3D12_RESOURCE_DESC rbd = MakeBufferDesc(rbBytes);

        if (FAILED(dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &rtd,
                                                D3D12_RESOURCE_STATE_RENDER_TARGET, &cv, __uuidof(ID3D12Resource), (void**)&offRt)) ||
            FAILED(dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &dsd,
                                                D3D12_RESOURCE_STATE_DEPTH_WRITE, &dcv, __uuidof(ID3D12Resource), (void**)&m.depthBuf)) ||
            FAILED(dev->CreateCommittedResource(&rbHeap, D3D12_HEAP_FLAG_NONE, &rbd,
                                                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, __uuidof(ID3D12Resource), (void**)&rbBuf))) {
            setupOk = false;
        } else {
            dev->CreateRenderTargetView(offRt, nullptr, m.rtvHeap->GetCPUDescriptorHandleForHeapStart());
            dev->CreateDepthStencilView(m.depthBuf, nullptr, m.dsvHeap->GetCPUDescriptorHandleForHeapStart());
            if (SUCCEEDED(dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &shd,
                                                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &scv,
                                                       __uuidof(ID3D12Resource), (void**)&m.shadowBuf)) && m.shadowBuf) {
                D3D12_DEPTH_STENCIL_VIEW_DESC dsvd{};
                dsvd.Format = DXGI_FORMAT_D32_FLOAT;
                dsvd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
                D3D12_CPU_DESCRIPTOR_HANDLE shDsv = m.dsvHeap->GetCPUDescriptorHandleForHeapStart();
                shDsv.ptr += m.dsvInc;
                dev->CreateDepthStencilView(m.shadowBuf, &dsvd, shDsv);

                D3D12_SHADER_RESOURCE_VIEW_DESC srvd{};
                srvd.Format = DXGI_FORMAT_R32_FLOAT;
                srvd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvd.Texture2D.MipLevels = 1;
                D3D12_CPU_DESCRIPTOR_HANDLE shSrv = m.srvHeap->GetCPUDescriptorHandleForHeapStart();
                shSrv.ptr += (SIZE_T)kDx12ShadowSrvSlot * m.srvInc;
                dev->CreateShaderResourceView(m.shadowBuf, &srvd, shSrv);
            }
        }
    }

    if (setupOk) {
        D3D12_DESCRIPTOR_RANGE texRange{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
        D3D12_DESCRIPTOR_RANGE shRange{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 2, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
        D3D12_ROOT_PARAMETER params[4]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor.ShaderRegister = 0;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[1].Descriptor.ShaderRegister = 1;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable = { 1, &texRange };
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[3].DescriptorTable = { 1, &shRange };
        params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC samps[2]{};
        samps[0].Filter = D3D12_FILTER_ANISOTROPIC;
        samps[0].MaxAnisotropy = 8;
        samps[0].AddressU = samps[0].AddressV = samps[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samps[0].MaxLOD = D3D12_FLOAT32_MAX;
        samps[0].ShaderRegister = 0;
        samps[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        samps[1].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        samps[1].AddressU = samps[1].AddressV = samps[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samps[1].MaxLOD = D3D12_FLOAT32_MAX;
        samps[1].ShaderRegister = 1;
        samps[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC rsd{ 4, params, 2, samps, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT };
        ID3DBlob* rsB = nullptr; ID3DBlob* errB = nullptr;
        if (FAILED(ldr.serializeRootSig(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsB, &errB)) || !rsB ||
            FAILED(dev->CreateRootSignature(0, rsB->GetBufferPointer(), rsB->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&m.rootSig))) {
            setupOk = false;
        }
        if (errB) errB->Release();
        if (rsB) rsB->Release();
    }

    if (setupOk) {
        if (progress) progress->Heartbeat("compile shaders");
        ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr; ID3DBlob* errB = nullptr;
        HRESULT hVs = ldr.compile(kDx12CourtyardHlsl, std::strlen(kDx12CourtyardHlsl), nullptr, nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vsB, &errB);
        if (errB) { errB->Release(); errB = nullptr; }
        HRESULT hPs = ldr.compile(kDx12CourtyardHlsl, std::strlen(kDx12CourtyardHlsl), nullptr, nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &psB, &errB);
        if (errB) { errB->Release(); errB = nullptr; }
        if (FAILED(hVs) || !vsB || FAILED(hPs) || !psB) {
            setupOk = false;
        } else {
            D3D12_INPUT_ELEMENT_DESC ied[] = {
                { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                { "TANGENT",  0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            };
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
            pso.pRootSignature = m.rootSig;
            pso.VS = { vsB->GetBufferPointer(), vsB->GetBufferSize() };
            pso.PS = { psB->GetBufferPointer(), psB->GetBufferSize() };
            pso.InputLayout = { ied, 4 };
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pso.SampleMask = UINT_MAX;
            pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pso.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
            pso.RasterizerState.DepthClipEnable = TRUE;
            pso.DepthStencilState.DepthEnable = TRUE;
            pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
            pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.NumRenderTargets = 1;
            pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            pso.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
            pso.SampleDesc.Count = 1;
            if (progress) progress->Heartbeat("create PSO");
            if (FAILED(dev->CreateGraphicsPipelineState(&pso, __uuidof(ID3D12PipelineState), (void**)&m.pso))) {
                setupOk = false;
            }
            if (setupOk && m.shadowBuf) {
                ID3DBlob* svsB = nullptr;
                HRESULT hSvs = ldr.compile(kDx12CourtyardShadowHlsl, std::strlen(kDx12CourtyardShadowHlsl), nullptr, nullptr, nullptr, "ShadowVSMain", "vs_5_0", 0, 0, &svsB, &errB);
                if (errB) { errB->Release(); errB = nullptr; }
                if (SUCCEEDED(hSvs) && svsB) {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC spso{};
                    spso.pRootSignature = m.rootSig;
                    spso.VS = { svsB->GetBufferPointer(), svsB->GetBufferSize() };
                    spso.InputLayout = { ied, 4 };
                    spso.SampleMask = UINT_MAX;
                    spso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                    spso.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
                    spso.RasterizerState.DepthBias = 1500;
                    spso.RasterizerState.SlopeScaledDepthBias = 1.5f;
                    spso.RasterizerState.DepthClipEnable = TRUE;
                    spso.DepthStencilState.DepthEnable = TRUE;
                    spso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                    spso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
                    spso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                    spso.NumRenderTargets = 0;
                    spso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
                    spso.SampleDesc.Count = 1;
                    dev->CreateGraphicsPipelineState(&spso, __uuidof(ID3D12PipelineState), (void**)&m.shadowPso);
                    svsB->Release();
                }
            }
        }
        if (vsB) vsB->Release();
        if (psB) psB->Release();
    }

    if (setupOk) {
        m.courtyardMesh = BuildCourtyardStaticGeometry(kDefaultTexSeed);
        UINT vbSize = (UINT)(m.courtyardMesh.vertices.size() * sizeof(SceneVertex));
        UINT ibSize = (UINT)(m.courtyardMesh.indices.size() * sizeof(uint16_t));
        auto createUp = [&](const void* src, UINT bytes, ID3D12Resource** outR) -> bool {
            D3D12_RESOURCE_DESC bd = MakeBufferDesc(bytes);
            if (FAILED(dev->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, __uuidof(ID3D12Resource), (void**)outR)) || !*outR) return false;
            void* p = nullptr;
            if (FAILED((*outR)->Map(0, nullptr, &p)) || !p) return false;
            std::memcpy(p, src, bytes);
            (*outR)->Unmap(0, nullptr);
            return true;
        };
        D3D12_RESOURCE_DESC cbd = MakeBufferDesc(256u);
        D3D12_RESOURCE_DESC ocbd = MakeBufferDesc(256u * kDx12MaxObjPerFrame);
        if (!createUp(m.courtyardMesh.vertices.data(), vbSize, &m.vb) ||
            !createUp(m.courtyardMesh.indices.data(), ibSize, &m.ib) ||
            FAILED(dev->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &cbd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, __uuidof(ID3D12Resource), (void**)&m.cbBuf)) ||
            FAILED(dev->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &ocbd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, __uuidof(ID3D12Resource), (void**)&m.objCbBuf)) ||
            FAILED(m.cbBuf->Map(0, nullptr, reinterpret_cast<void**>(&m.cbMapped))) ||
            FAILED(m.objCbBuf->Map(0, nullptr, reinterpret_cast<void**>(&m.objCbMapped)))) {
            setupOk = false;
        } else {
            m.vbv = { m.vb->GetGPUVirtualAddress(), vbSize, (UINT)sizeof(SceneVertex) };
            m.ibv = { m.ib->GetGPUVirtualAddress(), ibSize, DXGI_FORMAT_R16_UINT };
        }
    }

    if (setupOk) {
        std::vector<ID3D12Resource*> upKeep;
        m.allocs[0]->Reset();
        m.cl->Reset(m.allocs[0], nullptr);
        auto upTex = [&](DXGI_FORMAT fmt, const uint8_t* bytes, int srcPitch, int rows, ID3D12Resource** outTex) -> bool {
            D3D12_RESOURCE_DESC td{};
            td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            td.Width = (UINT64)kCourtyardVerifyTexRes;
            td.Height = (UINT)kCourtyardVerifyTexRes;
            td.DepthOrArraySize = 1;
            td.MipLevels = 1;
            td.Format = fmt;
            td.SampleDesc.Count = 1;
            ID3D12Resource* tex = nullptr;
            if (FAILED(dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, __uuidof(ID3D12Resource), (void**)&tex))) return false;
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{}; UINT numRows = 0; UINT64 rowSize = 0, totalBytes = 0;
            dev->GetCopyableFootprints(&td, 0, 1, 0, &fp, &numRows, &rowSize, &totalBytes);
            D3D12_RESOURCE_DESC ud = MakeBufferDesc(totalBytes);
            ID3D12Resource* up = nullptr;
            if (FAILED(dev->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &ud, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, __uuidof(ID3D12Resource), (void**)&up))) {
                tex->Release(); return false;
            }
            void* p = nullptr;
            if (SUCCEEDED(up->Map(0, nullptr, &p)) && p) {
                uint8_t* dst = static_cast<uint8_t*>(p) + fp.Offset;
                for (int r = 0; r < rows; r++) std::memcpy(dst + (size_t)r * fp.Footprint.RowPitch, bytes + (size_t)r * srcPitch, (size_t)srcPitch);
                up->Unmap(0, nullptr);
            }
            D3D12_TEXTURE_COPY_LOCATION dstLoc{ tex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = up;
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            srcLoc.PlacedFootprint = fp;
            m.cl->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
            AddTransitionBarrier(m.cl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            *outTex = tex;
            upKeep.push_back(up);
            if (totalUploads) (*totalUploads)++;
            return true;
        };

        for (int mat = 0; mat < MAT_COUNT; mat++) {
            std::vector<uint8_t> albedo, normal;
            BuildCourtyardMaterialTextures((CourtyardMaterialId)mat, kCourtyardVerifyTexRes, kDefaultTexSeed, albedo, normal);
            if (upTex(DXGI_FORMAT_R8G8B8A8_UNORM, albedo.data(), kCourtyardVerifyTexRes * 4, kCourtyardVerifyTexRes, &m.ctDiff[mat][MODE_RAW])) {
                m.ctDiffFmts[mat][MODE_RAW] = DXGI_FORMAT_R8G8B8A8_UNORM;
            } else { setupOk = false; break; }
            if (upTex(DXGI_FORMAT_R8G8B8A8_UNORM, normal.data(), kCourtyardVerifyTexRes * 4, kCourtyardVerifyTexRes, &m.ctNorm[mat][MODE_RAW])) {
                m.ctNormFmts[mat][MODE_RAW] = DXGI_FORMAT_R8G8B8A8_UNORM;
            } else { setupOk = false; break; }

            auto upMatBc = [&](TexMode md, DXGI_FORMAT fmt, const std::vector<uint8_t>& src, int bpb, bool isN) {
                if (!needMode[md]) return;
                auto enc = EncodeImageBCn(md, src, kCourtyardVerifyTexRes, kCourtyardVerifyTexRes);
                ID3D12Resource** sl = isN ? &m.ctNorm[mat][md] : &m.ctDiff[mat][md];
                DXGI_FORMAT* fsl = isN ? &m.ctNormFmts[mat][md] : &m.ctDiffFmts[mat][md];
                if (upTex(fmt, enc.data(), (kCourtyardVerifyTexRes / 4) * bpb, kCourtyardVerifyTexRes / 4, sl)) *fsl = fmt;
            };
            upMatBc(MODE_BC1, DXGI_FORMAT_BC1_UNORM, albedo, 8,  false);
            upMatBc(MODE_BC3, DXGI_FORMAT_BC3_UNORM, albedo, 16, false);
            upMatBc(MODE_BC5, DXGI_FORMAT_BC5_UNORM, normal, 16, true);
            upMatBc(MODE_BC7, DXGI_FORMAT_BC7_UNORM, albedo, 16, false);
        }
        m.cl->Close();
        ID3D12CommandList* cls[] = { m.cl };
        m.queue->ExecuteCommandLists(1, cls);
        m.WaitForGpu();
        for (ID3D12Resource* u : upKeep) u->Release();

        if (setupOk) {
            D3D12_CPU_DESCRIPTOR_HANDLE heapCpu = m.srvHeap->GetCPUDescriptorHandleForHeapStart();
            for (int mat = 0; mat < MAT_COUNT; mat++) {
                for (int mode = 0; mode < MODE_INTERACTIVE_COUNT; mode++) {
                    ID3D12Resource* dRes = (mode == MODE_BC5)
                        ? m.ctDiff[mat][MODE_RAW]
                        : (m.ctDiff[mat][mode] ? m.ctDiff[mat][mode] : m.ctDiff[mat][MODE_RAW]);
                    DXGI_FORMAT dFmt = (mode == MODE_BC5)
                        ? m.ctDiffFmts[mat][MODE_RAW]
                        : (m.ctDiff[mat][mode] ? m.ctDiffFmts[mat][mode] : m.ctDiffFmts[mat][MODE_RAW]);
                    ID3D12Resource* nRes = (mode == MODE_BC5 && m.ctNorm[mat][MODE_BC5])
                        ? m.ctNorm[mat][MODE_BC5] : m.ctNorm[mat][MODE_RAW];
                    DXGI_FORMAT nFmt = (mode == MODE_BC5 && m.ctNorm[mat][MODE_BC5])
                        ? m.ctNormFmts[mat][MODE_BC5] : m.ctNormFmts[mat][MODE_RAW];
                    UINT baseSlot = (UINT)(mat * MODE_INTERACTIVE_COUNT + mode) * 2u;
                    D3D12_SHADER_RESOURCE_VIEW_DESC sd0{ dFmt, D3D12_SRV_DIMENSION_TEXTURE2D, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, {} };
                    sd0.Texture2D.MipLevels = 1;
                    D3D12_CPU_DESCRIPTOR_HANDLE h0 = heapCpu; h0.ptr += (SIZE_T)baseSlot * m.srvInc;
                    if (dRes) dev->CreateShaderResourceView(dRes, &sd0, h0);
                    D3D12_SHADER_RESOURCE_VIEW_DESC sd1{ nFmt, D3D12_SRV_DIMENSION_TEXTURE2D, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, {} };
                    sd1.Texture2D.MipLevels = 1;
                    D3D12_CPU_DESCRIPTOR_HANDLE h1 = heapCpu; h1.ptr += (SIZE_T)(baseSlot + 1u) * m.srvInc;
                    if (nRes) dev->CreateShaderResourceView(nRes, &sd1, h1);
                }
            }
        }
    }

    auto renderDx12Courtyard = [&](TexMode mode, std::vector<float>* outRgba) -> bool {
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
        m.allocs[0]->Reset();
        m.cl->Reset(m.allocs[0], m.pso);
        D3D12_CPU_DESCRIPTOR_HANDLE rtvH = m.rtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE dsvH = m.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        RecordDx12CourtyardCommands(&m, 0u, kVerifyCameraTimeSec, mode,
                                    offRt, offRtState, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                    rtvH, dsvH);
        offRtState = D3D12_RESOURCE_STATE_COPY_SOURCE;

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource = rbBuf;
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dstLoc.PlacedFootprint = rbFp;
        D3D12_TEXTURE_COPY_LOCATION srcLoc{ offRt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
        m.cl->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
        m.cl->Close();
        ID3D12CommandList* cls[] = { m.cl };
        m.queue->ExecuteCommandLists(1, cls);
        m.WaitForGpu();

        void* p = nullptr;
        D3D12_RANGE range{ 0, (SIZE_T)rbBytes };
        if (FAILED(rbBuf->Map(0, &range, &p)) || !p) return false;
        *outRgba = Rgba8BytesToFloatRgba(static_cast<const uint8_t*>(p) + rbFp.Offset,
                                         kCourtyardVerifyW, kCourtyardVerifyH, (int)rbFp.Footprint.RowPitch);
        D3D12_RANGE empty{ 0, 0 };
        rbBuf->Unmap(0, &empty);
        return !outRgba->empty();
    };

    std::vector<float> refRgba;
    bool refOk = renderDx12Courtyard(MODE_RAW, &refRgba);
    for (const auto& sp : specs) {
        if (!needMode[sp.texMode]) continue;
        if (progress) progress->BeginCase(sp.caseName, sp.diagFmt, "courtyard");
        if (contentHash) *contentHash = Dx12Fnv1aStr(*contentHash, sp.caseName);
        double t0 = CourtyardSteadyNowMs();
        if (!refOk) {
            recordRow(MakeCourtyardFailedRow(sp, "courtyard_render_failed", (int)(CourtyardSteadyNowMs() - t0)), false);
            continue;
        }
        std::vector<float> gpuRgba;
        bool gpuOk = renderDx12Courtyard(sp.texMode, &gpuRgba);
        int ms = (int)(CourtyardSteadyNowMs() - t0);
        if (!gpuOk) {
            recordRow(MakeCourtyardFailedRow(sp, "courtyard_render_failed", ms), false);
            continue;
        }
        ResultRow r = EvaluateCourtyardComparison(
            sp, refRgba.data(), gpuRgba.data(),
            kCourtyardVerifyW, kCourtyardVerifyH, ms,
            "dx12", VariantArchTag(), opt.dump_png);
        if (!capOkMode[sp.texMode]) r.forced = true;
        recordRow(r, false);
    }

    m.WaitForGpu();
    for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            if (m.ctDiff[mat][i]) m.ctDiff[mat][i]->Release();
            if (m.ctNorm[mat][i]) m.ctNorm[mat][i]->Release();
        }
    }
    if (rbBuf) rbBuf->Release();
    if (offRt) offRt->Release();
    if (m.objCbBuf) { if (m.objCbMapped) m.objCbBuf->Unmap(0, nullptr); m.objCbBuf->Release(); }
    if (m.cbBuf)    { if (m.cbMapped)    m.cbBuf->Unmap(0, nullptr);    m.cbBuf->Release(); }
    if (m.shadowBuf) m.shadowBuf->Release();
    if (m.shadowPso) m.shadowPso->Release();
    if (m.depthBuf)  m.depthBuf->Release();
    if (m.ib)        m.ib->Release();
    if (m.vb)        m.vb->Release();
    if (m.pso)       m.pso->Release();
    if (m.rootSig)   m.rootSig->Release();
    if (m.cl)        m.cl->Release();
    if (m.allocs[0]) m.allocs[0]->Release();
    if (m.srvHeap)   m.srvHeap->Release();
    if (m.dsvHeap)   m.dsvHeap->Release();
    if (m.rtvHeap)   m.rtvHeap->Release();
    if (m.fenceEvent) CloseHandle(m.fenceEvent);
    if (m.fence)     m.fence->Release();
    if (m.queue)     m.queue->Release();
}

bool Dx12BenchContext::Init(HWND renderHwnd, int w, int h, BenchScene scene, TexPreset preset, int resolution,
                            int presentInterval, uint32_t texSeed,
                            const ApiCapabilities& caps, std::string* errOut, ShaderDiagLog* diagOut) {
    Shutdown();
    ShaderDiagLog localDiag;
    ShaderDiagLog* diag = diagOut ? diagOut : &localDiag;
    diag->Clear();

    Dx12Loader ldr;
    if (!ldr.Init() || !ldr.compile) {
        diag->Record("dx12", "loader", "d3d12/d3dcompiler", (uint32_t)E_FAIL, "none",
                     "d3d12.dll or d3dcompiler_47.dll unavailable");
        if (errOut) *errOut = diag->BuildErrorSummary();
        return false;
    }

    auto* m = new Dx12BenchImpl();
    m->width = std::max(1, w);
    m->height = std::max(1, h);
    m->scene = scene;
    m->presentInterval = presentInterval;
    m->texSeed = texSeed;

    D3D_FEATURE_LEVEL maxFl = D3D_FEATURE_LEVEL_11_0;
    if (!CreateDx12DeviceAndAdapter(ldr, &m->fac, &m->dev, nullptr, nullptr, nullptr, nullptr, nullptr, &maxFl)) {
        diag->Record("dx12", "bench_create_device", "FL_11_0", (uint32_t)E_FAIL, "none",
                     "Failed to initialize Direct3D 12 device");
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }
    std::string capsStr = std::string("fl=") + Dx12FeatureLevelName(maxFl);
    m->shaderModelLabel = std::string("SM5.0 (FL ") + Dx12FeatureLevelName(maxFl) + ")";

    // Query tearing support when immediate present requested
    if (presentInterval == 0 && m->fac) {
        BcnIDXGIFactory5* fac5 = nullptr;
        if (SUCCEEDED(m->fac->QueryInterface(kIidIDXGIFactory5, (void**)&fac5)) && fac5) {
            BOOL tearingOk = FALSE;
            if (SUCCEEDED(fac5->CheckFeatureSupport(0, &tearingOk, sizeof(tearingOk)))) {
                m->allowTearing = (tearingOk == TRUE);
            }
            fac5->Release();
        }
    }

    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    HRESULT hrQ = m->dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&m->queue);
    diag->Record("dx12", "bench_create_cmdqueue", "DIRECT", (uint32_t)hrQ, capsStr, FAILED(hrQ) ? "CreateCommandQueue failed" : "");
    if (FAILED(hrQ)) {
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 scd{};
    scd.Width = (UINT)m->width;
    scd.Height = (UINT)m->height;
    scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = kDx12BackBuffers;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scd.Flags = m->allowTearing ? kDxgiFlagAllowTearing : 0u;

    IDXGISwapChain1* sc1 = nullptr;
    HRESULT hrSc = m->fac->CreateSwapChainForHwnd(m->queue, renderHwnd, &scd, nullptr, nullptr, &sc1);
    if ((FAILED(hrSc) || !sc1) && m->allowTearing) {
        m->allowTearing = false;
        scd.Flags = 0u;
        hrSc = m->fac->CreateSwapChainForHwnd(m->queue, renderHwnd, &scd, nullptr, nullptr, &sc1);
    }
    diag->Record("dx12", "bench_create_swapchain", "RGBA8", (uint32_t)hrSc, capsStr, FAILED(hrSc) ? "CreateSwapChainForHwnd failed" : "");
    if (FAILED(hrSc) || !sc1) {
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }
    m->fac->MakeWindowAssociation(renderHwnd, DXGI_MWA_NO_ALT_ENTER);
    sc1->QueryInterface(__uuidof(IDXGISwapChain3), (void**)&m->sc);
    sc1->Release();
    if (!m->sc) {
        diag->Record("dx12", "bench_swapchain3", "IDXGISwapChain3", (uint32_t)E_NOINTERFACE, capsStr, "IDXGISwapChain3 unavailable");
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    D3D12_DESCRIPTOR_HEAP_DESC rhd{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kDx12BackBuffers, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
    HRESULT hrRtvH = m->dev->CreateDescriptorHeap(&rhd, __uuidof(ID3D12DescriptorHeap), (void**)&m->rtvHeap);
    m->rtvInc = m->dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    D3D12_DESCRIPTOR_HEAP_DESC dhd{ D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
    HRESULT hrDsvH = m->dev->CreateDescriptorHeap(&dhd, __uuidof(ID3D12DescriptorHeap), (void**)&m->dsvHeap);
    m->dsvInc = m->dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

    UINT srvCount = (UINT)(kDx12ShadowSrvSlot + 4); // 44 descriptors (covers both Cube and Courtyard + shadow)
    D3D12_DESCRIPTOR_HEAP_DESC shd{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, srvCount,
                                   D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
    HRESULT hrSrvH = m->dev->CreateDescriptorHeap(&shd, __uuidof(ID3D12DescriptorHeap), (void**)&m->srvHeap);
    m->srvInc = m->dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    if (FAILED(hrRtvH) || FAILED(hrDsvH) || FAILED(hrSrvH) || !m->rtvHeap || !m->dsvHeap || !m->srvHeap) {
        diag->Record("dx12", "bench_create_heaps", "RTV/DSV/SRV", (uint32_t)(FAILED(hrRtvH) ? hrRtvH : (FAILED(hrDsvH) ? hrDsvH : hrSrvH)), capsStr, "CreateDescriptorHeap failed");
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    m->CreateBackAndDepth(m->width, m->height);

    // Shadow depth texture + DSV + SRV when Courtyard
    if (scene == SCENE_COURTYARD) {
        D3D12_HEAP_PROPERTIES dh = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
        D3D12_RESOURCE_DESC sd{};
        sd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        sd.Width = kDx12ShadowSize;
        sd.Height = kDx12ShadowSize;
        sd.DepthOrArraySize = 1;
        sd.MipLevels = 1;
        sd.Format = DXGI_FORMAT_R32_TYPELESS;
        sd.SampleDesc.Count = 1;
        sd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE scv{};
        scv.Format = DXGI_FORMAT_D32_FLOAT;
        scv.DepthStencil.Depth = 1.0f;
        if (SUCCEEDED(m->dev->CreateCommittedResource(&dh, D3D12_HEAP_FLAG_NONE, &sd,
                                                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &scv,
                                                      __uuidof(ID3D12Resource), (void**)&m->shadowBuf)) && m->shadowBuf) {
            D3D12_DEPTH_STENCIL_VIEW_DESC dsvd{};
            dsvd.Format = DXGI_FORMAT_D32_FLOAT;
            dsvd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            D3D12_CPU_DESCRIPTOR_HANDLE shDsv = m->dsvHeap->GetCPUDescriptorHandleForHeapStart();
            shDsv.ptr += m->dsvInc;
            m->dev->CreateDepthStencilView(m->shadowBuf, &dsvd, shDsv);

            D3D12_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format = DXGI_FORMAT_R32_FLOAT;
            srvd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvd.Texture2D.MipLevels = 1;
            D3D12_CPU_DESCRIPTOR_HANDLE shSrv = m->srvHeap->GetCPUDescriptorHandleForHeapStart();
            shSrv.ptr += (SIZE_T)kDx12ShadowSrvSlot * m->srvInc;
            m->dev->CreateShaderResourceView(m->shadowBuf, &srvd, shSrv);
        }
    }

    for (int i = 0; i < kDx12BackBuffers; i++) {
        HRESULT hrAl = m->dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                      __uuidof(ID3D12CommandAllocator), (void**)&m->allocs[i]);
        if (FAILED(hrAl) || !m->allocs[i]) {
            diag->Record("dx12", "bench_create_alloc", "DIRECT", (uint32_t)hrAl, capsStr, "CreateCommandAllocator failed");
            if (errOut) *errOut = diag->BuildErrorSummary();
            impl = m;
            Shutdown();
            return false;
        }
    }
    HRESULT hrCl = m->dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m->allocs[0], nullptr,
                                             __uuidof(ID3D12GraphicsCommandList), (void**)&m->cl);
    if (FAILED(hrCl) || !m->cl) {
        diag->Record("dx12", "bench_create_cmdlist", "DIRECT", (uint32_t)hrCl, capsStr, "CreateCommandList failed");
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }
    m->cl->Close();

    HRESULT hrF = m->dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&m->fence);
    m->fenceEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    if (FAILED(hrF) || !m->fence || !m->fenceEvent) {
        diag->Record("dx12", "bench_create_fence", "FENCE", (uint32_t)(FAILED(hrF) ? hrF : E_FAIL), capsStr, "CreateFence or CreateEvent failed");
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    // Root signature
    ID3DBlob* rsBlob = nullptr;
    ID3DBlob* errBlob = nullptr;
    HRESULT hrSer = E_FAIL;
    if (scene == SCENE_CUBE) {
        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 2;
        srvRange.BaseShaderRegister = 0;

        D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor.ShaderRegister = 0;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable.NumDescriptorRanges = 1;
        params[1].DescriptorTable.pDescriptorRanges = &srvRange;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC samp{};
        samp.Filter = D3D12_FILTER_ANISOTROPIC;
        samp.MaxAnisotropy = 8;
        samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samp.MaxLOD = D3D12_FLOAT32_MAX;
        samp.ShaderRegister = 0;
        samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC rsd{};
        rsd.NumParameters = 2;
        rsd.pParameters = params;
        rsd.NumStaticSamplers = 1;
        rsd.pStaticSamplers = &samp;
        rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        hrSer = ldr.serializeRootSig(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errBlob);
    } else {
        D3D12_DESCRIPTOR_RANGE texRange{};
        texRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        texRange.NumDescriptors = 2;
        texRange.BaseShaderRegister = 0;

        D3D12_DESCRIPTOR_RANGE shRange{};
        shRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        shRange.NumDescriptors = 1;
        shRange.BaseShaderRegister = 2;

        D3D12_ROOT_PARAMETER params[4]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor.ShaderRegister = 0;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[1].Descriptor.ShaderRegister = 1;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable.NumDescriptorRanges = 1;
        params[2].DescriptorTable.pDescriptorRanges = &texRange;
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[3].DescriptorTable.NumDescriptorRanges = 1;
        params[3].DescriptorTable.pDescriptorRanges = &shRange;
        params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC samps[2]{};
        samps[0].Filter = D3D12_FILTER_ANISOTROPIC;
        samps[0].MaxAnisotropy = 8;
        samps[0].AddressU = samps[0].AddressV = samps[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samps[0].MaxLOD = D3D12_FLOAT32_MAX;
        samps[0].ShaderRegister = 0;
        samps[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        samps[1].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        samps[1].AddressU = samps[1].AddressV = samps[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samps[1].MaxLOD = D3D12_FLOAT32_MAX;
        samps[1].ShaderRegister = 1;
        samps[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC rsd{};
        rsd.NumParameters = 4;
        rsd.pParameters = params;
        rsd.NumStaticSamplers = 2;
        rsd.pStaticSamplers = samps;
        rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        hrSer = ldr.serializeRootSig(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errBlob);
    }

    diag->Record("dx12", "bench_serialize_rootsig", "v1", (uint32_t)hrSer, capsStr, Dx12VerifyRuntime::BlobMsg(errBlob));
    if (errBlob) { errBlob->Release(); errBlob = nullptr; }
    if (FAILED(hrSer) || !rsBlob) {
        if (rsBlob) rsBlob->Release();
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    HRESULT hrRs = m->dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                                               __uuidof(ID3D12RootSignature), (void**)&m->rootSig);
    diag->Record("dx12", "bench_create_rootsig", "v1", (uint32_t)hrRs, capsStr, FAILED(hrRs) ? "CreateRootSignature failed" : "");
    rsBlob->Release();
    if (FAILED(hrRs) || !m->rootSig) {
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    const char* hlslSrc = (scene == SCENE_CUBE) ? kDx12CubeHlsl : kDx12CourtyardHlsl;
    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    HRESULT hrVsC = ldr.compile(hlslSrc, std::strlen(hlslSrc), nullptr, nullptr, nullptr,
                                "VSMain", "vs_5_0", 0, 0, &vsBlob, &errBlob);
    diag->Record("dx12", "bench_compile_vs", "vs_5_0", (uint32_t)hrVsC, capsStr, Dx12VerifyRuntime::BlobMsg(errBlob));
    if (errBlob) { errBlob->Release(); errBlob = nullptr; }

    HRESULT hrPsC = ldr.compile(hlslSrc, std::strlen(hlslSrc), nullptr, nullptr, nullptr,
                                "PSMain", "ps_5_0", 0, 0, &psBlob, &errBlob);
    diag->Record("dx12", "bench_compile_ps", "ps_5_0", (uint32_t)hrPsC, capsStr, Dx12VerifyRuntime::BlobMsg(errBlob));
    if (errBlob) { errBlob->Release(); errBlob = nullptr; }

    if (FAILED(hrVsC) || !vsBlob || FAILED(hrPsC) || !psBlob) {
        if (vsBlob) vsBlob->Release();
        if (psBlob) psBlob->Release();
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    D3D12_INPUT_ELEMENT_DESC ied[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TANGENT",  0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = m->rootSig;
    pso.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
    pso.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
    pso.InputLayout = { ied, 4 };
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pso.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
    pso.SampleDesc.Count = 1;
    HRESULT hrPso = m->dev->CreateGraphicsPipelineState(&pso, __uuidof(ID3D12PipelineState), (void**)&m->pso);
    diag->Record("dx12", "bench_create_pso", "main_rgba8", (uint32_t)hrPso, capsStr, FAILED(hrPso) ? "CreateGraphicsPipelineState failed" : "");
    vsBlob->Release();
    psBlob->Release();
    if (FAILED(hrPso) || !m->pso) {
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    if (scene == SCENE_COURTYARD && m->shadowBuf) {
        ID3DBlob* svsBlob = nullptr;
        HRESULT hrSvs = ldr.compile(kDx12CourtyardShadowHlsl, std::strlen(kDx12CourtyardShadowHlsl), nullptr, nullptr, nullptr,
                                    "ShadowVSMain", "vs_5_0", 0, 0, &svsBlob, &errBlob);
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }
        if (SUCCEEDED(hrSvs) && svsBlob) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC spso{};
            spso.pRootSignature = m->rootSig;
            spso.VS = { svsBlob->GetBufferPointer(), svsBlob->GetBufferSize() };
            spso.InputLayout = { ied, 4 };
            spso.SampleMask = UINT_MAX;
            spso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            spso.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
            spso.RasterizerState.DepthBias = 1500;
            spso.RasterizerState.SlopeScaledDepthBias = 1.5f;
            spso.RasterizerState.DepthClipEnable = TRUE;
            spso.DepthStencilState.DepthEnable = TRUE;
            spso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            spso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
            spso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            spso.NumRenderTargets = 0;
            spso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            spso.SampleDesc.Count = 1;
            m->dev->CreateGraphicsPipelineState(&spso, __uuidof(ID3D12PipelineState), (void**)&m->shadowPso);
            svsBlob->Release();
        }
    }

    static const Dx12CubeVert kCubeVerts[] = {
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

    const void* vbPtr = nullptr;
    UINT vbSize = 0, vbStride = 0;
    const void* ibPtr = nullptr;
    UINT ibSize = 0;
    if (scene == SCENE_CUBE) {
        vbPtr = kCubeVerts; vbSize = (UINT)sizeof(kCubeVerts); vbStride = (UINT)sizeof(Dx12CubeVert);
        ibPtr = kCubeInds;  ibSize = (UINT)sizeof(kCubeInds);
        m->drawCallsPerFrame = 1;
        m->triangleCount = 12;
    } else {
        m->courtyardMesh = BuildCourtyardStaticGeometry(texSeed);
        vbPtr = m->courtyardMesh.vertices.data();
        vbSize = (UINT)(m->courtyardMesh.vertices.size() * sizeof(SceneVertex));
        vbStride = (UINT)sizeof(SceneVertex);
        ibPtr = m->courtyardMesh.indices.data();
        ibSize = (UINT)(m->courtyardMesh.indices.size() * sizeof(uint16_t));
        BuildCourtyardDrawList(m->courtyardMesh, 0.0f, m->courtyardDraws, m->courtyardLights);
        m->drawCallsPerFrame = (int)m->courtyardDraws.size();
        int tris = 0;
        for (const auto& d : m->courtyardDraws) tris += (int)(d.indexCount / 3);
        m->triangleCount = tris;
    }

    D3D12_HEAP_PROPERTIES upHeap = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
    auto createUploadStatic = [&](const void* src, UINT bytes, ID3D12Resource** outRes) -> HRESULT {
        D3D12_RESOURCE_DESC bd = MakeBufferDesc(bytes);
        HRESULT hr = m->dev->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &bd,
                                                       D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                       __uuidof(ID3D12Resource), (void**)outRes);
        if (FAILED(hr) || !*outRes) return FAILED(hr) ? hr : E_FAIL;
        void* p = nullptr;
        hr = (*outRes)->Map(0, nullptr, &p);
        if (FAILED(hr) || !p) return FAILED(hr) ? hr : E_FAIL;
        std::memcpy(p, src, bytes);
        (*outRes)->Unmap(0, nullptr);
        return S_OK;
    };
    HRESULT hrVb = createUploadStatic(vbPtr, vbSize, &m->vb);
    HRESULT hrIb = createUploadStatic(ibPtr, ibSize, &m->ib);
    if (FAILED(hrVb) || FAILED(hrIb) || !m->vb || !m->ib) {
        diag->Record("dx12", "bench_create_mesh", "VB/IB", (uint32_t)(FAILED(hrVb) ? hrVb : hrIb), capsStr, "Mesh buffer creation failed");
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }
    m->vbv = { m->vb->GetGPUVirtualAddress(), vbSize, vbStride };
    m->ibv = { m->ib->GetGPUVirtualAddress(), ibSize, DXGI_FORMAT_R16_UINT };

    // Frame CB (kDx12BackBuffers + 1 slot for offscreen checksum capture)
    D3D12_RESOURCE_DESC cbd = MakeBufferDesc(256u * (kDx12BackBuffers + 1));
    HRESULT hrCb = m->dev->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &cbd,
                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                   __uuidof(ID3D12Resource), (void**)&m->cbBuf);
    if (FAILED(hrCb) || !m->cbBuf || FAILED(m->cbBuf->Map(0, nullptr, reinterpret_cast<void**>(&m->cbMapped))) || !m->cbMapped) {
        diag->Record("dx12", "bench_create_cb", "CB", (uint32_t)(FAILED(hrCb) ? hrCb : E_FAIL), capsStr, "Constant buffer creation failed");
        if (errOut) *errOut = diag->BuildErrorSummary();
        impl = m;
        Shutdown();
        return false;
    }

    if (scene == SCENE_COURTYARD) {
        D3D12_RESOURCE_DESC ocbd = MakeBufferDesc(256u * kDx12MaxObjPerFrame * (kDx12BackBuffers + 1));
        HRESULT hrOcb = m->dev->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &ocbd,
                                                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                        __uuidof(ID3D12Resource), (void**)&m->objCbBuf);
        if (FAILED(hrOcb) || !m->objCbBuf || FAILED(m->objCbBuf->Map(0, nullptr, reinterpret_cast<void**>(&m->objCbMapped))) || !m->objCbMapped) {
            diag->Record("dx12", "bench_create_objcb", "OBJ_CB", (uint32_t)(FAILED(hrOcb) ? hrOcb : E_FAIL), capsStr, "Object CB ring failed");
            if (errOut) *errOut = diag->BuildErrorSummary();
            impl = m;
            Shutdown();
            return false;
        }
    }

    impl = m;
    if (!BuildTextures(preset, resolution, texSeed, caps)) {
        if (errOut) *errOut = "Failed to build Direct3D 12 baseline RGBA8 texture";
        Shutdown();
        return false;
    }
    return true;
}

bool Dx12BenchContext::BuildTextures(TexPreset preset, int resolution, uint32_t texSeed, const ApiCapabilities& caps) {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    if (!m || !m->dev) return false;
    m->WaitForGpu();
    m->texSeed = texSeed;

    for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
        if (m->texs[i]) { m->texs[i]->Release(); m->texs[i] = nullptr; }
        m->vram[i] = 0;
        m->texFmts[i] = DXGI_FORMAT_UNKNOWN;
        m->ctDiffVram[i] = 0;
        m->ctNormVram[i] = 0;
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            if (m->ctDiff[mat][i]) { m->ctDiff[mat][i]->Release(); m->ctDiff[mat][i] = nullptr; }
            if (m->ctNorm[mat][i]) { m->ctNorm[mat][i]->Release(); m->ctNorm[mat][i] = nullptr; }
            m->ctDiffFmts[mat][i] = DXGI_FORMAT_UNKNOWN;
            m->ctNormFmts[mat][i] = DXGI_FORMAT_UNKNOWN;
        }
    }

    D3D12_HEAP_PROPERTIES defHeap = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
    D3D12_HEAP_PROPERTIES upHeap = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
    std::vector<ID3D12Resource*> stagingKeep;

    m->allocs[0]->Reset();
    m->cl->Reset(m->allocs[0], nullptr);

    auto uploadRes = [&](DXGI_FORMAT fmt, const uint8_t* bytes, int srcPitch, int rows,
                         ID3D12Resource** outTex) -> bool {
        D3D12_RESOURCE_DESC td{};
        td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        td.Width = (UINT64)resolution;
        td.Height = (UINT)resolution;
        td.DepthOrArraySize = 1;
        td.MipLevels = 1;
        td.Format = fmt;
        td.SampleDesc.Count = 1;

        ID3D12Resource* tex = nullptr;
        if (FAILED(m->dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &td,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   __uuidof(ID3D12Resource), (void**)&tex))) return false;

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
        UINT numRows = 0;
        UINT64 rowSize = 0, totalBytes = 0;
        m->dev->GetCopyableFootprints(&td, 0, 1, 0, &fp, &numRows, &rowSize, &totalBytes);

        D3D12_RESOURCE_DESC ud = MakeBufferDesc(totalBytes);
        ID3D12Resource* up = nullptr;
        if (FAILED(m->dev->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &ud,
                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                   __uuidof(ID3D12Resource), (void**)&up))) {
            tex->Release();
            return false;
        }
        void* p = nullptr;
        if (SUCCEEDED(up->Map(0, nullptr, &p)) && p) {
            uint8_t* dst = static_cast<uint8_t*>(p) + fp.Offset;
            for (int r = 0; r < rows; r++) {
                std::memcpy(dst + (size_t)r * fp.Footprint.RowPitch, bytes + (size_t)r * srcPitch, (size_t)srcPitch);
            }
            up->Unmap(0, nullptr);
        }

        D3D12_TEXTURE_COPY_LOCATION dstLoc{ tex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource = up;
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        srcLoc.PlacedFootprint = fp;
        m->cl->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
        AddTransitionBarrier(m->cl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        *outTex = tex;
        stagingKeep.push_back(up);
        return true;
    };

    if (m->scene == SCENE_CUBE) {
        std::vector<uint8_t> albedo, normal;
        BuildProceduralGameTextures(preset, resolution, albedo, normal);

        if (uploadRes(DXGI_FORMAT_R8G8B8A8_UNORM, albedo.data(), resolution * 4, resolution, &m->texs[MODE_RAW])) {
            m->texFmts[MODE_RAW] = DXGI_FORMAT_R8G8B8A8_UNORM;
            m->vram[MODE_RAW] = albedo.size();
        }
        auto uploadBC = [&](TexMode mode, DXGI_FORMAT fmt, bool sup, const std::vector<uint8_t>& src, int bpb) {
            if (!sup) return;
            std::vector<uint8_t> enc = EncodeImageBCn(mode, src, resolution, resolution);
            if (uploadRes(fmt, enc.data(), (resolution / 4) * bpb, resolution / 4, &m->texs[mode])) {
                m->texFmts[mode] = fmt;
                m->vram[mode] = enc.size();
            }
        };
        uploadBC(MODE_BC1, DXGI_FORMAT_BC1_UNORM, caps.fmtSupported[DIAG_BC1], albedo, 8);
        uploadBC(MODE_BC3, DXGI_FORMAT_BC3_UNORM, caps.fmtSupported[DIAG_BC3], albedo, 16);
        uploadBC(MODE_BC5, DXGI_FORMAT_BC5_UNORM, caps.fmtSupported[DIAG_BC5], normal, 16);
        uploadBC(MODE_BC7, DXGI_FORMAT_BC7_UNORM, caps.fmtSupported[DIAG_BC7], albedo, 16);

        m->cl->Close();
        ID3D12CommandList* cls[] = { m->cl };
        m->queue->ExecuteCommandLists(1, cls);
        m->WaitForGpu();
        for (ID3D12Resource* up : stagingKeep) up->Release();

        D3D12_CPU_DESCRIPTOR_HANDLE heapCpu = m->srvHeap->GetCPUDescriptorHandleForHeapStart();
        for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
            TexMode diffM = m->texs[i] ? (TexMode)i : MODE_RAW;
            TexMode normM = m->texs[MODE_BC5] ? MODE_BC5 : MODE_RAW;

            D3D12_SHADER_RESOURCE_VIEW_DESC sd0{};
            sd0.Format = m->texFmts[diffM];
            sd0.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sd0.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sd0.Texture2D.MipLevels = 1;
            D3D12_CPU_DESCRIPTOR_HANDLE h0 = heapCpu;
            h0.ptr += (SIZE_T)(i * 2) * m->srvInc;
            m->dev->CreateShaderResourceView(m->texs[diffM], &sd0, h0);

            D3D12_SHADER_RESOURCE_VIEW_DESC sd1{};
            sd1.Format = m->texFmts[normM];
            sd1.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sd1.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sd1.Texture2D.MipLevels = 1;
            D3D12_CPU_DESCRIPTOR_HANDLE h1 = heapCpu;
            h1.ptr += (SIZE_T)(i * 2 + 1) * m->srvInc;
            m->dev->CreateShaderResourceView(m->texs[normM], &sd1, h1);
        }
        return m->texs[MODE_RAW] != nullptr;
    }

    // Temple Courtyard: 4 seeded material sets x 5 modes; BC5 keeps RGBA8 diffuse + BC5 normal
    for (int mat = 0; mat < MAT_COUNT; mat++) {
        std::vector<uint8_t> albedo, normal;
        BuildCourtyardMaterialTextures((CourtyardMaterialId)mat, resolution, texSeed, albedo, normal);

        if (uploadRes(DXGI_FORMAT_R8G8B8A8_UNORM, albedo.data(), resolution * 4, resolution, &m->ctDiff[mat][MODE_RAW])) {
            m->ctDiffFmts[mat][MODE_RAW] = DXGI_FORMAT_R8G8B8A8_UNORM;
            m->ctDiffVram[MODE_RAW] += albedo.size();
        }
        if (uploadRes(DXGI_FORMAT_R8G8B8A8_UNORM, normal.data(), resolution * 4, resolution, &m->ctNorm[mat][MODE_RAW])) {
            m->ctNormFmts[mat][MODE_RAW] = DXGI_FORMAT_R8G8B8A8_UNORM;
            m->ctNormVram[MODE_RAW] += normal.size();
        }

        auto uploadMatBC = [&](TexMode mode, DXGI_FORMAT fmt, bool sup, const std::vector<uint8_t>& src, int bpb, bool isNormal) {
            if (!sup) return;
            std::vector<uint8_t> enc = EncodeImageBCn(mode, src, resolution, resolution);
            ID3D12Resource** slot = isNormal ? &m->ctNorm[mat][mode] : &m->ctDiff[mat][mode];
            DXGI_FORMAT* fmtSlot = isNormal ? &m->ctNormFmts[mat][mode] : &m->ctDiffFmts[mat][mode];
            if (uploadRes(fmt, enc.data(), (resolution / 4) * bpb, resolution / 4, slot)) {
                *fmtSlot = fmt;
                if (isNormal) m->ctNormVram[mode] += enc.size();
                else m->ctDiffVram[mode] += enc.size();
            }
        };
        uploadMatBC(MODE_BC1, DXGI_FORMAT_BC1_UNORM, caps.fmtSupported[DIAG_BC1], albedo, 8,  false);
        uploadMatBC(MODE_BC3, DXGI_FORMAT_BC3_UNORM, caps.fmtSupported[DIAG_BC3], albedo, 16, false);
        uploadMatBC(MODE_BC5, DXGI_FORMAT_BC5_UNORM, caps.fmtSupported[DIAG_BC5], normal, 16, true);
        uploadMatBC(MODE_BC7, DXGI_FORMAT_BC7_UNORM, caps.fmtSupported[DIAG_BC7], albedo, 16, false);
    }
    if (m->ctDiffVram[MODE_BC1] > 0) m->ctNormVram[MODE_BC1] = m->ctNormVram[MODE_RAW];
    if (m->ctDiffVram[MODE_BC3] > 0) m->ctNormVram[MODE_BC3] = m->ctNormVram[MODE_RAW];
    if (m->ctNormVram[MODE_BC5] > 0) m->ctDiffVram[MODE_BC5] = m->ctDiffVram[MODE_RAW];
    if (m->ctDiffVram[MODE_BC7] > 0) m->ctNormVram[MODE_BC7] = m->ctNormVram[MODE_RAW];

    m->cl->Close();
    ID3D12CommandList* cls[] = { m->cl };
    m->queue->ExecuteCommandLists(1, cls);
    m->WaitForGpu();
    for (ID3D12Resource* up : stagingKeep) up->Release();

    // Populate (diff, norm) descriptors for all 4 materials x 5 modes (slots 0..39)
    D3D12_CPU_DESCRIPTOR_HANDLE heapCpu = m->srvHeap->GetCPUDescriptorHandleForHeapStart();
    for (int mat = 0; mat < MAT_COUNT; mat++) {
        for (int mode = 0; mode < MODE_INTERACTIVE_COUNT; mode++) {
            ID3D12Resource* dRes = (mode == MODE_BC5)
                ? m->ctDiff[mat][MODE_RAW]
                : (m->ctDiff[mat][mode] ? m->ctDiff[mat][mode] : m->ctDiff[mat][MODE_RAW]);
            DXGI_FORMAT dFmt = (mode == MODE_BC5)
                ? m->ctDiffFmts[mat][MODE_RAW]
                : (m->ctDiff[mat][mode] ? m->ctDiffFmts[mat][mode] : m->ctDiffFmts[mat][MODE_RAW]);

            ID3D12Resource* nRes = (mode == MODE_BC5 && m->ctNorm[mat][MODE_BC5])
                ? m->ctNorm[mat][MODE_BC5]
                : m->ctNorm[mat][MODE_RAW];
            DXGI_FORMAT nFmt = (mode == MODE_BC5 && m->ctNorm[mat][MODE_BC5])
                ? m->ctNormFmts[mat][MODE_BC5]
                : m->ctNormFmts[mat][MODE_RAW];

            UINT baseSlot = (UINT)(mat * MODE_INTERACTIVE_COUNT + mode) * 2u;

            D3D12_SHADER_RESOURCE_VIEW_DESC sd0{};
            sd0.Format = dFmt;
            sd0.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sd0.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sd0.Texture2D.MipLevels = 1;
            D3D12_CPU_DESCRIPTOR_HANDLE h0 = heapCpu;
            h0.ptr += (SIZE_T)baseSlot * m->srvInc;
            if (dRes) m->dev->CreateShaderResourceView(dRes, &sd0, h0);

            D3D12_SHADER_RESOURCE_VIEW_DESC sd1{};
            sd1.Format = nFmt;
            sd1.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sd1.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sd1.Texture2D.MipLevels = 1;
            D3D12_CPU_DESCRIPTOR_HANDLE h1 = heapCpu;
            h1.ptr += (SIZE_T)(baseSlot + 1u) * m->srvInc;
            if (nRes) m->dev->CreateShaderResourceView(nRes, &sd1, h1);
        }
    }

    return m->ctDiff[0][MODE_RAW] != nullptr;
}

bool Dx12BenchContext::HasMode(TexMode mode) const {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    if (!m || mode < 0 || mode >= MODE_INTERACTIVE_COUNT) return false;
    if (m->scene == SCENE_CUBE) return m->texs[mode] != nullptr;
    if (mode == MODE_BC5) return m->ctNorm[0][MODE_BC5] != nullptr && m->ctDiff[0][MODE_RAW] != nullptr;
    return m->ctDiff[0][mode] != nullptr;
}

size_t Dx12BenchContext::ModeDiffVramBytes(TexMode mode) const {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    if (!m || mode < 0 || mode >= MODE_INTERACTIVE_COUNT) return 0;
    if (m->scene == SCENE_CUBE) return (mode == MODE_BC5) ? 0 : m->vram[mode];
    return m->ctDiffVram[mode];
}

size_t Dx12BenchContext::ModeNormVramBytes(TexMode mode) const {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    if (!m || mode < 0 || mode >= MODE_INTERACTIVE_COUNT) return 0;
    if (m->scene == SCENE_CUBE) return (mode == MODE_BC5) ? m->vram[mode] : 0;
    return m->ctNormVram[mode];
}

size_t Dx12BenchContext::ModeVramBytes(TexMode mode) const {
    return ModeDiffVramBytes(mode) + ModeNormVramBytes(mode);
}

const char* Dx12BenchContext::ActiveShaderModel() const {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    return m ? m->shaderModelLabel.c_str() : "SM5.0";
}

int Dx12BenchContext::DrawCallsPerFrame() const {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    return m ? m->drawCallsPerFrame : 1;
}

int Dx12BenchContext::TriangleCount() const {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    return m ? m->triangleCount : 12;
}

void Dx12BenchContext::Resize(int w, int h) {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    if (!m || !m->sc || w < 1 || h < 1) return;
    if (m->width == w && m->height == h) return;
    m->WaitForGpu();
    for (int i = 0; i < kDx12BackBuffers; i++) {
        if (m->backBufs[i]) { m->backBufs[i]->Release(); m->backBufs[i] = nullptr; }
    }
    if (m->depthBuf) { m->depthBuf->Release(); m->depthBuf = nullptr; }

    m->width = w;
    m->height = h;
    m->sc->ResizeBuffers(kDx12BackBuffers, (UINT)w, (UINT)h, DXGI_FORMAT_R8G8B8A8_UNORM,
                         m->allowTearing ? kDxgiFlagAllowTearing : 0u);
    m->CreateBackAndDepth(w, h);
}

void Dx12BenchContext::RenderFrame(float /*dt*/, float angle, float sceneTimeSec, TexMode activeMode) {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    if (!m || !m->sc || !m->dev) return;

    UINT idx = m->sc->GetCurrentBackBufferIndex();
    if (m->fence->GetCompletedValue() < m->fenceVals[idx]) {
        m->fence->SetEventOnCompletion(m->fenceVals[idx], m->fenceEvent);
        WaitForSingleObject(m->fenceEvent, INFINITE);
    }

    m->allocs[idx]->Reset();
    m->cl->Reset(m->allocs[idx], m->pso);

    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = m->rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtvH.ptr += (SIZE_T)idx * m->rtvInc;
    D3D12_CPU_DESCRIPTOR_HANDLE dsvH = m->dsvHeap->GetCPUDescriptorHandleForHeapStart();

    if (m->scene == SCENE_CUBE) {
        RecordDx12CubeCommands(m, idx, angle, activeMode,
                               m->backBufs[idx], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_PRESENT,
                               rtvH, dsvH);
    } else {
        RecordDx12CourtyardCommands(m, idx, sceneTimeSec, activeMode,
                                    m->backBufs[idx], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_PRESENT,
                                    rtvH, dsvH);
    }

    m->cl->Close();
    ID3D12CommandList* cls[] = { m->cl };
    m->queue->ExecuteCommandLists(1, cls);

    UINT syncInterval = (m->presentInterval != 0) ? 1u : 0u;
    UINT presentFlags = (syncInterval == 0u && m->allowTearing) ? kDxgiPresentAllowTearing : 0u;
    m->sc->Present(syncInterval, presentFlags);

    UINT64 fv = m->nextFenceVal++;
    m->queue->Signal(m->fence, fv);
    m->fenceVals[idx] = fv;
}

bool Dx12BenchContext::CaptureCameraChecksum(float cameraTimeSec, TexMode activeMode,
                                             std::string* outToken, const char* optionalPngPath) {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    if (!m || !m->dev || !m->queue || !outToken) return false;
    m->WaitForGpu();

    const UINT cw = (UINT)std::max(1, m->width);
    const UINT ch = (UINT)std::max(1, m->height);
    D3D12_HEAP_PROPERTIES defHeap = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
    D3D12_HEAP_PROPERTIES rbHeap = MakeHeapProps(D3D12_HEAP_TYPE_READBACK);

    D3D12_RESOURCE_DESC rtd{};
    rtd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rtd.Width = cw; rtd.Height = ch; rtd.DepthOrArraySize = 1; rtd.MipLevels = 1;
    rtd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rtd.SampleDesc.Count = 1;
    rtd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE cv{};
    cv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    cv.Color[0] = 0.043f; cv.Color[1] = 0.055f; cv.Color[2] = 0.078f; cv.Color[3] = 1.0f;

    ID3D12Resource* offRt = nullptr;
    ID3D12DescriptorHeap* tmpRtvHeap = nullptr;
    if (FAILED(m->dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &rtd,
                                               D3D12_RESOURCE_STATE_RENDER_TARGET, &cv,
                                               __uuidof(ID3D12Resource), (void**)&offRt)) || !offRt) {
        return false;
    }
    D3D12_DESCRIPTOR_HEAP_DESC trhd{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
    if (FAILED(m->dev->CreateDescriptorHeap(&trhd, __uuidof(ID3D12DescriptorHeap), (void**)&tmpRtvHeap)) || !tmpRtvHeap) {
        offRt->Release();
        return false;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = tmpRtvHeap->GetCPUDescriptorHandleForHeapStart();
    m->dev->CreateRenderTargetView(offRt, nullptr, rtvH);

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT numRows = 0; UINT64 rowSize = 0, totalBytes = 0;
    m->dev->GetCopyableFootprints(&rtd, 0, 1, 0, &fp, &numRows, &rowSize, &totalBytes);
    D3D12_RESOURCE_DESC rbd = MakeBufferDesc(totalBytes);
    ID3D12Resource* rbBuf = nullptr;
    if (FAILED(m->dev->CreateCommittedResource(&rbHeap, D3D12_HEAP_FLAG_NONE, &rbd,
                                               D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                               __uuidof(ID3D12Resource), (void**)&rbBuf)) || !rbBuf) {
        tmpRtvHeap->Release();
        offRt->Release();
        return false;
    }

    m->allocs[0]->Reset();
    m->cl->Reset(m->allocs[0], m->pso);

    D3D12_CPU_DESCRIPTOR_HANDLE dsvH = m->dsvHeap->GetCPUDescriptorHandleForHeapStart();
    UINT capSlot = (UINT)kDx12BackBuffers; // slot 2
    if (m->scene == SCENE_CUBE) {
        RecordDx12CubeCommands(m, capSlot, cameraTimeSec * 0.75f, activeMode,
                               offRt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE,
                               rtvH, dsvH);
    } else {
        RecordDx12CourtyardCommands(m, capSlot, cameraTimeSec, activeMode,
                                    offRt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                    rtvH, dsvH);
    }

    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = rbBuf;
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLoc.PlacedFootprint = fp;
    D3D12_TEXTURE_COPY_LOCATION srcLoc{ offRt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, { 0 } };
    m->cl->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
    m->cl->Close();

    ID3D12CommandList* cls[] = { m->cl };
    m->queue->ExecuteCommandLists(1, cls);
    m->WaitForGpu();

    bool ok = false;
    void* p = nullptr;
    if (SUCCEEDED(rbBuf->Map(0, nullptr, &p)) && p) {
        std::vector<uint8_t> rgba((size_t)cw * (size_t)ch * 4u);
        const uint8_t* srcBase = static_cast<const uint8_t*>(p) + fp.Offset;
        for (UINT y = 0; y < ch; y++) {
            const uint8_t* srow = srcBase + (size_t)y * fp.Footprint.RowPitch;
            uint8_t* drow = rgba.data() + (size_t)y * cw * 4u;
            std::memcpy(drow, srow, (size_t)cw * 4u);
            for (UINT x = 0; x < cw; x++) drow[x * 4 + 3] = 255u;
        }
        rbBuf->Unmap(0, nullptr);

        RgbaChecksum cs = ComputeRgba8Checksum(rgba.data(), (int)cw, (int)ch);
        char prefix[64];
        std::snprintf(prefix, sizeof(prefix), "t=%.2fs (%s): ", cameraTimeSec, kModeNames[activeMode]);
        *outToken = std::string(prefix) + FormatRgbaChecksumToken(cs);
        if (optionalPngPath && optionalPngPath[0]) {
            WritePngBytes(optionalPngPath, rgba.data(), (int)cw, (int)ch, 4);
        }
        ok = true;
    }

    rbBuf->Release();
    tmpRtvHeap->Release();
    offRt->Release();
    return ok;
}

void Dx12BenchContext::Shutdown() {
    auto* m = static_cast<Dx12BenchImpl*>(impl);
    if (!m) return;
    m->WaitForGpu();

    for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
        if (m->texs[i]) m->texs[i]->Release();
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            if (m->ctDiff[mat][i]) m->ctDiff[mat][i]->Release();
            if (m->ctNorm[mat][i]) m->ctNorm[mat][i]->Release();
        }
    }
    if (m->objCbBuf) {
        if (m->objCbMapped) m->objCbBuf->Unmap(0, nullptr);
        m->objCbBuf->Release();
    }
    if (m->cbBuf) {
        if (m->cbMapped) m->cbBuf->Unmap(0, nullptr);
        m->cbBuf->Release();
    }
    if (m->shadowBuf) m->shadowBuf->Release();
    if (m->shadowPso) m->shadowPso->Release();
    if (m->ib) m->ib->Release();
    if (m->vb) m->vb->Release();
    if (m->pso) m->pso->Release();
    if (m->rootSig) m->rootSig->Release();
    if (m->cl) m->cl->Release();
    for (int i = 0; i < kDx12BackBuffers; i++) {
        if (m->allocs[i]) m->allocs[i]->Release();
        if (m->backBufs[i]) m->backBufs[i]->Release();
    }
    if (m->depthBuf) m->depthBuf->Release();
    if (m->srvHeap) m->srvHeap->Release();
    if (m->dsvHeap) m->dsvHeap->Release();
    if (m->rtvHeap) m->rtvHeap->Release();
    if (m->sc) m->sc->Release();
    if (m->queue) m->queue->Release();
    if (m->fenceEvent) CloseHandle(m->fenceEvent);
    if (m->fence) m->fence->Release();
    if (m->dev) m->dev->Release();
    if (m->fac) m->fac->Release();
    delete m;
    impl = nullptr;
}

} // namespace bcn
