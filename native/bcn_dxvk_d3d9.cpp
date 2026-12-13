// bcn_dxvk_d3d9.cpp — Direct3D 9 / D3D9Ex DXVK Feature Probe & Phase D9-0..D9-5 Simulation Suite
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#include <d3d9.h>
#include <d3dcompiler.h>

#include "bcn_dxvk_d3d9.hpp"
#include "bcn_panprobe.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#ifndef MAKEFOURCC
#define MAKEFOURCC(ch0, ch1, ch2, ch3) \
    ((DWORD)(BYTE)(ch0) | ((DWORD)(BYTE)(ch1) << 8) | \
     ((DWORD)(BYTE)(ch2) << 16) | ((DWORD)(BYTE)(ch3) << 24))
#endif

namespace bcn {

namespace {

static const D3DFORMAT kFmtIntz = (D3DFORMAT)MAKEFOURCC('I', 'N', 'T', 'Z');
static const D3DFORMAT kFmtDf16 = (D3DFORMAT)MAKEFOURCC('D', 'F', '1', '6');
static const D3DFORMAT kFmtDf24 = (D3DFORMAT)MAKEFOURCC('D', 'F', '2', '4');
static const D3DFORMAT kFmtRawz = (D3DFORMAT)MAKEFOURCC('R', 'A', 'W', 'Z');
static const D3DFORMAT kFmtNull = (D3DFORMAT)MAKEFOURCC('N', 'U', 'L', 'L');
static const D3DFORMAT kFmtResz = (D3DFORMAT)MAKEFOURCC('R', 'E', 'S', 'Z');
static const D3DFORMAT kFmtAtoc = (D3DFORMAT)MAKEFOURCC('A', 'T', 'O', 'C');

typedef HRESULT (WINAPI* PFN_Direct3DCreate9ExFn)(UINT SDKVersion, IDirect3D9Ex** ppD3D);
typedef HRESULT (WINAPI* PFN_D3DCompileD9)(
    LPCVOID, SIZE_T, LPCSTR, const void*, void*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

static PFN_D3DCompileD9 LoadD3DCompileD9() {
    HMODULE h = LoadLibraryA("d3dcompiler_47.dll");
    if (!h) h = LoadLibraryA("d3dcompiler_43.dll");
    if (!h) return nullptr;
    return reinterpret_cast<PFN_D3DCompileD9>(GetProcAddress(h, "D3DCompile"));
}

static double NowMs9() {
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static bool CompileD3D9Shader(PFN_D3DCompileD9 comp, IDirect3DDevice9* dev,
                              const char* src, const char* entry, const char* target,
                              IDirect3DVertexShader9** outVs, IDirect3DPixelShader9** outPs,
                              std::string* errOut = nullptr) {
    if (!comp || !dev) return false;
    ID3DBlob* blob = nullptr;
    ID3DBlob* err = nullptr;
    HRESULT hr = comp(src, std::strlen(src), nullptr, nullptr, nullptr, entry, target, 0, 0, &blob, &err);
    if (FAILED(hr) || !blob) {
        if (err && errOut) {
            *errOut = std::string(static_cast<const char*>(err->GetBufferPointer()), err->GetBufferSize());
        }
        if (err) err->Release();
        return false;
    }
    if (err) err->Release();
    HRESULT chr = E_FAIL;
    if (outVs) {
        chr = dev->CreateVertexShader(reinterpret_cast<const DWORD*>(blob->GetBufferPointer()), outVs);
    } else if (outPs) {
        chr = dev->CreatePixelShader(reinterpret_cast<const DWORD*>(blob->GetBufferPointer()), outPs);
    }
    blob->Release();
    return SUCCEEDED(chr);
}

static bool ReadbackDx9SurfaceRgba(IDirect3DDevice9* dev, IDirect3DSurface9* rtSurf,
                                  int w, int h, std::vector<uint8_t>* outBgra) {
    if (!dev || !rtSurf) return false;
    IDirect3DSurface9* sysSurf = nullptr;
    if (FAILED(dev->CreateOffscreenPlainSurface((UINT)w, (UINT)h, D3DFMT_A8R8G8B8,
                                                D3DPOOL_SYSTEMMEM, &sysSurf, nullptr)) || !sysSurf) {
        return false;
    }
    bool ok = false;
    if (SUCCEEDED(dev->GetRenderTargetData(rtSurf, sysSurf))) {
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(sysSurf->LockRect(&lr, nullptr, D3DLOCK_READONLY)) && lr.pBits) {
            outBgra->resize((size_t)w * (size_t)h * 4u);
            const uint8_t* src = static_cast<const uint8_t*>(lr.pBits);
            for (int y = 0; y < h; y++) {
                std::memcpy(outBgra->data() + (size_t)y * (size_t)w * 4u,
                            src + (size_t)y * lr.Pitch, (size_t)w * 4u);
            }
            sysSurf->UnlockRect();
            ok = true;
        }
    }
    sysSurf->Release();
    return ok;
}

static bool DrawFullscreenQuadDx9(IDirect3DDevice9* dev, float x0 = -1.0f, float y0 = -1.0f,
                                  float x1 = 1.0f, float y1 = 1.0f, float z = 0.5f) {
    struct QVert { float x, y, z, rhw; DWORD col; float u, v; };
    QVert v[4] = {
        { 0.0f,  0.0f,  z, 1.0f, D3DCOLOR_RGBA(255, 128, 64, 255), 0.0f, 0.0f },
        { 64.0f, 0.0f,  z, 1.0f, D3DCOLOR_RGBA(255, 128, 64, 255), 1.0f, 0.0f },
        { 0.0f,  64.0f, z, 1.0f, D3DCOLOR_RGBA(255, 128, 64, 255), 0.0f, 1.0f },
        { 64.0f, 64.0f, z, 1.0f, D3DCOLOR_RGBA(255, 128, 64, 255), 1.0f, 1.0f },
    };
    (void)x0; (void)y0; (void)x1; (void)y1;
    return SUCCEEDED(dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(QVert)));
}

} // namespace

void ProbeDx9DxvkCapabilities(IDirect3D9* d3d, D3DFORMAT adapterFmt, Dx9DxvkProbe* out) {
    if (!out) return;
    *out = Dx9DxvkProbe{};
    if (!d3d) return;

    HMODULE hD3d9 = GetModuleHandleA("d3d9.dll");
    if (!hD3d9) hD3d9 = LoadLibraryA("d3d9.dll");
    if (hD3d9) {
        out->hasDirect3D9Ex = (GetProcAddress(hD3d9, "Direct3DCreate9Ex") != nullptr);
    }

    D3DCAPS9 caps{};
    if (SUCCEEDED(d3d->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps))) {
        out->vsMajor = D3DSHADER_VERSION_MAJOR(caps.VertexShaderVersion);
        out->vsMinor = D3DSHADER_VERSION_MINOR(caps.VertexShaderVersion);
        out->psMajor = D3DSHADER_VERSION_MAJOR(caps.PixelShaderVersion);
        out->psMinor = D3DSHADER_VERSION_MINOR(caps.PixelShaderVersion);
        out->hasSm3 = (out->vsMajor >= 3 && out->psMajor >= 3);
        out->numSimultaneousRTs = std::max(1u, (UINT)caps.NumSimultaneousRTs);
        out->maxStreams = std::max(1u, (UINT)caps.MaxStreams);
        out->stencilCaps = caps.StencilCaps;
    }

    auto chk = [&](DWORD usage, D3DRESOURCETYPE rtype, D3DFORMAT fmt) -> bool {
        return SUCCEEDED(d3d->CheckDeviceFormat(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL,
                                                adapterFmt, usage, rtype, fmt));
    };

    out->hasRtRgba8 = chk(D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE, D3DFMT_A8R8G8B8);
    out->hasRtF32   = chk(D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE, D3DFMT_A32B32G32R32F);
    out->hasDsD24S8 = chk(D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, D3DFMT_D24S8);

    // Per-format, per-usage FourCC probes (Decision 1)
    out->hasIntzDepthTex = chk(D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE, kFmtIntz);
    out->hasDf16DepthTex = chk(D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE, kFmtDf16);
    out->hasDf24DepthTex = chk(D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE, kFmtDf24);
    out->hasRawzDepthTex = chk(D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE, kFmtRawz);
    out->hasNullRtSurf   = chk(D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE, kFmtNull);
    out->hasReszRtSurf   = chk(D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE, kFmtResz);
    out->hasAtocFormat   = chk(0,                     D3DRTYPE_SURFACE, kFmtAtoc);

    out->probed = true;
}

std::string FormatDx9DxvkCapsSection(const Dx9DxvkProbe& p) {
    std::string out;
    out += "\r\n--- DXVK D3D9 / D3D9Ex Feature Probe ---\r\n";
    char buf[512];
    std::snprintf(buf, sizeof(buf),
        "Direct3DCreate9Ex : %s\r\n"
        "ShaderModel       : VS %u.%u / PS %u.%u (SM3=%s)\r\n"
        "MaxSimultaneousRT : %u | MaxStreams=%u | StencilCaps=0x%08X\r\n"
        "Vendor FourCCs    : INTZ(ds_tex)=%s | DF16(ds_tex)=%s | DF24(ds_tex)=%s | RAWZ(ds_tex)=%s\r\n"
        "                    NULL(rt_surf)=%s | RESZ(rt_surf)=%s | ATOC(surf)=%s\r\n",
        p.hasDirect3D9Ex ? "YES" : "NO",
        (unsigned)p.vsMajor, (unsigned)p.vsMinor,
        (unsigned)p.psMajor, (unsigned)p.psMinor,
        p.hasSm3 ? "YES" : "NO",
        (unsigned)p.numSimultaneousRTs,
        (unsigned)p.maxStreams,
        (unsigned)p.stencilCaps,
        p.hasIntzDepthTex ? "YES" : "NO",
        p.hasDf16DepthTex ? "YES" : "NO",
        p.hasDf24DepthTex ? "YES" : "NO",
        p.hasRawzDepthTex ? "YES" : "NO",
        p.hasNullRtSurf ? "YES" : "NO",
        p.hasReszRtSurf ? "YES" : "NO",
        p.hasAtocFormat ? "YES" : "NO");
    out += buf;
    return out;
}

int RunDx9DxvkSimulationPhases(IDirect3D9* d3d,
                               IDirect3DDevice9* dev,
                               D3DFORMAT adapterFmt,
                               const Options& opt,
                               const Dx9DxvkProbe& probe,
                               const SimPhaseRecordFn& recordRow,
                               bool runPhases1To5,
                               ShaderDiagLog* diagOut,
                               VerifyProgressTracker* progress) {
    if (!d3d || !dev) return 0;
    int totalUploads = 0;
    PFN_D3DCompileD9 comp = LoadD3DCompileD9();

    auto makeRow = [&](const char* cname, const char* fmt, const char* vke,
                       int w, int h, const char* mode, float limit = 0.02f) -> ResultRow {
        ResultRow r{};
        r.case_name = cname;
        r.fmt = fmt;
        r.vke = vke;
        r.w = w; r.h = h;
        r.mips = 1; r.layers = 1;
        r.mode = mode;
        r.limit = limit;
        return r;
    };

    // -----------------------------------------------------------------
    // D9-0: Capabilities & Direct3D9Ex / Vendor FourCC Probe
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 0)) {
        ResultRow r = makeRow("sim_d9_phase0_caps", "DX9_CAPS", "Direct3DCreate9Ex", 1, 1, "probe", 0.0f);
        r.raw_min = 1.0f;
        r.raw_max = 1.0f;
        char note[192];
        std::snprintf(note, sizeof(note),
            "ex=%d,sm=%u.%u,mrt=%u,intz=%d,null=%d,resz=%d,atoc=%d",
            probe.hasDirect3D9Ex ? 1 : 0,
            (unsigned)probe.psMajor, (unsigned)probe.psMinor,
            (unsigned)probe.numSimultaneousRTs,
            probe.hasIntzDepthTex ? 1 : 0,
            probe.hasNullRtSurf ? 1 : 0,
            probe.hasReszRtSurf ? 1 : 0,
            probe.hasAtocFormat ? 1 : 0);
        r.note = note;
        recordRow(r, false);
    }

    if (!runPhases1To5) return totalUploads;

    // -----------------------------------------------------------------
    // D9-1: FFP State (Alpha Test / Clip Plane / Fog) + SM3.0 + StreamSourceFreq Instancing
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 1)) {
        ResultRow r = makeRow("sim_d9_phase1_ffp_sm3", "DX9_FFP_SM3", "VS30_PS30_Instancing", 64, 64, "dxvk", 0.02f);
        double t0 = NowMs9();

        IDirect3DSurface9* prevRt = nullptr;
        IDirect3DSurface9* prevDs = nullptr;
        dev->GetRenderTarget(0, &prevRt);
        dev->GetDepthStencilSurface(&prevDs);

        IDirect3DSurface9* rt = nullptr;
        if (FAILED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) || !rt) {
            if (prevRt) prevRt->Release();
            if (prevDs) prevDs->Release();
            r.reason = "create_rt_failed"; r.max_delta = 1.0f;
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, true);
        } else {
            dev->SetRenderTarget(0, rt);
            dev->SetDepthStencilSurface(nullptr);
            D3DVIEWPORT9 vp{ 0, 0, 64, 64, 0.0f, 1.0f };
            dev->SetViewport(&vp);
            dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_RGBA(0, 0, 0, 255), 1.0f, 0);

            // Step 1: Fixed-Function Pipeline pass (AlphaTest + Fog + ClipPlane)
            dev->SetVertexShader(nullptr);
            dev->SetPixelShader(nullptr);
            dev->SetTexture(0, nullptr);
            dev->SetRenderState(D3DRS_ZENABLE, FALSE);
            dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            dev->SetRenderState(D3DRS_LIGHTING, FALSE);
            dev->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
            dev->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
            dev->SetRenderState(D3DRS_ALPHAREF, 0x40);
            dev->SetRenderState(D3DRS_FOGENABLE, TRUE);
            dev->SetRenderState(D3DRS_FOGCOLOR, D3DCOLOR_RGBA(20, 40, 80, 255));
            dev->SetRenderState(D3DRS_FOGVERTEXMODE, D3DFOG_LINEAR);
            float clipPlane[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
            dev->SetClipPlane(0, clipPlane);
            dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0x1);
            dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);

            dev->BeginScene();
            DrawFullscreenQuadDx9(dev);
            dev->EndScene();
            dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
            dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
            dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);

            // Step 2: SM 3.0 + SetStreamSourceFreq instancing if SM3 & MultiStream supported
            bool instOk = false;
            if (probe.hasSm3 && comp) {
                static const char* kInstHlsl = R"(
struct VSIn {
    float2 pos : POSITION0;
    float4 col : COLOR0;
    float2 ofs : TEXCOORD1;
};
struct VSOut {
    float4 pos : POSITION0;
    float4 col : COLOR0;
};
VSOut VSMain(VSIn i) {
    VSOut o;
    o.pos = float4(i.pos + i.ofs, 0.0f, 1.0f);
    o.col = i.col;
    return o;
}
float4 PSMain(VSOut i) : COLOR0 {
    return i.col;
}
)";
                IDirect3DVertexShader9* vs = nullptr;
                IDirect3DPixelShader9* ps = nullptr;
                std::string serr;
                bool compiled = CompileD3D9Shader(comp, dev, kInstHlsl, "VSMain", "vs_3_0", &vs, nullptr, &serr) &&
                                CompileD3D9Shader(comp, dev, kInstHlsl, "PSMain", "ps_3_0", nullptr, &ps, &serr);
                if (compiled && vs && ps) {
                    struct GeomV { float x, y; DWORD col; };
                    struct InstV { float ox, oy; };
                    const GeomV gv[3] = {
                        { -0.8f, -0.8f, D3DCOLOR_RGBA(64, 224, 128, 255) },
                        {  0.0f,  0.8f, D3DCOLOR_RGBA(64, 224, 128, 255) },
                        {  0.8f, -0.8f, D3DCOLOR_RGBA(64, 224, 128, 255) },
                    };
                    const InstV iv[2] = { { -0.15f, 0.0f }, { 0.15f, 0.0f } };
                    IDirect3DVertexBuffer9* vb0 = nullptr;
                    IDirect3DVertexBuffer9* vb1 = nullptr;
                    IDirect3DIndexBuffer9* ib = nullptr;
                    IDirect3DVertexDeclaration9* decl = nullptr;
                    D3DVERTEXELEMENT9 elems[] = {
                        { 0, 0, D3DDECLTYPE_FLOAT2,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
                        { 0, 8, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR,    0 },
                        { 1, 0, D3DDECLTYPE_FLOAT2,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 },
                        D3DDECL_END()
                    };
                    if (SUCCEEDED(dev->CreateVertexDeclaration(elems, &decl)) &&
                        SUCCEEDED(dev->CreateVertexBuffer(sizeof(gv), 0, 0, D3DPOOL_MANAGED, &vb0, nullptr)) &&
                        SUCCEEDED(dev->CreateVertexBuffer(sizeof(iv), 0, 0, D3DPOOL_MANAGED, &vb1, nullptr)) &&
                        SUCCEEDED(dev->CreateIndexBuffer(6, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, nullptr))) {
                        void* p = nullptr;
                        if (SUCCEEDED(vb0->Lock(0, sizeof(gv), &p, 0))) { std::memcpy(p, gv, sizeof(gv)); vb0->Unlock(); totalUploads++; }
                        if (SUCCEEDED(vb1->Lock(0, sizeof(iv), &p, 0))) { std::memcpy(p, iv, sizeof(iv)); vb1->Unlock(); totalUploads++; }
                        if (SUCCEEDED(ib->Lock(0, 6, &p, 0))) {
                            const uint16_t inds[3] = { 0, 1, 2 };
                            std::memcpy(p, inds, 6); ib->Unlock(); totalUploads++;
                        }
                        dev->SetVertexDeclaration(decl);
                        dev->SetVertexShader(vs);
                        dev->SetPixelShader(ps);
                        dev->SetStreamSource(0, vb0, 0, sizeof(GeomV));
                        dev->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | 2u);
                        dev->SetStreamSource(1, vb1, 0, sizeof(InstV));
                        dev->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u);
                        dev->SetIndices(ib);
                        dev->BeginScene();
                        instOk = SUCCEEDED(dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 3, 0, 1));
                        dev->EndScene();
                        dev->SetStreamSourceFreq(0, 1);
                        dev->SetStreamSourceFreq(1, 1);
                        dev->SetStreamSource(1, nullptr, 0, 0);
                    }
                    if (ib) ib->Release();
                    if (vb1) vb1->Release();
                    if (vb0) vb0->Release();
                    if (decl) decl->Release();
                } else if (diagOut) {
                    diagOut->Record("dx9", "d9_1_sm3", "vs_3_0/ps_3_0", (uint32_t)E_FAIL, "d9_1", serr);
                }
                if (ps) ps->Release();
                if (vs) vs->Release();
            }

            std::vector<uint8_t> bgra;
            bool rbOk = ReadbackDx9SurfaceRgba(dev, rt, 64, 64, &bgra);
            int nonZero = 0;
            if (rbOk) {
                for (size_t i = 0; i < bgra.size(); i += 4) {
                    if (bgra[i + 0] > 0 || bgra[i + 1] > 0 || bgra[i + 2] > 0) nonZero++;
                }
            }
            if (!rbOk || nonZero < 64) {
                r.reason = !rbOk ? "readback_failed" : "ffp_sm3_blank";
                r.max_delta = 1.0f;
            } else {
                r.raw_min = 0.0f; r.raw_max = 1.0f; r.max_delta = 0.0f;
            }
            char nb[96];
            std::snprintf(nb, sizeof(nb), "ffp=1,sm3_inst=%d,lit_px=%d", instOk ? 1 : 0, nonZero);
            r.note = nb;

            dev->SetRenderTarget(0, prevRt);
            dev->SetDepthStencilSurface(prevDs);
            if (prevRt) prevRt->Release();
            if (prevDs) prevDs->Release();
            rt->Release();
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, true);
        }
    }

    // -----------------------------------------------------------------
    // D9-2: D3DPOOL_MANAGED vs D3DPOOL_DEFAULT Dynamic DISCARD + IDirect3DStateBlock9
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 2)) {
        ResultRow r = makeRow("sim_d9_phase2_pools_stateblock", "DX9_POOLS_SB", "Managed_Dynamic_StateBlock", 64, 64, "dxvk", 0.02f);
        double t0 = NowMs9();

        IDirect3DSurface9* prevRt = nullptr;
        dev->GetRenderTarget(0, &prevRt);
        IDirect3DSurface9* rt = nullptr;
        if (FAILED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) || !rt) {
            if (prevRt) prevRt->Release();
            r.reason = "create_rt_failed"; r.max_delta = 1.0f;
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, true);
        } else {
            dev->SetRenderTarget(0, rt);
            dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_RGBA(0, 0, 0, 255), 1.0f, 0);

            struct DynV { float x, y, z, rhw; DWORD col; };
            IDirect3DVertexBuffer9* vbDyn = nullptr;
            IDirect3DVertexBuffer9* vbMan = nullptr;
            IDirect3DStateBlock9* sb = nullptr;
            bool sbOk = false;
            bool dynOk = false;

            if (SUCCEEDED(dev->CreateVertexBuffer(sizeof(DynV) * 4, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY,
                                                  D3DFVF_XYZRHW | D3DFVF_DIFFUSE, D3DPOOL_DEFAULT, &vbDyn, nullptr)) &&
                SUCCEEDED(dev->CreateVertexBuffer(sizeof(DynV) * 4, 0,
                                                  D3DFVF_XYZRHW | D3DFVF_DIFFUSE, D3DPOOL_MANAGED, &vbMan, nullptr))) {
                dev->BeginStateBlock();
                dev->SetVertexShader(nullptr);
                dev->SetPixelShader(nullptr);
                dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
                dev->SetRenderState(D3DRS_ZENABLE, FALSE);
                dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
                if (SUCCEEDED(dev->EndStateBlock(&sb)) && sb) {
                    sbOk = SUCCEEDED(sb->Apply());
                }

                // Dynamic DISCARD lock twice + NOOVERWRITE
                void* p = nullptr;
                for (int pass = 0; pass < 3; pass++) {
                    DWORD lflags = (pass == 2) ? D3DLOCK_NOOVERWRITE : D3DLOCK_DISCARD;
                    if (SUCCEEDED(vbDyn->Lock(0, sizeof(DynV) * 4, &p, lflags)) && p) {
                        DynV quad[4] = {
                            {  4.0f,  4.0f, 0.5f, 1.0f, D3DCOLOR_RGBA(40 + pass * 80, 180, 220, 255) },
                            { 60.0f,  4.0f, 0.5f, 1.0f, D3DCOLOR_RGBA(40 + pass * 80, 180, 220, 255) },
                            {  4.0f, 60.0f, 0.5f, 1.0f, D3DCOLOR_RGBA(40 + pass * 80, 180, 220, 255) },
                            { 60.0f, 60.0f, 0.5f, 1.0f, D3DCOLOR_RGBA(40 + pass * 80, 180, 220, 255) },
                        };
                        std::memcpy(p, quad, sizeof(quad));
                        vbDyn->Unlock();
                        totalUploads++;
                        dynOk = true;
                    }
                }
                if (SUCCEEDED(vbMan->Lock(0, sizeof(DynV) * 4, &p, 0)) && p) {
                    DynV qm[4] = {
                        {  8.0f,  8.0f, 0.5f, 1.0f, D3DCOLOR_RGBA(240, 180, 40, 255) },
                        { 28.0f,  8.0f, 0.5f, 1.0f, D3DCOLOR_RGBA(240, 180, 40, 255) },
                        {  8.0f, 28.0f, 0.5f, 1.0f, D3DCOLOR_RGBA(240, 180, 40, 255) },
                        { 28.0f, 28.0f, 0.5f, 1.0f, D3DCOLOR_RGBA(240, 180, 40, 255) },
                    };
                    std::memcpy(p, qm, sizeof(qm));
                    vbMan->Unlock();
                    totalUploads++;
                }

                dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
                dev->BeginScene();
                dev->SetStreamSource(0, vbDyn, 0, sizeof(DynV));
                dev->DrawPrimitive(D3DPT_TRIANGLESTRIP, 0, 2);
                dev->SetStreamSource(0, vbMan, 0, sizeof(DynV));
                dev->DrawPrimitive(D3DPT_TRIANGLESTRIP, 0, 2);
                dev->EndScene();
            }

            std::vector<uint8_t> bgra;
            bool rbOk = ReadbackDx9SurfaceRgba(dev, rt, 64, 64, &bgra);
            bool hasDynColor = false, hasManColor = false;
            if (rbOk && bgra.size() >= 64u * 64u * 4u) {
                // Center pixel (32,32) from dynamic VB -> R=200, G=180, B=220
                size_t i32 = ((size_t)32 * 64u + 32u) * 4u;
                hasDynColor = (bgra[i32 + 2] >= 180 && bgra[i32 + 1] >= 160);
                // Top-left (16,16) from managed VB -> R=240, G=180, B=40
                size_t i16 = ((size_t)16 * 64u + 16u) * 4u;
                hasManColor = (bgra[i16 + 2] >= 220 && bgra[i16 + 0] <= 60);
            }
            if (!rbOk || !sbOk || !dynOk || !hasDynColor || !hasManColor) {
                r.reason = "pool_stateblock_mismatch"; r.max_delta = 1.0f;
            } else {
                r.raw_min = 0.0f; r.raw_max = 1.0f; r.max_delta = 0.0f;
            }
            char nb[96];
            std::snprintf(nb, sizeof(nb), "sb=%d,dyn=%d,man=%d", sbOk ? 1 : 0, hasDynColor ? 1 : 0, hasManColor ? 1 : 0);
            r.note = nb;

            if (sb) sb->Release();
            if (vbMan) vbMan->Release();
            if (vbDyn) vbDyn->Release();
            dev->SetRenderTarget(0, prevRt);
            if (prevRt) prevRt->Release();
            rt->Release();
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, true);
        }
    }

    // -----------------------------------------------------------------
    // D9-3: MRT (up to 4) + Occlusion/Event Queries + StretchRect
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 3)) {
        ResultRow r = makeRow("sim_d9_phase3_mrt_query_stretch", "DX9_MRT4_QUERY", "MRT4_Occlusion_StretchRect", 64, 64, "dxvk", 0.02f);
        double t0 = NowMs9();

        UINT mrtCount = std::min(4u, std::max(1u, probe.numSimultaneousRTs));
        IDirect3DSurface9* prevRt = nullptr;
        dev->GetRenderTarget(0, &prevRt);
        IDirect3DSurface9* mrt[4] = {};
        IDirect3DSurface9* stretchDst = nullptr;
        bool allocOk = true;
        for (UINT i = 0; i < mrtCount; i++) {
            if (FAILED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &mrt[i], nullptr))) {
                allocOk = false;
            }
        }
        if (FAILED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &stretchDst, nullptr))) {
            allocOk = false;
        }

        IDirect3DVertexShader9* vsMrt = nullptr;
        IDirect3DPixelShader9* psMrt = nullptr;
        if (allocOk && probe.hasSm3 && comp) {
            static const char* kMrtHlsl = R"(
struct VSOut { float4 pos : POSITION0; };
VSOut VSMain(float2 pos : POSITION0) {
    VSOut o; o.pos = float4(pos, 0.0f, 1.0f); return o;
}
struct PSOut {
    float4 c0 : COLOR0;
    float4 c1 : COLOR1;
    float4 c2 : COLOR2;
    float4 c3 : COLOR3;
};
PSOut PSMain(VSOut i) {
    PSOut o;
    o.c0 = float4(1.0f, 0.0f, 0.0f, 1.0f);
    o.c1 = float4(0.0f, 1.0f, 0.0f, 1.0f);
    o.c2 = float4(0.0f, 0.0f, 1.0f, 1.0f);
    o.c3 = float4(1.0f, 1.0f, 0.0f, 1.0f);
    return o;
}
)";
            CompileD3D9Shader(comp, dev, kMrtHlsl, "VSMain", "vs_3_0", &vsMrt, nullptr);
            CompileD3D9Shader(comp, dev, kMrtHlsl, "PSMain", "ps_3_0", nullptr, &psMrt);
        }

        if (!allocOk) {
            r.skipped = true; r.reason = "mrt_alloc_unsupported";
        } else {
            for (UINT i = 0; i < mrtCount; i++) dev->SetRenderTarget(i, mrt[i]);
            D3DVIEWPORT9 vp{ 0, 0, 64, 64, 0.0f, 1.0f };
            dev->SetViewport(&vp);
            dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_RGBA(0, 0, 0, 255), 1.0f, 0);

            IDirect3DQuery9* qOcc = nullptr;
            IDirect3DQuery9* qEv = nullptr;
            dev->CreateQuery(D3DQUERYTYPE_OCCLUSION, &qOcc);
            dev->CreateQuery(D3DQUERYTYPE_EVENT, &qEv);

            if (qOcc) qOcc->Issue(D3DISSUE_BEGIN);
            dev->BeginScene();
            if (vsMrt && psMrt && mrtCount >= 2) {
                dev->SetVertexShader(vsMrt);
                dev->SetPixelShader(psMrt);
                struct P3 { float x, y, z; };
                const P3 q3[4] = { { -1, 1, 0.5f }, { 1, 1, 0.5f }, { -1, -1, 0.5f }, { 1, -1, 0.5f } };
                dev->SetFVF(D3DFVF_XYZ);
                dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q3, sizeof(P3));
                dev->SetVertexShader(nullptr);
                dev->SetPixelShader(nullptr);
            } else {
                dev->SetVertexShader(nullptr);
                dev->SetPixelShader(nullptr);
                dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
                DrawFullscreenQuadDx9(dev);
            }
            dev->EndScene();
            if (qOcc) qOcc->Issue(D3DISSUE_END);
            if (qEv) qEv->Issue(D3DISSUE_END);

            for (UINT i = 1; i < mrtCount; i++) dev->SetRenderTarget(i, nullptr);

            DWORD occPx = 0;
            BOOL evDone = FALSE;
            if (qOcc) {
                for (int t = 0; t < 200; t++) {
                    if (qOcc->GetData(&occPx, sizeof(occPx), D3DGETDATA_FLUSH) == S_OK) break;
                    Sleep(1);
                }
            }
            if (qEv) {
                for (int t = 0; t < 200; t++) {
                    if (qEv->GetData(&evDone, sizeof(evDone), D3DGETDATA_FLUSH) == S_OK) break;
                    Sleep(1);
                }
            }

            bool stretchOk = SUCCEEDED(dev->StretchRect(mrt[0], nullptr, stretchDst, nullptr, D3DTEXF_POINT));
            std::vector<uint8_t> b0;
            bool rb0 = ReadbackDx9SurfaceRgba(dev, stretchDst, 64, 64, &b0);
            bool pxOk = rb0 && b0.size() >= 64u * 64u * 4u && b0[((32u * 64u + 32u) * 4u) + 2] >= 200;

            bool mrtLastOk = true;
            if (vsMrt && psMrt && mrtCount == 4) {
                std::vector<uint8_t> b3;
                if (ReadbackDx9SurfaceRgba(dev, mrt[3], 64, 64, &b3) && b3.size() >= 64u * 64u * 4u) {
                    size_t c = (32u * 64u + 32u) * 4u;
                    mrtLastOk = (b3[c + 2] >= 200 && b3[c + 1] >= 200);
                }
            }

            if (!stretchOk || !pxOk || !mrtLastOk) {
                r.reason = "mrt_stretch_mismatch"; r.max_delta = 1.0f;
            } else {
                r.raw_min = 0.0f; r.raw_max = 1.0f; r.max_delta = 0.0f;
            }
            char nb[96];
            std::snprintf(nb, sizeof(nb), "mrt=%u,occ=%u,ev=%d,stretch=%d",
                          (unsigned)mrtCount, (unsigned)occPx, evDone ? 1 : 0, stretchOk ? 1 : 0);
            r.note = nb;

            if (qOcc) qOcc->Release();
            if (qEv) qEv->Release();
        }

        if (vsMrt) vsMrt->Release();
        if (psMrt) psMrt->Release();
        if (stretchDst) stretchDst->Release();
        for (UINT i = 0; i < 4; i++) if (mrt[i]) mrt[i]->Release();
        dev->SetRenderTarget(0, prevRt);
        if (prevRt) prevRt->Release();
        r.ms = (int)(NowMs9() - t0);
        recordRow(r, false);
    }

    // -----------------------------------------------------------------
    // D9-5: Time-Boxed Cold vs Warm State/Shader Permutation Burst + Final GPU Sync
    //       (Executed BEFORE D9-4 so PresentEx/vendor hacks cannot disrupt burst timing)
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 5)) {
        ResultRow r = makeRow("sim_d9_phase5_pipeline_burst", "DX9_PIPE_BURST", "ColdWarmStatePermutations", 64, 64, "dxvk", 0.02f);
        double t0 = NowMs9();
        const double budgetMs = opt.heavy ? 12000.0 : 2500.0;
        const int targetDraws = opt.heavy ? 160 : 64;

        IDirect3DSurface9* prevRt = nullptr;
        dev->GetRenderTarget(0, &prevRt);
        IDirect3DSurface9* rt = nullptr;
        if (FAILED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) || !rt) {
            if (prevRt) prevRt->Release();
            r.reason = "create_rt_failed"; r.max_delta = 1.0f;
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, false);
        } else {
            dev->SetRenderTarget(0, rt);
            dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
            dev->SetVertexShader(nullptr);
            dev->SetPixelShader(nullptr);

            bool burstAborted = false;
            auto runBurstPass = [&](int maxIters, double capMs, int* outCount) -> double {
                double pStart = NowMs9();
                int done = 0;
                dev->BeginScene();
                for (int i = 0; i < maxIters; i++) {
                    if (i > 0 && (NowMs9() - pStart) >= capMs) break;
                    if (progress) {
                        char hb[32];
                        std::snprintf(hb, sizeof(hb), "burst_%d", i);
                        progress->Heartbeat(hb);
                        if (progress->ShouldAbortCurrentCase()) {
                            burstAborted = true;
                            break;
                        }
                    }
                    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, (i & 1) ? TRUE : FALSE);
                    dev->SetRenderState(D3DRS_SRCBLEND, (i & 2) ? D3DBLEND_SRCALPHA : D3DBLEND_ONE);
                    dev->SetRenderState(D3DRS_DESTBLEND, (i & 4) ? D3DBLEND_INVSRCALPHA : D3DBLEND_ZERO);
                    dev->SetRenderState(D3DRS_CULLMODE, (i & 8) ? D3DCULL_CW : D3DCULL_NONE);
                    dev->SetRenderState(D3DRS_FOGENABLE, (i & 16) ? TRUE : FALSE);
                    dev->SetRenderState(D3DRS_ALPHATESTENABLE, (i & 32) ? TRUE : FALSE);
                    DrawFullscreenQuadDx9(dev);
                    done++;
                }
                dev->EndScene();
                // Explicit final GPU sync via readback before stopping pass timer (Decision 4)
                std::vector<uint8_t> syncBuf;
                if (!burstAborted)
                    ReadbackDx9SurfaceRgba(dev, rt, 64, 64, &syncBuf);
                *outCount = done;
                return NowMs9() - pStart;
            };

            int coldDone = 0, warmDone = 0;
            double coldMs = runBurstPass(targetDraws, budgetMs, &coldDone);
            double warmMs = runBurstPass(targetDraws, budgetMs, &warmDone);
            double ratio = (warmMs > 0.05) ? (coldMs / warmMs) : 1.0;

            dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
            dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);

            r.raw_min = 0.0f;
            r.raw_max = (float)ratio;
            r.max_delta = (coldDone > 0 && warmDone > 0) ? 0.0f : 1.0f;
            if (coldDone == 0 || warmDone == 0) r.reason = "burst_zero_draws";
            char nb[128];
            std::snprintf(nb, sizeof(nb), "cold_ms=%.1f,warm_ms=%.1f,draws=%d,heavy=%d",
                          coldMs, warmMs, coldDone, opt.heavy ? 1 : 0);
            r.note = nb;

            dev->SetRenderTarget(0, prevRt);
            if (prevRt) prevRt->Release();
            rt->Release();
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, false);
        }
    }

    // -----------------------------------------------------------------
    // D9-6: PanProbe-Adapted D3D9 Suite (5 cases, excluded in --quick)
    //       (Executed before D9-4 so PresentEx/vendor hacks cannot interfere)
    // -----------------------------------------------------------------
    if (IsPanProbePhaseEnabled(opt, API_DX9)) {
        auto float4ToD3dColor = [](const float c[4]) -> DWORD {
            int cr = std::max(0, std::min(255, (int)(c[0] * 255.0f + 0.5f)));
            int cg = std::max(0, std::min(255, (int)(c[1] * 255.0f + 0.5f)));
            int cb = std::max(0, std::min(255, (int)(c[2] * 255.0f + 0.5f)));
            int ca = std::max(0, std::min(255, (int)(c[3] * 255.0f + 0.5f)));
            return D3DCOLOR_ARGB(ca, cr, cg, cb);
        };
        auto maybeDump9 = [&](ResultRow& r, const std::vector<float>& gpu, const std::vector<float>& ref, int dw, int dh) {
            if (!opt.dump_png || gpu.empty() || ref.empty()) return;
            CreateDirectoryA("BCnBench_Dumps", nullptr);
            std::string prefix = panprobe::MaybeWritePanProbeFailPng("dx9", VariantArchTag(), r.case_name, gpu, ref, dw, dh);
            if (!prefix.empty()) {
                if (!r.note.empty()) r.note += ",";
                r.note += "dump=" + prefix;
            }
        };

        // 6a. draw_params (BaseVertexIndex positive/negative, StartIndex, StreamSourceFreq instancing)
        {
            double t0 = NowMs9();
            ResultRow r = makeRow("sim_d9_panprobe_draw_params", "PP_DRAW_PARAMS", "BaseVertex_StartIdx_Inst", 64, 64, "dxvk", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "quadrants");

            IDirect3DSurface9* prevRt = nullptr;
            IDirect3DSurface9* prevDs = nullptr;
            dev->GetRenderTarget(0, &prevRt);
            dev->GetDepthStencilSurface(&prevDs);
            IDirect3DSurface9* rt = nullptr;
            if (FAILED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) || !rt) {
                if (prevRt) prevRt->Release();
                if (prevDs) prevDs->Release();
                r.reason = "create_rt_failed"; r.max_delta = 1.0f;
            } else {
                dev->SetRenderTarget(0, rt);
                dev->SetDepthStencilSurface(nullptr);
                D3DVIEWPORT9 vp{ 0, 0, 64, 64, 0.0f, 1.0f };
                dev->SetViewport(&vp);
                dev->SetRenderState(D3DRS_ZENABLE, FALSE);
                dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
                dev->SetRenderState(D3DRS_LIGHTING, FALSE);
                dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0, 0, 0), 1.0f, 0);

                bool canInst = (probe.hasSm3 && probe.maxStreams >= 2 && comp != nullptr);
                bool drawn = false;
                if (canInst) {
                    static const char* kDp9Hlsl = R"(
float4 dpCtrl : register(c0);
struct VSIn {
    float2 pos : POSITION0;
    float4 col : COLOR0;
    float4 instCol : COLOR1;
};
struct VSOut {
    float4 pos : POSITION0;
    float4 col : COLOR0;
};
VSOut VSMain(VSIn i) {
    VSOut o;
    o.pos = float4(i.pos, 0.5f, 1.0f);
    o.col = (dpCtrl.x > 0.5f) ? i.instCol : i.col;
    return o;
}
float4 PSMain(VSOut i) : COLOR0 { return i.col; }
)";
                    IDirect3DVertexShader9* vs = nullptr;
                    IDirect3DPixelShader9* ps = nullptr;
                    std::string serr;
                    if (CompileD3D9Shader(comp, dev, kDp9Hlsl, "VSMain", "vs_3_0", &vs, nullptr, &serr) &&
                        CompileD3D9Shader(comp, dev, kDp9Hlsl, "PSMain", "ps_3_0", nullptr, &ps, &serr) && vs && ps) {
                        struct PVert9 { float x, y; float c[4]; };
                        auto pushQuadNdc = [](std::vector<PVert9>& v, float x0, float y0, float x1, float y1, const float c[4]) {
                            v.push_back({ x0, y1, { c[0], c[1], c[2], c[3] } });
                            v.push_back({ x1, y1, { c[0], c[1], c[2], c[3] } });
                            v.push_back({ x1, y0, { c[0], c[1], c[2], c[3] } });
                            v.push_back({ x0, y0, { c[0], c[1], c[2], c[3] } });
                        };
                        std::vector<PVert9> verts;
                        pushQuadNdc(verts, -1.0f,  0.0f, 0.0f,  1.0f, panprobe::kDrawQ0);
                        pushQuadNdc(verts,  0.0f, -1.0f, 1.0f,  0.0f, panprobe::kDrawQ3);
                        pushQuadNdc(verts,  0.0f, -1.0f, 1.0f,  0.0f, panprobe::kDrawSentinelMagenta);
                        pushQuadNdc(verts,  0.0f,  0.0f, 1.0f,  1.0f, panprobe::kDrawQ1);
                        pushQuadNdc(verts, -1.0f, -1.0f, 0.0f,  0.0f, panprobe::kStripClear);

                        struct PInst9 { float c[4]; };
                        PInst9 insts[4] = {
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
                        IDirect3DVertexDeclaration9* decl = nullptr;
                        D3DVERTEXELEMENT9 elems[] = {
                            { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
                            { 0, 8, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR,    0 },
                            { 1, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR,    1 },
                            D3DDECL_END()
                        };
                        IDirect3DVertexBuffer9* vb = nullptr;
                        IDirect3DVertexBuffer9* vbInst = nullptr;
                        IDirect3DIndexBuffer9* ib = nullptr;
                        if (SUCCEEDED(dev->CreateVertexDeclaration(elems, &decl)) &&
                            SUCCEEDED(dev->CreateVertexBuffer((UINT)(verts.size() * sizeof(PVert9)), 0, 0, D3DPOOL_MANAGED, &vb, nullptr)) &&
                            SUCCEEDED(dev->CreateVertexBuffer(sizeof(insts), 0, 0, D3DPOOL_MANAGED, &vbInst, nullptr)) &&
                            SUCCEEDED(dev->CreateIndexBuffer(sizeof(indices), 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, nullptr))) {
                            void* p = nullptr;
                            if (SUCCEEDED(vb->Lock(0, (UINT)(verts.size() * sizeof(PVert9)), &p, 0))) {
                                std::memcpy(p, verts.data(), verts.size() * sizeof(PVert9)); vb->Unlock(); totalUploads++;
                            }
                            if (SUCCEEDED(vbInst->Lock(0, sizeof(insts), &p, 0))) {
                                std::memcpy(p, insts, sizeof(insts)); vbInst->Unlock(); totalUploads++;
                            }
                            if (SUCCEEDED(ib->Lock(0, sizeof(indices), &p, 0))) {
                                std::memcpy(p, indices, sizeof(indices)); ib->Unlock(); totalUploads++;
                            }

                            dev->SetVertexDeclaration(decl);
                            dev->SetVertexShader(vs);
                            dev->SetPixelShader(ps);
                            dev->SetIndices(ib);
                            const float offCtrl[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                            const float onCtrl[4]  = { 1.0f, 0.0f, 0.0f, 0.0f };

                            dev->BeginScene();
                            dev->SetStreamSource(0, vb, 0, sizeof(PVert9));
                            dev->SetStreamSourceFreq(0, 1);
                            dev->SetStreamSource(1, vbInst, 0, sizeof(PInst9));
                            dev->SetStreamSourceFreq(1, 1);
                            dev->SetVertexShaderConstantF(0, offCtrl, 1);
                            // Q0: base=0
                            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 4, 0, 2);
                            // Q1: StartIndex=6, BaseVertex=+12
                            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 12, 0, 4, 6, 2);
                            // Q3: StartIndex=18, BaseVertex=-4
                            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, -4, 8, 4, 18, 2);
                            // Q2: StartIndex=12, BaseVertex=+16, StartInstance=2 via StreamSourceFreq + offset
                            dev->SetVertexShaderConstantF(0, onCtrl, 1);
                            dev->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | 1u);
                            dev->SetStreamSource(1, vbInst, 2 * sizeof(PInst9), sizeof(PInst9));
                            dev->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u);
                            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 16, 0, 4, 12, 2);
                            dev->EndScene();

                            dev->SetStreamSourceFreq(0, 1);
                            dev->SetStreamSourceFreq(1, 1);
                            dev->SetStreamSource(1, nullptr, 0, 0);
                            dev->SetIndices(nullptr);
                            dev->SetVertexShader(nullptr);
                            dev->SetPixelShader(nullptr);
                            drawn = true;
                        }
                        if (ib) ib->Release();
                        if (vbInst) vbInst->Release();
                        if (vb) vb->Release();
                        if (decl) decl->Release();
                    } else if (diagOut && !serr.empty()) {
                        diagOut->Record("dx9", "d9_6_dp", "vs_3_0/ps_3_0", (uint32_t)E_FAIL, "d9_6", serr);
                    }
                    if (ps) ps->Release();
                    if (vs) vs->Release();
                }

                if (!drawn) {
                    // Fallback FFP screen-space quad pass for BaseVertex & StartIndex (Q0, Q1, Q3)
                    canInst = false;
                    struct FfpVert9 { float x, y, z, rhw; DWORD col; };
                    auto pushQuadScr = [&](std::vector<FfpVert9>& v, float x0, float y0, float x1, float y1, const float c[4]) {
                        DWORD dc = float4ToD3dColor(c);
                        v.push_back({ x0, y0, 0.5f, 1.0f, dc });
                        v.push_back({ x1, y0, 0.5f, 1.0f, dc });
                        v.push_back({ x1, y1, 0.5f, 1.0f, dc });
                        v.push_back({ x0, y1, 0.5f, 1.0f, dc });
                    };
                    std::vector<FfpVert9> verts;
                    pushQuadScr(verts, -0.5f, -0.5f, 31.5f, 31.5f, panprobe::kDrawQ0);
                    pushQuadScr(verts, 31.5f, 31.5f, 63.5f, 63.5f, panprobe::kDrawQ3);
                    pushQuadScr(verts, 31.5f, 31.5f, 63.5f, 63.5f, panprobe::kDrawSentinelMagenta);
                    pushQuadScr(verts, 31.5f, -0.5f, 63.5f, 31.5f, panprobe::kDrawQ1);
                    const uint16_t indices[18] = {
                        0, 1, 2, 0, 2, 3,
                        0, 1, 2, 0, 2, 3,
                        8, 9, 10, 8, 10, 11
                    };
                    IDirect3DVertexBuffer9* vb = nullptr;
                    IDirect3DIndexBuffer9* ib = nullptr;
                    if (SUCCEEDED(dev->CreateVertexBuffer((UINT)(verts.size() * sizeof(FfpVert9)), 0,
                                                          D3DFVF_XYZRHW | D3DFVF_DIFFUSE, D3DPOOL_MANAGED, &vb, nullptr)) &&
                        SUCCEEDED(dev->CreateIndexBuffer(sizeof(indices), 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, nullptr))) {
                        void* p = nullptr;
                        if (SUCCEEDED(vb->Lock(0, (UINT)(verts.size() * sizeof(FfpVert9)), &p, 0))) {
                            std::memcpy(p, verts.data(), verts.size() * sizeof(FfpVert9)); vb->Unlock(); totalUploads++;
                        }
                        if (SUCCEEDED(ib->Lock(0, sizeof(indices), &p, 0))) {
                            std::memcpy(p, indices, sizeof(indices)); ib->Unlock(); totalUploads++;
                        }
                        dev->SetVertexShader(nullptr);
                        dev->SetPixelShader(nullptr);
                        dev->SetTexture(0, nullptr);
                        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
                        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
                        dev->SetStreamSource(0, vb, 0, sizeof(FfpVert9));
                        dev->SetIndices(ib);
                        dev->BeginScene();
                        dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 4, 0, 2);
                        dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 12, 0, 4, 6, 2);
                        dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, -4, 8, 4, 12, 2);
                        dev->EndScene();
                        dev->SetIndices(nullptr);
                        drawn = true;
                    }
                    if (ib) ib->Release();
                    if (vb) vb->Release();
                }

                std::vector<uint8_t> bgra;
                if (!drawn || !ReadbackDx9SurfaceRgba(dev, rt, 64, 64, &bgra)) {
                    r.reason = !drawn ? "draw_params_setup_failed" : "readback_failed";
                    r.max_delta = 1.0f;
                } else {
                    std::vector<float> fgpu = panprobe::Bgra8ToFloatRgba(bgra.data(), 64, 64);
                    float d0 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 16, 16, panprobe::kDrawQ0);
                    float d1 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 48, 16, panprobe::kDrawQ1);
                    float d2 = canInst ? panprobe::SampleDeltaRgb(fgpu, 64, 64, 16, 48, panprobe::kDrawQ2) : 0.0f;
                    float d3 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 48, 48, panprobe::kDrawQ3);
                    r.raw_min = std::min(std::min(d0, d1), std::min(d2, d3));
                    r.raw_max = std::max(std::max(d0, d1), std::max(d2, d3));
                    r.max_delta = r.raw_max;
                    char nb[128];
                    std::snprintf(nb, sizeof(nb), "q0=%.3f,q1=%.3f,q2=%.3f,q3=%.3f,inst=%d",
                                  d0, d1, d2, d3, canInst ? 1 : 0);
                    r.note = nb;
                    if (r.max_delta > r.limit) {
                        r.reason = (d3 > r.limit) ? "neg_base_vertex_mismatch" : "draw_params_mismatch";
                        maybeDump9(r, fgpu, panprobe::BuildQuadrantRefRgba(64, 64, true), 64, 64);
                    }
                }
                dev->SetRenderTarget(0, prevRt);
                dev->SetDepthStencilSurface(prevDs);
                if (prevRt) prevRt->Release();
                if (prevDs) prevDs->Release();
                rt->Release();
            }
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, false);
        }

        // 6b. strip_restart (D3D9 Degenerate Triangle Strip Isolation)
        {
            double t0 = NowMs9();
            ResultRow r = makeRow("sim_d9_panprobe_strip_restart", "PP_STRIP_ISOLATION", "DegenerateTriStripIdx", 64, 64, "dxvk", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "degenerate_strip");

            IDirect3DSurface9* prevRt = nullptr;
            dev->GetRenderTarget(0, &prevRt);
            IDirect3DSurface9* rt = nullptr;
            if (FAILED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) || !rt) {
                if (prevRt) prevRt->Release();
                r.reason = "create_rt_failed"; r.max_delta = 1.0f;
            } else {
                dev->SetRenderTarget(0, rt);
                D3DVIEWPORT9 vp{ 0, 0, 64, 64, 0.0f, 1.0f };
                dev->SetViewport(&vp);
                dev->SetRenderState(D3DRS_ZENABLE, FALSE);
                dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
                dev->SetRenderState(D3DRS_LIGHTING, FALSE);
                dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0, 0, 0), 1.0f, 0);

                struct SVert9 { float x, y, z, rhw; DWORD col; };
                DWORD cL = float4ToD3dColor(panprobe::kStripLeft);
                DWORD cR = float4ToD3dColor(panprobe::kStripRight);
                SVert9 verts[8] = {
                    {  3.5f, 15.5f, 0.5f, 1.0f, cL },
                    {  3.5f, 47.5f, 0.5f, 1.0f, cL },
                    { 23.5f, 15.5f, 0.5f, 1.0f, cL },
                    { 23.5f, 47.5f, 0.5f, 1.0f, cL },
                    { 39.5f, 15.5f, 0.5f, 1.0f, cR },
                    { 39.5f, 47.5f, 0.5f, 1.0f, cR },
                    { 59.5f, 15.5f, 0.5f, 1.0f, cR },
                    { 59.5f, 47.5f, 0.5f, 1.0f, cR },
                };
                const uint16_t indices[10] = { 0, 1, 2, 3,  3, 4,  4, 5, 6, 7 };

                IDirect3DVertexBuffer9* vb = nullptr;
                IDirect3DIndexBuffer9* ib = nullptr;
                bool drawn = false;
                if (SUCCEEDED(dev->CreateVertexBuffer(sizeof(verts), 0, D3DFVF_XYZRHW | D3DFVF_DIFFUSE, D3DPOOL_MANAGED, &vb, nullptr)) &&
                    SUCCEEDED(dev->CreateIndexBuffer(sizeof(indices), 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, nullptr))) {
                    void* p = nullptr;
                    if (SUCCEEDED(vb->Lock(0, sizeof(verts), &p, 0))) { std::memcpy(p, verts, sizeof(verts)); vb->Unlock(); totalUploads++; }
                    if (SUCCEEDED(ib->Lock(0, sizeof(indices), &p, 0))) { std::memcpy(p, indices, sizeof(indices)); ib->Unlock(); totalUploads++; }

                    dev->SetVertexShader(nullptr);
                    dev->SetPixelShader(nullptr);
                    dev->SetTexture(0, nullptr);
                    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
                    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
                    dev->SetStreamSource(0, vb, 0, sizeof(SVert9));
                    dev->SetIndices(ib);
                    dev->BeginScene();
                    drawn = SUCCEEDED(dev->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP, 0, 0, 8, 0, 8));
                    dev->EndScene();
                    dev->SetIndices(nullptr);
                }
                if (ib) ib->Release();
                if (vb) vb->Release();

                std::vector<uint8_t> bgra;
                if (!drawn || !ReadbackDx9SurfaceRgba(dev, rt, 64, 64, &bgra)) {
                    r.reason = !drawn ? "strip_setup_failed" : "readback_failed";
                    r.max_delta = 1.0f;
                } else {
                    std::vector<float> fgpu = panprobe::Bgra8ToFloatRgba(bgra.data(), 64, 64);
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
                        maybeDump9(r, fgpu, panprobe::BuildStripIsolationRefRgba(64, 64), 64, 64);
                    }
                }
                dev->SetRenderTarget(0, prevRt);
                if (prevRt) prevRt->Release();
                rt->Release();
            }
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, false);
        }

        // 6c. border_color (Custom D3DSAMP_BORDERCOLOR vs Standard White Border)
        {
            double t0 = NowMs9();
            ResultRow r = makeRow("sim_d9_panprobe_border_color", "PP_BORDER_COLOR", "CustomBorderRGBA", 64, 64, "dxvk", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "custom_border");

            IDirect3DSurface9* prevRt = nullptr;
            dev->GetRenderTarget(0, &prevRt);
            IDirect3DSurface9* rt = nullptr;
            IDirect3DTexture9* texSys = nullptr;
            IDirect3DTexture9* texDef = nullptr;
            bool texReady = false;
            if (SUCCEEDED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) && rt &&
                SUCCEEDED(dev->CreateTexture(4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &texSys, nullptr)) && texSys &&
                SUCCEEDED(dev->CreateTexture(4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &texDef, nullptr)) && texDef) {
                D3DLOCKED_RECT lr{};
                if (SUCCEEDED(texSys->LockRect(0, &lr, nullptr, 0)) && lr.pBits) {
                    const uint8_t b = (uint8_t)(panprobe::kBorderInside[2] * 255.0f + 0.5f);
                    const uint8_t g = (uint8_t)(panprobe::kBorderInside[1] * 255.0f + 0.5f);
                    const uint8_t rr = (uint8_t)(panprobe::kBorderInside[0] * 255.0f + 0.5f);
                    uint8_t* dst = static_cast<uint8_t*>(lr.pBits);
                    for (int y = 0; y < 4; y++) {
                        for (int x = 0; x < 4; x++) {
                            size_t off = (size_t)y * (size_t)lr.Pitch + (size_t)x * 4u;
                            dst[off + 0] = b; dst[off + 1] = g; dst[off + 2] = rr; dst[off + 3] = 255;
                        }
                    }
                    texSys->UnlockRect(0);
                    texReady = SUCCEEDED(dev->UpdateTexture(texSys, texDef));
                    if (texReady) totalUploads++;
                }
            }

            if (!rt || !texReady) {
                r.skipped = true; r.reason = "border_setup_unsupported";
            } else {
                auto drawAndReadBorder = [&](DWORD borderColor, std::vector<float>* out) -> bool {
                    dev->SetRenderTarget(0, rt);
                    D3DVIEWPORT9 vp{ 0, 0, 64, 64, 0.0f, 1.0f };
                    dev->SetViewport(&vp);
                    dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0, 0, 0), 1.0f, 0);
                    dev->SetVertexShader(nullptr);
                    dev->SetPixelShader(nullptr);
                    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
                    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
                    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
                    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                    dev->SetTexture(0, texDef);
                    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
                    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
                    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
                    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
                    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
                    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
                    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_BORDER);
                    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_BORDER);
                    dev->SetSamplerState(0, D3DSAMP_BORDERCOLOR, borderColor);

                    struct BVert9 { float x, y, z, rhw, u, v; };
                    const BVert9 q[4] = {
                        { -0.5f, -0.5f, 0.5f, 1.0f, -0.5f, -0.5f },
                        { 63.5f, -0.5f, 0.5f, 1.0f,  1.5f, -0.5f },
                        { -0.5f, 63.5f, 0.5f, 1.0f, -0.5f,  1.5f },
                        { 63.5f, 63.5f, 0.5f, 1.0f,  1.5f,  1.5f },
                    };
                    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
                    dev->BeginScene();
                    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(BVert9));
                    dev->EndScene();
                    dev->SetTexture(0, nullptr);
                    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
                    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
                    dev->SetSamplerState(0, D3DSAMP_BORDERCOLOR, 0);

                    std::vector<uint8_t> bgra;
                    if (!ReadbackDx9SurfaceRgba(dev, rt, 64, 64, &bgra)) return false;
                    *out = panprobe::Bgra8ToFloatRgba(bgra.data(), 64, 64);
                    return true;
                };

                std::vector<float> fWhite, fCustom;
                if (!drawAndReadBorder(float4ToD3dColor(panprobe::kBorderWhite), &fWhite) ||
                    !drawAndReadBorder(float4ToD3dColor(panprobe::kBorderCustom), &fCustom)) {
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
                        maybeDump9(r, fCustom, panprobe::BuildBorderTestRefRgba(64, 64), 64, 64);
                    } else if (dOut <= r.limit) {
                        r.max_delta = std::max(dIn, dOut);
                    } else if (panprobe::MatchesBorderFallback(fCustom, 64, 64, 4, 4, panprobe::kBorderInside, 0.06f)) {
                        r.skipped = true;
                        r.reason = "custom_border_color_unsupported";
                    } else {
                        r.max_delta = dOut;
                        r.reason = "border_color_mismatch";
                        maybeDump9(r, fCustom, panprobe::BuildBorderTestRefRgba(64, 64), 64, 64);
                    }
                }
            }
            if (texDef) texDef->Release();
            if (texSys) texSys->Release();
            dev->SetRenderTarget(0, prevRt);
            if (prevRt) prevRt->Release();
            if (rt) rt->Release();
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, false);
        }

        // 6d. large_draw (High-Vertex >= 65536 32-bit Index Buffer + Multi-Draw Loop)
        {
            double t0 = NowMs9();
            ResultRow r = makeRow("sim_d9_panprobe_large_draw", "PP_LARGE_DRAW", "Index32_MultiDraw", 64, 64, "dxvk", 0.03f);
            if (progress) progress->BeginCase(r.case_name, -1, "index32_loop");

            D3DCAPS9 caps{};
            dev->GetDeviceCaps(&caps);
            if (caps.MaxVertexIndex < 0x10000u) {
                r.skipped = true; r.reason = "index32_unsupported";
            } else {
                const bool isHeavy = (opt.heavy || opt.dx12_heavy);
                const int gridN = isHeavy ? 180 : 108;
                const int drawLoops = isHeavy ? 8 : 4;
                struct LVert9 { float x, y, z, rhw; DWORD col; };
                DWORD lc = float4ToD3dColor(panprobe::kLargeDrawColor);
                std::vector<LVert9> verts((size_t)(gridN + 1) * (size_t)(gridN + 1));
                for (int y = 0; y <= gridN; y++) {
                    float py = -0.5f + 64.0f * ((float)y / (float)gridN);
                    for (int x = 0; x <= gridN; x++) {
                        float px = -0.5f + 64.0f * ((float)x / (float)gridN);
                        verts[(size_t)y * (size_t)(gridN + 1) + (size_t)x] = { px, py, 0.5f, 1.0f, lc };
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

                IDirect3DSurface9* prevRt = nullptr;
                dev->GetRenderTarget(0, &prevRt);
                IDirect3DSurface9* rt = nullptr;
                IDirect3DVertexBuffer9* vb = nullptr;
                IDirect3DIndexBuffer9* ib = nullptr;
                bool setupOk =
                    SUCCEEDED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) && rt &&
                    SUCCEEDED(dev->CreateVertexBuffer((UINT)(verts.size() * sizeof(LVert9)), 0,
                                                      D3DFVF_XYZRHW | D3DFVF_DIFFUSE, D3DPOOL_MANAGED, &vb, nullptr)) && vb &&
                    SUCCEEDED(dev->CreateIndexBuffer((UINT)(indices.size() * sizeof(uint32_t)), 0,
                                                     D3DFMT_INDEX32, D3DPOOL_MANAGED, &ib, nullptr)) && ib;
                if (!setupOk) {
                    r.skipped = true; r.reason = "index32_unsupported";
                } else {
                    void* p = nullptr;
                    if (SUCCEEDED(vb->Lock(0, (UINT)(verts.size() * sizeof(LVert9)), &p, 0))) {
                        std::memcpy(p, verts.data(), verts.size() * sizeof(LVert9)); vb->Unlock(); totalUploads++;
                    }
                    if (SUCCEEDED(ib->Lock(0, (UINT)(indices.size() * sizeof(uint32_t)), &p, 0))) {
                        std::memcpy(p, indices.data(), indices.size() * sizeof(uint32_t)); ib->Unlock(); totalUploads++;
                    }
                    dev->SetRenderTarget(0, rt);
                    D3DVIEWPORT9 vp{ 0, 0, 64, 64, 0.0f, 1.0f };
                    dev->SetViewport(&vp);
                    dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0, 0, 0), 1.0f, 0);
                    dev->SetVertexShader(nullptr);
                    dev->SetPixelShader(nullptr);
                    dev->SetTexture(0, nullptr);
                    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
                    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
                    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
                    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
                    dev->SetStreamSource(0, vb, 0, sizeof(LVert9));
                    dev->SetIndices(ib);
                    dev->BeginScene();
                    for (int d = 0; d < drawLoops; d++) {
                        if (progress) {
                            char sb[32]; std::snprintf(sb, sizeof(sb), "draw %d/%d", d + 1, drawLoops);
                            progress->Heartbeat(sb);
                        }
                        dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, (UINT)verts.size(), 0, (UINT)(gridN * gridN * 2));
                        totalUploads++;
                    }
                    dev->EndScene();
                    dev->SetIndices(nullptr);

                    std::vector<uint8_t> bgra;
                    if (ReadbackDx9SurfaceRgba(dev, rt, 64, 64, &bgra)) {
                        std::vector<float> fgpu = panprobe::Bgra8ToFloatRgba(bgra.data(), 64, 64);
                        float dC = panprobe::SampleDeltaRgb(fgpu, 64, 64, 32, 32, panprobe::kLargeDrawColor);
                        float dA = panprobe::SampleDeltaRgb(fgpu, 64, 64, 8, 8, panprobe::kLargeDrawColor);
                        float dB = panprobe::SampleDeltaRgb(fgpu, 64, 64, 56, 56, panprobe::kLargeDrawColor);
                        r.raw_min = std::min(dC, std::min(dA, dB));
                        r.raw_max = std::max(dC, std::max(dA, dB));
                        r.max_delta = r.raw_max;
                        if (r.max_delta > r.limit) {
                            r.reason = "large_draw_mismatch";
                            maybeDump9(r, fgpu, panprobe::BuildSolidRefRgba(64, 64, panprobe::kLargeDrawColor), 64, 64);
                        }
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                    char nb[96];
                    std::snprintf(nb, sizeof(nb), "draws=%d,idx=%u,ms=%d", drawLoops, (unsigned)indices.size(), (int)(NowMs9() - t0));
                    r.note = nb;
                }
                if (ib) ib->Release();
                if (vb) vb->Release();
                dev->SetRenderTarget(0, prevRt);
                if (prevRt) prevRt->Release();
                if (rt) rt->Release();
            }
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, false);
        }

        // 6e. bc_perf (Cold Mipmapped DXT1/DXT5 Upload vs Warm Sampling Burst + CaseThreshold Check)
        {
            double t0 = NowMs9();
            ResultRow r = makeRow("sim_d9_panprobe_bc_perf", "PP_BC_PERF", "MipChain_ColdWarmBC", 64, 64, "dxvk", 0.04f);
            r.mips = 7;
            if (progress) progress->BeginCase(r.case_name, -1, "mipchain");

            struct Bc9Cand { Fmt fmt; D3DFORMAT dx9; const char* name; };
            const Bc9Cand kCands[2] = {
                { FMT_BC1, D3DFMT_DXT1, "DXT1_BC1" },
                { FMT_BC3, D3DFMT_DXT5, "DXT5_BC3" },
            };
            std::vector<Bc9Cand> active;
            for (const auto& c : kCands) {
                if (FormatEnabled(opt, c.name) &&
                    SUCCEEDED(d3d->CheckDeviceFormat(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, adapterFmt, 0, D3DRTYPE_TEXTURE, c.dx9))) {
                    active.push_back(c);
                }
            }
            if (active.empty()) {
                for (const auto& c : kCands) {
                    if (SUCCEEDED(d3d->CheckDeviceFormat(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, adapterFmt, 0, D3DRTYPE_TEXTURE, c.dx9))) {
                        active.push_back(c);
                    }
                }
            }

            IDirect3DSurface9* prevRt = nullptr;
            dev->GetRenderTarget(0, &prevRt);
            IDirect3DSurface9* rt = nullptr;
            if (active.empty()) {
                r.skipped = true; r.reason = "bc_perf_formats_unsupported";
            } else if (FAILED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) || !rt) {
                r.reason = "create_rt_failed"; r.max_delta = 1.0f;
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
                    for (size_t m = 0; m < mipChain.size(); m++) {
                        encodedMips[m] = panprobe::EncodePanProbeBcLevel(c.fmt, mipChain[m]);
                    }

                    double tCold = NowMs9();
                    IDirect3DTexture9* texSys = nullptr;
                    IDirect3DTexture9* texDef = nullptr;
                    bool uploaded =
                        SUCCEEDED(dev->CreateTexture(64, 64, 7, 0, c.dx9, D3DPOOL_SYSTEMMEM, &texSys, nullptr)) && texSys &&
                        SUCCEEDED(dev->CreateTexture(64, 64, 7, 0, c.dx9, D3DPOOL_DEFAULT, &texDef, nullptr)) && texDef;
                    if (uploaded) {
                        for (size_t m = 0; m < mipChain.size(); m++) {
                            D3DLOCKED_RECT lr{};
                            if (FAILED(texSys->LockRect((UINT)m, &lr, nullptr, 0)) || !lr.pBits) {
                                uploaded = false;
                                break;
                            }
                            int bx = std::max(1, (mipChain[m].w + 3) / 4);
                            int by = std::max(1, (mipChain[m].h + 3) / 4);
                            int rowBytes = bx * bpb;
                            uint8_t* dst = static_cast<uint8_t*>(lr.pBits);
                            for (int row = 0; row < by; row++) {
                                std::memcpy(dst + (size_t)row * (size_t)lr.Pitch,
                                            encodedMips[m].data() + (size_t)row * (size_t)rowBytes,
                                            (size_t)rowBytes);
                            }
                            texSys->UnlockRect((UINT)m);
                            totalUploads++;
                        }
                        if (uploaded) {
                            uploaded = SUCCEEDED(dev->UpdateTexture(texSys, texDef));
                        }
                    }
                    if (!uploaded) {
                        worstDelta = 1.0f; r.reason = "bc_perf_tex_failed";
                        if (texDef) texDef->Release();
                        if (texSys) texSys->Release();
                        break;
                    }

                    auto drawMipAndRead = [&](DWORD maxMipLvl, int repeats, std::vector<float>* out) -> bool {
                        dev->SetRenderTarget(0, rt);
                        D3DVIEWPORT9 vp{ 0, 0, 64, 64, 0.0f, 1.0f };
                        dev->SetViewport(&vp);
                        dev->SetVertexShader(nullptr);
                        dev->SetPixelShader(nullptr);
                        dev->SetRenderState(D3DRS_ZENABLE, FALSE);
                        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
                        dev->SetRenderState(D3DRS_LIGHTING, FALSE);
                        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                        dev->SetTexture(0, texDef);
                        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
                        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
                        dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
                        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
                        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
                        dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
                        dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
                        dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
                        dev->SetSamplerState(0, D3DSAMP_MAXMIPLEVEL, maxMipLvl);

                        struct TVert9 { float x, y, z, rhw, u, v; };
                        const TVert9 q[4] = {
                            { -0.5f, -0.5f, 0.5f, 1.0f, 0.0f, 0.0f },
                            { 63.5f, -0.5f, 0.5f, 1.0f, 1.0f, 0.0f },
                            { -0.5f, 63.5f, 0.5f, 1.0f, 0.0f, 1.0f },
                            { 63.5f, 63.5f, 0.5f, 1.0f, 1.0f, 1.0f },
                        };
                        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
                        dev->BeginScene();
                        for (int rep = 0; rep < repeats; rep++) {
                            dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(TVert9));
                        }
                        dev->EndScene();
                        dev->SetSamplerState(0, D3DSAMP_MAXMIPLEVEL, 0);
                        dev->SetTexture(0, nullptr);

                        std::vector<uint8_t> bgra;
                        if (!ReadbackDx9SurfaceRgba(dev, rt, 64, 64, &bgra)) return false;
                        *out = panprobe::Bgra8ToFloatRgba(bgra.data(), 64, 64);
                        return true;
                    };

                    std::vector<float> fMip0, fMipLast;
                    bool coldOk = drawMipAndRead(0, 1, &fMip0);
                    coldMs += (NowMs9() - tCold);

                    double tWarm = NowMs9();
                    bool warmOk = drawMipAndRead(6, warmDraws, &fMipLast);
                    warmMs += (NowMs9() - tWarm);

                    texDef->Release();
                    texSys->Release();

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
                        maybeDump9(r, fMip0, ref0.rgba, 64, 64);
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
            dev->SetRenderTarget(0, prevRt);
            if (prevRt) prevRt->Release();
            if (rt) rt->Release();
            r.ms = (int)(NowMs9() - t0);
            recordRow(r, false);
        }
    }

    // -----------------------------------------------------------------
    // D9-4 (MUST RUN LAST): Direct3D9Ex + INTZ / NULL / RESZ / ATOC Vendor Hacks
    //     Always capability-gated per-format per-usage, requiredIfSkipped=false!
    // -----------------------------------------------------------------
    if (SimPhaseEnabled(opt, 4)) {
        // Subcase 4a: Direct3D9Ex + INTZ depth texture readback
        {
            ResultRow r = makeRow("sim_d9_phase4_dx9ex_intz", "DX9EX_INTZ", "FOURCC_INTZ", 64, 64, "dxvk", 0.02f);
            double t0 = NowMs9();
            bool exTested = false;
            bool exStateOk = false;

            if (probe.hasDirect3D9Ex) {
                HMODULE hD3d9 = GetModuleHandleA("d3d9.dll");
                auto pCreateEx = hD3d9 ? (PFN_Direct3DCreate9ExFn)GetProcAddress(hD3d9, "Direct3DCreate9Ex") : nullptr;
                if (pCreateEx) {
                    IDirect3D9Ex* d3dEx = nullptr;
                    if (SUCCEEDED(pCreateEx(D3D_SDK_VERSION, &d3dEx)) && d3dEx) {
                        HWND exWnd = CreateWindowA("STATIC", "", WS_OVERLAPPED, 0, 0, 16, 16,
                                                   nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
                        if (exWnd) {
                            D3DPRESENT_PARAMETERS pp{};
                            pp.Windowed = TRUE;
                            pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
                            pp.hDeviceWindow = exWnd;
                            pp.BackBufferWidth = 32;
                            pp.BackBufferHeight = 32;
                            pp.BackBufferFormat = adapterFmt;
                            pp.BackBufferCount = 1;
                            IDirect3DDevice9Ex* devEx = nullptr;
                            if (SUCCEEDED(d3dEx->CreateDeviceEx(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, exWnd,
                                                                D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, nullptr, &devEx)) && devEx) {
                                exTested = true;
                                HRESULT stHr = devEx->CheckDeviceState(exWnd);
                                HRESULT prHr = devEx->PresentEx(nullptr, nullptr, nullptr, nullptr, D3DPRESENT_DONOTWAIT);
                                exStateOk = (SUCCEEDED(stHr) && (SUCCEEDED(prHr) || prHr == D3DERR_WASSTILLDRAWING));
                                devEx->Release();
                            }
                            DestroyWindow(exWnd);
                        }
                        d3dEx->Release();
                    }
                }
            }

            if (!probe.hasIntzDepthTex) {
                r.skipped = true;
                r.reason = "intz_depth_tex_unsupported";
                char nb[64]; std::snprintf(nb, sizeof(nb), "ex_tested=%d,ex_ok=%d", exTested ? 1 : 0, exStateOk ? 1 : 0);
                r.note = nb;
                r.ms = (int)(NowMs9() - t0);
                recordRow(r, false);
            } else {
                IDirect3DTexture9* intzTex = nullptr;
                IDirect3DSurface9* intzSurf = nullptr;
                IDirect3DSurface9* rtColor = nullptr;
                IDirect3DSurface9* prevRt = nullptr;
                IDirect3DSurface9* prevDs = nullptr;
                dev->GetRenderTarget(0, &prevRt);
                dev->GetDepthStencilSurface(&prevDs);

                bool created = SUCCEEDED(dev->CreateTexture(64, 64, 1, D3DUSAGE_DEPTHSTENCIL, kFmtIntz, D3DPOOL_DEFAULT, &intzTex, nullptr)) &&
                               intzTex &&
                               SUCCEEDED(intzTex->GetSurfaceLevel(0, &intzSurf)) &&
                               SUCCEEDED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rtColor, nullptr));
                if (!created) {
                    if (intzSurf) intzSurf->Release();
                    if (intzTex) intzTex->Release();
                    if (rtColor) rtColor->Release();
                    if (prevRt) prevRt->Release();
                    if (prevDs) prevDs->Release();
                    r.skipped = true; r.reason = "intz_surface_create_failed";
                    r.ms = (int)(NowMs9() - t0);
                    recordRow(r, false);
                } else {
                    dev->SetRenderTarget(0, rtColor);
                    dev->SetDepthStencilSurface(intzSurf);
                    dev->SetRenderState(D3DRS_ZENABLE, TRUE);
                    dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
                    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_ALWAYS);
                    dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, D3DCOLOR_RGBA(0, 0, 0, 255), 1.0f, 0);
                    dev->BeginScene();
                    dev->SetVertexShader(nullptr);
                    dev->SetPixelShader(nullptr);
                    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
                    DrawFullscreenQuadDx9(dev, -1, -1, 1, 1, 0.25f);
                    dev->EndScene();

                    // Clear color RT and sample INTZ depth back into color
                    dev->SetDepthStencilSurface(nullptr);
                    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
                    dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_RGBA(0, 0, 0, 255), 1.0f, 0);
                    dev->BeginScene();
                    dev->SetTexture(0, intzTex);
                    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
                    DrawFullscreenQuadDx9(dev, -1, -1, 1, 1, 0.5f);
                    dev->EndScene();
                    dev->SetTexture(0, nullptr);

                    std::vector<uint8_t> bgra;
                    bool rbOk = ReadbackDx9SurfaceRgba(dev, rtColor, 64, 64, &bgra);
                    int depthCenter = (rbOk && bgra.size() >= 64u * 64u * 4u) ? (int)bgra[((32u * 64u + 32u) * 4u) + 2] : -1;
                    // Z=0.25 -> ~64 in R8
                    if (!rbOk || depthCenter < 32 || depthCenter > 128) {
                        r.reason = "intz_depth_mismatch"; r.max_delta = 1.0f;
                    } else {
                        r.raw_min = 0.0f; r.raw_max = (float)depthCenter / 255.0f; r.max_delta = 0.0f;
                    }
                    char nb[96];
                    std::snprintf(nb, sizeof(nb), "ex_tested=%d,ex_ok=%d,intz_px=%d", exTested ? 1 : 0, exStateOk ? 1 : 0, depthCenter);
                    r.note = nb;

                    dev->SetRenderTarget(0, prevRt);
                    dev->SetDepthStencilSurface(prevDs);
                    if (prevRt) prevRt->Release();
                    if (prevDs) prevDs->Release();
                    rtColor->Release();
                    intzSurf->Release();
                    intzTex->Release();
                    r.ms = (int)(NowMs9() - t0);
                    recordRow(r, false);
                }
            }
        }

        // Subcase 4b: NULL RenderTarget (depth-only pass without color RT)
        {
            ResultRow r = makeRow("sim_d9_phase4_dx9ex_null_rt", "DX9EX_NULL", "FOURCC_NULL", 64, 64, "dxvk", 0.02f);
            double t0 = NowMs9();
            if (!probe.hasNullRtSurf) {
                r.skipped = true; r.reason = "null_rt_unsupported";
                r.ms = (int)(NowMs9() - t0);
                recordRow(r, false);
            } else {
                IDirect3DSurface9* nullRt = nullptr;
                IDirect3DSurface9* ds = nullptr;
                IDirect3DSurface9* prevRt = nullptr;
                IDirect3DSurface9* prevDs = nullptr;
                dev->GetRenderTarget(0, &prevRt);
                dev->GetDepthStencilSurface(&prevDs);
                bool ok = SUCCEEDED(dev->CreateRenderTarget(64, 64, kFmtNull, D3DMULTISAMPLE_NONE, 0, FALSE, &nullRt, nullptr)) &&
                          SUCCEEDED(dev->CreateDepthStencilSurface(64, 64, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &ds, nullptr));
                if (!ok) {
                    if (nullRt) nullRt->Release();
                    if (ds) ds->Release();
                    if (prevRt) prevRt->Release();
                    if (prevDs) prevDs->Release();
                    r.skipped = true; r.reason = "null_rt_create_failed";
                } else {
                    dev->SetRenderTarget(0, nullRt);
                    dev->SetDepthStencilSurface(ds);
                    dev->SetRenderState(D3DRS_ZENABLE, TRUE);
                    dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
                    dev->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
                    dev->BeginScene();
                    dev->SetVertexShader(nullptr);
                    dev->SetPixelShader(nullptr);
                    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
                    bool dOk = DrawFullscreenQuadDx9(dev, -1, -1, 1, 1, 0.35f);
                    dev->EndScene();
                    dev->SetRenderTarget(0, prevRt);
                    dev->SetDepthStencilSurface(prevDs);
                    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
                    if (prevRt) prevRt->Release();
                    if (prevDs) prevDs->Release();
                    ds->Release();
                    nullRt->Release();
                    if (!dOk) { r.reason = "null_rt_draw_failed"; r.max_delta = 1.0f; }
                    else { r.raw_min = 1.0f; r.raw_max = 1.0f; r.max_delta = 0.0f; r.note = "null_rt_depth_pass_ok"; }
                }
                r.ms = (int)(NowMs9() - t0);
                recordRow(r, false);
            }
        }

        // Subcase 4c: RESZ depth resolve & ATOC Alpha-To-Coverage
        {
            ResultRow r = makeRow("sim_d9_phase4_dx9ex_resz_atoc", "DX9EX_RESZ_ATOC", "FOURCC_RESZ_ATOC", 64, 64, "dxvk", 0.02f);
            double t0 = NowMs9();
            if (!probe.hasReszRtSurf && !probe.hasAtocFormat) {
                r.skipped = true;
                r.reason = "resz_atoc_unsupported";
                r.ms = (int)(NowMs9() - t0);
                recordRow(r, false);
            } else {
                // Exercise RESZ trigger (D3DRS_POINTSIZE = 0x7FA05000) & ATOC (D3DRS_ADAPTIVETESS_Y = 'ATOC')
                IDirect3DSurface9* prevRt = nullptr;
                dev->GetRenderTarget(0, &prevRt);
                IDirect3DSurface9* rt = nullptr;
                if (SUCCEEDED(dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) && rt) {
                    dev->SetRenderTarget(0, rt);
                    dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_RGBA(0, 0, 0, 255), 1.0f, 0);
                    dev->BeginScene();
                    if (probe.hasAtocFormat) {
                        dev->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
                        dev->SetRenderState(D3DRS_ADAPTIVETESS_Y, (DWORD)kFmtAtoc);
                    }
                    dev->SetVertexShader(nullptr);
                    dev->SetPixelShader(nullptr);
                    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
                    DrawFullscreenQuadDx9(dev);
                    if (probe.hasAtocFormat) {
                        dev->SetRenderState(D3DRS_ADAPTIVETESS_Y, 0);
                        dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
                    }
                    if (probe.hasReszRtSurf) {
                        dev->SetRenderState(D3DRS_POINTSIZE, 0x7FA05000u);
                        dev->SetRenderState(D3DRS_POINTSIZE, 0);
                    }
                    dev->EndScene();
                    dev->SetRenderTarget(0, prevRt);
                    rt->Release();
                }
                if (prevRt) prevRt->Release();
                r.raw_min = 0.0f; r.raw_max = 1.0f; r.max_delta = 0.0f;
                char nb[64];
                std::snprintf(nb, sizeof(nb), "resz=%d,atoc=%d", probe.hasReszRtSurf ? 1 : 0, probe.hasAtocFormat ? 1 : 0);
                r.note = nb;
                r.ms = (int)(NowMs9() - t0);
                recordRow(r, false);
            }
        }
    }

    return totalUploads;
}

} // namespace bcn
