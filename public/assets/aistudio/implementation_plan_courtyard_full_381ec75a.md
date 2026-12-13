# Temple Courtyard Final Validation Stage (Full Rewrite + Revisions)

Menambahkan tahap validasi akhir otomatis berbasis scene 3D **Temple Courtyard**
pada lima suite API grafis (`DX9`, `DX11`, `DX12`, `OpenGL`, `Vulkan`) di Windows dan Linux.
Setiap suite akan merender scene secara offscreen pada pose kamera dan pencahayaan
deterministik (`t = 10.0s`) dan membandingkan hasil render terkompresi
(`BC1`, `BC3`, `BC5`, `BC7`) terhadap referensi `RGBA8`, mencatat waktu eksekusi (`ms`),
menandai kegagalan sesuai kebijakan per-API/per-device, dan menyimpan pasangan PNG pembanding
bila terjadi mismatch.

## Execution Target and Environment

Target validasi utama adalah **Windows x64 executable di bawah Wine pada Android**,
dengan downstream **DXVM di atas Mali blob dan PanVK**. Native Linux adalah target
sekunder untuk CI/desktop.

Backend yang harus dipastikan memiliki jalur headless yang cocok:

- **DX9/DX11/DX12**: offscreen API object di bawah Wine dan DXVK/vkd3d-proton.
- **OpenGL**: hidden WGL pada Windows/Wine, EGL surfaceless pada native Linux.
- **Vulkan**: offscreen image melalui `winevulkan` pada Windows/Wine,
  atau `VK_EXT_headless_surface` pada native Linux.

Courtyard tidak boleh membuka swapchain baru. Jalur present/presenter tidak boleh
menjadi prasyarat penyelesaian verifikasi, karena dapat menambah stall pada presenter.

## User Review and Critical Decisions

### Decision 1 — Execution Scope

Temple Courtyard berjalan otomatis pada:

- CLI: `--verify`, `--full`, `--api=all`
- GUI: tombol **Run Verification** pada Windows maupun Linux

Tahap ini dilewati pada:

- `--quick`
- filter fase terisolasi `--sim=...`
- `BCNBENCH_NO_COURTYARD=1`

### Decision 2 — Validation Matrix

Scene dirender dalam empat mode:

| Case | Albedo | Normal | Catatan |
|---|---|---|---|
| `courtyard_bc1` | BC1 | RGBA8 | Validasi tekstur BC1 |
| `courtyard_bc3` | BC3 | RGBA8 | Validasi tekstur BC3 |
| `courtyard_bc5` | RGBA8 | BC5 | Validasi normal map BC5 |
| `courtyard_bc7` | BC7 | RGBA8 | Validasi tekstur BC7 |

Setiap mode dibandingkan piksel demi piksel terhadap frame referensi `RGBA8`
pada pose kamera, pencahayaan, material, dan timestamp yang sama (`t = 10.0s`).

Referensi dibuat dinamis per API dan per GPU, bukan PNG golden global. Pendekatan
ini mengisolasi akurasi dekompresi BCn dari perbedaan kecil rasterisasi,
pembulatan shadow map, dan presisi trigonometri antar driver/vendor:

- NVIDIA
- AMD
- Intel
- ARM Mali
- PanVK
- Mesa llvmpipe

### Decision 3 — Failure Policy

Kegagalan dibedakan menjadi tiga kelas:

1. **Format tidak tersedia secara struktural pada API**
   - API tidak mendefinisikan format tersebut.
   - Contoh: BC7 pada D3D9; Vulkan/OpenGL tanpa dukungan kompresi BC.
   - Hasil: `skipped=1`, misalnya `reason=dx9_unsupported_format`.
   - Tidak menggagalkan suite.

2. **Format didefinisikan API, tetapi device menolaknya**
   - Format seharusnya tersedia berdasarkan API, tetapi device/driver tidak
     mengeksposnya.
   - Hasil: `ok=0 reason=required_format_unsupported`.
   - Menggagalkan suite.

3. **Rendering, readback, atau output tidak valid**
   - Pipeline gagal dibuat.
   - Offscreen target gagal dibuat.
   - Shadow pass atau forward pass gagal.
   - Readback gagal.
   - Frame referensi kosong/blank.
   - Hasil: `ok=0`.
   - Menggagalkan suite.

Matriks format per API:

| API | BC1 | BC3 | BC5 | BC7 | Penjelasan |
|---|---|---|---|---|---|
| DX9 | wajib | wajib | wajib (UNORM) | skip struktural | D3D9 tidak memiliki BC7 |
| DX11 | wajib | wajib | wajib | wajib | Dukungan DXVK 3.x |
| DX12 | wajib | wajib | wajib | wajib | vkd3d-proton; PSO tanpa pipeline-library segment |
| Vulkan | sesuai device | sesuai device | sesuai device | sesuai device | Periksa `textureCompressionBC` |
| OpenGL | sesuai device | sesuai device | sesuai device | sesuai device | Periksa ekstensi BC |

"Wajib" hanya berlaku bila format tersedia pada API dan device. Jika tidak
tersedia secara struktural, kasus menjadi skip informasional.

### Decision 4 — Timing and PNG Dumping

Setiap baris hasil mencatat:

- `ms`: waktu render dan readback
- `max_delta`
- `limit`
- rentang intensitas piksel
- checksum RGBA
- format token yang digunakan
- alasan kegagalan bila `ok=0`

Semua pengukuran wajib memakai `std::chrono::steady_clock`.
QPC/`GetTickCount` tidak boleh digunakan karena terbukti meleset besar
pada Wine/Android.

Bila validasi gagal dan `dump_png` aktif, simpan pasangan:

```text
<api>_<arch>_Courtyard_<mode>_gpu.png
<api>_<arch>_Courtyard_<mode>_ref.png
```

### Recommended Technical Defaults

- **Resolusi offscreen:** `256x256`.
- **Ukuran shadow map:** `1024x1024`.
- **Limit per mode**, bukan satu angka global:
  - BC1: `0.06`
  - BC3: `0.06`
  - BC5: `0.09`
  - BC7: `0.05`

Limit dapat dikalibrasi terhadap baseline Mali blob dan PanVK, tetapi tetap
ditulis per baris pada laporan.

- **Non-blank guard:**
  ```text
  raw_max - raw_min >= 0.05
  ```
  Jika frame referensi RGBA8 seragam/hitam, kasus gagal dengan
  `reason=courtyard_blank_frame`, walaupun `max_delta` bernilai nol.

Courtyard adalah **uji integrasi**, bukan pengganti gerbang akurasi format 2D.
Kasus tekstur 2D per format tetap menjadi otoritas utama akurasi BCn.

## Overview and Core Concept

### What It Does

Menutup setiap suite verifikasi API dengan uji rendering 3D penuh menggunakan
scene **Temple Courtyard**, yang terdiri dari:

- lantai batu
- pilar
- brazier api
- obelisk metalik
- kayu berukir
- batu rune bercahaya
- shadow map PCF
- dua point light dinamis

### Target Audience

- developer driver GPU
- pengembang translation layer seperti DXVK, vkd3d-proton, Zink, dan PanVK
- QA yang menjalankan regresi otomatis

### Key Value

Tes tekstur 2D tidak selalu menangkap masalah integrasi scene 3D, seperti:

- kesalahan descriptor binding pada banyak material
- kebocoran state antara shadow pass dan main pass
- kegagalan rekonstruksi normal BC5 pada shading PBR
- kerusakan render target offscreen
- kegagalan sampling pada material bertekanan tinggi

## User Experience and Verification Flow

### Key Flows

1. Pengguna menjalankan CLI (`--verify`, `--full`, `--api=all`) atau tombol
   **Run Verification** di GUI.
2. Progress estimator suite ditambah **empat kasus Courtyard per API**.
3. Setelah kasus tekstur 2D dan probe fase selesai, runner menyiapkan konteks
   offscreen.
4. Runner merender frame referensi RGBA8 pada `t = 10.0s`.
5. Frame referensi diperiksa tidak kosong.
6. Runner merender mode BC1, BC3, BC5, dan BC7.
7. Setiap mode dibandingkan dengan referensi.
8. Baris `courtyard_bc1` sampai `courtyard_bc7` dicatat tepat sebelum ringkasan
   akhir per API.
9. Pada `--api=all`, Unified Suite Report menampilkan ringkasan Courtyard per API.

### Feedback and Error States

| State | Hasil |
|---|---|
| Semua mode di bawah limit dan referensi valid | `ok=1` |
| Delta melebihi limit | `ok=0 reason=courtyard_delta_exceeded` |
| Pipeline/context/render/readback gagal | `ok=0 reason=courtyard_render_failed` |
| Frame referensi kosong | `ok=0 reason=courtyard_blank_frame` |
| Format tidak ada secara struktural | `skipped=1 reason=<api>_unsupported_format` |
| Format ada pada API tetapi ditolak device | `ok=0 reason=required_format_unsupported` |

## Product Decisions and Trade-offs

### Decision 1 — Referensi RGBA8 Dinamis per GPU

Membandingkan mode terkompresi dengan hasil RGBA8 dari GPU dan API yang sama
pada pose yang sama. Golden PNG global ditolak karena perbedaan rasterisasi,
filter, dan pembulatan antar driver dapat menghasilkan kegagalan semu.

### Decision 2 — Headless Offscreen Tanpa Swapchain

Seluruh backend merender ke offscreen target:

- DX9: offscreen RT + depth
- DX11: RTV + DSV
- DX12: RTV + DSV + readback buffer
- OpenGL: FBO offscreen
- Vulkan: color/depth image offscreen

Pendekatan ini menjaga CLI headless, SSH/CI, dan worker thread GUI tetap dapat
berjalan tanpa membuka jendela presentasi baru.

### Decision 3 — Evaluator Terpusat

Logika berikut ditempatkan pada satu utilitas bersama:

- normalisasi readback RGBA
- perhitungan `max_delta`
- pemeriksaan non-blank
- limit per mode
- pencatatan checksum
- pembuatan pasangan PNG kegagalan
- format token `note`

Tujuannya agar perilaku identik pada DX9, DX11, DX12, OpenGL, dan Vulkan.

### Decision 4 — Limit Per Mode

BC1, BC3, BC5, dan BC7 tidak memakai satu toleransi global. Limit per mode
menjaga sensitivitas terhadap artefak blok, channel swap, kesalahan normal map,
dan kegagalan sampling. Shadow dan pencahayaan PBR tetap memengaruhi hasil,
jadi Courtyard terutama menilai integrasi dan konsistensi, bukan menggantikan
tes akurasi 2D.

## Technical Architecture

### Component Diagram

```text
Verification Trigger
  --verify / --full / --api=all / GUI Verify
                |
                v
Suite Progress Estimator (+4 Courtyard cases per API)
                |
                v
Shared Temple Courtyard Verification Engine
  - deterministic geometry/materials
  - RGBA8 reference + non-blank guard
  - per-mode delta evaluator
  - failure PNG pair dumper
                |
      +---------+---------+---------+---------+
      |         |         |         |         |
    DX9       DX11      DX12       GL        VK
                |
                v
Reporting and Aggregation
  - incremental RESULT rows
  - per-API SUMMARY and rollups
  - Unified Suite Report
  - offline unavailable parity
  - host unit tests
```

### Data Model

| Case ID | Format Token | Binding yang diuji | Kebijakan |
|---|---|---|---|
| `courtyard_bc1` | `BC1_UNORM` | BC1 albedo + RGBA8 normal | wajib bila tersedia |
| `courtyard_bc3` | `BC3_UNORM` | BC3 albedo + RGBA8 normal | wajib bila tersedia |
| `courtyard_bc5` | `BC5_UNORM` | RGBA8 albedo + BC5 normal | wajib bila tersedia |
| `courtyard_bc7` | `BC7_UNORM` | BC7 albedo + RGBA8 normal | wajib bila tersedia; skip di DX9 |

### Determinism and Resources

- Geometri dan material dibuat secara deterministik.
- Tekstur BC dibuat dengan encoder yang sama seperti kasus 2D.
- Referensi RGBA8 memakai pose, kamera, pencahayaan, dan timestamp yang sama.
- Tidak ada jitter temporal atau sumber acak yang bergantung pada waktu sistem.
- Shadow resource harus dilepas antar-kasus.
- State render harus direset antar-mode dan antar-API pada `--api=all`.
- Material tidak boleh bergantung pada fitur Mali yang diketahui bermasalah,
  seperti sampling array/3D per-layer, kecuali tujuan kasus memang mengujinya.

### Per-Backend Adaptation

#### Direct3D 9

- Gunakan hidden verification device.
- Render shadow map dan forward scene ke offscreen RT + depth.
- Baca hasil menggunakan `GetRenderTargetData`.
- BC7 selalu skip struktural.

#### Direct3D 11

- Kompilasi shader Courtyard dan shadow pass.
- Render ke RTV + DSV offscreen `256x256`.
- Tidak memerlukan swapchain atau HWND.

#### Direct3D 12

- Siapkan command list, descriptor heap, shadow DSV, root signature, dan PSO
  secara offscreen.
- Baca hasil dari readback buffer yang ter-align.
- Jangan sertakan pipeline-library segment pada PSO Courtyard karena jalur
  tersebut bermasalah pada vkd3d-proton.
- Hubungkan kasus ke heartbeat/stall tracker agar kompilasi PSO yang lambat
  tidak terlihat sebagai hang tanpa label.

#### OpenGL

- Parameterisasi renderer agar mendukung target FBO offscreen:
  `targetFbo`, `targetW`, dan `targetH`.
- Setelah shadow pass, forward pass harus merender ke FBO tersebut, bukan
  framebuffer default `0`.
- Konteks dapat berupa hidden WGL atau EGL surfaceless.

#### Vulkan

- Gunakan runtime verifikasi headless tanpa `VK_KHR_surface` dan swapchain.
- Render ke color/depth image offscreen.
- Gunakan pipeline SPIR-V Courtyard.
- Salin color image ke staging buffer host-visible untuk readback.

## Reporting and Progress

### CLI and GUI Progress

Total kasus per API bertambah empat, termasuk kasus yang nantinya di-skip
karena format tidak tersedia. Progress bar harus memakai total tersebut agar
tidak mencapai 100% sebelum tahap akhir selesai.

Kategori `BC1`, `BC3`, `BC5`, dan `BC7` pada GUI diperbarui saat mode
Courtyard terkait selesai.

### RESULT Rows

Format baris mengikuti skema yang sudah ada dan memuat setidaknya:

```text
RESULT case=courtyard_bc1 fmt=BC1_UNORM vke=... size=256x256 mips=1 layers=1
mode=courtyard raw=<min>..<max> ok=1 max_delta=<delta> limit=<limit>
note=avg_rgba=...#<checksum> ms=<durasi>
```

Untuk kegagalan visual:

```text
RESULT case=courtyard_bc1 ... ok=0 reason=courtyard_delta_exceeded
  max_delta=<delta> limit=<limit> note=... dump=<prefix> ms=<durasi>
```

### Unified Suite Report

Tambahkan ringkasan singkat per API, misalnya:

```text
Courtyard: bc1=PASS(123ms,delta=0.041) bc3=PASS(...) bc5=SKIP(api) bc7=SKIP(api)
```

Offline/unavailable schema harus tetap menghasilkan jumlah baris yang sama.

### Heartbeat and Stall Handling

- Cetak breadcrumb sebelum setiap kasus Courtyard.
- Perbarui label kasus aktif pada stall tracker.
- Jangan membiarkan GUI tetap menunjuk kasus 2D terakhir saat Courtyard berjalan.
- Abort kooperatif harus mengikuti mekanisme watchdog yang sudah ada.

## Expected Suite Totals

Baseline saat ini perlu diperbarui setelah Courtyard ditambahkan. Contoh dampak
yang diharapkan:

| Downstream | DX9 | DX11 | DX12 |
|---|---|---|---|
| Mali blob | 23/6 menjadi sekitar 26/6 (+1 skip) | 62/6 menjadi 66/6 | 89/3 menjadi 93/3 |
| PanVK | 29/0 menjadi sekitar 32/0 (+1 skip) | 65/3 menjadi 69/3 | 90/2 menjadi sekitar 94/2 dengan burst off |

Angka aktual harus diverifikasi terhadap baseline BCnBench terbaru sebelum
dijadikan gate rilis.

## Risks and Constraints

### DirectX 12 / vkd3d-proton

- Jangan gunakan pipeline-library segment untuk PSO Courtyard.
- Kompilasi dingin pertama pada DX12 dapat lambat; heartbeat harus aktif.
- Kegagalan yang muncul setelah tiled-sparse tidak boleh langsung dikaitkan
  dengan Courtyard tanpa bukti log.

### Mali Blob

- Hindari ketergantungan pada sampling array/3D per-layer yang diketahui belum
  selalu benar.
- Frame referensi harus melewati non-blank guard agar kegagalan pipeline tidak
  lolos sebagai `max_delta=0.0`.
- Hasil BC yang benar pada kasus 2D tidak menjamin seluruh binding material
  scene benar; kegagalan Courtyard tetap merupakan sinyal integrasi yang valid.

### Vulkan and OpenGL Native

- Dukungan format BC berbeda antar driver dan platform.
- Format yang tidak tersedia secara struktural harus menjadi skip, bukan fail.
- Headless surface/context harus tersedia di Wine dan Linux; kegagalan membuat
  konteks headless harus dibedakan dari kegagalan render scene.

## Implementation Breakdown

### Phase 1 — Shared Evaluation Utilities

- Normalisasi readback RGBA.
- Perhitungan rentang intensitas dan checksum.
- Non-blank guard.
- Evaluator delta per mode.
- Pembuatan token hasil dan pasangan PNG.
- Unit test untuk seluruh helper.

### Phase 2 — One Backend Pilot

- Pilih satu backend yang paling cepat divalidasi, misalnya DX11 atau Vulkan.
- Dirikan scene deterministik dan jalur offscreen.
- Jalankan empat mode dan bandingkan delta terhadap limit awal.
- Kalibrasi limit terhadap hasil nyata.

### Phase 3 — Remaining D3D Backends

- Adaptasi DX9 dengan kebijakan BC7 skip.
- Adaptasi DX12 tanpa pipeline-library segment.
- Integrasikan heartbeat, timing, progress, dan pelaporan.

### Phase 4 — OpenGL and Vulkan Headless

- OpenGL: parameterisasi FBO offscreen.
- Vulkan: jalur image offscreen tanpa surface.
- Uji pada Windows/Wine dan Linux native.

### Phase 5 — Reporting and Regression Gates

- Perbarui progress estimator.
- Perbarui Unified Suite Report.
- Perbarui offline unavailable parity.
- Perbarui baseline suite.
- Jalankan host unit test dan smoke test headless.

## Definition of Done

- Empat kasus Courtyard tersedia pada setiap suite yang didukung.
- Kebijakan format per API sesuai matriks pada Decision 3.
- Limit per mode tercatat pada setiap baris hasil.
- Timing memakai `steady_clock`.
- Frame kosong tidak pernah menghasilkan pass.
- PNG kegagalan tersimpan bila `dump_png` aktif.
- GUI dan CLI menampilkan progres hingga kasus Courtyard terakhir.
- Tidak ada regresi pada kasus 2D dan probe yang sudah ada.
- Baseline suite diperbarui pada Mali blob dan PanVK.
- Host unit test hijau.

## Open Questions

1. Apakah suite OpenGL dan Vulkan sudah memiliki verification runner, atau
   masih sebatas probe kapabilitas?
2. Apakah encoder tekstur Courtyard dapat memakai encoder yang sama persis
   dengan kasus 2D?
3. Apakah varian flat-lit tanpa shadow perlu ditambahkan sebagai pemeriksaan
   sensitivitas terpisah?
4. Berapa limit final per mode setelah kalibrasi pada Mali blob dan PanVK?
