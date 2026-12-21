# imapply: clamp-free byte fast path (branch `applyfast5`)

Base HEAD: `b9491ac`. Scope: `src/imapply.rt`, `specs/ImApply.antt`,
`proofs/ImApply.antt`.

## What changed

- Added `BlockApplyQuantBytesOut` in `specs/ImApply.antt`: the returned lane
  is the raw `quantScaledF k255F` value, inside the cast `[0,255]` clip, and
  its u8 cast equals the clamped path's `quantU8f` byte. The existing
  `BlockApplyQuantOut` / `BlockClampQuantOut` contracts are untouched.
- Added `apply_quant8_bytes` in `src/imapply.rt`: same eight apply-factor and
  255-scale lanes as `apply_quant8`, but without the per-lane linear clamp
  (`clampPixelFloatLinearF`) before the quantisation clip. The
  same-gamut branch of `apply_block8_ht` now calls `apply_quant8_bytes` for
  R/G/B; the different-gamut branch keeps `clamp_quant8` unchanged.
- Proved `imapply-apply_quant8_bytes-returns` plus helper lemmas in
  `proofs/ImApply.antt`. The new proof closes byte equality of
  `quantScaledF 255 x` and `quantScaledF 255 (clampPixelFloatLinearF x)` for
  all Float inputs, including signed/unsigned finite values, `±inf` and NaN
  (NaN keeps the same NaN bits from both paths, so the cast is equal), plus
  per-lane SIMD select/cast facts. No existing contract was weakened and no
  axiom was added.

## Measurements (O3 `//bench/purepipeline:purepipeline_perf`, 15 interleaved pinned-core rounds, core 9)

Before = fresh O3 binary at base `b9491ac`; after = this commit. Raw:
`/home/mgt/.hermes/cache/scratch/applyfast5_ab_raw.txt`.

| Line | before med | after med | paired base/after | change |
|---|---:|---:|---:|---:|
| `dec_apply` (ns/call) | 690674.4 | **625101.2** | 1.1052 | **-9.5% (faster)** |
| `dec_pure` (ns/px) | 10.4242 | **10.1769** | 1.0266 | **-2.4%** |
| `dec_pure_444` (ns/px) | 17.0516 | **16.8360** | 1.0130 | **-1.3%** |

Minima: `dec_apply` 688185 -> **622836** ns/call; `dec_pure` 10.365 ->
**10.130** ns/px; `dec_pure_444` 17.004 -> **16.771** ns/px. `dec_shim`
moved -2.5% as it shares the same Rattle apply stage; colour-only controls
were flat (`dec_color_pure420` -0.03%, `dec_color_pure` +0.15%,
`dec_gray_pure` -0.5%). All non-timing fields across all 15 rounds were
byte-identical before/after (`bad=0`, identical lengths/checksums; fixture
bytes `213046/401157/212694`).

## Verification

- `bazel run //:uhdr.dev --jobs=1`: `uhdr passes its trial`.
- `bazel build //:uhdr --jobs=1`: exit 0, full theorem + typing verdict green.
- `bazel run //verify/purerun:purerun_verify`: exit 0; 420 16x16 len=2942,
  17x13 len=2983; 444 16x16 len=3123, 17x13 len=3117; pure-vs-shim exact=
  `1024/884`, total=0/0, `guards_ok=true`.

## Reverts / not kept

- **Different-gamut clamp removal** not kept: the benchmark's same-gamut path
  is the hot path, and removing the post-gamut clamp needs its own `InClip`
  proof for `gamut_convert8`; no measured win was demonstrated, so the branch
  remains on `clamp_quant8`.
- **Geometry/gain speculative edits** not kept: base `b9491ac` already has
  the pass-2 scalar-geometry NaN closure and pass-4 table/gain closures;
  remaining `canon_f32` in the width<8 scalar fallback and `gain_powf8` /
  `exp2` lack the needed metadata finiteness/range hypotheses (or are outside
  the block hot path). Only the quant clamp-free byte path had a proved and
  measured win in this pass.
