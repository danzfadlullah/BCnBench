# Pure Vulkan & Pure OpenGL Benchmark & Verification Suites

> Revised: 2026-12-11 (review against BCnBench HEAD `40dbd02` folded in).
> Review revisions integrated: the Linux OpenGL/GLX application **already exists** (`native/linux/BCnBenchLinux.cpp`, CI job "Linux (x64 OpenGL/GLX)") — Linux work is therefore *extending* that app with a headless verify mode, not greenfield GL; Windows GL remains new. Linux build restructuring (currently only `BCnBenchLinux.cpp` + `bcn_i18n.cpp` are compiled) is called out explicitly. Exhaustive audit of API-helper fallthroughs that default to DX11 (`ApiTag`/`ApiDisplayName` default case, `EstimateVerificationTotals` else-branch) is required before adding `API_GL`/`API_VK`. Vulkan loader uses vendored trimmed official headers instead of hand-written ABI structs. Precompiled SPIR-V gains a documented generation process (GLSL sources + regeneration tool). Delivery is staged into four milestones; full 3D-scene parity is the end state, not the first step. Linux `--api=all` uses subprocess isolation like Windows. Headless GL verification on Linux uses EGL surfaceless as the primary path. Per-backend format capability gating is specified.

Extend BCnBench with native, D3D-free **Vulkan** and **OpenGL** backends on both **Windows** and **Linux**, delivering the full interactive 3D benchmark scene (`Cube` and `Temple Courtyard`) alongside complete hardware capability probing, BC1–BC7 texture verification, and PanProbe driver conformance tests integrated into `--api=all`, `--api=vk`, and `--api=gl`.

---

### User Review & Critical Decisions

> [!IMPORTANT]
> All foundational platform, scope, activation, and toolchain decisions below were confirmed during discovery and govern the design.

- **Target Platforms**: **Windows and Linux** (`BCnBench` Win32 `.exe` x64/x32 and `BCnBench_linux_x64` X11 binary).
- **Test Coverage**: **Full 3D Benchmark Scene + Complete Verification Suite** — includes live `Cube` / `Temple Courtyard` 3D rendering across `RGBA8`, `BC1`, `BC3`, `BC5`, and `BC7`, full BC1–BC7 GPU readback verification with PNG failure dumps, hardware capability reports, and adapted PanProbe driver stress tests. (Delivered in staged milestones — see "Delivery Staging" below; the full-parity end state is unchanged.)
- **Suite Activation**: Included automatically inside `--api=all` (Run All) and selectable individually via `--api=vk` (or `--api=vulkan`) and `--api=gl` (or `--api=opengl`), plus dedicated tabs/switchers in both GUI launchers.
- **Dependency Strategy**: **Dynamic Runtime API Loading + Precompiled SPIR-V** — zero Vulkan SDK, zero `shaderc`/`glslc`, and zero new build-time packages required on Windows MinGW or Linux CI. Per-platform clarification: Windows loads `vulkan-1.dll`/`opengl32.dll` dynamically; Linux Vulkan loads `libvulkan.so.1` dynamically, while Linux GL may keep linking `-lGL` as it does today (see Decision 3).

---

### 1. Overview & Core Concept

- **What It Does**: Adds first-class native **OpenGL** (WGL on Windows, GLX on Linux) and **Vulkan** (`vulkan-1.dll` on Windows, `libvulkan.so.1` on Linux) engines completely outside Direct3D translation layers. Users can benchmark real-time BCn texture throughput in 3D and run automated pixel-exact verification + driver conformance diagnostics directly on native Vulkan ICDs (e.g., Turnip, PanVK, Lavapipe, proprietary desktop drivers) or native OpenGL drivers (Mesa/Zink/VirGL/desktop), side-by-side with DXVK/VKD3D results.
- **Existing starting points (verified against HEAD `40dbd02`)**:
  - **Linux GL already exists.** `native/linux/BCnBenchLinux.cpp` is a GLX application (title "(OpenGL/GLX)", `glXCreateContext`, 3D benchmark window) built by the CI job "Linux (x64 OpenGL/GLX)". Linux work therefore *extends* this app: a headless `--verify` mode (parsed before any display is opened — `main()` currently opens the X display first and exits without one), GL BC verification, and GL PanProbe tests. Windows GL (WGL) is new.
  - **Scene data is already shared.** `bcn_scene.hpp` is platform-neutral (courtyard geometry, seeded materials, camera spline, telemetry; zero platform headers). Rendering loops are duplicated per API today (DX11 HLSL in `BCnBench.cpp`, analogous DX9/DX12 loops, GLX loop in the Linux app) — GL/Vulkan scene renderers are new implementations on top of the shared data, not a reuse of an existing renderer.
  - **String `STR_TAB_GL` already exists** in `bcn_i18n.hpp`/`bcn_i18n.cpp` (all five languages). Only `STR_TAB_VK` (plus GL/VK probe-card strings) remains to be added.
- **Target Audience / Persona**: GPU driver developers, Android/Winlator emulator testers, Linux gamers, and hardware reviewers comparing native Vulkan/OpenGL behavior directly against D3D9/D3D11/D3D12 translation layers from the same executable and report bundle.
- **Key Value**: One unified tool produces comparable PASS/FAIL readbacks, PNG diff dumps, 3D FPS telemetry, and a single combined Suite Report across all five graphics APIs (`DX9`, `DX11`, `DX12`, `OpenGL`, `Vulkan`).

### Delivery Staging

The end state above is delivered in four milestones, each independently testable and shippable:

1. **Vulkan verify + PanProbe (headless)** — dynamic loader, capability probe, BC1–BC7 verification, `vk_panprobe_*`; no surface/swapchain.
2. **OpenGL verify + PanProbe** — Windows WGL hidden-window context; Linux via EGL surfaceless for verify (GLX app gains the verify mode), capability probe, BC1–BC7 verification, `gl_panprobe_*`.
3. **Vulkan 3D scene** — window/surface/swapchain on Win32+X11, Cube/Courtyard renderer on the shared scene data.
4. **Windows GL 3D scene** — WGL windowed renderer reusing the Linux GL scene logic where possible.

---

### 2. User Experience & Visual Design

- **Key User Flows**:
  1. **Zero-State & Capability Inspection**:
     - *Windows Launcher*: Top bar expands cleanly to five API tabs (`Direct3D 9`, `Direct3D 11`, `Direct3D 12`, `OpenGL`, `Vulkan`) alongside the global `Run All` button and language switcher. The existing tabs are custom BUTTON widgets (`btnTabDx9/11/12`), so GL/VK tabs follow the same widget+handler pattern. Selecting `OpenGL` or `Vulkan` immediately runs a lightweight non-blocking probe showing GPU name, driver/ICD version, GLSL/Vulkan API version, BC1–BC7 support badges, and unavailability reasons if a runtime DLL/ICD is absent.
     - *Linux Console Launcher*: Retains the Concept B Split Diagnostic Console aesthetic and adds an `OpenGL / Vulkan` API selector toggle plus `Run Verification`, `Run All (GL+VK)`, and `Run 3D Benchmark` controls. Note: the Linux launcher is a custom-drawn X11 console (1649-line single file today) — the selector and cards are new custom-drawn UI work, including manual RTL handling for Arabic.
  2. **Verification & Run All Flow**:
     - *CLI*: `--api=vk --verify` or `--api=gl --verify` runs the respective backend headlessly (with `--quick`, `--full`, `--sim=panprobe`, `--dump-png`, `--no-dump-png`), printing live ASCII progress and writing API-specific RESULT & Caps reports. Running `--api=all` on Windows executes `DX9 -> DX11 -> DX12 -> OpenGL -> Vulkan` sequentially in isolated subprocesses and packages everything into one Unified Suite Report and ZIP bundle; running `--api=all` on Linux executes `OpenGL -> Vulkan` sequentially **in subprocesses of the same binary (fork/exec self), for the same crash isolation as Windows**, and aggregates both into the Linux Unified Suite Report. (In-process sequential execution was considered and rejected: a Vulkan crash would lose the already-finished GL results and the aggregate.)
     - *GUI*: Live progress banner with spinner, stall detection alert (`>= 12s`), per-format PASS/FAIL badges (`BC1`..`BC7`), and optional 6-column technical breakdown table.
  3. **3D Benchmark Flow**:
     - Clicking `Run 3D Benchmark` on either `OpenGL` or `Vulkan` opens the dedicated rendering viewport, steps through `RGBA8 -> BC1 -> BC3 -> BC5 -> BC7` passes on the chosen scene (`Cube` or `Temple Courtyard`), resolution, and VSync mode, displays live FPS/frametime HUD metrics, and returns summary FPS telemetry to the launcher card.

- **Visual Identity & Localization**:
  - Preserves the existing Classic Light Win32 theme and Linux X11 Dark Split Diagnostic Console tokens with crisp 1px borders and blue active-tab underline highlights (`#0284C7`).
  - Extends all five supported UI languages (`EN`, `ID`, `RU`, `ZH`, `AR` with RTL mirroring) cleanly to the new `Vulkan` tab and Linux verification status cards. `STR_TAB_VK` is inserted adjacent to the existing `STR_TAB_GL`, with the matching row added at the same position in the per-language string table in `bcn_i18n.cpp` (enum order and table order must stay in sync), plus GL/VK probe-card strings in all five languages.

---

### 3. Key Product Decisions & Trade-Offs

- **Dynamic Symbol Loading vs. Import Libraries**:
  - *Chosen Approach*: Load `vulkan-1.dll` / `libvulkan.so.1` via `LoadLibraryA` / `dlopen` and resolve OpenGL/WGL/GLX entrypoints via `wglGetProcAddress` / `glXGetProcAddressARB` at runtime. Bootstrap sequence for Vulkan is explicit: dlopen loader → `vkGetInstanceProcAddr` → `vkCreateInstance` (no layers, no extensions by default) → `vkEnumeratePhysicalDevices` → device/feature queries for the probe. For ABI definitions, **vendor a trimmed copy of the official Vulkan headers into the repo** (single `vulkan_core.h`-derived header, still zero SDK/build dependency) instead of hand-writing ABI-exact structs.
  - *Per-platform linking clarification*: Windows GL loads `opengl32.dll` dynamically (always present) and resolves core-profile entrypoints via `wglGetProcAddress`. Linux GL may keep linking `-lGL` exactly as today (the Linux binary already does); only Vulkan is dlopen'd there. The "zero new build-time packages" goal is preserved either way.
  - *Why*: Eliminates Vulkan SDK and extra dev-package dependencies from CI and MinGW cross-compilers, and guarantees executables still launch gracefully on systems without Vulkan drivers (reporting `device_unavailable` instead of failing OS DLL loading). Vendored headers remove the hand-written-ABI mismatch risk while keeping the same build properties.
  - *Alternatives Considered*: Linking against LunarG Vulkan SDK (`-lvulkan-1` / `libvulkan-dev`); rejected per user preference to keep builds lightweight. Hand-written minimal structs; rejected after review due to ABI drift risk.

- **Precompiled Embeddable SPIR-V Words vs. Runtime Shader Compiler**:
  - *Chosen Approach*: Ship verified, deterministic SPIR-V binary `uint32_t` arrays directly in shared C++ headers for both 3D scene rendering (shadow pass + PBR cube/courtyard passes), BCn verification passes (`Texture2D`, `Texture2DArray`, `Texture3D`, compute copy/clear), and PanProbe pipeline tests (incl. GS layered output and quad tessellation), using raw vertex/uniform/combined-image-sampler bindings compatible with Vulkan 1.0+ baseline hardware. **Generation process (new, required):** GLSL sources for every embedded module live in the repo (e.g. `native/shaders/vk/`), a regeneration script/tool compiles them to the header arrays with `glslangValidator` **once, on a developer machine**, and each generated header carries a provenance comment (source file + generator version). Editing a shader without regenerating is a review error; the host test validates magic/bound/structural sanity of the embedded words.
  - *Why*: Zero runtime dependency on `glslang` or `dxc`, instant PSO creation, and identical shader bytecode across Windows and Linux.
  - *Alternatives Considered*: Bundling `shaderc` or calling external `glslc` at build/runtime; rejected due to binary size bloat and CI toolchain overhead.

- **Shared Cross-Platform Renderer & Verifier Core**:
  - *Chosen Approach*: Abstract only window/surface creation (`Win32 HWND + WGL / VkWin32Surface` vs. `X11 Window + GLX / VkXlibSurface`) behind thin platform adapters while sharing all OpenGL rendering/verification logic and all Vulkan rendering/verification/PanProbe logic across both OS targets. Clarification of what is actually shared today: scene **data** (geometry, materials, camera, telemetry in `bcn_scene.hpp`) and the **verification core** (`VerificationCases`, `CaseThreshold`, mip-chain building, PNG writer, result rows) are shared; each API's scene **renderer** is a separate implementation (true for DX9/DX11/DX12 today, and the new GL/Vulkan scene renderers follow the same pattern — hence the staged milestones).
  - *Why*: Guarantees identical shader pipelines, identical test cases, and single-point bug fixes across Windows and Linux.

- **Offscreen Execution for Headless CLI Verification**:
  - *Chosen Approach*: Allow Vulkan and OpenGL verification suites to run cleanly without mapping visible windows when invoked via `--verify` CLI flags (Vulkan operates fully headless via `VkDevice` + offscreen render-target/staging `VkImage` — no surface at all; OpenGL on Windows uses a hidden/unmapped 1x1 dummy WGL window, on Linux uses **EGL surfaceless via dlopen'd `libEGL` as the primary verify path**, falling back to GLX pbuffer/unmapped window when an X display exists, and cleanly emitting `device_unavailable` if neither is available). The Linux app must parse `--verify` **before** opening the X display (today `main()` opens the display first and exits without one).
  - *Why*: Enables automated CI/terminal verification scripts (`--verify --api=vk`, `--verify --api=all`) without flashing windows on screen, and exercises the GL verify path in headless CI instead of always degrading to `device_unavailable`.

---

### 4. Technical Architecture & Data Strategy

- **Architecture & Component Diagram**:

```text
+-----------------------------------------------------------------------+
|                Unified CLI Parser & Suite Orchestrator                |
|   Options: --api=dx9|dx11|dx12|gl|vk|all, --verify, --sim=panprobe    |
|   Suite Aggregator -> Unified Suite Report & Multi-API ZIP Bundle     |
+-------------------------------+---------------------------------------+
                                |
        +-----------------------+-----------------------+
        v                       v                       v
+---------------+    +---------------------+    +--------------------+
| Direct3D 9/   |    | Pure OpenGL Engine  |    | Pure Vulkan Engine |
| 11 / 12 (Win) |    |   (--api=gl)        |    |   (--api=vk)       |
+---------------+    +----------+----------+    +---------+----------+
                                |                         |
                 +--------------+----+               +----+--------------+
                 |  WGL   |   GLX/EGL |             |  Win32  |  X11    |
                 | (Win)  | (Linux)   |             | Surface | Surface |
                 +--------+----------+               +---------+---------+
                 |  Shared GL Core   |               | Shared VK Core    |
                 |  - Extension Probe|               | - Dynamic Loader  |
                 |  - S3TC/RGTC/BPTC |               | - Precompiled SPV |
                 |  - PanProbe GL    |               | - BCn/3D/PanProbe |
                 |  - 3D Scene (GLSL)|               |   & CustomBorder  |
                 +--------+----------+               +---------+---------+
                          |                                    |
                          +----------------+-------------------+
                                           v
              +---------------------------------------------------+
              |      Shared Pure-C++ Benchmark & Verify Core      |
              |  - Procedural Assets, Mesh/Courtyard Scene Data   |
              |  - Software BC1..BC7 Codec & Delta/Threshold Math |
              |  - PanProbe Reference Builders & PNG Diff Writer  |
              |  - Progress Tracker, i18n (5 Lang), Result/Caps   |
              +---------------------------------------------------+
```

- **Data Model & State**:
  - **Graphics API Enum Extension**: `API_DX9`, `API_DX11`, `API_DX12`, `API_GL`, `API_VK` (`API_COUNT = 5`). Unified helpers (`ApiTag`, `ApiDisplayName`, `VariantResultFilename`, `VariantReportFilename`, `VariantCapsFilename`) map `"GL"`/`"OpenGL"` and `"VK"`/`"Vulkan"` seamlessly without breaking existing DX9/DX11/DX12 filenames or schema.
  - **Mandatory helper audit (new):** `ApiTag`/`ApiDisplayName` currently fall through to `"DX11"`/`"Direct3D 11"` for unknown values, and `EstimateVerificationTotals` treats its final `else` as DX11 counts. Before/with the enum extension, every switch and ternary on `GraphicsApi` must be audited and given explicit GL/VK arms — otherwise GL/VK runs are silently mislabeled as DX11 in subprocess commands, filenames, and progress totals. Audit list: `ApiTag`, `ApiDisplayName`, `EstimateVerificationTotals` (both full and filtered branches), subprocess API list construction in `RunUnifiedAllApis`, unified-report section-title mapping (`dx9→DXVK-DX9` etc. gains `gl→Native-GL`, `vk→Native-VK`), device-unavailable emitters, and GUI tab state handling.
  - **Per-API Progress & Suite Aggregation**: `EstimateVerificationTotals` and `ParseApiResultText` classify `GL` -> `Native-GL` and `VK` -> `Native-VK` entries cleanly in Unified Suite Reports, tracking `pass`, `fail`, `skipped`, `required_skipped`, `not_run`, `uploads`, and `PanProbe  : ...` informational timing digests (`ms`).
  - **Linux build restructuring (new, required):** the Linux binary today compiles only `BCnBenchLinux.cpp` + `bcn_i18n.cpp`. The unified aggregator, zip bundling, result/progress modules must be linked into the Linux build (CI compile line extended accordingly) for `--api=all` aggregation and bundle output on Linux; the Linux orchestrator spawns itself as a subprocess per API (fork/exec) for crash isolation, mirroring Windows.

- **Test Suite Breakdown (OpenGL & Vulkan)**:
  - **Capability & Extension Probe (`--verify`)**:
    - *Vulkan*: `apiVersion`, physical device name/vendor/driver properties, `samplerMirrorClampToEdge`, `shaderDrawParameters`, `EXT_custom_border_color`, `samplerAnisotropy`, `geometryShader`, `tessellationShader`, `pipelineStatisticsQuery`, `textureCompressionBC` support + per-format `VkFormatProperties` (`BC1`..`BC7`).
    - *OpenGL*: GL/GLSL version, renderer/vendor, `GL_EXT_texture_compression_s3tc`, `GL_ARB_texture_compression_rgtc`, `GL_ARB_texture_compression_bptc`, `GL_EXT_texture_filter_anisotropic`, `GL_ARB_tessellation_shader`, `GL_ARB_geometry_shader4` / Core 3.2+ GS, `GL_ARB_draw_elements_base_vertex`, `GL_ARB_base_instance`.
  - **Core BC1–BC7 Texture Verification**:
    - Standard `BC1`..`BC7` UNORM/sRGB/SNORM/HDR (`BC6H_UF16`/`SF16` on Vulkan & OpenGL BPTC float when supported), odd non-4px dimensions, 9-level mip chains, 2-layer arrays, 3D textures, `2048x2048` memory stress, plus PNG readback pair dumps on failure (`BCnBench_Dumps/`).
    - *Per-backend format gating (specified):* a case runs (and can FAIL) only when the backend caps actually support that format/view combination (Vulkan: `VkFormatProperties` optimal features for the exact format; OpenGL: the corresponding compressed internal format is sized/accepted). Unsupported combinations are informational skips with the reason recorded — never FAILs — mirroring the capability-gating policy of the D3D PanProbe suite.
  - **PanProbe Driver Stress Suite (`--full` / `--verify` / `--sim=panprobe`, excluded in `--quick`)**:
    - *Vulkan (`vk_panprobe_*`)*: `draw_params` (vertexOffset / firstIndex / firstInstance / negative vertexOffset), `strip_restart` (16-bit `0xFFFF` & 32-bit `0xFFFFFFFF` `primitiveRestartEnable`), `border_color` (`VK_EXT_custom_border_color` custom RGBA vs white + fallback skip gate), `gs_layers_queries` (4-layer `ImageView` + GS `Layer` + `PIPELINE_STATISTICS`), `large_draw` (`UINT32` 65K+ index draw), `tess_perf` (quad `fractional_even` Low/High), and `bc_perf` (7-mip cold/warm burst).
    - *OpenGL (`gl_panprobe_*`)*: `draw_params` (`BaseVertex` / `BaseInstance`), `strip_restart` (`GL_PRIMITIVE_RESTART` 16/32-bit), `border_color` (`GL_CLAMP_TO_BORDER` custom vs white), `gs_layers_queries` (layered FBO `gl_Layer` + `GL_PRIMITIVES_GENERATED` query), `large_draw` (`GL_UNSIGNED_INT` 65K+ index draw), `tess_perf` (GL 4.0 `GL_PATCHES` Low/High), and `bc_perf` (7-mip cold/warm burst).
  - **3D Benchmark Scene (`Cube` & `Temple Courtyard`)** — *staged last (milestones 3–4); data/camera/telemetry shared via `bcn_scene.hpp`, renderer implemented per backend:*
    - Full parity with existing Direct3D backends: multi-resolution BCn texture encoding (`256`, `512`, `1024`), shadow map pass (`1024x1024` PCF), PBR normal-mapped lighting + point/sun lights + fog, animated camera loop with seam detection, per-format FPS/P1%/frametime telemetry, and camera checksum verification.

- **Testing & Verification Plan**:
  - Host C++ unit tests (`-std=c++17 -O2 -Wall -Wextra -Werror`) covering option parsing (`--api=vk`, `--api=gl`, `--api=vulkan`, `--api=opengl`, `--api=all`, invalid tokens still error), SPIR-V header magic/bound validation & structural checks, `device_unavailable` offline schema emitters for Vulkan and OpenGL, Unified Suite Report parsing across all 5 APIs, `EstimateVerificationTotals` per-API totals (including the former DX11 fallthrough branches), and i18n completeness for the new tab/probe strings in all five languages (existing i18n test extended, not cursory).
  - Continuous compilation verification on both Windows cross-build targets (`x64` & `x32` MinGW-w64) and Linux `x64` (`g++ -std=c++17 ... -lX11 -lGL -ldl -lpthread`, plus the newly linked aggregator/result/progress sources). New host test binaries are registered in `.github/workflows/build-native.yml` alongside the existing fifteen.
  - New host-test assertions enumerated: API token parsing for `gl`/`vk` aliases and their subprocess forwarding; estimator totals for `API_GL`/`API_VK` in full and filtered modes; unified-report section classification `Native-GL`/`Native-VK`; device-unavailable emitter rows for both new backends; embedded SPIR-V header sanity (magic, bound vs. max ID heuristic, word-count parity).
