# Benchmark methodology — two separate spheres

Performance claims in this repository are reported in two **disjoint**
protocols. Never compare a JPEG-codec number from Sphere A with an UltraHDR
system number from Sphere B, and never compare the in-process pipeline timings
(B1) with the full-process `bake` CLI timings (B2).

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
   - **Reference `libultrahdr-rs` `ultrahdr-bake` CLI** (vendoring libultrahdr
     v2.0.2): bake CLI baseline.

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
- Source record for each result: `notes/perf-plan.md` §22–§24 and
  `notes/bake-cli-report.md` §15–§20, plus the harness READMEs. Exact commit,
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

## Sphere B — UltraHDR system

**Question:** how fast is the whole JPEGR system (gain maps + colour +
metadata + container + codec) and the end-to-end `bake` CLI?

**Careful:** libjpeg-turbo 2.1.5 has no HDR/UltraHDR features. In B1 it is
only the baseline JPEG codec step inside the same Rattle UltraHDR pipeline — a
codec-swap control, not an UltraHDR implementation baseline. Google C++
libultrahdr is the full HDR baseline.

### B1 — in-process pipeline (encode/decode one image in memory)

**Harness:** `bench/purepipeline/` (`run.sh`, `src/main.rt`, `bench.cpp`).
O3 whole-program Rattle driver (`enc_pure`, `dec_pure`, `enc_pure_444`,
`dec_pure_444`) vs the same Rattle pipeline with libjpeg-turbo 2.1.5
as the codec step (`enc_libjpeg`, `dec_libjpeg` in the log; older log
labels retain their original names) and a `g++ -O3` Google C++
libultrahdr v2.0.2 baseline (`enc_cpp`, `dec_cpp`).

**Input/settings:** 512×512 synthetic SDR/HDR RGBA8888 gradient, gain-map
scale `s=8`, quality `q=90`, realtime one-pass, XMP off, luminance on,
base-CG on. Optional fixtures: 4:2:2/4:4:0 gradient and dense fill
(`genratios.c`); real-photo 4:2:0/4:4:4/4:2:2/4:4:0 512×512 q90 from
`gallery-primary.jpg` (`genreal.c`). Every row prints its fixture and stream
length; gradient vs dense fill differ by design (many vs few AC coefficients),
so use the same fixture for both sides of any ratio.

**Why it is fair:**

- Rattle-only and libjpeg-turbo 2.1.5 drivers take **the same
  SDR/HDR input** and share the same Rattle pipeline except for the JPEG codec
  kernel; both use the same sampled parameters (`s=8, q=90`, etc.).
- Decode inputs: each decoder consumes the JPEGR stream produced by its own
  path; Rattle-only 4:2:0 and libjpeg-turbo 2.1.5 4:2:0 stream sizes are close (213,046 vs
  212,694 B) but not byte-identical; 4:2:2/4:4:0 rows in §24.3 consume the
  **exact same libjpeg JPEG bytes**; 4:4:4 Rattle-only stream is 401,157 B vs
  libjpeg-turbo 2.1.5 212,694 B (different sampling, so not same-stream).
- Same 512×512 quick fixture-pair check (`verify/purerun`): Rattle-only
  vs libjpeg-turbo 2.1.5 byte-exact, `total=0`, exact 1024/1024 and 884/884,
  `guards_ok=true`.
- All rounds interleaved, one pinned core, min/median; checksums/lengths
  printed, `bad=0` every line, non-timing fields unchanged across rounds.

**Baseline caveats (not like-for-like):**

- **Google C++ libultrahdr v2.0.2 is directional, not bit-identical.** Its API
  rejects RGBA8888 HDR intent, so the same gradient is packed as
  32bppRGBA1010102/HLG; C++ decode uses default 64bppRGBAHalfFloat/LINEAR/
  FLT_MAX while the Rattle driver renders RGBA8888/LINEAR with weight 1.0.
  Streams: C++ 399,974 B (4:4:4 primary) vs Rattle 213,046 B (420) / 401,157 B
  (444) vs libjpeg-turbo 2.1.5 212,694 B. Report 4.48×/6.61× as directional system
  comparisons, never as byte-identical codec comparisons.
- Rattle-only 4:4:4 pipeline rows are a variant measurement, not an equal-work
  comparison (the libjpeg-turbo 2.1.5 driver emits a 4:2:0 primary).
- Component breakdowns are attribution estimates; warm-up vs repeated medians
  are reported separately (old session `enc_pure` warm 2.607 ms vs 2.241 ms
  repeated; wrapper/alloc overhead ~1.7%).

**Results tables:** `docs/benchmarks.md` §B1, `bench/purepipeline/README.md`
(latest §24 refresh), `notes/perf-plan.md` §22–§24.

### B2 — bake CLI end-to-end (full process, file I/O included)

**Harness:** `bake/bench.py` running `//bake:bake_cli` (benchmark helper,
`proved=False`) vs the `libultrahdr-rs` reference `ultrahdr-bake` binary
(vendoring libultrahdr v2.0.2). Both run the whole process; startup, input
reads, work and output write are included on both sides.

**Fixtures/settings:** 512×512 synthetic (`bake_fixtures/hdr_src.jpg` +
`sdr.jpg`, 15 rounds), 30MP derived from real `img1.jpg` pixels
(`bake_big/img1_hdr.uhdr.jpg` + `img1_sdr.jpg`, 5 rounds), real gallery
(`gallery-20261121-MGT07181-merge.jpg` + `gallery-primary.jpg`, 3 rounds).
Explicit `--hdr/--sdr` mode; warm-up 2; alternating order per round; pinned
core 5. Fixtures are not committed; paths/rounds/settings are recorded in
`notes/bake-cli-report.md` §3–§5 and §15–§20.

**Why it is fair / what differs:**

- Same two input files and same explicit CLI invocation per pair; wall time
  includes file I/O on both sides; output bytes are compared (and at §20 are
  byte-identical to the reference with full SHA-256 recorded).
- Reference `ultrahdr-bake` defaults to BestQuality two-pass, preserves the SDR
  compressed base, and **may use multiple threads** while our CLI is pinned to
  **one core**; despite that asymmetry the reported speedup is 2.1–3.1× at
  byte-identical outputs. This is a full-CLI comparison, not an in-process
  kernel comparison.
- Do not mix B2 wall times with B1 in-process times. The reference in B2 is the
  Rust CLI; the reference in B1 is Google C++ libultrahdr.

**Results table:** `docs/benchmarks.md` §B2, `notes/bake-cli-report.md` §20
(latest byte-identical refresh), `bake/bench.py`.

---

## Report conventions (what to cite)

- Always name the baseline explicitly: **libjpeg-turbo 2.1.5**, **Google C++
  libultrahdr 2.0.2**, or **reference libultrahdr-rs `ultrahdr-bake` CLI**.
- Include sphere (A vs B1 vs B2), fixture, quality/sampling, number of rounds
  and commit/date/section (`notes/perf-plan.md` §24, `notes/bake-cli-report.md`
  §20).
- State the shared-host caveat whenever absolute ms are shown; prefer
  same-session interleaved ratios.
- Do not claim `libjpeg-turbo`-matching speed for fields where streams/sampling
  differ (Rattle-only 4:4:4 vs libjpeg-turbo 4:2:0, C++ directional baseline) or quote old
  pre-parity bake sizes as if byte-identical.
