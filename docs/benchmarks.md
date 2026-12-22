# Benchmark results and evidence

This page collects the measured numbers, their exact sources, and the fairness
boundaries. There are **two disjoint benchmark spheres**:

1. **Sphere A — the JPEG codec by itself.** Standalone baseline JPEG
   encode/decode, with no Ultra HDR, no gain map, no metadata, and no container.
2. **Sphere B — the Ultra HDR system.** The complete JPEGR encode/decode
   pipeline (gain-map math, metadata, container, JPEG codec), timed in
   process; encode and decode only, no CLI.

Numbers from Sphere A are **not** comparable with Sphere B.

## The comparison names

- **Our Rattle implementation** — the rewrite in `src/` that is proved as
  `//:uhdr`: its own JPEG encoder/decoder (`jpeggrayenc`/`jpeggraydec`,
  `jpegcolorenc`/`jpegcolordec`) and its own Ultra HDR pipeline (`purerun` and
  related modules). No libjpeg calls on this path.
- **libjpeg-turbo 2.1.5** — the standard plain JPEG library (the same library
  Google's libultrahdr delegates baseline JPEG to), pinned to the host
  `libjpeg.so.8` and vendored 2.1.5 headers. It is the baseline for Sphere A
  only; it has no HDR/UltraHDR features and is not used in Sphere B.
- **Google libultrahdr (C++)** — upstream C++ v2.0.2 built as static
  `libuhdr.a` for the directional system baseline.

All benchmark/verification binaries are test helpers; none is proof evidence.

---

## Sphere A — JPEG codec only (no UltraHDR)

### What is measured

Standalone Rattle-only baseline JPEG kernels against libjpeg-turbo 2.1.5:

- gray encode/decode (`enc_gray_pure`, `dec_gray_pure`);
- colour encode 4:4:4 and 4:2:0 (`enc_color_pure`, `enc_color420_pure`;
  4:2:0 uses box chroma downsampling);
- colour decode 4:2:0/4:4:4/4:2:2/4:4:0 (matched 4:2:2/4:4:0 streams in the
  pipeline harness use libjpeg-generated fixtures);
- no gain map, tone map, metadata or JPEGR container.

### Protocol

- **Harness:** `bench/purejpeg/` (`README.md`, `src/main.rt`, `bench.c`,
  `run.sh`); test-helper binaries.
- **Builds:** Rattle O3 whole-program (`purejpeg_perf`), Rattle dev
  (`purejpeg_perf_dev`), C harness (`gcc -O3`). O3 rows are primary; dev is
  shown separately in the harness README.
- **Fixtures:** 512×512 synthetic inputs at q90: gray and colour RGBA from
  `byte[i] = (i*37+11) mod 256`. A q90 gray JPEG and a q90 4:2:0 colour JPEG
  are created once by libjpeg-turbo outside the timed region; **both the
  Rattle-only decoder and libjpeg-turbo 2.1.5 consume the exact same bytes**.
  Matched `*_grad` kernels use the exact 512×512 SDR gradient bytes of
  `bench/purepipeline`.
- **Timing:** one warm-up call, `ITERS=5` timed calls per process; `run.sh`
  repeats the executables 15 times interleaved (rotating order), pinned with
  `taskset -c 5`, reporting min/median ns/px and median ms/image.
- **Gates:** lengths, checksums (`chk`, `len_sum`) and `bad=0` are printed;
  non-timing fields were checked identical across all 15 rounds and across the
  last refresh sessions (`notes/perf-plan.md` §22–§24).

### Standalone kernel results

Source: `notes/perf-plan.md` §24.4 (commit `01831f4`, 2026-12-21, 15
interleaved pinned-core rounds, shared host load ~11; raw log
`/home/mgt/.hermes/cache/scratch/benchmaster01831/purejpeg_raw.txt`, also
summarized in `bench/purejpeg/README.md` and `last_run_summary.txt`).

| Rattle-only kernel (O3) | Fixture | min / med ns/px | med ms/img | libjpeg-turbo 2.1.5 med ns/px | Rattle time / libjpeg-turbo |
|---|---|---:|---:|---:|---:|
| `dec_color_pure` | 420 fill | 2.126 / **2.142** | 0.561 | **2.318** (optional-helper path 2.372) | **0.924× — faster** |
| `dec_color_pure_fill` | 420 dense fill | 2.249 / **2.261** | 0.593 | **2.318** (helper path 2.372) | **0.975× — slightly faster** |
| `dec_color_pure_grad` | 420 gradient | 7.396 / **7.427** | 1.947 | 6.974 (helper gradient path) | 1.065× slower |
| `dec_gray_pure` | gray | 3.320 / **3.404** | 0.892 | 1.293 (helper path 1.305) | 2.63× slower |
| `enc_gray_pure` | gray | 3.006 / **3.015** | 0.790 | 1.636 (helper path 1.579) | 1.84× slower |
| `enc_color_pure` | 444 fill | 4.002 / **4.030** | 1.056 | 2.152 (helper path 2.099) | 1.87× slower |
| `enc_color420_pure` | 420 fill | 2.358 / **2.377** | 0.623 | 2.152 (helper path 2.099) | 1.105× slower |
| `enc_color_pure_grad` | 444 gradient | 9.028 / **9.070** | 2.378 | pipeline colour stage 9.064 | 1.001× pipeline |
| `enc_color420_pure_grad` | 420 gradient | 4.953 / **4.970** | 1.298 | pipeline colour stage 4.988 | 0.996× pipeline |

The previous refresh, `notes/perf-plan.md` §23 (commit `4717a8b`, 2026-12-21),
measured 4:2:0 fill decode at 2.330 ns/px = **0.933× libjpeg-turbo 2.1.5**
(median; host load ~14). Both sessions place Rattle-only 4:2:0 colour decode
at or slightly faster than libjpeg-turbo; absolute values move with host load,
so same-session ratios are the stable claim.

### Output parity rules (differential tests, not theorems)

- Rattle-only **gray** and **4:4:4** q90 encoder bytes are byte-identical to
  libjpeg-turbo 2.1.5 on the 64×48 verification fixture (2551/2551 and
  5862/5862 B; `verify/jpegifdct`).
- Rattle-only **4:2:0** encoder output is valid/decodable but **not
  byte-identical**: 3305 vs 3310 B on 64×48, because libjpeg's RGBA→YCbCr and
  fancy h2v2 chroma downsample differ from the Rattle binary32 YCbCr + box
  2×2 path (`bench/purejpeg/README.md`).
- Rattle-only decoders are **byte-exact** against libjpeg-turbo 2.1.5 on all
  verification fixtures (4:2:0 ×7, 4:4:4 ×2, 4:2:2, 4:4:0; `verify/colordiff`,
  `verify/planardiff`).
- **Block-count caveat:** 4:4:4 colour encode processes 12,288 blocks per
  512×512 image while libjpeg defaults to 4:2:0 (6,144 blocks); per-block
  ratios are the fairer cross-check (`bench/purejpeg/README.md`;
  `notes/perf-plan.md` §9).
- Rattle-only encoders allocate/output a `Vec`; libjpeg writes into a
  caller-reused buffer (encode also mallocs/copies). This is a small
  structural difference noted in the harness README.

---

## Sphere B — Ultra HDR encode/decode

Whole JPEGR/UltraHDR behaviour: gain-map generation/application, colour and
transfer math, metadata, JPEGR container assembly, and the JPEG codec inside
that pipeline. Timed in process, encode and decode only, no CLI. Baseline:
Google C++ libultrahdr v2.0.2.

### B1 — in-process JPEGR pipeline

**Protocol/fixture.** `bench/purepipeline/` (`README.md`, `src/main.rt`,
`bench.cpp`, `run.sh`). 512×512 synthetic SDR/HDR gradient, scale `s=8`,
quality `q=90`, realtime one-pass, XMP off, luminance on, base-CG on. 15
interleaved rounds on core 5; O3 Rattle vs `g++ -O3` Google C++
libultrahdr v2.0.2. Optional fixtures: 4:2:2/4:4:0 gradient+dense
(`genratios.c`) and real-photo 4:2:0/4:4:4/4:2:2/4:4:0 512×512 q90 from
`gallery-primary.jpg` (`genreal.c`).

**Results** (`notes/perf-plan.md` §24.1, commit `01831f4`, 2026-12-21, 15
interleaved pinned-core rounds, shared host load ~13; raw
`/home/mgt/.hermes/cache/scratch/benchmaster01831/purepipeline_raw.txt`):

| Pipeline | Our Rattle min / med ns/px | Our med ms/img | Google libultrahdr (C++) v2.0.2 | Speedup | Stream bytes (ours / C++) |
|---|---:|---:|---|---|---:|
| Encode 4:2:0 | 7.572 / **7.709** | **2.021** | 9.055 ms | **4.48× faster** | 213,046 / 399,974 |
| Encode 4:4:4 | 11.599 / **11.691** | 3.065 | 9.055 ms (4:2:0 baseline) | **2.95× variant** | 401,157 / 399,974 |
| Decode 4:2:0 | 10.394 / **10.482** | **2.748** | 18.152 ms | **6.61× faster** | 213,046 / 399,974 |
| Decode 4:4:4 | 17.038 / **17.165** | 4.500 | 18.152 ms (4:2:0 baseline) | **4.03× variant** | 401,157 / 399,974 |

**Fairness notes.**

- The 4:2:0 rows compare the two full pipelines on the same fixture and
  sampled parameters; the implementations differ in HDR pixel format (below),
  so the ratios are whole-pipeline direction, not identical-input microbenchmarks.
- **Google libultrahdr (C++) is not bit-identical.** Its API rejects
  RGBA8888 HDR intent, so the same gradient is packed as 32bppRGBA1010102/HLG;
  C++ decode uses defaults (64bppRGBAHalfFloat/LINEAR/FLT_MAX) while Rattle
  renders RGBA8888/LINEAR with weight 1.0. Its stream is 399,974 B.
- Our 4:4:4 rows are a variant measurement against C++'s default 4:2:0
  stream, not an equal-sampling comparison.
- Output gates: `bad=0` every line in all rounds; checksums, lengths and
  fixture fields are unchanged across rounds and match prior logs (§24.6).
- Warm-up vs repeated medians and wrapper/allocation overhead are reported
  separately; component breakdowns are attribution estimates, not proof.

## Reproduction summary

- **Sphere A:** build `//bench/purejpeg:purejpeg_perf` and
  `//bench/purejpeg:purejpeg_perf_dev`; run
  `SKIP_BUILD=1 ./bench/purejpeg/run.sh <raw-out>` (15 interleaved pinned-core
  rounds; sets `ulimit -s unlimited` for the dev build).
- **Sphere B1:** build `//bench/purepipeline:purepipeline_perf`; run
  `SKIP_BUILD=1 UHDR_LIBDIR=<dir-with-libuhdr.a> REALSRC=<source.jpg> ./bench/purepipeline/run.sh <raw-out>`
  (15 interleaved rounds; optional fixtures via `genratios.c`/`genreal.c`).

All harnesses are test helpers; none is proof
evidence. Raw logs live under `/home/mgt/.hermes/cache/scratch/` as recorded
in the notes (not committed). This page reports existing recorded runs; no new
measurement was made for this documentation change. Harness semantics and
outputs were not modified.

## Chronology and limits of these numbers

- Sphere A and B1 tables are the last full refresh at commit `01831f4`
  (2026-12-21). Later commits include the `planar5` contract extension,
  `jpegcolordec` pass 11 and an `imapply` byte fast path;
  they were not re-benchmarked in a full in-process refresh. Ratios are from
  that recorded source, not a fresh HEAD measurement.
- **Host:** shared 12-vCPU x86-64, kernel 6.8.0-155-generic, sibling Bazel
  proof builds active in some sessions. Load averages §24: ~13.2 pipeline,
  ~11.2 purejpeg. Absolute ms vary; interleaved ratios/min/median are
  the evidence; no absolute value is a hardware floor.
- **C++ baseline** is directional (different HDR pack/decode defaults; stream
  399,974 B vs 213,046/212,694 B).
