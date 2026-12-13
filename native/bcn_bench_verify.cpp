// bcn_bench_verify.cpp — Windows D3D11 Readback Verification Harness
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include "bcn_bench_verify.hpp"
#include "bcn_bc6h.hpp"
#include "bcn_core.hpp"
#include "bcn_courtyard_verify.hpp"
#include "bcn_diag.hpp"
#include "bcn_dxvk_d3d11.hpp"
#include "bcn_dxvk_env.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"
#include "bcn_scene.hpp"
#include "bcn_unified_report.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace bcn {

static double VNowMs() {
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static uint32_t Fnv1aUpdate(uint32_t h, const void* data, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t Fnv1aStr(uint32_t h, const char* s) {
    return s ? Fnv1aUpdate(h, s, std::strlen(s)) : h;
}

static DXGI_FORMAT MapDxgiFormat(Fmt fmt, bool srgb) {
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

static const char* MapVkeName(Fmt fmt, bool srgb) {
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

static TexMode FmtToTexMode(Fmt fmt) {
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

static std::vector<uint8_t> EncodeBlocksForCase(Fmt fmt, int w, int h) {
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
    return EncodeImageBCn(FmtToTexMode(fmt), rgba, w, h);
}

static unsigned CaseChannels(Fmt fmt) {
    switch (fmt) {
        case FMT_BC4U:
        case FMT_BC4S:
            return ChannelsR();
        case FMT_BC5U:
        case FMT_BC5S:
            return ChannelsRG();
        case FMT_BC2:
        case FMT_BC3:
        case FMT_BC7:
            return ChannelsRGBA();
        default:
            return ChannelsRGB();
    }
}

struct VerifyCBData {
    UINT texSize[2];
    UINT mode;
    UINT slice;
    float sliceW;
    float _pad[3];
};

struct VerifyPipeline {
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11SamplerState* samp = nullptr;
    ID3D11RasterizerState* rs = nullptr;

    ~VerifyPipeline() {
        if (rs) rs->Release();
        if (samp) samp->Release();
        if (cb) cb->Release();
        if (ps) ps->Release();
        if (vs) vs->Release();
    }

    bool Init(ID3D11Device* dev, ShaderDiagLog* diag, const std::string& capsStr) {
        typedef HRESULT(WINAPI* PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*,
            ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
        auto blobMsg = [](ID3DBlob* b) -> std::string {
            if (!b || !b->GetBufferPointer() || b->GetBufferSize() == 0) return "";
            return std::string(static_cast<const char*>(b->GetBufferPointer()), b->GetBufferSize());
        };
        auto rec = [&](const char* stage, const char* target, HRESULT hr, const std::string& msg) {
            if (diag) diag->Record("dx11", stage, target, (uint32_t)hr, capsStr, msg);
        };

        HMODULE hComp = LoadLibraryA("d3dcompiler_47.dll");
        if (!hComp) hComp = LoadLibraryA("d3dcompiler_43.dll");
        if (!hComp) {
            rec("d3dcompiler_load", "d3dcompiler_47", HRESULT_FROM_WIN32(GetLastError()), "d3dcompiler dll missing");
            return false;
        }
        auto pCompile = (PFN_D3DCompile)GetProcAddress(hComp, "D3DCompile");
        if (!pCompile) {
            rec("d3dcompiler_load", "D3DCompile", (HRESULT)E_FAIL, "GetProcAddress(D3DCompile) failed");
            return false;
        }

        const char* src = PsSource();
        ID3DBlob* vsBlob = nullptr;
        ID3DBlob* psBlob = nullptr;
        ID3DBlob* errBlob = nullptr;
        HRESULT hrVsComp = pCompile(src, std::strlen(src), nullptr, nullptr, nullptr,
                                    "VSMain", "vs_4_0", 0, 0, &vsBlob, &errBlob);
        rec("compile_vs", "vs_4_0", hrVsComp, blobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }
        if (FAILED(hrVsComp) || !vsBlob) {
            if (vsBlob) vsBlob->Release();
            return false;
        }

        HRESULT hrPsComp = pCompile(src, std::strlen(src), nullptr, nullptr, nullptr,
                                    "PSMain", "ps_4_0", 0, 0, &psBlob, &errBlob);
        rec("compile_ps", "ps_4_0", hrPsComp, blobMsg(errBlob));
        if (errBlob) { errBlob->Release(); errBlob = nullptr; }
        if (FAILED(hrPsComp) || !psBlob) {
            vsBlob->Release();
            if (psBlob) psBlob->Release();
            return false;
        }

        HRESULT hr1 = dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs);
        rec("create_vs", "vs_4_0", hr1, FAILED(hr1) ? "CreateVertexShader failed" : "");
        HRESULT hr2 = dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps);
        rec("create_ps", "ps_4_0", hr2, FAILED(hr2) ? "CreatePixelShader failed" : "");
        vsBlob->Release();
        psBlob->Release();
        if (FAILED(hr1) || FAILED(hr2) || !vs || !ps) return false;

        D3D11_BUFFER_DESC cbd{};
        cbd.ByteWidth = sizeof(VerifyCBData);
        cbd.Usage = D3D11_USAGE_DEFAULT;
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        HRESULT hrCb = dev->CreateBuffer(&cbd, nullptr, &cb);
        rec("create_cb", "b0", hrCb, FAILED(hrCb) ? "CreateBuffer failed" : "");
        if (FAILED(hrCb)) return false;

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        HRESULT hrSamp = dev->CreateSamplerState(&sd, &samp);
        rec("create_sampler", "s0", hrSamp, FAILED(hrSamp) ? "CreateSamplerState failed" : "");
        if (FAILED(hrSamp)) return false;

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        HRESULT hrRs = dev->CreateRasterizerState(&rd, &rs);
        rec("create_rs", "solid", hrRs, FAILED(hrRs) ? "CreateRasterizerState failed" : "");
        if (FAILED(hrRs)) return false;

        return true;
    }
};

static bool RenderAndReadbackFloat(ID3D11Device* dev, ID3D11DeviceContext* ctx,
                                   VerifyPipeline& pipe,
                                   ID3D11ShaderResourceView* srv,
                                   UINT shaderMode, UINT slice, float sliceW,
                                   int w, int h, DXGI_FORMAT rtFmt,
                                   bool doReadback,
                                   std::vector<float>* outRgba) {
    D3D11_TEXTURE2D_DESC rtd{};
    rtd.Width = (UINT)w;
    rtd.Height = (UINT)h;
    rtd.MipLevels = 1;
    rtd.ArraySize = 1;
    rtd.Format = rtFmt;
    rtd.SampleDesc.Count = 1;
    rtd.Usage = D3D11_USAGE_DEFAULT;
    rtd.BindFlags = D3D11_BIND_RENDER_TARGET;

    ID3D11Texture2D* rtTex = nullptr;
    if (FAILED(dev->CreateTexture2D(&rtd, nullptr, &rtTex))) return false;
    ID3D11RenderTargetView* rtv = nullptr;
    if (FAILED(dev->CreateRenderTargetView(rtTex, nullptr, &rtv))) {
        rtTex->Release();
        return false;
    }

    D3D11_VIEWPORT vp{ 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(pipe.rs);
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    const float clearCol[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    ctx->ClearRenderTargetView(rtv, clearCol);

    VerifyCBData cbData{};
    cbData.texSize[0] = (UINT)w;
    cbData.texSize[1] = (UINT)h;
    cbData.mode = shaderMode;
    cbData.slice = slice;
    cbData.sliceW = sliceW;
    ctx->UpdateSubresource(pipe.cb, 0, nullptr, &cbData, 0, 0);

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(pipe.vs, nullptr, 0);
    ctx->PSSetShader(pipe.ps, nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, &pipe.cb);
    ctx->PSSetSamplers(0, 1, &pipe.samp);

    ID3D11ShaderResourceView* srvs[3] = { nullptr, nullptr, nullptr };
    srvs[shaderMode < 3 ? shaderMode : 0] = srv;
    ctx->PSSetShaderResources(0, 3, srvs);

    ctx->Draw(3, 0);

    ID3D11ShaderResourceView* nulls[3] = { nullptr, nullptr, nullptr };
    ctx->PSSetShaderResources(0, 3, nulls);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);

    if (!doReadback) {
        ctx->Flush();
        rtv->Release();
        rtTex->Release();
        return true;
    }

    D3D11_TEXTURE2D_DESC stgDesc = rtd;
    stgDesc.Usage = D3D11_USAGE_STAGING;
    stgDesc.BindFlags = 0;
    stgDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    ID3D11Texture2D* stg = nullptr;
    if (FAILED(dev->CreateTexture2D(&stgDesc, nullptr, &stg))) {
        rtv->Release();
        rtTex->Release();
        return false;
    }
    ctx->CopyResource(stg, rtTex);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT mapHr = ctx->Map(stg, 0, D3D11_MAP_READ, 0, &mapped);
    bool ok = false;
    if (SUCCEEDED(mapHr) && mapped.pData) {
        outRgba->resize((size_t)w * (size_t)h * 4);
        const uint8_t* srcBase = static_cast<const uint8_t*>(mapped.pData);
        if (rtFmt == DXGI_FORMAT_R32G32B32A32_FLOAT) {
            for (int y = 0; y < h; y++) {
                const float* row = reinterpret_cast<const float*>(srcBase + (size_t)y * mapped.RowPitch);
                std::memcpy(outRgba->data() + (size_t)y * (size_t)w * 4, row, (size_t)w * 4 * sizeof(float));
            }
        } else if (rtFmt == DXGI_FORMAT_R8G8B8A8_UNORM) {
            for (int y = 0; y < h; y++) {
                const uint8_t* row = srcBase + (size_t)y * mapped.RowPitch;
                float* dst = outRgba->data() + (size_t)y * (size_t)w * 4;
                for (int x = 0; x < w * 4; x++) dst[x] = row[x] / 255.0f;
            }
        } else {
            // R16G16B16A16_FLOAT decode IEEE half -> float
            auto halfToFloat = [](uint16_t hbits) -> float {
                uint32_t s = ((uint32_t)(hbits & 0x8000u)) << 16;
                uint32_t e = (hbits >> 10) & 0x1Fu;
                uint32_t m = hbits & 0x3FFu;
                uint32_t f = 0;
                if (e == 0) {
                    if (m == 0) {
                        f = s;
                    } else {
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
            };
            for (int y = 0; y < h; y++) {
                const uint16_t* row = reinterpret_cast<const uint16_t*>(srcBase + (size_t)y * mapped.RowPitch);
                float* dst = outRgba->data() + (size_t)y * (size_t)w * 4;
                for (int x = 0; x < w * 4; x++) dst[x] = halfToFloat(row[x]);
            }
        }
        ctx->Unmap(stg, 0);
        ok = true;
    }

    stg->Release();
    rtv->Release();
    rtTex->Release();
    return ok;
}

static void ComputeRawRange(const float* rgba, int w, int h, unsigned channels,
                            float* rawMinOut, float* rawMaxOut) {
    float mn = 1e30f;
    float mx = -1e30f;
    int total = w * h;
    for (int i = 0; i < total; i++) {
        for (int c = 0; c < 4; c++) {
            if ((channels & (1u << c)) == 0) continue;
            float v = rgba[i * 4 + c];
            if (std::isfinite(v)) {
                if (v < mn) mn = v;
                if (v > mx) mx = v;
            }
        }
    }
    if (mn > mx) { mn = 0.0f; mx = 0.0f; }
    *rawMinOut = mn;
    *rawMaxOut = mx;
}

static float MaxDeltaAcrossChannels(const Delta& d, unsigned channels) {
    float m = 0.0f;
    for (int c = 0; c < 4; c++) {
        if ((channels & (1u << c)) == 0) continue;
        if (d.max_v[c] > m) m = d.max_v[c];
    }
    return m;
}

int RunVerification(ID3D11Device* dev, ID3D11DeviceContext* ctx,
                    const Options& opt, const char* out_path,
                    VerifySummary* summary_out,
                    VerifyProgressTracker* progress) {
    const bool ownsProgress = (progress && progress->Snapshot().state != VERIFY_RUNNING);
    if (ownsProgress) {
        int estTotal = 0;
        int estFmt[DIAG_COUNT]{};
        EstimateVerificationTotals(opt, API_DX11, &estTotal, estFmt);
        progress->Start(1, "DX11", estTotal, estFmt);
    }
    if (progress) progress->SetActiveLabel("dx11_init", "probe");

    IncrementalResultWriter writer;
    writer.Open(out_path);
    auto emitLine = [&](const std::string& s) {
        writer.WriteLine(s);
        OutputDebugStringA((s + "\n").c_str());
    };

    std::string adapterName = "Unknown Adapter";
    IDXGIDevice* dxgiDev = nullptr;
    IDXGIAdapter* adapter = nullptr;
    if (SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev)) &&
        SUCCEEDED(dxgiDev->GetAdapter(&adapter))) {
        DXGI_ADAPTER_DESC desc{};
        if (SUCCEEDED(adapter->GetDesc(&desc))) {
            char nameBuf[128];
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nameBuf, sizeof(nameBuf), nullptr, nullptr);
            adapterName = nameBuf;
        }
        adapter->Release();
        dxgiDev->Release();
    } else if (dxgiDev) {
        dxgiDev->Release();
    }

    const char* archStr = VariantArchTag();
    {
        std::string capsText = FormatDx11CapsReportFromDevice(dev, VariantAppTitle());
        HANDLE hf = CreateFileA(VariantCapsFilename(API_DX11), GENERIC_WRITE, 0, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(hf, capsText.data(), (DWORD)capsText.size(), &written, nullptr);
            FlushFileBuffers(hf);
            CloseHandle(hf);
        }
    }
    {
        char hdr[512];
        std::snprintf(hdr, sizeof(hdr),
            "%s 1.0.0 api=%s arch=%s adapter=%s mode=%s rt=%s%s%s%s%s%s",
            VariantAppTitle(),
            ApiTag(opt.api),
            archStr,
            adapterName.c_str(),
            opt.quick ? "quick" : "full",
            RtPrefName(opt.rt_pref),
            opt.legacy ? " legacy=1" : "",
            opt.force_bc ? " force_bc=1" : "",
            opt.dump_png ? " dump_png=1" : "",
            opt.heavy ? " heavy=1" : "",
            opt.sim.empty() ? "" : (std::string(" sim=") + opt.sim).c_str());
        emitLine(hdr);
    }

    D3D_FEATURE_LEVEL devFl = dev->GetFeatureLevel();
    char flCaps[48];
    std::snprintf(flCaps, sizeof(flCaps), "fl=0x%x", (unsigned)devFl);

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

    auto failExit = [&](const char* reason) -> int {
        AppendDx11DeviceUnavailableRows(opt, recordRow);
        emitLine(FormatEngageResultComment("dx11", CollectDxvkEngageInfo(API_DX11)));
        for (const auto& dl : diag.FormatAllLines()) emitLine(dl);
        emitLine(std::string("# error=") + reason);
        emitLine(FormatSummary(passCount, failCount, skippedCount, limitedCount,
                               totalUploads, std::max(1, requiredSkippedCount)));
        writer.Close();
        if (progress) progress->Finish();
        int ec = ExitCode(failCount, std::max(1, requiredSkippedCount));
        if (summary_out) {
            *summary_out = VerifySummary{
                passCount, failCount, skippedCount, std::max(1, requiredSkippedCount),
                limitedCount, totalUploads, ec, {}, notRunCount, infoSkippedCount
            };
            for (int i = 0; i < DIAG_COUNT; i++) summary_out->per_format[i] = perFmt[i];
        }
        return ec;
    };

    auto dx11RtSupported = [&](DXGI_FORMAT f) -> bool {
        UINT s = 0;
        return SUCCEEDED(dev->CheckFormatSupport(f, &s)) && (s & D3D11_FORMAT_SUPPORT_RENDER_TARGET) != 0;
    };
    DXGI_FORMAT selectedRtFmt = DXGI_FORMAT_R32G32B32A32_FLOAT;
    DXGI_FORMAT selectedBc6RtFmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
    if (opt.rt_pref == RT_AUTO) {
        if (dx11RtSupported(DXGI_FORMAT_R32G32B32A32_FLOAT)) {
            selectedRtFmt = DXGI_FORMAT_R32G32B32A32_FLOAT;
            diag.Record("dx11", "rt_probe", "R32G32B32A32_FLOAT", S_OK, flCaps, "");
        } else if (dx11RtSupported(DXGI_FORMAT_R16G16B16A16_FLOAT)) {
            selectedRtFmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
            diag.Record("dx11", "rt_probe", "R16G16B16A16_FLOAT", S_OK, flCaps, "");
        } else if (dx11RtSupported(DXGI_FORMAT_R8G8B8A8_UNORM)) {
            selectedRtFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
            diag.Record("dx11", "rt_probe", "R8G8B8A8_UNORM", S_OK, flCaps, "");
        } else {
            diag.Record("dx11", "rt_probe", "auto", (HRESULT)E_FAIL, flCaps, "no supported DX11 RT format");
            return failExit("rt_format_unsupported");
        }
        selectedBc6RtFmt = dx11RtSupported(DXGI_FORMAT_R16G16B16A16_FLOAT)
            ? DXGI_FORMAT_R16G16B16A16_FLOAT : selectedRtFmt;
    } else {
        const char* rtName = "R32G32B32A32_FLOAT";
        DXGI_FORMAT wanted = DXGI_FORMAT_R32G32B32A32_FLOAT;
        if (opt.rt_pref == RT_F16) { wanted = DXGI_FORMAT_R16G16B16A16_FLOAT; rtName = "R16G16B16A16_FLOAT"; }
        else if (opt.rt_pref == RT_B8) { wanted = DXGI_FORMAT_R8G8B8A8_UNORM; rtName = "R8G8B8A8_UNORM"; }
        if (!dx11RtSupported(wanted)) {
            diag.Record("dx11", "rt_select", rtName, (HRESULT)DXGI_ERROR_UNSUPPORTED, flCaps,
                        "explicit RT format rejected (no silent fallback)");
            return failExit("rt_format_unsupported");
        }
        diag.Record("dx11", "rt_select", rtName, S_OK, flCaps, "");
        selectedRtFmt = wanted;
        selectedBc6RtFmt = wanted;
    }

    VerifyPipeline pipe;
    if (opt.sim.empty()) {
        if (!pipe.Init(dev, &diag, flCaps)) {
            return failExit("d3d11_shader_init_failed");
        }
    }

    const auto& cases = opt.sim.empty() ? VerificationCases(opt) : std::vector<VerifyCase>{};
    for (const auto& vc : cases) {
        if (progress) progress->BeginCase(vc.name, DiagFamilyFromFmt(vc.fmt));
        contentHash = Fnv1aStr(contentHash, vc.name);
        ResultRow row{};
        row.case_name = vc.name;
        row.fmt = std::string(FmtName(vc.fmt)) + (vc.srgb ? "_SRGB" :
                  ((vc.fmt == FMT_BC1 || vc.fmt == FMT_BC2 || vc.fmt == FMT_BC3 || vc.fmt == FMT_BC7) ? "_UNORM" : ""));
        row.vke = MapVkeName(vc.fmt, vc.srgb);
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
            row.reason = "d3d11_no_subrect_update";
            recordRow(row, false);
            continue;
        }

        double t0 = VNowMs();
        DXGI_FORMAT dxFmt = MapDxgiFormat(vc.fmt, vc.srgb);
        bool is3D = (vc.depth > 1);

        UINT sup = 0;
        UINT reqDim = is3D ? D3D11_FORMAT_SUPPORT_TEXTURE3D : D3D11_FORMAT_SUPPORT_TEXTURE2D;
        bool capOk = SUCCEEDED(dev->CheckFormatSupport(dxFmt, &sup)) &&
                     (sup & reqDim) != 0 &&
                     (sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) != 0;
        if (!capOk && !opt.force_bc) {
            row.skipped = true;
            row.reason = "format_unsupported";
            recordRow(row, true);
            continue;
        }
        if (!capOk) {
            row.forced = true;
        }
        ID3D11Texture2D* tex2d = nullptr;
        ID3D11Texture3D* tex3d = nullptr;

        if (is3D) {
            D3D11_TEXTURE3D_DESC td{};
            td.Width = (UINT)vc.w;
            td.Height = (UINT)vc.h;
            td.Depth = (UINT)vc.depth;
            td.MipLevels = (UINT)vc.mips;
            td.Format = dxFmt;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(dev->CreateTexture3D(&td, nullptr, &tex3d))) {
                row.reason = "create_tex3d_failed";
                row.max_delta = 1.0f;
                row.ms = (int)(VNowMs() - t0);
                recordRow(row, false);
                continue;
            }
        } else {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = (UINT)vc.w;
            td.Height = (UINT)vc.h;
            td.MipLevels = (UINT)vc.mips;
            td.ArraySize = (UINT)vc.layers;
            td.Format = dxFmt;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex2d))) {
                row.reason = "create_tex2d_failed";
                row.max_delta = 1.0f;
                row.ms = (int)(VNowMs() - t0);
                recordRow(row, false);
                continue;
            }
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
                ApiTag(opt.api), VariantArchTag(), row.case_name,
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
                std::vector<uint8_t> sb = EncodeBlocksForCase(vc.fmt, vc.w, vc.h);
                if (z > 0) {
                    // Vary block byte deterministically per slice to distinguish depth layers
                    for (size_t k = 0; k < sb.size(); k += (size_t)blockBytes) sb[k] ^= (uint8_t)(z * 0x11);
                }
                std::memcpy(volBlocks.data() + (size_t)z * sliceBytes, sb.data(), sliceBytes);
            }
            contentHash = Fnv1aUpdate(contentHash, volBlocks.data(), volBlocks.size());
            ctx->UpdateSubresource(tex3d, 0, nullptr, volBlocks.data(), (UINT)tightPitch, (UINT)sliceBytes);
            totalUploads++;

            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format = dxFmt;
            srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
            srvd.Texture3D.MostDetailedMip = 0;
            srvd.Texture3D.MipLevels = 1;
            ID3D11ShaderResourceView* srv = nullptr;
            if (SUCCEEDED(dev->CreateShaderResourceView(tex3d, &srvd, &srv))) {
                for (int z = 0; z < vc.depth; z++) {
                    if (progress) {
                        char sbuf[32];
                        std::snprintf(sbuf, sizeof(sbuf), "slice %d/%d", z + 1, vc.depth);
                        progress->Heartbeat(sbuf);
                    }
                    float sliceW = ((float)z + 0.5f) / (float)vc.depth;
                    std::vector<float> gpuRgba;
                    if (!RenderAndReadbackFloat(dev, ctx, pipe, srv, 2u, 0u, sliceW,
                                                vc.w, vc.h, selectedRtFmt,
                                                !opt.quick, &gpuRgba)) {
                        extraReason = "readback_failed";
                        worstDelta = 1.0f;
                        break;
                    }
                    if (!opt.quick) {
                        RefImage ref;
                        DecodeReference(vc.fmt, volBlocks.data() + (size_t)z * sliceBytes, sliceBytes,
                                        vc.w, vc.h, tightPitch, &ref);
                        unsigned chans = CaseChannels(vc.fmt);
                        float rmn = 0, rmx = 0;
                        ComputeRawRange(gpuRgba.data(), vc.w, vc.h, chans, &rmn, &rmx);
                        globalRawMin = std::min(globalRawMin, rmn);
                        globalRawMax = std::max(globalRawMax, rmx);
                        Delta d = ComputeDelta(gpuRgba.data(), vc.w, vc.h, vc.w * 4, ref, chans, SNORM_NONE);
                        float sliceDelta = MaxDeltaAcrossChannels(d, chans);
                        worstDelta = std::max(worstDelta, sliceDelta);
                        if (z == 0) {
                            appendNote(FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), vc.w, vc.h, false)));
                        }
                        if (sliceDelta > row.limit) {
                            maybeDumpRowPng(gpuRgba.data(), ref, vc.w, vc.h, false, ref.snorm);
                        }
                    }
                }
                srv->Release();
            } else {
                extraReason = "srv3d_failed";
                worstDelta = 1.0f;
            }
        } else {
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
                        ? EncodeImageBCn(FmtToTexMode(vc.fmt), mipChain[m].rgba, mw, mh)
                        : EncodeBlocksForCase(vc.fmt, mw, mh);
                    std::vector<uint8_t> uploadBuf;
                    const uint8_t* uploadPtr = tightBlocks.data();
                    if (vc.src_row_pitch_pad > 0) {
                        uploadBuf.assign((size_t)by * (size_t)uploadPitch, 0xAA);
                        for (int r = 0; r < by; r++) {
                            std::memcpy(uploadBuf.data() + (size_t)r * (size_t)uploadPitch,
                                        tightBlocks.data() + (size_t)r * (size_t)tightPitch,
                                        (size_t)tightPitch);
                        }
                        uploadPtr = uploadBuf.data();
                        char pbuf[64];
                        std::snprintf(pbuf, sizeof(pbuf), "srcpitch=%d", uploadPitch);
                        appendNote(pbuf);
                    }

                    contentHash = Fnv1aUpdate(contentHash, tightBlocks.data(), tightBlocks.size());
                    // Free source image memory promptly on large textures (e.g. 2048x2048)
                    UINT subres = (UINT)(m + layer * vc.mips);
                    ctx->UpdateSubresource(tex2d, subres, nullptr, uploadPtr, (UINT)uploadPitch, 0);
                    totalUploads++;

                    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
                    srvd.Format = dxFmt;
                    if (vc.layers > 1) {
                        srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
                        srvd.Texture2DArray.MostDetailedMip = (UINT)m;
                        srvd.Texture2DArray.MipLevels = 1;
                        srvd.Texture2DArray.FirstArraySlice = (UINT)layer;
                        srvd.Texture2DArray.ArraySize = 1;
                    } else {
                        srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                        srvd.Texture2D.MostDetailedMip = (UINT)m;
                        srvd.Texture2D.MipLevels = 1;
                    }

                    ID3D11ShaderResourceView* srv = nullptr;
                    if (FAILED(dev->CreateShaderResourceView(tex2d, &srvd, &srv))) {
                        extraReason = "srv_failed";
                        worstDelta = 1.0f;
                        continue;
                    }

                    std::vector<float> gpuRgba;
                    UINT smode = (vc.layers > 1) ? 1u : 0u;
                    if (!RenderAndReadbackFloat(dev, ctx, pipe, srv, smode, 0u, 0.0f,
                                                mw, mh, selectedRtFmt,
                                                !opt.quick, &gpuRgba)) {
                        extraReason = "readback_failed";
                        worstDelta = 1.0f;
                        srv->Release();
                        continue;
                    }
                    srv->Release();

                    if (!opt.quick) {
                        RefImage ref;
                        DecodeReference(vc.fmt, tightBlocks.data(), tightBlocks.size(),
                                        mw, mh, tightPitch, &ref);
                        if (vc.srgb) LinearizeSrgb(&ref);

                        unsigned chans = CaseChannels(vc.fmt);
                        float rmn = 0, rmx = 0;
                        ComputeRawRange(gpuRgba.data(), mw, mh, chans, &rmn, &rmx);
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
                                    float intDelta = MaxDeltaAcrossChannels(sd.interior, chans);
                                    float edgeDelta = MaxDeltaAcrossChannels(sd.edge, chans);
                                    float edgeLim = OddEdgeRingThreshold(vc.fmt, mw, mh, vc.srgb);
                                    mipDelta = (edgeDelta > edgeLim) ? std::max(intDelta, edgeDelta) : intDelta;
                                    char ebuf[96];
                                    std::snprintf(ebuf, sizeof(ebuf), "int_delta=%.4f,edge_delta=%.4f,edge_px=%d",
                                                  intDelta, edgeDelta, sd.edge_pixels);
                                    appendNote(ebuf);
                                } else {
                                    mipDelta = MaxDeltaAcrossChannels(sd.full, chans);
                                }
                            } else {
                                Delta d = ComputeDelta(gpuRgba.data(), mw, mh, mw * 4, ref, chans, snMode);
                                mipDelta = MaxDeltaAcrossChannels(d, chans);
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

        if (tex2d) tex2d->Release();
        if (tex3d) tex3d->Release();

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
        row.ms = (int)(VNowMs() - t0);
        recordRow(row, false);
    }

    if (!opt.quick && opt.sim.empty()) {
        // Explicit skipped BC1_RGB row (DXGI maps BC1 to RGBA)
        if (FormatEnabled(opt, "BC1_RGB")) {
            ResultRow r{};
            r.case_name = "BC1_RGB";
            r.fmt = "BC1_RGB";
            r.vke = "BC1_RGB_UNORM_BLOCK";
            r.w = 256; r.h = 256; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.skipped = true;
            r.reason = "d3d11_maps_bc1_to_rgba";
            recordRow(r, false);
        }

        // Task 7: BC6H constant blocks (UF16 & SF16)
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

            double t0 = VNowMs();
            DXGI_FORMAT dxFmt = MapDxgiFormat(fmt, false);
            UINT sup = 0;
            bool bc6Cap = SUCCEEDED(dev->CheckFormatSupport(dxFmt, &sup)) &&
                          (sup & D3D11_FORMAT_SUPPORT_TEXTURE2D) != 0 &&
                          (sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) != 0;
            if (!bc6Cap && !opt.force_bc) {
                r.skipped = true;
                r.reason = "format_unsupported";
                recordRow(r, true);
                return;
            }
            if (!bc6Cap) {
                r.forced = true;
                r.note = "block_average,forced_cap_bypass";
            }

            auto blk = MakeConstantBc6hBlock(val, isSigned);
            const int bw = 16, bh = 16; // 64x64
            std::vector<uint8_t> blocks((size_t)bw * bh * 16);
            for (int i = 0; i < bw * bh; i++) std::memcpy(&blocks[(size_t)i * 16], blk.data(), 16);
            contentHash = Fnv1aStr(contentHash, cname);
            contentHash = Fnv1aUpdate(contentHash, blocks.data(), blocks.size());

            D3D11_TEXTURE2D_DESC td{};
            td.Width = 64; td.Height = 64; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = dxFmt; td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            ID3D11Texture2D* tex = nullptr;
            if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex))) {
                r.reason = "create_failed"; r.max_delta = 1.0f;
                recordRow(r, false);
                return;
            }
            ctx->UpdateSubresource(tex, 0, nullptr, blocks.data(), (UINT)(bw * 16), 0);
            totalUploads++;

            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format = dxFmt;
            srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvd.Texture2D.MipLevels = 1;
            ID3D11ShaderResourceView* srv = nullptr;
            std::vector<float> gpuRgba;
            if (SUCCEEDED(dev->CreateShaderResourceView(tex, &srvd, &srv))) {
                if (RenderAndReadbackFloat(dev, ctx, pipe, srv, 0u, 0u, 0.0f,
                                           64, 64, selectedBc6RtFmt, true, &gpuRgba)) {
                    RefImage ref;
                    DecodeReference(fmt, blocks.data(), blocks.size(), 64, 64, bw * 16, &ref);
                    ComputeRawRange(gpuRgba.data(), 64, 64, ChannelsRGB(), &r.raw_min, &r.raw_max);
                    Delta d = ComputeDelta(gpuRgba.data(), 64, 64, 64 * 4, ref, ChannelsRGB(), SNORM_NONE);
                    r.max_delta = MaxDeltaAcrossChannels(d, ChannelsRGB());
                    r.note += std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 64, 64, false));
                    if (opt.dump_png && r.max_delta > r.limit) {
                        CreateDirectoryA("BCnBench_Dumps", nullptr);
                        std::string prefix = WriteFailPngPair(
                            ApiTag(opt.api), VariantArchTag(), r.case_name,
                            gpuRgba.data(), ref.rgba.data(), 64, 64, false, false);
                        if (!prefix.empty()) r.note += std::string(",dump=") + prefix;
                    }
                } else {
                    r.reason = "readback_failed"; r.max_delta = 1.0f;
                }
                srv->Release();
            } else {
                r.reason = "srv_failed"; r.max_delta = 1.0f;
            }
            tex->Release();
            r.ms = (int)(VNowMs() - t0);
            recordRow(r, false);
        };
        for (float v : kBc6Vals) { runBc6Case(false, v); runBc6Case(true, v); }
        for (float v : kBc6Neg)  { runBc6Case(true, v); }

        // Task 8: Special contract cases
        // 8a. viewformat_dual (BC1_TYPELESS -> UNORM + SRGB SRVs)
        if (FormatEnabled(opt, "viewformat_dual")) {
            if (progress) progress->BeginCase("viewformat_dual", DIAG_BC1);
            ResultRow r{};
            r.case_name = "viewformat_dual";
            r.fmt = "BC1_TYPELESS";
            r.vke = "BC1_RGBA_UNORM_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC1, 64, 64, false);
            double t0 = VNowMs();

            auto blocks = EncodeBlocksForCase(FMT_BC1, 64, 64);
            contentHash = Fnv1aStr(contentHash, "viewformat_dual");
            contentHash = Fnv1aUpdate(contentHash, blocks.data(), blocks.size());

            D3D11_TEXTURE2D_DESC td{};
            td.Width = 64; td.Height = 64; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_BC1_TYPELESS; td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            ID3D11Texture2D* tex = nullptr;
            bool unormOk = false, srgbOk = false;
            if (SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &tex))) {
                ctx->UpdateSubresource(tex, 0, nullptr, blocks.data(), (UINT)(16 * 8), 0);
                totalUploads++;

                D3D11_SHADER_RESOURCE_VIEW_DESC sdU{}, sdS{};
                sdU.Format = DXGI_FORMAT_BC1_UNORM;
                sdU.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                sdU.Texture2D.MipLevels = 1;
                sdS = sdU;
                sdS.Format = DXGI_FORMAT_BC1_UNORM_SRGB;

                ID3D11ShaderResourceView* srvU = nullptr;
                ID3D11ShaderResourceView* srvS = nullptr;
                std::string dumpNote;
                if (SUCCEEDED(dev->CreateShaderResourceView(tex, &sdU, &srvU))) {
                    std::vector<float> gpuRgba;
                    if (RenderAndReadbackFloat(dev, ctx, pipe, srvU, 0u, 0u, 0.0f,
                                               64, 64, selectedRtFmt, true, &gpuRgba)) {
                        RefImage ref;
                        DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &ref);
                        ComputeRawRange(gpuRgba.data(), 64, 64, ChannelsRGB(), &r.raw_min, &r.raw_max);
                        Delta d = ComputeDelta(gpuRgba.data(), 64, 64, 64 * 4, ref, ChannelsRGB(), SNORM_NONE);
                        r.max_delta = MaxDeltaAcrossChannels(d, ChannelsRGB());
                        unormOk = (r.max_delta <= r.limit);
                        dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 64, 64, false));
                        if (!unormOk && opt.dump_png) {
                            CreateDirectoryA("BCnBench_Dumps", nullptr);
                            std::string prefix = WriteFailPngPair(
                                ApiTag(opt.api), VariantArchTag(), r.case_name,
                                gpuRgba.data(), ref.rgba.data(), 64, 64, false, false);
                            if (!prefix.empty()) dumpNote += std::string(",dump=") + prefix;
                        }
                    }
                    srvU->Release();
                }
                if (SUCCEEDED(dev->CreateShaderResourceView(tex, &sdS, &srvS))) {
                    srgbOk = true;
                    srvS->Release();
                }
                tex->Release();
                if (!unormOk) {
                    r.reason = "srv_unorm_err";
                    r.max_delta = std::max(r.max_delta, 1.0f);
                }
                char nbuf[256];
                std::snprintf(nbuf, sizeof(nbuf), "srv_unorm=%s,srv_srgb=%s%s",
                              unormOk ? "ok" : "err", srgbOk ? "ok" : "err", dumpNote.c_str());
                r.note = nbuf;
            } else {
                r.reason = "srv_unorm_err";
                r.max_delta = 1.0f;
                r.note = "srv_unorm=err,srv_srgb=err";
            }
            r.ms = (int)(VNowMs() - t0);
            recordRow(r, false);
        }

        // 8b. srgb_vs_unorm
        if (FormatEnabled(opt, "srgb_vs_unorm")) {
            if (progress) progress->BeginCase("srgb_vs_unorm", DIAG_BC1);
            ResultRow r{};
            r.case_name = "srgb_vs_unorm";
            r.fmt = "BC1_SRGB";
            r.vke = "BC1_RGBA_SRGB_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC1, 64, 64, true);
            double t0 = VNowMs();

            auto blocks = EncodeBlocksForCase(FMT_BC1, 64, 64);
            RefImage linRef;
            DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &linRef);
            LinearizeSrgb(&linRef);

            std::vector<float> lastGpuSrgb;
            auto sampleOnce = [&](DXGI_FORMAT fmt, float* deltaOut, float* rmn, float* rmx,
                                  std::vector<float>* outImg) -> bool {
                D3D11_TEXTURE2D_DESC td{};
                td.Width = 64; td.Height = 64; td.MipLevels = 1; td.ArraySize = 1;
                td.Format = fmt; td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                ID3D11Texture2D* tex = nullptr;
                if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex))) return false;
                ctx->UpdateSubresource(tex, 0, nullptr, blocks.data(), (UINT)(16 * 8), 0);
                totalUploads++;
                D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
                sd.Format = fmt; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
                ID3D11ShaderResourceView* srv = nullptr;
                bool ok = false;
                if (SUCCEEDED(dev->CreateShaderResourceView(tex, &sd, &srv))) {
                    std::vector<float> gpuRgba;
                    if (RenderAndReadbackFloat(dev, ctx, pipe, srv, 0u, 0u, 0.0f,
                                               64, 64, selectedRtFmt, true, &gpuRgba)) {
                        ComputeRawRange(gpuRgba.data(), 64, 64, ChannelsRGB(), rmn, rmx);
                        Delta d = ComputeDelta(gpuRgba.data(), 64, 64, 64 * 4, linRef, ChannelsRGB(), SNORM_NONE);
                        *deltaOut = MaxDeltaAcrossChannels(d, ChannelsRGB());
                        if (outImg) *outImg = std::move(gpuRgba);
                        ok = true;
                    }
                    srv->Release();
                }
                tex->Release();
                return ok;
            };

            float dUnorm = 1.0f, dSrgb = 1.0f, mn = 0.0f, mx = 0.0f;
            bool uOk = sampleOnce(DXGI_FORMAT_BC1_UNORM, &dUnorm, &mn, &mx, nullptr);
            bool sOk = sampleOnce(DXGI_FORMAT_BC1_UNORM_SRGB, &dSrgb, &r.raw_min, &r.raw_max, &lastGpuSrgb);
            r.max_delta = (uOk && sOk) ? dSrgb : 1.0f;
            if (!uOk || !sOk) r.reason = "readback_failed";
            std::string dumpNote;
            if (uOk && sOk && !lastGpuSrgb.empty()) {
                dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(lastGpuSrgb.data(), 64, 64, false));
                if (opt.dump_png && r.max_delta > r.limit) {
                    CreateDirectoryA("BCnBench_Dumps", nullptr);
                    std::string prefix = WriteFailPngPair(
                        ApiTag(opt.api), VariantArchTag(), r.case_name,
                        lastGpuSrgb.data(), linRef.rgba.data(), 64, 64, false, false);
                    if (!prefix.empty()) dumpNote += std::string(",dump=") + prefix;
                }
            }
            char nbuf[256];
            std::snprintf(nbuf, sizeof(nbuf), "unorm_delta=%.4f,srgb_delta=%.4f%s", dUnorm, dSrgb, dumpNote.c_str());
            r.note = nbuf;
            r.ms = (int)(VNowMs() - t0);
            recordRow(r, false);
        }

        // 8c. lifecycle (200 small BC1 create/release + 1024x1024 BC7 verify)
        if (FormatEnabled(opt, "lifecycle")) {
            if (progress) progress->BeginCase("lifecycle", DIAG_BC7, "alloc 0/200");
            ResultRow r{};
            r.case_name = "lifecycle";
            r.fmt = "BC7_UNORM";
            r.vke = "BC7_UNORM_BLOCK";
            r.w = 1024; r.h = 1024; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC7, 1024, 1024, false);
            double t0 = VNowMs();

            int created = 0, released = 0;
            auto smallBlocks = EncodeBlocksForCase(FMT_BC1, 16, 16);
            for (int i = 0; i < 200; i++) {
                if (progress && (i % 25) == 0) {
                    char sbuf[32];
                    std::snprintf(sbuf, sizeof(sbuf), "alloc %d/200", i + 1);
                    progress->Heartbeat(sbuf);
                }
                D3D11_TEXTURE2D_DESC td{};
                td.Width = 16; td.Height = 16; td.MipLevels = 1; td.ArraySize = 1;
                td.Format = DXGI_FORMAT_BC1_UNORM; td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                ID3D11Texture2D* tex = nullptr;
                if (SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &tex))) {
                    created++;
                    ctx->UpdateSubresource(tex, 0, nullptr, smallBlocks.data(), (UINT)(4 * 8), 0);
                    totalUploads++;
                    tex->Release();
                    released++;
                }
            }

            auto bigBlocks = EncodeBlocksForCase(FMT_BC7, 1024, 1024);
            D3D11_TEXTURE2D_DESC btd{};
            btd.Width = 1024; btd.Height = 1024; btd.MipLevels = 1; btd.ArraySize = 1;
            btd.Format = DXGI_FORMAT_BC7_UNORM; btd.SampleDesc.Count = 1;
            btd.Usage = D3D11_USAGE_DEFAULT; btd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            ID3D11Texture2D* bigTex = nullptr;
            std::string dumpNote;
            if (SUCCEEDED(dev->CreateTexture2D(&btd, nullptr, &bigTex))) {
                ctx->UpdateSubresource(bigTex, 0, nullptr, bigBlocks.data(), (UINT)(256 * 16), 0);
                totalUploads++;
                D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
                sd.Format = DXGI_FORMAT_BC7_UNORM;
                sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                sd.Texture2D.MipLevels = 1;
                ID3D11ShaderResourceView* srv = nullptr;
                if (SUCCEEDED(dev->CreateShaderResourceView(bigTex, &sd, &srv))) {
                    std::vector<float> gpuRgba;
                    if (RenderAndReadbackFloat(dev, ctx, pipe, srv, 0u, 0u, 0.0f,
                                               1024, 1024, selectedRtFmt, true, &gpuRgba)) {
                        RefImage ref;
                        DecodeReference(FMT_BC7, bigBlocks.data(), bigBlocks.size(), 1024, 1024, 256 * 16, &ref);
                        ComputeRawRange(gpuRgba.data(), 1024, 1024, ChannelsRGBA(), &r.raw_min, &r.raw_max);
                        Delta d = ComputeDelta(gpuRgba.data(), 1024, 1024, 1024 * 4, ref, ChannelsRGBA(), SNORM_NONE);
                        r.max_delta = MaxDeltaAcrossChannels(d, ChannelsRGBA());
                        dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 1024, 1024, false));
                        if (opt.dump_png && r.max_delta > r.limit) {
                            CreateDirectoryA("BCnBench_Dumps", nullptr);
                            std::string prefix = WriteFailPngPair(
                                ApiTag(opt.api), VariantArchTag(), r.case_name,
                                gpuRgba.data(), ref.rgba.data(), 1024, 1024, false, false);
                            if (!prefix.empty()) dumpNote += std::string(",dump=") + prefix;
                        }
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                    srv->Release();
                } else {
                    r.reason = "srv_failed"; r.max_delta = 1.0f;
                }
                bigTex->Release();
            } else {
                r.reason = "create_failed"; r.max_delta = 1.0f;
            }
            char nbuf[256];
            std::snprintf(nbuf, sizeof(nbuf), "created=%d,released=%d%s", created, released, dumpNote.c_str());
            r.note = nbuf;
            r.ms = (int)(VNowMs() - t0);
            recordRow(r, false);
        }

        // 8d. image_to_image (CopySubresourceRegion texA -> texB)
        if (FormatEnabled(opt, "image_to_image")) {
            if (progress) progress->BeginCase("image_to_image", DIAG_BC1);
            ResultRow r{};
            r.case_name = "image_to_image";
            r.fmt = "BC1_UNORM";
            r.vke = "BC1_RGBA_UNORM_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC1, 64, 64, false);
            double t0 = VNowMs();

            auto blocks = EncodeBlocksForCase(FMT_BC1, 64, 64);
            D3D11_TEXTURE2D_DESC td{};
            td.Width = 64; td.Height = 64; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_BC1_UNORM; td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            ID3D11Texture2D* texA = nullptr;
            ID3D11Texture2D* texB = nullptr;
            if (SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &texA)) &&
                SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &texB))) {
                ctx->UpdateSubresource(texA, 0, nullptr, blocks.data(), (UINT)(16 * 8), 0);
                totalUploads++;
                ctx->CopySubresourceRegion(texB, 0, 0, 0, 0, texA, 0, nullptr);
                D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
                sd.Format = DXGI_FORMAT_BC1_UNORM;
                sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                sd.Texture2D.MipLevels = 1;
                ID3D11ShaderResourceView* srv = nullptr;
                if (SUCCEEDED(dev->CreateShaderResourceView(texB, &sd, &srv))) {
                    std::vector<float> gpuRgba;
                    if (RenderAndReadbackFloat(dev, ctx, pipe, srv, 0u, 0u, 0.0f,
                                               64, 64, selectedRtFmt, true, &gpuRgba)) {
                        RefImage ref;
                        DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &ref);
                        ComputeRawRange(gpuRgba.data(), 64, 64, ChannelsRGB(), &r.raw_min, &r.raw_max);
                        Delta d = ComputeDelta(gpuRgba.data(), 64, 64, 64 * 4, ref, ChannelsRGB(), SNORM_NONE);
                        r.max_delta = MaxDeltaAcrossChannels(d, ChannelsRGB());
                        r.note = FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 64, 64, false));
                        if (opt.dump_png && r.max_delta > r.limit) {
                            CreateDirectoryA("BCnBench_Dumps", nullptr);
                            std::string prefix = WriteFailPngPair(
                                ApiTag(opt.api), VariantArchTag(), r.case_name,
                                gpuRgba.data(), ref.rgba.data(), 64, 64, false, false);
                            if (!prefix.empty()) r.note += std::string(",dump=") + prefix;
                        }
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                    srv->Release();
                } else {
                    r.reason = "srv_failed"; r.max_delta = 1.0f;
                }
            } else {
                r.reason = "create_failed"; r.max_delta = 1.0f;
            }
            if (texA) texA->Release();
            if (texB) texB->Release();
            r.ms = (int)(VNowMs() - t0);
            recordRow(r, false);
        }

        // 8e. capability (14-format CheckFormatSupport contract)
        if (FormatEnabled(opt, "capability")) {
            if (progress) progress->BeginCase("capability", -1);
            struct CapFmt { const char* name; DXGI_FORMAT dx; };
            const CapFmt kCaps[14] = {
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
                UINT sup = 0;
                HRESULT hr = dev->CheckFormatSupport(cf.dx, &sup);
                bool ok = SUCCEEDED(hr) &&
                          (sup & D3D11_FORMAT_SUPPORT_TEXTURE2D) &&
                          (sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE);
                if (!ok) unsupported++;
                char cbuf[128];
                std::snprintf(cbuf, sizeof(cbuf), "CAP fmt=%s sup=0x%x", cf.name, (unsigned)sup);
                emitLine(cbuf);
            }
            ResultRow r{};
            r.case_name = "capability";
            r.fmt = "ALL_14";
            r.vke = "CHECK_FORMAT_SUPPORT";
            r.w = 1; r.h = 1; r.mips = 1; r.layers = 1;
            r.mode = "cap";
            if (unsupported > 0) {
                r.skipped = true;
                r.reason = "required_format_unsupported";
                recordRow(r, true);
            } else {
                r.note = "14_of_14_ok";
                r.max_delta = 0.0f;
                r.limit = 0.0f;
                recordRow(r, false);
            }
        }
    }

    // DX11 DXVK Real-Game Feature Suite (D11-0..D11-8)
    if (progress) progress->BeginCase("dxvk_sim", -1, opt.sim.empty() ? "phases" : opt.sim);
    Dx11DxvkProbe dxvkProbe{};
    ProbeDx11DxvkCapabilities(dev, &dxvkProbe);
    totalUploads += RunDx11DxvkSimulationPhases(
        dev, ctx, opt, dxvkProbe, recordRow,
        /*runPhases1To7=*/(!opt.quick || !opt.sim.empty()),
        &diag,
        progress);

    // Temple Courtyard 3D Scene Final Validation (BC1, BC3, BC5, BC7 vs live RGBA8 reference)
    if (IsCourtyardVerifyEnabled(opt)) {
        const auto& specs = CourtyardVerifySpecs();
        bool anyRunnable = false;
        bool needMode[MODE_INTERACTIVE_COUNT]{};
        bool capOkMode[MODE_INTERACTIVE_COUNT]{};
        auto dxgiForMode = [](TexMode m) -> DXGI_FORMAT {
            switch (m) {
                case MODE_BC1: return DXGI_FORMAT_BC1_UNORM;
                case MODE_BC3: return DXGI_FORMAT_BC3_UNORM;
                case MODE_BC5: return DXGI_FORMAT_BC5_UNORM;
                case MODE_BC7: return DXGI_FORMAT_BC7_UNORM;
                default:       return DXGI_FORMAT_R8G8B8A8_UNORM;
            }
        };
        for (const auto& sp : specs) {
            if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
            UINT sup = 0;
            bool capOk = SUCCEEDED(dev->CheckFormatSupport(dxgiForMode(sp.texMode), &sup)) &&
                         (sup & D3D11_FORMAT_SUPPORT_TEXTURE2D) != 0 &&
                         (sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) != 0;
            capOkMode[sp.texMode] = capOk;
            if (!capOk && !opt.force_bc) {
                if (progress) progress->BeginCase(sp.caseName, sp.diagFmt, "courtyard");
                recordRow(MakeCourtyardFailedRow(sp, "required_format_unsupported"), true);
            } else {
                needMode[sp.texMode] = true;
                anyRunnable = true;
            }
        }

        if (anyRunnable) {
            if (progress) progress->BeginCase("courtyard_ref", -1, "init");

            static const char* kDx11VfyShadowHlsl = R"(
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
            static const char* kDx11VfyCourtyardHlsl = R"(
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
    float4 matParam;
    float4 tintEmissive;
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
            struct VfySceneCB {
                float camPosFog[4], sunDir[4], sunCol[4], pt0Pos[4], pt0Col[4], pt1Pos[4], pt1Col[4], fogCol[4];
            };
            struct VfyObjCB {
                float mvp[16], model[16], lightMvp[16], matParam[4], tintEmissive[4];
            };

            typedef HRESULT(WINAPI* PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*,
                ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
            HMODULE hComp = LoadLibraryA("d3dcompiler_47.dll");
            if (!hComp) hComp = LoadLibraryA("d3dcompiler_43.dll");
            auto pCompile = hComp ? (PFN_D3DCompile)GetProcAddress(hComp, "D3DCompile") : nullptr;

            ID3D11VertexShader* ctVs = nullptr;
            ID3D11VertexShader* ctShadowVs = nullptr;
            ID3D11PixelShader* ctPs = nullptr;
            ID3D11InputLayout* ctIl = nullptr;
            ID3D11Buffer* ctVb = nullptr;
            ID3D11Buffer* ctIb = nullptr;
            ID3D11Buffer* ctSceneCb = nullptr;
            ID3D11Buffer* ctObjCb = nullptr;
            ID3D11SamplerState* ctSampLin = nullptr;
            ID3D11SamplerState* ctSampPt = nullptr;
            ID3D11RasterizerState* ctRsShadow = nullptr;
            ID3D11RasterizerState* ctRsSolid = nullptr;
            ID3D11Texture2D* ctRtTex = nullptr;
            ID3D11RenderTargetView* ctRtv = nullptr;
            ID3D11Texture2D* ctStgTex = nullptr;
            ID3D11Texture2D* ctDsTex = nullptr;
            ID3D11DepthStencilView* ctDsv = nullptr;
            ID3D11Texture2D* ctShTex = nullptr;
            ID3D11DepthStencilView* ctShadowDsv = nullptr;
            ID3D11ShaderResourceView* ctShadowSrv = nullptr;
            ID3D11ShaderResourceView* ctDiff[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
            ID3D11ShaderResourceView* ctNorm[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};

            bool setupOk = (pCompile != nullptr);
            if (setupOk) {
                ID3DBlob* vsB = nullptr; ID3DBlob* psB = nullptr; ID3DBlob* svsB = nullptr; ID3DBlob* errB = nullptr;
                HRESULT h1 = pCompile(kDx11VfyCourtyardHlsl, std::strlen(kDx11VfyCourtyardHlsl), nullptr, nullptr, nullptr, "VSMain", "vs_4_0", 0, 0, &vsB, &errB);
                if (errB) { errB->Release(); errB = nullptr; }
                HRESULT h2 = pCompile(kDx11VfyCourtyardHlsl, std::strlen(kDx11VfyCourtyardHlsl), nullptr, nullptr, nullptr, "PSMain", "ps_4_0", 0, 0, &psB, &errB);
                if (errB) { errB->Release(); errB = nullptr; }
                HRESULT h3 = pCompile(kDx11VfyShadowHlsl, std::strlen(kDx11VfyShadowHlsl), nullptr, nullptr, nullptr, "ShadowVSMain", "vs_4_0", 0, 0, &svsB, &errB);
                if (errB) { errB->Release(); errB = nullptr; }
                if (FAILED(h1) || FAILED(h2) || FAILED(h3) || !vsB || !psB || !svsB) {
                    setupOk = false;
                } else {
                    D3D11_INPUT_ELEMENT_DESC ied[] = {
                        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
                        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                        { "TANGENT",  0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                    };
                    if (FAILED(dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &ctVs)) ||
                        FAILED(dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &ctPs)) ||
                        FAILED(dev->CreateVertexShader(svsB->GetBufferPointer(), svsB->GetBufferSize(), nullptr, &ctShadowVs)) ||
                        FAILED(dev->CreateInputLayout(ied, 4, vsB->GetBufferPointer(), vsB->GetBufferSize(), &ctIl))) {
                        setupOk = false;
                    }
                }
                if (vsB) vsB->Release();
                if (psB) psB->Release();
                if (svsB) svsB->Release();
            }

            CourtyardMeshBundle mesh = BuildCourtyardStaticGeometry(kDefaultTexSeed);
            std::vector<SceneDrawBatch> draws;
            CourtyardLights lights{};
            BuildCourtyardDrawList(mesh, kVerifyCameraTimeSec, draws, lights);

            if (setupOk) {
                D3D11_BUFFER_DESC vbd{ (UINT)(mesh.vertices.size() * sizeof(SceneVertex)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
                D3D11_SUBRESOURCE_DATA vsd{ mesh.vertices.data(), 0, 0 };
                D3D11_BUFFER_DESC ibd{ (UINT)(mesh.indices.size() * sizeof(uint16_t)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0 };
                D3D11_SUBRESOURCE_DATA isd{ mesh.indices.data(), 0, 0 };
                D3D11_BUFFER_DESC scd{ sizeof(VfySceneCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
                D3D11_BUFFER_DESC ocd{ sizeof(VfyObjCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
                if (FAILED(dev->CreateBuffer(&vbd, &vsd, &ctVb)) ||
                    FAILED(dev->CreateBuffer(&ibd, &isd, &ctIb)) ||
                    FAILED(dev->CreateBuffer(&scd, nullptr, &ctSceneCb)) ||
                    FAILED(dev->CreateBuffer(&ocd, nullptr, &ctObjCb))) {
                    setupOk = false;
                }
            }

            if (setupOk) {
                D3D11_SAMPLER_DESC sm{};
                sm.Filter = D3D11_FILTER_ANISOTROPIC;
                sm.MaxAnisotropy = 8;
                sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
                sm.MaxLOD = D3D11_FLOAT32_MAX;
                D3D11_SAMPLER_DESC sp{};
                sp.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
                sp.AddressU = sp.AddressV = sp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
                sp.MaxLOD = D3D11_FLOAT32_MAX;
                D3D11_RASTERIZER_DESC rso{};
                rso.FillMode = D3D11_FILL_SOLID;
                rso.CullMode = D3D11_CULL_BACK;
                rso.DepthClipEnable = TRUE;
                D3D11_RASTERIZER_DESC rsh = rso;
                rsh.DepthBias = 1500;
                rsh.SlopeScaledDepthBias = 1.5f;
                if (FAILED(dev->CreateSamplerState(&sm, &ctSampLin)) ||
                    FAILED(dev->CreateSamplerState(&sp, &ctSampPt)) ||
                    FAILED(dev->CreateRasterizerState(&rso, &ctRsSolid)) ||
                    FAILED(dev->CreateRasterizerState(&rsh, &ctRsShadow))) {
                    setupOk = false;
                }
            }

            if (setupOk) {
                D3D11_TEXTURE2D_DESC rtd{};
                rtd.Width = (UINT)kCourtyardVerifyW; rtd.Height = (UINT)kCourtyardVerifyH;
                rtd.MipLevels = 1; rtd.ArraySize = 1;
                rtd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                rtd.SampleDesc.Count = 1;
                rtd.Usage = D3D11_USAGE_DEFAULT;
                rtd.BindFlags = D3D11_BIND_RENDER_TARGET;
                D3D11_TEXTURE2D_DESC stgd = rtd;
                stgd.Usage = D3D11_USAGE_STAGING;
                stgd.BindFlags = 0;
                stgd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                D3D11_TEXTURE2D_DESC dsd = rtd;
                dsd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
                dsd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
                D3D11_TEXTURE2D_DESC shd{};
                shd.Width = (UINT)kCourtyardVerifyShadowRes; shd.Height = (UINT)kCourtyardVerifyShadowRes;
                shd.MipLevels = 1; shd.ArraySize = 1;
                shd.Format = DXGI_FORMAT_R32_TYPELESS;
                shd.SampleDesc.Count = 1;
                shd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

                if (FAILED(dev->CreateTexture2D(&rtd, nullptr, &ctRtTex)) ||
                    FAILED(dev->CreateRenderTargetView(ctRtTex, nullptr, &ctRtv)) ||
                    FAILED(dev->CreateTexture2D(&stgd, nullptr, &ctStgTex)) ||
                    FAILED(dev->CreateTexture2D(&dsd, nullptr, &ctDsTex)) ||
                    FAILED(dev->CreateDepthStencilView(ctDsTex, nullptr, &ctDsv)) ||
                    FAILED(dev->CreateTexture2D(&shd, nullptr, &ctShTex))) {
                    setupOk = false;
                } else {
                    D3D11_DEPTH_STENCIL_VIEW_DESC sdsv{};
                    sdsv.Format = DXGI_FORMAT_D32_FLOAT;
                    sdsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
                    D3D11_SHADER_RESOURCE_VIEW_DESC ssrv{};
                    ssrv.Format = DXGI_FORMAT_R32_FLOAT;
                    ssrv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                    ssrv.Texture2D.MipLevels = 1;
                    if (FAILED(dev->CreateDepthStencilView(ctShTex, &sdsv, &ctShadowDsv)) ||
                        FAILED(dev->CreateShaderResourceView(ctShTex, &ssrv, &ctShadowSrv))) {
                        setupOk = false;
                    }
                }
            }

            auto createSrv2D = [&](DXGI_FORMAT fmt, const void* ptr, UINT pitch) -> ID3D11ShaderResourceView* {
                D3D11_TEXTURE2D_DESC td{};
                td.Width = (UINT)kCourtyardVerifyTexRes;
                td.Height = (UINT)kCourtyardVerifyTexRes;
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = fmt;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_IMMUTABLE;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                D3D11_SUBRESOURCE_DATA initData{ ptr, pitch, 0 };
                ID3D11Texture2D* tex = nullptr;
                if (FAILED(dev->CreateTexture2D(&td, &initData, &tex)) || !tex) return nullptr;
                totalUploads++;
                ID3D11ShaderResourceView* srv = nullptr;
                dev->CreateShaderResourceView(tex, nullptr, &srv);
                tex->Release();
                return srv;
            };

            if (setupOk) {
                for (int mat = 0; mat < MAT_COUNT; mat++) {
                    std::vector<uint8_t> albedo, normal;
                    BuildCourtyardMaterialTextures((CourtyardMaterialId)mat, kCourtyardVerifyTexRes, kDefaultTexSeed, albedo, normal);
                    ctDiff[mat][MODE_RAW] = createSrv2D(DXGI_FORMAT_R8G8B8A8_UNORM, albedo.data(), (UINT)(kCourtyardVerifyTexRes * 4));
                    ctNorm[mat][MODE_RAW] = createSrv2D(DXGI_FORMAT_R8G8B8A8_UNORM, normal.data(), (UINT)(kCourtyardVerifyTexRes * 4));
                    if (!ctDiff[mat][MODE_RAW] || !ctNorm[mat][MODE_RAW]) { setupOk = false; break; }

                    if (needMode[MODE_BC1]) {
                        auto enc = EncodeImageBCn(MODE_BC1, albedo, kCourtyardVerifyTexRes, kCourtyardVerifyTexRes);
                        ctDiff[mat][MODE_BC1] = createSrv2D(DXGI_FORMAT_BC1_UNORM, enc.data(), (UINT)((kCourtyardVerifyTexRes / 4) * 8));
                    }
                    if (needMode[MODE_BC3]) {
                        auto enc = EncodeImageBCn(MODE_BC3, albedo, kCourtyardVerifyTexRes, kCourtyardVerifyTexRes);
                        ctDiff[mat][MODE_BC3] = createSrv2D(DXGI_FORMAT_BC3_UNORM, enc.data(), (UINT)((kCourtyardVerifyTexRes / 4) * 16));
                    }
                    if (needMode[MODE_BC5]) {
                        auto enc = EncodeImageBCn(MODE_BC5, normal, kCourtyardVerifyTexRes, kCourtyardVerifyTexRes);
                        ctNorm[mat][MODE_BC5] = createSrv2D(DXGI_FORMAT_BC5_UNORM, enc.data(), (UINT)((kCourtyardVerifyTexRes / 4) * 16));
                    }
                    if (needMode[MODE_BC7]) {
                        auto enc = EncodeImageBCn(MODE_BC7, albedo, kCourtyardVerifyTexRes, kCourtyardVerifyTexRes);
                        ctDiff[mat][MODE_BC7] = createSrv2D(DXGI_FORMAT_BC7_UNORM, enc.data(), (UINT)((kCourtyardVerifyTexRes / 4) * 16));
                    }
                }
            }

            auto renderDx11Courtyard = [&](TexMode mode, std::vector<float>* outRgba) -> bool {
                if (!setupOk) return false;
                for (int mat = 0; mat < MAT_COUNT; mat++) {
                    if (mode == MODE_BC5) {
                        if (!ctDiff[mat][MODE_RAW] || !ctNorm[mat][MODE_BC5]) return false;
                    } else if (mode != MODE_RAW) {
                        if (!ctDiff[mat][mode] || !ctNorm[mat][MODE_RAW]) return false;
                    } else {
                        if (!ctDiff[mat][MODE_RAW] || !ctNorm[mat][MODE_RAW]) return false;
                    }
                }

                float eye[3], tgt[3], up[3];
                EvaluateCourtyardCamera(kVerifyCameraTimeSec, eye, tgt, up);
                float view[16], proj[16], vpMat[16];
                MatLookAtLH({ eye[0], eye[1], eye[2] }, { tgt[0], tgt[1], tgt[2] }, { up[0], up[1], up[2] }, view);
                MatPerspLH(0.82f, (float)kCourtyardVerifyW / (float)kCourtyardVerifyH, 0.15f, 90.0f, proj);
                MatMul(view, proj, vpMat);

                Vec3 sDir = V3Norm({ lights.sunDir[0], lights.sunDir[1], lights.sunDir[2] });
                float lightView[16], lightProj[16], lightVP[16];
                MatLookAtLH(V3Scale(sDir, 20.0f), { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, lightView);
                MatOrthoLH(22.0f, 22.0f, 1.0f, 45.0f, lightProj);
                MatMul(lightView, lightProj, lightVP);

                VfySceneCB scb{};
                scb.camPosFog[0] = eye[0]; scb.camPosFog[1] = eye[1]; scb.camPosFog[2] = eye[2]; scb.camPosFog[3] = lights.fogDensity;
                scb.sunDir[0] = lights.sunDir[0]; scb.sunDir[1] = lights.sunDir[1]; scb.sunDir[2] = lights.sunDir[2];
                scb.sunCol[0] = lights.sunColor[0]; scb.sunCol[1] = lights.sunColor[1]; scb.sunCol[2] = lights.sunColor[2];
                scb.pt0Pos[0] = lights.pt0Pos[0]; scb.pt0Pos[1] = lights.pt0Pos[1]; scb.pt0Pos[2] = lights.pt0Pos[2];
                scb.pt0Col[0] = lights.pt0Color[0]; scb.pt0Col[1] = lights.pt0Color[1]; scb.pt0Col[2] = lights.pt0Color[2];
                scb.pt1Pos[0] = lights.pt1Pos[0]; scb.pt1Pos[1] = lights.pt1Pos[1]; scb.pt1Pos[2] = lights.pt1Pos[2];
                scb.pt1Col[0] = lights.pt1Color[0]; scb.pt1Col[1] = lights.pt1Color[1]; scb.pt1Col[2] = lights.pt1Color[2];
                scb.fogCol[0] = lights.fogColor[0]; scb.fogCol[1] = lights.fogColor[1]; scb.fogCol[2] = lights.fogColor[2];
                ctx->UpdateSubresource(ctSceneCb, 0, nullptr, &scb, 0, 0);

                UINT stride = sizeof(SceneVertex), offset = 0;
                ctx->IASetInputLayout(ctIl);
                ctx->IASetVertexBuffers(0, 1, &ctVb, &stride, &offset);
                ctx->IASetIndexBuffer(ctIb, DXGI_FORMAT_R16_UINT, 0);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->OMSetDepthStencilState(nullptr, 0);
                ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);

                ID3D11ShaderResourceView* nullSrvs[3] = { nullptr, nullptr, nullptr };
                ctx->PSSetShaderResources(0, 3, nullSrvs);

                // Shadow Pass
                D3D11_VIEWPORT svp{ 0.0f, 0.0f, (float)kCourtyardVerifyShadowRes, (float)kCourtyardVerifyShadowRes, 0.0f, 1.0f };
                ctx->RSSetViewports(1, &svp);
                ctx->RSSetState(ctRsShadow);
                ctx->OMSetRenderTargets(0, nullptr, ctShadowDsv);
                ctx->ClearDepthStencilView(ctShadowDsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
                ctx->VSSetShader(ctShadowVs, nullptr, 0);
                ctx->VSSetConstantBuffers(1, 1, &ctObjCb);
                ctx->PSSetShader(nullptr, nullptr, 0);
                for (const auto& d : draws) {
                    if (!d.castShadow) continue;
                    float lmvp[16];
                    MatMul(d.model, lightVP, lmvp);
                    VfyObjCB ocb{};
                    MatTranspose(lmvp, ocb.lightMvp);
                    ctx->UpdateSubresource(ctObjCb, 0, nullptr, &ocb, 0, 0);
                    ctx->DrawIndexed(d.indexCount, d.indexOffset, 0);
                }

                // Forward Pass
                D3D11_VIEWPORT vp{ 0.0f, 0.0f, (float)kCourtyardVerifyW, (float)kCourtyardVerifyH, 0.0f, 1.0f };
                ctx->RSSetViewports(1, &vp);
                ctx->RSSetState(ctRsSolid);
                ctx->OMSetRenderTargets(1, &ctRtv, ctDsv);
                const float clearCol[4] = { 0.043f, 0.055f, 0.078f, 1.0f };
                ctx->ClearRenderTargetView(ctRtv, clearCol);
                ctx->ClearDepthStencilView(ctDsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

                ctx->VSSetShader(ctVs, nullptr, 0);
                ctx->VSSetConstantBuffers(0, 1, &ctSceneCb);
                ctx->VSSetConstantBuffers(1, 1, &ctObjCb);
                ctx->PSSetShader(ctPs, nullptr, 0);
                ctx->PSSetConstantBuffers(0, 1, &ctSceneCb);
                ctx->PSSetConstantBuffers(1, 1, &ctObjCb);
                ID3D11SamplerState* samps[2] = { ctSampLin, ctSampPt };
                ctx->PSSetSamplers(0, 2, samps);
                ctx->PSSetShaderResources(2, 1, &ctShadowSrv);

                for (const auto& d : draws) {
                    float mvp[16], lmvp[16];
                    MatMul(d.model, vpMat, mvp);
                    MatMul(d.model, lightVP, lmvp);
                    VfyObjCB ocb{};
                    MatTranspose(mvp, ocb.mvp);
                    MatTranspose(d.model, ocb.model);
                    MatTranspose(lmvp, ocb.lightMvp);
                    ocb.matParam[0] = d.roughness;
                    ocb.matParam[1] = d.metallic;
                    ocb.matParam[2] = (float)kCourtyardVerifyShadowRes;
                    ocb.matParam[3] = 1.0f;
                    ocb.tintEmissive[0] = d.tint[0];
                    ocb.tintEmissive[1] = d.tint[1];
                    ocb.tintEmissive[2] = d.tint[2];
                    ocb.tintEmissive[3] = d.emissive;
                    ctx->UpdateSubresource(ctObjCb, 0, nullptr, &ocb, 0, 0);

                    ID3D11ShaderResourceView* diffSrv = (mode == MODE_BC5) ? ctDiff[d.mat][MODE_RAW] : ctDiff[d.mat][mode];
                    ID3D11ShaderResourceView* normSrv = (mode == MODE_BC5) ? ctNorm[d.mat][MODE_BC5] : ctNorm[d.mat][MODE_RAW];
                    ID3D11ShaderResourceView* pair[2] = { diffSrv, normSrv };
                    ctx->PSSetShaderResources(0, 2, pair);
                    ctx->DrawIndexed(d.indexCount, d.indexOffset, 0);
                }

                ctx->PSSetShaderResources(0, 3, nullSrvs);
                ctx->OMSetRenderTargets(0, nullptr, nullptr);
                ctx->CopyResource(ctStgTex, ctRtTex);

                D3D11_MAPPED_SUBRESOURCE mapped{};
                if (FAILED(ctx->Map(ctStgTex, 0, D3D11_MAP_READ, 0, &mapped)) || !mapped.pData) return false;
                *outRgba = Rgba8BytesToFloatRgba(static_cast<const uint8_t*>(mapped.pData),
                                                 kCourtyardVerifyW, kCourtyardVerifyH, (int)mapped.RowPitch);
                ctx->Unmap(ctStgTex, 0);
                return !outRgba->empty();
            };

            std::vector<float> refRgba;
            bool refOk = renderDx11Courtyard(MODE_RAW, &refRgba);
            for (const auto& sp : specs) {
                if (!needMode[sp.texMode]) continue;
                if (progress) progress->BeginCase(sp.caseName, sp.diagFmt, "courtyard");
                contentHash = Fnv1aStr(contentHash, sp.caseName);
                double t0 = CourtyardSteadyNowMs();
                if (!refOk) {
                    recordRow(MakeCourtyardFailedRow(sp, "courtyard_render_failed", (int)(CourtyardSteadyNowMs() - t0)), false);
                    continue;
                }
                std::vector<float> gpuRgba;
                bool gpuOk = renderDx11Courtyard(sp.texMode, &gpuRgba);
                int ms = (int)(CourtyardSteadyNowMs() - t0);
                if (!gpuOk) {
                    recordRow(MakeCourtyardFailedRow(sp, "courtyard_render_failed", ms), false);
                    continue;
                }
                ResultRow r = EvaluateCourtyardComparison(
                    sp, refRgba.data(), gpuRgba.data(),
                    kCourtyardVerifyW, kCourtyardVerifyH, ms,
                    "dx11", VariantArchTag(), opt.dump_png);
                if (!capOkMode[sp.texMode]) r.forced = true;
                recordRow(r, false);
            }

            for (int m = 0; m < MAT_COUNT; m++) {
                for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
                    if (ctDiff[m][i]) ctDiff[m][i]->Release();
                    if (ctNorm[m][i]) ctNorm[m][i]->Release();
                }
            }
            if (ctShadowSrv) ctShadowSrv->Release();
            if (ctShadowDsv) ctShadowDsv->Release();
            if (ctShTex) ctShTex->Release();
            if (ctDsv) ctDsv->Release();
            if (ctDsTex) ctDsTex->Release();
            if (ctStgTex) ctStgTex->Release();
            if (ctRtv) ctRtv->Release();
            if (ctRtTex) ctRtTex->Release();
            if (ctRsShadow) ctRsShadow->Release();
            if (ctRsSolid) ctRsSolid->Release();
            if (ctSampPt) ctSampPt->Release();
            if (ctSampLin) ctSampLin->Release();
            if (ctObjCb) ctObjCb->Release();
            if (ctSceneCb) ctSceneCb->Release();
            if (ctIb) ctIb->Release();
            if (ctVb) ctVb->Release();
            if (ctIl) ctIl->Release();
            if (ctShadowVs) ctShadowVs->Release();
            if (ctPs) ctPs->Release();
            if (ctVs) ctVs->Release();
        }
    }

    char metaBuf[128];
    std::snprintf(metaBuf, sizeof(metaBuf), "# content=fnv1a:%08x uploads=%d", (unsigned)contentHash, totalUploads);
    emitLine(metaBuf);
    emitLine(FormatEngageResultComment("dx11", CollectDxvkEngageInfo(API_DX11)));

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

} // namespace bcn
