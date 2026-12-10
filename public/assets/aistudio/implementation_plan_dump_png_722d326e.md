# Default BC Failure PNG Dump for Verification & Suite Modes — Implementation Plan (Revised)

> Revised: 2026-12-10. Revisions from review are integrated into the
> sections below; Appendix A lists what changed vs. the original draft.

Menjadikan dump PNG untuk kegagalan kompresi/dekompresi BC aktif secara *default* pada seluruh mode verifikasi CLI (`--verify`, `--full`, `--quick`, dan `--api=all`), menambahkan dukungan eksplisit untuk menonaktifkannya (`--no-dump-png` dan `--dump-png=0`), meneruskan parameter tersebut secara tegas ke *subprocess* per API, serta menyelaraskan kotak centang dump PNG di antarmuka Launcher GUI dengan nilai opsi yang sudah ter-resolve.

---

## User Review & Critical Decisions

> [!IMPORTANT]
> Keputusan berikut telah dikonfirmasi pada tahap klarifikasi sebelumnya dan menjadi acuan utama implementasi:

- **Confirmed Decision 1 — Cakupan Default Aktif di CLI**: Dump PNG kegagalan BC aktif secara *default* pada seluruh mode verifikasi (`--verify`, `--full`, `--quick`, `--api=all`), sedangkan mode benchmark non-verifikasi tetap mengikuti konfigurasi *default* tidak aktif kecuali diminta.
- **Confirmed Decision 2 — Mekanisme Opt-Out Eksplisit**: Mendukung dua opsi CLI eksplisit untuk mematikan dump PNG: `--no-dump-png` dan `--dump-png=0` (termasuk varian `--dump-png=false`).
- **Confirmed Decision 3 — Penerusan Eksplisit ke Subprocess**: Proses induk `RunUnifiedAllApis` selalu meneruskan flag secara eksplisit ke setiap subprocess API (`--dump-png` bila aktif, atau `--no-dump-png` bila dimatikan), sehingga *subprocess* tidak salah berasumsi tentang status dump PNG.
- **Confirmed Decision 4 — Status Awal Checkbox Launcher GUI**: Kotak centang *Dump Fail PNG* (`gApp.chkDumpPng`) pada Launcher GUI diinisialisasi **dari nilai `cliOpt.dump_png` yang sudah ter-resolve parser** (tercentang bila true, tidak tercentang bila false) saat GUI dibuka — bukan selalu tercentang tanpa syarat. Dengan begitu, default verifikasi tetap tercentang, tetapi opt-out eksplisit dari CLI (`--quick --no-dump-png`) dihormati oleh jalur GUI yang membaca checkbox yang sama.

---

## 1. Overview & Core Concept

### What It Does
Saat ini, penangkapan gambar kegagalan BC (`BCnBench_Dumps/*.png`) hanya berjalan jika pengguna secara manual menambahkan argumen `--dump-png` di CLI atau mencentang kotak *Dump Fail PNG* di antarmuka lanjutan Launcher. Jika pengujian suite dijalankan di terminal atau CI dan terjadi kegagalan tekstur, bukti gambar tidak tersimpan kecuali pengguna mengulang run dengan flag tersebut.

Pembaruan ini:
1. Menjadikan dump PNG kegagalan BC selalu aktif secara otomatis ketika perintah verifikasi dijalankan (`--verify`, `--full`, `--quick`, atau `--api=all`).
2. Menyediakan opsi pembatalan eksplisit (`--no-dump-png` dan `--dump-png=0`) bagi pengguna yang ingin menghemat I/O atau ruang disk.
3. Menjamin bahwa proses induk `RunUnifiedAllApis` selalu menginstruksikan proses anak secara tegas apakah harus menghasilkan dump atau tidak.
4. Menyelaraskan Launcher GUI: checkbox *Dump Fail PNG* dimulai dari nilai opsi yang ter-resolve (default tercentang untuk mode verifikasi, mengikuti opt-out eksplisit bila diberikan dari CLI).

### Target Audience & Key Value
- **Penguji Driver & Wrapper (DXVK / VKD3D-Proton / Winlator / Termux)**: Saat menjalankan suite verifikasi atau regresi otomatis melalui CLI, gambar perbandingan tekstur yang gagal langsung tersimpan di `BCnBench_Dumps/` pada direktori kerja run dan ikut terkemas saat folder run di-zip menjadi bundel (`BCnBench_Suite_<arch>_Bundle.zip` dibuat di luar binary BCnBench — dump yang sudah ter-generate di cwd ikut terbawa apa adanya, seperti pada bundle pertama yang memuat folder dumps).
- **Pengguna GUI**: Tidak perlu membuka panel opsi lanjutan (*Advanced Options*) hanya untuk mengaktifkan dump PNG kegagalan; fitur tersebut sudah siap bekerja sejak awal pada mode verifikasi.

---

## 2. User Experience & Visual Design

### Key User Flows
1. **Eksekusi Verifikasi CLI Standar (`--verify --api=all`)**:
   - Pengguna atau skrip menjalankan: `BCnBench_x64.exe --verify --api=all`.
   - `dump_png` otomatis aktif (`dump_png=1` tercetak pada header `RESULT`).
   - Jika ada kegagalan format BC, gambar perbandingan tersimpan di `BCnBench_Dumps/` pada direktori kerja; folder itu ikut masuk bundel saat folder run di-zip (pembuatan zip berada di luar binary BCnBench, bukan bagian dari perubahan ini).
2. **Eksekusi CLI dengan Menonaktifkan Dump PNG**:
   - Pengguna menjalankan: `BCnBench_x64.exe --verify --api=all --no-dump-png` (atau `--dump-png=0`).
   - `dump_png` dinonaktifkan (`dump_png` tidak aktif di header).
   - `SpawnVerifySubprocess` meneruskan `--no-dump-png` ke setiap subprocess, sehingga tidak ada berkas PNG yang diproduksi.
3. **Membuka Launcher GUI**:
   - Pengguna menjalankan `BCnBench_x64.exe` tanpa argumen CLI.
   - Kotak centang *Dump Fail PNG* pada kartu Direct3D tercentang secara *default* (karena resolusi parser untuk mode verifikasi adalah aktif; jalur GUI kemudian membaca checkbox ini apa adanya).
   - Mengklik **Run Verification** atau **Run All (DXVK + VKD3D)** langsung menyertakan dump PNG kegagalan jika ada kasus yang tidak lolos toleransi.
4. **Membuka Launcher GUI dengan Opt-Out dari CLI**:
   - Pengguna menjalankan `BCnBench_x64.exe --quick --no-dump-png`.
   - Checkbox *Dump Fail PNG* dimulai dalam keadaan **tidak tercentang**, mengikuti nilai eksplisit CLI — opt-out tidak ditimpa oleh default GUI.

### Visual Identity & Layout
- Tidak ada penambahan tombol atau teks baru pada UI, sehingga tata letak dan lokalisasi 5 bahasa (EN, ID, RU, ZH, AR) tetap terjaga 100% konsisten.
- Status centang awal kotak centang *Dump Fail PNG* menggunakan API standar Win32 (`BST_CHECKED`/`BST_UNCHECKED` sesuai nilai ter-resolve), disetel dari `WinMain` setelah `CreateUIControls` berdasarkan `cliOpt.dump_png`.

---

## 3. Key Product Decisions & Trade-Offs

### Decision 1: Deteksi Status Eksplisit vs Default pada Parser Opsi
- **Chosen Approach**: Di dalam fungsi `ParseOptions`, parser mencatat apakah opsi dump PNG diatur secara eksplisit oleh pengguna (`dump_png_explicit = -1` belum diatur, `0` dinonaktifkan eksplisit, `1` diaktifkan eksplisit). Setelah seluruh argumen CLI diproses:
  - Jika `dump_png_explicit >= 0`: nilai yang digunakan adalah nilai eksplisit tersebut (`dump_png = (dump_png_explicit == 1)`).
  - Jika `dump_png_explicit < 0`: jika salah satu dari `opt.verify`, `opt.full`, `opt.quick`, atau `opt.api_all` aktif, maka `opt.dump_png` disetel ke `true` secara *default*; sebaliknya jika bukan mode verifikasi, disetel ke `false`.
  - Bentuk bernilai (`--dump-png=1|true|0|false`) diparse dari suffix setelah `=` dengan pencocokan case-insensitive yang sudah ada (`EqualsIgnoreCaseAscii`); `--no-dump-png` dicocokkan sebagai token utuh **sebelum** pencocokan awalan `--dump-png=` agar tidak tertukar. Nilai suffix yang tidak dikenal (mis. `--dump-png=maybe`) memperlakukan argumen itu sebagai opsi tak dikenal: `opt.error = "Unknown CLI option"` (jalur error parser yang sudah ada), bukan diam-diam menjadi true/false.
- **Why**: Menghindari konflik urutan argumen (misalnya pengguna memanggil `--verify --no-dump-png` vs `--no-dump-png --verify`) sehingga posisi argumen di baris perintah tidak mengubah hasil akhir; dan nilai yang salah ketik gagal secara eksplisit, bukan secara senyap.
- **Alternatives Considered**: Mengubah nilai *default* `dump_png` di definisi struct menjadi `true` — ditolak karena akan membuat benchmark non-verifikasi (seperti benchmark kubus biasa) selalu membuang gambar secara tidak perlu.

### Decision 2: Penerusan Dua Arah pada `SpawnVerifySubprocess`
- **Chosen Approach**: Pada pembuatan baris perintah anak di `SpawnVerifySubprocess` (`BCnBench.cpp`), jika `baseOpt.dump_png` bernilai `true`, tambahkan ` --dump-png`; jika bernilai `false`, tambahkan ` --no-dump-png`.
- **Why**: Karena proses anak dipanggil dengan argumen `--verify`, tanpa argumen eksplisit `--no-dump-png` proses anak akan mengaktifkan kembali dump PNG secara otomatis berdasarkan aturan *default* barunya. Penerusan eksplisit `--no-dump-png` memastikan instruksi induk ditaati penuh oleh proses anak.
- **Alternatives Considered**: Membiarkan proses anak menginterpretasi sendiri — ditolak karena pengguna yang menonaktifkan via CLI induk akan mendapati anak tetap melakukan dump PNG.

### Decision 3: Inisialisasi Checkbox GUI dari Nilai Ter-resolve
- **Chosen Approach**: `CreateUIControls` tidak menyentel status checkbox apa pun. Setelahnya, `WinMain` menyetel `gApp.chkDumpPng` ke `BST_CHECKED` bila `cliOpt.dump_png` true (hasil resolusi parser, termasuk default verifikasi) dan `BST_UNCHECKED` bila false (termasuk opt-out eksplisit).
- **Why**: Checkbox yang sama dibaca oleh jalur benchmark GUI (`opt.dump_png = <checkbox>` sebelum bench jalan, dan dump PNG scene di akhir bench). Default tanpa syarat akan menimpa opt-out CLI yang eksplisit bila aplikasi dibuka sebagai GUI; inisialisasi dari nilai ter-resolve membuat CLI dan GUI selalu konsisten.
- **Alternatives Considered**: Selalu `BST_CHECKED` di `CreateUIControls` — ditolak karena melanggar opt-out eksplisit dari CLI (lihat skenario Flow 4).

### Decision 4 (Trade-Off yang Diterima): Satu Checkbox untuk Dua Jenis Dump
- Checkbox *Dump Fail PNG* yang sama sebelumnya sudah menggerbang dua hal: dump PNG kegagalan pada mode verifikasi **dan** dump PNG scene t10s di akhir benchmark GUI interaktif. Dengan default kini tercentang pada mode verifikasi, bench GUI biasa pun akan selalu menulis PNG scene t10s — I/O kecil yang diterima secara sadar sebagai harga dari satu kontrol bersama; memisahkannya menjadi dua checkbox di luar cakupan perubahan ini.

---

## 4. Technical Architecture & Data Strategy

### Architecture & Component Diagram
```
┌──────────────────────────────────────────────────────────────────────────────┐
│                           CLI Invocation / Launcher                          │
│   e.g. BCnBench_x64.exe --verify --api=all [--no-dump-png | --dump-png=0]    │
└──────────────────────────────────────┬───────────────────────────────────────┘
                                       │
                                       ▼
┌──────────────────────────────────────────────────────────────────────────────┐
│                            bcn::ParseOptions                                 │
│  • Track dump_png_explicit (-1: default, 0: explicit no, 1: explicit yes)    │
│  • Flags: --dump-png, --dump-png=1/true, --no-dump-png, --dump-png=0/false   │
│    (suffix tak dikenal -> error "Unknown CLI option")                        │
│  • Post-parse resolver: if explicit < 0 && isVerifyMode -> dump_png = true   │
└──────────────────────────────────────┬───────────────────────────────────────┘
                                       │
                  ┌────────────────────┴────────────────────┐
                  ▼                                         ▼
┌──────────────────────────────────┐      ┌────────────────────────────────────┐
│      In-Process Verification     │      │        RunUnifiedAllApis           │
│   (DX9 / DX11 / DX12 direct)     │      │  Spawns subprocess per API with    │
│   Uses resolved opt.dump_png     │      │  explicit --dump-png / --no-dump   │
└──────────────────────────────────┘      └────────────────────────────────────┘
                                       │
┌──────────────────────────────────────────────────────────────────────────────┐
│  GUI: WinMain menyetel chkDumpPng dari cliOpt.dump_png setelah          │
│       CreateUIControls (BST_CHECKED bila true, BST_UNCHECKED bila false)     │
└──────────────────────────────────────────────────────────────────────────────┘
```

### Affected Files
1. `native/bcn_options.hpp`: Menambahkan *token parser* untuk `--no-dump-png`, `--dump-png=0`, `--dump-png=false`, `--dump-png=1`, `--dump-png=true` (suffix diparse case-insensitive; nilai lain -> `opt.error = "Unknown CLI option"`), pencocokan token utuh `--no-dump-png` sebelum awalan `--dump-png=`, dan resolusi *post-parse* berbasis mode verifikasi.
2. `native/BCnBench.cpp`:
   - Pada `SpawnVerifySubprocess`, menambahkan `else cmd += " --no-dump-png";` ketika `baseOpt.dump_png` bernilai `false`.
   - Di `WinMain`, setelah `CreateUIControls`, menyetel `gApp.chkDumpPng` ke `BST_CHECKED`/`BST_UNCHECKED` sesuai `cliOpt.dump_png` yang sudah ter-resolve.
3. `native/tests/bcn_options_test.cpp`: Menambahkan unit test komprehensif untuk memvalidasi:
   - *Default* tanpa argumen verifikasi (`dump_png == false`).
   - *Default* pada `--verify`, `--full`, `--quick`, dan `--api=all` (`dump_png == true`).
   - Opt-out eksplisit `--no-dump-png` dan `--dump-png=0` pada mode verifikasi (`dump_png == false`).
   - Opt-in eksplisit `--dump-png` pada mode non-verifikasi (`dump_png == true`).
   - Kekebalan urutan argumen (`--no-dump-png --verify` vs `--verify --no-dump-png`).
   - Nilai tak valid (`--dump-png=maybe`) menghasilkan `opt.error != nullptr`.
4. Tidak ada perubahan pada `bcn_bench_verify.cpp` / `bcn_dx9.cpp` / `bcn_dx12.cpp`: jalur dump kegagalan di ketiga suite sudah digate oleh `opt.dump_png` yang sama (`maybeDumpRowPng`), dan tidak ada kode pembuatan ZIP di dalam binary — folder `BCnBench_Dumps/` di direktori kerja ikut terbawa saat folder run di-zip dari luar, seperti pada bundle-bundel sebelumnya.

### Verification Strategy
- **C++ Host Tests** (gate utama untuk parser):
  - `g++ -std=c++17 -O2 -Wall -Wextra -Werror native/tests/bcn_options_test.cpp -o /tmp/t3 && /tmp/t3`
  - Seluruh 14 test suite host native (`npm run test:native`) tetap hijau.
- **CI Compile Windows** (gate utama untuk perubahan Win32):
  - Perubahan di `BCnBench.cpp` (`SpawnVerifySubprocess`, inisialisasi checkbox) hanya terkompilasi pada job Windows; host test tidak men-cover-nya. CI hijau pada run push adalah bukti kompilasi — tidak ada verifikasi host untuk bagian ini.
- Web applet (`src/`) tidak disentuh perubahan ini; build/lint web bukan gate untuk rencana ini.

---

## Appendix A — Revision Changelog (vs draft sebelumnya)

1. **Checkbox GUI dari nilai ter-resolve** (bukan selalu tercentang): inisialisasi dipindah ke `WinMain` setelah `CreateUIControls` dan mengikuti `cliOpt.dump_png`, sehingga opt-out CLI eksplisit dihormati oleh jalur GUI (Behavior Flow 4 baru; Decision 3 baru).
2. **Koreksi klaim bundle**: dump PNG tidak “otomatis masuk Bundle.zip” oleh kode BCnBench — tidak ada kode zip di repo; berkas PNG ter-generate di `BCnBench_Dumps/` pada cwd dan ikut terkemas saat folder run di-zip dari luar.
3. **Nilai suffix tak valid**: perilaku `--dump-png=<tak dikenal>` didefinisikan eksplisit sebagai error parser (`Unknown CLI option`), dengan aturan urutan pencocokan token utuh sebelum awalan.
4. **Trade-off checkbox bersama dicatat**: satu checkbox yang sama juga menggerbang dump PNG scene t10s pada bench GUI — diterima secara sadar (Decision 4 baru).
5. **Verifikasi dipangkas ke gate yang relevan**: host tests untuk parser + CI compile Windows untuk kode Win32; build/lint web dihapus dari strategi verifikasi karena tidak ada perubahan di `src/`.
