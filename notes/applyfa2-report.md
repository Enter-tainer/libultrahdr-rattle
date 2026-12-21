# imapply: scalar geometry NaN-branch closure and quant clamp analysis (branch `applyfa2`)

Base HEAD: `ab9b73f` (includes #166 table/blend finite closure). Scope: `src/imapply.rt`,
`specs/ImApply.antt`, `proofs/ImApply.antt`.

## What changed

- Removed the remaining scalar geometry `canon_f32` NaN canonicalisation branches:
  - `bilinear_frac_fast` now does raw `sub_raw(coord, idxf)` directly. A new
    `AbsBounded (2 ^ 32) coord` precondition is discharged from the bounded coordinate
    map (`bilinearCoordF_map_abs32`), with `XGeomArgs` carried by `make_x_geom` for its
    missing width argument.
  - `bilinear_channel_fast` now does raw five-arithmetic combination with no final
    `canon_f32`; it takes `Bounded 1` taps and `AbsBounded kFracAbsBound` fractions.
    Callers prove these from `normY8_bounded` on the norm LUT and `xgeom_fx_abs_bounded`
    on precomputed x/y geometry (width/height bounds added to `sample_gain_row`).
- Added proof lemmas in `proofs/ImApply.antt`: `bilinearCoordF_abs32`,
  `bilinearCoordF_map_abs32`, `bilinearFracF_abs_bounded`, `bilinearBottomF_eq_top`,
  plus the channel-returns and geometry/index requires goals. No axioms added, no
  contract weakened.
- Block hot path has no `canon_bits`/`canon_f32`/`canon8` calls left. Remaining
  `canon_f32` uses are the scalar `width < 8` fallback (`apply_factor_pre`,
  `output_linear_pre_ident`), which requires metadata finiteness not present in
  `GainPreMetaOut`; they are outside the block hot path and were left unchanged.

## `quantU8f` clamp absorption analysis (retained clamp, documented)

Fully dropping the first linear clamp in `apply_quant8`/`clamp_quant8` does preserve
bytes (`float_as_unsigned 8` truncation maps both to 0 for negative lanes) but changes
exact Float lane values, so it cannot preserve `BlockApplyQuantOut`/
`BlockClampQuantOut`:

- For `x = -0.001f`, the clamped path gives `quantScaledF k255F 0.0 = 0.5`, while the
  raw path gives `quantScaledF k255F (-0.001) ≈ 0.245`. Both cast to byte 0, but the
  Float lane differs.
- The upper clamp at `kMaxPixelFloatHdrLinearF` is Float-redundant for
  `quantScaledF` (both sides saturate to 255 for finite `x > K`, `+inf`, and NaN is
  unchanged because the comparison is false), but removing it needs a general
  rounding/overflow saturation inequality proof. It is retained rather than weakening
  the exact lane contract; the lower clamp is also required for exact negative-lane
  semantics. No spec refinement was made.

## Measurements (O3 `//bench/purepipeline:purepipeline_perf`, 15 interleaved pinned-core rounds, core 9)

Baseline binary built at `ab9b73f` vs candidate binary; fixture/checksum fields identical
(`bad=0`, `chk=2630` for `dec_pure`/`dec_apply`, `chk=2640` for `dec_pure_444`).
Host was shared/loaded (load ~20-30), so paired ratios are primary; raw data:
`/home/mgt/.hermes/cache/scratch/applyfa2_ab_raw2.txt`.

| Line | before med | after med | paired base/after | note |
|---|---:|---:|---:|---|
| `dec_apply` (ms/call) | 0.7789 | **0.7732** | 1.0114 (**+1.1% faster**) | min 0.754 -> **0.708** ms |
| `dec_pure` (ns/px) | 12.124 | 12.176 | 0.9969 (-0.3%) | flat / layout noise |
| `dec_pure_444` (ns/px) | 19.456 | 19.538 | 1.0012 (+0.1%) | flat |

The scalar geometry table fill is small relative to 262144 pixels, so the measured
gain is only ~1% on `dec_apply` (min 6%), with `dec_pure` and 444 flat.

## Verification

- `bazel run //:uhdr.dev --jobs=1`: `uhdr passes its trial.`
- `bazel build //:uhdr --jobs=1`: full theorem + typing verdict green (all proof goals
  including the new geometry/channel ones checked; zero new axioms).
- `bazel run //verify/purerun:purerun_verify`: exit 0; 420 16x16 len=2942, 17x13
  len=2983; 444 16x16 len=3123, 17x13 len=3117; pure_vs_shim total=0 exact=1024/884;
  `guards_ok=true`.
- `purepipeline_perf` exactness: all 15 rounds `bad=0`, chk 2630 (`dec_pure`,
  `dec_apply`) and 2640 (`dec_pure_444`), identical before/after.
