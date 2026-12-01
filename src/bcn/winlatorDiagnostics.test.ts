import test from 'node:test';
import assert from 'node:assert/strict';
import { detectDriverHint, evaluateWinlatorReadiness } from './winlatorDiagnostics';
import { buildWindowsBenchmarkKitZip } from './windowsAppGenerator';
import { GpuCapabilities } from './types';

function makeCaps(overrides: Partial<GpuCapabilities> = {}): GpuCapabilities {
  return {
    webgl2Supported: true,
    vendor: 'Qualcomm',
    renderer: 'Turnip Adreno (TM) 740',
    unmaskedVendor: 'Qualcomm',
    unmaskedRenderer: 'Turnip Adreno (TM) 740',
    isSoftwareGl: false,
    driverHint: 'turnip',
    maxTextureSize: 8192,
    maxAnisotropy: 16,
    maxCombinedTextureImageUnits: 32,
    extensions: {
      s3tc: true,
      s3tcSrgb: true,
      rgtc: true,
      bptc: true,
      astc: true,
      etc2: true,
    },
    ...overrides,
  };
}

test('detectDriverHint identifies Turnip, VirGL, Software, and Desktop GPUs', () => {
  assert.equal(detectDriverHint('Turnip Adreno (TM) 730'), 'turnip');
  assert.equal(detectDriverHint('virgl (Mali-G78)'), 'virgl');
  assert.equal(detectDriverHint('Google SwiftShader'), 'software');
  assert.equal(detectDriverHint('NVIDIA GeForce RTX 4060'), 'desktop_gpu');
});

test('evaluateWinlatorReadiness returns optimal when full BCn hardware support and high FPS', () => {
  const caps = makeCaps();
  const verdict = evaluateWinlatorReadiness(caps, [
    {
      format: 'BC1',
      hardwareSupported: true,
      usedFallbackDecode: false,
      encodeTimeMs: 12,
      uploadTimeMs: 1,
      avgFps: 60,
      p1LowFps: 56,
      avgFrameTimeMs: 16.6,
      vramBytes: 65536,
      psnrDb: 34,
    },
    {
      format: 'BC7',
      hardwareSupported: true,
      usedFallbackDecode: false,
      encodeTimeMs: 25,
      uploadTimeMs: 1.5,
      avgFps: 59,
      p1LowFps: 54,
      avgFrameTimeMs: 16.9,
      vramBytes: 131072,
      psnrDb: 42,
    },
  ]);

  assert.equal(verdict.tier, 'optimal');
  assert.equal(verdict.recommendedFormat, 'BC7');
});

test('evaluateWinlatorReadiness returns limited on software renderer', () => {
  const caps = makeCaps({ isSoftwareGl: true, driverHint: 'software' });
  const verdict = evaluateWinlatorReadiness(caps, [
    {
      format: 'BC1',
      hardwareSupported: true,
      usedFallbackDecode: false,
      encodeTimeMs: 10,
      uploadTimeMs: 2,
      avgFps: 18,
      p1LowFps: 12,
      avgFrameTimeMs: 55,
      vramBytes: 65536,
      psnrDb: 34,
    },
  ]);

  assert.equal(verdict.tier, 'limited');
});

test('buildWindowsBenchmarkKitZip creates valid PKZIP header containing launcher, DDS files, and optional x64/x32 exes', () => {
  const dummyExe = new Uint8Array([0x4d, 0x5a, 0x90, 0x00, 0x03, 0x00]); // MZ header stub
  const zipBytes = buildWindowsBenchmarkKitZip('stone_masonry', 256, { x64: dummyExe, x32: dummyExe });
  // PK\x03\x04 local file header signature
  assert.equal(zipBytes[0], 0x50);
  assert.equal(zipBytes[1], 0x4b);
  assert.equal(zipBytes[2], 0x03);
  assert.equal(zipBytes[3], 0x04);
  assert.ok(zipBytes.byteLength > 50000);
  const text = new TextDecoder().decode(zipBytes);
  assert.ok(text.includes('BCnBench_x64.exe'));
  assert.ok(text.includes('BCnBench_x32.exe'));
  assert.ok(text.includes('textures/test_bc7.dds'));
});

