# Pure color encoder remaining-cost pass (`colenc420x`)

Scope: `src/jpegcolorenc.rt` plus loop invariants in `proofs/Invariants.antt`
(a `src/jpegifdct.rt` experiment was measured and reverted, see below).
512x512 synthetic RGBA fixture, quality 90, Rattle O3 whole-program,
15 interleaved pinned-core (`taskset -c 5`) rounds, raw output
`/home/mgt/.hermes/cache/scratch/purejpeg_colenc420x_ab_final_raw.txt`.
Host was loaded by sibling worktrees; min and median are both reported and
the interleaved order cancels relative drift.

## Before/after (`bench/purejpeg`, ns/px)

| kernel | before min / med | after min / med | med ms/img | med change |
|---|---:|---:|---:|---:|
| `enc_gray_pure` (control) | 3.032 / 3.056 | 3.016 / 3.054 | 0.801 | -0.08% (flat) |
| `enc_color_pure` (4:4:4) | 12.575 / 12.783 | **10.165 / 10.323** | 2.706 | **-19.24% (1.238x)** |
| `enc_color420_pure` (4:2:0) | 7.818 / 7.930 | **5.691 / 5.774** | 1.514 | **-27.19% (1.373x)** |

Fixture output bytes/lengths are unchanged by construction; all
`verify/jpegcolorenc` hashes (4:4:4 8x8/17x13/23x11 and 4:2:0
8x8/17x13/23x11/5x3/1x1/32x32/33x17), `guards_ok`, `simd_rgb_exhaustive_2p24_bad=0`,
and `verify/jpegifdct` byte-identity checks (gray 2551/2551, 444 5862/5862,
420 valid 3305 bytes) are unchanged.

## Breakdown (micro-harness, min of repeated batches)

Final per-block / per-MCU costs (approx. final stage after reverting the
`fwd_cols` experiment, FDCT ~78 ns/block):

| stage | unit cost | 4:2:0 per image (1024 MCU / 6144 blk) | 4:4:4 per image (4096 MCU / 12288 blk) |
|---|---:|---:|---:|
| fill (RGB→YCbCr + stores + chroma avg) | 420: 307-327 ns/MCU; 444: 95 ns/8x8 MCU | 0.327 ms (21.6%, 1.25 ns/px) | 0.389 ms (14.4%, 1.48 ns/px) |
| FDCT `fdct_islow` | 78 ns/block | 0.479 ms (31.6%, 1.83 ns/px) | 0.958 ms (35.4%, 3.66 ns/px) |
| quantize block | 62 ns/block | 0.381 ms (25.2%, 1.45 ns/px) | 0.762 ms (28.2%, 2.91 ns/px) |
| AC entropy | 42 ns/block (old scalar 67) | 0.258 ms (17.0%, 0.98 ns/px) | 0.516 ms (19.1%, 1.97 ns/px) |
| glue/scan/DC/output | remainder | 0.069 ms (4.6%, 0.26 ns/px) | 0.081 ms (3.0%, 0.31 ns/px) |

`ycbcr8_row_simd` alone is ~7.4-8.2 ns per 8 pixels. Sampled quantized blocks
on this fixture have only ~8 nonzero AC coefficients (of 63), which is why
the bitmask AC path changes the sparse scan from ~67 ns/block to ~42 ns/block.
Gray control (4096 blocks, 0.801 ms): FDCT ~0.319 ms, quant ~0.254 ms,
rest entropy/sampling ~0.228 ms.

## Kept changes

- `ycbcr8_row_simd`:
  - The three Q20 coefficient rows sum to exactly `2^20` (Y) or `0` (Cb/Cr).
    Rewriting around green gives `Y = g*2^20 + (r-g)*313524 + (b-g)*119538`,
    `Cb = off + (r-g)*(-176933) + (b-g)*2^19`,
    `Cr = off + (r-g)*2^19 + (b-g)*(-85262)`: algebraically identical
    modulo 2^32, 4 multiplies + 2 shifts instead of 9 multiplies.
  - Replaced `abs_diff(hv).simd_le(96)` with unsigned wrapped range
    `(frac + 96 - hv) <= 192` (one add + subtract + compare per channel)
    for the same guard condition.
  - Return `u32x8` lanes instead of `u8x8`: avoids scalar u32→u8 lane
    packing; `store_row8_i64`/`store4_i64` widen u32 lanes directly to i64
    (no byte extraction), and `chroma4_avg` uses a 32-bit swapped-pair
    average followed by even-lane selection.
  - `rgb8_row_ycbcr` keeps the old u8-array verification API.
- `ac_run_terms_bits`: build the natural-order nonzero coefficient mask in
  8-lane chunks (`i32x8::simd_ne` + `to_bitmask`) and map set bits through
  the inverse zigzag rank table (`k_zigzag_rank`); emit only nonzero symbols
  with zero-run gap/ZRL and ZRL/EOB tail semantics identical to
  `ac_run_terms_fast`. New loop termination/invariant record in
  `proofs/Invariants.antt` (`loop-i`, `loop-bits`, `loop-zmask`, `loop-gap`,
  `loop-tail`), including wrapping gap arithmetic and `u8` chunk-bit loop.
- `encode_block_blk` marked `#[inline(never)]`: keeps one encoded-block
  body instead of six copies in `encode_mcu_color_420` (MCU body 45 KB → 9 KB),
  measurably faster in the O3 whole-program build despite the call.

## Measured and reverted

- `jpegifdct::fwd_cols` `#[inline(always)]`: `ifdct_islow` micro improved
  (med 78.3 → 76.6 ns/block; min 75.3 → 71.3), but `enc_gray_pure` regressed
  3.31 → 3.79 ns/px (+15%) even though gray code was untouched (changed FDCT
  codegen/function-layout effect). Reverted to `#[inline(never)]`; gray
  control returned to flat.
- Fused clamp+quant single loop: 94 ns/block vs 62 ns (+54%, vectorizer
  loses the 4-lane quant loop); `noclamp` two-loop variant 65 ns vs 62;
  explicit `i64x4` vector clamp probe 33 ns vs ~10-12 ns scalar clamp part.
  Kept the original scalar clamp/cast loop + 4-lane reciprocal quant loop.

## Remaining hotspots / open items

- FDCT is 32-35% of color encode; row pass is scalar and column-pass
  vectorization cannot be inlined without the gray-control regression seen
  above.
- Quantization 25-28%: two passes (scalar i64 clamp/cast then 4-lane
  reciprocal multiply); reducing the clamp pass needs a formal bound on
  legal FDCT outputs or a cheaper vector legal-range proof.
- AC entropy 17-19%; mask build + ~8 symbol emits; bits beyond this need
  cheaper bit-buffer flush or a precomputed symbol/amplitude layout without
  regressing code layout.
- Fill 14-22%; 4:2:0 fill is dominated by the 8-pixel conversion (~0.94
  ns/px) with ~0.3 ns/px in stores/chroma averaging.
- Formal gaps unchanged from baseline: Q20 SIMD per-lane equality with the
  scalar binary32 reference is exhaustively checked over 2^24 RGB triples
  (not proved); bitmask AC has loop invariants/termination but no formal
  model-equality proof to `acRunTermsF` (same status as the previous AC fast
  helper); fill_blocks_color_420 model equality remains open.
