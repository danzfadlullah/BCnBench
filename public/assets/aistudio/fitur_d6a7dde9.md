# Usulan fitur BCnBench — tanpa CLI (lewat UI atau otomatis)

## 1. Logging diagnostik pembuatan shader (otomatis) — prioritas tertinggi
- Ketika `D3DCompile` gagal, tampilkan/simpan isi error-blob-nya (sekarang
  dipanggil dengan `nullptr`, jadi pesannya hilang).
- Catat HRESULT `CreateVertexShader`, `CreatePixelShader`, dan
  `CreateVertexDeclaration` — di jalur verifikasi **dan** benchmark (benchmark
  sekarang mengabaikan hasilnya).
- Catat target yang dipilih (`vs_3_0`/`ps_3_0` atau `_2_0`) + caps VS/PS.
- Tulis ke `_RESULT.txt`/`_Report.txt` atau file `_Debug.txt` baru.
- Alasan: ini yang membuka blocker DX9 `d3d9_shader_init_failed` dalam satu run.

## 2. Pisahkan sumber HLSL vertex dan pixel shader (perbaikan kode)
- Sumber verifikasi yang sama dikompilasi sebagai `vs_3_0` dan `ps_3_0`,
  padahal berisi `sampler3D` + `tex3D` (khusus pixel shader).
- Pisahkan sumbernya, atau sembunyikan `sampler3D` dari target VS.
- Alasan: diduga ini penyebab `d3d9_shader_init_failed` (benchmark lolos karena
  hanya memakai `sampler2D`).

## 3. Toggle GUI "Force BC" (checkbox di launcher)
- Jalankan kasus BC walau `CheckFormatSupport`/`CheckDeviceFormat` bilang tidak
  didukung; tandai hasilnya `forced`/`limited` agar tidak dianggap PASS penuh.
- Alasan: DXVK/DXVM bisa melaporkan BC tidak didukung sementara emulasi tetap
  jalan (bug v2: 205 transcode jalan, tapi semua kasus di-skip). Toggle ini juga
  langsung memisahkan "gagal di SRV" dari "di-skip karena caps".

## 4. Dump artefak readback saat gagal (toggle GUI atau otomatis)
- Untuk kasus yang gagal, tulis hasil readback **dan** referensi CPU (`bcdec`)
  ke PNG/PPM (mis. blok/crop 64x64 atau gambar penuh).
- Alasan: menilai kualitas transcode BCn→ASTC secara visual (delta per channel,
  half-float, swizzle) — jauh lebih informatif daripada hanya `max_delta`.

## 5. Dropdown GUI format render target
- Pilihan `Auto` / `f32` (`A32B32G32R32F`) / `f16` (`A16B16G16R16F`) /
  `b8` (`A8R8G8B8`) untuk render target verifikasi.
- Alasan: memisahkan bug di jalur float/half-float dari bug transcode itu sendiri.

## 6. Ringkasan caps di launcher
- Tampilkan bitmask `CheckFormatSupport` per format (bukan hanya
  AVAILABLE/UNAVAILABLE), idealnya bisa disalin dari UI.
- Alasan: sanity check cepat saat caps meragukan, tanpa harus menjalankan kasus.