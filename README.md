# BCn Bench

**BCn Bench** is a standalone native GPU texture compression launcher, quantitative verification suite, and 3D benchmark tool for testing **BC1, BC2, BC3, BC4, BC5, BC6H, and BC7** rendering on **Windows** (`x64` & `x32` unified **Direct3D 9 / Direct3D 11 / Direct3D 12**, including older Windows, Wine, Winlator / DXVK / VKD3D / WineD3D) and **Linux** (`x64` OpenGL / GLX).

Both desktop targets open in a **Concept B Split Diagnostic Console** (idle at 0% 3D load). The Windows Launcher uses **Classic Light Win32 system controls**, `MemDC` double-buffering, and a **deferred child-HWND 3D viewport** so the Launcher renders cleanly on older Windows and Wine with zero dropdown/button or swapchain conflicts.

---

## Features

- **Unified Direct3D 9 / 11 / 12 Single Executable (`BCnBench_x64.exe` & `BCnBench_x32.exe`)**
  - Switch between **Direct3D 11**, **Direct3D 9**, and **Direct3D 12** live using the **Graphics API** dropdown in the Launcher or pass `--api=dx9|dx11|dx12` on the command line.
  - Dynamically loads `d3d9.dll` and `d3d12.dll` at runtime so executables still launch cleanly on legacy Windows or Wine containers where DX12 isn't installed.
  - Swapchains are deferred until **Run 3D Benchmark** is clicked and torn down completely when returning to `< Console`.
- **Distinct Per-API & Per-Arch Output Filenames (No Overwriting)**
  - **64-bit Windows (`BCnBench_x64.exe`)**:
    - Direct3D 9: `BCnBench_DX9_x64_RESULT.txt` / `BCnBench_DX9_x64_Report.txt` / `BCnBench_DX9_x64_Caps.txt`
    - Direct3D 11: `BCnBench_DX11_x64_RESULT.txt` / `BCnBench_DX11_x64_Report.txt` / `BCnBench_DX11_x64_Caps.txt`
    - Direct3D 12: `BCnBench_DX12_x64_RESULT.txt` / `BCnBench_DX12_x64_Report.txt` / `BCnBench_DX12_x64_Caps.txt`
  - **32-bit Windows (`BCnBench_x32.exe`)**:
    - Direct3D 9: `BCnBench_DX9_x32_RESULT.txt` / `BCnBench_DX9_x32_Report.txt` / `BCnBench_DX9_x32_Caps.txt`
    - Direct3D 11: `BCnBench_DX11_x32_RESULT.txt` / `BCnBench_DX11_x32_Report.txt` / `BCnBench_DX11_x32_Caps.txt`
    - Direct3D 12: `BCnBench_DX12_x32_RESULT.txt` / `BCnBench_DX12_x32_Report.txt` / `BCnBench_DX12_x32_Caps.txt`
  - **Linux x64 (`BCnBench_linux_x64`)**: `BCnBench_Linux_Report.txt`.
- **Quantitative Readback Verification & Deep Diagnostics Across DX9, DX11, and DX12**
  - Click **Run Verification** in the Launcher UI or pass CLI flags (`--full`, `--quick`, `--formats=...`, `--legacy`, `--api=dx9|dx11|dx12`, `--force-bc`, `--rt=auto|f32|f16|b8`, `--dump-png`).
  - Automatic `DIAG` shader/device diagnostics logged directly into `*_RESULT.txt` (including early failure paths) and `*_Report.txt` when 3D shader/device setup fails.
  - **Caps Column & Copy Caps**: Displays `0x...` `D3D11_FORMAT_SUPPORT` / `D3D12_FORMAT_SUPPORT1` bitmasks on DX11/DX12 and `DX9:0xXX` (`0x01=TEX2D 0x02=VOLTEX 0x04=SRGBREAD`) on DX9; **Copy Caps** copies to `CF_TEXT` clipboard and always writes `*_Caps.txt`.
  - **Force BC & Render Target Selection**: Bypass capability skips to test hidden driver BC support (`forced=1`, failed forced rows still exit `1`), pick exact `Auto` / `f32` / `f16` / `b8` render target precision (no silent fallback when explicitly chosen), and export lossless `_gpu.png` / `_ref.png` failure pairs to `BCnBench_Dumps/` with **Dump PNG on fail**.
  - ASTC-aware verification thresholds: `BC4/BC5 UNORM` (`0.02`), `BC4/BC5 SNORM` (`0.04`), and all odd non-4px-aligned `BC1` edge sizes (`0.03`).
- **Native Linux OpenGL / GLX (`BCnBench_linux_x64`)**
  - Uses standard X11 + OpenGL/GLX (`libX11`, `libGL`) with zero heavy toolkit dependencies.
- **GitHub Actions (Windows & Linux Only)**
  - Automated CI runs the C++ host unit test suite and builds **Windows (`x64` + `x32` DX9/DX11/DX12)** and **Linux (`x64`)** binaries on push via `.github/workflows/build-native.yml`.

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

Compile **Linux x64**, **Windows x64**, and **Windows x32**:

```bash
npm run build:native
```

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

```bat
:: Full quantitative verification suite (Direct3D 11 default, or pass --api=dx9 / --api=dx12)
BCnBench_x64.exe --full --api=dx11
BCnBench_x64.exe --full --api=dx9
BCnBench_x64.exe --full --api=dx12

:: Force BC capability bypass, explicit f16 render target, and PNG artifact dumps on fail
BCnBench_x64.exe --full --api=dx11 --force-bc --rt=f16 --dump-png

:: Fast visual smoke check without readback
BCnBench_x64.exe --quick --api=dx12

:: Narrow run to specific test cases
BCnBench_x64.exe --formats=BC1_UNORM,BC7_SRGB --api=dx11

:: Tag a legacy diagnostic run
BCnBench_x64.exe --full --legacy --api=dx9
```

- **Exit Codes**: `0` = all executed checks passed; `1` = one or more checks failed (`ok=0`, including failed `--force-bc` rows); `2` = a required capability/format check was skipped, explicit `--rt=...` was rejected (`rt_format_unsupported`), or CLI arguments were invalid.
- **Direct3D 9 Notes**: Verification HLSL is split into separate `VS` / `PS2D` / optional `PS3D` (`ps_3_0`) shaders so 2D BC1–BC5 runs do not fail on 3D sampling restrictions; `BC6H`, `BC7`, SNORM BCn, `Texture2DArray`, and `TYPELESS` dual views are cleanly marked `N/A (DX9)` / non-required `skipped=1`.
- **Direct3D 11 / Direct3D 12 Notes**: `BC1_RGB` (`*_maps_bc1_to_rgba`) and `BC3_subrect` (`*_no_subrect_update`) are reported as non-required skips.

---

## Interactive Launcher & Benchmark Controls

1. Launch `BCnBench_x64.exe`, `BCnBench_x32.exe`, or `./BCnBench_linux_x64`.
2. Choose **Graphics API** (`Direct3D 11`, `Direct3D 9`, or `Direct3D 12`), **Texture Resolution**, and **Render Target** (`Auto`, `f32`, `f16`, or `b8`), plus optional **Force BC (bypass caps)** and **Dump PNG on fail** checkboxes.
3. Click **Copy Caps** to copy per-format bitmasks and write `BCnBench_<API>_<arch>_Caps.txt`, **Run Verification** to verify uploaded/readback accuracy and save `BCnBench_<API>_<arch>_RESULT.txt` (+ `BCnBench_Dumps/*.png` on fail when enabled), or **Run 3D Benchmark** to launch the interactive 3D stress viewport.
4. Benchmark Controls:
   - `1`–`5`: Switch active texture format (`RGBA8`, `BC1`, `BC3`, `BC5`, `BC7`) after sweep completes.
   - `B`: Re-run automated sweep.
   - `S`: Save hardware/FPS report (`BCnBench_<API>_<arch>_Report.txt`).
   - `< Console` / `Esc`: Tear down the 3D swapchain and return cleanly to the Launcher.
