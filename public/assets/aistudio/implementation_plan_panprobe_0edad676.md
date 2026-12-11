# PanProbe Test Pattern Integration for Direct3D (DX9 / DX11 / DX12) — Implementation Plan (Revised)

> Revised: 2026-12-11 after reviewing recent upstream repository changes (progress & stall tracker, PanVK-calibrated tolerance/mipmap/odd-size/DX9-pitch fixes, and CI workflow updates).
> Review revisions 2026-12-11 folded in (against HEAD `40dbd02`): the duplicate-`else` premise downgraded to a one-time verification (not present at HEAD; Windows CI green); explicit `--sim=panprobe` alias design plus phase-token bound raises (`phase10`/`d9_6`/`d11_8`, guard `phase > 10`); DX11 strip semantics corrected (degenerate isolation — D3D11 has no primitive restart; true restart is DX12-only via `IBStripCutValue`); DX12 phase10 **executed before** the phase9 tiled-sparse block (token stays `phase10`; precedent: DX9 already runs phase5 before phase4); `border_color` and negative-base-vertex `draw_params` moved to capability-gated informational skip; estimator constants and `--quick` exclusion mechanism specified; heartbeat plumbing signatures enumerated (sim runners currently receive no tracker); timing metrics declared informational-only (never asserted); exact RESULT case naming fixed; new test assertions enumerated per file.

Mengadaptasi pola pengujian relevan dari **PanProbe** (`zenithblue-oss/panprobe`) yang belum tersedia di BCnBench ke dalam fase simulasi Direct3D 9, Direct3D 11, dan Direct3D 12, sekaligus menyelaraskan sistem pelacakan progres (*stall detector*), kebijakan toleransi/mipmap terbaru, serta alias fase terpadu `--sim=panprobe`.

---

## Upstream Pull Review Summary (Pre-Implementation Findings)

Peninjauan atas perubahan terbaru dari repositori GitHub Anda menemukan empat hal penting yang langsung memengaruhi integrasi ini:
1. **Verifikasi Cabang `else --no-dump-png` (bukan blocker):** Pada HEAD `40dbd02` hanya ada satu `else cmd += " --no-dump-png";` di `SpawnVerifySubprocess` (`BCnBench.cpp:1535`) dan CI Windows hijau, sehingga klaim duplikasi dari state lokal lain **tidak terbukti di kode yang ter-push**. Langkahnya adalah satu verifikasi sekali sebelum implementasi: bila checkout yang dipakai bersih, tidak ada perubahan; bila duplikasi ditemukan di checkout lokal, bersihkan di commit terpisah sebelum menambah kasus uji baru.
2. **Sistem Pelacakan Progres & Deteksi Stall (`VerifyProgressTracker`)**: Verifikasi CLI maupun GUI kini menggunakan estimator jumlah kasus (`EstimateVerificationTotals`), pembaruan kasus aktif (`BeginCase`), dan `Heartbeat()` untuk mendeteksi *stall* (>12 detik tanpa aktivitas). Catatan plumbing aktual: runner verifikasi DX9/DX11/DX12 sudah menerima `VerifyProgressTracker*`, tetapi file sim (`bcn_dxvk_d3d11.cpp`, `bcn_dxvk_d3d9.cpp`) saat ini **tidak mereferensikan tracker sama sekali** — jadi integrasi ini harus mengalirkan pointer tracker menembus signature sim runner hingga ke fungsi fase PanProbe (dirinci di Bagian 4). Nuance: pada jalur subprocess, loop parent sudah memanggil `Heartbeat()` selagi child berjalan, sehingga heartbeat internal terutama penting untuk run single-API/in-process; tetap ditambahkan di loop berat karena murah dan menghilangkan false-stall pada mode tersebut. Seluruh kasus PanProbe—terutama `large_draw`, `tess_perf`, dan `bc_perf`—wajib mengirimkan *heartbeat* per sub-langkah dan didaftarkan ke estimator agar progress bar maupun status `[!] STALL` tetap akurat.
3. **Kalibrasi Toleransi, Rantai Mipmap & Perbaikan DX9 PanVK**: Verifikasi BC kini memiliki `CaseThreshold(fmt, w, h, srgb)` bertingkat, `OddEdgeRingThreshold`, dan `BuildMipChainFromMip0RGBA`. Kasus `bc_perf` PanProbe akan langsung memakai utilitas rantai mipmap dan ambang toleransi terbaru tersebut agar konsisten di DX9, DX11, dan DX12. Terkait token fase: `ParseSimPhaseToken` saat ini hanya mengenal `phase0..9`, `d9_0..5`, dan `d11_0..7` (semua ter-collapse ke satu integer 0–9 tanpa konteks API), dan `SimPhaseEnabled` menolak fase >9 — batas-batas itu harus dinaikkan sebagai bagian dari integrasi (dirinci di Bagian 4).
4. **Sinkronisasi CI & Suite Uji Native**: Skrip uji host sekarang mencakup 15 biner uji dengan kompilasi ketat `-Wall -Wextra -Werror` baik secara lokal maupun di alur kerja GitHub Actions (`.github/workflows/build-native.yml` adalah tempat daftar test host tinggal). Penambahan modul atau uji unit baru akan didaftarkan di kedua tempat agar CI Windows/Linux tetap hijau.

---

## User Review & Critical Decisions

> [!IMPORTANT]
> Seluruh keputusan desain utama berikut telah dikonfirmasi pada tahap klarifikasi sebelumnya dan menjadi acuan implementasi:

- **Confirmed Decision 1 — Cakupan Non-Redundan**: Hanya mengadaptasi pola PanProbe yang **relevan ke Direct3D dan belum ada di BCnBench** (menghindari duplikasi uji dekode BC dasar, predikasi, query oklusi dasar, MSAA 4x, heap 1K/64K/1M, serta tiled/sparse yang sudah ada).
- **Confirmed Decision 2 — Cakupan Seluruh API Direct3D**: Mengimplementasikan skenario adaptasi pada **D3D11 (DXVK)**, **D3D12 (VKD3D-Proton)**, dan **D3D9 (DXVK-DX9)** untuk kasus-kasus yang secara fungsional didukung tiap API (`draw_params`, `strip_restart`/isolasi strip, `border_color`, `large_draw`, `bc_perf`, plus `gs_layers_queries` dan `tess_perf` di D3D11/DX12).
- **Confirmed Decision 3 — Terintegrasi di `--verify` Standar**: Seluruh skenario PanProbe aktif otomatis pada mode verifikasi penuh (`--verify`, `--full`, `--api=all`, serta tombol Launcher GUI), tetap dilewati pada mode `--quick` agar mode cepat tetap ringan, serta mendukung seleksi langsung lewat filter `--sim=panprobe` atau nomor fase per API.
- **Confirmed Decision 4 — Verifikasi Pixel + Timing `ms` (+ Failure PNG Dump)**: Setiap kasus memvalidasi hasil piksel *readback* terhadap nilai referensi (PASS/FAIL dengan ambang toleransi ketat), mencatat durasi eksekusi dalam `ms` (plus rincian metrik seperti `cold_ms`/`warm_ms` atau `low_ms`/`high_ms` di `note` — **informasional saja, tidak pernah dijadikan assert PASS/FAIL** agar tidak flaky antar-device), serta menyimpan pasangan PNG `_gpu.png`/`_ref.png` jika gagal saat `--dump-png` aktif.

---

## 1. Overview & Core Concept

### Gap Analysis: Apa yang Sudah Ada vs. Apa yang Diadaptasi dari PanProbe

PanProbe menguji driver Vulkan Mali (`PanVK`) secara langsung. Banyak skenario fundamental sudah dimiliki BCnBench (misalnya validasi BC1–BC7 dengan kalibrasi PanVK terbaru, predikasi, *occlusion/timestamp query*, GS point stream-out dasar, tessellation dasar, heap caps 1K–1M, dan PSO burst). Namun PanProbe memiliki pola uji spesifik yang sering membongkar bug *edge-case* pada **DXVK** dan **VKD3D-Proton** di GPU mobile/translasi:

1. **`draw_params` (Non-Zero `BaseVertex`, `StartIndex`, `StartInstance` & Negatif `BaseVertexLocation`)**:
   Menguji `VK_KHR_shader_draw_parameters` / offset indeks & instans pada keempat kuadran layar, termasuk nilai `BaseVertexLocation` negatif yang kerap bermasalah pada wrapper Vulkan. *Capability gate:* bagian negatif/`shaderDrawParameters` hanya di-assert bila fitur diekspos driver (lihat Decision 2 di Bagian 3); bila absen, sub-bagian itu informational-skip, bukan FAIL.
2. **`strip_restart` (Isolasi Strip & — khusus DX12 — Primitive Restart Sejati)**:
   D3D11 dan D3D9 **tidak memiliki primitive restart** (nilai indeks `0xFFFF`/`0xFFFFFFFF` di D3D11 adalah indeks vertex biasa), jadi untuk DX9/DX11 skenarionya adalah **isolasi strip degenerat**: dua quad valid terindeks dalam satu strip draw dengan segitiga degenerat di antaranya, memverifikasi bukan hanya quad yang tergambar, melainkan juga **area celah di tengah tetap bersih** dari *bridge triangle* liar. Restart sejati hanya diimplementasikan di **DX12** lewat PSO `IBStripCutValue` (16-bit dan 32-bit).
3. **`border_color` (`TEXTURE_ADDRESS_BORDER` Custom RGBA Non-Black/Non-White)**:
   Menguji `VK_EXT_custom_border_color` dengan warna border kustom dan alpha parsial pada sampel UV di luar `[0,1]` maupun di dalam `[0,1]`, yang sering jatuh ke hitam/putih pada driver mobile bila ekstensi tidak terpetakan tepat. *Capability gate:* query `VK_EXT_custom_border_color` lebih dulu; bila driver tidak mengeksposnya, kasus informational-skip (bukan FAIL) karena fallback clamp-to-edge adalah perilaku driver yang sah pada kapabilitas itu.
4. **`gs_layers_queries` (Layered RenderTarget `SV_RenderTargetArrayIndex` + `PIPELINE_STATISTICS` & `SO_STATISTICS`)**:
   Mengisi celah pada D11-4 & DX12: alih-alih GS tanpa rasterisasi, skenario ini merender ke **Texture2DArray 4-layer** lewat `SV_RenderTargetArrayIndex` sekaligus menjalankan query statistik primitif (`GSPrimitives` / `PSInvocations` / `NumPrimitivesWritten`), memverifikasi isi piksel tiap layer dan akurasi counter query.
5. **`large_draw` (High-Vertex 32-bit Indexed Mesh + Multi-Draw Frame Loop)**:
   Stres indeks 32-bit berjumlah besar (`>= 65.536` indeks; diperbesar saat `--heavy`) dikombinasikan dengan rangkaian multi-draw ala `workload_perf` untuk menguji kestabilan *ringbuffer*, timeout/hang, dan *timing* eksekusi dengan pelaporan *heartbeat* berkala (timing dilaporkan, tidak di-assert).
6. **`tess_perf` (Quad-Domain Fractional Tessellation Scaling Low vs. High + Timing A/B)**:
   Berbeda dari patch segitiga faktor-2 dasar pada D11-4, skenario ini menguji **domain quad dengan `fractional_even` partitioning**, membandingkan pass faktor rendah vs. faktor tinggi (mencatat `low_ms` & `high_ms` informasional), sekaligus menambahkan cakupan tessellation ke **DX12** yang sebelumnya belum ada.
7. **`bc_perf` (Cold Mipmapped BC Upload vs. Warm Sampling Burst + Pixel Check)**:
   Melengkapi tes kebenaran BCn dengan mengukur latensi unggah dingin mip-chain penuh (yang pada GPU translasi kerap memicu transcode BC→ASTC/RGBA) dibandingkan *burst* sampling hangat, memakai `BuildMipChainFromMip0RGBA` dan `CaseThreshold` terbaru untuk memeriksa piksel mip-0 dan mip akhir. `cold_ms`/`warm_ms` informasional saja; yang di-assert hanya akurasi piksel.

### Target Audience & Key Value
- **Penguji Wrapper & Driver (DXVK / VKD3D-Proton / PanVK / DXVM / Winlator)**: Mendapat deteksi otomatis untuk regresi draw-parameters, strip-restart, border-color, GS layered rendering, maupun bottleneck performa tessellation dan unggah dingin BC langsung dari satu perintah `--verify` atau `--api=all`, lengkap dengan pelacakan progres real-time bebas false-stall.

---

## 2. User Experience & Reporting Output

### Key User Flows
1. **Menjalankan Suite Standar (`BCnBench_x64.exe --verify` atau `--api=all` atau GUI *Run Verification* / *Run All*)**:
   - Progress tracker memperhitungkan jumlah kasus PanProbe sejak awal sehingga estimasi persentase (`completed/total`) akurat; tiap fase berat mengirim *heartbeat* sub-langkah agar tidak memicu peringatan `[!] STALL` palsu.
   - Setiap kasus mencetak baris `RESULT` terstruktur berisi status `ok=1/0` (atau `skipped=1` informasional bila fitur opsional seperti GS/Tess tidak didukung perangkat keras), `max_delta`, `ms=`, serta rincian timing/diagnostik pada `note=`.
   - Jika ada kasus rendering piksel yang melampaui toleransi dan `--dump-png` aktif (default pada mode verifikasi), gambar perbandingan `_gpu.png` dan `_ref.png` tersimpan di `BCnBench_Dumps/` dan ikut terkemas dalam bundel ZIP *Run All*.
2. **Menjalankan Uji Terfokus via CLI (`--verify --sim=panprobe`)**:
   - Pengguna dapat menjalankan hanya skenario PanProbe di API manapun (`--api=dx9`, `--api=dx11`, `--api=dx12`, atau `--api=all`) tanpa menunggu seluruh matriks simulasi lain. Alias `panprobe` di-resolve per-API di sisi child (fase 6 di DX9, 8 di DX11, 10 di DX12); parent meneruskan token apa adanya ke subprocess (perilaku forwarding yang sudah ada).
3. **Membaca Ringkasan Laporan Gabungan (*Unified Suite Report*)**:
   - Di bawah setiap bagian API (`[DXVK-DX9]`, `[DXVK-DX11]`, `[VKD3D-DX12]`), ditambahkan baris ringkas `PanProbe  : ...` yang menampilkan status `PASS`/`FAIL`/`SKIP` serta durasi `ms` tiap sub-uji, digerakkan oleh pencocokan prefix nama kasus (lihat skema nama di bawah).
4. **Skema Nama Kasus (kontrak untuk aggregator & digest):** `sim_d9_panprobe_<pola>` (DX9), `sim_d11_panprobe_<pola>` (DX11), `sim_phase10_panprobe_<pola>` (DX12, mengikuti konvensi nama sim DX12 yang sudah ada), dengan field `mode` konsisten dengan baris sim existing (`dxvk` untuk DX9/DX11, `vkd3d` untuk DX12).

### Matrix Cakupan Skenario per API

| Pola PanProbe | DX9 (`d9_6`) | DX11 (`d11_8`) | DX12 (`phase10`) | Validasi Utama & Metrik |
| :--- | :---: | :---: | :---: | :--- |
| **`draw_params`** | Ya (BaseVertex + StartIndex + Instancing opsional) | Ya (Positive/Negative BaseVertex + StartInstance; negatif di-gate kapabilitas `shaderDrawParameters`) | Ya (Positive/Negative BaseVertex + StartInstance; negatif di-gate kapabilitas) | Warna 4 kuadran tepat + `ms` |
| **`strip_restart`** | Ya (Isolasi Strip Degenerat terindeks) | Ya (Isolasi Strip Degenerat terindeks — D3D11 tidak punya primitive restart) | Ya (Restart sejati via PSO `IBStripCutValue` 16/32-bit) | 2 quad valid & celah tengah nol + `ms` |
| **`border_color`** | Ya (`D3DTADDRESS_BORDER` + `D3DSAMP_BORDERCOLOR`; gate kapabilitas) | Ya (`TEXTURE_ADDRESS_BORDER` RGBA kustom; gate `VK_EXT_custom_border_color`) | Ya (`BorderColor[4]` float kustom; gate kapabilitas) | Sampel dalam vs. luar `[0,1]` + `ms` |
| **`gs_layers_queries`** | Tidak berlaku di D3D9 | Ya (Tex2DArray 4-layer + `PIPELINE/SO_STATISTICS`) | Ya (Tex2DArray 4-layer + `PIPELINE_STATISTICS`) | Warna layer 0 & 3 + counter primitif + `ms` |
| **`large_draw`** | Ya (`INDEX32` / `MaxVertexIndex` + multi-draw) | Ya (`>=65K` indeks 32-bit + multi-draw loop) | Ya (`>=65K` indeks 32-bit + multi-draw loop) | Piksel akhir + `draws` + total `ms` |
| **`tess_perf`** | Tidak berlaku di D3D9 | Ya (Quad `fractional_even` faktor rendah vs. tinggi) | Ya (Quad `fractional_even` faktor rendah vs. tinggi) | Piksel ter-render + `low_ms`/`high_ms` |
| **`bc_perf`** | Ya (Mipmapped DXT1/DXT5 cold vs. warm) | Ya (Mipmapped BC1/BC3/BC7 cold vs. warm) | Ya (Mipmapped BC1/BC3/BC7 cold vs. warm) | Akurasi mip-0/mip-last + `cold_ms`/`warm_ms` |

---

## 3. Key Product Decisions & Trade-Offs

- **Decision 1 — Penomoran Fase Terpisah (`d9_6`, `d11_8`, `phase10`) + Alias `--sim=panprobe`**
  - *Chosen Approach*: Menempatkan skenario PanProbe pada fase tambahan tertinggi di masing-masing API (`d9_6` di DX9, `d11_8` di DX11, `phase10` di DX12), sambil mendukung token `--sim=panprobe` yang otomatis memetakan ke fase terkait di tiap API dan memperbarui `EstimateVerificationTotals` sesuai jumlah kasus per API. Desain token/alias eksplisit ada di Bagian 4 (token alias berkode khusus + helper sadar-API), karena signature `SimPhaseEnabled(opt, phase)` saat ini API-blind.
  - *Why*: Menjaga kompatibilitas penuh dengan seluruh filter eksisting (`--sim=d11_4`, `--sim=phase8`, dll.), menjaga `--quick` tetap ringkas, sekaligus menjamin progress bar dan estimator berjalan presisi di mode penuh maupun terfilter.
  - *Alternatives Considered*: Menyelipkan kasus ke fase-fase lama — ditolak karena mencampur hasil regresi lama dengan kasus baru serta mengacaukan filter fase individu.
  - *Execution-order note (DX12):* Token tetap `phase10`, tetapi blok eksekusi PanProbe DX12 dijadwalkan **sebelum** blok tiled-sparse fase 9. Alasan: suite DX12 saat ini mati di `sim_phase9_tiled_sparse` pada PanVK maupun DXVM (masalah driver yang sudah diketahui, bukan scope integrasi ini); menempelkan fase 10 setelah fase 9 akan membuatnya tidak terjangkau di run penuh. Preseden urutan-tidak-sesuai-nomor sudah ada di DX9 (fase 5 berjalan sebelum fase 4).
  - *Known dependency (DX9/DXVM):* Di DXVM, subprocess DX9 saat ini mati setelah `sim_d9_phase0_caps` (item terbuka lama, di luar scope). Di driver itu, kasus PanProbe DX9 pada run penuh tidak akan terjangkau sampai kematian tersebut diperbaiki; jalur terfilter `--sim=panprobe` tetap berfungsi karena fase-fase pemicu tidak dijalankan.

- **Decision 2 — Status Kegagalan vs. Capability-Gating (`requiredIfSkipped`)**
  - *Chosen Approach*: Fitur dasar yang tidak bergantung ekstensi opsional (`strip_restart`/isolasi strip, `large_draw`, `bc_perf`) dilaporkan sebagai FAIL jika piksel salah atau gagal dieksekusi pada perangkat yang tersedia. Fitur yang bergantung kapabilitas driver dilaporkan sebagai **informational skip bila kapabilitas absen, FAIL hanya bila kapabilitas ada tetapi hasil salah**: `border_color` (gate `VK_EXT_custom_border_color` / padanan API-nya), sub-bagian `draw_params` negatif (`shaderDrawParameters`), serta `gs_layers_queries` dan `tess_perf` (atau instancing hardware D3D9 lama) bila tidak didukung driver/door. Pada skema *device unavailable* offline, baris PanProbe dicetak sebagai skip informasional agar skema tetap lengkap.
  - *Why*: Mencegah GPU lama menghasilkan kegagalan semu pada fitur opsional/ekstensi yang absen, sambil tetap tegas menangkap bug rendering sejati pada driver translasi yang kapabilitasnya ada.

- **Decision 3 — Sinkronisasi GPU Terukur & Pelacakan Stall untuk `ms` + PNG Dumps**
  - *Chosen Approach*: Setiap kasus menghitung waktu eksekusi termasuk sinkronisasi GPU (*readback* akhir / fence) agar `ms`, `cold_ms`, `warm_ms`, dan `low_ms`/`high_ms` mencerminkan waktu penyelesaian GPU nyata — ketiganya **informasional, tidak pernah di-assert** (hanya piksel yang menentukan PASS/FAIL). Selama loop multi-draw, tessellation, atau upload BC pada `bc_perf`, eksekutor memanggil `Heartbeat()` pada *progress tracker* dan menghasilkan referensi RGBA untuk mendukung `--dump-png`.
  - *Why*: Driver translasi asinkron (DXVK/VKD3D) dapat menunda kompilasi/upload hingga *readback*, dan tanpa *heartbeat* internal, operasi stres GPU berat dapat disalahartikan sebagai *hang* oleh pengawas 12 detik pada run in-process/single-API (pada mode subprocess, loop parent sudah ber-heartbeat selagi child berjalan).

---

## 4. Technical Architecture & Data Strategy

### Architecture & Integration Flow

```
┌──────────────────────────────────────────────────────────────────────┐
│  CLI / GUI Options (--verify, --full, --api=all, --sim=panprobe)     │
│  ├─ Verify --no-dump-png else-branch once (expected clean at HEAD)  │
│  ├─ SimPhaseEnabled() + alias helper resolve d9_6 / d11_8 / phase10 │
│  └─ EstimateVerificationTotals() accounts for PanProbe counts        │
└───────────────┬───────────────────────────────┬──────────────────────┘
                │                               │
    ┌───────────▼───────────┐       ┌───────────▼───────────┐
    │ DX9 & DX11 Sim Suites │       │ DX12 Sim Suite        │
    │ (Phase D9-6 & D11-8)  │       │ (Phase 10, dieksekusi │
    │                       │       │  sebelum blok fase 9) │
    │ Shared Pure Patterns: │       │ Shared Pure Patterns: │
    │ • Quadrant Expected   │◄─────►│ • Quadrant Expected   │
    │ • Border / Strip Ref  │       │ • Border / Strip Ref  │
    │ • BuildMipChain +     │       │ • BuildMipChain +     │
    │   CaseThreshold       │       │ • BuildMipChain +     │
    └───────────┬───────────┘       └───────────┬───────────┘
                │                               │
                ▼                               ▼
┌──────────────────────────────────────────────────────────────────────┐
│  Per-Case Evaluator & Progress Heartbeat                             │
│  1. Capability & Resource Check (Info skip if unsupported)           │
│  2. Synced GPU Execution + Timing (ms, cold_ms/warm_ms, low/high_ms) │
│  3. Progress BeginCase() / Heartbeat() prevents false stall alerts   │
│  4. Readback Pixel Delta Check vs. Expected Reference                │
│  5. On Failure + dump_png: Write _gpu.png / _ref.png to Dumps Dir    │
└───────────────┬──────────────────────────────────────────────────────┘
                │                               │
                ▼                               ▼
┌──────────────────────────────────────────────────────────────────────┐
│  RESULT Stream, Progress Tracker & Unified Cross-API Aggregator      │
│  • Streams RESULT case=sim_*_panprobe_* ok=... ms=... note=...       │
│  • Appends PanProbe Digest Line into Unified Suite Report & Bundle   │
└──────────────────────────────────────────────────────────────────────┘
```

### Data & Component Design
1. **Modul Referensi & Helper Bersama (Linux Host-Testable)**:
   - Menyediakan konstanta parameter PanProbe yang konsisten di ketiga API (warna kuadran `draw_params`, warna border RGBA kustom, pola piksel celah/quad `strip_restart`, warna target per layer `SV_RenderTargetArrayIndex`, generator referensi RGBA untuk PNG dump, serta pemanfaatan ulang `BuildMipChainFromMip0RGBA` dan `CaseThreshold` dari inti verifikasi untuk `bc_perf`).
2. **Parser Opsi Simulasi, Estimator, Alias & Subprocess**:
   - Verifikasi sekali cabang `else` `--no-dump-png` pada pembangunan argumen *subprocess* (diharapkan bersih di HEAD; hanya dibersihkan bila duplikasi benar-benar ditemukan di checkout target).
   - **Batas token fase:** perluas `ParseSimPhaseToken` (`phase0..10`, `d9_0..6`, `d11_0..8`) dan naikkan guard `SimPhaseEnabled` dari `phase > 9` menjadi `phase > 10`.
   - **Desain alias `panprobe`:** token `panprobe` mengembalikan kode khusus dari `ParseSimPhaseToken` (mis. 100, di luar rentang fase), dan resolusi per-API dilakukan helper sadar-API baru (mis. `PanProbePhaseForApi(api)` → 6/8/10, dikombinasikan dengan `SimPhaseEnabled` di titik fase PanProbe saja agar signature lama tidak berubah di semua pemanggil). Titik integrasi alias yang wajib disentuh: validasi token parser, ketiga sim runner, cabang terfilter `EstimateVerificationTotals`, ketiga emitter device-unavailable, dan test terkait. Token tak dikenal selain itu tetap error seperti sekarang.
   - **Pengecualian `--quick`:** `SimPhaseEnabled` saat ini tidak sadar `quick` (mode quick tetap menjalankan sebagian baris sim), jadi titik fase PanProbe wajib menambahkan guard `!opt.quick` secara eksplisit di helper/titik fase.
   - **Konstanta estimator:** total sim mode penuh naik dari DX9 12→**17** (+5 pola), DX11 15→**22** (+7 pola), DX12 18→**25** (+7 pola); cabang terfilter memakai konstanta yang sama; hitungan quick tidak berubah (1/1/2). Memperbarui `EstimateVerificationTotals` (untuk mode penuh maupun filter `--sim=panprobe`) dan mengalirkan `VerifyProgressTracker*` ke fase simulasi agar tiap sub-tes PanProbe melaporkan status aktif serta *heartbeat*.
   - **Plumbing heartbeat:** sim runner DX9/DX11 saat ini tidak menerima tracker sama sekali — tambahkan parameter `VerifyProgressTracker*` pada signature entry sim runner (dipanggil dari verify runner yang sudah memilikinya) dan turunkan ke fungsi fase PanProbe; panggil `Heartbeat()` per sub-langkah di loop `large_draw`, upload `bc_perf`, dan A/B `tess_perf`. Jalur GUI memakai estimator yang sama sehingga tidak perlu plumbing terpisah.
3. **Pelaporan Terpadu, Skema *Device Unavailable* & Verifikasi CI**:
   - Menyeragamkan baris `RESULT` PanProbe (`case=sim_d9_panprobe_*` / `sim_d11_panprobe_*` / `sim_phase10_panprobe_*`, `max_delta=`, `limit=`, `ms=`, `note=`, `mode` konsisten dengan baris sim existing) dan menambahkan baris ringkas `PanProbe` (digest via pencocokan prefix nama kasus) pada laporan gabungan DXVK + VKD3D.
   - Memperbarui emitter *device unavailable* DX9/DX11/DX12 (termasuk resolusi alias di ketiganya dan flag `required` per baris sesuai Decision 2), unit test host, serta memastikan seluruh konfigurasi uji host lokal dan GitHub Actions CI tetap kompilasi bersih tanpa peringatan. Assertions test baru yang wajib ditambahkan:
     - `bcn_options_test`: token `phase10`/`d9_6`/`d11_8` ter-parse; alias `panprobe` resolve ke 6/8/10 sesuai API dan tidak mengaktifkan fase lain; token asing tetap error; alias/fase PanProbe tidak aktif pada `--quick`.
     - `bcn_verify_progress_test`: total estimator per API pada mode penuh (sim 17/22/25) dan mode terfilter `panprobe`.
     - `bcn_unified_report_test`: baris device-unavailable PanProbe per API dan generasi baris digest `PanProbe:`.
     - `bcn_dx12_sim_test`: bentuk/nama baris fase 10.
   - Setiap biner test baru didaftarkan di `.github/workflows/build-native.yml` (tempat daftar test host saat ini tinggal) **dan** di daftar smoke test lokal, mengikuti pola 15 test yang sudah ada.
