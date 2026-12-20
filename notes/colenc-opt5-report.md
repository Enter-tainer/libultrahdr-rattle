# Pure color encoder pass 5 (`colenc-opt5`): fixed-table setup, fused FDCT/quant, integer fill, wider AC fast path

Scope: `src/jpegcolorenc.rt`, `src/jpegifdct.rt`, `proofs/Invariants.antt`.
Base = HEAD `b5fbaea`; candidate = this tree.  Fixture: 512x512 synthetic
RGBA, quality 90, Rattle O3 whole-program.  Final comparison: 15 interleaved
rounds pinned to core 5 (`taskset -c 5`), raw log
`/home/mgt/.hermes/cache/scratch/encfast5/final_ab_raw5.txt`; baseline binary
`base_o3`, final binary `final_o3`.

Host was loaded by sibling worktrees/proof builds (`loadavg` 7-16 during the
session), so absolute numbers vary; the unchanged gray control was flat in
the final run (paired median 0.994).  The 15-round paired/interleaved final
numbers:

| kernel | before min / med | after min / med | min change | med change | paired med |
|---|---:|---:|---:|---:|---:|
| `enc_gray_pure` (control) | 3.559 / 3.804 | 3.559 / 3.769 | -0.0% | -0.9% | 0.994 |
| `enc_color_pure` (4:4:4) | 5.328 / 5.735 | **4.423 / 4.641** | **-17.0%** | **-19.1%** | 0.819 |
| `enc_color420_pure` (4:2:0) | 3.186 / 3.370 | **2.526 / 2.725** | **-20.7%** | **-19.1%** | 0.809 |

All non-timing `KERNEL` lines (warm lengths, length sums, checksums) and the
`FIXTURE` line (`gray_bytes=66762 color_bytes=86478 px=262144 q=90 iters=5`)
are byte-for-byte identical between `base_o3` and `final_o3`.  A separate
tmpbench harness measured the per-encode-call fixed setup cost (1x1 image,
`taskset -c 5`) dropping from ~41.3/41.8 us before the constant-table change
to ~1.4-2.3 us after it (a ~20x reduction of the ~3.5%/5.8% setup share of a
512x512 4:4:4/4:2:0 encode call).

Verification:
- `verify/jpegcolorenc`: all 4:4:4 hashes (`8x8 4cf24b45acff660f`,
  `17x13 5f766c026b2174c6`, `23x11 0ce593ee6cd7c6b4`,
  `32x32 72f9ba2404537910`) and all 4:2:0 hashes (`8x8 e09f3001263256ef`,
  `17x13 ebb64530eb3ab8f5`, `23x11 15f0706d2b672fea`,
  `5x3 d0034c98a756de8c`, `1x1 e9ec56e0b400eefa`, `32x32 025ea515928b0e06`,
  `33x17 ab467590bcf69687`) are identical to baseline; `guards_ok=true` for
  both; `simd_rgb_exhaustive_2p24_bad=0`.
- `bazel run //:uhdr.dev -- --only jpegcolorenc` passes; full
  `bazel run //:uhdr.dev` prints `uhdr passes its trial.`
- Full `bazel build //:uhdr --jobs=1` verdict: **Build completed
  successfully** in 11 actions (521.7s elapsed on loaded host); `//:uhdr`
  theorem and typing checks and the `//:uhdr.tests` theorem are green, no new
  axioms, no weakened ensures.
- `verify/jpegifdct`: `c_vector diff=0`, `fast_diff=0`, `oor_diff=0`,
  gray 2551/2551 and color444 5862/5862 bytes identical to shim, color420
  prefix 828/3305 unchanged.

## Kept changes

- **Standard Annex K combined Huffman tables built from constants**
  (`src/jpegcolorenc.rt`): `CombHuff` now stores the five 256-entry arrays
  (`fast_len`, `shifted`, `lut_has`, `lut_code`, `lut_len`) directly.  The
  four fixed baseline tables are emitted as precomputed `const` arrays
  (`K_FAST_LEN_*`, `K_SHIFTED_*`, `K_LUT_*`) generated from the Annex K
  bit-count/symbol lists via canonical code assignment, and
  `std_comb_lum_dc/ac`, `std_comb_chrom_dc/ac` copy them.  `encode_color_jpeg`
  and `encode_color_jpeg_420` use these instead of rebuilding four Huffman
  tables and their O(256 x symbols) lookup scans per call.  The cold
  `put_symbol_bits_slow` fallback reads the same `lut_has/lut_code/lut_len`
  arrays; `build_comb_huff` and the generic `build_huff_table` path remain for
  compatibility/total proof.
- **Fused FDCT + bounded quantization** (`src/jpegifdct.rt`): exact
  reciprocal tables `k_quant_exact_m` / `k_quant_exact_k` added to
  `build_nat_qtab` (out array widened `[u32; 320]`), `quant_row_bounded` and
  `fdct_islow_fast_i32_quant_into` fuse pass-2 rows with `z = ((sum*mm) >> 16)`
  and the one-step correction; `encode_block_blk32` uses it and the old
  `quantize_block_bounded` range guard was removed from the hot path after
  the bounded-range proof shape was established.  All quantization requires
  lengths updated to 320.
- **Integer Q20 RGB->YCbCr row kernel** (`src/jpegcolorenc.rt`):
  `ycbcr8_row_fast_only` uses `u32x8::from_le_bytes(raw)` extraction, Q20
  integer arithmetic for Y/Cb/Cr, `min(127)` chroma clamp and Y-near mask;
  the fractional Y test uses a single `& 0xFFFFF` mask (was two shifts).
  The scalar near-lane fallback remains (required: removing it changes output;
  exhaustive saw 6803 bad triples), and the 2^24 exhaustive check is 0 bad.
- **Row-structured fill and level-shift stores** (`src/jpegcolorenc.rt`):
  `fill_blocks_color_interior` is a counted `y < 8` loop accumulating
  `near_bits`, with one cold `fill_blocks_color_fix_rows`; 4:2:0
  `fill_quadrant_color_420_interior` accumulates near flags and calls
  `fill_quadrant_color_420_fix_rows`.  Added `i32` store helpers
  (`store_levels8_i32`, `store4_levels_i32`, `chroma4_avg_level`) and the
  `ycbcr8_row_fast_only` i32 output path.
- **Bitmask AC emission and batched bit writer** (`src/jpegcolorenc.rt`):
  `k_chunk_zmask` lookup over 8-lane zero masks, `ac_info` packing
  `(cat, amplitude bits)` for bounded `qc` from `k_ac_info[2049]`, `cat < 16`
  fast-path condition with amplitude computed in-branch, and `flush_acc`
  bulk-emit path (`aligned.to_be_bytes`, one extend for up to 8 bytes with the
  0xFF-stuff check via `wrapping_sub`).  `ac_info` carries an internal
  range branch returning `(0,0)` so its array index proof is total without a
  signed `requires` constraint.
- **Codegen/inline choices** (`src/jpegcolorenc.rt`): `#[inline(always)]` on
  `encode_mcu_color`, `encode_mcu_color_420` (measured mc vs prior:
  4:4:4 -0.9%/-1.3%, 4:2:0 -0.5%/-0.8%) and on
  `fill_quadrant_color_420_interior` (measured qi vs prior: 4:2:0
  -2.0%/-2.3%; combined mci: 4:4:4 min -1.8%, 4:2:0 min -2.0% to -3.0%).
  The 15-round final result includes these.
- **Proofs/invariants** (`proofs/Invariants.antt`): added
  `jpegcolorenc-fill_blocks_color_interior` (`loop-y <= 8`, measure `8 - y`,
  `near_bits < 2^64`) record; removed stale `loop-bits`/`loop-bits0` entries
  for the old AC bits loop; updated `build_comb_huff` lut-length requires
  and fixed fifteen `qt` slice requires from 192 to 320; `flush_acc` uses
  `wrapping_sub` so the fast 0xFF check needs no extra overflow lemma.
- No new axioms; no existing ensures weakened; no `unsafe`/uninit constructs.

## Reverted / measured out

- **Global constant arrays for FDCT vector splats** (cv1): replacing
  `i32x4::splat(c)`/`i32x8::splat(c)` with `Simd::from_slice(&Kc)` produced
  identical 759-line/44-multiply assembly (LLVM folds the constants); reverted.
- **Single 8-lane pass-1 butterfly after explicit joins** (cv2): LLVM still
  split pass 1 into 24 xmm multiplies with the same spill profile as the
  explicit two-i32x4 form; reverted to the simpler explicit `fwd_kernel_v4`
  pair.
- **`cat <= 10` / `cat <= 11` fast-path simplification without the `n <= 32`
  term** (ac3): 15-round tmpbench paired medians 1.001 (4:4:4) / 0.993
  (4:2:0), within host noise and not a confirmed win; reverted to the
  `cat < 16 && n <= 32` guard.
- **Removing the Y near-rounding guard**: `verify/jpegcolorenc` reported
  `simd_rgb_exhaustive_2p24_bad=6803` and two fixture hashes changed; reverted.
- Earlier in this pass: dropping the local `[0i32; 64]` scratch/block
  initializers failed to compile (`this variable may not have been assigned`,
  27 errors; Rattle definite assignment); global-array constant conversion and
  pass-1 join experiment listed above; noinline variants of hot fill/mcu
  routines were slower/neutral and reverted.

## Breakdown and remaining

Diagnostic tmpbench variants from the mci state (7 interleaved rounds, same
harness):
- `noac` (stub AC emitter): 4:4:4 -34.1% med, 4:2:0 -28.6% med.
- `nofill` (stub fill functions; changes output to zeros): 4:4:4 -38.4% med,
  4:2:0 -47.5% med.
- `noquant` is not a useful cost probe because changing coefficients changes
  entropy volume (+3.8% 4:4:4 / +0.5% 4:2:0).
So FDCT+quant remains the largest single bucket (~30-40%), AC emission is
~30% (34%/29% of 4:4:4/4:2:0), and fill remains substantial (~20-25% of
4:4:4/4:2:0 before entropy effects).

Remaining opportunities not attempted or still open:
- FDCT pass-1 still emits 24 xmm multiplies with constant spills; LLVM elects
  to split the 8-lane pass-1 ops even when given ymm inputs, so getting one
  ymm pass needs a different expression/inline structure (cv1/cv2 failed).
- Zero-initialization of the 256 B `scratch`/block arrays at every MCU
  call remains in disassembly; Rattle definite assignment blocks just
  deleting initializers, and rewiring all paths needs a block-init rewrite.
- 4:2:0 fill conversion spills ~3 live constants (bias/round/tol) per row in
  LLVM's register allocation; deriving/hoisting them without constant folding
  was not solved cleanly.
- AC bit-writer state still spills Vectors/accumulators around the cold slow
  branch; the slow fallback is now unreachable for legal category ranges but
  kept for out-of-domain inputs.  Remaining proof-model gaps unchanged:
  split-magic quantization exactness is runtime/hash verified rather than
  ensured; FDCT exactness runtime-verified; Y-near fallback validated by the
  2^24 exhaustive check, not by a machine-checked binary32 equivalence proof.
- `fill_blocks_color_420_edge` scalar edge path remains unexercised by the 512
  fixture; it did not change in this pass.
