# dec pass 9 report (branch decfast9)

Base `55c00d7` (pass 8). Dedicated ratio-specialized 4:4:4 / 4:2:2 / 4:4:0
fast MCU decode and SIMD render paths, plus 4:4:0 and real-photo fixtures in
the O3 whole-program benchmark. All sampling/DRI fixtures remain byte-exact
vs libjpeg shim and colordiff; exact ensures unchanged; no new axioms and
`proofs/JpegFast.antt` unchanged.

## Changes kept

1. **Dedicated no-restart MCU fast paths (`src/jpegcolordec.rt`).**
   `decode_mcus_fast` now dispatches on sampling geometry after the 4:2:0
   path:
   - `decode_mcus_444_fast`: single Y + Cb + Cr 8x8 block per MCU (`g0/g1/g2`
     all 1x1), direct `write_plane_block` placement, incremental row/major
     position, planes validated once at entry.
   - `decode_mcus_422_fast`: two horizontally adjacent Y blocks (2x1) plus one
     Cb and one Cr block per MCU; Y second block x offset precomputed with
     `checked_add`, chroma at MCU chroma coordinates.
   - `decode_mcus_440_fast`: two vertically adjacent Y blocks (1x2) plus one
     Cb and one Cr block per MCU; Y second block y offset precomputed with
     `checked_add`.
   Each keeps its own DC predictors/bit state and matches the generic
   `decode_mcus_fast` entropy order and placement; all three still use the
   shared `fill_ac_fast` AC path and ISLOW IDCT (already optimized in pass 8),
   now invoked from ratio-specialized block loops instead of the generic
   per-component dispatch.
2. **16-pixel SIMD RGB/RGBA row renderers (`src/jpegcolordec.rt`).**
   - `render_444_block16`: 16-lane Y/Cb/Cr loads + existing `rgb_pack16` into
     direct 64-byte RGBA stores; `render_rows_444` uses block loop + scalar
     tail.
   - `render_422_block16`: 16-lane loads from Y row and the per-row Cb/Cr
     h2v1 buffers + `rgb_pack16`; `render_rows_422` keeps its h2v1 SIMD block
     chroma fill and now renders/stores 16 pixels at a time.
   - `render_440_block16`: 16-lane u16 h1v2 vertical triangle blend
     (`3*near + far + bias >> 2`, correct shift 2 for single-stage h1v2) +
     `rgb_pack16`; `render_rows_440` uses block loop + scalar tail.
   - `render_rows_420` is untouched.  All three helpers are byte-identical to
     the prior scalar/libjpeg formulas (verified on odd/even widths, DRI
     fixtures and all four ratios).
3. **Proofs/loop invariants.** `proofs/Invariants.antt` adds `loop-rem_l`
   records and termination measures for the three new fast MCU loops (bit
   state, positive `nx`/`nmy`, current coordinates `< nx`/`< nmy`, matching
   `decode_mcus_fast`'s invariants; plane placement uses total
   `write_plane_block` so no plane-length conditions are needed). Existing
   render-loop invariants were extended with `loop-xb` for the new SIMD
   block loops in `render_rows_444/422/440`. No changes to contracts or
   axioms; full `//:uhdr` theorem verdict green.
4. **Benchmark fixtures (`bench/purepipeline`).** `genratios.c` replaces
   `gen422.c` and generates 512x512 q90 4:2:2 and 4:4:0 gradient/dense-fill
   fixtures; `main.rt` times both ratios pure+shim (`dec_color_pure422_*`,
   `dec_color_pure440_*` and shim controls). Optional `genreal.c` generates
   512x512 q90 4:2:0/4:4:4/4:2:2/4:4:0 fixtures from a real source JPEG
   (bilinear resize; `run.sh` uses it when `REALSRC` is set), and `main.rt`
   times pure+shim via the shared `bench_color_fixture` helper
   (`dec_color_pure{420,444,422,440}_real`, `dec_color_shim..._real`).

## Measurements: 15 interleaved pinned-core before/after (O3 whole-program)

Host load was high and absolute frequencies drifted (raw medians roughly
1.8× apart), so paired per-round ratios B/A are primary. Before/after are the
same updated bench source built from base vs this pass, alternating order each
round on core 9 (taskset). Raw JSON:
`/home/mgt/.hermes/cache/scratch/decfast9/final_ab_15_raw.json`; binary
fixtures under the same scratch dir. All `chk`, `len_sum`, `warm_len` and
`bad=0` matched before/after on every line (output checksums identical).
"Timediff" = median after/before − 1 (negative is faster; paired ratio is
before/after).

| Line | Before med | After med | Paired ratio B/A | Time change |
|---|---:|---:|---:|---:|
| `dec_color_pure` (444 gradient) | 8.290 ms | 7.293 ms | 1.1291 | **-11.4%** |
| `dec_color_pure_fill` (444 dense) | 3.718 ms | 2.537 ms | 1.4855 | **-32.7%** |
| `dec_color_pure444_real` (444 real) | 4.228 ms | 3.087 ms | 1.3823 | **-27.7%** |
| `dec_color_pure422_grad` (422 gradient) | 6.288 ms | 5.215 ms | 1.2100 | **-17.4%** |
| `dec_color_pure422_fill` (422 dense) | 2.770 ms | 1.655 ms | 1.6876 | **-40.7%** |
| `dec_color_pure422_real` (422 real) | 3.699 ms | 2.630 ms | 1.4340 | **-30.3%** |
| `dec_color_pure440_grad` (440 gradient) | 6.438 ms | 5.017 ms | 1.2835 | **-22.1%** |
| `dec_color_pure440_fill` (440 dense) | 3.151 ms | 1.680 ms | 1.8834 | **-46.9%** |
| `dec_color_pure440_real` (440 real) | 4.117 ms | 2.714 ms | 1.5390 | **-35.0%** |
| `dec_color_pure420` (420 gradient) | 3.962 ms | 3.990 ms | 1.0000 | neutral |
| `dec_color_pure420_fill` (420 dense) | 1.566 ms | 1.588 ms | 0.9967 | neutral (-0.3%) |
| `dec_color_pure420_real` (420 real) | 2.244 ms | 2.241 ms | 0.9967 | neutral (-0.3%) |
| `dec_apply` control | 2.359 ms | 2.386 ms | 0.9921 | -0.8% noise |
| `dec_gray_pure` control | 0.114 ms | 0.114 ms | 0.9966 | -0.3% noise |
| `dec_color_shim` (420 grad ctrl) | 3.535 ms | 3.532 ms | 1.0008 | flat |
| `dec_color_shim_fill` (420 dense ctrl) | 1.576 ms | 1.575 ms | 1.0002 | flat |
| `dec_color_shim422_grad` control | 4.513 ms | 4.514 ms | 0.9999 | flat |
| `dec_color_shim422_fill` control | 1.766 ms | 1.767 ms | 0.9983 | flat |
| `dec_color_shim440_grad` control | 4.870 ms | 4.871 ms | 0.9986 | flat |
| `dec_color_shim440_fill` control | 2.209 ms | 2.210 ms | 0.9977 | flat |
| `dec_color_shim420_real` control | 1.613 ms | 1.619 ms | 0.9976 | flat |
| `dec_color_shim444_real` control | 2.120 ms | 2.139 ms | 0.9982 | flat |
| `dec_color_shim422_real` control | 1.813 ms | 1.815 ms | 0.9943 | flat |
| `dec_color_shim440_real` control | 2.258 ms | 2.257 ms | 0.9993 | flat |

All ratio-specialized paths improve strongly on gradient, dense and real
fixtures: 4:2:2 17-30% gradient/real and 41% dense; 4:4:4 11-28%; 4:4:0
22-35% gradient/real and 47% dense. 420 gradient/dense/real lines are neutral
(within ±0.3%) and all shim controls are flat (≤0.6% noise), so the gains are
not fixture-wide drift.  (A separate pipeline E2E quick check saw `dec_pure`
also move, but its standalone `dec_color_pure420` was neutral there too; that
shift is attributed to whole-program codegen/layout, not a 420 path change.)

## Verification

- `bazel run //:uhdr.dev --jobs=1`: `uhdr passes its trial.`
- `verify/jpegcolordec`: all 420 (x1/x2/x3/x5), 444, 422, 440 and all five
  DRI restart fixtures `exact=true` (`diff_bytes=0`, `max_diff=0`);
  truncated/grayscale rejected (`bad_ok=true`).
- `verify/colordiff`: 96 cases, `A420 exact=96`, `A444 exact=96`, C pure
  decoder 96 exact, 0 diff bytes.
- `verify/purerun`: 420 2942/2983, 444 3123/3117, exact 1024/884,
  `guards_ok=true`.
- Bench fixtures: all gradient/dense/real lines `bad=0`; `chk` and stream/
  pixel lengths identical before/after and match shim output.
- Full `//:uhdr` build checked green (no new axioms, exact ensures intact).
