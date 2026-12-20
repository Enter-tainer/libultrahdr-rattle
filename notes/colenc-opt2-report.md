# Pure color encoder FDCT/quant/AC pass (`colenc-opt2`)

Scope: `src/jpegifdct.rt` (inlined `fwd_cols`, fast i32x8 FDCT for 8-bit-legal
blocks), `src/jpegcolorenc.rt` (i32 coefficient quant input, first-chunk AC mask),
`proofs/Invariants.antt` (`loop-bits0` record), `verify/jpegifdct/src/main.rt`
(fast FDCT exactness checks). 512x512 synthetic RGBA fixture, quality 90,
Rattle O3 whole-program, 15 interleaved pinned-core (`taskset -c 5`) rounds.
Raw data: `/home/mgt/.hermes/cache/scratch/purejpeg_colenc_opt2_ab_raw.txt`
(summary `.summary`), final full O3/dev/C table:
`/home/mgt/.hermes/cache/scratch/purejpeg_colenc_opt2_table.txt`.

Host was loaded by sibling worktrees (`loadavg` ~13-16 during the final A/B);
min and median are both reported and interleaved order cancels relative drift.

## Before/after (`bench/purejpeg`, ns/px)

Base `d57aba9` binary vs final candidate binary:

| kernel | before min / med | after min / med | after med ms/img | med change | min change |
|---|---:|---:|---:|---:|---:|
| `enc_gray_pure` (FDCT shared) | 3.6615 / 3.9432 | 3.4695 / 3.6329 | 0.952 | -7.87% | -5.24% |
| `enc_color_pure` (4:4:4) | 10.4424 / 11.2890 | **8.8414 / 9.3285** | 2.445 | **-17.37%** | -15.33% |
| `enc_color420_pure` (4:2:0) | 5.9035 / 6.4159 | **4.8750 / 5.3732** | 1.409 | **-16.25%** | -17.42% |

Gray is not strictly unaffected because `fwd_cols` inlining changes the shared
`fdct_islow` used by gray and by the direct FDCT tests; the color-only fast
FDCT replacement is not used by gray.

Fixture output bytes/lengths are unchanged; all `verify/jpegcolorenc` hashes
(4:4:4 8x8/17x13/23x11 and 4:2:0 8x8/17x13/23x11/5x3/1x1/32x32/33x17),
`guards_ok`, `simd_rgb_exhaustive_2p24_bad=0`, and `verify/jpegifdct`
byte-identity checks (gray 2551/2551, 444 5862/5862, 420 valid 3305 bytes)
are unchanged. `verify/jpegifdct` now also checks `fdct_islow_fast` against
`fdct_islow` on 4096 random/extreme legal blocks (`fast_diff=0`) and the
out-of-range fallback low-32-bit check (`oor_diff=0`).

## Kept changes

- `src/jpegifdct.rt`:
  - `fwd_cols` `#[inline(never)]` -> `#[inline(always)]`: the column pass is now
    part of `fdct_islow` rather than a call that forces a 512B block copy.
    This helps the shared exact FDCT (gray/direct FDCT) as well as keeping the
    exact fallback cheap.
  - Added `pub fn fdct_islow_fast(block: &JIBlock) -> [i32; 64]` used only by
    the color encoder's `encode_block_blk` (the exact `fdct_islow` contract
    is untouched).  It:
    - checks all 64 samples are in [-128, 127] with a branchless i64 vector
      bias/mask reduction fused with the row loads; out-of-range blocks call a
      cold `#[inline(never)] fdct_islow_slow_i32` fallback that runs the exact
      path and returns low 32 bits;
    - performs the row and column LL&M butterfly in 8-lane `i32x8` vectors with
      two 8x8 `i32` transposes (`simd_swizzle!` unpack network).  For legal
      centered 8-bit blocks the worst intermediate was checked to be
      ~3.4e8 (well inside i32), so i32 wrapping arithmetic agrees with the
      exact 64-bit result; the row/col scaling (`<<2`, `(x+1024)>>11`,
      `(x+2)>>2`, `(x+16384)>>15`) is unchanged;
    - returns `[i32; 64]` directly (removing the i64->i32 cast pass from
      quantization and halving FDCT result storage);
    - is `#[inline(never)]` (keeping `encode_block_blk` compact was min-faster
      than forcing the ~1 KB fast body inline).
- `src/jpegcolorenc.rt`:
  - `quantize_block_fast` now takes `coeffs: &[i32; 64]` (the color encoder's
    FDCT returns i32) instead of `&JIBlock`; the scalar clamp/cast loop is gone
    entirely, so the 4-lane reciprocal quant loop reads contiguous i32 lanes
    directly.  The reciprocal formula with one-step `z*d > n` correction and
    i16 clamp is exact for every i32 coefficient and q in 0..255 (callers pass
    legal 8-bit FDCT coefficients, |coef| <= 8192).  There was no formal
    `quantize_block_fast` ensure before; the loop-i invariant record is kept.
  - `ac_run_terms_bits`: first 8-lane chunk strips the DC bit (`& 0xFE`) before
    iterating set bits, skipping the `rank != 0` test for the DC position;
    remaining chunks keep the existing loop. `loop-bits0` termination and
    `zmask < 2^64` invariants added in `proofs/Invariants.antt`.

`bazel run //:uhdr.dev` reports `uhdr passes its trial.`, and
`bazel build //:uhdr` completes the full theorem/typing verdict successfully
(exit 0, ~218s on loaded host; all proofs green, no new axioms/`proved=false`).

## Measured and reverted

- Removing the scalar clamp with a plain scalar `c as i32` (before the i32
  FDCT input existed): color +5.6% / 420 +3.5% at that stage, and the cast
  also left an open `InRange i32` proof goal; not kept.  The final i32 FDCT
  return avoids both the cast pass and the proof goal.
- Explicit `Simd::from_slice(&coeffs[..]).cast::<i32>()` cast loop: avoided
  the proof goal but introduced a 512-byte stack copy of the FDCT result and
  measured ~+5-6% slower (`cur` asm had a 512B copy before quantization);
  replaced by returning i32 coefficients from FDCT.
- `#[inline(never)]` on `quantize_block_fast` (earlier pass): +6.9% color /
  +5.1% 420; reverted.
- `ac_run_terms_bits` `#[inline(never)]`: +2.3% / +3.9% (layout/call cost);
  reverted to `#[inline(always)]`.
- Quant magnitude cap variant (choosing 32768 vs 32767 threshold by sign to
  drop one final clamp compare): mixed/noisy, no measured win; reverted.
- YCbCr guard/SIMD experiments from this session: dropping the per-lane
  min/max clamps gave mixed gray +3.2% / color -1.2% / 420 +0.4%; algebraic
  guard rewrite gave gray -0.6% / color +0.5% / 420 +1.2%; both reverted as
  no clear win.
- Earlier non-inlined `fwd_cols` (baseline) performance was slower here than
  the inlined version; no revert needed.

## Breakdown after this pass (approximate)

Using the prior pass's attribution (`fill 0.327ms / FDCT 0.479 / quant 0.381 /
AC 0.258 / glue 0.069` at the old 5.774 ns/px 420 point) and the measured
total drops, the remaining 420 ~1.41ms (loaded) and 444 ~2.45ms break down
roughly as:

| stage | old cost | current estimate (source of change) |
|---|---:|---|
| RGB->YCbCr fill | 0.327ms 420, 0.389ms 444 | unchanged (~25% of 420, ~17% of 444) |
| FDCT | 78 ns/block (~0.48ms 420, 0.96ms 444) | fast i32x8 vector FDCT replaces scalar/col path; estimated ~55-60 ns/block (~0.34ms 420, ~0.68ms 444) |
| quantization | 62 ns/block (~0.38ms 420, 0.76ms 444) | clamp/cast prepass removed (i32 direct input); reciprocal 4-lane loop remains, ~42-45 ns/block |
| AC entropy | 42 ns/block (~0.26ms 420, 0.52ms 444) | bitmask path with DC-bit strip; ~40 ns/block |
| glue/scan/DC/output | ~0.07ms 420, ~0.08ms 444 | mostly unchanged |

Remaining work:
- FDCT vector codegen uses 128-bit unpack halves (LLVM splits `i32x8` after
  the transpose swizzles), so each kernel multiply/add is issued twice
  (xmm pairs), ~887 lines / 500+ ops per call; a hand-tuned `i32x4`
  half-transpose formulation or a way to keep AVX2 ymm lanes merged could
  recover another ~1-3% but needs another proof-clean implementation pass.
- Quant is still ~20-25% of encode; the reciprocal loop has spare lanes if a
  cheaper exact layout for the correction/cap can be found without restoring
  the cast goal; precomputing cap thresholds per sign gave no win.
- Fill is ~25% of 420 (edge/odd fast path untouched in this pass); 420 fill
  remains scalar-ish per row (SIMD conversion + scalar store/chroma average).
- AC is ~20%; sparse ~8 nonzero symbols/block, bitmask setup and per-symbol
  emit dominate; precomputed symbol/mask tables would need proof/invariant work.
- Formal gaps: `fdct_islow_fast` fast path is verified at runtime
  (`fast_diff=0` over random/extreme legal blocks plus byte-identical encode
  fixtures) and by the bounded-intermediate argument, not formally proved
  equal to `ifdctF`; `IfdctF` proof for exact `fdct_islow` remains intact.
  `quantize_block_fast` has no formal ensures and is exact for i32 inputs
  (legal blocks bounded); fill_blocks_color_420 equality and bitmask AC
  model-equality remain open as in the previous report.  No existing ensures
  were weakened and no axioms were added.
