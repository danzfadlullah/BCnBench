# Perbaikan Toleransi, Reference Mipmap, Partial-Block, dan Swizzle Kanal DX9 pada Verifikasi BCnBench — Implementation Plan (Revised)

> Revised: 2026-12-10. Revisions from review are integrated into the
> sections below; Appendix A lists what changed vs. the original draft.

Memperbaiki kegagalan palsu dan ketidakcocokan referensi pada suite verifikasi tekstur terkompresi native di Direct3D 9, Direct3D 11, dan Direct3D 12 agar hasil verifikasi GPU selaras dengan semantik format dan presisi transcode perangkat target.

Sumber bukti utama: run baseline PanVK (`--api=all`, wrapper original + PanVK, tanpa DXVM, 2026-12-11) — BC UNORM utama dan BC7 PASS di sana, sehingga kegagalan tersisa di PanVK adalah bug/limitasi BCnBench (atau, untuk kasus yang ditandai eksplisit di bawah, limitasi driver). Angka delta/limit per kasus dikutip dari `RESULT` run tersebut.

---

## User Review & Critical Decisions

> [!IMPORTANT]
> Keputusan berikut telah dikonfirmasi melalui tanya jawab klarifikasi dan menjadi acuan implementasi:

- **Confirmed Decision 1 — Kebijakan Toleransi Bertingkat**: Batas toleransi memakai aturan bertingkat berbasis maksimum dari aturan yang berlaku: format `UNORM` standar (`256x256`+) tetap `6/255` (`~0.0235`), jalur `sRGB` dinaikkan ke `12/255` (`~0.0471`), tekstur berukuran kecil (`<=64x64`) dinaikkan ke `10/255` (`~0.0392`), kombinasi keduanya (`<=64x64` + `sRGB` pada `srgb_vs_unorm`) menggunakan `16/255` (`~0.0627`). Ukuran ganjil tetap minimal `0.03`. Cabang SNORM yang sudah ada (`BC4S/BC5S -> 0.04`) dipertahankan dan tidak tertimpa aturan baru (ambil maksimum).
- **Confirmed Decision 2 — Rantai Mipmap Berbasis Mip 0**: Kasus `BC1_mips9` menurunkan seluruh level mip (`mip > 0`) dengan *box downsample* `2x2` langsung dari data RGBA `mip0`, bukan membangkitkan gambar uji baru yang tidak berkorelasi pada setiap level mip.
- **Confirmed Decision 3 — Ukuran Ganjil & Kanal DX9 Berbasis Bukti PNG**: Encoder BCnBench ternyata **sudah** melakukan *edge replication* saat mengisi padding partial-block (`bcn_core.hpp:357-360`, koordinat di-clamp ke `w-1`/`h-1`), sehingga mengubah perhitungan min/maks endpoint menjadi texel-valid-only adalah **no-op** (set warna yang sama) dan tidak dikerjakan. Sebagai gantinya: (a) selisih ukuran ganjil dibuktikan lokasinya dari dump PNG yang sudah ada (texel tepi), lalu diperbaiki di sisi *perbandingan* (toleransi khusus ring tepi untuk ukuran ganjil); (b) kegagalan DX9 BC4/BC5 didiagnosis lebih dulu sebagai masalah data baris hilang pada upload/decode ATI1/ATI2 (bukti PNG di bawah), dan proyeksi kanal di pixel shader hanya dilakukan setelah data kanalnya benar, sebagai penyelarasan PNG/checksum semata.

> [!IMPORTANT]
> Dua kasus di luar cakupan perbaikan ini (jangan ikut dikejar lewat toleransi):
> - `viewformat_dual` gagal karena **pembuatan SRV UNORM dari tekstur BC1_TYPELESS error** (`srv_unorm=err`, delta 1.0), bukan karena delta. Ini limitasi DXVK+PanVK terhadap mutable-format view (di DXVM kasus ini lolos karena wrapper me-remap format view). Keputusan eksplisit: biarkan FAIL sebagai sinyal perbedaan driver, atau ubah kegagalan create menjadi skip informasional ber-reason khusus — pilih salah satu secara tertulis, jangan dicampur ke daftar perbaikan toleransi.
> - `sim_d11_phase3_predication`, `sim_d11_phase5_blend_depth_msaa` PASS di DXVM tetapi FAIL di PanVK; `sim_phase4_indirect_multidraw` FAIL di keduanya; kematian subprocess DX12 setelah `sim_phase9_tiled_sparse` repro di PanVK juga. Keempatnya bukan bug BCnBench pada batch ini.

---

## 1. Overview & Core Concept

### What It Does
Perubahan ini menuntaskan tiga kelompok bug yang menyebabkan kasus uji yang sebenarnya valid secara visual dan fungsional dilaporkan gagal (`FAIL`) di jalur verifikasi Direct3D 9, Direct3D 11, dan Direct3D 12:
1. **Penyelarasan Batas Error Perceptual & Kuantisasi (Grup A)**: Membedakan toleransi antara tekstur besar `UNORM`, jalur `sRGB` (delta terukur PanVK untuk BC1/2/3_SRGB = 0.0236, hanya 0.0001 di atas limit lama 6/255), tekstur kecil `<=64x64` (delta terukur 0.0275 pada `BC3_array2`/`BC3_padded_pitch`/`image_to_image`/DX9 `lifecycle`/DX12 `sim_phase7_BC1/2/3`), serta kombinasi `srgb_vs_unorm` (delta 0.0433).
2. **Konsistensi Rantai Mipmap & Partial-Block (Grup B)**: Menjadikan piramida mipmap `BC1_mips9` benar-benar turunan dari `mip0` di seluruh API (loop saat ini me-render tiap mip dengan SRV `MostDetailedMip=m` — DX11 `bcn_bench_verify.cpp:776`, padanannya di `bcn_dx9.cpp` — tetapi meng-upload gambar uji segar per level mip, sehingga mip kecil tidak berkorelasi dengan mip0), sekaligus menangani selisih texel tepi pada dimensi non-kelipatan 4 di sisi perbandingan.
3. **Data Kanal DX9 yang Hilang + Normalisasi Tampilan (Grup C)**: Dump PNG PanVK memperlihatkan masalah DX9 BC4/BC5 **bukan** sekadar swizzle: GPU BC4 benar di bagian atas lalu hitam di ~45% bawah; GPU BC5 benar hanya di strip atas lalu biru polos (B=1) di sisa gambar. Pola "baris bawah hilang" menunjuk ke pitch/data upload ATI1/ATI2 (`UploadDx9Tex2DMip`, `bcn_dx9.cpp:680-685`, memakai `lr.Pitch` dari LockRect) atau decode DXVK D3D9 — harus dibuktikan dulu sebelum menyentuh shader. Proyeksi kanal di pixel shader (`ATI1 -> (r,r,r,1)`, `ATI2 -> (r,g,0,1)`) hanya menyelaraskan PNG/checksum terhadap reference grayscale/RG setelah datanya benar.

### Target Audience & Key Value
- **Penguji Driver & GPU Mobile / Container (Winlator, Mali, Adreno, Turnip, DXVK, vkd3d-proton)**: Mendapatkan sinyal `PASS` / `FAIL` yang akurat tanpa *false positive* akibat toleransi yang terlalu sempit, perbedaan mip sintetis, tepi partial-block, atau data kanal ATI yang hilang.
- **Pengembang Pipeline Verifikasi**: Memperoleh keserasian perilaku antara CPU *reference decoder*, GPU *readback*, dan *PNG failure dumps* di ketiga backend Direct3D.

---

## 2. User Experience & Visual Design

### Key User Flows
1. **Menjalankan Verifikasi Penuh (`--verify --api=all`) atau Per-Tab Launcher**:
   - Berkas laporan hasil (`RESULT`) mencatat limit aktual per kasus (misalnya `0.0471` untuk `sRGB`, `0.0392` untuk `<=64x64`, `0.0627` untuk `srgb_vs_unorm`), sehingga `BC1/2/3_SRGB`, `BC3_array2`, `BC3_padded_pitch`, `image_to_image`, `sim_phase7`, dan `srgb_vs_unorm` lulus dalam batas kuantisasi wajar pada PanVK. Catatan margin: delta kecil terukur 0.0275 (`7/255`) berada ~0.012 di bawah limit baru `10/255` — cukup untuk PanVK, tetapi verifikasi device-pass adalah gate-nya (lihat §4), bukan angka host.
2. **Inspeksi Kasus Mipmap & Ukuran Ganjil (`BC1_mips9`, `7x3`, `130x66`, `15x17`)**:
   - Pada `BC1_mips9`, level mip `0` sampai `8` adalah versi ter-downsample dari gambar yang sama; kegagalan hanya terpicu bila GPU benar-benar gagal mengambil level mip yang diminta (loop sudah meng-render per mip dengan `MostDetailedMip=m`).
   - Pada ukuran ganjil, texel tepi dalam batas objek `[0..w) × [0..h)` dibandingkan dengan toleransi ring tepi khusus, karena transcode driver (PanVK maupun DXVM) dapat men-distorsi blok parsial yang sisi padding-nya tidak terdefinisi.
3. **Audit Hasil & PNG Dump DX9 `BC4_UNORM` / `BC5_UNORM`**:
   - Setelah perbaikan pitch/data upload dibuktikan, baik laporan `RESULT` maupun PNG menampilkan kanal yang selaras: grayscale `(R, R, R, 1)` untuk `BC4_UNORM` dan RG-only `(R, G, 0, 1)` untuk `BC5_UNORM`. Sebelum perbaikan data, proyeksi shader **tidak** mengubah delta (masker yang dibandingkan adalah `ChannelsR()`/`ChannelsRG()`), jadi urutannya wajib: buktikan pitch → perbaiki data → baru proyeksi tampilan.

### Visual Identity & Layout
- Tidak ada perubahan pada tata letak, teks UI, atau lokalisasi 5 bahasa pada antarmuka Launcher; seluruh pembaruan terjadi di lapisan verifikasi native, encoder/reference CPU, dan (setelah bukti pitch) pixel shader DX9.
- Format laporan ASCII 7-bit dan skema baris `RESULT` tetap kompatibel penuh dengan alat parsing yang sudah ada.

---

## 3. Key Product Decisions & Trade-Offs

### Decision 1: Fungsi Toleransi Terpusat Berbasis `(Format, Dimensi, sRGB)` Berbasis Maksimum
- **Chosen Approach**: Memperluas `CaseThreshold(Fmt fmt, int w = 256, int h = 256, bool srgb = false)` (`bcn_bench_verify.hpp:104`) dengan komposisi **maksimum** dari aturan yang berlaku:
  - SNORM yang sudah ada (`BC4S/BC5S -> 0.04`) tetap dan ikut dalam maksimum;
  - `srgb -> max(limit, 12/255)`; `<=64x64` (kedua dimensi) `-> max(limit, 10/255)`; kombinasi kecil+sRGB dinyatakan eksplisit: `<=64 && srgb -> max(limit, 16/255)` (delta terukur `srgb_vs_unorm` 0.0433 ≈ 11/255);
  - ukuran ganjil (`w%4 || h%4`) tetap minimal `0.03` (cabang BC1 yang sudah ada digeneralisasi dalam maksimum yang sama);
  - basis `6/255`.
  Rationale angka: setiap limit baru ≈ 1.7–2× delta terukur di PanVK (sRGB 6/255 → 12/255; kecil 7/255 → 10/255; kecil+sRGB 11/255 → 16/255) untuk menyerap varians transcode ganda DXVM (BC→ASTC→decode Mali) — tetapi tetap jauh di bawah delta kegagalan decode nyata (≥0.09), sehingga regresi seperti bug storage-image (delta 1.0 / flat) tetap tertangkap.
  Seluruh pemanggil wajib meneruskan dimensi dan status `srgb` sebenarnya, termasuk situs-situs yang saat ini memakai argumen default `256x256`: `bcn_bench_verify.cpp:973,1051,1121,1199`, `bcn_dx12.cpp:1431,1500,1569,1648`, `bcn_dx9.cpp:1135,1192,1251`. Situs yang sudah benar tidak perlu diubah: loop utama ketiga API meneruskan `vc.w/vc.h` (dan `vc.srgb` tersedia di `VerifyCase`, `bcn_bench_verify.hpp:159`), dan `bcn_dx12_sim.cpp:3155` sudah meneruskan `64,64` sehingga aturan ukuran kecil otomatis berlaku di `sim_phase7`.
- **DX9 `lifecycle` secara eksplisit**: kasus ini berukuran `1024x1024` BC3 (loop alokasi `16x16` di dalamnya tidak relevan dengan delta sampling) dengan delta terukur 0.0275 — aturan `<=64` **tidak** menjangkaunya. Beri jalur eksplisit: limit kasus `lifecycle` DX9 = `10/255` di runner-nya (`bcn_dx9.cpp:1192`, meneruskan dimensi asli `1024x1024` saja tidak cukup), dengan justifikasi tertulis bahwa pola BC3 di jalur DX9 memiliki delta intrinsik kelas yang sama dengan kasus 64×64. Jangan dibiarkan sebagai "diaudit" tanpa aturan.
- **Why**: Satu sumber kebenaran memastikan DX9, DX11, dan DX12 selalu memakai ambang kelulusan yang identik dan mudah diuji langsung di host C++.
- **Alternatives Considered**: Menaikkan limit global semua format ke `9/255` — ditolak karena dapat menyamarkan regresi kualitas nyata pada tekstur `256x256` `UNORM`.

### Decision 2: Piramida Mipmap RGBA Deterministik dari Mip 0
- **Chosen Approach**: Helper murni `BuildMipChainFromMip0RGBA(w, h, mips)` menghasilkan buffer RGBA per level via *box filter* 2×2 berantai dari mip0 (menangani tepi ganjil dan level `1x1`/`2x2` dengan clamp), lalu tiap level di-encode dari buffer turunannya dan didekode sebagai referensi. Loop per-mip yang sudah ada (upload + SRV `MostDetailedMip=m` + render per level di DX11/DX9/DX12) tidak berubah bentuknya; hanya sumber datanya yang diganti dari `MakeTestImageRGBA(mw, mh)` segar menjadi rantai mip0.
- **Sub-item eksplisit DX9**: cabangkan perlakuan sRGB disamakan di semua level — periksa cabang `mips > 1` di `bcn_dx9.cpp` (setelah `:1075`): cabang `mips == 1` menerapkan `LinearizeSrgb(&ref)` (`:1065`), cabang mip>1 harus menerapkan hal yang sama untuk `vc.srgb` agar tidak ada level yang dibandingkan terhadap reference yang salah ruang warna.
- **Why**: Menjamin data yang di-upload ke tiap mip adalah satu tekstur yang sama seperti pada aplikasi nyata; delta besar saat ini (0.1647) terutama berasal dari mip kecil tempat pola uji per-level sudah tidak berkorelasi dengan mip0.
- **Alternatives Considered**: Tetap membuat gambar uji terpisah di setiap mip — ditolak; pola `MakeTestImageRGBA` berubah drastis saat ukuran mengecil (hilangnya blok pola kanan atas di `w < 8`).

### Decision 3: Partial-Block di Sisi Perbandingan; DX9 Diurutkan Pitch → Data → Proyeksi
- **Partial-block (ukuran ganjil)**: Encoder tidak diubah — `EncodeImageBCn` sudah melakukan edge-replication (`bcn_core.hpp:357-360`), jadi endpoint yang sama dihasilkan baik dari 16 texel hasil padding maupun texel valid saja. Langkah kerja yang benar:
  1. Bukti dulu dari dump yang sudah ada di zip PanVK (`DX11_x64_BC1_7x3_gpu/ref.png`, dst.): pastikan selisih berada di texel tepi (ring terluar) dan bukan di interior. Bila interior ikut salah, masalahnya bukan partial-block dan diagnosis kembali dibuka.
  2. Bila terbukti ring tepi: terapkan toleransi khusus ring tepi di perbandingan loop verifikasi untuk kasus ukuran ganjil (mis. delta maksimum dihitung dari texel interior untuk pass/fail, dengan ring tepi dicatat sebagai catatan/count terpisah), **atau** naikkan limit odd-size secara terukur setelah membaca distribusi delta ring vs interior dari dump. Pilih berdasarkan data dump, bukan tebakan.
  3. Pemeriksaan koordinat sampling CLAMP pada viewport ganjil hanya sebagai pemeriksaan sekunder bila bukti dump menunjukkan geseran 1 texel, bukan bagian utama fix.
- **DX9 BC4/BC5**: urutan kerja wajib:
  1. Log `lr.Pitch` hasil LockRect vs `tightPitch` pada `UploadDx9Tex2DMip` (`bcn_dx9.cpp:680-685`) untuk BC4/BC5 256×256 dan bandingkan dengan PNG (baris hilang mulai ~55% tinggi pada BC4, ~85% pada BC5). Bila pitch ≠ tightPitch atau memcpy menabrak baris berikutnya, perbaiki pitch upload — ini kandidat akar masalah utama.
  2. Bila pitch terbukti benar, masalah ada di decode DXVK D3D9 ATI1/ATI2 → kasus ini diperlakukan sebagai limitasi driver (FAIL informasional ber-reason), bukan dipaksa lulus lewat shader.
  3. Hanya setelah data kanal benar: proyeksi pixel shader DX9 via konstanta mode kanal (`1 = BC4 -> (r,r,r,1)`, `2 = BC5 -> (r,g,0,1)`, default `0 = passthrough` agar pemanggil shader DX9 lain tidak berubah) untuk menyelaraskan PNG/checksum dengan reference (grayscale/RG), dengan masker delta `ChannelsR()`/`ChannelsRG()` yang tidak berubah seperti semula.
- **Why**: Memperbaiki encoder yang sudah benar atau memproyeksikan shader di atas data yang hilang hanya akan menyembunyikan bug upload dan menghasilkan PASS palsu.
- **Alternatives Considered**: Mengubah `DecodeReference` khusus DX9 agar mengikuti data GPU apa adanya — ditolak karena akan mengunci reference ke artefak upload yang salah.

---

## 4. Technical Architecture & Data Strategy *(Technical Reference)*

### Architecture & Component Diagram
```
┌──────────────────────────────────────────────────────────────────────────────┐
│                 Pure C++ Verification Core & Policy Layer                    │
│  • CaseThreshold(fmt, w, h, srgb): komposisi maksimum                        │
│    SNORM 0.04 | kecil+sRGB 16/255 | sRGB 12/255 | kecil 10/255 | odd >= 0.03   │
│    | basis 6/255 ; DX9 lifecycle: limit kasus eksplisit 10/255                │
│  • BuildMipChainFromMip0RGBA(w, h, mips): 2x2 box filter berantai dari mip0  │
│  • Edge-ring tolerance untuk ukuran ganjil (berdasarkan bukti dump)          │
└───────────────┬───────────────────────────────┬──────────────────────────────┘
                │                               │
                ▼                               ▼
┌─────────────────────────────────────────────┐  ┌──────────────────────────────┐
│     DX11 & DX12 Harnesses (Main + Sim P7)   │  │      DX9 / DXVK Harness      │
│ • Upload mip0..N dari BuildMipChain         │  │ • Pitch LockRect dibuktikan  │
│ • (w, h, srgb) diteruskan ke semua situs    │  │   lalu upload diperbaiki     │
│   CaseThreshold default-arg                 │  │ • LinearizeSrgb di semua mip │
│ • Bandingkan interior; ring tepi dicatat    │  │ • Proyeksi kanal PS hanya    │
│   terpisah untuk ukuran ganjil              │  │   sesudah data kanal benar   │
└───────────────┬─────────────────────────────┘  └──────────────┬───────────────┘
                └────────────────────┬──────────────────────────┘
                                     ▼
┌──────────────────────────────────────────────────────────────────────────────┐
│           Reference Decoder, Delta Check, Checksum & PNG Dumps               │
│  • DecodeReference dari blok mip/ukuran yang sama persis dengan upload GPU   │
│  • viewformat_dual: di luar cakupan toleransi (err create SRV)               │
└──────────────────────────────────────────────────────────────────────────────┘
```

### Affected Files
1. `native/bcn_bench_verify.hpp`: `CaseThreshold` memperoleh parameter `srgb` dan komposisi maksimum (termasuk SNORM `0.04` yang dipertahankan); helper `BuildMipChainFromMip0RGBA`.
2. `native/bcn_bench_verify.cpp` (DX11), `native/bcn_dx12.cpp`, `native/bcn_dx12_sim.cpp` (DX12), `native/bcn_dx9.cpp` (DX9): teruskan `(w, h, srgb)` asli ke semua situs `CaseThreshold` termasuk yang berargumen default; ganti sumber data per-mip menjadi rantai mip0; terapkan toleransi ring tepi untuk kasus ganjil; DX9: buktikan/perbaiki pitch ATI1/ATI2, samakan `LinearizeSrgb` di semua mip, limit eksplisit `lifecycle`, proyeksi kanal PS sebagai langkah terakhir.
3. `native/bcn_core.hpp`: **tidak ada perubahan encoder** untuk partial-block (edge replication sudah benar); perubahan hanya bila bukti pitch/DX9 menuntutnya di sisi pemanggil, bukan di `EncodeImageBCn`.
4. `native/tests/`: unit test host untuk seluruh cabang `CaseThreshold` (termasuk SNORM dan presedensi odd+small), konsistensi `BuildMipChainFromMip0RGBA` (termasuk level `1x1`/`2x2` dan dimensi ganjil), dan perhitungan toleransi ring tepi.

### Verification Strategy
- **C++ Host Tests** (gate untuk logika murni: threshold, mipchain, edge-tolerance):
  - `g++ -std=c++17 -O2 -Wall -Wextra -Werror native/tests/*.cpp ...` sesuai pola repo; seluruh host test suite tetap hijau.
- **CI Compile Windows** (gate untuk kode Win32/HLSL DX9): perubahan `bcn_dx9.cpp` hanya terkompilasi di job Windows.
- **Device re-run PanVK `--api=all` adalah acceptance gate utama** — satu-satunya bukti untuk: (a) delta nyata pasca-fix encoder/reference, (b) pitch upload DX9, (c) shader HLSL DX9 yang di-compile runtime oleh d3dcompiler di Wine (tidak ter-cover host test). Ekspektasi eksplisit: semua kasus Grup A/B/C di atas PASS (kecuali bila bukti pitch menunjukkan limitasi decode DXVK D3D9 — maka kasus tersebut FAIL ber-reason terdokumentasi, bukan diam-diam diloloskan). Kegagalan tersisa yang diizinkan pada run ini hanya *out-of-scope set*: `viewformat_dual`, `sim_d11_phase3_predication`, `sim_d11_phase5_blend_depth_msaa`, `sim_phase4_indirect_multidraw`, dan kematian subprocess DX12 setelah `sim_phase9_tiled_sparse`.

---

## Appendix A — Revision Changelog (vs draft sebelumnya)

1. **Partial-block digeser dari encoder ke perbandingan**: encoder terbukti sudah edge-replicate (`bcn_core.hpp:357-360`) sehingga fix endpoint min/max versi draft adalah no-op. Diganti urutan bukti-first (dump PNG → lokasi selisih) lalu toleransi ring tepi di loop perbandingan.
2. **DX9 BC4/BC5 diurutkan pitch → data → proyeksi**: bukti PNG menunjukkan baris bawah hilang (bukan sekadar swizzle `(R,0,0,1)`/`(R,G,1,1)`), sehingga proyeksi pixel shader versi draft dipindah menjadi langkah kosmetik terakhir setelah pitch/data terbukti benar; ditambahkan langkah log `lr.Pitch` vs `tightPitch` pada `UploadDx9Tex2DMip`.
3. **DX9 `lifecycle` diberi aturan eksplisit**: kasus ini 1024×1024 dengan delta 0.0275 sehingga aturan `<=64` versi draft tidak menjangkaunya sama sekali; kini limit kasus `8/255` dinyatakan eksplisit di runner DX9 (`bcn_dx9.cpp:1192`), menggantikan catatan "diaudit" yang samar.
4. **`viewformat_dual` dikeluarkan dari cakupan toleransi**: kegagalannya adalah error pembuatan SRV (`srv_unorm=err`), bukan delta; draft sebelumnya mencampurnya ke daftar kasus yang diteruskan ke `CaseThreshold`. Kini dinyatakan out-of-scope dengan keputusan eksplisit (FAIL sinyal driver vs skip ber-reason).
5. **Komposisi toleransi dinyatakan sebagai maksimum + presedensi SNORM**: cabang SNORM `0.04` yang sudah ada dipertahankan secara eksplisit dan aturan odd-size dipertahankan sebagai minimum, agar cabang baru tidak menurunkan limit yang sudah ada secara tak sengaja; ditambahkan daftar situs pemanggil berargumen default yang wajib diteruskan `(w, h, srgb)`.
6. **Mipmap diperjelas mekanismenya**: loop yang ada sudah me-render per mip via `MostDetailedMip=m`, sehingga fix cukup mengganti sumber data menjadi rantai mip0; sub-item `LinearizeSrgb` untuk cabang mip>1 DX9 dinyatakan sebagai pekerjaan eksplisit tersendiri, termasuk penanganan level `1x1`/`2x2` pada box filter.
7. **Strategi verifikasi ditambahkan acceptance gate device**: rerun PanVK `--api=all` dengan *out-of-scope set* eksplisit sebagai satu-satunya bukti untuk delta pasca-fix, pitch DX9, dan HLSL runtime; host test + CI Windows hanya gate logika murni dan kompilasi.

8. **Angka toleransi dilonggarkan atas undangan pemilik suite**: sRGB `9/255 → 12/255`, kecil `8/255 → 10/255`, kecil+sRGB `12/255 → 16/255`, DX9 `lifecycle` `8/255 → 10/255`, dengan rationale ±2× delta terukur PanVK (lihat Decision 1). Limit UNORM besar `6/255` dan SNORM `0.04` tidak diubah.
