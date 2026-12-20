# 4:2:0 decode third-pass optimization report

Branch `decfast3`, files `src/jpegcolordec.rt` and `proofs/Invariants.antt`
(no changes to `jpegbits`, `jpegislow`, specs, fixtures, or other tasks).
`bazel run //:uhdr.dev` trial green; `bazel build //:uhdr` full verdict green.

## Changes

- **Entropy / AC fast path**: local `refill24` batches one to three unstuffed
  bytes into the 32-bit pending buffer in a single shift/OR, delegating only
  on 0xFF/end cases to the proved exact `fb_fill_up_to`; `read_ext_fb` consumes
  magnitude bits straight from the pending buffer when enough bits are present.
  `huff_decode_fb_wide` now checks a 16-bit second-level decode table after
  the existing 8-bit LUT miss, consuming matched lengths 9..16 directly; the
  unrolled canonical 9..16 walk moved out of line (`huff_decode_long_walk`) as
  the exact malformed/incomplete-table fallback. The 16-bit table is built
  once per unique AC DHT id (shared chroma table reused) via `build_wide_lut`.
  Faithful tests replaced `if sh==0` branches with masks.
- **Fused 4:2:0 render**: per output row, `build_colsum_pad` precomputes the
  vertical 3:1 colsum into a padded `u16` row with both boundary columns
  clamped (16-lane `u16x16` chunks plus 8-lane tail); `render_420_block32`
  does the horizontal 3:1 fancy blend on 16-lane `u16x16` colsum windows and
  four 8-lane RGB packs, `render_420_block16` handles 8-pair remainders, and a
  single uniform padded scalar loop covers odd widths/tails. All pair
  positions are now uniform (no separate boundary pixel formulas) and aligned
  512x512 rows run entirely in vector blocks. Byte-identical to the previous
  fused renderer.
- **MCU / placement arithmetic**: `decode_comp_blocks_fast` rejects
  `geom.h/v > 2` and uses the `h/v <= 2` block coordinate bit patterns
  instead of runtime divide/modulo; `decode_mcus_fast` tracks incremental
  `mx/my` counters (removing per-MCU div/mod). Block-origin hoisting and
  `write_plane_block` unchanged.
- **IDCT**: kept the #127 pass2 SIMD path unchanged. A second vectorized
  i32 transpose + `u8x32` deinterleave pack was tested, verified bit-exact,
  and measured ~10% slower overall (extra transpose/swizzle cost), so it was
  reverted.

## Verification

- `verify/jpegcolordec`: all 420 (incl. x1/x2/x3/x5), 444, 422, 440 and all
  five DRI restart fixtures `exact=true`, `diff_pixels=0`, `diff_bytes=0`,
  `max_diff=0`; bad/truncated/unsupported inputs still rejected.
- `verify/colordiff`: 96 deterministic cases, 0 nonzero decoder diffs.
- `bazel run //:uhdr.dev`: passed trial. `bazel build //:uhdr --jobs=1`:
  republished green (all proofs; new loop measures/invariants in
  `proofs/Invariants.antt`).

## Measurement (O3 whole-program, `taskset -c 5`, 15 interleaved rounds)

Baseline binary built at HEAD `42c4abb` before source changes vs final binary,
alternating order; same 512x512 q90 4:2:0 fixture (`bench/purejpeg`):

| Kernel | Build | min ns/px | median ns/px | mean ns/px | change median |
|---|---|---:|---:|---:|---:|
| `dec_color_pure` 4:2:0 | before | 4.550 | 4.581 | 4.595 | — |
| `dec_color_pure` 4:2:0 | after | **4.072** | **4.118** | **4.114** | **-10.1%** (min -10.5%) |
| `dec_gray_pure` control | before | 3.356 | 3.407 | 3.494 | — |
| `dec_gray_pure` control | after | 3.347 | 3.417 | 3.410 | +0.3% (noise) |

## Remaining hotspots (stage-skip attribution, 15 interleaved rounds, core 5)

Approximate median ns/px of the post-pass decoder (final 4.10 ns/px):

- **IDCT/dequant ~1.56 ns/px (~38%)**: pass1/pass2 wrapping i32 SIMD kernel
  plus 8x8 transposes and range masks; byte narrowing/transpose in Rattle's
  lane-lowered SIMD still scalarizes parts of the tail. Further gains need a
  layout change or proof-friendly byte-pack lowering.
- **Entropy + MCU loop + placement ~1.17 ns/px (~28%)**: 16-bit wide LUT
  removes long-code walks on valid tables; remaining cost is bit-buffer
  refills/magnitude consumption, per-symbol commits, and MCU dispatch.
- **Render ~0.53 ns/px (~13%)**: padded colsum + 16-lane blend + 4 RGB packs;
  colsum row build and RGB fixed-point multiplies dominate what remains.
- **16-bit wide LUT build ~0.29 ns/px (~7%)**: 65,536-entry zeroed u16 tables
  per unique AC DHT id; a compact sparse second-level table or sharing
  allocation would cut this.
- **Plane/pixel Vec alloc+zero ~0.23 ns/px (~6%)**, **parse ~0.18 (~4%)**,
  **Huffman table select/build ~0.14 (~3%)**.

Disassembly of the final O3 binary: `decode_comp_blocks_fast` 3,523 insns
(448 ymm, 305 branches; out-of-line from `decode_color_jpeg`), executed render
`render_rows_420` 1,531 insns (339 ymm, including 14 ymm `vpmullw`, 24 ymm
`vpmulld`, 16-lane widening/colsum and 16-pair blend), with the out-of-line
`huff_decode_long_walk` cold fallback.
