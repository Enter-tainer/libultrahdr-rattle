# Pure color encoder pass 4 (`colenc-opt4`): i32 FDCT split pass, batched fill fallback, byte extraction

Scope: `src/jpegcolorenc.rt`, `src/jpegifdct.rt`, `proofs/Invariants.antt`
(loop invariant records), plus one regression case in
`verify/jpegcolorenc/src/main.rt`.  Base = HEAD `679e1fc`; candidate =
this tree.  512x512 synthetic RGBA fixture, quality 90, Rattle O3
whole-program, 15 interleaved pinned-core (`taskset -c 5`) rounds.
Raw log and binaries: `/home/mgt/.hermes/cache/scratch/encfast4/`
(`base_o3`, `final_o3`, `final_ab_raw.txt`).

Host was heavily loaded by sibling worktrees/proof builds (`loadavg` ~15-16),
so individual samples are noisy: the unchanged gray control moved from
0.46x to 2.14x paired per-round in the saved raw log.  Absolute values are
~1.5-2x the quiet-host numbers; treat the before/after ratios as order of
magnitude on a loaded host.

## Before/after (`bench/purejpeg`, O3 ns/px; 15 interleaved rounds)

Saved run (`final_ab_raw.txt`):

| kernel | before min / med | after min / med | min change | med change |
|---|---:|---:|---:|---:|
| `enc_gray_pure` (control) | 5.452 / 8.507 | 4.610 / 8.515 | -15.4% (noise) | +0.1% (flat) |
| `enc_color_pure` (4:4:4) | 12.638 / 16.236 | **10.543 / 12.895** | **-16.6%** | **-20.6%** |
| `enc_color420_pure` (4:2:0) | 8.837 / 9.229 | **4.230 / 8.082** | **-52.1%** | **-12.4%** |

A second 15-round run in the same loaded-host window gave gray 5.900/8.322
-> 5.839/8.185 (flat), color 12.586/14.206 -> 9.879/10.738 (**-21.5% min
/ -24.4% med**), 420 6.436/8.771 -> 3.885/5.484 (**-39.6% min / -37.5%
med**).  Paired per-round median ratios in the saved log were color -14.8%,
420 -12.6%, gray +0.4%.  Direction is consistent: large win, exact gain
obscured by host noise.

Fixture output lengths/sample checks are unchanged (`gray_bytes=66762`,
`color_bytes=86478`; pure warm lengths unchanged; full `KERNEL` lines minus
timing fields diff clean between `base_o3` and `final_o3`).
`verify/jpegcolorenc`: all existing 4:4:4 hashes
(8x8/17x13/23x11) and 4:2:0 hashes
(8x8/17x13/23x11/5x3/1x1/32x32/33x17) identical to baseline,
`guards_ok=true` for both, `simd_rgb_exhaustive_2p24_bad=0`.  New
`COLORENC 32x32` case hash `72f9ba2404537910` (that image has 3 near-guard
pixels, exercising the 4:4:4 batched fallback; batched and per-row fallback
temporary builds produce the same hash).  `verify/jpegifdct`:
`c_vector diff=0`, `fast_diff=0`, `oor_diff=0`, gray 2551/2551,
color444 5862/5862, color420 valid 3305 bytes (same prefix 828)
unchanged.  `bazel run //:uhdr.dev` prints `uhdr passes its trial.`;
`bazel build //:uhdr` completes the full proof/typing verdict successfully
(30 actions, 393.7s on loaded host; all proofs green, no new axioms, no
existing ensures weakened).

## Kept changes

- 32-bit coefficient pipeline (`src/jpegcolorenc.rt` / `src/jpegifdct.rt`):
  - `pub type JIBlock32 = [i32; 64]`; `fdct_islow_fast_i32_into` reads eight
    i32x8 rows (range guard `|x+128|&~255 == 0`, cold
    `fdct_islow_i32_slow_into` for out-of-range), runs the LL&M forward pass
    and writes directly into caller `out: &mut [i32; 64]`.
  - 4:4:4 `encode_mcu_color` and 4:2:0 `encode_mcu_color_420` now fill
    `JIBlock32` arrays (`fill_blocks_color` / `fill_blocks_color_420`) and call
    `encode_block_blk32` with a caller-reused `scratch: &mut [i32; 64]`,
    removing i64->i32 casts and block copies from the hot path.  Old i64
    `encode_block_blk`/edge paths remain for fallbacks.
  - `quantize_block_bounded`: 8-lane split-magic Q20 reciprocal quantization
    (`z = ((sum*mh + ((sum*ml)>>16))>>16)`, one-step `z*8q > sum` correction)
    for legal bounded coefficients (`|coef| <= 8192`), in place; out-of-domain
    blocks keep the scalar exact path.  Loop invariant record
    `jpegcolorenc-quantize_block_bounded` added.
  - FDCT pass 1 is expressed explicitly as two inlined i32x4 butterflies
    (`fwd_kernel_v4` on `cols[i].extract::<0,4>()` / `<4,4>()`) and rejoined
    by `join4_i32` (`lo.shuffle(hi, [0..7])`), avoiding LLVM's 8-lane split
    legalization on pass 1 while pass 2 stays 8-lane ymm.  Only ~1-3% of total
    time; kept because measured and code is deterministic.
- Fill fast path (`src/jpegcolorenc.rt`):
  - `ycbcr8_row_fast_only` extracts RGBA bytes via
    `u32x8::from_le_bytes(raw: u8x32)` and shifts/masks (one ymm load, 3
    shifts, 3 masks) instead of 3 swizzles / 6 pshufb masks + zero-extends.
  - Exhaustive proof-by-test showed Q20 Cb/Cr bytes always equal the binary32
    scalar chain over all 2^24 RGB triples, and Y Q20 raw is a convex
    combination in [0,255]; only the Y near-rounding band needs the scalar
    fallback, and only Cb/Cr need the 256->255 upper clamp (`y` clamp removed,
    `max(0)` removed).  `simd_rgb_exhaustive_2p24_bad=0` confirms this.
  - 4:4:4 `fill_blocks_color_interior` now accumulates the 8-row Y near mask
    into a u64 and takes **one** cold `fill_blocks_color_fix_rows` call after
    all rows are stored (recomputes only flagged rows via scalar fallback).
    Removes per-row branch/call splitting and lets constants stay in ymm
    registers across rows.
  - 4:2:0 `fill_quadrant_color_420_interior` similarly accumulates 8 pixel-row
    near flags (u64) and calls cold `fill_quadrant_color_420_fix_rows` per
    quadrant, recomputing flagged row pairs and their chroma cell row.
  - Invariant records:
    `jpegcolorenc-fill_blocks_color_fix_rows` (loop-y <= 8, measure 8-y),
    `jpegcolorenc-fill_quadrant_color_420_fix_rows` (loop-cy <= 4, measure
    4-cy), plus `jpegifdct-fdct_islow_i32_slow_into` (loop-i <= 64).
  - `verify/jpegcolorenc`: added 4:4:4 32x32 case to cover near-guard pixels
    in the batched path (3 near pixels in that image).

## Measured and reverted / diagnostic

- `transpose8_i32` `#[inline(never)]`: color +7.7% med / 420 +6.1% in 9
  rounds; reverted to `inline(always)`.
- `ycbcr8_row_simd` `#[inline(never)]` (v14 vs v13): color +1.7% med, 420
  +9.1% med (32 row calls/MCU in 420); reverted.
- `core::hint::black_box` on the eight pass-1 transposed column vectors:
  ~2% slower; reverted.
- Splitting the raw RGBA extraction into two u8x16 halves with swizzle (v17):
  identical instruction count/neutral timing; reverted.
- Differential/removal diagnostics (not committed): replacing the 4:4:4
  interior row conversions with constant vectors showed fill was ~40% of
  color encode before this pass's fill changes (nofill -0.48x vs v11),
  motivating the guard/clamp/extraction/batching work; removing quant from
  v5 showed quant ~17% of color / 12% of 420.  Noinline/black_box/full
  8-lane pass-1 experiments were discarded.

## Breakdown and remaining

- After this pass the 4:4:4/4:2:0 encoder is dominated by FDCT (pass 1 still
  24 xmm multiplies with many constant spills; pass 2 12 ymm multiplies),
  quantization (8-lane loop with reciprocal table + range guard), AC symbol
  emit (per-block byte stores, capacity checks, 0xFF stuffing), and the
  remaining fill/row stores.  With host load ~16 the ratio measurements are
  noisy; quiet-host absolute numbers from pre-#136 were 444 8.84/9.33,
  420 4.88/5.37, gray 3.47/3.63 ns/px.
- Remaining opportunities not attempted/measured: zero-init of 256B block
  scratch (inspected; FDCT needs input rows zeroed but fill overwrites all 64
  samples; would need a cheaper zeroing path/RLE); FDCT pass-1 register
  pressure and constant materialization; AC bitmask emission/bit writer inner
  reallocation checks; `fill_blocks_color_420_edge` scalar edge path
  (~15.8KB, unexercised by the 512 fixture); proof-model gaps:
  `quantize_block_bounded` split-magic exactness is argued (not ensured),
  `fdct_islow_fast_i32_into` exactness is runtime-verified via encoder
  hashes/exhaustive rather than a formal theorem, `ycbcr8_row_fast_only`
  no-clamp/guard-only-Y assumption is validated by the 2^24 runtime
  exhaustive check, not by a machine-checked proof of binary32 equivalence.
