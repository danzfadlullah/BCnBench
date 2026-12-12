<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-light.svg?v=2">
    <img src="assets/logo.svg?v=2" width="120" height="120" alt="Logo BCnBench">
  </picture>
</p>

# BCnBench

[![Build](https://github.com/danzfadlullah/BCnBench/actions/workflows/build-native.yml/badge.svg)](https://github.com/danzfadlullah/BCnBench/actions/workflows/build-native.yml)

[English](README.md) · **Bahasa Indonesia** · [中文](README.zh.md) · [العربية](README.ar.md) · [Русский](README.ru.md)

Suite benchmark dan verifikasi native untuk kompresi tekstur BCn (BC1, BC2, BC3, BC4, BC5, BC6H, BC7) di Windows (Direct3D 9, 11 dan 12, x64 dan x32) serta Linux (OpenGL/GLX, x64).

Kedua build desktop terbuka di konsol launcher yang diam pada beban 3D 0%. Launcher Windows memakai kontrol Win32 terang klasik dan viewport 3D anak yang ditunda, sehingga berjalan bersih di versi Windows lama dan di bawah Wine, termasuk kontainer Winlator dan DXVK, tanpa konflik swapchain saat startup.

## Tangkapan layar

| Launcher | Classic Cube |
|---|---|
| ![Launcher BCnBench, tab Direct3D 11](assets/screenshots/launcher-dx11.jpg) | ![Benchmark Classic Cube berjalan dengan tekstur BC1](assets/screenshots/benchmark-classic-cube.jpg) |

![Benchmark Temple Courtyard berjalan dengan tekstur BC1](assets/screenshots/benchmark-temple-courtyard.jpg)

Scene Temple Courtyard (Direct3D 11, tekstur BC1).

## Fungsinya

- **Verifikasi:** mengunggah tekstur BCn, membacanya kembali dari GPU, dan membandingkannya dengan referensi CPU memakai threshold error per format.
- **Diagnostik:** melaporkan bitmask kapabilitas per format untuk DX9, DX11 dan DX12, dengan tombol Copy Caps yang menyalinnya ke clipboard.
- **Benchmark:** viewport stres 3D interaktif dengan sapuan format otomatis dan pelaporan FPS.

## Fitur

- Satu executable Windows per arsitektur (`BCnBench_x64.exe`, `BCnBench_x32.exe`) mencakup DX9, DX11 dan DX12. Ganti langsung di dropdown launcher atau dengan `--api=dx9|dx11|dx12` di baris perintah. `d3d9.dll` dan `d3d12.dll` dimuat saat runtime, sehingga binary tetap bisa berjalan di sistem tanpa DX12.
- Swapchain ditunda sampai kamu mengklik Run 3D Benchmark, dan dibongkar sepenuhnya saat kamu kembali ke konsol.
- Pemeriksaan readback kuantitatif di DX9, DX11 dan DX12. Baris DIAG masuk ke file hasil bahkan saat setup shader atau device gagal lebih awal.
- Force BC melewati skip kapabilitas agar dukungan driver yang tersembunyi bisa diuji. Baris paksa yang gagal tetap dihitung sebagai kegagalan.
- Presisi render target bersifat eksplisit: `auto`, `f32`, `f16` atau `b8`. Pilihan eksplisit yang tidak bisa dipenuhi device ditolak (`rt_format_unsupported`), bukan diam-diam diganti.
- Saat gagal, pasangan PNG GPU dan referensi tanpa loss bisa dibuang ke `BCnBench_Dumps/` untuk diperiksa.
- Threshold sadar ASTC: BC4/BC5 UNORM 0.02, BC4/BC5 SNORM 0.04, dan ukuran tepi BC1 ganjil yang tidak sejajar 4px sebesar 0.03.
- Build Linux hanya memakai X11 dan OpenGL/GLX (`libX11`, `libGL`), tanpa dependensi toolkit.
- GitHub Actions menjalankan pengujian host C++ dan membangun Windows x64/x32 serta Linux x64 pada setiap push.
- Fase 9e DX12 memiliki segmen pustaka pipeline opt-in (opsi Advanced **Pustaka pipeline (fase 9e)**, mati secara default; `--dx12-pipelib` di CLI). Implementasi vkd3d-proton membuat proses crash di stack Wine + Mali/PanVK, jadi segmen ini hanya berjalan bila diaktifkan secara eksplisit — mengubah opsi ini selalu meminta konfirmasi terlebih dahulu. Kasus ini tetap lolos tanpanya lewat fallback create langsung.

## File hasil

| File | Isi |
|---|---|
| `BCnBench_<API>_<arch>_RESULT.txt` | hasil verifikasi (`<API>` adalah DX9, DX11 atau DX12; `<arch>` adalah x64 atau x32) |
| `BCnBench_<API>_<arch>_Report.txt` | laporan hardware dan FPS dari benchmark |
| `BCnBench_<API>_<arch>_Caps.txt` | bitmask kapabilitas per format |
| `BCnBench_Linux_Report.txt` | laporan benchmark Linux |

## Mulai cepat

1. Unduh build terbaru dari [Releases](https://github.com/danzfadlullah/BCnBench/releases) (setiap push ke main mempublikasikan binary build di sana), atau bangun dari source di bawah ini.
2. Jalankan `BCnBench_x64.exe`, `BCnBench_x32.exe`, atau `./BCnBench_linux_x64`.
3. Pilih Graphics API, Texture Resolution dan Render Target. Centang Force BC atau Dump PNG on fail bila perlu.
4. Jalankan Run Verification untuk pemeriksaan readback, Copy Caps untuk mengambil bitmask kapabilitas, atau Run 3D Benchmark untuk viewport interaktif.

Tombol benchmark: `1` sampai `5` mengganti format tekstur aktif setelah sapuan selesai (RGBA8, BC1, BC3, BC5, BC7), `B` menjalankan ulang sapuan otomatis, `S` menyimpan laporan hardware/FPS, dan `Esc` (atau tombol `< Console`) membongkar swapchain dan kembali ke launcher.

## CLI verifikasi

```bat
:: Verifikasi penuh (Direct3D 11 secara default)
BCnBench_x64.exe --full --api=dx11
BCnBench_x64.exe --full --api=dx9
BCnBench_x64.exe --full --api=dx12

:: Paksa dukungan BC tersembunyi, render target f16, dump PNG saat gagal
BCnBench_x64.exe --full --api=dx11 --force-bc --rt=f16 --dump-png

:: Smoke check visual tanpa readback
BCnBench_x64.exe --quick --api=dx12

:: Format tertentu saja
BCnBench_x64.exe --formats=BC1_UNORM,BC7_SRGB --api=dx11

:: Tandai run diagnostik legacy
BCnBench_x64.exe --full --legacy --api=dx9
```

Kode keluar:

- `0`: semua pemeriksaan yang dijalankan lolos
- `1`: setidaknya satu pemeriksaan gagal (`ok=0`), termasuk baris `--force-bc` yang gagal
- `2`: pemeriksaan wajib dilewati, `--rt=...` eksplisit ditolak (`rt_format_unsupported`), atau argumen tidak valid

Catatan per API:

- DX9 membagi shader verifikasi ke jalur `VS`, `PS2D` dan opsional `PS3D` (`ps_3_0`) agar run 2D BC1 sampai BC5 menghindari batasan sampling 3D. BC6H, BC7, SNORM BCn, `Texture2DArray` dan view ganda TYPELESS dilaporkan sebagai `N/A (DX9)` dengan `skipped=1` (tidak wajib).
- DX11 dan DX12 melaporkan `BC1_RGB` (`*_maps_bc1_to_rgba`) dan `BC3_subrect` (`*_no_subrect_update`) sebagai skip yang tidak wajib.
- Fase 9e DX12 (`sim_phase9_pso_cache_burst`) melewati segmen `ID3D12PipelineLibrary` kecuali `--dx12-pipelib` diberikan (atau opsi Advanced **Pustaka pipeline** dicentang), karena segmen itu membuat vkd3d-proton crash di stack yang terdampak. Baris breadcrumb `# phase9e ...` di file RESULT menunjukkan langkah mana yang selesai.

## Membangun dari source

Linux: membangun binary Linux x64 plus executable Windows x64 dan x32 lewat MinGW-w64.

```bash
sudo apt-get install -y libx11-dev libgl1-mesa-dev \
  g++-mingw-w64-x86-64 mingw-w64-x86-64-dev \
  g++-mingw-w64-i686 mingw-w64-i686-dev

npm run test:native   # pengujian host C++ (-Wall -Wextra -Werror)
npm run build:native  # BCnBench_linux_x64 dan exe Windows, ke public/
```

Windows dengan MinGW-w64 (shell MSYS2 MINGW64 untuk x64, MINGW32 untuk x32):

```bash
g++ -O2 -std=c++17 native/*.cpp -o BCnBench_x64.exe -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
```

Windows dengan MSVC (Developer Command Prompt):

```bat
cl /O2 /EHsc /std=c++17 native\*.cpp /Fe:BCnBench.exe user32.lib gdi32.lib d3d11.lib dxgi.lib /link /SUBSYSTEM:WINDOWS
```

## Dibangun dengan bantuan AI

BCnBench dibangun dengan bantuan AI yang besar: agen coding AI (keluarga Muse, berjalan di OpenCode) menulis sebagian besar kode C++, perkakas verifikasi dan diagnostik, serta dokumentasi ini, di bawah arahan pemilik proyek. Pemilik proyek menentukan ruang lingkup, meninjau perubahan, dan memvalidasi setiap milestone di perangkat keras Mali-G615 MC2 asli di bawah Bannerlator/Wine sebelum rilis. Kode hasil AI tetap bisa mengandung kesalahan — laporkan apa pun yang berperilaku salah.
