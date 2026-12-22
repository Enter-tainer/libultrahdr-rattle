# purepipeline: in-process JPEGR pipeline vs libjpeg-turbo 2.1.5 and Google libultrahdr (C++)

> **Benchmark sphere B1 — in-process UltraHDR system (not a JPEG-codec benchmark).** This harness times the complete JPEGR pipeline (gain maps, colour/transfer math, metadata, container, JPEG codec) in memory, including matched gradient/dense/real fixtures. For the fairness protocol and non-like-for-like list see `bench/METHODOLOGY.md` and `docs/benchmarks.md`. Historical raw-log/target labels such as `*_shim` denote the **libjpeg-turbo 2.1.5** comparison path; they are not Google libultrahdr. This is not the full-process `bake` CLI protocol.


Unproved benchmark harness (separate Bazel package, `proved = False`; no
`src/`, `specs/` or `proofs/` changes) that times the full pure-Rattle JPEGR
drivers (`purerun`: `encode_jpegr_full_pure` / `decode_render_full_pure`)
against the libjpeg-shim drivers (`encrun` / `decrun`: `encode_jpegr_full` /
`decode_render_full`) on the same 512x512 synthetic SDR/HDR RGBA8888 gradient
inputs (s=8, q=90, realtime one-pass, XMP off, luminance on, base-cg on), plus
a C++ libultrahdr v2.0.2 baseline.

## Files

- `src/main.rt` - Rust-dialect Rattle benchmark binary (`purepipeline_perf`
  O3 whole-program).  One warmup + `ITERS=5`
  timed calls per `E2E` line (`enc_pure`, `enc_pure_444`, `enc_shim`,
  `dec_pure`, `dec_pure_444`, `dec_shim`) and per `COMP` line (component
  breakdown: `enc_prepare`, `enc_imggen`, `enc_color_pure`,
  `enc_color_pure420`, `enc_color_pure_fill`, `enc_color_pure420_fill`,
  `enc_gray_pure`, `enc_finalize`, `enc_color_shim`, `enc_gray_shim`,
  `dec_probe` (1000 calls), `dec_color_pure`, `dec_color_pure420`,
  `dec_gray_pure`, `dec_apply`, `dec_color_shim`, `dec_gray_shim`).  The
  `*_fill` COMP lines time the same colour encoders on the exact dense
  `bench/purejpeg` fixture for matched cross-harness comparisons.  `WARM`
  lines report the timed warmup call (`enc_pure`, `enc_pure_444`,
  `enc_prepare`, `enc_color_pure`, `enc_color_pure420`, `enc_gray_pure`,
  `enc_finalize`) for warm-vs-repeated analysis.
- `bench/purepipeline/genratios.c` - small libjpeg encoder generating the 512x512
  q90 4:2:2 and 4:4:0 gradient/dense-fill fixtures used by the 422/440 decoder
  lines.
- `bench/purepipeline/genreal.c` - optional libjpeg encoder generating 512x512 q90
  4:2:0/4:4:4/4:2:2/4:4:0 real-photo fixtures from a source JPEG (bilinear
  resize); `run.sh` enables it when `REALSRC=<source.jpg>` is set.
- `bench.cpp` - C++ libultrahdr baseline (static `libuhdr.a` v2.0.2, g++ -O3):
  encodes the same gradient (HDR intent packed as 32bppRGBA1010102/HLG since
  the C++ API rejects RGBA8888 HDR intent) and decodes that stream with the
  decoder defaults (64bppRGBAHalfFloat/LINEAR/FLT_MAX boost).  Directional
  baseline only; input HDR packing, output format/transfer and decoder boost
  weighting differ from the Rattle driver.  Encoded stream size is close
  (C++ 399974 B vs pure 401157 B; both main JPEGs are 4:4:4, versus the
  shim/libjpeg 4:2:0 212694 B stream).
- `run.sh` - builds the O3 Rattle binary (unless `SKIP_BUILD=1`), g++s
  `bench.cpp`, runs the executables 15 times interleaved (rotating order)
  pinned with `taskset -c 5`, and prints min/median via Python `statistics`.
- `BUILD.bazel` - the unproved `rattle_binary` target (`cc_deps = []`).

## Build and run

```bash
systemd-run --user --scope --collect --unit=b-purerunbench -p MemoryMin=10G \
  bash -c 'cd /home/mgt/projects/libultrahdr-benchpure4 && \
    bazel build //bench/purepipeline:purepipeline_perf --jobs=1'
SKIP_BUILD=1 ./bench/purepipeline/run.sh /home/mgt/.hermes/cache/scratch/purepipeline_raw.txt
```

C++ baseline build (inside `run.sh`):

```bash
g++ -O3 -std=c++17 \
  -I /home/mgt/projects/libultrahdr -I third_party/jpeg/include \
  bench/purepipeline/bench.cpp /home/mgt/.hermes/cache/scratch/uhdr-build/libuhdr.a \
  -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lpthread -lm -o purepipeline_cpp
```

`UHDR_LIBDIR` can point at another local `libuhdr.a` build.  Pure and shim
encode use the same SDR/HDR input; each decode consumes the JPEGR produced by
that path (pure 4:4:4 primary + 64x64 gray gain map vs shim/libjpeg 4:2:0
primary + 64x64 gray gain map).  The requested O3 whole-program build is the
only Rattle build timed here; a dev-build scratch attempt succeeded for
encode/encode-components but trace-trapped (SIGTRAP) in 512x512 pure colour
decode (likely unoptimised recursion stack/table exhaustion), so dev numbers
are not reported.

## Fixture reconciliation and 128-bit AC bit writer (2026-12-21)

Clean 15 interleaved pinned-core (core 9, host load ~12 decaying, no heavy
sibling rattle build during the measured session) before/after on the same
harness (`encpipe_final_pipeline_raw.txt`; before = base HEAD `8decc5a` binary,
after = 128-bit pending-bit AC writer in `jpegcolorenc`):

| Metric | Before min / med | After min / med | After med ms | Change (med) |
|---|---:|---:|---:|---:|
| `enc_pure` (420) | 10.872 / 10.987 ns/px | **8.465 / 8.548** | 2.241 | **-22.2% (1.286x)** |
| `enc_pure_444` | 17.513 / 17.593 | **13.127 / 13.201** | 3.461 | **-25.0% (1.333x)** |
| `enc_shim` (control) | 7.758 / 7.863 | 7.785 / 7.843 | 2.056 | flat (-0.3%) |
| `enc_color_pure420` (gradient) | 2097519.6 / 2114801.8 ns | **1470319.6 / 1479006.0** | 1.479 | **-30.1% (1.430x)** |
| `enc_color_pure` (444 gradient) | 3848443.8 / 3875160.6 | **2691835.6 / 2706067.4** | 2.706 | **-30.2% (1.432x)** |
| `enc_color_pure420_fill` | 634387.6 / 639905.0 | 641929.8 / 647542.2 | 0.648 | +1.2% |
| `enc_color_pure_fill` (444) | 1070813.2 / 1080182.2 | 1093553.6 / 1098638.0 | 1.099 | +1.7% |
| `enc_prepare` | 622338.2 / 628357.0 | 617675.4 / 630325.0 | 0.630 | flat (+0.3%) |
| `enc_gray_pure` | 43610.6 / 46603.0 | 44277.4 / 46004.6 | 0.046 | flat (-1.3%) |
| `enc_finalize` | 45563.4 / 49518.4 | 45132.8 / 48000.4 | 0.048 | -3.1% (noise) |

`enc_pure` after is **1.090x slower** than the shim driver (min 1.087x) vs
1.397x before in this session; gradient colour420 is 1.26x slower than shim
colour (`enc_color_shim` 1.196 ms) vs 1.77x before.  Decode controls
(`dec_pure`, `dec_pure_444`, `dec_shim`, `dec_apply`, colour/gray components)
are flat within 0.2%.  All non-timing fields (`bad=0`, stream lengths, `chk`,
`len_sum`, warm lengths) are byte-identical before/after and match §16/§18:
`pure_bytes=213046`, `pure444_bytes=401157`, `shim_bytes=212694`.

Fixture reconciliation: the old §18 apparent gap (`enc_color_pure420` 2.768 ms
in the pipeline vs standalone `enc_color420_pure` 0.820 ms) was **fixture
skew, not wrapper overhead**: the pipeline gradient fixture produces 208931 B
(q90 4:2:0) with ~43 nonzero quantized AC coefficients per block, while the
`purejpeg` fill fixture produces 105748 B with ~7 nonzero AC coefficients per
block.  With both harnesses now timing both fixtures the matched before/after
numbers agree: gradient pipeline 2.115 ms vs standalone 2.084 ms (1.015x),
fill pipeline 0.640 ms vs standalone 0.633 ms (1.011x); the new `*_grad`
KERNEL lines in `bench/purejpeg` print `warm_len=397042/208931` and
`len_sum=1985210/1044655`, identical to the pipeline gradient COMP lines,
and the new `*_fill` COMP lines print `warm_len=206127/105748` and
`len_sum=1030635/528740`, identical to `bench/purejpeg`.

Warm vs repeated (`WARM` lines, after binary): `enc_pure` warm median 2.607 ms
vs repeated median 2.241 ms (+16.3%; first-call allocator/page-fault/cache
warmup); `enc_pure_444` 3.744 vs 3.461 ms (+8.2%); `enc_prepare` 0.666 vs
0.630 ms (+5.6%); `enc_color_pure420` 1.506 vs 1.479 ms (+1.8%);
`enc_color_pure` 2.769 vs 2.706 ms (+2.3%); `enc_gray_pure` 0.066 vs 0.046 ms
(+20 µs); `enc_finalize` 0.047 vs 0.048 ms (noise).  Summed after components
(prepare + colour420 + gray + finalize = 2.203 ms) vs E2E 2.241 ms leaves
only 0.038 ms (1.7%) wrapper/return/allocation overhead; constant Huffman
tables are already built at compile time and the per-call qtable build is
~1.4-2.3 µs (notes/colenc-opt5-report.md), so there is no meaningful
first-call table rebuild.  A temporary skip-AC experiment before the rewrite
showed bit emission was ~69% of gradient colour encode (17.50 -> 5.47 ns/px
loaded), motivating the 128-bit writer (emits the top 8 bytes at once via
`flush_acc` when >=64 bits are pending, keeping `nacc <= 63` between
symbols).  Remaining: colour420 1.479 ms is 66% of E2E and still 1.26x shim
colour; `enc_prepare` 0.630 ms (28%) is imggen sampling-dominated; the
residual colour cost is the per-symbol lookup chain (zigzag_nat -> qcz ->
k_ac_info -> fast_len/shifted) plus fixed FDCT/quant/fill; fill fixtures show
+1.2-1.7% layout trade-off.  `verify/jpegcolorenc` fixture hashes and
`verify/purerun` (420 2942/2983, 444 3123/3117, exact 1024/884,
guards_ok=true) are unchanged; `bazel build //:uhdr` full theorem+typing is
green (300.5 s) with no proof or axiom edits.

## Decode pass 8 fixture reconciliation, 422 coverage and results (2026-12-21)

The harness now also times **both fixtures for 420/444/422** in one binary so
pipeline and shim comparisons use identical fixture bytes (and, for 422, the
exact same libjpeg-encoded JPEG stream for pure and shim).  `run.sh` builds
`gen422.c` and generates 512x512 q90 4:2:2 gradient/fill fixtures, passing
their paths as optional argv to the Rattle binary:

- 420 gradient `dec_color_pure420` (pure 213046 B JPEGR) / dense fill
  `dec_color_pure420_fill` (105748 B), with shim `dec_color_shim` /
  `dec_color_shim_fill` on the same source images (shim gradient JPEGR primary
  212694 B; fill 422 etc. generated separately).
- 444 gradient `dec_color_pure` (401157 B) / dense `dec_color_pure_fill`
  (206127 B).
- 422 gradient `dec_color_pure422_grad` (273470 B libjpeg JPEG, same bytes for
  `dec_color_shim422_grad`) and dense `dec_color_pure422_fill` (111217 B, same
  bytes for `dec_color_shim422_fill`).  There is no pure 422 encoder variant,
  so no 422 pipeline E2E line; component decode is compared directly.

Clean 15 interleaved pinned-core (core 9) before/after on this harness (host
load high; before/after alternate, paired ratios primary; unchanged shim
control lines flat 0.996-1.006; all `chk`/lengths identical).  Raw:
`/home/mgt/.hermes/cache/scratch/decfast8/final_ab_15_raw.json`.

| Line | Before med | After med | Paired ratio B/A | Change |
|---|---:|---:|---:|---:|
| `dec_pure` (420 E2E) | 13.896 ns/px (3.643 ms) | 12.630 ns/px (3.311 ms) | 1.1105 | **-9.6%** |
| `dec_pure_444` | 23.9 ns/px (6.27 ms) | 21.5 ns/px (5.64 ms) | 1.1068 | **-9.8%** |
| `dec_color_pure420` (420 grad) | 2.596 ms | 2.242 ms | 1.1587 | **-13.7%** |
| `dec_color_pure420_fill` (420 dense) | 0.760 ms | 0.718 ms | 1.0522 | **-5.5%** |
| `dec_color_pure` (444 grad) | 5.186 ms | 4.604 ms | 1.1213 | **-11.2%** |
| `dec_color_pure_fill` (444 dense) | 1.699 ms | 1.636 ms | 1.0420 | **-3.7%** |
| `dec_color_pure422_grad` (422 grad) | 3.826 ms | 3.415 ms | 1.1186 | **-10.8%** |
| `dec_color_pure422_fill` (422 dense) | 1.298 ms | 1.283 ms | 1.0098 | **-1.2%** |

No ratio regressed on either fixture.  Gradient 4:2:0 has ~43 nonzero AC
coefficients/block (~270k AC symbols/image, 98% code length ≤8) vs dense fill
~6.7 coefficients/block (~47k symbols, 38% code length >8 / 34% length 16);
pass 8 keeps a left-aligned AC bit buffer, adds split len/sym tables, and a
10-bit combined code+magnitude L1 lookup (93% of gradient symbols resolved
in one lookup).  Full details, proofs, stage breakdown and remaining work:
`notes/dec420-pass8-report.md`.  The older fill-only standalone `bench/purejpeg`
decoder lines remain valid for the dense fixture; the pipeline harness above
now carries the matched gradient+fill pairs for 420/422/444.

Prior measurement on master `b5fbaea` (2026-12-20, 15 interleaved pinned-core
rounds on a clean-ish host load ~2-3; includes #136/#138 encfast3/4, #135
decfast3, #141 decfast4, #130 applyrem, #132/#139 bake parity, #134 genopt2):
`enc_pure` (420 default) median 13.487 ns/px (min 13.416, 3.536 ms/img;
**1.400x faster** vs section 16's 18.884 ns/px, **2.51x faster than C++**
33.827 ns/px / 8.868 ms, still 1.70x slower than shim 7.917 ns/px / 2.075 ms);
`dec_pure` (420 default) median 20.167 ns/px (min 20.115, 5.287 ms/img;
**1.205x faster** vs section 16's 24.301 ns/px, **3.36x faster than C++**
67.826 ns/px / 17.780 ms, still 1.49x slower than shim 13.535 ns/px /
3.548 ms).  4:4:4 pure variants: `enc_pure_444` 22.573 (5.917 ms),
`dec_pure_444` 34.237 (8.975 ms).  Pure 420 stream 213046 B vs shim 212694 B,
pure 444 401157 B, C++ 399974 B.  All fixture checks (`bad=0`, `chk`,
lengths) match section 16 / `purepipeline_raw420.txt` exactly; component
breakdown medians: 420 encode colour 2.768 ms = 78.3% of pure encode,
prepare 0.627 ms, gray 0.046 ms, finalize 0.027 ms (444 colour 5.162 ms);
decode colour 3.621 ms = 68.5%, apply 1.646 ms = 31.1%, gray 0.046 ms (444
colour 7.308 ms).  Raw `purepipeline_raw_bench4_clean.txt`;
`verify/purerun` passes (420 2942/2983, 444 3123/3117, exact 1024/884,
guards_ok=true).  See `notes/perf-plan.md` section 18 for methodology,
before->after table, ratios, standalone kernel and bake numbers, and caveats;
sections 10/12/13/14/15/16 and earlier README values are historical baselines.

## Decode pass 9 dedicated 422/444/440 paths and real fixtures (2026-12-21)

`genratios.c` replaces the older 422-only generator and produces both 4:2:2
and 4:4:0 gradient/dense-fill fixtures at the same 512x512 q90 settings;
`argv[4..] = [422_grad.jpg, 422_fill.jpg, 440_grad.jpg, 440_fill.jpg]` enables
the 422/440 pure and shim decode lines.  Passing optional `argv[8..] =
[420.jpg, 444.jpg, 422.jpg, 440.jpg]` enables the same pure/shim timing on
real-photo fixtures generated by `genreal.c` (`REALSRC=` in `run.sh`), with
matching checksums on all four ratios.  Pass 9 adds ratio-specialized MCU
decode loops for 4:4:4 (single-block MCU), 4:2:2 (two horizontal Y blocks),
and 4:4:0 (two vertical Y blocks), plus 16-pixel SIMD RGB/RGBA renderers for
4:4:4, 4:2:2 and 4:4:0 (420's renderer is untouched).  Full 15-round
interleaved pinned-core before/after raw data:
`/home/mgt/.hermes/cache/scratch/decfast9/final_ab_15_raw.json`; all
`chk`, lengths and `bad=0` matched before/after.  Details:
`notes/dec420-pass9-report.md`.

## Final reproducible refresh on master `ab9b73f` (branch `bench5`, 2026-12-21)

15 interleaved pinned-core (core 5) rounds of O3 whole-program vs
g++ `-O3` C++ (fresh static `libuhdr.a` v2.0.2, host `libjpeg.so.8`) and
libjpeg shim drivers, with all optional fixtures enabled: 422/440
gradient+dense (`genratios.c`) and real 420/444/422/440 (`genreal.c` from
`REALSRC=/home/mgt/.hermes/cache/scratch/gallery-primary.jpg`).  Host load
~12-32 with sibling proof builds active, so interleaved min/median and paired
ratios are primary; raw `/home/mgt/.hermes/cache/scratch/bench5/purepipeline_raw.txt`,
full discussion `notes/perf-plan.md` §22.  E2E ns/px min / med (med ms/img):

| Pipeline | min / med ns/px | med ms | Comparator |
|---|---:|---:|---|
| `enc_pure` (420) | 7.926 / **7.983** | 2.093 | 1.058x slower shim (7.546, 1.978 ms); **4.20x faster C++** (33.517, 8.786 ms) |
| `enc_pure_444` | 11.803 / **11.883** | 3.115 | 4.68x slower shim; 2.82x faster C++ |
| `enc_shim` | 7.485 / **7.546** | 1.978 | control |
| `enc_cpp` | 33.317 / **33.517** | 8.786 | control |
| `dec_pure` (420) | 10.421 / **10.457** | 2.741 | 1.058x slower shim (9.881, 2.590 ms); **6.47x faster C++** (67.708, 17.749 ms) |
| `dec_pure_444` | 17.032 / **17.080** | 4.477 | 1.73x slower shim; 3.96x faster C++ |
| `dec_shim` | 9.845 / **9.881** | 2.590 | control |
| `dec_cpp` | 67.061 / **67.708** | 17.749 | control |

vs §18: `enc_pure` 13.487 -> 7.983 (1.69x faster), `enc_pure_444` 22.573 ->
11.883 (1.90x), `dec_pure` 20.167 -> 10.457 (1.93x), `dec_pure_444` 34.237 ->
17.080 (2.01x); vs §19/§21 after: enc 8.548 -> 7.983 (-6.6%), enc444 13.201 ->
11.883 (-10.0%), dec 13.229 -> 10.457 (-20.9%), dec444 23.195 -> 17.080
(-26.4%).  Component medians (ms): `enc_prepare` 0.559 (imggen 0.557),
`enc_color_pure420` 1.400 (5.341 ns/px, 1.173x shim colour, 66.9% of enc),
`enc_color_pure` 444 gradient 2.433 (9.283 ns/px, 2.04x shim), dense fill
0.641 / 1.078, `enc_gray_pure` 0.045, `enc_finalize` 0.048; `dec_color_pure420`
2.029 (7.738 ns/px, 1.108x shim, 74.0% of dec), `dec_color_pure` 444 gradient
3.768 (14.374 ns/px, 2.06x shim), `dec_apply` **0.688** (2.626 ns/px, -15.4% vs
§21 after 0.813, -58.2% vs §18 1.646), `dec_gray_pure` 0.048.  Component sums
encode 2.052 vs E2E 2.093 ms (+2.0%), decode 2.765 vs 2.741 (-0.024 noise).

Per-sampling / fixture decode component medians (min / med ns/px, med ms) with
same-fixture shim control:

| Ratio/fixture | Pure min / med ns/px | med ms | Shim med ns/px (ms) | Pure/shim |
|---|---:|---:|---:|---:|
| 420 gradient | 7.701 / **7.738** | 2.029 | 6.986 (1.831) | 1.108x |
| 420 dense | 2.515 / **2.528** | 0.663 | 2.336 (0.612) | 1.082x |
| 420 real | 7.015 / **7.037** | 1.845 | 6.308 (1.654) | 1.116x |
| 444 gradient | 14.350 / **14.374** | 3.768 | 6.986 (1.831) | 2.057x |
| 444 dense | 3.946 / **3.969** | 1.040 | 2.336 (0.612) | 1.699x |
| 444 real | 11.414 / **11.441** | 2.999 | 10.119 (2.653) | 1.131x |
| 422 gradient | 10.134 / **10.171** | 2.666 | 9.053 (2.373) | 1.123x |
| 422 dense | 2.689 / **2.703** | 0.709 | 2.817 (0.738) | **0.960x** |
| 422 real | 8.529 / **8.567** | 2.246 | 7.542 (1.977) | 1.136x |
| 440 gradient | 9.560 / **9.600** | 2.517 | 9.669 (2.535) | **0.993x** |
| 440 dense | 2.636 / **2.658** | 0.697 | 3.653 (0.958) | **0.728x** |
| 440 real | 8.380 / **8.408** | 2.204 | 8.251 (2.166) | 1.017x |

Streams: 422/440 gradient/dense 273470/111217 and 268160/115250 B (same bytes
pure and shim); real 420/444/422/440 177901/276354/209480/206252 B; 420/444
pure JPEGR 213046/401157 B vs shim 212694 B.  Checksums/lengths unchanged:
all common fields byte-identical to `purepipeline_raw_bench4_clean.txt`;
`bad=0` on every line all 15 rounds; gradient/dense/real pure and shim `chk`
match per fixture (420 grad 2200, 420 dense 2610, 420 real 2280; 444 grad
2650, 444 dense 2145, 444 real 2225; 422 grad 2575, dense 2615, real 2325;
440 gradient 2225, dense 2145, real 2250; apply 2630); E2E chk unchanged
(enc 2360, dec_pure 2630, dec_pure_444 2640, dec_shim 2635, dec_cpp 1800);
fixture bytes `pure_bytes=213046 pure444_bytes=401157 shim_bytes=212694
cpp_bytes=399974`.  `purerun_verify` passes (420 2942/2983, 444 3123/3117,
exact 1024/884, guards_ok=true).  Raw/summary under
`/home/mgt/.hermes/cache/scratch/bench5/`; `last_run_summary.txt` holds this
run.

## Final reproducible refresh on master `4717a8b` (branch `benchfinal`, 2026-12-21)

15 interleaved pinned-core (core 5) rounds of O3 whole-program vs g++ `-O3`
C++ (static `libuhdr.a` v2.0.2 from `bench5/uhdr-build`) and libjpeg shim
drivers, all optional fixtures enabled: 422/440 gradient+dense
(`genratios.c`) and real 420/444/422/440 (`genreal.c` from
`REALSRC=/home/mgt/.hermes/cache/scratch/benchfinal/gallery-primary.jpg`).
No harness changes in this task.  Host load ~14-13 with sibling work; raw
`/home/mgt/.hermes/cache/scratch/benchfinal/purepipeline_raw.txt`, full
discussion `notes/perf-plan.md` §23.  E2E ns/px min / med (med ms/img):

| Pipeline | min / med ns/px | med ms | Comparator |
|---|---:|---:|---|
| `enc_pure` (420) | 7.691 / **7.998** | 2.097 | **0.972x shim** 8.229 (2.157 ms; shim moved +9.1% vs §22); **4.51x faster C++** 36.098 (9.463 ms) |
| `enc_pure_444` | 11.760 / **12.143** | 3.183 | 1.476x slower shim; 2.97x faster C++ |
| `enc_shim` | 7.764 / **8.229** | 2.157 | control |
| `enc_cpp` | 34.992 / **36.098** | 9.463 | control |
| `dec_pure` (420) | 10.509 / **10.719** | 2.810 | 1.062x slower shim 10.091 (2.645 ms); **6.62x faster C++** 70.943 (18.597 ms) |
| `dec_pure_444` | 17.123 / **17.564** | 4.604 | 1.741x slower shim; 4.04x faster C++ |
| `dec_shim` | 9.974 / **10.091** | 2.645 | control |
| `dec_cpp` | 69.656 / **70.943** | 18.597 | control |

vs §22: pure 420 encode flat (+0.2%), enc444 +2.2%, pure 420 decode +2.5%,
dec444 +2.8%; C++ rose +7.7%/+4.8% and controls moved with host load, so
same-session ratios are primary.  Components (med ms): `enc_prepare` 0.569
(imggen 0.563), `enc_color_pure420` **1.318** (-5.9% vs §22 1.400; 1.092x
shim colour, 62.9% of enc), `enc_color_pure` 444 gradient 2.407, dense fill
0.638 / 1.076, `enc_gray_pure` 0.045, `enc_finalize` 0.061; `dec_color_pure420`
2.062 (1.125x shim colour, 73.4% of dec), `dec_color_pure` 444 gradient 3.859,
`dec_apply` 0.697 (24.8%), `dec_gray_pure` 0.049.

Per-sampling / fixture decode component med ns/px (ms) and shim ratio:
420 gradient 7.866 (2.062) 1.125x, dense 2.578 (0.676) 1.098x, real 7.136
(1.871) 1.128x; 444 gradient 14.721 (3.859) 2.106x, dense 4.075 (1.068)
1.736x, real 11.633 (3.050) 1.146x; 422 gradient 10.285 (2.696) 1.132x,
dense 2.803 (0.735) 0.987x, real 8.715 (2.285) 1.150x; 440 gradient 9.768
(2.561) 1.006x, dense 2.729 (0.715) 0.745x, real 8.638 (2.264) 1.040x.

Stream bytes and checksums unchanged: 422/440 273470/111217 and
268160/115250 B, real 420/444/422/440 177901/276354/209480/206252 B,
420/444 JPEGR 213046/401157, shim 212694, C++ 399974; all 53 raw key/tag
records have identical non-timing fields across all 15 rounds and match both
`bench5/purepipeline_raw.txt` and `benchfinal/purepipeline_raw.txt`
programmatically (0 diffs, 0 missing/extra, `bad=0`).  `purerun_verify`
passes (420 2942/2983, 444 3123/3117, exact 1024/884, guards_ok=true);
`//:uhdr` full theorem+typing build green.  Raw/summary under
`/home/mgt/.hermes/cache/scratch/benchfinal/`; `last_run_summary.txt` held
that run.

## Final refresh on master `01831f4` (branch `benchlast`, 2026-12-21)

15 interleaved pinned-core (core 5) rounds of O3 whole-program vs g++ `-O3`
C++ (static `libuhdr.a` v2.0.2 from `bench5/uhdr-build`) and libjpeg shim
drivers, all optional fixtures enabled: 422/440 gradient+dense
(`genratios.c`) and real 420/444/422/440 (`genreal.c` from
`REALSRC=/home/mgt/.hermes/cache/scratch/benchfinal/gallery-primary.jpg`).
No harness changes in this task; HEAD `01831f4` includes bakesize2, planar4
and wideproof/Q20 proofs (on top of `4717a8b`).  Host load ~13.2 at end of
run (sibling proof builds active); raw
`/home/mgt/.hermes/cache/scratch/benchmaster01831/purepipeline_raw.txt`, full
discussion `notes/perf-plan.md` §24.  E2E ns/px min / med (med ms/img):

| Pipeline | min / med ns/px | med ms | Comparator |
|---|---:|---:|---|
| `enc_pure` (420) | 7.572 / **7.709** | 2.021 | **1.004x slower shim** 7.679 (2.013 ms) — parity; **4.48x faster C++** 34.543 (9.055 ms) |
| `enc_pure_444` | 11.599 / **11.691** | 3.065 | 1.522x slower shim; 2.95x faster C++ |
| `enc_shim` | 7.498 / **7.679** | 2.013 | control |
| `enc_cpp` | 33.285 / **34.543** | 9.055 | control |
| `dec_pure` (420) | 10.394 / **10.482** | 2.748 | 1.053x slower shim 9.957 (2.610 ms); **6.61x faster C++** 69.244 (18.152 ms) |
| `dec_pure_444` | 17.038 / **17.165** | 4.500 | 1.724x slower shim; 4.03x faster C++ |
| `dec_shim` | 9.857 / **9.957** | 2.610 | control |
| `dec_cpp` | 67.054 / **69.244** | 18.152 | control |

vs §23 (host ~13-22): all paths fell 1-7% with the lighter host (pure 420
encode -3.6%, enc444 -3.7%, pure 420 decode -2.2%, dec444 -2.3%; shim -6.7%/
-1.3%, C++ -4.3%/-2.4%), so same-session ratios are primary: pure encode
0.996x shim, pure 420 decode 1.053x shim.  Components (med ms): `enc_prepare`
0.564 (imggen 0.557), `enc_color_pure420` **1.308** (4.988 ns/px, 1.095x shim
colour, 64.7% of enc), `enc_color_pure` 444 gradient 2.376, dense fill 0.631
/ 1.071, `enc_gray_pure` 0.044 (0.168 ns/px), `enc_finalize` 0.054;
`dec_color_pure420` 2.028 (7.738 ns/px, 1.106x shim colour, 73.8% of dec),
`dec_color_pure` 444 gradient 3.774, `dec_apply` 0.695 (25.3%), `dec_gray_pure`
0.049.

Per-sampling / fixture decode component med ns/px (ms) and shim ratio:
420 gradient 7.738 (2.028) 1.106x, dense 2.553 (0.669) 1.092x, real 7.030
(1.843) 1.114x; 444 gradient 14.398 (3.774) 2.058x, dense 4.010 (1.051)
1.715x, real 11.464 (3.005) 1.134x; 422 gradient 10.163 (2.664) 1.123x,
dense 2.722 (0.714) 0.965x, real 8.567 (2.246) 1.132x; 440 gradient 9.602
(2.517) 0.989x, dense 2.680 (0.703) 0.732x, real 8.450 (2.215) 1.020x.

Stream bytes and fixtures unchanged and byte-identical to bench5/benchfinal:
422/440 273470/111217 and 268160/115250 B, real 420/444/422/440
177901/276354/209480/206252 B, 420/444 JPEGR 213046/401157 vs shim 212694,
C++ 399974; all 53 raw key/tag records (including fixture rows) have
identical non-timing fields across all 15 rounds with 0 diffs vs both logs,
`bad=0` everywhere; fixture `chk`/lengths unchanged (`purerun_verify` 420
2942/2983, 444 3123/3117, exact 1024/884, guards_ok=true).  Raw/summary under
`/home/mgt/.hermes/cache/scratch/benchmaster01831/`; `last_run_summary.txt`
holds this run.  Build green; `//:uhdr` full theorem+typing verdict passed
(final validation 177.2 s, 309 cached + 4 executed actions).
