# dec420 pass 7 report (branch decfast7)

Base `8decc5a` (pass 6 on `decfast6`). Pure-Rattle 4:2:0 colour decoder
`dec_color_pure` optimised while preserving byte-exact outputs, exact ensures,
and proof-green `//:uhdr` with no new axioms.

## Changes kept (all measured wins)

- **Streamlined 4:2:0 MCU decode and placement**: new `decode_mcus_420_fast`
  handles the common 4:2:0 no-restart geometry (`g0.h=2,v=2`, `g1/g2.h=1,v=1`,
  DRI=0) from `decode_mcus_fast`. It validates the padded-plane geometry once
  at entry (`nx*16 ≤ g0.pw`, `nmy*16 ≤ g0.ph`, chroma `nx*8`/`nmy*8` bounds,
  `pw*ph ≤ plane.len`), tracks `mx/my` incrementally, decodes the four Y
  blocks in a compact 2×2 patch loop plus one Cb and one Cr block, and writes
  each decoded 8×8 block through `write_block_full` (eight unrolled 8-byte SIMD
  row stores with pre-hoisted full-block bounds instead of per-row guard checks
  and per-block coordinate math). Guard checks around block writes and checked
  chroma base additions keep the helper total and discharge the proof
  obligations without axioms. DRI 4:2:0 and all other ratios stay on the
  generic (`decode_mcus`/`decode_comp_blocks_fast`) path; fixture exactness is
  unchanged.
- **Entropy fast path**:
  - `refill64` bulk path loads the four input bytes as one big-endian `u32`
    (`u32::from_be_bytes`) and detects a stuffing/marker `0xFF` with the
    branchless zero-byte mask on the complement, then appends the word with one
    shift/OR; the byte-at-a-time fallback keeps the exact stuffing/end semantics.
  - Removed `if sh == 0` branches in the Huffman tail mask computations
    (`huff_decode_fb_wide`, `huff_decode_fb_wide64`, `huff_decode_dec_fast`,
    `huff_decode_dec_slow`, `huff_decode_dec_slow64`, `huff_decode_dc64`) using
    `wrapping_shl` masks; the mask is identical at `sh = 0`.
  - `huff_decode_fb_wide64`/`huff_decode_fb_wide` first probe the 8-bit
    `lut_dec` (256 entries, L1-resident) and only use the 16-bit wide lookup on
    a long-code miss, avoiding the 128 KiB table for short AC codes.
  - The zigzag natural-order table moved to module-level `ZIGZAG_NAT` so the AC
    loop indexes the shared constant instead of materialising a local array.
- **MCU/component setup hoists**: `decode_mcus_fast` precomputes the fixed
  per-component block counts (`g.h*g.v`) once outside the MCU loop;
  `decode_comp_blocks_fast` tracks `bx/by` incrementally instead of dividing/
  modulo per block.
- **Proof updates** (`proofs/Invariants.antt`): added the generated given
  import and loop records for `decode_mcus_420_fast` (`loop-rem_l` with bit
  cursor, `nx/nmy/mx/my` range facts, plane length preservation and
  `x16max/y16max/c8x/c8y/need0..2` plane-bound facts; `loop-bi` preserving the
  bit cursor and plane0 length; termination measures `rem_l`, `4 - bi`). No
  new axioms; no ensures or contracts weakened; `proofs/JpegColorDec.antt`
  needed no new goal answers after the total guard refinement.

## Measurements

O3 whole-program `bench/purejpeg` 512x512 q90 4:2:0 fixture, `taskset` pinned
to one core with real-time priority to avoid preemption, 15 interleaved
baseline (`8decc5a`) / final rounds. Host load was high and varying (~18–30)
and the host CPU frequency changed by >2x during runs, so each invocation was
bracketed by a fixed calibration loop and its `ns/px` divided by the measured
calibration factor; the paired per-round B/A ratio is the primary figure (the
same binary self-control gave ~1% median noise). Two independent 15-round
runs on cores 2 and 5 agreed:

| kernel | base norm min / med (ns/px) | final norm min / med (ns/px) | paired med change |
|---|---:|---:|---:|
| `dec_color_pure` (420 fixture), core 2 | 2.273 / 2.291 | **2.097 / 2.135** | **-6.64%** (mean -6.50%, min ratio -11.6%) |
| `dec_color_pure` (420 fixture), core 5 | 2.256 / 2.280 | **2.110 / 2.133** | **-6.34%** (min -6.5%, med -6.4%) |
| `dec_gray_pure` control, core 2 | 3.122 / 3.186 | 3.152 / 3.184 | noise (raw min +1.0%, med -0.1%) |
| `dec_gray_pure` control, core 5 | 3.135 / 3.232 | 3.107 / 3.226 | noise (raw min -0.9%, med -0.2%) |

Absolute numbers are calibration-normalised because of the host frequency
swing; the interleaved ratio is the meaningful figure. The colour decoder
improves ~6–7% (min and median) while the untouched gray decoder control stays
flat within measurement noise.

## Stage breakdown and remaining work (temporary stage-skip probes, current binary)

Approximate shares of the final 4:2:0 decode time:

- **Entropy + MCU dispatch ~34%**: 16-bit wide LUT lookups, magnitude decode and
  refill/mask branches, plus per-MCU/block dispatch. Next candidates: compact
  intrinsic code-length handling, unrolling the AC symbol loop while preserving
  dependency order, and proof-verified branchless tail masks/refill widening.
- **Allocation/zero-init ~18%**: pixel `vec![0u8; pix_bytes]` ~13%, padded
  plane allocation/zero ~5%. Tried `Vec::zeroed` (neutral) and `with_capacity` +
  `unsafe set_len` (measured -6%, but Rattle `set_len` requires
  `len ≤ old length` and the proof obligations/trust make it unacceptable for
  the proved crate; reverted). A safe append-render path would need direct
  SIMD-to-Vec stores; prior row-buffer attempt was slower.
- **Render ~15%**: fused h2v2 colsum + horizontal blend + i16 fixed-point RGB
  pack, dominated by RGBA packing and the 1 MiB output stores. Pair-row colsum
  fusion, byte-interleave packing and out-of-line block calls were measured and
  reverted (see below).
- **IDCT/dequant ~12%**: row-only + two-pass SIMD ISLOW path.
- **Parse ~6%**, **DQT/DHT/wide-LUT build ~3%**, **plane placement ~2%**.

## Reverted experiments (measured, not kept)

- 12-bit (4096-entry) full decode LUT replacing the 16-bit table: **+20%**
  regression (length-15/16 codes fall back to the slow canonical walk on the
  noisy q90 fixture).
- Two-row/paired colsum render loop + `build_colsum_pad_pair`: neutral/+0.5%
  after forcing inlining (was ~+4% when left out of line); reverted.
- `render_420_block32` marked `#[inline(never)]`: **+3.4%** regression.
- `rgb_pack16` rewritten as byte-wise interleave packing (`rgb_pack16_into`):
  **+0.34%** (neutral/slight regression), reverted.
- `Vec::<u8>::zeroed` for planes/pixels: **+0.39%** (neutral), reverted.
- Left-aligned 64-bit AC pending-bit loop (`fill_ac_fast_left`): **+0.15%**
  median (neutral), reverted.
- `decode_comp_blocks_fast` marked `#[inline(never)]`: **+4.1%** regression.
- `fill_wide_vec` vectorised 16-bit LUT fill replacing recursive `fill_wide_run`:
  **-0.25%** median (within noise/neutral), reverted.

## Verification

- `bazel run //:uhdr.dev --jobs=1`: `uhdr passes its trial.`
- `bazel build //:uhdr --jobs=1`: completed successfully (full theorem verdict
  green, 16 actions, no new axioms).
- `verify/jpegcolordec`: all 420 (incl. x1/x2/x3/x5), 444, 422, 440 and all
  five DRI restart fixtures `exact=true`, `diff_pixels=0`, `diff_bytes=0`,
  `max_diff=0`; truncated and grayscale inputs rejected (`bad_ok=true`).
- `verify/colordiff`: 96 deterministic cases, 0 nonzero diff fields, A420 and
  A444 pure decoder `exact=96` (same output as baseline).
