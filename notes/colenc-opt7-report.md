# Color encoder optimization pass 7 (encfast7)

Base: HEAD `dd498d7` (pass 6 / shim / proofs state). Worktree branch `encfast7`.

Fixture and harness: Rattle O3 whole-program. Pipeline breakdown timed by
`//bench/purepipeline:purepipeline_perf` (SDR gradient for colour stages; dense
`(i*37+11)%256` fill fixture for `*_fill` lines) and standalone kernels by
`//bench/purejpeg:purejpeg_perf` on both fixtures (dense fill and shared SDR
gradient).  Final A/B used 15 interleaved rounds pinned to core 9 (`ab.py` in
scratch), medians below.  Host was shared with sibling proof/rattle jobs
(loadavg ~20-40) during the run; controls (shim/gray/dec and dense fill
stages) were flat within ~1%, and paired per-round medians are listed too.

## Result

- Kept win: gradient colour encode after/ before **420 -7.1%** pipeline
  (`enc_color_pure420` 1.600 -> 1.486 ms), **444 -6.8%** (`enc_color_pure`
  2.949 -> 2.747 ms); standalone gradient kernels **420 -8.2%**
  (6.14 -> 5.64 ns/px = 1.479 ms), **444 -9.0%** (11.36 -> 10.34 ns/px =
  2.711 ms).  End-to-end `enc_pure` **-7.1%** (2.503 -> 2.325 ms) and
  `enc_pure_444` **-6.1%** (3.882 -> 3.646 ms).
- No regression on dense fill fixture or controls: standalone dense 420
  `enc_color420_pure` 0.18% / paired 0.06% (2.66 -> 2.66 ns/px), dense 444
  `enc_color_pure` -0.65% / paired -0.6% (4.62 -> 4.59 ns/px); pipeline
  `enc_color_pure420_fill` +0.13%, `enc_color_pure_fill` -0.54%; gray
  control flat; shim controls flat.
- All output bytes unchanged (fixture hashes, pipeline/purejpeg non-timing
  logs byte-identical before/after; verify harnesses below).

## Profile on gradient fixture (current before change)

Temporary skip experiments on the standalone build isolated the gradient
420 colour stage: fill-only (skip FDCT/quant/DC/AC) 0.766 ns/px (~0.20 ms),
skip-AC (fill + FDCT+quant + DC) 1.866 ns/px (~0.49 ms), full 5.73 ns/px
(~1.48 ms at the time).  So AC entropy emission is ~3.86 ns/px (~68%,
~1.01 ms) and FDCT+quant+DC ~0.29 ms, fill ~0.20 ms.  The AC chain was the
target; fill/FDCT were also inspected wave-by-wave.

## Kept changes

1. **DC/AC glue uses one accumulator and the 8-byte flush helper**
   (`src/jpegcolorenc.rt`):
   - New `put_symbol_acc_fast(bytes, acc, nacc, ...)` appends one Huffman
     symbol + amplitude bits directly to the 64-bit pending accumulator state
     `(Vec<u8>, u64, u32)`; common fast case combines `shifted | amp` and emits
     the top 8 bytes via `flush_acc(..., 64)` when `nacc+n >= 64`, returning
     the low remainder bits.  Cold/absent/category paths flush to the 7-bit
     writer state and call the existing out-of-line `put_symbol_bits_slow`.
   - `encode_block_blk`/`encode_block_blk32` now append the DC differential
     symbol (`dc_category` + `value_bits_fast` amplitude) through the same
     `put_symbol_acc_fast` and feed the accumulator straight into
     `ac_run_terms_bits`, instead of converting 7-bit writer state ->
     `put_symbol_bits_fast` (put_bits_fast per-byte pushes) -> AC cursor.
     The block end still flushes via `flush_acc` to the exact previous 7-bit
     writer state, so bit-stream boundaries and output bytes are identical.
   - `ac_run_terms_bits` now operates on the accumulator state directly (no
     internal 7-bit conversion/reconstruction); its `nacc` loop invariant
     bound stays `<= 64`.  `scan_row_color*`/`scan_rows_color*`/MCU/block
     helpers carry the same state type; the public encoders convert the
     final accumulated state through `flush_acc` then `jpegbits::flush_bits`.
     No byte boundary changes for 420/444 or any input; semantics are
     bit-for-bit identical for all coefficient/sampling cases.

2. **Cold 0xFF-stuffing flush out-of-line** (`src/jpegcolorenc.rt`):
   - Extracted the byte-by-byte stuffing loop from inlined `flush_acc` into
     `#[inline(never)] flush_stuff_slow(bytes, acc, rem0)` (requires
     `rem0 <= 64`, ensures remainder `< 8`).  The hot 8-byte fast path stays
     inline; all inlined instances shrink sharply (`encode_block_blk32`
     symbol size 0x3e6b -> ~0x1e23 bytes in the trial build), reducing spill
     and i-cache pressure for both dense and gradient paths.  `flush_acc` now
     has no loop; `proofs/Invariants.antt` replaces its loop record with
     `jpegcolorenc-flush_stuff_slow` (`loop-rem <= 64`, measure `rem`).

3. **Fused FDCT+quant pass-1 transpose no-op removal** (`src/jpegifdct.rt`):
   - Removed the identity `join4_i32(cols[i].extract::<0,4>(),
     cols[i].extract::<4,4>())` reconstruct around the first 8x8 transpose in
     `fdct_islow_fast_i32_into` and `fdct_islow_fast_i32_quant_into`; each
     column is already an `i32x8`.  `fdct_islow_fast_i32_quant_into` shrinks
     0xe00 -> 0xdd0 bytes; `verify/jpegifdct` exact vector diffs remain 0.

## Reverted experiments (measured slower, not in tree)

- **128-bit (two-word) pending-bit window**: keeping up to 128 pending bits
  and flushing the top 64 only when an append would exceed 128 (half flush
  frequency) required an extra live `hi` word and larger branch paths.
  Trial A/B was much slower: dense 444 `enc_color_pure` 4.63 -> 7.07 ns/px
  (+52.7%), gradient 444 11.32 -> 13.29 (+17.5%), gradient 420 +2.5%; code
  size doubled 0x3e6b -> ~0x72c0.  Reverted.
- **Carrying complete pending bytes across blocks (removing the block-end
  flush)**: pipeline gradient stages gained more (colour420 -9.5%, colour444
  -5.5%) but dense fill regressed (`enc_color_pure420_fill` +14.2%,
  `enc_color_pure_fill` +8.6%; standalone dense 420 +11.7%, dense 444
  +6.4%).  Reverted to the original block-boundary flush; the kept change
  keeps the shared DC+AC accumulator only within a block and flushes with the
  same boundary as before, giving the gradient win without dense regression.
- Fill-path restructuring: standalone fill kernel lines (`enc_color420_pure`,
  `enc_color_pure`) were kept unchanged as the dense-fixture control/regression
  guard; no fill edit produced a measured win, so none kept.

## Before/after measurements (15 interleaved rounds, core 9, medians)

### Pure pipeline (`//bench/purepipeline:purepipeline_perf`)

| Metric | Before med | After med | After med ms | Paired ratio | Change (med) |
|---|---:|---:|---:|---:|---:|
| `enc_pure` (420) | 9.55 ns/px | 8.87 ns/px | 2.325 | 0.9305 | **-7.12%** |
| `enc_pure_444` | 14.81 ns/px | 13.91 ns/px | 3.646 | 0.9471 | **-6.05%** |
| `enc_shim` (control) | 9.37 | 9.28 | 2.433 | 0.9990 | -0.93% (flat) |
| `enc_color_pure420` (gradient) | 1599551 ns | 1485683 ns | 1.486 | 0.9245 | **-7.12%** |
| `enc_color_pure` (444 gradient) | 2948719 ns | 2746951 ns | 2.747 | 0.9360 | **-6.84%** |
| `enc_color_pure420_fill` (dense) | 703919 ns | 704846 ns | 0.705 | 1.0013 | +0.13% |
| `enc_color_pure_fill` (dense 444) | 1192493 ns | 1186081 ns | 1.186 | 0.9958 | -0.54% |
| `enc_prepare` | 634762 | 634019 | 0.634 | 0.9927 | flat |
| `enc_imggen` | 629273 | 630836 | 0.631 | 1.0028 | flat |
| `enc_gray_pure` (control) | 48807 | 48907 | 0.049 | 1.0043 | +0.20% (flat) |
| `enc_finalize` | 73402 | 71096 | 0.071 | 1.0228 | noise |
| `dec_pure` / `dec_pure_444` | 13.65 / 23.57 | 13.68 / 23.56 | 3.585 / 6.177 | 1.003 / 1.004 | flat |
| `dec_shim` (control) | 11.66 | 11.58 | 3.036 | 0.9965 | flat |

### Standalone kernels (`//bench/purejpeg:purejpeg_perf`, ns/px median)

| Kernel | Before med | After med | After med ms | Paired ratio | Change |
|---|---:|---:|---:|---:|---:|
| `enc_color420_pure` (dense fill) | 2.66 | 2.66 | 0.697 | 1.0006 | +0.18% |
| `enc_color_pure` (dense 444) | 4.62 | 4.59 | 1.203 | 0.9940 | -0.65% |
| `enc_color420_pure_grad` (gradient) | 6.14 | 5.64 | 1.479 | 0.9117 | **-8.18%** |
| `enc_color_pure_grad` (444 gradient) | 11.36 | 10.34 | 2.711 | 0.9110 | **-8.97%** |
| `enc_color_shim` (control) | 2.28 | 2.30 | 0.603 | 1.0062 | flat |
| `enc_gray_pure` (control) | 3.32 | 3.29 | 0.862 | 1.0059 | flat |
| `dec_color_pure` | 2.47 | 2.44 | — | 0.9929 | flat |
| `dec_gray_pure` | 3.65 | 3.61 | — | 0.9977 | flat |

(Times above are medians of the interleaved session; absolute ns are
~5-15% higher than the pass-6 tabulated quiet-host numbers because sibling
theorem jobs ran concurrently; paired ratios and flat controls give the
before/after change.)

## Breakdown / remaining gaps

After the change on the gradient pipeline image (512x512 s=8 q90):
`enc_pure` 2.325 ms = `enc_prepare` 0.634 ms (27%, ~99% `imggen` sampling,
untouched genopt scope) + gradient colour420 1.486 ms (64%) + gray 0.049 ms
(2%) + finalize 0.071 ms (3%) + wrapper ~0.085 ms.  Colour444 stage 2.747 ms.
Within colour420, pre-change skip experiments put AC emission ~1.01 ms
(68%), FDCT+quant+DC ~0.29 ms, fill ~0.20 ms; the kept ~7% colour reduction
comes from the AC/DC glue and flush code shrink (flush/emission branch +
lookup chain remain the bulk), with the dense fill lines flat/improved.
Residual AC chain per symbol is still: `zigzag_nat` load, `qcz` load,
`k_ac_info` load, `fast_len`/`shifted` loads, accumulator shifts and the
64-bit flush every ~8 symbols.  `FDCT pass 1` still lowers as two 128-bit
halves (24 xmm vpmulld), pass 2 has 20 ymm plus quant; not touched further.
Fill conversion/indexing unchanged; no fill edit was a measurable win.

## Verification

- `verify/jpegcolorenc` exit 0: `simd_rgb_exhaustive_2p24_bad=0`,
  `guards_ok=true` both; hashes identical to pass 5/6: 4:4:4 8x8
  `4cf24b45acff660f`, 17x13 `5f766c026b2174c6`, 23x11 q50 `0ce593ee6cd7c6b4`,
  32x32 `72f9ba2404537910`; 4:2:0 8x8 `e09f3001263256ef`, 17x13
  `ebb64530eb3ab8f5`, 23x11 q50 `15f0706d2b672fea`, 5x3 `d0034c98a756de8c`,
  1x1 `e9ec56e0b400eefa`, 32x32 `025ea515928b0e06`, 33x17
  `ab467590bcf69687`; all `PUREDEC420 diff_bytes=0`.
- `verify/jpegifdct`: `c_vector diff=0`, `fast_diff=0`, `oor_diff=0`; gray
  pure/shim `same_bytes=2551`, color444 `5862`, color420 prefix `828/3305`.
- `verify/purerun`: 420 16x16 len=2942/17x13 len=2983; 444 3123/3117; all
  pure-vs-shim exact 1024/884; `guards_ok=true`.
- Pipeline/purejpeg outputs: all non-timing fields/lines (`bad`, `len_sum`,
  `chk`, `warm_len`, fixture lines, E2E/COMP/MICRO checksums) identical
  before/after by diff after stripping timing fields.
- Dev/build green: `bazel run //:uhdr.dev -- --only jpegcolorenc --only jpegifdct`
  passes; full `bazel run //:uhdr.dev --jobs=1` -> `uhdr passes its trial.
  Only a build checks the rest, and gives a verdict.`; full
  `bazel build //:uhdr --jobs=1` -> `Build completed successfully` with
  `uhdr.typing` and `uhdr.tests.theorem` green, no new axioms, no weakened
  ensures, only the `flush_stuff_slow` loop invariant added in
  `proofs/Invariants.antt`.
