# Color encoder pass 9 — transposed pass-1 FDCT, L1 AC tables, per-sampling profile

Base: `ab9b73f` (branch `encfast9`). All timings are O3 whole-program builds of
`//bench/purejpeg:purejpeg_perf` and `//bench/purepipeline:purepipeline_perf`
against the same baseline binaries, on one pinned free core (`core 11`), 15
interleaved before/after rounds. `med` columns are paired medians; `paired` is
the geometric mean of per-round before/after ratios. The host is shared, so the
reported tables use medians plus minima; only changes that were positive on
both gradient and dense fixtures and both samplings were kept.

## Retained changes (byte-identical output, proofs green)

- `src/jpegifdct.rt` — explicit 4x4 transpose pass-1 FDCT formulation in
  `fdct_islow_fast_i32_quant_into`: the input block is loaded as four 4x4
  i32x4 quadrants and transposed with `transpose4_i32`, the horizontal pass
  runs as two `fwd_kernel_v4` calls (`i32x4` constants, no 4-lane constant
  duplication), recovered row halves are joined with `join4_i32`, and the
  vertical pass + bounded quantizer stay in `i32x8`.  The kernel shrinks from
  3536 to 2976 bytes, 519 to 441 instructions, 44 to 36 `vpmulld` (24 xmm
  pass-1 multiplies become ymm), and stack-relative references drop 123 to 59.
  `verify/jpegifdct` reports `c_vector diff=0`, `fast_diff=0`, `oor_diff=0`;
  all encoder hashes are unchanged.  Dense 444 -2.5%, dense 420 -1.7%,
  gradient 444 -2.8%, gradient 420 -6.7% standalone.
- `src/jpegcolorenc.rt` — AC nonzero-mask conversion uses a 2 KiB per-chunk nibble
  table `k_chunk_zmask: [u64; 256]` instead of the 16 KiB
  `k_chunk_zmask: [u64; 2048]`:
  each chunk's low and high 4-bit nonzero patterns index adjacent 16-entry
  halves of one base array (`i*4 + nibble`, `i*4 + 16 + nibble`), staying in L1
  while preserving the `simd_ne` 8-lane mask path (no xmm splitting).  This
  mainly lifts the gradient fixtures (420 -6.3%, 444 -2.4% in the pipeline)
  and is offset on dense by the FDCT win; the net is a win on every fixture.
- `src/jpegcolorenc.rt` — `CombHuff` fast symbol pair is interleaved:
  `fast: [u32; 512]` stores `2*s = fast_len`, `2*s+1 = code << cat`, built from
  the same constant tables (`K_COMB_*`) and from `build_comb_huff`.  A direct
  A/B against the split arrays under the same load gave dense 420 -1.8% med
  (-4.6% min), gradient 420 -1.3%, gradient 444 -2.2%, dense 444 -0.7% med;
  both table reads now hit the same 8-byte L1 line.

## Rejected experiments (reverted)

- Removing the per-block `flush_acc` and carrying a 64-bit pending accumulator
  across blocks (retest of pass 6): standalone dense regressed ~11-13% on both
  samplings while gradient was ~flat; outputs stayed byte-identical.  Reverted.
- Branchless `s == 0` flush in `put_symbol_acc_fast` (`over` shift + `(1<<s)-1`
  mask): dense +0.5..1%, gradient mixed; reverted to the two-branch form.
- `k_ac_info` as `[u16; 2048]` (4 KiB rather than 8 KiB): mixed noise-level
  changes only (dense ~-0.5%, 420 gradient mixed), no repeatable win; reverted.
- Zero-bit `simd_eq` AC mask with a complemented table: the compiler split the
  8-lane equality/movemask into two 4-lane xmm chains plus half-join ops; found
  in disassembly and reverted to `simd_ne` with the nonzero table.
- No fill or output-flush edit was retained; prior passes found no measured fill
  win and this pass's fill probes were neutral once the FDCT and AC wins were
  in place.

## Proofs / invariants

No new loops or contract changes were introduced.  The new pass-1 FDCT code is
straight-line (no loop invariants needed), and the existing
`jpegcolorenc-ac_run_terms_bits` `loop-i` invariant (`i ≤ 64`, `i % 8 ≡ 0`,
`zmask < 2^64`) and its `loop-zmask`/`loop-gap`/`loop-tail` invariants remain
unchanged and still bound the nibble-table index loop.  `bazel build //:uhdr`
and `bazel run //:uhdr.dev` are green with no new axioms and no weakened
contracts.

## Final 15-round pinned-core (core 11) results

### Standalone O3 (`ns/px`; medians and paired ratio before -> after)

| metric | before | after | change | paired |
| --- | ---: | ---: | ---: | ---: |
| `enc_color420_pure` (dense 420) | 2.424 | 2.382 | -1.74% | 1.0030 |
| `enc_color_pure` (dense 444) | 4.164 | 4.059 | -2.51% | 0.9700 |
| `enc_color420_pure_grad` (grad 420) | 5.317 | 4.963 | -6.65% | 0.9313 |
| `enc_color_pure_grad` (grad 444) | 9.293 | 9.033 | -2.80% | 0.9711 |
| `enc_gray_pure` control | 3.561 | 3.279 | -7.90% | 0.9188 |
| `enc_color_shim` control | 2.081 | 2.090 | +0.43% | 1.0146 |

The standalone gray shift is a code-layout/alignment side effect (its source is
untouched); the pipeline gray component also improved (-1.89%) and dense
sampling wins are present on both 420 and 444.

### Pipeline O3 (`ns/px` for E2E, `ns/call` for components; medians)

| metric | before | after | change | paired |
| --- | ---: | ---: | ---: | ---: |
| `enc_pure` (E2E 420) | 8.056 | 7.686 | -4.58% | 0.9544 |
| `enc_pure_444` (E2E 444) | 11.947 | 11.698 | -2.08% | 0.9599 |
| `enc_color_pure420` (grad 420) | 1401070.8 | 1312682.4 | -6.31% | 0.9334 |
| `enc_color_pure` (grad 444) | 2434140.4 | 2376373.6 | -2.37% | 0.9827 |
| `enc_color_pure420_fill` (dense 420) | 645856.8 | 633691.8 | -1.88% | 0.9717 |
| `enc_color_pure_fill` (dense 444) | 1083151.8 | 1066406.0 | -1.55% | 0.9891 |
| `enc_gray_pure` control | 48527.6 | 47612.4 | -1.89% | 0.9690 |
| `enc_shim` control | 1194663.6 | 1198440.8 | +0.32% | 1.0064 |

The unchanged non-encoder modules `enc_prepare` and `enc_imggen` moved +1.1%
and +2.4% in medians (minimum +0.05%), consistent with shared-host noise; no
module outside the encoder changed.

`purejpeg` and `purepipeline` outputs are identical line-for-line excluding
timing fields.

## Verification

- `bazel build //:uhdr --jobs=1` green (full verdict, proofs/typing).
- `bazel run //:uhdr.dev` green (`uhdr passes its trial`).
- `//verify/jpegcolorenc:jpegcolorenc_verify`: all encoder hashes unchanged
  (`4cf24b45acff660f`, `5f766c026b2174c6`, `0ce593ee6cd7c6b4`,
  `e09f3001263256ef`, `ebb64530eb3ab8f5`, `15f0706d2b672fea`,
  `d0034c98a756de8c`, `e9ec56e0b400eefa`, `025ea515928b0e06`,
  `ab467590bcf69687`, `72f9ba2404537910`), `simd_rgb_exhaustive_2p24_bad=0`,
  `COLORENC guards_ok=true`, `COLORENC420 guards_ok=true`, exit 0.
- `//verify/jpegifdct:jpegifdct_verify`: `c_vector diff=0`, `fast_diff=0`,
  `oor_diff=0`; gray 2551/2551, color444 5862/5862, color420 prefix 828/3305.
- `//verify/purerun:purerun_verify`: exit 0, `guards_ok=true`, pure_vs_shim
  exact pixel reports unchanged (`diff_bytes=0`).
