# Benchmark methodology — two separate spheres

Performance claims in this repository are reported in two **disjoint**
protocols: the standalone JPEG codec (Sphere A) and the in-process UltraHDR
encode/decode pipeline (Sphere B). Never compare a JPEG-codec number with an
UltraHDR system number.

## Who/what is in the comparison

1. **Our Rattle implementation** (`src/`, proved as the library `//:uhdr`):
   its own baseline JPEG encoder/decoder plus the UltraHDR JPEGR pipeline
   (gain-map math, colour/transfer math, metadata, container assembly).
   No external libjpeg calls on this path; also called the "Rattle-only path".
2. **libjpeg-turbo 2.1.5** — the standard JPEG library that Google's
   libultrahdr itself delegates baseline JPEG to. In Sphere A a C harness
   calls it directly with the same input/output buffers/colorspaces/
   `JDCT_ISLOW`. In Sphere B1 the same Rattle pipeline runs with libjpeg-turbo
   2.1.5 as its JPEG codec step. An optional C helper kept for this baseline is
   separate from the proved Rattle implementation; its output is also checked
   byte-for-byte as a sanity control.
3. **References, not part of this repo**:
   - **Google's C++ libultrahdr** (upstream source locked at `e9d95e2`, built
     as static `libuhdr.a` v2.0.2): directional system baseline.

Benchmark and verification binaries are test helpers; none of them is proof
evidence.

## Common timing protocol

- Rattle O3 whole-program binaries (`o3 = True`, `whole_program = True`), except
  where a separate dev-build column is explicitly shown (never mixed into O3
  rows).
- C harnesses built with `gcc -O3` / `g++ -O3`.
- Warm-up calls are discarded; each binary does repeated timed calls inside
  one process, and the runner repeats the executables in **interleaved rounds**
  (rotating which runs first) pinned to **one CPU core** with `taskset -c 5`.
- Report **min and median** across rounds. Fixed inputs and sampled parameters
  are held identical within each row; streams/checksums/lengths are printed and
  checked across rounds (`bad=0` for all C and comparison-path lines).
- Absolute milliseconds are load/frequency sensitive on the shared host;
  interleaved same-session ratios and medians are the stable comparison, and
  no absolute value is presented as a hardware floor. Raw logs are kept under
  `/home/mgt/.hermes/cache/scratch/` as cited in the notes, not committed.
- Source record for each result: `notes/perf-plan.md` §22–§24, plus the
  harness READMEs. Exact commit,
  date and host-load caveat are cited with the tables in `docs/benchmarks.md`.

---

## Sphere A — JPEG codec only (no UltraHDR)

**Question:** how fast is the Rattle-only baseline JPEG codec kernel itself?

**Harness:** `bench/purejpeg/` (`run.sh`, `src/main.rt`, `bench.c`). Binary:
`//bench/purejpeg:purejpeg_perf` (O3 whole-program), plus
`purejpeg_perf_dev` shown only as a dev-build column.

**Inputs/fixtures:** fixed 512×512 synthetic images at quality 90.

- Gray: 1-channel 512×512 from `byte[i] = (i*37 + 11) mod 256`.
- Colour: 512×512 RGBA from the same byte pattern.
- A q90 gray JPEG and a q90 colour 4:2:0 JPEG are produced **once** by
  libjpeg-turbo outside the timed region; both the Rattle-only decoder and the
  standard libjpeg-turbo path consume the **exact same fixture bytes**.
- Matched `*_grad` kernels use the exact 512×512 SDR gradient bytes of
  `bench/purepipeline`, so the standalone colour kernel and the pipeline colour
  stage are directly comparable.
- Supported sampling studied: gray, 4:2:0, 4:4:4 encoders; 4:2:0, 4:4:4,
  4:2:2, 4:4:0 decoders (4:2:2/4:4:0 verification/streams via the pipeline
  harness's libjpeg-generated fixtures).
- Fixture patterns: gradient (dense AC content, ~43 nonzero quantized AC
  coefficients/block) vs dense-fill (`byte[i]` pattern, ~7 nonzero AC/block);
  real-photo 512×512 q90 fixtures in the pipeline harness. The fixture name is
  printed on every row; do not compare across different fixtures as if equal.

**Why the comparison is fair:** same image bytes, same quality, same sampling
per compared row, same JDCT_ISLOW / default tables for libjpeg; both sides timed
in memory with warm-up discarded; interleaved pinned-core rounds; output lengths
and checksums are printed and verified.

**What is not like-for-like (stated in the harness README):**

- Pure colour 4:4:4 encode processes 12,288 blocks per image; libjpeg default
  4:2:0 processes 6,144. Per-image ratios are not block-count equal; per-block
  ratios are the fairer cross-check.
- The Rattle encoder allocates/outputs a `Vec`; the libjpeg-turbo 2.1.5 comparison path writes into
  a caller-reused buffer (and libjpeg encode also mallocs/copies).
- Output-byte parity rules:
  - gray and 4:4:4 q90 encoder output are **byte-identical** to libjpeg-turbo
    2.1.5 on the 64×48 verification fixture (2551/2551 and 5862/5862 B;
    `verify/jpegifdct`);
  - 4:2:0 encoder output is valid/decodable but **not byte-identical**
    (3305 vs 3310 B on 64×48) because libjpeg's RGBA→YCbCr/fancy h2v2
    downsample differs from the Rattle binary32 YCbCr + box 2×2 path;
  - Rattle-only decoders are byte-exact vs libjpeg-turbo 2.1.5 on all verify fixtures
    (420×7, 444×2, 422, 440; `verify/colordiff`, `verify/planardiff`).

**Results table:** `docs/benchmarks.md` §Sphere A and
`bench/purejpeg/README.md` (latest §24 refresh).

---

## Sphere B — UltraHDR encode/decode

**Question:** how fast is the whole JPEGR system (gain maps + colour +
metadata + container + codec) for encode and decode?

**Only encode and decode are timed; no CLI.** libjpeg-turbo does not belong in
this sphere: it has no HDR/UltraHDR features and is only the baseline for the
plain JPEG codec in Sphere A. The baseline here is **Google C++ libultrahdr
v2.0.2**.

### B1 — in-process pipeline (encode/decode one image in memory)

**Harness:** `bench/purepipeline/` (`run.sh`, `src/main.rt`, `bench.cpp`).
O3 whole-program Rattle driver (`enc_pure`, `dec_pure`, `enc_pure_444`,
`dec_pure_444`) vs a `g++ -O3` Google C++ libultrahdr v2.0.2 baseline
(`enc_cpp`, `dec_cpp`).

**Input/settings:** 512×512 synthetic SDR/HDR RGBA8888 gradient, gain-map
scale `s=8`, quality `q=90`, realtime one-pass, XMP off, luminance on,
base-CG on. Optional fixtures: 4:2:2/4:4:0 gradient+dense (`genratios.c`) and
real-photo 4:2:0/4:4:4/4:2:2/4:4:0 512×512 q90 from `gallery-primary.jpg`
(`genreal.c`). Every row prints fixture and stream length; use the same
fixture for both sides of any ratio.

**Fairness and limits:**

- Same sampled parameters (`s=8, q=90`, etc.) and same fixture shape. The
  implementations are not identical: C++ takes a different HDR pixel format
  (see below), so read the C++ ratios as whole-pipeline directional
  comparisons, not identical-input microbenchmarks.
- Google C++ libultrahdr v2.0.2 rejects RGBA8888 HDR intent and packs the
  same gradient as 32bppRGBA1010102/HLG; decode uses defaults
  (64bppRGBAHalfFloat/LINEAR/FLT_MAX) while the Rattle driver renders
  RGBA8888/LINEAR with weight 1.0. Streams: C++ 399,974 B vs Rattle 213,046 B
  (4:2:0) / 401,157 B (4:4:4).
- Our 4:4:4 rows are variant measurements against C++'s default 4:2:0 stream,
  not equal-sampling comparisons.
- All rounds are interleaved on one pinned core; checksums/lengths are
  printed and verified, `bad=0` every line, non-timing fields unchanged.
- Warm-up medians and wrapper/allocation overhead are recorded separately;
  component breakdowns are attribution estimates.

**Results tables:** `docs/benchmarks.md` §B1, `notes/perf-plan.md` §22–§24.

## Report conventions (what to cite)

- Always name the baseline explicitly: **libjpeg-turbo 2.1.5** (plain JPEG) or
  **Google C++ libultrahdr 2.0.2** (Ultra HDR).
- Include sphere (A vs B1), fixture, quality/sampling, number of rounds
  and commit/date/section (`notes/perf-plan.md`).
- State the shared-host caveat whenever absolute ms are shown; prefer
  same-session interleaved ratios.
- Do not draw equal-sampling speed ratios for different-sampling rows
  (our 4:4:4 vs 4:2:0 streams; C++ directional baseline).
