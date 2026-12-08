# BCnBench DX12 bug list

From the first full DX12 verification run under Bannerlator + DXVM 0.5.6
(`BCnBench_DX12_x64_RESULT.txt`: pass=70 fail=10 skipped=8).
BC5 failures are wrapper-side and intentionally not listed here.

## BUG-1: Phase 2 root signature tests fail at shader compile

Evidence:

```
sim_phase2_rootsig_tables_64dw  ok=0 reason=compile_failed ms=0
sim_phase2_rootsig_inline_desc  ok=0 reason=compile_failed ms=0
```

Findings:

- No error appears in `vkd3d-proton.log` or the wrapper log, and both
  cases take 0 ms: compilation fails inside BCnBench before any
  pipeline creation reaches Vulkan.
- Most likely cause: the rootsig quad HLSL uses SM6-only constructs
  but is compiled through the SM 5.1 `D3DCompile` path (the same path
  the legacy matrix uses).

Fix options:

- Preferred: rewrite the quad shader in SM5-compatible HLSL (plain
  cbuffer + Texture2D + SamplerState). The rootsig test needs nothing
  SM6-specific; the 64-dword constants and descriptor tables are
  exercised by the root signature itself, not by shader features.
- Alternative: compile the quad shader to a bundled DXIL blob like
  the Phase 1 compute shader.

Verify: both rows become `ok=1` with matching readback.

## BUG-2: Phase 4 indirect tests reported as FAIL on a platform limitation

Evidence:

```
sim_phase4_indirect_basic       ok=0 reason=indirect_setup_failed
sim_phase4_indirect_predicated  ok=0 reason=indirect_setup_failed
sim_phase4_indirect_multidraw   ok=0 reason=indirect_setup_failed
vkd3d: d3d12_command_signature_create: Device generated commands is not supported by implementation.
```

Findings:

- vkd3d-proton 3.1 implements `ExecuteIndirect` through
  `VK_EXT_device_generated_commands`. Mali does not expose it, so
  command signature creation fails. This is a platform limitation of
  the whole stack, not a BCnBench defect and not wrapper-fixable for
  milestone A.

Fix:

- When command signature creation fails, emit the three Phase 4
  rows as `skipped=1 reason=device_generated_commands_unsupported`
  instead of `ok=0`, and do not count them in `required_skipped`
  (same treatment class as Phase 8 informational skips).
- Add a Phase 8 caps row for device-generated-commands support so
  the GUI can show why Phase 4 is skipped.

Verify: rerun shows three skipped rows with that reason and the
summary fail count drops by 3.

## BUG-3: Phase 5 ClearUAV on a texture does not read back

Evidence:

```
sim_phase5_clear_uav_buf  ok=1
sim_phase5_clear_uav_tex  ok=0 note=rgba=0/0/0/0 reason=clear_uav_tex_mismatch
```

Findings (check in this order):

1. Fence discipline: is there a fence signal + wait between the
   clear dispatch and the readback copy? The buffer variant passing
   suggests the texture path may copy before the clear completes.
2. UAV view correctness: typeless texture needs a UAV view with an
   explicit format (e.g. R8G8B8A8_UNORM) on the right array slice.
3. Readback copy: `CopyTextureRegion` placed footprint row pitch for
   textures differs from the buffer case; a wrong pitch reads zeros
   from padding. Log the clear value written and scan the readback
   buffer for the first non-zero offset to localize it.

Verify: row becomes `ok=1` with readback matching the clear value.

## BUG-4 (minor, cosmetic): Sampler feedback tier printed as raw enum

Evidence: Phase 8 Caps shows `SamplerFeedbackTier: SUPPORTED (90)` and
the RESULT note is `tier=90`.

Fix: decode the enum in the report (0 = NOT_SUPPORTED, 90 =
TIER_0_9, 100 = TIER_1_0) so the printed tier is self-explanatory.

## Not BCnBench bugs (for the record)

- BC5_UNORM / BC5_SNORM delta failures (main matrix and Phase 7):
  wrapper ASTC transcode precision, tracked on the DXVM side.
- `sim_phase1_heap_1m not_run`: correct behavior without
  `--dx12-heavy`.
- Phase 8 mesh/VRS/raytracing skips: correct probe-only behavior.
