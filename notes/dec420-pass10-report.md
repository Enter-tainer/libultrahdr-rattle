# dec pass 10 report (branch decfast10)

Base `ab9b73f`. Focused 4:2:0 decoder pass: profiled 4:2:0 gradient / dense
fill / real-photo separately, removed the per-AC-coefficient zigzag bound
branch in `fill_ac_fast` (branch-free 6-bit mask over the static zigzag
permutation), preserving byte-exact output for 420/444/422/440 and DRI
streams, exact contracts, and a green full `//:uhdr` build with no new axioms
or proof-goal changes.

## Stage profile (4:2:0, separate fixtures)

Measured with temporary stage-skip probe variants of `decode_color_jpeg`
(skip render / skip IDCT / skip MCU decode; probe binaries discarded) on
512x512 q90 fixtures, 420 fast phase:

| Stage | gradient | dense fill | real |
|---|---:|---:|---:|
| parse + table build + plane/pixel allocation | ~10% | ~27% | ~9% |
| entropy (DC/AC/MCU) + block placement | ~62% | ~43% | ~39% |
| IDCT | ~19% | ~9% | ~37% |
| `render_rows_420` (fancy upsample + RGB) | ~8% | ~22% | ~15% |
| total (fast phase) | ~2.2 ms | ~0.7 ms | ~1.0 ms |

The shared AC loop is the largest single component for gradient and remains
the largest fixed entropy share for dense/real; the retained optimization
targets that loop. Profiling also found parse entropy-scan cost (~9% gradient,
~27% dense with a 4-byte unroll probe) and render/IDCT opportunities, but
those experiments either regressed/lacked net gain or touched out-of-scope
shared parser proofs (see below).

## Change kept

**Branch-free zigzag placement in `fill_ac_fast` (`src/jpegcolordec.rt`).**
`ZIGZAG_NAT` is a static permutation of 0..63, so each AC coefficient's
natural index is already < 64. The three placement paths (resolved 10-bit
combined entry, extended-magnitude entry, and long-code `huff_left_64`
fallback) previously loaded the zigzag value, checked `nat >= 64`, and then
stored into `coeff[nat]`. Replace the compare/branch with a single 6-bit mask
`nat = (zz[k2] as usize) & 63`, and store directly. Since the table values
are all in 0..63, the mask is an exact identity for every valid K.5 zigzag
index and never changes output; malformed table/index bounds are still
rejected by the existing `kk + run`/distance checks and bitstream validation.
This removes one compare+branch from every resolved AC symbol (plus the
extended/long paths) in the shared AC loop, benefiting all sampling ratios.

No new loops or contracts were added: all loop invariants and `JpegColorDec`
proofs are unchanged (existing goals still discharge); `src/jpegmulti.rt`,
`imapply`, `jpegcolorenc`, and bench files were not modified.

## Measurements: 15 interleaved pinned-core O3 before/after

Same updated bench source built from base (`before_perf`) vs this pass
(`after_final`), alternating order each round on core 9 (taskset), 15 rounds;
`dec_color` gradient/dense/real for 420/444/422/440, `dec_gray_pure` control,
libjpeg shim controls, and pipeline E2E `dec_pure` / `dec_pure_444` /
`dec_shim`. Style as pass 9: paired per-round ratio A/B is primary (B faster
when >1); raw medians shown for reference. All `chk`, `bad=0`, `len_sum` and
`warm_len` matched before/after and shim; raw JSON:
`/home/mgt/.hermes/cache/scratch/decfast10/final_ab_15_raw.json`.

| Line | Before med | After med | Paired ratio A/B | Change (paired) |
|---|---:|---:|---:|---:|
| `dec_color_pure420` (420 gradient) | 2.036 ms | 2.009 ms | 1.0145 | **-1.4%** |
| `dec_color_pure420_fill` (420 dense) | 0.669 ms | 0.650 ms | 1.0233 | **-2.3%** |
| `dec_color_pure420_real` (420 real) | 0.964 ms | 0.956 ms | 1.0090 | **-0.9%** |
| `dec_color_pure` (444 gradient) | 3.781 ms | 3.728 ms | 1.0166 | **-1.6%** |
| `dec_color_pure_fill` (444 dense) | 1.048 ms | 1.018 ms | 1.0302 | **-2.9%** |
| `dec_color_pure444_real` (444 real) | 1.320 ms | 1.319 ms | 1.0009 | -0.1% |
| `dec_color_pure422_grad` (422 gradient) | 2.676 ms | 2.648 ms | 1.0109 | **-1.1%** |
| `dec_color_pure422_fill` (422 dense) | 0.717 ms | 0.700 ms | 1.0152 | **-1.5%** |
| `dec_color_pure422_real` (422 real) | 1.098 ms | 1.097 ms | 1.0016 | -0.2% |
| `dec_color_pure440_grad` (440 gradient) | 2.520 ms | 2.484 ms | 1.0145 | **-1.4%** |
| `dec_color_pure440_fill` (440 dense) | 0.700 ms | 0.683 ms | 1.0287 | **-2.8%** |
| `dec_color_pure440_real` (440 real) | 1.123 ms | 1.123 ms | 1.0001 | -0.0% |
| `dec_gray_pure` control | 47.83 µs | 48.21 µs | 1.0138 | +1.4% (noise, tiny) |
| `dec_pure` (420 pipeline E2E) | 10.47 ns/px | 10.36 ns/px | 1.0103 | **-1.0%** |
| `dec_pure_444` (444 pipeline E2E) | 17.14 ns/px | 16.89 ns/px | 1.0114 | **-1.1%** |
| `dec_shim` (control) | 9.91 ns/px | 9.94 ns/px | 0.9955 | flat (+0.4% noise) |

Libjpeg shim controls (`dec_color_shim*` 420/422/440 gradient/fill/real) were
flat within ±0.3%; output checksums/lengths identical before/after on every
line. All 420/422/444/440 fixture classes improved or stayed flat; dense
fixtures gain most because every block's AC placement branch is removed.

## Experiments profiled and reverted / not kept

- **Compact 10-bit AC entry packing** (step=run+1, raw diff in low 16):
  benchmarked ~1–2% additional gradient gain, but introduced new proof
  obligations about arbitrary table-entry contents (step≥1, cons≤n_l, signed
  narrow cast), requiring table-content invariants not expressible under the
  existing proved DecHuff interface; reverted to keep exact proofs intact.
- **IDCT sparse-row fast paths** (max natural row 0/1): stage skipping showed
  max-row≤1 blocks account for ~24% on real 420 and skipping their IDCT
  saves ~9%, but a concrete specialized pass-1 path cost ~as much as the
  generic pass and grew `idct_fast_into` by ~4KB (code-layout/icache loss);
  net ~0%, reverted.
- **Wider SIMD render (`u8x32` / 64-pixel block)**: core::simd exposes up
  to 512-bit vector types here (`u8x32` exists but `u8x128`/`u32x32` do not),
  so a 32-pixel RGBA pack cannot be expressed without extra half-splitting;
  reverted. Skipping `build_colsum_pad` showed vertical pad build is negligible
  (~0%), so render is dominated by RGB packing/transposes.
- **Entropy-scan 4-byte unroll in `src/jpegmulti.rt`** (out of scope; profile
  only): parse probe showed ~2x scan speedup on large streams (~130µs saved on
  422 gradient), but the change required new recursive spec-proof obligations
  outside this pass's JpegColorDec scope and its decode-level net gain was
  offset by code-layout effects; not kept.

## Verification

- `bazel build //:uhdr --jobs=1`: green (full theorem verdict, no new axioms,
  existing loop invariants/proofs unchanged).
- `bazel run //:uhdr.dev --jobs=1`: `uhdr passes its trial.`
- `verify/jpegcolordec`: all 420 (x1/x2/x3/x5), 444, 422, 440 and all DRI
  restart fixtures `exact=true` (`diff_bytes=0`, `max_diff=0`); truncated and
  grayscale rejected (`bad_ok=true`, summary all true).
- `verify/colordiff`: 96 cases, `A420 exact=96`, `A444 exact=96`, C pure
  decoder 96 exact, 0 diff bytes (summary file restored; no expected values
  changed).
- `verify/purerun`: 420 2942/2983, 444 3123/3117, exact 1024/884,
  `guards_ok=true`.
- Bench fixtures: all gradient/dense/real lines `bad=0`; `chk` and stream/
  pixel lengths identical before/after.
