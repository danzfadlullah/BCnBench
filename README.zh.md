<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-light.svg?v=2">
    <img src="assets/logo.svg?v=2" width="120" height="120" alt="BCnBench logo">
  </picture>
</p>

# BCnBench

[![Build](https://github.com/danzfadlullah/BCnBench/actions/workflows/build-native.yml/badge.svg)](https://github.com/danzfadlullah/BCnBench/actions/workflows/build-native.yml)

[English](README.md) · [Bahasa Indonesia](README.id.md) · **中文** · [العربية](README.ar.md) · [Русский](README.ru.md)

用于 BCn 纹理压缩（BC1、BC2、BC3、BC4、BC5、BC6H、BC7）的原生基准测试与验证套件，支持 Windows（Direct3D 9、11 和 12，x64 与 x32）以及 Linux（OpenGL/GLX，x64）。

两个桌面版本都以闲置在 0% 3D 负载的启动器控制台打开。Windows 启动器使用经典的浅色 Win32 控件和一个延迟创建的子窗口 3D 视口，因此在旧版 Windows 和 Wine（包括 Winlator 与 DXVK 容器）下都能干净启动，启动时不会产生交换链冲突。

## 截图

| Launcher | Classic Cube |
|---|---|
| ![BCnBench 启动器（Direct3D 11 标签页）](assets/screenshots/launcher-dx11.jpg) | ![经典立方体基准测试（BC1 纹理）](assets/screenshots/benchmark-classic-cube.jpg) |

![Temple Courtyard 基准测试（BC1 纹理）](assets/screenshots/benchmark-temple-courtyard.jpg)

Temple Courtyard 场景（Direct3D 11，BC1 纹理）。

## 功能

- **验证：**上传 BCn 纹理，从 GPU 读回，并按每种格式的误差阈值与 CPU 参考数据比较。
- **诊断：**报告 DX9、DX11 和 DX12 下每种格式的能力位掩码，并可通过 Copy Caps 按钮复制到剪贴板。
- **基准测试：**带自动格式扫描和 FPS 报告的交互式 3D 压力视口。

## 特性

- 每个架构一个 Windows 可执行文件（`BCnBench_x64.exe`、`BCnBench_x32.exe`），涵盖 DX9、DX11 和 DX12。可在启动器下拉菜单中实时切换，或在命令行使用 `--api=dx9|dx11|dx12`。`d3d9.dll` 和 `d3d12.dll` 在运行时动态加载，因此没有安装 DX12 的系统上该二进制仍可启动。
- 交换链延迟到点击 Run 3D Benchmark 时才创建，返回控制台时完整销毁。
- 跨 DX9、DX11 和 DX12 的定量回读检查。即使着色器或设备初始化早期失败，DIAG 行也会写入结果文件。
- Force BC 可绕过能力跳过，用于测试隐藏的驱动支持。强制测试的失败行仍计为失败。
- 渲染目标精度是显式选择的：`auto`、`f32`、`f16` 或 `b8`。设备无法满足的显式选择会被拒绝（`rt_format_unsupported`），不会静默回退。
- 失败时可将无损的 GPU 与参考 PNG 配对转储到 `BCnBench_Dumps/` 以便检查。
- 阈值针对 ASTC 做了调整：BC4/BC5 UNORM 0.02，BC4/BC5 SNORM 0.04，奇数且未按 4px 对齐的 BC1 边缘尺寸 0.03。
- Linux 版本仅使用 X11 与 OpenGL/GLX（`libX11`、`libGL`），没有工具包依赖。
- GitHub Actions 在每次推送时运行 C++ 主机测试套件，并构建 Windows x64/x32 与 Linux x64。
- DX12 阶段 9e 包含一个可选的流水线库片段（高级选项 **流水线库（阶段 9e）**，默认关闭；命令行使用 `--dx12-pipelib`）。vkd3d-proton 的实现会在 Wine + Mali/PanVK 堆栈上导致进程崩溃，因此仅在明确启用时运行 — 切换此选项时总是先要求确认。禁用时该用例仍可通过直接创建回退路径通过。

## 输出文件

| 文件 | 内容 |
|---|---|
| `BCnBench_<API>_<arch>_RESULT.txt` | 验证结果（`<API>` 为 DX9、DX11 或 DX12；`<arch>` 为 x64 或 x32） |
| `BCnBench_<API>_<arch>_Report.txt` | 基准测试的硬件与 FPS 报告 |
| `BCnBench_<API>_<arch>_Caps.txt` | 每种格式的能力位掩码 |
| `BCnBench_Linux_Report.txt` | Linux 基准测试报告 |

## 快速开始

1. 从 [Releases](https://github.com/danzfadlullah/BCnBench/releases) 下载最新构建（每次推送到 main 都会在此发布构建的二进制文件），或在下方从源码构建。
2. 启动 `BCnBench_x64.exe`、`BCnBench_x32.exe` 或 `./BCnBench_linux_x64`。
3. 选择 Graphics API、Texture Resolution 和 Render Target。需要时勾选 Force BC 或 Dump PNG on fail。
4. 运行 Run Verification 进行回读检查，Copy Caps 获取能力位掩码，或 Run 3D Benchmark 打开交互式视口。

基准测试按键：扫描完成后按 `1` 到 `5` 切换当前纹理格式（RGBA8、BC1、BC3、BC5、BC7），`B` 重新运行自动扫描，`S` 保存硬件/FPS 报告，`Esc`（或 `< Console` 按钮）销毁交换链并返回启动器。

## 验证命令行

```bat
:: 完整验证（默认 Direct3D 11）
BCnBench_x64.exe --full --api=dx11
BCnBench_x64.exe --full --api=dx9
BCnBench_x64.exe --full --api=dx12

:: 强制隐藏的 BC 支持、f16 渲染目标、失败时转储 PNG
BCnBench_x64.exe --full --api=dx11 --force-bc --rt=f16 --dump-png

:: 不回读的视觉冒烟检查
BCnBench_x64.exe --quick --api=dx12

:: 仅指定格式
BCnBench_x64.exe --formats=BC1_UNORM,BC7_SRGB --api=dx11

:: 标记一次旧版诊断运行
BCnBench_x64.exe --full --legacy --api=dx9
```

退出代码：

- `0`：所有执行的检查都通过
- `1`：至少一项检查失败（`ok=0`），包括失败的 `--force-bc` 行
- `2`：必检项被跳过、显式 `--rt=...` 被拒绝（`rt_format_unsupported`），或参数无效

各 API 的说明：

- DX9 将验证着色器拆分为 `VS`、`PS2D` 与可选的 `PS3D`（`ps_3_0`）路径，使 BC1 到 BC5 的 2D 运行避开 3D 采样限制。BC6H、BC7、SNORM BCn、`Texture2DArray` 与 TYPELESS 双视图报告为 `N/A (DX9)` 且 `skipped=1`（非必需）。
- DX11 与 DX12 将 `BC1_RGB`（`*_maps_bc1_to_rgba`）和 `BC3_subrect`（`*_no_subrect_update`）报告为非必需跳过项。
- 除非传入 `--dx12-pipelib`（或勾选高级 **流水线库** 选项），DX12 阶段 9e（`sim_phase9_pso_cache_burst`）都会跳过其 `ID3D12PipelineLibrary` 片段，因为该片段会在受影响的堆栈上导致 vkd3d-proton 崩溃。RESULT 文件中的 `# phase9e ...` 面包屑行显示已完成的是哪一步。

## 从源码构建

Linux：通过 MinGW-w64 构建 Linux x64 二进制以及 Windows x64 和 x32 可执行文件。

```bash
sudo apt-get install -y libx11-dev libgl1-mesa-dev \
  g++-mingw-w64-x86-64 mingw-w64-x86-64-dev \
  g++-mingw-w64-i686 mingw-w64-i686-dev

npm run test:native   # C++ 主机测试 (-Wall -Wextra -Werror)
npm run build:native  # BCnBench_linux_x64 与 Windows 可执行文件，写入 public/
```

在 Windows 上使用 MinGW-w64（x64 用 MSYS2 MINGW64 shell，x32 用 MINGW32 shell）：

```bash
g++ -O2 -std=c++17 native/*.cpp -o BCnBench_x64.exe -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
```

在 Windows 上使用 MSVC（Developer Command Prompt）：

```bat
cl /O2 /EHsc /std=c++17 native\*.cpp /Fe:BCnBench.exe user32.lib gdi32.lib d3d11.lib dxgi.lib /link /SUBSYSTEM:WINDOWS
```

## 由 AI 协助构建

BCnBench 的构建得到了大量 AI 协助：一个 AI 编程代理（Muse 系列，运行于 OpenCode 中）在项目所有者的指导下编写了大部分 C++ 代码、验证与诊断工具以及本文件。所有者负责确定范围、审查变更，并在发布前于 Bannerlator/Wine 下的真实 Mali-G615 MC2 硬件上验证每一个里程碑。AI 生成的代码仍可能包含错误 — 如发现异常行为，请照常反馈。
