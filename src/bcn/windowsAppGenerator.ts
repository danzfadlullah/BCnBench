import { createZipArchive, ZipEntryInput } from '../utils/zipBuilder';
import { buildDDSFile, encodeBcnTextureWithMipmaps } from './codec';
import { generateProceduralTextureSet } from './proceduralTextures';
import { BcnFormatId, TexturePresetId } from './types';

export function generateWindowsBatchLauncher(): string {
  return `@echo off
setlocal enabledelayedexpansion
title BCn Bench - Native Windows OpenGL Fallback Launcher
cd /d "%~dp0"

echo ============================================================
echo   BCn Bench - Native Windows GPU BC1-BC7 Benchmark
echo ============================================================
echo.

if exist "BCnBench_x64.exe" (
    echo Launching prebuilt Direct3D 11 x64 benchmark BCnBench_x64.exe...
    start "" "BCnBench_x64.exe"
    exit /b 0
)

if exist "BCnBench_x32.exe" (
    echo Launching prebuilt Direct3D 11 x32 benchmark BCnBench_x32.exe...
    start "" "BCnBench_x32.exe"
    exit /b 0
)

if exist "BCnBench_GL.exe" (
    echo Launching BCnBench_GL.exe...
    start "" "BCnBench_GL.exe"
    exit /b 0
)

set CSC_PATH=
for %%P in (
    "%SystemRoot%\\Microsoft.NET\\Framework64\\v4.0.30319\\csc.exe"
    "%SystemRoot%\\Microsoft.NET\\Framework\\v4.0.30319\\csc.exe"
) do (
    if exist %%P set CSC_PATH=%%~P
)

if "%CSC_PATH%"=="" (
    echo [ERROR] csc.exe (.NET 4.x) was not found in this Wine/Windows container.
    echo Use the prebuilt BCnBench.exe or install Wine Mono in Winlator.
    pause
    exit /b 1
)

echo Compiling BCnBench_GL.cs into BCnBench_GL.exe...
"%CSC_PATH%" /nologo /optimize+ /target:winexe /out:BCnBench_GL.exe BCnBench_GL.cs /r:System.dll /r:System.Drawing.dll /r:System.Windows.Forms.dll
if errorlevel 1 (
    echo [ERROR] Compilation failed. Verify Wine Mono is enabled in Winlator.
    pause
    exit /b 1
)

echo Build complete. Starting benchmark...
start "" "BCnBench_GL.exe"
exit /b 0
`;
}

export function generateWindowsCSharpBenchmark(): string {
  return `using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Forms;

namespace BCnBenchGL
{
    internal static class NativeGL
    {
        public const uint PFD_DRAW_TO_WINDOW = 0x00000004;
        public const uint PFD_SUPPORT_OPENGL = 0x00000020;
        public const uint PFD_DOUBLEBUFFER = 0x00000001;
        public const byte PFD_TYPE_RGBA = 0;

        public const uint GL_VENDOR = 0x1F00;
        public const uint GL_RENDERER = 0x1F01;
        public const uint GL_VERSION = 0x1F02;
        public const uint GL_EXTENSIONS = 0x1F03;
        public const uint GL_COLOR_BUFFER_BIT = 0x00004000;
        public const uint GL_DEPTH_BUFFER_BIT = 0x00000100;
        public const uint GL_DEPTH_TEST = 0x0B71;
        public const uint GL_TEXTURE_2D = 0x0DE1;
        public const uint GL_TEXTURE_MAG_FILTER = 0x2800;
        public const uint GL_TEXTURE_MIN_FILTER = 0x2801;
        public const uint GL_TEXTURE_WRAP_S = 0x2802;
        public const uint GL_TEXTURE_WRAP_T = 0x2803;
        public const int GL_LINEAR = 0x2601;
        public const int GL_LINEAR_MIPMAP_LINEAR = 0x2703;
        public const int GL_REPEAT = 0x2901;
        public const uint GL_QUADS = 0x0007;
        public const uint GL_PROJECTION = 0x1701;
        public const uint GL_MODELVIEW = 0x1700;

        public const uint GL_COMPRESSED_RGBA_S3TC_DXT1_EXT = 0x83F1;
        public const uint GL_COMPRESSED_RGBA_S3TC_DXT5_EXT = 0x83F3;
        public const uint GL_COMPRESSED_RED_RGTC1 = 0x8DBB;
        public const uint GL_COMPRESSED_RG_RGTC2 = 0x8DBD;
        public const uint GL_COMPRESSED_RGBA_BPTC_UNORM = 0x8E8C;

        [StructLayout(LayoutKind.Sequential)]
        public struct PIXELFORMATDESCRIPTOR
        {
            public ushort nSize, nVersion;
            public uint dwFlags;
            public byte iPixelType, cColorBits, cRedBits, cRedShift, cGreenBits, cGreenShift, cBlueBits, cBlueShift;
            public byte cAlphaBits, cAlphaShift, cAccumBits, cAccumRedBits, cAccumGreenBits, cAccumBlueBits, cAccumAlphaBits;
            public byte cDepthBits, cStencilBits, cAuxBuffers, iLayerType, bReserved;
            public uint dwLayerMask, dwVisibleMask, dwDamageMask;
        }

        [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr hWnd);
        [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr hWnd, IntPtr hDC);
        [DllImport("gdi32.dll")] public static extern int ChoosePixelFormat(IntPtr hdc, ref PIXELFORMATDESCRIPTOR ppfd);
        [DllImport("gdi32.dll")] public static extern bool SetPixelFormat(IntPtr hdc, int format, ref PIXELFORMATDESCRIPTOR ppfd);
        [DllImport("gdi32.dll")] public static extern bool SwapBuffers(IntPtr hdc);

        [DllImport("opengl32.dll")] public static extern IntPtr wglCreateContext(IntPtr hdc);
        [DllImport("opengl32.dll")] public static extern bool wglMakeCurrent(IntPtr hdc, IntPtr hglrc);
        [DllImport("opengl32.dll")] public static extern bool wglDeleteContext(IntPtr hglrc);
        [DllImport("opengl32.dll")] public static extern IntPtr wglGetProcAddress(string lpszProc);
        [DllImport("opengl32.dll")] public static extern IntPtr glGetString(uint name);
        [DllImport("opengl32.dll")] public static extern void glViewport(int x, int y, int width, int height);
        [DllImport("opengl32.dll")] public static extern void glClearColor(float r, float g, float b, float a);
        [DllImport("opengl32.dll")] public static extern void glClear(uint mask);
        [DllImport("opengl32.dll")] public static extern void glEnable(uint cap);
        [DllImport("opengl32.dll")] public static extern void glMatrixMode(uint mode);
        [DllImport("opengl32.dll")] public static extern void glLoadIdentity();
        [DllImport("opengl32.dll")] public static extern void glFrustum(double l, double r, double b, double t, double n, double f);
        [DllImport("opengl32.dll")] public static extern void glTranslatef(float x, float y, float z);
        [DllImport("opengl32.dll")] public static extern void glRotatef(float angle, float x, float y, float z);
        [DllImport("opengl32.dll")] public static extern void glGenTextures(int n, uint[] textures);
        [DllImport("opengl32.dll")] public static extern void glDeleteTextures(int n, uint[] textures);
        [DllImport("opengl32.dll")] public static extern void glBindTexture(uint target, uint texture);
        [DllImport("opengl32.dll")] public static extern void glTexParameteri(uint target, uint pname, int param);
        [DllImport("opengl32.dll")] public static extern void glBegin(uint mode);
        [DllImport("opengl32.dll")] public static extern void glEnd();
        [DllImport("opengl32.dll")] public static extern void glTexCoord2f(float s, float t);
        [DllImport("opengl32.dll")] public static extern void glVertex3f(float x, float y, float z);
        [DllImport("opengl32.dll")] public static extern void glColor3f(float r, float g, float b);

        [UnmanagedFunctionPointer(CallingConvention.StdCall)]
        public delegate void GlCompressedTexImage2DDelegate(
            uint target, int level, uint internalformat, int width, int height, int border, int imageSize, IntPtr data);
    }

    internal sealed class DdsTextureAsset
    {
        public string Label;
        public uint GlFormat;
        public int Width;
        public int Height;
        public List<byte[]> Mips = new List<byte[]>();
    }

    public sealed class MainForm : Form
    {
        private Panel glPanel;
        private Label infoLabel;
        private ComboBox formatBox;
        private Button exportBtn;
        private IntPtr hDC;
        private IntPtr hRC;
        private NativeGL.GlCompressedTexImage2DDelegate glCompressedTexImage2D;
        private uint activeTexId;
        private Dictionary<string, DdsTextureAsset> assets = new Dictionary<string, DdsTextureAsset>();
        private string activeKey = "BC1";
        private float angle = 0f;
        private Stopwatch sw = Stopwatch.StartNew();
        private long frameCount = 0;
        private double lastFpsSample = 0;
        private double currentFps = 0;
        private double lastFrameMs = 0;
        private string gpuRenderer = "Unknown";
        private string gpuVendor = "Unknown";
        private bool supS3tc, supRgtc, supBptc;
        private Timer renderTimer;

        public MainForm()
        {
            Text = "BCn Bench - OpenGL WGL BC1-BC7 GPU Tester";
            Size = new Size(960, 640);
            BackColor = Color.FromArgb(11, 14, 20);
            ForeColor = Color.FromArgb(226, 232, 240);

            var topBar = new Panel { Dock = DockStyle.Top, Height = 52, BackColor = Color.FromArgb(19, 24, 34), Padding = new Padding(12, 10, 12, 10) };
            formatBox = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 240, Location = new Point(12, 14) };
            formatBox.SelectedIndexChanged += (s, e) => {
                if (formatBox.SelectedItem != null) {
                    activeKey = formatBox.SelectedItem.ToString().Split(' ')[0];
                    UploadActiveTexture();
                }
            };
            exportBtn = new Button { Text = "Save Winlator Report (.txt)", Width = 210, Height = 28, Location = new Point(268, 12), BackColor = Color.FromArgb(245, 158, 11), ForeColor = Color.Black, FlatStyle = FlatStyle.Flat };
            exportBtn.Click += (s, e) => SaveReport();

            infoLabel = new Label { AutoSize = false, Location = new Point(495, 8), Size = new Size(440, 36), Font = new Font("Consolas", 9.5f), ForeColor = Color.FromArgb(148, 163, 184) };
            topBar.Controls.Add(formatBox);
            topBar.Controls.Add(exportBtn);
            topBar.Controls.Add(infoLabel);

            glPanel = new Panel { Dock = DockStyle.Fill };
            Controls.Add(glPanel);
            Controls.Add(topBar);

            Load += (s, e) => InitGL();
            FormClosing += (s, e) => CleanupGL();
        }

        private void InitGL()
        {
            hDC = NativeGL.GetDC(glPanel.Handle);
            var pfd = new NativeGL.PIXELFORMATDESCRIPTOR();
            pfd.nSize = (ushort)Marshal.SizeOf(typeof(NativeGL.PIXELFORMATDESCRIPTOR));
            pfd.nVersion = 1;
            pfd.dwFlags = NativeGL.PFD_DRAW_TO_WINDOW | NativeGL.PFD_SUPPORT_OPENGL | NativeGL.PFD_DOUBLEBUFFER;
            pfd.iPixelType = NativeGL.PFD_TYPE_RGBA;
            pfd.cColorBits = 32;
            pfd.cDepthBits = 24;
            int pf = NativeGL.ChoosePixelFormat(hDC, ref pfd);
            NativeGL.SetPixelFormat(hDC, pf, ref pfd);
            hRC = NativeGL.wglCreateContext(hDC);
            NativeGL.wglMakeCurrent(hDC, hRC);

            gpuVendor = Marshal.PtrToStringAnsi(NativeGL.glGetString(NativeGL.GL_VENDOR)) ?? "Unknown";
            gpuRenderer = Marshal.PtrToStringAnsi(NativeGL.glGetString(NativeGL.GL_RENDERER)) ?? "Unknown";
            string exts = Marshal.PtrToStringAnsi(NativeGL.glGetString(NativeGL.GL_EXTENSIONS)) ?? "";
            supS3tc = exts.Contains("GL_EXT_texture_compression_s3tc");
            supRgtc = exts.Contains("GL_ARB_texture_compression_rgtc") || exts.Contains("GL_EXT_texture_compression_rgtc");
            supBptc = exts.Contains("GL_ARB_texture_compression_bptc") || exts.Contains("GL_EXT_texture_compression_bptc");

            IntPtr fnPtr = NativeGL.wglGetProcAddress("glCompressedTexImage2D");
            if (fnPtr == IntPtr.Zero) fnPtr = NativeGL.wglGetProcAddress("glCompressedTexImage2DARB");
            if (fnPtr != IntPtr.Zero)
            {
                glCompressedTexImage2D = (NativeGL.GlCompressedTexImage2DDelegate)Marshal.GetDelegateForFunctionPointer(
                    fnPtr, typeof(NativeGL.GlCompressedTexImage2DDelegate));
            }

            LoadDdsTextures();
            foreach (var k in assets.Keys)
            {
                formatBox.Items.Add(k + " (" + assets[k].Width + "x" + assets[k].Height + ")");
            }
            if (formatBox.Items.Count > 0) formatBox.SelectedIndex = 0;

            NativeGL.glEnable(NativeGL.GL_DEPTH_TEST);
            NativeGL.glEnable(NativeGL.GL_TEXTURE_2D);

            renderTimer = new Timer { Interval = 1 };
            renderTimer.Tick += (s, e) => RenderFrame();
            renderTimer.Start();
        }

        private void LoadDdsTextures()
        {
            string texDir = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "textures");
            TryLoadDds("BC1", Path.Combine(texDir, "test_bc1.dds"), NativeGL.GL_COMPRESSED_RGBA_S3TC_DXT1_EXT);
            TryLoadDds("BC3", Path.Combine(texDir, "test_bc3.dds"), NativeGL.GL_COMPRESSED_RGBA_S3TC_DXT5_EXT);
            TryLoadDds("BC5", Path.Combine(texDir, "test_bc5.dds"), NativeGL.GL_COMPRESSED_RG_RGTC2);
            TryLoadDds("BC7", Path.Combine(texDir, "test_bc7.dds"), NativeGL.GL_COMPRESSED_RGBA_BPTC_UNORM);
        }

        private void TryLoadDds(string key, string path, uint glFmt)
        {
            if (!File.Exists(path)) return;
            byte[] raw = File.ReadAllBytes(path);
            if (raw.Length < 148 || BitConverter.ToUInt32(raw, 0) != 0x20534444) return;
            int height = BitConverter.ToInt32(raw, 12);
            int width = BitConverter.ToInt32(raw, 16);
            int mipCount = Math.Max(1, BitConverter.ToInt32(raw, 28));
            int blockSize = (key == "BC1" || key == "BC4") ? 8 : 16;

            var asset = new DdsTextureAsset { Label = key, GlFormat = glFmt, Width = width, Height = height };
            int offset = 148;
            int w = width, h = height;
            for (int m = 0; m < mipCount && offset < raw.Length; m++)
            {
                int bx = Math.Max(1, (w + 3) / 4);
                int by = Math.Max(1, (h + 3) / 4);
                int size = bx * by * blockSize;
                if (offset + size > raw.Length) break;
                byte[] buf = new byte[size];
                Buffer.BlockCopy(raw, offset, buf, 0, size);
                asset.Mips.Add(buf);
                offset += size;
                w = Math.Max(1, w >> 1);
                h = Math.Max(1, h >> 1);
            }
            assets[key] = asset;
        }

        private void UploadActiveTexture()
        {
            if (glCompressedTexImage2D == null || !assets.ContainsKey(activeKey)) return;
            if (activeTexId != 0) NativeGL.glDeleteTextures(1, new[] { activeTexId });
            uint[] ids = new uint[1];
            NativeGL.glGenTextures(1, ids);
            activeTexId = ids[0];
            NativeGL.glBindTexture(NativeGL.GL_TEXTURE_2D, activeTexId);
            NativeGL.glTexParameteri(NativeGL.GL_TEXTURE_2D, NativeGL.GL_TEXTURE_WRAP_S, NativeGL.GL_REPEAT);
            NativeGL.glTexParameteri(NativeGL.GL_TEXTURE_2D, NativeGL.GL_TEXTURE_WRAP_T, NativeGL.GL_REPEAT);
            NativeGL.glTexParameteri(NativeGL.GL_TEXTURE_2D, NativeGL.GL_TEXTURE_MAG_FILTER, NativeGL.GL_LINEAR);

            var asset = assets[activeKey];
            NativeGL.glTexParameteri(NativeGL.GL_TEXTURE_2D, NativeGL.GL_TEXTURE_MIN_FILTER,
                asset.Mips.Count > 1 ? NativeGL.GL_LINEAR_MIPMAP_LINEAR : NativeGL.GL_LINEAR);

            int w = asset.Width, h = asset.Height;
            for (int m = 0; m < asset.Mips.Count; m++)
            {
                byte[] mip = asset.Mips[m];
                GCHandle handle = GCHandle.Alloc(mip, GCHandleType.Pinned);
                try
                {
                    glCompressedTexImage2D(NativeGL.GL_TEXTURE_2D, m, asset.GlFormat, w, h, 0, mip.Length, handle.AddrOfPinnedObject());
                }
                finally
                {
                    handle.Free();
                }
                w = Math.Max(1, w >> 1);
                h = Math.Max(1, h >> 1);
            }
        }

        private void RenderFrame()
        {
            double t0 = sw.Elapsed.TotalMilliseconds;
            int w = Math.Max(1, glPanel.Width);
            int h = Math.Max(1, glPanel.Height);
            NativeGL.glViewport(0, 0, w, h);
            NativeGL.glClearColor(0.043f, 0.055f, 0.078f, 1f);
            NativeGL.glClear(NativeGL.GL_COLOR_BUFFER_BIT | NativeGL.GL_DEPTH_BUFFER_BIT);

            NativeGL.glMatrixMode(NativeGL.GL_PROJECTION);
            NativeGL.glLoadIdentity();
            double aspect = (double)w / h;
            NativeGL.glFrustum(-0.5 * aspect, 0.5 * aspect, -0.5, 0.5, 1.0, 40.0);

            NativeGL.glMatrixMode(NativeGL.GL_MODELVIEW);
            NativeGL.glLoadIdentity();
            NativeGL.glTranslatef(0f, 0f, -3.4f);
            NativeGL.glRotatef(22f, 1f, 0f, 0f);
            NativeGL.glRotatef(angle, 0f, 1f, 0f);
            angle = (angle + 0.9f) % 360f;

            NativeGL.glBindTexture(NativeGL.GL_TEXTURE_2D, activeTexId);
            NativeGL.glColor3f(1f, 1f, 1f);
            NativeGL.glBegin(NativeGL.GL_QUADS);
            NativeGL.glTexCoord2f(0, 0); NativeGL.glVertex3f(-1, -1, 1);
            NativeGL.glTexCoord2f(1, 0); NativeGL.glVertex3f(1, -1, 1);
            NativeGL.glTexCoord2f(1, 1); NativeGL.glVertex3f(1, 1, 1);
            NativeGL.glTexCoord2f(0, 1); NativeGL.glVertex3f(-1, 1, 1);

            NativeGL.glTexCoord2f(0, 0); NativeGL.glVertex3f(1, -1, -1);
            NativeGL.glTexCoord2f(1, 0); NativeGL.glVertex3f(-1, -1, -1);
            NativeGL.glTexCoord2f(1, 1); NativeGL.glVertex3f(-1, 1, -1);
            NativeGL.glTexCoord2f(0, 1); NativeGL.glVertex3f(1, 1, -1);

            NativeGL.glTexCoord2f(0, 0); NativeGL.glVertex3f(-1, -1, -1);
            NativeGL.glTexCoord2f(1, 0); NativeGL.glVertex3f(-1, -1, 1);
            NativeGL.glTexCoord2f(1, 1); NativeGL.glVertex3f(-1, 1, 1);
            NativeGL.glTexCoord2f(0, 1); NativeGL.glVertex3f(-1, 1, -1);

            NativeGL.glTexCoord2f(0, 0); NativeGL.glVertex3f(1, -1, 1);
            NativeGL.glTexCoord2f(1, 0); NativeGL.glVertex3f(1, -1, -1);
            NativeGL.glTexCoord2f(1, 1); NativeGL.glVertex3f(1, 1, -1);
            NativeGL.glTexCoord2f(0, 1); NativeGL.glVertex3f(1, 1, 1);

            NativeGL.glTexCoord2f(0, 0); NativeGL.glVertex3f(-1, 1, 1);
            NativeGL.glTexCoord2f(1, 0); NativeGL.glVertex3f(1, 1, 1);
            NativeGL.glTexCoord2f(1, 1); NativeGL.glVertex3f(1, 1, -1);
            NativeGL.glTexCoord2f(0, 1); NativeGL.glVertex3f(-1, 1, -1);

            NativeGL.glTexCoord2f(0, 0); NativeGL.glVertex3f(-1, -1, -1);
            NativeGL.glTexCoord2f(1, 0); NativeGL.glVertex3f(1, -1, -1);
            NativeGL.glTexCoord2f(1, 1); NativeGL.glVertex3f(1, -1, 1);
            NativeGL.glTexCoord2f(0, 1); NativeGL.glVertex3f(-1, -1, 1);
            NativeGL.glEnd();

            NativeGL.SwapBuffers(hDC);
            frameCount++;
            double now = sw.Elapsed.TotalMilliseconds;
            lastFrameMs = now - t0;
            if (now - lastFpsSample >= 500)
            {
                currentFps = frameCount * 1000.0 / (now - lastFpsSample);
                frameCount = 0;
                lastFpsSample = now;
                infoLabel.Text = string.Format("{0} | {1:F1} FPS ({2:F2} ms)\\nS3TC:{3} RGTC:{4} BPTC:{5}",
                    gpuRenderer.Length > 34 ? gpuRenderer.Substring(0, 34) : gpuRenderer,
                    currentFps, lastFrameMs,
                    supS3tc ? "OK" : "NO", supRgtc ? "OK" : "NO", supBptc ? "OK" : "NO");
            }
        }

        private void SaveReport()
        {
            var sb = new StringBuilder();
            sb.AppendLine("=== BCn Bench Native OpenGL Report ===");
            sb.AppendLine("Timestamp: " + DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss"));
            sb.AppendLine("Vendor: " + gpuVendor);
            sb.AppendLine("Renderer: " + gpuRenderer);
            sb.AppendLine("S3TC (BC1-BC3): " + supS3tc);
            sb.AppendLine("RGTC (BC4-BC5): " + supRgtc);
            sb.AppendLine("BPTC (BC6H-BC7): " + supBptc);
            sb.AppendLine("Active Format: " + activeKey);
            sb.AppendLine("Measured FPS: " + currentFps.ToString("F1"));
            string outPath = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "BCnBench_GL_Report.txt");
            File.WriteAllText(outPath, sb.ToString());
            MessageBox.Show("Report saved to:\\n" + outPath, "BCn Bench", MessageBoxButtons.OK, MessageBoxIcon.Information);
        }

        private void CleanupGL()
        {
            if (renderTimer != null) renderTimer.Stop();
            if (hRC != IntPtr.Zero)
            {
                NativeGL.wglMakeCurrent(IntPtr.Zero, IntPtr.Zero);
                NativeGL.wglDeleteContext(hRC);
            }
            if (hDC != IntPtr.Zero) NativeGL.ReleaseDC(glPanel.Handle, hDC);
        }

        [STAThread]
        public static void Main()
        {
            Application.EnableVisualStyles();
            Application.Run(new MainForm());
        }
    }
}
`;
}

export function generateCppD3D11Benchmark(): string {
  return `// BCnBench.cpp — Standalone Native Windows Direct3D 11 BC1-BC7 GPU Benchmark
// Prebuilt binary included as BCnBench.exe (x86_64 Win32 + Direct3D 11 + DXGI)
// Cross-compile: x86_64-w64-mingw32-g++ -O2 -std=c++17 BCnBench.cpp -o BCnBench.exe -static -mwindows -ld3d11 -ldxgi -lgdi32 -luser32

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

struct DdsHeader {
    uint32_t dwSize, dwFlags, dwHeight, dwWidth, dwPitchOrLinearSize, dwDepth, dwMipMapCount;
    uint32_t dwReserved1[11];
    uint32_t pfSize, pfFlags, pfFourCC, pfRGBBitCount, pfRBitMask, pfGBitMask, pfBBitMask, pfABitMask;
    uint32_t dwCaps, dwCaps2, dwCaps3, dwCaps4, dwReserved2;
};

struct DdsHeaderDx10 {
    uint32_t dxgiFormat, resourceDimension, miscFlag, arraySize, miscFlags2;
};

static bool CheckBcnSupport(ID3D11Device* dev, DXGI_FORMAT fmt) {
    UINT support = 0;
    if (FAILED(dev->CheckFormatSupport(fmt, &support))) return false;
    return (support & D3D11_FORMAT_SUPPORT_TEXTURE2D) != 0 &&
           (support & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) != 0;
}

static ID3D11ShaderResourceView* LoadDdsTexture(ID3D11Device* dev, const char* path, DXGI_FORMAT& outFmt) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return nullptr;
    size_t sz = (size_t)f.tellg();
    if (sz < 148) return nullptr;
    std::vector<uint8_t> buf(sz);
    f.seekg(0);
    f.read((char*)buf.data(), sz);

    uint32_t magic = 0;
    std::memcpy(&magic, buf.data(), 4);
    if (magic != 0x20534444) return nullptr;

    DdsHeader hdr{};
    DdsHeaderDx10 dx10{};
    std::memcpy(&hdr, buf.data() + 4, sizeof(DdsHeader));
    std::memcpy(&dx10, buf.data() + 128, sizeof(DdsHeaderDx10));
    outFmt = (DXGI_FORMAT)dx10.dxgiFormat;

    UINT mipCount = hdr.dwMipMapCount ? hdr.dwMipMapCount : 1;
    UINT blockBytes = (outFmt == DXGI_FORMAT_BC1_UNORM || outFmt == DXGI_FORMAT_BC4_UNORM) ? 8 : 16;

    std::vector<D3D11_SUBRESOURCE_DATA> sub(mipCount);
    size_t offset = 148;
    UINT w = hdr.dwWidth, h = hdr.dwHeight;
    for (UINT m = 0; m < mipCount; m++) {
        UINT bx = (w + 3) / 4; if (bx < 1) bx = 1;
        UINT by = (h + 3) / 4; if (by < 1) by = 1;
        sub[m].pSysMem = buf.data() + offset;
        sub[m].SysMemPitch = bx * blockBytes;
        sub[m].SysMemSlicePitch = bx * by * blockBytes;
        offset += bx * by * blockBytes;
        w = w > 1 ? w >> 1 : 1;
        h = h > 1 ? h >> 1 : 1;
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = hdr.dwWidth;
    td.Height = hdr.dwHeight;
    td.MipLevels = mipCount;
    td.ArraySize = 1;
    td.Format = outFmt;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    ID3D11Texture2D* tex = nullptr;
    if (FAILED(dev->CreateTexture2D(&td, sub.data(), &tex))) return nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    dev->CreateShaderResourceView(tex, nullptr, &srv);
    tex->Release();
    return srv;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = hInst;
    wc.lpszClassName = "BCnBenchDdsProbeWnd";
    RegisterClassA(&wc);

    HWND hWnd = CreateWindowA(wc.lpszClassName, "BCn Bench - Direct3D 11 DDS Probe",
                              WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 800, 480,
                              nullptr, nullptr, hInst, nullptr);
    ShowWindow(hWnd, nCmdShow);

    DXGI_SWAP_CHAIN_DESC scd{};
    scd.BufferCount = 2;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hWnd;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;

    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain* sc = nullptr;
    D3D_FEATURE_LEVEL fl{};
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        nullptr, 0, D3D11_SDK_VERSION, &scd, &sc, &dev, &fl, &ctx))) {
        MessageBoxA(hWnd, "Failed to initialize Direct3D 11 device.", "BCn Bench", MB_ICONERROR);
        return 1;
    }

    IDXGIDevice* dxgiDev = nullptr;
    IDXGIAdapter* adapter = nullptr;
    DXGI_ADAPTER_DESC desc{};
    if (SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev)) &&
        SUCCEEDED(dxgiDev->GetAdapter(&adapter))) {
        adapter->GetDesc(&desc);
        adapter->Release();
        dxgiDev->Release();
    }

    bool bc1 = CheckBcnSupport(dev, DXGI_FORMAT_BC1_UNORM);
    bool bc3 = CheckBcnSupport(dev, DXGI_FORMAT_BC3_UNORM);
    bool bc4 = CheckBcnSupport(dev, DXGI_FORMAT_BC4_UNORM);
    bool bc5 = CheckBcnSupport(dev, DXGI_FORMAT_BC5_UNORM);
    bool bc6 = CheckBcnSupport(dev, DXGI_FORMAT_BC6H_UF16);
    bool bc7 = CheckBcnSupport(dev, DXGI_FORMAT_BC7_UNORM);

    DXGI_FORMAT loadedFmt = DXGI_FORMAT_UNKNOWN;
    ID3D11ShaderResourceView* srv = LoadDdsTexture(dev, "textures\\\\test_bc7.dds", loadedFmt);

    char msgBuf[512];
    std::snprintf(msgBuf, sizeof(msgBuf),
        "Adapter: %ls\\nFeature Level: 0x%X\\nBC1:%s BC3:%s BC4:%s BC5:%s BC6H:%s BC7:%s\\nDDS BC7 SRV: %s",
        desc.Description, (unsigned)fl,
        bc1 ? "OK" : "NO", bc3 ? "OK" : "NO", bc4 ? "OK" : "NO",
        bc5 ? "OK" : "NO", bc6 ? "OK" : "NO", bc7 ? "OK" : "NO",
        srv ? "LOADED" : "MISSING");
    MessageBoxA(hWnd, msgBuf, "BCn Bench - DXGI Probe Results", MB_OK | MB_ICONINFORMATION);

    if (srv) srv->Release();
    ctx->Release();
    dev->Release();
    sc->Release();
    return 0;
}
`;
}

export function generateWinlatorReadme(): string {
  return `====================================================================
  BCn Bench - Native Windows & Winlator GPU Benchmark Guide
====================================================================

This kit includes unified Windows executables in both x64 and x32
architectures (BCnBench_x64.exe & BCnBench_x32.exe) with built-in
Direct3D 9, Direct3D 11, and Direct3D 12 backends, plus mipmapped
.DDS test textures and OpenGL fallback tools.

1. FASTEST METHOD (Ready-to-Run DX9 / DX11 / DX12 .EXE):
   - Copy BCnBench_x64.exe (64-bit) or BCnBench_x32.exe (32-bit) to your
     Android Downloads folder (mounted as D:\\ in Winlator).
   - Double-click the executable to open the Classic Light Launcher:
     use the Graphics API selector to choose Direct3D 9, Direct3D 11,
     or Direct3D 12, then click Run Verification or Run 3D Benchmark.
   - Or run from CLI: BCnBench_x64.exe --full --api=dx9|dx11|dx12
   - Outputs are separated by API and architecture so nothing overwrites:
     BCnBench_DX9_x64_RESULT.txt, BCnBench_DX11_x64_RESULT.txt,
     BCnBench_DX12_x64_RESULT.txt (and _x32_ / _Report.txt variants).
   - During 3D Benchmark: keys 1-5 switch RGBA8/BC1/BC3/BC5/BC7,
     B re-runs the automated sweep, S saves the report, Esc returns.

2. OPENGL / WGL FALLBACK + DDS TEXTURE VERIFICATION:
   - Keep the "textures\\" folder (test_bc1.dds, test_bc3.dds, test_bc5.dds, test_bc7.dds)
     next to BCnBench_GL.bat.
   - Double-click BCnBench_GL.bat to compile & run the OpenGL WGL test window using
     Wine Mono's built-in csc.exe.

Recommended Winlator Settings:
- Graphics Driver : Turnip (Adreno) or VirGL depending on your Android GPU
- DX Wrapper      : DXVK 2.x (DX9/DX11) and VKD3D-Proton (DX12)
- Box64 Preset    : Performance
`;
}

export interface PrebuiltExeVariants {
  x64?: Uint8Array;
  x32?: Uint8Array;
}

export function buildWindowsBenchmarkKitZip(
  preset: TexturePresetId,
  resolution: 256 | 512,
  prebuiltExes?: PrebuiltExeVariants
): Uint8Array {
  const texSet = generateProceduralTextureSet(preset, resolution);
  const formats: BcnFormatId[] = ['BC1', 'BC3', 'BC5', 'BC7'];

  const entries: ZipEntryInput[] = [
    { path: 'BCnBench_GL.bat', data: generateWindowsBatchLauncher() },
    { path: 'BCnBench_GL.cs', data: generateWindowsCSharpBenchmark() },
    { path: 'native_cpp/BCnBench_DDSProbe.cpp', data: generateCppD3D11Benchmark() },
    {
      path: 'native_cpp/build_mingw.bat',
      data: `@echo off\ng++ -O2 -std=c++17 BCnBench_DDSProbe.cpp -ld3d11 -ldxgi -lgdi32 -mwindows -o ..\\BCnBench_DDSProbe.exe\necho Built BCnBench_DDSProbe.exe\npause\n`,
    },
    {
      path: 'native_cpp/CMakeLists.txt',
      data: `cmake_minimum_required(VERSION 3.16)\nproject(BCnBench LANGUAGES CXX)\nset(CMAKE_CXX_STANDARD 17)\nadd_executable(BCnBench WIN32 BCnBench_DDSProbe.cpp)\ntarget_link_libraries(BCnBench d3d11 dxgi gdi32)\n`,
    },
    { path: 'README_WINLATOR.txt', data: generateWinlatorReadme() },
  ];

  if (prebuiltExes?.x32 && prebuiltExes.x32.byteLength > 0) {
    entries.unshift({ path: 'BCnBench_x32.exe', data: prebuiltExes.x32 });
  }
  if (prebuiltExes?.x64 && prebuiltExes.x64.byteLength > 0) {
    entries.unshift({ path: 'BCnBench_x64.exe', data: prebuiltExes.x64 });
  }

  for (const fmt of formats) {
    const srcRgba = fmt === 'BC5' ? texSet.normalRgba : texSet.albedoRgba;
    const encoded = encodeBcnTextureWithMipmaps(fmt, srcRgba, texSet.width, texSet.height, true);
    const ddsBytes = buildDDSFile(encoded);
    entries.push({
      path: `textures/test_${fmt.toLowerCase()}.dds`,
      data: ddsBytes,
    });
  }

  return createZipArchive(entries);
}
