# 4:2:0 decode second-pass optimization report

Branch `decfast2`, files `src/jpegcolordec.rt` and `proofs/Invariants.antt`.
No changes to `jpegbits`, `jpeggraydec`, `imapply`, `jpegcolorenc`, fixtures,
or specs. Proved `//:uhdr` verdict green; `//:uhdr.dev` trial green.

## Changes

- **Pass-2 IDCT SIMD**: pass 1 stays 8-lane i32; its eight row vectors are
  transposed in registers with three interleave stages into eight column
  vectors; the 1-D ISLOW kernel and range mask now run once on i32x8 lanes
  (all eight rows in parallel), then the byte results are transposed back and
  written as eight 8-byte rows. No `[i32;64]` workspace remains; the existing
  `maxd > 35000` fallback to proved `idct_islow_into` is unchanged (pass-1
  wrapped i32 intermediates stay in range; pass 2 only needs low 10 bits of
  `(x + 131072) >> 18`, preserved by wrapping i32).
- **Fused 4:2:0 render**: removed the per-row `cbrow`/`crrow` Vec buffers.
  The 16-pixel SIMD block does h2v2 vertical colsum + horizontal fancy blend
  and 8-lane i32 fixed-point YCbCr->RGB, packs eight RGBA pixels as u32x8 and
  stores 32 bytes directly (twice per block). Boundaries and the scalar tail
  convert and store directly via `store_rgba`. Loop invariants in
  `proofs/Invariants.antt` updated (no `cbrow`/`crrow` or `loop-x`), and
  `store_rgba` / `render_420_block16` gained length-preservation ensures.
- **Entropy AC fast path**: local `huff_decode_fb_wide` keeps the 8-bit LUT
  hit first, then when 16 bits are buffered peeks them and checks canonical
  code lengths 9..16 unrolled using `counts`, `dec_first9`, `dec_valptr8`,
  consuming the matched length directly; when 16 bits are unavailable
  (marker/restart/end) it delegates to the exact `huff_decode_fb_fast`, so
  bitstream consumption and failure behaviour are unchanged.
- **Placement**: hoisted per-MCU component block origin (`mcu*8`) in
  `decode_comp_blocks_fast`; an unrolled full-block store experiment was
  reverted because it did not improve timings (code-size/I-cache cost).

## Verification

- `verify/jpegcolordec` fixtures: all 420/444/422/440 + DRI cases
  `exact=true`, `diff_pixels=0`, `diff_bytes=0`, `max_diff=0`; bad streams
  rejected.
- `verify/colordiff`: 96 deterministic cases, 0 nonzero decoder diffs
  (byte-exact vs libjpeg shim on 4:2:0 and 4:4:4, plus pure encoder roundtrip).
- `bazel build //:uhdr --jobs=1`: republished green, including all proofs.

## Measurement (O3 whole-program, `taskset -c 5`, 15 interleaved rounds)

Same 512x512 q90 synthetic 4:2:0 fixture (`bench/purejpeg`), baseline binary
built before any source change vs final binary, alternating order:

| Kernel | Build | min ns/px | median ns/px | change (min / med) |
|---|---|---:|---:|---:|
| `dec_color_pure` 4:2:0 | before | 5.592 | 5.771 | — |
| `dec_color_pure` 4:2:0 | after | **4.815** | **5.055** | **-13.9% / -12.4%** |
| `dec_gray_pure` control | before | 3.567 | 3.734 | — |
| `dec_gray_pure` control | after | 3.535 | 3.695 | -0.9% / -1.0% (noise) |

## Remaining

- Entropy/AC still the largest share (~40%); full wide LUT and refill loop
  restructuring remain, but `jpegbits` is outside this task's file ownership.
- Pass-1 IDCT still scalar coefficient loads/quant multiply plus two in-register
  transposes; further gains would need fusing pass 1/2 or 16-bit lanes.
- Placement still calls general `write_plane_block` with per-row guards; a
  compact full-block fast path without code-size blowup is possible.
