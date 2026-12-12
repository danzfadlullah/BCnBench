<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-light.svg?v=2">
    <img src="assets/logo.svg?v=2" width="120" height="120" alt="BCnBench logo">
  </picture>
</p>

# BCnBench

[![Build](https://github.com/danzfadlullah/BCnBench/actions/workflows/build-native.yml/badge.svg)](https://github.com/danzfadlullah/BCnBench/actions/workflows/build-native.yml)

**English** · [Bahasa Indonesia](README.id.md) · [中文](README.zh.md) · [العربية](README.ar.md) · [Русский](README.ru.md)

Native benchmark and verification suite for BCn texture compression (BC1, BC2, BC3, BC4, BC5, BC6H, BC7) on Windows (Direct3D 9, 11 and 12, x64 and x32) and Linux (OpenGL/GLX, x64).

Both desktop builds open in a launcher console that sits idle at 0% 3D load. The Windows launcher uses classic light Win32 controls and a deferred child viewport for the 3D view, so it starts cleanly on older Windows versions and under Wine, including Winlator and DXVK containers, with no swapchain conflicts at startup.

## Screenshots

| Launcher | Classic Cube |
|---|---|
| ![BCnBench launcher, Direct3D 11 tab](assets/screenshots/launcher-dx11.jpg) | ![Classic Cube benchmark running a BC1 texture](assets/screenshots/benchmark-classic-cube.jpg) |

![Temple Courtyard benchmark running a BC1 texture](assets/screenshots/benchmark-temple-courtyard.jpg)

Temple Courtyard scene (Direct3D 11, BC1 texture).

## What it does

- **Verification:** uploads BCn textures, reads them back from the GPU, and compares them against a CPU reference with per-format error thresholds.
- **Diagnostics:** reports per-format capability bitmasks for DX9, DX11 and DX12, with a Copy Caps button that puts them on the clipboard.
- **Benchmark:** an interactive 3D stress viewport with an automated format sweep and FPS reporting.

## Features

- One Windows executable per architecture (`BCnBench_x64.exe`, `BCnBench_x32.exe`) covers DX9, DX11 and DX12. Switch live in the launcher dropdown or with `--api=dx9|dx11|dx12` on the command line. `d3d9.dll` and `d3d12.dll` load at runtime, so the binary still starts on systems where DX12 is not installed.
- Swapchains are deferred until you click Run 3D Benchmark, and torn down completely when you return to the console.
- Quantitative readback checks across DX9, DX11 and DX12. DIAG lines land in the result files even when shader or device setup fails early.
- Force BC bypasses capability skips so hidden driver support can be tested. Failed forced rows still count as failures.
- Render target precision is explicit: `auto`, `f32`, `f16` or `b8`. An explicit choice the device cannot satisfy is rejected (`rt_format_unsupported`) instead of silently falling back.
- On failure, lossless GPU and reference PNG pairs can be dumped to `BCnBench_Dumps/` for inspection.
- Thresholds are ASTC-aware: BC4/BC5 UNORM 0.02, BC4/BC5 SNORM 0.04, and odd non-4px-aligned BC1 edge sizes 0.03.
- The Linux build uses X11 and OpenGL/GLX only (`libX11`, `libGL`), with no toolkit dependencies.
- GitHub Actions runs the C++ host test suite, builds Windows x64/x32 and Linux x64 on every push, publishes each build as a prerelease, and scans the binaries with VirusTotal (the release page links the scan verdict and reports).
- DX12 phase 9e has an opt-in pipeline-library segment (Advanced option **Pipeline library (phase 9e)**, off by default; `--dx12-pipelib` on the CLI). vkd3d-proton's implementation crashes the process on the Wine + Mali/PanVK stack, so it only runs when explicitly enabled — toggling the option always asks for confirmation first. The case still passes without it via the direct-create fallback.

## Output files

| File | Contents |
|---|---|
| `BCnBench_<API>_<arch>_RESULT.txt` | verification results (`<API>` is DX9, DX11 or DX12; `<arch>` is x64 or x32) |
| `BCnBench_<API>_<arch>_Report.txt` | hardware and FPS report from the benchmark |
| `BCnBench_<API>_<arch>_Caps.txt` | per-format capability bitmasks |
| `BCnBench_Linux_Report.txt` | Linux benchmark report |

## Quick start

1. Download the latest build from [Releases](https://github.com/danzfadlullah/BCnBench/releases) (every push to main publishes its binaries there), or build from source below.
2. Launch `BCnBench_x64.exe`, `BCnBench_x32.exe`, or `./BCnBench_linux_x64`.
3. Pick Graphics API, Texture Resolution and Render Target. Tick Force BC or Dump PNG on fail if you need them.
4. Run Verification for readback checks, Copy Caps to grab the capability bitmasks, or Run 3D Benchmark for the interactive viewport.

Benchmark keys: `1` to `5` switch the active texture format after the sweep (RGBA8, BC1, BC3, BC5, BC7), `B` re-runs the automated sweep, `S` saves the hardware/FPS report, and `Esc` (or the `< Console` button) tears down the swapchain and returns to the launcher.

## Verification CLI

```bat
:: Full verification (Direct3D 11 by default)
BCnBench_x64.exe --full --api=dx11
BCnBench_x64.exe --full --api=dx9
BCnBench_x64.exe --full --api=dx12

:: Force hidden BC support, f16 render target, PNG dumps on failure
BCnBench_x64.exe --full --api=dx11 --force-bc --rt=f16 --dump-png

:: Visual smoke check without readback
BCnBench_x64.exe --quick --api=dx12

:: Selected formats only
BCnBench_x64.exe --formats=BC1_UNORM,BC7_SRGB --api=dx11

:: Tag a legacy diagnostic run
BCnBench_x64.exe --full --legacy --api=dx9
```

Exit codes:

- `0`: every executed check passed
- `1`: at least one check failed (`ok=0`), including failed `--force-bc` rows
- `2`: a required check was skipped, an explicit `--rt=...` was rejected (`rt_format_unsupported`), or the arguments were invalid

Notes per API:

- DX9 splits verification shaders into `VS`, `PS2D` and optional `PS3D` (`ps_3_0`) paths so 2D BC1 to BC5 runs avoid 3D sampling restrictions. BC6H, BC7, SNORM BCn, `Texture2DArray` and TYPELESS dual views report as `N/A (DX9)` with `skipped=1` (not required).
- DX11 and DX12 report `BC1_RGB` (`*_maps_bc1_to_rgba`) and `BC3_subrect` (`*_no_subrect_update`) as non-required skips.
- DX12 phase 9e (`sim_phase9_pso_cache_burst`) skips its `ID3D12PipelineLibrary` segment unless `--dx12-pipelib` is passed (or the Advanced **Pipeline library** option is ticked), because that segment crashes vkd3d-proton on affected stacks. The `# phase9e ...` breadcrumb lines in the RESULT file show which step completed.

## Building from source

Linux: builds the Linux x64 binary plus the Windows x64 and x32 executables through MinGW-w64.

```bash
sudo apt-get install -y libx11-dev libgl1-mesa-dev \
  g++-mingw-w64-x86-64 mingw-w64-x86-64-dev \
  g++-mingw-w64-i686 mingw-w64-i686-dev

npm run test:native   # C++ host tests (-Wall -Wextra -Werror)
npm run build:native  # BCnBench_linux_x64 and the Windows exes, into public/
```

Windows with MinGW-w64 (MSYS2 MINGW64 shell for x64, MINGW32 shell for x32):

```bash
g++ -O2 -std=c++17 native/*.cpp -o BCnBench_x64.exe -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
```

Windows with MSVC (Developer Command Prompt):

```bat
cl /O2 /EHsc /std=c++17 native\*.cpp /Fe:BCnBench.exe user32.lib gdi32.lib d3d11.lib dxgi.lib /link /SUBSYSTEM:WINDOWS
```

## License

MIT — see [LICENSE](LICENSE). Third-party portions (the vendored `bcdec.h`
decoder, npm dependencies, fonts and platform libraries) keep their own
licenses; see [NOTICE.md](NOTICE.md).

## Built with AI assistance

BCnBench was built with substantial AI assistance: an AI coding agent (Muse family, running in OpenCode) authored a large part of the C++ code, the verification and diagnostic tooling, and this documentation, under the project owner's direction. The owner defined the scope, reviewed the changes, and validated every milestone on real Mali-G615 MC2 hardware under Bannerlator/Wine before release. AI-generated code can still contain mistakes — please report anything that misbehaves.
