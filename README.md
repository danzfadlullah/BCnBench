# BCn Bench

**BCn Bench** is a standalone native GPU texture compression launcher and benchmark suite for testing **BC1, BC3, BC4, BC5, BC6H, and BC7** rendering capabilities on **Windows** (`x64` & `x32` Direct3D 11, including Winlator / DXVK / WineD3D) and **Linux** (`x64` OpenGL / GLX).

Both desktop targets start in a **Launcher UI** (idle at 0% 3D load) displaying the detected GPU adapter, `BC1`–`BC7` hardware support status, and configurable test options before you click **Run Benchmark**.

---

## Features

- **Launcher-First Desktop Experience**
  - Probes the GPU immediately on startup and stays idle until you click **Run Benchmark**.
  - Displays **Detected GPU** (adapter name, VRAM, D3D feature level or OpenGL version) and **BC1–BC7 Hardware Support Matrix** (`SUPPORTED` / `UNAVAILABLE`).
  - Lets you choose **Texture Resolution** (`256×256`, `512×512`, `1024×1024`), **Material Preset** (`Stone Masonry`, `Armored Alloy`, `Runic Gradient`), and **Target Format Scope** (`All Formats` or a single BCn format) prior to running.
- **Native Windows Direct3D 11 (`BCnBench_x64.exe` & `BCnBench_x32.exe`)**
  - Available in both **64-bit (`x64`)** and **32-bit (`x32` / `x86`)** static executables.
  - Queries `ID3D11Device::CheckFormatSupport` for `BC1`, `BC3`, `BC4`, `BC5`, `BC6H`, and `BC7`.
  - Compresses procedural PBR albedo and normal textures in C++17 (`BC1`, `BC3`, `BC5`, `BC7` Mode 6) and renders a rotating normal-mapped 3D mesh with live FPS, frame time, and VRAM telemetry.
  - Dynamically loads `d3dcompiler_47.dll` (`d3dcompiler_43.dll` fallback) for reliable Winlator / DXVK / WineD3D execution.
- **Native Linux OpenGL / GLX (`BCnBench_linux_x64`)**
  - Uses standard X11 + OpenGL/GLX (`libX11`, `libGL`) with zero heavy toolkit dependencies.
  - Probes `S3TC` (`BC1`/`BC3`), `RGTC` (`BC4`/`BC5`), and `BPTC` (`BC6H`/`BC7`) extensions and uploads compressed textures via `glCompressedTexImage2D`.
- **GitHub Actions (Windows & Linux Only)**
  - Automated CI builds **Windows (`x64` + `x32`)** and **Linux (`x64`)** binaries on push via `.github/workflows/build-native.yml`. Browser/Node builds (`dist/`, `node_modules/`) are excluded from GitHub.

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

Compile **Linux x64** natively:

```bash
mkdir -p public
g++ -O2 -std=c++17 native/BCnBenchLinux.cpp -o public/BCnBench_linux_x64 \
  -lX11 -lGL -ldl -lpthread
```

Cross-compile **Windows x64** and **Windows x32**:

```bash
# Windows 64-bit (x64)
x86_64-w64-mingw32-g++ -O2 -std=c++17 native/BCnBench.cpp -o public/BCnBench_x64.exe \
  -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32

# Windows 32-bit (x32 / x86)
i686-w64-mingw32-g++ -O2 -std=c++17 native/BCnBench.cpp -o public/BCnBench_x32.exe \
  -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
```

*(If Node/npm is available locally, you can also run `npm run build:native`, `npm run build:exe`, or `npm run build:linux`.)*

### 2. Windows Native (MinGW-w64 / MSYS2 or MSVC)

- **MSYS2 MINGW64 (x64):**
  ```bash
  g++ -O2 -std=c++17 native/BCnBench.cpp -o BCnBench_x64.exe -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
  ```
- **MSYS2 MINGW32 (x32):**
  ```bash
  g++ -O2 -std=c++17 native/BCnBench.cpp -o BCnBench_x32.exe -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
  ```
- **Visual Studio Developer Command Prompt (MSVC x64 or x86):**
  ```bat
  cl /O2 /EHsc /std:c++17 native\BCnBench.cpp /Fe:BCnBench.exe user32.lib gdi32.lib d3d11.lib dxgi.lib /link /SUBSYSTEM:WINDOWS
  ```

---

## How to Run

1. Launch `BCnBench_x64.exe` / `BCnBench_x32.exe` (Windows/Winlator) or `./BCnBench_linux_x64` (Linux desktop).
2. Inspect the detected GPU adapter and `BC1`–`BC7` support matrix in the **Launcher**.
3. Pick your **Texture Resolution**, **Material Preset**, and **Target Scope**, then click **Run Benchmark** (or press `Enter`).
4. Benchmark Controls:
   - `1`–`5`: Switch active texture format (`RGBA8`, `BC1`, `BC3`, `BC5`, `BC7`) after sweep completes.
   - `B`: Re-run automated sweep.
   - `S`: Export GPU capabilities and FPS results to `BCnBench_Report.txt`.
   - `< Launcher` / `Esc`: Stop rendering and return to the Launcher screen.

---

## Project Structure

```text
.
├── .github/workflows/
│   └── build-native.yml              # GitHub Actions CI (Windows x64/x32 & Linux x64 only)
├── native/
│   ├── bcn_core.hpp                  # Shared C++17 BC1-BC7 encoders, PBR textures & report writer
│   ├── BCnBench.cpp                  # Windows Direct3D 11 Launcher & Benchmark
│   └── BCnBenchLinux.cpp             # Linux X11/OpenGL Launcher & Benchmark
├── public/
│   ├── BCnBench_x64.exe              # Prebuilt Windows 64-bit executable
│   ├── BCnBench_x32.exe              # Prebuilt Windows 32-bit executable
│   └── BCnBench_linux_x64            # Prebuilt Linux 64-bit binary
└── .gitignore                        # Excludes dist/, node_modules/, build/, and browser caches
```
