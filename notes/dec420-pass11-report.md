# dec pass 11 report (branch decfast11)

Base `b9491ac`. Ratio-specialized 4:4:4 / 4:2:2 / 4:4:0 decoder placement and
sparse IDCT fast paths, with measured improvements on all gradient/dense/real
fixtures for all four sampling ratios. All fixtures and DRI streams remain
byte-exact vs the libjpeg shim; full `//:uhdr` theorem verdict green with no new
axioms and no weakened contracts.

## Changes kept

1. **Full-block placement in the 444 / 422 / 440 fast MCU loops
   (`src/jpegcolordec.rt`).** Each loop validates padded plane extents once at
   entry and now writes each decoded 8x8 block with `write_block_full` using
   precomputed block origins and `checked_add` bound computations instead of
   per-row guarded `write_plane_block` calls. 4:2:2 and 4:4:0 hoist the
   `7 * pw` row-span constants with `checked_mul` once before the loop. 4:4:4
   keeps its natural-arithmetic bounds and checked plane-2 bound.
2. **Out-of-line per-block decode wrapper (`decode_block_call`)** for the
   4:2:2 and 4:4:0 MCU loops keeps the four/five inlined block-decode bodies
   out of their hot instruction footprint while 4:2:0 / 4:4:4 keep direct
   inlining. The wrapper carries the same exact output ensures as
   `decode_block_fast`.
3. **Shared sparse-IDCT and zero-DC fast paths (`src/jpegcolordec.rt`).**
   `classify_sparse` tests rows 1..7 all-zero (row-only) and columns 1..7
   all-zero (column-only) with one vector OR pass; `idct_fast_into` dispatches
   to the existing row-only path or new `idct_col_only_into` (exact 32-bit
   scalar ISLOW first-column pass then collapsed horizontal rounding, gated by
   the same `maxd <= 35000` guard). `idct_row_only_into` adds an exact
   single-DC uniform-block shortcut; `decode_block_fast` skips the extended
   DC read when the Huffman category is zero (DC diff = 0). These shared paths
   benefit all ratios, including 4:2:0.
4. **Proofs / loop invariants (`proofs/Invariants.antt`).** The `loop-rem_l`
   records for `decode_mcus_444_fast`, `decode_mcus_422_fast` and
   `decode_mcus_440_fast` now carry plane-length preservation, per-plane
   padded extent bounds (`x*max/y*max ≤ pw/ph`) and `need = pw*ph ≤ plane.len`
   facts needed to discharge the `write_block_full` precondition at each
   checked bound. No new goals remain; all existing invariants and contracts
   unchanged.

## Measurements: 15 interleaved pinned-core O3 before/after

Same updated bench source built from base `b9491ac` (`before_perf`) vs this
pass (`after_perf`), alternating order each round on core 9 (`taskset`), 15
rounds; `dec_color` gradient/dense/real for 420/444/422/440, `dec_gray_pure`
control, libjpeg shim controls, and pipeline E2E `dec_pure` / `dec_pure_444` /
`dec_shim`. Paired per-round ratio A/B is primary (B faster when >1); raw
medians shown for reference. All `chk`, `bad=0`, `warm_len` and `len_sum`
matched before/after and shim; raw JSON:
`/home/mgt/.hermes/cache/scratch/decfast11/final_ab_15_raw.json`.

| Line | Before med | After med | Paired ratio A/B | Change (paired) |
|---|---:|---:|---:|---:|
| `dec_color_pure420` (420 gradient) | 2.032 ms | 1.990 ms | 1.0213 | **-2.1%** |
| `dec_color_pure420_fill` (420 dense) | 0.670 ms | 0.653 ms | 1.0217 | **-2.6%** |
| `dec_color_pure420_real` (420 real) | 0.968 ms | 0.935 ms | 1.0355 | **-3.4%** |
| `dec_color_pure` (444 gradient) | 3.795 ms | 3.685 ms | 1.0319 | **-2.9%** |
| `dec_color_pure_fill` (444 dense) | 1.051 ms | 1.000 ms | 1.0508 | **-4.9%** |
| `dec_color_pure444_real` (444 real) | 1.325 ms | 1.184 ms | 1.1199 | **-10.7%** |
| `dec_color_pure422_grad` (422 gradient) | 2.668 ms | 2.569 ms | 1.0398 | **-3.7%** |
| `dec_color_pure422_fill` (422 dense) | 0.725 ms | 0.689 ms | 1.0517 | **-4.9%** |
| `dec_color_pure422_real` (422 real) | 1.102 ms | 1.032 ms | 1.0656 | **-6.4%** |
| `dec_color_pure440_grad` (440 gradient) | 2.532 ms | 2.413 ms | 1.0458 | **-4.7%** |
| `dec_color_pure440_fill` (440 dense) | 0.709 ms | 0.674 ms | 1.0426 | **-5.0%** |
| `dec_color_pure440_real` (440 real) | 1.132 ms | 1.030 ms | 1.1003 | **-9.0%** |
| `dec_gray_pure` control | 49.04 µs | 50.30 µs | 0.9690 | +2.6% (tiny-control noise) |
| `dec_pure` (420 pipeline E2E) | 10.52 ns/px | 10.38 ns/px | 1.0125 | **-1.3%** |
| `dec_pure_444` (444 pipeline E2E) | 17.24 ns/px | 16.88 ns/px | 1.0212 | **-2.1%** |
| `dec_shim` (control) | 9.95 ns/px | 9.99 ns/px | 0.9930 | +0.4% (noise) |

Libjpeg shim controls (`dec_color_shim*` 420/422/440/444 gradient/fill/real)
were flat within ±0.6%; output checksums/lengths identical before/after on every
line. Every ratio improves on gradient, dense and real fixtures, with the
largest paired gains on real 444 (-10.7%), real 440 (-9.0%) and real 422
(-6.4%).

## Verification

- `bazel run //:uhdr.dev --jobs=1 -- --only jpegcolordec`: `uhdr passes its
  trial` (then full `bazel build //:uhdr --jobs=1`: green full theorem verdict,
  no new axioms).
- `verify/jpegcolordec`: all 420 (x1/x2/x3/x5), 444, 422, 440 and all five
  DRI restart fixtures `exact=true` (`diff_bytes=0`, `max_diff=0`); truncated
  and grayscale streams rejected (`bad_ok=true`); summary
  `420=[true×7] 444=[true true] 422=true 440=true dri=[true×5]`.
- `verify/colordiff` (`verify/colordiff/run.sh`): 96 cases, `A420 exact=96`,
  `A444 exact=96`, pure decoder/encoder self-consistency `96 exact`, 0 diff
  bytes; generated summary identical to the base `last_run_summary.txt`
  (zero diff).
- `verify/purerun`: 420 len 2942/2983, 444 len 3123/3117, exact 1024/884,
  `pure_vs_shim total=0`, `guards_ok=true`.
- Bench fixtures: all gradient/dense/real lines `bad=0`; `chk`, `warm_len`,
  `len_sum` and stream/pixel lengths identical before/after and match shim.
