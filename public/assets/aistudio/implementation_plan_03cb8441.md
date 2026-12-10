# DXVK & VKD3D-Proton Full Feature Test Suite — Revised Implementation Plan

> Revised: 2026-12-10 (supersedes the attached draft of the same title).
> All review findings from the 2026-12-10 review are folded in; see
> Appendix A for the point-by-point revision changelog.

Suite pengujian fitur terpadu di dalam tab **Direct3D 9**, **Direct3D 11**, dan **Direct3D 12** BCnBench yang secara aktif memanggil dan memvalidasi jalur translasi utama **DXVK** (D3D9/D3D9Ex & D3D11) serta **VKD3D-Proton** (D3D12 modern), dengan perlakuan *skip* informasional yang aman bagi fitur opsional GPU dan satu laporan ringkasan gabungan yang menyatukan hasil DXVK dan VKD3D.

---

## User Review & Critical Decisions

> [!IMPORTANT]
> Rencana ini menggabungkan **DXVK** (tab DX9 & DX11) dan **VKD3D-Proton** (tab DX12) dengan koreksi hasil review:

- **Integrasi Multi-API**: Tetap menggunakan tab **Direct3D 9**, **Direct3D 11**, dan **Direct3D 12** yang sudah ada, ditambah aksi **Run All (DXVK + VKD3D)** (UI & CLI `--api=all`). `--api=all` berjalan sebagai **self-subprocess per API** (orang tua men-spawn exe yang sama dengan `--api=dx9|dx11|dx12`, menunggu selesai, lalu mengagregasi berkas hasilnya) — bukan satu proses, agar crash satu API tidak membunuh API lain dan tidak ada tabrakan state-cache DXVK antar-API.
- **Cakupan DXVK (DX9/D3D9Ex + DX11)**: Fitur game inti, **D3D9Ex** & *vendor hacks* (`INTZ`, `NULL`, `RESZ`, `ATOC`, `DF16/DF24`) dengan probe **per-format per-usage**, serta stress test **pipeline compile / GPL-or-classic cache** (*cold* vs *warm*) yang jujur soal mekanisme mana yang benar-benar engage.
- **Perluasan VKD3D-Proton (DX12)**: Memperluas simulasi Fase 0–8 agar tidak sekadar membaca *probe*, melainkan mengeksekusi langsung fitur modern sesuai kapabilitas GPU (**Wave Ops SM6**, **Root Signature 1.1+ / Dynamic Resources**, **Enhanced Barriers**, **VRS**, **Inline RayQuery DXR**, **Tiled/Sparse Resources**, serta **PSO / Shader Cache Burst**) — dengan prasyarat urutan yang eksplisit (lihat Decision 5).
- **Keamanan Fitur Opsional (`exit=0`)**: Fitur lanjut yang tidak didukung GPU/driver (DXR, VRS, Mesh Shader, Enhanced Barriers, Sampler Feedback, DGC, *vendor hacks* DX9 tertentu, **Stream Output, Tessellation, predicated rendering**) dicatat sebagai `skipped=1` **informasional** dan **tidak pernah** memicu `exit=2`. Klasifikasi “wajib” hanya untuk fitur inti yang memang menjadi syarat feature level.
- **Laporan Gabungan DXVK + VKD3D**: Menghasilkan satu laporan ringkasan gabungan (ASCII murni) yang menyatukan status DXVK dan VKD3D sekaligus, sambil tetap menyediakan log `RESULT` dan `Caps` terperinci per API. Laporan ditulis **inkremental per fase** agar hasil parsial selalu selamat bila proses mati di fase berikutnya.

---

## 1. Overview & Core Concept

### What It Does
Pembaruan ini menyetarakan kedalaman pengujian di seluruh ekosistem translasi Vulkan utama pada Windows/Wine/Winlator:
1. **Lapisan DXVK (Direct3D 9/9Ex & Direct3D 11)**: Menambahkan mesin simulasi terfase serupa DX12 untuk memvalidasi *Fixed-Function Pipeline*, *Shader Model 2/3/5*, *Deferred Context*, *Compute/UAV Atomics*, *Indirect Draw/Dispatch*, *Stream Output & Tessellation (capability-gated)*, **D3D9Ex**, *vendor hacks* (`INTZ`, `NULL`, `RESZ`, `ATOC`), serta *stress test* **pipeline compile & cache** (*cold* vs *warm*, dengan engage-report jujur GPL-vs-classic).
2. **Lapisan VKD3D-Proton (Direct3D 12)**: Meningkatkan suite Fase 0–8 yang sudah ada dengan **Fase 8 Eksekusi Aktif** dan **Fase 9 Fitur Modern**, memverifikasi jalur *Wave Ops*, *Root Signature 1.1/Dynamic Resources*, *Enhanced Barriers*, *VRS*, *RayQuery DXR*, *Tiled Resources*, dan *PSO Cache Burst* melalui *readback* deterministik apabila kapabilitas tersedia.
3. **Agregator Laporan Gabungan**: Mengumpulkan ringkasan hasil **DXVK (DX9 + DX11)** dan **VKD3D-Proton (DX12)** ke dalam satu dokumen ringkasan terpadu yang mudah dibaca manusia maupun diparsing mesin. Seluruh logika format agregasi berada di header C++ *pure* (tanpa Win32) agar teruji penuh di host test.

### Target Audience & Key Value
- **Pengguna Awam / Gamer Kontainer (Winlator, Wine, Proton)**: Dapat menjalankan satu tombol **Run All (DXVK + VKD3D)** atau menguji tab satu per satu, lalu melihat kartu **Pass / Fail** yang langsung merangkum kesiapan DXVK dan VKD3D pada perangkat mereka.
- **Pengembang Wrapper & Penguji Driver (Turnip, Mali, DXVM, DXVK, vkd3d-proton)**: Mendapatkan reproduksi cepat satu-perintah untuk fitur spesifik (mis. `INTZ`, `GPL`, `EnhancedBarriers`, atau `RayQuery`) beserta laporan terpadu berisi pemetaan langsung ke ekstensi Vulkan terkait **dan** bukti mekanisme mana yang benar-benar di-engage DXVK/VKD3D dari log-nya sendiri.

---

## 2. User Experience & Visual Design

### Key User Flows
1. **Menjalankan Suite Tunggal atau Gabungan**:
   - Di dalam tab **Direct3D 9**, **Direct3D 11**, atau **Direct3D 12**, tombol **Run Verification** mengeksekusi verifikasi BCn + seluruh fase simulasi DXVK/VKD3D untuk API tersebut dan langsung memperbarui bagian API itu di laporan gabungan.
   - Tombol baru **Run All (DXVK + VKD3D)** (atau `--api=all` di CLI) mengeksekusi DX9 -> DX11 -> DX12 sebagai **subprocess terpisah per API**, lalu menerbitkan laporan ringkasan gabungan lengkap. Crash di satu API tidak membatalkan API berikutnya.
2. **Kontrol Lanjutan (`+ Advanced Options`)**:
   - Opsi **Heavy Pipeline / Cache Stress** (`--heavy`, alias `--dx12-heavy` dan `--dxvk-heavy` tetap didukung) mengaktifkan ledakan permutasi pipeline intensif (GPL DXVK dan PSO/Fossilize VKD3D) **dan** mempreferensikan semua mekanisme DXVK lewat env (`DXVK_CONFIG` prefer-enable, lihat §4). Tanpa opsi ini, simulasi dasar tetap berjalan aman dalam batas ukuran ringan, env preferensi tidak disetel, dan rung ekstrem dicatat sebagai `not_run=1`.
3. **Kartu Hasil UI & Detail Teknis**:
   - **Tampilan Default (Pemula)**: Menampilkan kartu **Pass / Compatible** atau **Issues Detected**, badge hijau/merah untuk sub-sistem utama (seperti *Shaders/Pipeline*, *Compute/UAV*, *D3D9Ex/Hacks*, *GPL/PSO Cache*, *Modern VKD3D*). Label UI baru sengaja **dibatasi seminimal mungkin** (judul tombol + badge status memakai string yang sudah ada) agar beban lokalisasi 5 bahasa + RTL tidak meledak; seluruh rincian teknis hidup di berkas laporan ASCII (Inggris), bukan di UI.
   - **Tampilan `+ Technical Details`**: Memperluas tabel rincian per fase DXVK/VKD3D (Status `PASS` / `FAIL` / `INFO_SKIP` / `NOT_RUN`, catatan penyebab Vulkan, mekanisme yang engage menurut log DXVK, dan perbandingan waktu *Cold* vs *Warm*).
   - **Multi-Bahasa & RTL**: String UI baru yang tak terhindarkan mengikuti 5 bahasa antarmuka (Inggris, Indonesia, Rusia, Mandarin, Arab dengan tata letak RTL), sedangkan seluruh berkas teks laporan tetap 100% 7-bit ASCII Inggris.

---

## 3. Key Product Decisions & Trade-Offs

### Decision 1: Eksekusi Berbasis Kapabilitas dengan *Informational Skip* Aman
- **Chosen Approach**: Setiap fitur lanjut (DX9 vendor hacks, Stream Output, Tessellation, predicated rendering, dual-source blending opsional, DXR, VRS, Mesh Shader, Enhanced Barriers, Sampler Feedback, DGC, Dynamic Resources SM 6.6, Tiled Resources) diperiksa dulu melalui kueri kapabilitas device yang sesuai **sebelum** shader/pipeline/fase dikirimkan. Probe dilakukan dengan parameter usage/flag yang benar (mis. `CheckDeviceFormat` per-usage untuk FourCC depth DX9; `D3D11_FEATURE_DATA_*` untuk SO/tessellation/dual-source; `CheckFeatureSupport` OPTIONS5–12 untuk DX12). Jika tidak didukung, baris dicatat `skipped=1` dengan alasan jelas dan `requiredIfSkipped = false` — tidak pernah memicu `exit=2`.
- **Why**: GPU seluler (Mali/Adreno) dan driver/vulkan-ry yang berbeda mengekspos ekstensi secara bertahap; mengeksekusi shader yang tidak didukung akan memicu *device lost* atau hang, sedangkan menandainya wajib akan menimbulkan kegagalan palsu pada perangkat yang memang tidak mendukung fitur opsional tersebut. Klasifikasi “wajib” hanya dipakai untuk fitur inti feature level (mis. deferred context di FL 11.0, FFP dasar di HAL DX9).
- **Alternatives Considered**: Memaksa kompilasi/eksekusi semua shader atau memicu `exit=2` jika fitur lanjut tidak ada—ditolak karena bertentangan dengan kebutuhan keandalan lintas perangkat.

### Decision 2: Laporan Gabungan sebagai Agregator di Atas Log Per-API
- **Chosen Approach**: Mempertahankan keluaran `RESULT` dan `Caps` terperinci per API agar alat parsing lama tidak rusak, sambil menyediakan **Unified Suite Summary Report** terpadu yang otomatis merangkum statistik DX9 (DXVK), DX11 (DXVK), dan DX12 (VKD3D) dalam satu laporan tunggal. Logika agregasi adalah fungsi *pure* di header tersendiri (mis. `bcn_unified_report.hpp`, tanpa Win32/D3D) agar teruji penuh di host C++ test; `BCnBench.cpp` hanya memanggilnya.
- **Why**: Menjawab kebutuhan satu laporan gabungan untuk DXVK + VKD3D tanpa memecah kompatibilitas mundur bagi skrip uji yang sudah mem-parsing format per-API, sekaligus membuat format laporan benar-benar bisa di-unit-test.
- **Alternatives Considered**: Menghapus berkas hasil per-API dan hanya menulis satu file—ditolak agar integrasi CLI per-API tetap mulus.

### Decision 3: Laporan Inkremental + Isolasi Proses untuk `Run All`
- **Chosen Approach**:
  - Setiap fase menulis baris hasilnya ke berkas RESULT **segera setelah selesai** (append + flush), bukan menunggu suite berakhir. Hasil parsial selalu selamat bila fase berikutnya crash/hang.
  - `--api=all` dan tombol **Run All** men-spawn proses anak artisan yang sama per API (`--api=dx9`, `--api=dx11`, `--api=dx12`), menunggu exit code masing-masing, lalu mengagregasi berkas RESULT per API menjadi laporan gabungan. Crash di satu API dicatat sebagai `FAIL (process died, exit=<code>)` untuk API itu dan tidak membatalkan API lain.
- **Why**: Suite ini sengaja memanggil jalur yang historis rapuh (D3D9Ex present, pipeline burst, BLAS build). Satu proses tunggal berarti satu crash membunuh seluruh bukti. Isolasi per proses adalah pola yang sama dengan yang dipakai harness container lain (process-per-job), dan sekaligus menghindari tabrakan state-cache DXVK antar-API dalam satu proses.
- **Alternatives Considered**: Satu proses untuk semua API dengan try/catch sekeliling fase—ditolak: device-lost Windows tidak bisa ditangkap sebagai exception C++ secara andal, dan hang tidak tertangkap sama sekali.

### Decision 4: Isolasi Batas Aman *Pipeline Compile / Cache Stress*
- **Chosen Approach**: Mengukur *cold pass* vs *warm pass* pada ratusan variasi kombinasi state (*blend × depth × rasterizer*) dalam anggaran waktu terjaga: loop permutasi memeriksa elapsed setiap 16 kombinasi dan berhenti sopan (sisa dicatat `not_run=1`) bila anggaran default (mobile) habis; `--heavy` menaikkan anggaran itu. Definisi pengukuran yang eksplisit:
  - **Cold (in-process)**: penciptaan + draw pertama tiap permutasi, diakhiri sync penuh (draw + readback) agar waktu kompilasi async DXVK benar-benar teratribusi, bukan hanya waktu submission.
  - **Warm (in-process)**: pengulangan persis yang sama setelah cache in-memory DXVK terisi.
  - **Warm (cross-run)**: hanya diklaim bila berkas state-cache DXVK dari run sebelumnya ditemukan utuh; bila perlu kontras sejati, mode heavy boleh menghapus berkas cache sebelum pass cold (dengan nama berkas dicatat di laporan).
  - **Engage honesty**: laporan mencatat mekanisme yang *benar-benar* dipakai menurut log DXVK (`Graphics pipeline libraries supported/not supported`, `descriptorBuffer` feature, daftar extension aktif) — speedup cold→warm **tidak** diklaim sebagai bukti GPL, karena state-cache classic pun menghangat. Di atas DXVM, ekspektasi tertulisnya adalah GPL **tidak** engage (feature EXT sengaja disembunyikan DXVM; lihat Decision 6) sehingga yang terukur adalah jalur classic + state cache.
- **Why**: Menangkap regresi stutter DXVK GPL/classic dan PSO cache VKD3D secara nyata tanpa menyebabkan *timeout* GPU (TDR) di perangkat terbatas, dan tanpa label yang menipu.
- **Alternatives Considered**: Klaim “GPL PASS” dari speedup saja—ditolak (ambigu, lihat di atas); burst tak terbatas—ditolak (TDR pada Mali).

### Decision 5: Urutan Prasyarat DX12 yang Eksplisit
- **Chosen Approach**: Fase aktif DX12 (8/9) dijadwalkan **setelah** crash pembuatan descriptor heap di DXVM selesai (saat ini crash terjadi sebelum fase scene mana pun jalan di DX12 via DXVM), dan pekerjaan blob DXIL untuk Wave Ops / Int64 (shader SM 6.5+, diregenerasi lewat `gen_dxil_blobs.py` beserta vektor verifikasinya) dikerjakan sebagai tugas pendahulu yang terpisah. Sampai prasyarat itu terpenuhi, DX12 tetap pada simulasi Fase 0–7 yang sudah ada dan Phase 8/9 melaporkan `not_run` dengan alasan dependensi — bukan `FAIL`.
- **Why**: Tanpa urutan ini, keseluruhan DX12 akan tampak “rusak” padahal suite tidak pernah mencapai fase aktifnya.
- **Alternatives Considered**: Menggabung semuanya dalam satu perubahan dan membiarkan DX12 gagal sampai DXVM diperbaiki—ditolak (laporan tidak bisa dipilah).

### Decision 6: Request Mekanisme via Env, Bukan Pemaksaan
- **Chosen Approach**: Hanya dengan `--heavy` (alias `--dx12-heavy`/`--dxvk-heavy`), BCnBench menyetel env sebelum device pertama dibuat:
  - `DXVK_CONFIG=dxvk.enableGraphicsPipelineLibrary=True;dxvk.enableDescriptorBuffer=True;dxvk.enableMemoryDefrag=True;dxvk.trackPipelineLifetime=True;dxvk.useRawSsbo=True;dxvk.tilerMode=True`
  - Selalu pada mode verify: `DXVK_LOG_PATH` diarahkan ke berkas yang diketahui agar engage-report bisa dibaca; `DXVK_LOG_LEVEL=info`.
  DXVK tetap meng-gate setiap opsi berdasarkan kapabilitas device (preferensi `True` tidak menciptakan fitur yang tidak ada), dan config env DXVK dibaca **setelah** `dxvk.conf`, sehingga preferensi ini menang atas berkas pengguna.
- **Why**: “Mengaktifkan semua mekanisme” pada level aplikasi berarti *meminta dan melatihnya*, bukan memfitnah driver. Engage-report (Decision 4) yang membuktikan mana yang benar-benar hidup.
- **Alternatives Considered**: Menulis `dxvk.conf` di samping exe—ditolak sebagai mekanisme utama (mudah tertimpa instalasi container dan urutannya kalah dari env); tetap boleh sebagai dokumentasi preset container, bukan sebagai kode.

---

## 4. Technical Architecture & Data Strategy

### Architecture & Component Diagram
```
┌──────────────────────────────────────────────────────────────────────────────┐
│                 BCnBench Launcher (Tabs: DX9 | DX11 | DX12)                  │
│   [Run Verification]  [Run All: DXVK + VKD3D]  [+ Tech Details]  [+ Adv]     │
└──────────────┬────────────────────────┬────────────────────────┬─────────────┘
               │ --api=dx9|dx11|dx12     │ --api=all (spawn per API, tunggu,   │
               │ (in-process)            │  agregasi berkas RESULT)             │
               ▼                        ▼                                        │
┌──────────────────────────┐ ┌──────────────────────────┐ ┌────────────────────┐ │
│  DXVK: D3D9 / D3D9Ex     │ │  DXVK: D3D11             │ │  VKD3D: D3D12      │ │
│ ──────────────────────── │ │ ──────────────────────── │ │ ────────────────── │ │
│ • D9-0: Ex + VendorHacks │ │ • D11-0: Caps & FL 11_1  │ │ • P0-7: Core Suite │ │
│   (probe per-usage)      │ │ • D11-1: Deferred Ctx/CL │ │ • P8: Active VRS,  │ │
│ • D9-1: FFP<->SM3 & Inst │ │ • D11-2: CS & UAV Atomic │ │   Mesh & RayQuery  │ │
│ • D9-2: Pools & StateBlk │ │ • D11-3: Indirect & Pred │ │ • P9: RS 1.1, Wave,│ │
│ • D9-3: MRT/Query/Stretc │ │ • D11-4: GS/SO & Tess    │ │   EnhancedBarriers,│
│ • D9-4: INTZ/NULL/RESZ/  │ │   (capability-gated)     │ │   Tiled, PSO Cache │ │
│         ATOC Real Passes │ │ • D11-5: DualBlend/MSAA  │ │   (setelah prasyarat│
│ • D9-5: Pipeline Burst   │ │ • D11-6: DynMap/Subres   │ │    Decision 5)     │ │
│   Cold/Warm + Engage     │ │ • D11-7: Pipeline Burst  │ │                    │ │
│                          │ │   Cold/Warm + Engage     │ │                    │ │
└──────────────┬───────────┘ └──────────────┬───────────┘ └─────────┬──────────┘ │
               │    Tiap fase: tulis RESULT + flush segera           │            │
               └────────────────────────────┼───────────────────────┘            │
                                            ▼                                    │
┌──────────────────────────────────────────────────────────────────────────────┐
│           7-Bit ASCII Diagnostics & Unified Report Aggregator                │
│ • Per-API RESULT & Caps (ok / skipped / info_skip / not_run + VK mapping)    │
│ • Engage lines dari log DXVK/VKD3D (GPL?, descriptor buffer?, versi DXVK)    │
│ • Unified DXVK + VKD3D Summary Report (Combined Pass/Fail/Skip + Readiness)  │
│ • Host-Testable Pure C++ Verification (CLI, Schema, Offline & ASCII Checks)  │
└──────────────────────────────────────────────────────────────────────────────┘
```

### Matriks Cakupan Fitur Lengkap

#### 1. DXVK — Direct3D 9 & D3D9Ex (`--api=dx9`)
| Fase | Fitur DXVK yang Dipanggil | Perlakuan Jika Tidak Didukung |
|---|---|---|
| **D9-0** | Probe `Direct3DCreate9Ex`, `D3DCAPS9`, FourCC `INTZ`/`NULL`/`RESZ`/`ATOC`/`DF16`/`DF24`/`RAWZ` — `CheckDeviceFormat` **per format per usage** (depth-stencil, lockable, tekstur) | Status masuk `Caps`; `skipped=0` kecuali device gagal total -> `exit=2`. |
| **D9-1** | *Fixed-Function Pipeline* (`AlphaTest`, `Fog`, `ClipPlane`) -> `vs_3_0`/`ps_3_0`, plus *Stream Frequency Instancing* | Wajib pada HAL (`exit=2` bila kapabilitas dasar hilang). Catatan dependensi: clip plane mengandalkan clip/cull distances yang di-spoof DXVM >= 0.5.11. |
| **D9-2** | Kolam `DEFAULT`/`MANAGED`/`DYNAMIC` (`LOCK_DISCARD`/`NOOVERWRITE`), `IDirect3DStateBlock9` (capture/apply + readback verifikasi) | Wajib pada HAL. |
| **D9-3** | *Multiple Render Targets (MRT 4x)*, `D3DQUERYTYPE_OCCLUSION`/`EVENT`, `StretchRect`, `GetRenderTargetData` | MRT4 & Query dicek sesuai `NumSimultaneousRTs`; *skip* informasional jika `< 4`. |
| **D9-4** | `IDirect3DDevice9Ex` (`CheckDeviceState`, `PresentEx`), render kedalaman ke **`NULL`** RT, sampling **`INTZ`**, resolve **`RESZ`**, **`ATOC`** — hanya format yang lolos probe per-usage D9-0 yang dieksekusi | *Vendor hack* yang ditolak probe ditandai `skipped=1` **informasional** (`exit=0`). Fase ini berjalan **paling akhir** di DX9 (jalur PresentEx paling rapuh) dan hasilnya sudah ter-flush sebelum fase mulai. |
| **D9-5** | *Pipeline / State Permutation Burst* (permutasi blend, alpha-test, stencil, shader) mengukur waktu **Cold vs Warm** sesuai metodologi Decision 4 (sync eksplisit; engage-report membedakan GPL vs classic) | Varian berat opt-in dengan `--heavy` (tanpa flag -> `not_run=1` untuk rung ekstrem; burst ringan tetap jalan). |

#### 2. DXVK — Direct3D 11 (`--api=dx11`)
| Fase | Fitur DXVK yang Dipanggil | Perlakuan Jika Tidak Didukung |
|---|---|---|
| **D11-0** | Probe `D3D11_FEATURE_D3D11_OPTIONS` / `OPTIONS1..5`, Feature Level 11.1, format & kapabilitas UAV | Lapor lengkap pemetaan fitur ke Vulkan di `Caps`. |
| **D11-1** | *Deferred Context* multi-rekaman + `FinishCommandList` + `ExecuteCommandList` + readback | Wajib di FL >= 11.0 (verifikasi: hasil command list deferred harus sama dengan immediate). |
| **D11-2** | *Compute Shader* + *Raw/Structured Buffer* + *Typed UAV Load/Store* + `InterlockedAdd`/`Max` | Inti wajib; typed UAV tambahan mengikuti hasil probe (informasional bila format opsional absen). |
| **D11-3** | `DrawInstancedIndirect`, `DispatchIndirect`, `D3D11_QUERY_OCCLUSION`, `TIMESTAMP`; `PREDICATE` hanya bila kapabilitas predicated rendering tersedia | Indirect/query wajib pada FL >= 11.0; predicate *skip* informasional bila tidak didukung. |
| **D11-4** | *Geometry Shader*, *Stream Output (SO)* readback ke CPU, *Hull/Domain Tessellation* — semuanya **capability-gated** via feature-data probe sebelum eksekusi | **Informational skip bila kapabilitas absen** (`exit=0`). Bukan wajib: SO di DXVK adalah jalur emulasi dan tessellation bergantung dukungan driver; ketiadaannya bukan kerusakan. |
| **D11-5** | *Dual-Source Blending* (di-gate feature dual-source), `SampleMask`/ATOC, *Depth Typeless* + *PCF Comparison Sampler*, MSAA 4x `ResolveSubresource` | Fitur opsional yang absen ditandai `skipped=1` **informasional** jika tidak didukung. |
| **D11-6** | Rantai `MAP_WRITE_DISCARD` / `NO_OVERWRITE` (anti-*stall*) & `CopySubresourceRegion` parsial 2D/3D | Wajib. |
| **D11-7** | *Graphics Pipeline Library (`VK_EXT_graphics_pipeline_library`)* & *State Cache* (Cold vs Warm pass di berbagai permutasi blend/depth/raster, metodologi Decision 4) | Ukuran aman default time-boxed; ledakan permutasi masif hanya dengan `--heavy` (`not_run=1` jika nonaktif/anggaran habis). Hasil selalu disertai engage-line: mekanisme yang terukur bisa jadi classic+state-cache, bukan GPL. |

#### 3. VKD3D-Proton — Direct3D 12 (`--api=dx12`)
| Fase | Pembaruan Fitur VKD3D-Proton | Perlakuan Jika Tidak Didukung GPU |
|---|---|---|
| **Phase 0–7** | Simulasi inti yang sudah ada (Device, Heaps 1k/64k/1M, RootSig 64dw, Fences & Async Compute, Indirect/DGC, UAV/ClearUAV/Append, Typeless D24S8, Copy Queue BC1–BC7) | Sesuai aturan baku: DGC & 1M tanpa `--heavy` tidak memicu `exit=2`. |
| **Phase 8 (Aktif)** | Eksekusi nyata berdasarkan hasil probe: **Mesh Shader Dispatch**, **Variable Rate Shading (`RSSetShadingRate`)**, **Inline RayQuery / DXR (BLAS+TLAS + CS RayQuery readback)**, serta **Sampler Feedback** | **Informational Skip (`requiredIfSkipped = false`)** — memverifikasi jika tersedia, mencatat `skipped=1` aman tanpa `exit=2` jika absen. **Prasyarat:** hanya dijadwalkan setelah crash descriptor-heap DXVM selesai (Decision 5); sebelum itu fase melaporkan `not_run` beralasan dependensi. Ekspektasi perangkat target (Mali-G615): Mesh/VRS/RayQuery hampir pasti skip — itu hasil yang valid, bukan kegagalan suite. |
| **Phase 9 (Baru)** | **Wave Ops & Int64 Shader Ops** (SM 6.x DXIL — membutuhkan regenerasi blob via `gen_dxil_blobs.py` + vektor verifikasi host), **Root Signature 1.1 & Dynamic Resources** (`SM 6.6` `ResourceDescriptorHeap` bila tersedia), **Enhanced Barriers** (`OPTIONS12` + `VK_KHR_synchronization2`), **Tiled / Sparse Resources**, dan **PSO / Shader Cache Cold-vs-Warm Burst** | Kapabilitas opsional (`EnhancedBarriers`, `DynamicResources`, `Tiled`) dicatat `skipped=1` **informasional** (`exit=0`) jika tidak didukung; PSO berat butuh `--heavy` (`not_run=1` jika nonaktif). Prasyarat yang sama dengan Phase 8. |

### Data Strategy, CLI & Unified Report Format
- **Unified Summary Snapshot**: Menyimpan status ringkas per API (`DX9`, `DX11`, `DX12`) ke dalam satu struktur *in-memory* (hasil agregasi dibaca dari berkas RESULT per API — sumber kebenaran tetap berkas per API) dan berkas laporan gabungan (`BCnBench_Suite_<arch>_Report.txt`), menampilkan:
  - Total kasus, Pass, Fail, Required Skip, Info Skip, dan Not Run per lapisan translasi (`DXVK-DX9`, `DXVK-DX11`, `VKD3D-DX12`).
  - Matriks fitur cepat (*Vendor Hacks*, *Pipeline Cache Speedup*, *VKD3D Ultimate Tiers*) dalam format ASCII murni 7-bit agar aman diparsing skrip eksternal.
  - Baris engage per API (dari log DXVK/VKD3D): versi DXVK (`DXVK: vX.Y.Z`), `graphics_pipeline_libraries=supported|not_supported|unknown`, `descriptor_buffer=0|1|unknown`, nama device — bukti mekanisme, bukan klaim.
  - Bila satu API mati di tengah (subprocess exit != 0 tanpa RESULT lengkap), agregator mencatat API itu sebagai `FAIL (process died)` dan tetap menerbitkan laporan gabungan dari API lain.
- **Penulisan Inkremental**: Setiap fase meng-append baris hasilnya ke RESULT per-API + flush **saat fase selesai** (bukan di akhir suite), sehingga kegagalan fase berikutnya tidak menghapus bukti fase sebelumnya.
- **Kontrol CLI Terpadu**:
  - `--api=dx9|dx11|dx12|all` (menjalankan satu API in-process, atau seluruh suite DXVK + VKD3D sebagai subprocess per API secara berurutan).
  - `--sim=phaseN|all` (tetap bekerja sebagai irisan bersama `--formats=` di setiap API).
  - `--heavy` (alias `--dx12-heavy` / `--dxvk-heavy`) untuk membuka uji skala berat GPL / PSO / Heap 1M **dan** env preferensi semua mekanisme (Decision 6). Burst tetap time-boxed (Decision 4).
- **Jaminan Offline & Host Testing**:
  - Seluruh *parser* CLI, pemformat laporan gabungan DXVK+VKD3D, *parser* engage-report, *emitter* skema saat `device_unavailable`, serta pengujian invarian ASCII 7-bit murni adalah fungsi *pure* di header tersendiri dan teruji penuh di *host C++ unit tests* Linux CI. Kode GUI (`BCnBench.cpp`) hanya memanggil fungsi-fungsi itu — tidak memformat laporan sendiri.

---

## 5. Urutan Implementasi (terbaru)

1. **Agregator pure header + engage parser + penulisan inkremental** (fondasi laporan; host-testable dulu).
2. **DX11-7/D9-5 burst** dengan metodologi Decision 4 + env preferensi Decision 6 (tanpa menunggu DXVM apa pun; engage-report akan jujur menunjukkan classic di atas DXVM).
3. **DX11-1..6** (deferred, compute/UAV, indirect/query, GS/SO/tessellation gated, dual-blend/MSAA, dynmap/copy) dan **DX9-0..4** (probe per-usage, FFP, pools/stateblock, MRT/query, vendor hacks real-pass dengan D9-4 terakhir).
4. **`--api=all` subprocess + agregasi** (setelah format per-API stabil).
5. **DX12 Phase 8/9** — hanya setelah prasyarat Decision 5 (heap DXVM + blob DXIL wave/int64), dengan ekspektasi skip Mali yang tertulis.

## 6. Verification

- Host: unit test untuk parser CLI (`--api=all`, `--heavy` + alias), formatter agregator (termasuk kasus subprocess mati), engage parser (log sintetis: GPL supported/not, descriptor buffer, versi DXVK, log hilang), invarian ASCII, dan skema `device_unavailable`.
- Device (Bannerlator + DXVK + DXVM): `BCnBench_x64.exe --verify --api=all --heavy` → laporan gabungan terbit; per-API RESULT menunjukkan fase yang dijalankan/skip dengan alasan; engage lines cocok dengan log DXVK (`Found config env`, `Graphics pipeline libraries ...`).
- Regresi: run per-API lama (`--verify --api=dx11` tanpa `--heavy`) menghasilkan RESULT/Caps dengan format lama yang tidak berubah selain baris fase baru yang memang ditambahkan.

---

## Appendix A — Revision Changelog (vs draft sebelumnya)

1. **Klasifikasi wajib→gate**: D11-4 (GS/SO/Tessellation), predicate di D11-3, dan D9-4 diturunkan menjadi capability-gated informational skip; “wajib” dibatasi pada inti feature level.
2. **Vendor hacks DX9**: probe menjadi per-format per-usage; `RESZ`/`RAWZ` diperlakukan sebagai semantik khusus-usage, bukan cek daftar generik. Dependensi clip-plane pada spoof DXVM >= 0.5.11 dicatat.
3. **GPL jujur**: ditambahkan engage-report dari log DXVK (GPL engaged? descriptor buffer? versi DXVK) dan definisi cold/warm yang eksplisit (sync point, kontrol state-cache, time-box). Speedup tidak lagi diklaim sebagai bukti GPL; ekspektasi di atas DXVM ditulis sebagai classic-path.
4. **Env preferensi**: `--heavy` kini juga menyetel `DXVK_CONFIG` prefer-enable (Decision 6) — sebelumnya tidak ada mekanisme request sama sekali di rencana.
5. **Isolasi crash**: penulisan RESULT inkremental per fase + `--api=all` sebagai self-subprocess per API dengan agregasi berkas (sebelumnya satu proses).
6. **DX12 prasyarat**: urutan kerja eksplisit (heap DXVM + regenerasi blob DXIL wave/int64) dan ekspektasi skip Mali-G615 tertulis; sebelum itu Phase 8/9 = `not_run` beralasan, bukan FAIL.
7. **Aggregator pure header**: formatter laporan gabungan + parser engage dipindah ke header tanpa Win32 agar klaim host-testable benar-benar terpenuhi.
8. **UI dipangkas**: label UI baru dibatasi seminimal mungkin; rincian teknis hidup di berkas ASCII, bukan di UI 5-bahasa.
