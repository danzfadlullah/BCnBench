# BCn Bench

**BCn Bench** is a standalone native GPU texture compression launcher, quantitative D3D11 verification suite, and benchmark tool for testing **BC1, BC2, BC3, BC4, BC5, BC6H, and BC7** rendering on **Windows** (`x64` & `x32` Direct3D 11, including Winlator / DXVK / DXVM / WineD3D) and **Linux** (`x64` OpenGL / GLX).

Both desktop targets start in a **Launcher UI** (idle at 0% 3D load) displaying the detected GPU adapter, `BC1`–`BC7` hardware support status, and configurable test options before you click **Run Benchmark** or **Run Verification**.

---

## Features

- **Launcher-First Desktop Experience**
  - Probes the GPU immediately on startup and stays idle until you click **Run Benchmark** or **Run Verification**.
  - Displays **Detected GPU** (adapter name, VRAM, D3D feature level or OpenGL version) and **BC1–BC7 Hardware Support Matrix** (`SUPPORTED` / `UNAVAILABLE`).
  - Lets you choose **Texture Resolution** (`256×256`, `512×512`, `1024×1024`), **Material Preset** (`Stone Masonry`, `Armored Alloy`, `Runic Gradient`), and **Target Format Scope** (`All Formats` or a single BCn format) prior to running.
- **Quantitative D3D11 Readback Verification (`BCnBench_x64.exe` & `BCnBench_x32.exe`)**
  - Click **Run Verification** in the Launcher UI or pass CLI flags (`--full`, `--quick`, `--formats=...`, `--legacy`).
  - Encodes BCn blocks once, uploads those exact bytes through D3D11, renders 1:1 into a floating-point render target, reads pixels back via staging textures, and compares against a CPU reference decode (`bcdec`) of the exact uploaded block buffer.
  - Verifies 8-bit UNORM & sRGB (`BC1`, `BC2`, `BC3`, `BC7`), signed/unsigned `BC4`/`BC5`, `BC6H_UF16`/`BC6H_SF16` HDR constant blocks, mip chains, non-power-of-two/boundary dimensions, texture arrays, 3D slices, padded row pitch, typeless dual views, texture lifecycle, `CopySubresourceRegion`, and 14-format `CheckFormatSupport` capabilities.
- **Native Linux OpenGL / GLX (`BCnBench_linux_x64`)**
  - Uses standard X11 + OpenGL/GLX (`libX11`, `libGL`) with zero heavy toolkit dependencies.
  - Probes `S3TC` (`BC1`/`BC3`), `RGTC` (`BC4`/`BC5`), and `BPTC` (`BC6H`/`BC7`) extensions and uploads compressed textures via `glCompressedTexImage2D`.
- **GitHub Actions (Windows & Linux Only)**
  - Automated CI runs the C++ host unit test suite and builds **Windows (`x64` + `x32`)** and **Linux (`x64`)** binaries on push via `.github/workflows/build-native.yml`. Browser/Node builds (`dist/`, `node_modules/`) are excluded from GitHub.

---

## Building From Source (Windows & Linux)

### 1. Linux (Compile Both Linux Binary & Windows `x64`/`x32` Executables)

Install the Linux X11/OpenGL headers and MinGW-w64 cross-compilers (Debian/Ubuntu):

```bash
sudo apt-get update
sudo apt-get install -y \
  libx11-dev libgl1-mesa-dev \
  g++-mingw-w64-x86-64 mingw-w64-x86-64-dev \
  g++-mingw-w64-i686 mingw-w64-i686-dev
```

Run C++ host unit tests (`-Wall -Wextra -Werror`):

```bash
npm run test:native
```

Compile **Linux x64** natively:

```bash
mkdir -p public
g++ -O2 -std=c++17 native/linux/BCnBenchLinux.cpp -o public/BCnBench_linux_x64 \
  -lX11 -lGL -ldl -lpthread
```

Cross-compile **Windows x64** and **Windows x32**:

```bash
# Windows 64-bit (x64)
x86_64-w64-mingw32-g++ -O2 -std=c++17 native/*.cpp -o public/BCnBench_x64.exe \
  -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32

# Windows 32-bit (x32 / x86)
i686-w64-mingw32-g++ -O2 -std=c++17 native/*.cpp -o public/BCnBench_x32.exe \
  -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
```

*(If Node/npm is available locally, you can also run `npm run build:native`, `npm run build:exe`, or `npm run build:linux`.)*

### 2. Windows Native (MinGW-w64 / MSYS2 or MSVC)

- **MSYS2 MINGW64 (x64):**
  ```bash
  g++ -O2 -std=c++17 native/*.cpp -o BCnBench_x64.exe -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
  ```
- **MSYS2 MINGW32 (x32):**
  ```bash
  g++ -O2 -std=c++17 native/*.cpp -o BCnBench_x32.exe -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
  ```
- **Visual Studio Developer Command Prompt (MSVC x64 or x86):**
  ```bat
  cl /O2 /EHsc /std:c++17 native\*.cpp /Fe:BCnBench.exe user32.lib gdi32.lib d3d11.lib dxgi.lib /link /SUBSYSTEM:WINDOWS
  ```

---

## Verification Suite (Device Runs & CLI)

Install r6 (or newer) of your Winlator / DXVM / DXVK wrapper and run the Windows verification executable directly:

```bat
:: Full quantitative verification suite (default verification mode)
BCnBench_x64.exe --full

:: Fast visual smoke check (BC1_UNORM, BC3_UNORM, BC5_UNORM, BC7_UNORM without readback)
BCnBench_x64.exe --quick

:: Narrow run to specific test cases
BCnBench_x64.exe --formats=BC1_UNORM,BC7_SRGB

:: Tag a DXVM_BCN_LEGACY=1 diagnostic run
BCnBench_x64.exe --full --legacy
```

- **Outputs**: Every verification run writes machine-readable `CAP`, `RESULT`, and `SUMMARY` lines to `BCnBench_RESULT.txt` in the working directory and mirrors output to `OutputDebugStringA`.
- **Exit Codes**: `0` = all executed checks passed; `1` = one or more checks failed (`ok=0`); `2` = a required capability/format check was skipped (`skipped=1`) or CLI arguments were invalid.
- **Known Wrapper Notes**:
  - `BC1_RGB` is reported as `skipped=1 reason=d3d11_maps_bc1_to_rgba` because DXGI maps `BC1_UNORM` to `BC1_RGBA_UNORM_BLOCK`.
  - `BC3_subrect` is reported as `skipped=1 reason=d3d11_no_subrect_update`.
  - On `viewformat_dual`, `srv_srgb=err` (`res_srgb=err`) is expected until DXVM stops pinning `pViewFormats`.

---

## Interactive Launcher & Benchmark Controls

1. Launch `BCnBench_x64.exe` / `BCnBench_x32.exe` (Windows/Winlator) or `./BCnBench_linux_x64` (Linux desktop).
2. Inspect the detected GPU adapter and `BC1`–`BC7` support matrix in the **Launcher**.
3. Pick your **Texture Resolution**, **Material Preset**, and **Target Scope**, then click **Run Benchmark** (or press `Enter`) — or click **Run Verification** on Windows to execute the D3D11 readback diagnostic suite and write `BCnBench_RESULT.txt`.
4. Benchmark Controls:
   - `1`–`5`: Switch active texture format (`RGBA8`, `BC1`, `BC3`, `BC5`, `BC7`) after sweep completes.
   - `B`: Re-run automated sweep.
   - `S`: Export GPU capabilities and FPS results to `BCnBench_Report.txt`.
   - `< Launcher` / `Esc`: Stop rendering and return to the Launcher screen.

---

## Repository Overview

- `.github/workflows/build-native.yml`: GitHub Actions CI (`host-tests`, Windows `x64`/`x32`, and Linux `x64`).
- `native/`: C++17 encoders, CPU `bcdec` reference decoder, verification harness, host unit tests, Windows Direct3D 11 app, and `native/linux/` OpenGL/GLX app.
- `public/`: Prebuilt `BCnBench_x64.exe`, `BCnBench_x32.exe`, and `BCnBench_linux_x64` executables.
- `.gitignore`: Excludes `dist/`, `node_modules/`, `build/`, and generated report files.
