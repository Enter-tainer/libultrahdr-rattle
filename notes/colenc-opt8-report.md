# Color encoder pass 8 — per-sampling profile and AC emission cleanup

Base: `55c00d7` (branch `encfast8`). All measurements compare HEAD `before` binaries
against the final tree on one pinned free core (`core 11`), 15 interleaved rounds
(alternating before/after in each round), O3 whole-program `rattle_binary` targets
`//bench/purepipeline:purepipeline_perf` and `//bench/purejpeg:purejpeg_perf`.
The host is shared; every retained change was checked on gradient and dense fill
fixtures, both 420 and 444, with min/median and paired ratios.

## Retained changes (all byte-identical output, proofs green)

- `put_symbol_acc_fast`: hot 64-bit flush path emits a full eight-byte word via a new
  inline `emit_acc64` (SWAR 0xFF stuffing check, single `extend_from_bytes` store).
  `flush_acc` stays `#[inline(never)]` for the variable-length block-end/cold paths.
- `ac_run_terms_bits`: track `prevp = prev + 1`; per nonzero coefficient gap is one
  subtraction (`pos - prevp`) and tail is `64 - prevp`. Invariant `loop-zmask` now
  records `1 <= prevp <= 64`, which also proves the tail init bound.
- `ac_run_terms_bits` + `ac_info`: replace the per-symbol range check and scalar
  category/amplitude fallback with a direct signed-mask table lookup:
  `idx = qc & 2047`, table has 2048 entries arranged so entry `idx` holds signed
  coefficient `idx` for `idx < 1024` and `idx - 2048` otherwise. Legal 8-bit blocks
  quantize their 63 AC coefficients inside `[-1020, 1020]` (centered `[-128,127]`
  input, smallest legal divisor 8; magnitude 1024 is reachable only for DC), so the
  masked index is exact and total without a branch for all legal encoder input.
- `put_symbol_acc_fast`: drop the redundant `n > 0` fast-path guard (all built tables
  have positive fast lengths; same `cat < 16 && n <= 32` test as the sibling fast
  append helpers), saving one compare/lea per emitted symbol.

## Rejected experiments (reverted)

- Packed `u64` Huffman tables (`K_PACK`): byte-identical but ~1-2% slower on color
  kernels and regressed the gray control; the 64-bit extraction cost outweighed one
  load.
- `inline(always)` on fill interior helpers: large code growth (`scan_row_color_420`
  0x1510 -> 0x4680), no repeatable win on dense or gradient.
- `inline(always)` on `fdct_islow_fast_i32_quant_into`: gradient 420/444 ~3% slower
  from code-size/spill pressure.
- `#[inline(never)] transpose8_i32`: did force the pass-1 FDCT kernel to stay in ymm
  (44 -> 32 `vpmulld`, function 0xe00 -> 0x9a0), but the ABI array copy cost made
  gradient +4..6% and dense +13..16% slower.
- `black_box` on transpose outputs to force ymm register materialization: ~30%
  slower; the hint barriers block scheduling/spill in the wrong way.
- Reverse-lane swizzles around pass 1: LLVM still split the kernel into xmm and added
  shuffle work; no ymm win.
- Packed/hoisted register-pressure reshuffles in `ycbcr8_row_fast_only` were not
  retained after prior pass checks showed flat/noisy behavior.

## Profile breakdown (temporary skip builds, not committed)

Measured by temporarily dropping nonzero AC emission (DC+EOB only) and separately
FDCT+quant, normalized against the gray/shim controls on the same run. Approximate
share of standalone kernel time:

| case | AC nonzero symbols | FDCT + quantize | fill + DC/EOB + flush |
| --- | --- | --- | --- |
| gradient 420 | ~62% | ~19% | ~19% |
| gradient 444 | ~65% | ~24% | ~11% |
| dense fill 420 | ~26% | ~41% | ~33% |
| dense fill 444 | ~31% | ~53% | ~16% |

This motivated AC-symbol instruction cuts for gradient while keeping dense fixed-cost
paths untouched. The remaining biggest dense cost is FDCT+quantize; gradient remains
dominated by the AC symbol lookup/emission chain.

## Final 15-round pinned-core (core 11) results

### Pipeline (`ns`, medians, paired ratio = geometric paired before/after)

| metric | before | after | change | paired |
| --- | ---: | ---: | ---: | ---: |
| enc_pure (E2E 420) | 8.10 | 7.84 | -3.18% | 0.9708 |
| enc_pure_444 (E2E 444) | 12.37 | 11.92 | -3.66% | 0.9640 |
| COMP:enc_color_pure (444) | 2528317.60 | 2400671.20 | -5.05% | 0.9491 |
| COMP:enc_color_pure420 | 1379366.00 | 1315785.60 | -4.61% | 0.9545 |
| COMP:enc_color_pure_fill (444 dense) | 1095906.00 | 1085520.80 | -0.95% | 0.9866 |
| COMP:enc_color_pure420_fill | 647623.60 | 641705.80 | -0.91% | 0.9922 |
| COMP:enc_prepare | 592408.40 | 593071.20 | +0.11% | 1.0007 |
| COMP:enc_imggen | 590757.00 | 590689.40 | -0.01% | 1.0014 |
| COMP:enc_gray_pure | 45511.00 | 45518.60 | +0.02% | 1.0051 |
| enc_shim | 7.72 | 7.75 | +0.36% | 1.0059 |
| dec_pure / dec_pure_444 | 10.72 / 18.74 | 10.67 / 18.70 | -0.46% / -0.18% | 1.0024 / 0.9976 |
| dec_shim | 10.19 | 10.19 | -0.03% | 1.0021 |

### Standalone (`ns/px`, medians)

| metric | before | after | change | paired |
| --- | ---: | ---: | ---: | ---: |
| enc_color420_pure_grad | 5.24 | 4.99 | -4.74% | 0.9543 |
| enc_color_pure_grad (444) | 9.66 | 9.13 | -5.50% | 0.9443 |
| enc_color420_pure (dense) | 2.43 | 2.42 | -0.31% | 0.9989 |
| enc_color_pure (444 dense) | 4.19 | 4.15 | -0.97% | 0.9890 |
| enc_gray_pure control | 3.28 | 3.03 | -7.53% | 0.9254 |
| enc_color_shim control | 2.08 | 2.08 | -0.24% | 0.9970 |

The standalone gray shift is a code-layout/alignment side effect: the pipeline gray
component stayed flat (45511 -> 45518) and the gray encoder source is untouched. Dense
fill gains are modest but non-negative in both samplings; gradient wins are stable on
420 and 444 separately.

## Verification

- `bazel build //:uhdr --jobs=1` green (proofs/invariants rebuilt, no new axioms).
- `bazel run //:uhdr.dev --jobs=1` green.
- `//verify/jpegcolorenc:jpegcolorenc_verify`: all enc hashes unchanged
  (`5f766c026b2174c6`, `0ce593ee6cd7c6b4`, `e09f3001263256ef`, `ebb64530eb3ab8f5`,
  `15f0706d2b672fea`, `d0034c98a756de8c`, `e9ec56e0b400eefa`, `025ea515928b0e06`,
  `ab467590bcf69687`, `72f9ba2404537910`), `simd_rgb_exhaustive_2p24_bad=0`,
  `COLORENC guards_ok=true`, `COLORENC420 guards_ok=true`, exit 0.
- `//verify/jpegifdct:jpegifdct_verify` and `//verify/purerun:purerun_verify` exit 0;
  purerun `guards_ok=true`, pure_vs_shim exact pixel reports unchanged.
- Non-timing output diff: `purejpeg` output identical line-for-line excluding timings;
  `purepipeline` differs only in `WARM ... ns=` timing lines.

## Remaining work / next targets

- AC symbol chain still ~55-65% of gradient: table-pair cache-line locality
  (interleaving `fast_len`/`shifted`), fixed EOB/ZRL emitters, and a branchless
  code/magnitude packing layout.
- FDCT+quant is the dense bottleneck (41-53%) and 19-24% of gradient. The pass-1
  inlined transpose causes LLVM to split the 256-bit kernel into 24 xmm multiplies
  and ~0x3b8 of stack spills; forcing ymm via ABI barriers was slower. A direct
  AVX2-friendly transpose lowering or explicit i32x4 halves with controlled
  spills are the next candidates.
- Fill+DC/flush base (~11-33%) could still trim block zero-init and row address
  multiplies; not attempted here to avoid proof churn.
- A real-photo or deterministic-noise fixture was not added to the committed bench;
  gradient+dense both sampling layouts cover smooth/sparse and dense/sparse regimes,
  and all code changes are input-independent.
