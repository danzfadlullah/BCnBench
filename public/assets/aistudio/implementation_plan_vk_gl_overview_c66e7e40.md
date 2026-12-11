# Pure Vulkan & Pure OpenGL Benchmark & Verification Suites

> Revised: 2026-12-11 (review against BCnBench HEAD `40dbd02` + default Overview panel request folded in).
> Review revisions integrated (2026-12-11, second pass):
> 1. Dedicated **Overview** panel (`Vulkan Info` + `OpenGL Info`) shown **by default on application startup**, visually and functionally separated from the per-API test/benchmark panels on both Windows and Linux.
> 2. Existing Linux OpenGL/GLX app (`native/linux/BCnBenchLinux.cpp`) is extended with headless `--verify`, EGL surfaceless verify path, and `--api=all` subprocess isolation rather than rebuilt from scratch; Windows GL (WGL) is new.
> 3. Exhaustive audit of `GraphicsApi` helper fallthroughs (`ApiTag`, `ApiDisplayName`, `EstimateVerificationTotals`), vendored trimmed official Vulkan header, documented GLSL-to-SPIR-V generation pipeline with provenance metadata, Linux build restructuring to link shared suite modules, per-backend format capability gating, and four-stage milestone delivery.
> 4. Startup-probe threading specified (Vulkan probe synchronous/cheap; Windows GL probe on a dedicated worker thread owning its hidden window, with timeout-to-unavailable-card; Linux GL probe reuses the GLX context the app already creates at startup). Probe results are cached in `ApiCapabilities.probed` and reused by later verify runs instead of re-probing.
> 5. Milestone 2 split into 2a (Windows GL verify + Windows Overview) and 2b (Linux EGL verify path + Linux Overview on the custom X11 canvas) — the Linux Overview is the riskiest UI chunk and gets its own step.
> 6. Copy-info button: Windows reuses the existing clipboard code path; Linux X11 clipboard (selection ownership) is a separate subtask (Windows-only copy in v1, Linux button copies to a text file until the selection owner lands).
> 7. GUI state audit made explicit (tab-switch function and per-tab widget lists on Windows; coexistence with the existing always-created GLX render child window and launcher/benchmark states on Linux).
> 8. i18n insertion points fixed: `STR_TAB_OVERVIEW`/`STR_TAB_VK` are **appended after `STR_TAB_GL`** (enum and string-table order stay in sync; visual tab order is controlled by button creation order, not enum order), following the table's existing `\x…`-escaped encoding style so the strict i18n completeness/ASCII tests keep passing.
> 9. New backend headers follow the existing pattern: `bcn_vk.hpp` / `bcn_gl.hpp` beside `bcn_dx9.hpp` / `bcn_dx12.hpp`, with `ProbeCapabilitiesVk` / `ProbeCapabilitiesGl` beside `ProbeCapabilitiesDx9` / `ProbeCapabilitiesDx12`.

Extend BCnBench with native, D3D-free **Vulkan** and **OpenGL** backends on both **Windows** and **Linux**, add a standalone **Overview** panel displaying live **Vulkan Info** and **OpenGL Info** as the default landing view when the app launches, and deliver the full interactive 3D benchmark scene (`Cube` and `Temple Courtyard`) alongside complete hardware capability probing, BC1–BC7 texture verification, and PanProbe driver conformance tests integrated into `--api=all`, `--api=vk`, and `--api=gl`.

---

### User Review & Critical Decisions

> [!IMPORTANT]
> All foundational platform, scope, startup UI, activation, and toolchain decisions below were confirmed and govern the design.

- **Default Landing Panel (Overview)**: Opening the GUI application on either **Windows** or **Linux** lands by default on a dedicated **Overview** panel (separate from the `DX9`, `DX11`, `DX12`, `OpenGL`, and `Vulkan` action/test panels) displaying structured **Vulkan Info** and **OpenGL Info** hardware/driver/capability cards.
- **Target Platforms**: **Windows and Linux** (`BCnBench` Win32 `.exe` x64/x32 and `BCnBench_linux_x64` X11 binary).
- **Test Coverage**: **Full 3D Benchmark Scene + Complete Verification Suite** — includes live `Cube` / `Temple Courtyard` 3D rendering across `RGBA8`, `BC1`, `BC3`, `BC5`, and `BC7`, full BC1–BC7 GPU readback verification with PNG failure dumps, hardware capability reports, and adapted PanProbe driver stress tests. (Delivered in staged milestones — see "Delivery Staging" below; the full-parity end state is unchanged.)
- **Suite Activation**: Included automatically inside `--api=all` (Run All) and selectable individually via `--api=vk` (or `--api=vulkan`) and `--api=gl` (or `--api=opengl`), plus dedicated tabs/switchers in both GUI launchers. CLI `--verify` invocations bypass GUI startup and execute headlessly.
- **Dependency Strategy**: **Dynamic Runtime API Loading + Precompiled SPIR-V** — zero Vulkan SDK, zero `shaderc`/`glslc`, and zero new build-time packages required on Windows MinGW or Linux CI. Windows loads `vulkan-1.dll`/`opengl32.dll` dynamically; Linux Vulkan loads `libvulkan.so.1` dynamically, while Linux GL may keep linking `-lGL` as it does today (and `dlopen` `libEGL` for headless verification).

---

### 1. Overview & Core Concept

- **What It Does**: Adds first-class native **OpenGL** (WGL on Windows, GLX/EGL on Linux) and **Vulkan** (`vulkan-1.dll` on Windows, `libvulkan.so.1` on Linux) engines completely outside Direct3D translation layers, anchored by a startup **Overview** diagnostic panel summarizing both native APIs immediately on launch before users jump into per-API verification, `--api=all` unified suite runs, or 3D benchmarks.
- **Existing starting points (verified against HEAD `40dbd02`)**:
  - **Linux GL already exists.** `native/linux/BCnBenchLinux.cpp` is a GLX application built by the CI job "Linux (x64 OpenGL/GLX)". Linux work therefore *extends* this app: parsing CLI flags before opening any X display, headless `--verify` mode (EGL surfaceless primary, GLX fallback), GL BC verification, GL PanProbe tests, and adding the default Overview + Vulkan panel views alongside OpenGL. Windows GL (WGL) is new.
  - **Scene data is already shared.** `bcn_scene.hpp` is platform-neutral (courtyard geometry, seeded materials, camera spline, telemetry; zero platform headers). Rendering loops are duplicated per API today, so GL and Vulkan 3D scene renderers are clean backend implementations on top of the shared scene data.
  - **Capability probe scaffolding already exists.** `ApiCapabilities` (`bcn_bench_verify.hpp`) carries `probed`/`available`, GPU/driver strings, vendor/device IDs, per-format support flags, and a `capsClipboardReport`; `ProbeCapabilitiesDx9/Dx12` and `ProbeDx11CapabilitiesFromDevice` follow the same shape. New `bcn_vk.hpp`/`bcn_gl.hpp` headers add `ProbeCapabilitiesVk`/`ProbeCapabilitiesGl` in the same pattern, and Overview metadata extends this struct rather than introducing a parallel one.
  - **String `STR_TAB_GL` already exists** in `bcn_i18n.hpp`/`bcn_i18n.cpp` (all five languages). We add `STR_TAB_OVERVIEW`, `STR_TAB_VK`, and Overview-panel card labels (`Vulkan Info`, `OpenGL Info`, driver/extension summary labels) across all five languages in lockstep, appended after `STR_TAB_GL` in both enum and table.
  - **Windows clipboard code already exists** (`SetClipboardData` in `BCnBench.cpp`), so the Overview copy action reuses it on Windows. Linux has no clipboard code today (X11 selection ownership is new subtask work).
- **Target Audience / Persona**: GPU driver developers, Android/Winlator emulator testers, Linux gamers, and hardware reviewers comparing native Vulkan/OpenGL capabilities and results directly against D3D9/D3D11/D3D12 translation layers from one unified tool.
- **Key Value**: Immediate launch visibility into Vulkan ICD & OpenGL capabilities on a clean Overview panel, paired with pixel-exact BC1–BC7 + PanProbe readbacks, PNG diff dumps, 3D FPS telemetry, and a combined Suite Report across all five APIs (`DX9`, `DX11`, `DX12`, `OpenGL`, `Vulkan`).

### Delivery Staging

The end state above is delivered in independently testable milestones:

1. **Vulkan verify + PanProbe (headless) + Vulkan Info probe** — dynamic loader, vendored trimmed Vulkan header, capability probe (feeding both CLI Caps and Overview card), BC1–BC7 verification, `vk_panprobe_*`; no surface/swapchain.
2. **OpenGL verify + PanProbe + Default Overview Panel (Windows)** — Windows WGL hidden-window context, GL capability probe + BC1–BC7 verification + `gl_panprobe_*`, and the standalone **Overview** panel (`Vulkan Info` + `OpenGL Info`) active by default on startup in the Windows launcher alongside tab switching.
3. **Linux EGL verify path + Linux Overview panel** — EGL surfaceless headless verify in the extended Linux app, plus the Overview panel on the custom X11 canvas (separate step: manual card layout, RTL mirroring, redraw-on-probe-complete).
4. **Vulkan 3D scene** — window/surface/swapchain on Win32 + X11, Cube/Courtyard renderer on shared `bcn_scene.hpp` data.
5. **Windows GL 3D scene** — WGL windowed renderer aligned with Linux GL scene logic.

---

### 2. User Experience & Visual Design

- **Key User Flows**:
  1. **Startup Default View — Standalone Overview Panel (`Vulkan Info` + `OpenGL Info`)**:
     - *Windows Launcher (Classic Light Theme)*: Top bar displays six navigation tabs (`Overview`, `Direct3D 9`, `Direct3D 11`, `Direct3D 12`, `OpenGL`, `Vulkan`), the `Run All` button, and the language dropdown. On launch, **`Overview` is selected by default** with the blue 3px active underline, while all per-API verification/3D benchmark widgets stay cleanly hidden so the Overview panel remains focused and clutter-free.
       - **Left Card — Vulkan Info**: Availability status banner, Physical Device / GPU Name, Vendor/Device ID (`0xXXXX:0xXXXX`), Vulkan API Version (`e.g. 1.3.xxx`), Driver Name & Driver Info/Version, Key Capabilities (`VK_EXT_custom_border_color`, `geometryShader`, `tessellationShader`, `samplerAnisotropy`, `pipelineStatisticsQuery`), and BC1–BC7 hardware support badges (`BC1/2/3`, `BC4/5`, `BC6H`, `BC7`). If `vulkan-1.dll` or no ICD is present, displays a clear non-fatal unavailable diagnostic card.
       - **Right Card — OpenGL Info**: Availability status banner, GL Vendor & Renderer Name, OpenGL Core/Compat Version, GLSL Version, Max Anisotropy, Key Capabilities (`BaseVertex/BaseInstance`, `Tessellation`, `Geometry Shader`, `Primitive Restart`), and compressed format extension badges (`EXT_texture_compression_s3tc`, `ARB_texture_compression_rgtc`, `ARB_texture_compression_bptc`).
       - Includes a clean `"Copy Vulkan & OpenGL Info"` action button on the Overview footer (plus bottom status summary) without mixing in per-API test tables or 3D benchmark dropdowns. Windows implementation reuses the existing clipboard code path.
     - *Linux Console Launcher (Concept B Dark Split Diagnostic Console)*: Top/sidebar navigation adds a clear `[Overview] [OpenGL] [Vulkan]` panel switcher and starts on **`Overview`** by default, rendering the same two side-by-side **Vulkan Info** and **OpenGL Info** cards in the right diagnostic workspace (with RTL layout support when Arabic is active). Selecting `OpenGL` or `Vulkan` opens that API's dedicated verification/benchmark panel. The Overview must coexist with the existing always-created GLX render child window (`glWin`): cards draw on the main-window canvas while `glWin` stays hidden until the benchmark state is entered (existing launcher/benchmark state handling is audited as part of this step). The Linux copy button initially writes the info text to a file; native X11 clipboard (selection ownership with `SelectionRequest` handling in the event loop) is a separate follow-up subtask.
  2. **Per-API Verification & `Run All` Flow**:
     - Clicking `Direct3D 9`, `Direct3D 11`, `Direct3D 12`, `OpenGL`, or `Vulkan` transitions from `Overview` to that API's two-card workspace (`Card A: Verification` + `Card B: 3D Benchmark`); clicking `Overview` switches back cleanly. `activeApi` keeps its existing default (`API_DX11`) independently of the view state, so Run All and keyboard flows are unaffected while in Overview.
     - *CLI*: `--api=vk --verify` or `--api=gl --verify` parses options **before** creating any GUI window and runs headlessly (supporting `--quick`, `--full`, `--sim=panprobe`, `--dump-png`, `--no-dump-png`). `--api=all` on Windows spawns `DX9 -> DX11 -> DX12 -> GL -> VK` sequentially in isolated subprocesses and writes one Unified Suite Report + ZIP bundle; `--api=all` on Linux spawns `GL -> VK` sequentially in isolated `fork/exec` subprocesses of the same binary and produces the Linux Unified Suite Report + ZIP bundle.
     - *GUI Progress*: Live animated banner, spinner, stall alert (`>= 12s`), per-format `BC1`..`BC7` status badges, and collapsible 6-column technical matrix.
  3. **3D Benchmark Flow**:
     - On `OpenGL` or `Vulkan` tabs, clicking `Run 3D Benchmark` hides the launcher UI, attaches the render surface (`HWND` on Windows, `glWin`/Vulkan sub-window on Linux), steps through `RGBA8 -> BC1 -> BC3 -> BC5 -> BC7` passes for `Cube` or `Temple Courtyard`, shows live FPS/1% low/frametime HUD metrics, and returns telemetry to Card B.

- **Visual Identity & Localization**:
  - Windows preserves the Classic Light palette (`#F8FAFC` background, `#FFFFFF` cards, `#CBD5E1` 1px borders, `#0284C7` active tab underline); Linux preserves the Dark Split Diagnostic Console palette (`#0B0E14` canvas, `#111621` sidebar, `#0D1119` cards, `#222938` borders, `#38BDF8`/`#10B981` accents).
  - Extends all 5 UI languages (`EN`, `ID`, `RU`, `ZH`, `AR` with RTL mirroring) in lockstep between the `StringId` enum and string table (`STR_TAB_OVERVIEW`, `STR_TAB_VK`, and Overview Info card labels), plus manual RTL support in the Linux custom X11 canvas. Insertion rule: new tab strings are appended after `STR_TAB_GL` in both enum and table (visual tab order is set by button creation order, not enum order); string text follows the table's existing `\x…`-escaped UTF-8 style so the strict i18n completeness/ASCII host tests keep passing. Roughly a dozen new label strings × five languages.

---

### 3. Key Product Decisions & Trade-Offs

- **Dedicated Non-Blocking Startup Probe for Overview**:
  - *Chosen Approach*: Probe both OpenGL and Vulkan capabilities at startup using lightweight headless queries without mapping visible swapchain/benchmark windows. Threading is specified per API: the Vulkan probe (loader + instance + device/format enumeration) is cheap and runs synchronously before first paint. The Windows OpenGL probe creates its hidden window + WGL context on a **dedicated worker thread that owns the window** (message pump on that thread), posts results back via `WM_APP`, and is bounded by a timeout that degrades to the unavailable card instead of hanging startup; the context/window are destroyed when the probe finishes (verify runs create their own hidden context later, or reuse the cached results — see below). On Linux the GL probe reuses the GLX context the app already creates during startup — no extra context.
  - *Probe caching:* results are stored in `ApiCapabilities` (`probed = true`) and reused by subsequent verify runs in the same session instead of re-probing; a fresh probe happens per process launch. The Vulkan instance used for probing is destroyed after the probe (verify creates its own device session).
  - *Why*: Users immediately see accurate Vulkan Info and OpenGL Info when the Overview panel opens on launch, without blocking the window message pump or triggering D3D driver init unless D3D tabs/runs are opened.
  - *Alternatives Considered*: Lazy-probing Vulkan/OpenGL only when clicking their tabs; rejected because Overview must display live Vulkan Info and OpenGL Info immediately on launch.

- **Dynamic Symbol Loading + Vendored Trimmed Vulkan Header**:
  - *Chosen Approach*: Load `vulkan-1.dll` / `libvulkan.so.1` via `LoadLibraryA` / `dlopen` (`vkGetInstanceProcAddr` -> `vkCreateInstance` -> `vkEnumeratePhysicalDevices` -> property/feature/format queries) using a **vendored, trimmed copy of the official Khronos `vulkan_core.h`-derived definitions** inside the repo. Windows GL loads `opengl32.dll` + `wglGetProcAddress` dynamically; Linux GL retains `-lGL` for GLX rendering and uses `dlopen("libEGL.so.1")` for headless verification.
  - *Why*: Eliminates Vulkan SDK and extra dev packages in MinGW and Linux CI while avoiding brittle hand-written ABI structs, and lets systems without Vulkan ICDs still launch and show clean unavailable diagnostics.
  - *Alternatives Considered*: Linking `-lvulkan-1` / `libvulkan-dev` (adds CI SDK dependency) or hand-writing ABI structs (ABI drift risk).

- **Precompiled SPIR-V Words with Source & Regeneration Provenance**:
  - *Chosen Approach*: Embed precompiled SPIR-V `uint32_t[]` word arrays in shared headers alongside their canonical GLSL shader sources (`native/shaders/vk/`) and a documented developer regeneration script (`glslangValidator`), each header stamped with source filename and generator provenance comments, plus host tests validating SPIR-V magic (`0x07230203`), version, bound, and instruction stream integrity.
  - *Why*: Zero runtime/CI compiler dependencies while keeping every embedded shader auditable and deterministically reproducible.
  - *Alternatives Considered*: Bundling `shaderc` or requiring `glslang` in CI builds; rejected to keep builds fast and self-contained.

- **Headless CLI Isolation & Unified Offscreen Contexts**:
  - *Chosen Approach*: Parse CLI options before any GUI/X11 window initialization. Vulkan `--verify` runs purely headless via `VkDevice` + offscreen render-target/staging images; OpenGL `--verify` uses a hidden 1x1 WGL window on Windows and EGL surfaceless (`libEGL` via `dlopen`, falling back to GLX Pbuffer if X11 is open) on Linux. Linux `--api=all` executes `OpenGL` and `Vulkan` in isolated child subprocesses (`fork`/`exec`), mirroring Windows crash isolation.
  - *Why*: Ensures terminal/CI runs never open stray windows or lose earlier API results if a Vulkan ICD crashes mid-suite.

---

### 4. Technical Architecture & Data Strategy

- **Architecture & Component Diagram**:

```text
+-----------------------------------------------------------------------+
|                Unified CLI Parser & Suite Orchestrator                |
|   Options: --api=dx9|dx11|dx12|gl|vk|all, --verify, --sim=panprobe    |
|   Windows Subprocess Suite & Linux fork/exec Suite -> Report + ZIP    |
+-----------------------------------+-----------------------------------+
                                    |
        +---------------------------+---------------------------+
        v                           v                           v
+---------------+    +---------------------------+    +------------------+
|  GUI Launchers|    |     Pure OpenGL Engine    |    | Pure Vulkan Eng. |
|  (Win & Linux)|    |         (--api=gl)        |    |    (--api=vk)    |
|               |    +-------------+-------------+    +--------+---------+
| * Default:    |                  |                           |
|   [Overview]  |         +--------+--------+         +--------+--------+
|   -Vulkan Info|         |  WGL   | GLX/EGL|         |  Win32 |   X11  |
|   -OpenGL Info|         | (Win)  | (Linux)|         | Surface| Surface|
| * Separate:   |         +--------+--------+         +--------+--------+
|   DX9/11/12/  |         |  Shared GL Core |         | Shared VK Core  |
|   OpenGL/     |         |  - Cap Probe    |         | - Vendored Hdr  |
|   Vulkan Tabs |         |  - BCn Verify   |         | - Dynamic Loader|
+-------+-------+         |  - PanProbe GL  |         | - Precomp. SPV  |
        |                 |  - 3D Scene     |         | - BCn/PanProbe/ |
        |                 +--------+--------+         |   3D Scene      |
        |                          |                  +--------+--------+
        |                          +------------+--------------+
        v                                       v
+-----------------------------------------------------------------------+
|             Shared Pure-C++ Benchmark & Verification Core             |
|  - GraphicsApi Enum (DX9, DX11, DX12, GL, VK) & Audited Helper Map    |
|  - bcn_scene.hpp Data, Software BC1..BC7 Codec, Thresholds & PNG Diff |
|  - PanProbe Ref Builders, Progress Tracker, i18n (5 Lang), Aggregator |
+-----------------------------------------------------------------------+
```

- **Data Model & Mandatory Helper Audit**:
  - **UI Panel State Separation**: Desktop GUI state separates active view (`VIEW_OVERVIEW`, `VIEW_API`) from `activeApi` (`API_DX9..API_VK`), initializing in `VIEW_OVERVIEW` by default on launch (`activeApi` keeps its existing `API_DX11` default). Switching to any API tab enters `VIEW_API` for that API; clicking `Overview` switches back to `VIEW_OVERVIEW` without destroying cached probe summaries or verification results. Audit list for the GUI state work: the Windows tab-switch function and per-tab widget visibility lists (`launcherCtrls`/`benchCtrls` grouping in `BCnBench.cpp`), and on Linux the coexistence of the Overview canvas with the always-created `glWin` render child window plus the existing launcher/benchmark state handling in `BCnBenchLinux.cpp`.
  - **Extended Capability Metadata**: `ApiCapabilities` retains existing BCn fields and gains structured Overview metadata (Vulkan API version string, ICD driver name/info, Vulkan feature flags for custom border/GS/tess/aniso/pipeline stats; OpenGL vendor/renderer/version, GLSL version, max anisotropy, base-vertex/base-instance/tess/GS/restart flags) populated cleanly during initial probe and reused by both the Overview Info cards and Caps text dumps. New backend headers `bcn_vk.hpp` / `bcn_gl.hpp` expose `ProbeCapabilitiesVk` / `ProbeCapabilitiesGl` beside the existing `ProbeCapabilitiesDx9` / `ProbeCapabilitiesDx12` / `ProbeDx11CapabilitiesFromDevice`.
  - **Exhaustive `GraphicsApi` Audit**: Extend `GraphicsApi` with `API_GL` and `API_VK` (`API_COUNT = 5`) and explicitly update every switch/branch that previously defaulted unknown values to DX11: `ApiTag` (`"GL"`, `"VK"`), `ApiDisplayName` (`"OpenGL"`, `"Vulkan"`), `VariantResultFilename` / `VariantReportFilename` / `VariantCapsFilename`, `EstimateVerificationTotals` (both full and filtered paths), `RunUnifiedAllApis` API iteration, `ParseApiResultText` section mapping (`gl -> Native-GL`, `vk -> Native-VK`), `Append*DeviceUnavailableRows`, and GUI tab/toolbar handlers.
  - **Linux Build Integration**: Extend Linux compilation in build scripts and CI to link the shared result, unified report, ZIP bundle, options/progress helpers, and shared GL/VK verifier/scene units alongside `-lX11 -lGL -ldl -lpthread`.

- **Test Suite Breakdown (OpenGL & Vulkan)**:
  - **Capability & Extension Probes (`Overview` + `--verify`)**:
    - *Vulkan*: `apiVersion`, device name/vendor/ID, driver properties (`VK_KHR_driver_properties`), `samplerMirrorClampToEdge`, `shaderDrawParameters`, `VK_EXT_custom_border_color`, `samplerAnisotropy`, `geometryShader`, `tessellationShader`, `pipelineStatisticsQuery`, `textureCompressionBC`, and `VkFormatProperties` per BC1–BC7 format.
    - *OpenGL*: vendor, renderer, GL/GLSL versions, `GL_EXT_texture_compression_s3tc`, `GL_ARB_texture_compression_rgtc`, `GL_ARB_texture_compression_bptc`, `GL_EXT_texture_filter_anisotropic`, `GL_ARB_tessellation_shader`, `GL_ARB_geometry_shader4` / Core GS, `GL_ARB_draw_elements_base_vertex`, `GL_ARB_base_instance`.
  - **Core BC1–BC7 Texture Verification (Capability-Gated)**:
    - Standard `BC1`..`BC7` UNORM/sRGB/SNORM/HDR (`BC6H` when backend supports it), odd non-4px sizes, 9-level mip chain, 2-layer array, 3D volume, `2048x2048`, plus PNG fail-pair dumps (`BCnBench_Dumps/`). Unsupported format/view combinations skip cleanly as informational skips with exact reason codes — never false FAILs.
  - **PanProbe Conformance Tests (`--full` / `--verify` / `--sim=panprobe`, excluded in `--quick`)**:
    - *Vulkan (`vk_panprobe_*`)*: `draw_params` (`vertexOffset` +/-, `firstIndex`, `firstInstance`), `strip_restart` (16-bit `0xFFFF` & 32-bit `0xFFFFFFFF`), `border_color` (`VK_EXT_custom_border_color` vs opaque white + fallback skip gate), `gs_layers_queries` (4-layer `ImageView` + GS `Layer` + `PIPELINE_STATISTICS`), `large_draw` (`UINT32` 65K+ index draw), `tess_perf` (quad `fractional_even` Low/High), and `bc_perf` (7-mip cold/warm burst).
    - *OpenGL (`gl_panprobe_*`)*: `draw_params` (`BaseVertex` / `BaseInstance`), `strip_restart` (`GL_PRIMITIVE_RESTART` 16/32-bit), `border_color` (`GL_CLAMP_TO_BORDER` custom vs white), `gs_layers_queries` (layered FBO `gl_Layer` + `GL_PRIMITIVES_GENERATED`), `large_draw` (`GL_UNSIGNED_INT` 65K+ index draw), `tess_perf` (`GL_PATCHES` quad Low/High), and `bc_perf` (7-mip cold/warm burst).
  - **3D Benchmark Scene (`Cube` & `Temple Courtyard`)**:
    - Full parity across `RGBA8`, `BC1`, `BC3`, `BC5`, `BC7` using shared `bcn_scene.hpp` geometry, lighting, camera loop, and telemetry.

- **Testing & Verification Plan**:
  - Host C++ unit tests (`-std=c++17 -O2 -Wall -Wextra -Werror`) registered in CI (`host-tests`) validating:
    1. Option parsing for `--api=gl|opengl|vk|vulkan|all` and rejection of invalid API tokens.
    2. Audited `ApiTag`/`ApiDisplayName`/filename/estimator totals for `API_GL` and `API_VK` (no silent DX11 fallthroughs).
    3. Unified Suite Report classification (`Native-GL`, `Native-VK`) and PanProbe timing digest rendering in 7-bit ASCII.
    4. Device-unavailable offline emitters for GL and VK verify & PanProbe rows.
    5. Embedded SPIR-V bytecode sanity (magic `0x07230203`, valid schema version, non-zero bound matching max ID, valid instruction word boundaries).
    6. i18n completeness across all 5 languages (`EN`, `ID`, `RU`, `ZH`, `AR`) for `STR_TAB_OVERVIEW`, `STR_TAB_VK`, and Overview card labels, plus GUI Overview-default view state transitions.
  - Continuous compilation verification across Windows `x64`/`x32` MinGW-w64 and Linux `x64`.
