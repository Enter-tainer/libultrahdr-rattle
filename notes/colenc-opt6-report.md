# Color encoder optimization pass 6 (encfast6)

Base: HEAD `c1af97f` (pass 5, cols encoder + decoder). Worktree branch `encfast6`.

## Result

Fixture: 512x512 synthetic RGBA `(i*37+11)%256`, quality 90, Rattle O3
whole-program (`//bench/purejpeg:purejpeg_perf`), 20 interleaved A/B rounds
pinned to core 5, one warmup + 5 timed iterations per call.  Raw log:
`/home/mgt/.hermes/cache/scratch/encfast6/final_ab.txt`.

| kernel | base min/med (ns/px) | candidate min/med (ns/px) | min / med delta | paired median ratio |
|---|---|---|---|---|
| `enc_gray_pure` (control) | 3.033 / 3.086 | 3.046 / 3.092 | +0.43% / +0.20% | 1.0021 |
| `enc_color_pure` (4:4:4) | 4.254 / 4.331 | 4.187 / 4.260 | -1.58% / -1.64% | 0.9814 |
| `enc_color420_pure` (4:2:0) | 2.507 / 2.542 | 2.436 / 2.481 | -2.84% / -2.42% | 0.9687 |

Byte output unchanged: fixture lines remain `gray_bytes=66762
color_bytes=86478 px=262144 q=90 iters=5`, `warm_len=80586 len_sum=402930
chk=2360` (gray), `206127 / 1030635` (444), `105748 / 528740` (420).
Hashes unchanged from pass 5 (verify output below).

Host loaded by sibling worktree proof/rattle jobs during measurement (loadavg
~20-30); interleaving and paired medians control for drift; gray control flat.

## Kept changes

1. **Banded 4:2:0 interior fill** (`src/jpegcolorenc.rt`):
   - New `chroma4_avg_dup_level(src, ...)` returns the 8-lane chroma average
     in duplicated-pair form, deferring the 4-cell compaction.
   - New `fill_band_color_420_interior(...)` fills one 8-row band (left+right
     Y blocks) at once: converts left/right rows together, stores both Y
     blocks, combines the left and right four-cell chroma averages with one
     two-source 8-lane swizzle into a full 8-cell chroma row, and stores each
     Cb/Cr row with one ymm store instead of two xmm stores.  Near flags are
     still batched per quadrant and handed to the unchanged cold
     `fill_quadrant_color_420_fix_rows`.
   - `fill_blocks_color_420_interior` now calls the two bands (top, bottom)
     instead of four quadrants.  Row base uses explicit even/odd row formulas
     (`ya`, `yb`) so rgba bounds prove without extra assumptions.
   - In trial disassembly `scan_row_color_420` became smaller (~8% fewer
     lines in the band-only build); vector shuffle/store instructions drop
     while spills stay controlled.
   - New loop invariant record for `fill_band_color_420_interior` in
     `proofs/Invariants.antt` (`cy ≤ 4`, `near_l < 2^64`, `near_r < 2^64`,
     measure `4 - cy`).

2. **Row-pointer induction in 4:4:4 interior fill** (`fill_blocks_color_interior`):
   - Replace per-row `rb0 + y * rstep` multiply with an incremental
     `rb = rb.wrapping_add(rstep)` update (bounds handled by the added
     invariant relation
     `now.rb ≡ ((now.y0 + now.y) * now.width + now.x0) * 4`).
   - Measured ~-1.6% 4:4:4 median / 0.981 paired ratio.

3. **Merged bounded AC lookup guard** (`ac_run_terms_bits`):
   - Inline the outer `qc ∈ [-1024, 1024]` check with the single offset test
     and direct `k_ac_info[off]` load, removing the redundant recheck inside
     `ac_info` on the hot per-nonzero path. Fallback stays scalar for
     out-of-range coefficients.
   - Measured positive paired ratio on both color kernels (keep; structural
     branch removal, byte-identical).

## Reverted experiments (measured neutral or slower, not in tree)

- Packed `[u64;256]` combined Huffman fast tables (`fast_len | shifted << 32`),
  including masked extraction workaround: neutral ~1.0 paired; reverted.
- `transpose8_store` / `transpose8_block_into` out-of-line FDCT transpose
  helpers: slower (helper memory traffic); reverted.
- `ColorScratch` struct hoisted through scan functions to avoid per-MCU block
  zero-init: neutral (~1.000 paired); reverted.
- Out-of-line `flush_acc` on AC slow path: slower 4:2:0; reverted.
- Explicit `fwd_kernel_v4` pass-1 in `fdct_islow_fast_i32_quant_into`: same
  44 vpmulld count, neutral; reverted.
- Opaque `keep_i32x8` calls forcing ymm pass-1: compiler passes i32x8 split
  into two xmm halves; slower/no gain; reverted.
- Returning nonzero mask (zmask) from fused FDCT+quant (moving mask loop out
  of AC): slower (register pressure in FDCT); reverted.
- DC symbol folded into AC 64-bit accumulator, or DC category/amplitude via
  bounded `ac_info` table: neutral/slightly slower; reverted.
- Trailing ZRL/EOB symbols batched into one shift: slower (~+1.1-1.4%);
  reverted.
- Near fraction via two immediate shifts (`<<12 >>12`) instead of mask:
  neutral/slower; reverted.
- Band fill row-pointer induction: dropped in favor of explicit even/odd row
  formulas after proof bounds; kept band grouping only (proof burden).

## Verification

- `verify/jpegcolorenc`: `simd_rgb_exhaustive_2p24_bad=0`, `guards_ok=true`,
  `COLORENC420 guards_ok=true`; hashes identical to pass 5:
  - 4:4:4: 8x8 `4cf24b45acff660f`, 17x13 `5f766c026b2174c6`,
    23x11 q=50 `0ce593ee6cd7c6b4`, 32x32 `72f9ba2404537910`.
  - 4:2:0: 8x8 `e09f3001263256ef`, 17x13 `ebb64530eb3ab8f5`,
    23x11 q=50 `15f0706d2b672fea`, 5x3 `d0034c98a756de8c`, 1x1
    `e9ec56e0b400eefa`, 32x32 `025ea515928b0e06`, 33x17
    `ab467590bcf69687`; all `PUREDEC420` diff_bytes=0.
- `verify/jpegifdct`: `c_vector diff=0`, `fast_diff=0`, `oor_diff=0`; gray
  2551/2551, color444 5862/5862, color420 prefix 828/3305.
- Dev trial: `bazel run //:uhdr.dev -- --only jpegcolorenc` and full
  `bazel run //:uhdr.dev` -> `uhdr passes its trial.`
- `bazel build //:uhdr --jobs=1` -> `Build completed successfully`.

## Residual / remaining opportunities

Not re-measured component breakdown this pass; pass-5/colenc420x shares still
guide the hotspots.  Remaining largest items:
- FDCT+quant: pass 1 still splits into 128-bit halves (24 xmm vpmulld) and
  reloads splat constants from stack; pass 2 + quant fusion has high register
  pressure/spills.  Forcing ymm via barriers/helpers or moving mask work into
  FDCT regressed.
- AC entropy on dense blocks (fixture is high-frequency pattern, ~63 AC
  symbols/block): per-symbol table lookup + condition branches + per-byte Vec
  push with capacity/stuffing checks dominate; batching/hoisting trials above
  regressed.
- Per-MCU local block/scratch zero-init (56 ymm zero stores/MCU in 4:2:0)
  remains; struct hoisting was neutral due pointer/indirection overhead.
- Fill conversion still spends 4 32-bit multiplies + shifts and Y near-guard
  per 8 pixels; further 4:4:4 fill restructure or combining more stores not
  yet profitable.
- Output flush `extend_from_bytes` inline path and capacity checks remain per
  block; out-of-line flush regressed.
