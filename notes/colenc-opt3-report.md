# Pure color encoder pass 3 (`colenc-opt3`): quant SIMD, fill/codegen, scratch reuse

Scope: `src/jpegcolorenc.rt`, `src/jpegifdct.rt` (out-parameter fast FDCT entry),
`proofs/Invariants.antt` (loop invariant records). 512x512 synthetic RGBA
fixture, quality 90, Rattle O3 whole-program, 15 interleaved pinned-core
(`taskset -c 5`) rounds. Raw output:
`/home/mgt/.hermes/cache/scratch/encfast3-next/final_ab_raw.txt`
(final baseline/candidate binaries also in that directory).

Host was heavily loaded by sibling worktrees/proof builds (`loadavg` ~9-16,
absolute values ~5x the earlier report), so absolute ns/px are inflated; the
alternating base/candidate order makes the before/after ratios meaningful.

## Before/after (`bench/purejpeg`, O3 ns/px; 15 interleaved rounds)

Base = HEAD `42c4abb` binary, final = candidate binary:

| kernel | before min / med | after min / med | min change | med change |
|---|---:|---:|---:|---:|
| `enc_gray_pure` (control) | 14.957 / 17.275 | 15.051 / 17.302 | +0.6% (flat) | +0.2% (flat) |
| `enc_color_pure` (4:4:4) | 41.766 / 43.058 | **37.487 / 39.805** | **-10.2%** | **-7.6%** |
| `enc_color420_pure` (4:2:0) | 24.290 / 26.814 | **21.851 / 23.282** | **-10.1%** | **-13.2%** |

Fixture output bytes/lengths are unchanged (`gray_bytes=66762`,
`color_bytes=86478`; pure warm lengths unchanged).  `verify/jpegcolorenc`: all
4:4:4 hashes (8x8/17x13/23x11) and 4:2:0 hashes
(8x8/17x13/23x11/5x3/1x1/32x32/33x17) identical to baseline,
`guards_ok=true`, `simd_rgb_exhaustive_2p24_bad=0`.  `verify/jpegifdct`:
`c_vector diff=0`, `fast_diff=0`, `oor_diff=0`, gray 2551/2551 bytes,
color444 5862/5862 bytes, color420 valid 3305 bytes (same prefix 828) all
unchanged.  `bazel run //:uhdr.dev` prints `uhdr passes its trial.`;
`bazel build //:uhdr` completes the full proof/typing verdict successfully
(8 actions, ~205s on loaded host; all proofs green, no new axioms).

## Kept changes

- `src/jpegcolorenc.rt` quantizer:
  - `quantize_block_fast` now runs one counted loop over eight-lane `i32x8`
    chunks (8 iterations instead of the prior 4-lane vector loop with scalar
    clamp tail).  The high reciprocal product `floor(((abs(c)+4q)*magic)/2^32)`
    is evaluated exactly inside signed 32-bit lanes by splitting
    `magic = mh*2^16 + ml`: `z = (sum*mh + ((sum*ml)>>16)) >> 16`, since both
    partial products stay below 2^31 for legal 8-bit coefficients
    (`|coef| <= 8192`) and the outer floor at 2^16 is unaffected by the dropped
    sub-2^16 remainder.  One-step `z*8q > sum` correction, 32768 cap, sign
    restore and 32767 upper clamp all run as lane-wise SIMD selects/min.
  - A range mask (`|c| > 8192`) accumulates a u64 bitmask; out-of-domain blocks
    call the cold out-of-line `quantize_block_fast_slow`, which preserves the
    original full i32-domain scalar 64-bit semantics, so all i32 coefficients
    remain exact.
  - `proofs/Invariants.antt`: `jpegcolorenc-quantize_block_fast` loop-i now
    records `(i <= 64) * (i % 8 == 0)` (measure `64-i`); added
    `jpegcolorenc-quantize_block_fast_slow` loop record.
  - Quantization is in place (`coeffs: &mut [i32; 64]`); each chunk is loaded
    before its quantized values overwrite the same slice.
- FDCT/block-loop plumbing:
  - `src/jpegifdct.rt`: added `pub fn fdct_islow_fast_into(block, out)` writing
    directly into the caller's 64-entry i32 array; cold out-of-range fallback
    `fdct_islow_slow_into` also writes `out`.  The old array-returning
    `pub fn fdct_islow_fast` remains as an inline wrapper for the verification
    entry and all contracts/ensures are unchanged.
  - `encode_block_blk` uses one caller-reused `scratch: &mut [i32; 64]` for FDCT
    output + in-place quantization, removing the FDCT result copy and the
    second 256-byte qcz buffer.  `encode_mcu_color` allocates one scratch per
    MCU for its 3 blocks; `encode_mcu_color_420` one for its 6 blocks.
  - `encode_block_comp`/`encode_chroma_block_420` got a local scratch.
- Fill paths:
  - Extracted the rare near-rounding-boundary scalar chain from
    `ycbcr8_row_simd` into cold out-of-line `ycbcr8_row_fallback`, so the hot
    SIMD fill carries no duplicated scalar fallback.  Invariant record renamed
    to `jpegcolorenc-ycbcr8_row_fallback` (`loop-i <= 8`).
  - Unrolled `fill_blocks_color_interior`'s 8 row loop (4:4:4) into straight-line
    row conversions/stores with incremental `rb0 + k*rstep` row bases (removing
    7 imuls/MCU).  The stale `fill_blocks_color_interior` loop-y invariant
    record was removed (no loop remains).  The 4:2:0 quadrant loop stays a
    counted loop with its existing `loop-cy`/`loop-cx` records.
  - `fill_blocks_color_420_edge` remains the (out-of-line) scalar per-pixel edge
    path; not exercised by the 512x512 multiple-of-16 fixture.

## Measured and reverted

- Fused nonzero-mask build into quant via an 8-bit chunk→zigzag table
  (`k_zig_rank_mask[2048] u64`, 16 KB): color/420 ~1.5% slower (cache/table
  pressure beat saving the AC rescan); reverted, and AC mask loop kept.
- Nibble (4-bit, 256-entry/2 KB) table in AC mapping 8-lane chunk masks to
  zigzag masks: ~1.4% slower on color/420 despite shrinking `encode_block_blk`
  416 bytes; reverted.  The current AC mask loop already skips all-zero chunks
  via the compiler's `zero_mask == 0xff` check, which suits this sparse fixture.
- FDCT input guard/load via native `i64x4` pairs plus swizzle concat instead of
  `i64x8`: ~1% slower on color/420 despite -96 bytes; reverted.
- Unrolling the 4:2:0 quadrant fill `cy < 4` loop: ~3.5% slower on 420 despite
  `encode_mcu_color_420` shrinking 912 bytes; reverted.
- Replacing quant splats with `Simd::from_array([c; 8])`: identical codegen
  (same repeated 128->256-bit broadcast inserts), neutral; kept original splats.
- `value_bits_fast` sign mask via `(v >> 31) as u32` instead of branch select:
  no measurable win under noisy host; reverted.

## Breakdown after this pass (approximate)

Using the opt2 attribution plus this pass's measured drops:

| stage | current share / estimate | notes |
|---|---|---|
| RGB->YCbCr fill | ~21-25% of 420, ~17-19% of 444 | fallback extraction + 444 unroll/rbase saved ~4-5% total; still SIMD convert + 2x i64 stores per channel |
| FDCT `fdct_islow_fast_into` | ~30-33% | pass1 LL&M kernel still lowered as two 128-bit chains (~143 stack moves in function); pass2 is full ymm |
| quantization | ~12-15% | 8-lane split-magic SIMD loop (~40 instrs/8 lanes, 8 iterations); in-place removes copy |
| AC entropy | ~20-24% | chunk mask skips zero chunks; ~8 nonzero symbols/block; per-symbol bit-accumulate + Vec byte push dominate |
| glue/DC/scan/output | ~4-6% | per-block call/state tuple setup, DC symbol, final flush |

Remaining work:
- FDCT pass1 `i32x8` codegen is split into 128-bit halves with heavy stack
  spilling; keeping pass1 in full ymm (or restructuring `fwd_kernel_v` liveness)
  is the largest remaining vector opportunity (~30% of encode).
- MCU block arrays `yb/cbb/crb` (and 420's 6 arrays) are still zero-initialized
  with 48/96 ymm stores before fill overwrites every element; LLVM does not
  eliminate the stores (calls/branches between init and fill).  Removing that
  needs an initialization-free block construction path.
- `fill_blocks_color_420_edge` (~15.8 KB symbol) is still scalar per pixel for
  odd-width edge MCUs; not covered by the 512 fixture, a separate odd-size
  benchmark would be needed to measure edge improvements.
- AC symbol emit: ~16 byte pushes/block each with Vec capacity checks and
  inline `0xFF` stuffing branches; a preallocated writer/index API or
  precomputed symbol layout could cut this, but table experiments regressed.
- Formal gaps: `fdct_islow_fast_into` pass1/pass2 exactness remains runtime
  verified (`fast_diff=0` over random/extreme legal blocks, `oor_diff=0`, plus
  byte-identical encode fixtures), not formally proved equal to `ifdctF` (same
  status as before).  `quantize_block_fast` split-magic exactness for legal
  bounds is argued in the doc comment (both partial products < 2^31; floor
  identity) and validated by the byte-identical hashes + cold scalar fallback,
  not formally ensured.  Q20 SIMD RGB
  proof / bitmask-AC model equality / `fill_blocks_color_420` model equality
  remain open as in prior reports.  No existing ensures were weakened and no
  axioms were added.
