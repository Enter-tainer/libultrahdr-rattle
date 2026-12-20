# dec420 pass 4 report (branch decfast4)

Base `679e1fc` (after #135 decfast3). Pure-Rattle 4:2:0 colour decoder
`dec_color_pure` optimised while keeping byte-exact outputs and proof-green
`//:uhdr`.

## Changes

- Row-only ISLOW IDCT fast path: detect all-zero natural coefficient rows
  1..7 with a packed `i16x8` OR reduction, then evaluate the 1-D ISLOW row
  transform once and replicate the 8-byte row across the block. Retains the
  `maxd > 35000` fallback to scalar `idct_slow64`.
- Decode Huffman tables: reuse per-DHT `DecHuff` values by table id instead of
  rebuilding, build each 16-bit `wide` LUT with packed `u16x16` fills
  (`fill_wide_vec`) and overlay short-code 8-bit prefixes across their 256
  suffixes (`overlay_short_wide`); the hot 16-bit lookup reads directly from
  the masked prefix once bounds are proved.
- Split the exact canonical Huffman fallback out of line as
  `huff_decode_dec_slow`; keep an 8-bit LUT fast wrapper.
- Branchless nonzero-magnitude sign extension (`extend_signed_nz`,
  `read_ext_fb_nz`) with the value bounds discharged in
  `proofs/JpegColorDec.antt`; proof-friendly i32 subtract+cast keeps the
  i16 cast in range.
- `write_plane_block` full-block fast path hoists row/base bounds and loops
  eight rows through `write_row8`.
- Colour conversion pre-offsets the `-128` chroma bias into fixed-point
  constants (`kr`, `kg`, `kb`) to remove per-pixel offset arithmetic.
- Dropped redundant table-shape requirements from local fast-path contracts
  now that fixed `[u8;16]` counts and `u8` symbols are known from types, and
  added matching invariant records (`fill_wide_vec`, `overlay_short_wide`,
  `huff_decode_dec_slow`, new `write_plane_block` fast loop fields).

## Measurements

O3 build, `taskset -c 2`, 15 interleaved rounds of base and final:

| kernel | base min/med | final min/med |
|---|---:|---:|
| `dec_color_pure` (420 fixture) | 4.068 / 4.095 ns/px | 2.664 / 2.698 ns/px |
| `dec_gray_pure` control | 3.333 / 3.387 ns/px | 3.334 / 3.400 ns/px |

Colour median improves ~34.1% (min ~34.5%); gray control is unchanged within
noise. Host load during runs was ~10-12 across many rounds, so treat individual
stage numbers as approximate. Additive stage-doubling probes on this pass put
the remaining time at roughly: render ~0.71 ns/px, IDCT ~0.38 ns/px,
plane placement ~0.17 ns/px, wide-LUT build ~0.005 ns/px (now negligible),
DHT select/build ~0.03 ns/px, with entropy decode + MCU loop + parse/alloc/
pixel zeroing making up the ~1.4 ns/px remainder.

## Verification

- `bazel build //verify/jpegcolordec:jpegcolordec_verify --jobs=1` and run:
  `summary: 420=[true true true true true true true] 444=[true true] 422=true
  440=true dri=[true true true true true]`, `bad_ok=true` (truncated stream and
  grayscale rejected).
- `bazel run //:uhdr.dev --jobs=1`: `uhdr passes its trial.`
- `bazel build //:uhdr --jobs=1`: full verdict green, no axioms added.

## Remaining

- Render is now the largest single known stage (~0.7 ns/px); the row-buffer
  push variant that avoids pre-zeroing `pixels` measured ~2% slower (copy cost
  exceeded savings) and was reverted.
- Entropy + MCU/setup (~1.4 ns/px) still leads overall; candidates are a
  wider bit-buffer refill state, fewer per-symbol state copies, or table build
  caching. IDCT row-only final pack/range-mask vectorisation and plane
  placement are smaller targets.
