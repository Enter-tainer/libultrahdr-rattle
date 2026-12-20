# dec420 pass 5 report (branch decfast5)

Base `b5fbaea` (pass 4 on `decfast4`). Pure-Rattle 4:2:0 colour decoder
`dec_color_pure` optimised while preserving byte-exact outputs, exact ensures,
and proof-green `//:uhdr` with no new axioms.

## Changes

- Row-only ISLOW IDCT matrix: replaced the scalar 1-D kernel (`islow_kernel_i32`
  plus eight scalar `range_mask_i32` calls) with the exact 8x8 i32-wrapping
  linear map applied in one 8-lane SIMD pass. Broadcast inputs via
  `i32x8::splat(d0[i])`, multiply by the seven precomputed column constant
  vectors (col 0 is a shift by 15), add the `131072` bias, arithmetic-shift
  right 18, then `range_mask_vec8`. The `maxd > 35000` `idct_slow64` fallback
  and all other fast paths are unchanged.
- Out-of-line full 2-D IDCT: marked `idct_fast_into` `#[inline(never)]`. When
  inlined into the large `decode_comp_blocks_fast`, register pressure made the
  baseline lowering split every i32x8 arithmetic op into two 128-bit xmm ops;
  as its own function the full path uses 256-bit ymm (`24` `vpmulld %ymm`
  instead of `48` `vpmulld %xmm`).
- 16-bit fixed-point RGB pack: `rgb_pack16` now uses `i16x16` arithmetic with
  exact coefficient decompositions (`91881 = 65536 + 103*256 - 23`,
  `-22554 = -88*256 - 26`, `-46802 = -65536 + 73*256 + 46`,
  `116130 = 65536 + 198*256 - 94`). The two split products are combined with
  the `+32768` rounding bias via a `u16` mask/shift (`(p1+32768)>>8` plus
  `p2`, then arithmetic `>>8`), keeping all intermediates in range for every
  byte input and matching the 32-bit libjpeg formulas after the 0..255 clamp.
  This replaces i32 widening/clamps and `vpmulld` with i16 lanes.
- Linear Huffman code-list build: `make_dec_huff` now builds canonical
  `codes`/`lens` in one linear pass over the 16 lengths with pre-sized Vecs
  instead of the per-symbol O(n^2) canonical walk; added the matching
  `jpegcolordec-make_dec_huff` loop invariants and termination measures in
  `proofs/Invariants.antt` (all generated cast/overflow/goal obligations are
  discharged by the proved build).

## Measurements

O3 build, `taskset -c 2`, 15 interleaved rounds of base `b5fbaea` and final:

| kernel | base min / med (ns/px) | final min / med (ns/px) | change (med) |
|---|---:|---:|---:|
| `dec_color_pure` (420 fixture) | 2.678 / 2.710 | **2.405 / 2.432** | **-10.25%** (min -10.2%) |
| `dec_gray_pure` control | 3.334 / 3.388 | 3.332 / 3.392 | unchanged (noise) |

Default dev build trial and 96-case colordiff also pass.

## Remaining breakdown (final ~2.42 ns/px)

Batched best-time stage-skip probes on the final binary (approximate; additive
differences): render ~0.61 ns/px (down from ~0.71; the i16 RGB pack reduces the fixed-point
arithmetic but RGB conversion still accounts for most of render's cost),
IDCT/dequant ~0.33 ns/px (down from ~0.38-0.47; row-only matrix + full-path
ymm recovered the inlined split loss), plane placement ~0.11 ns/px,
setup/parse + DHT build + 16-bit wide LUT build + plane/pixel alloc+zero
~0.31 ns/px, leaving entropy decode + MCU loop ~1.05 ns/px as the largest
remaining block.

Next candidates: MCU/component dispatch specialisation (three out-of-line
component block calls per MCU), bit-buffer refill / magnitude read branch cost,
and render colsum/blend fusion or further fixed-point packing reductions.
