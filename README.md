# libultrahdr in Rattle

**An independently written, machine-checked, and faster Ultra HDR implementation.**

<p>
<a href="SPEC.lock.md"><img src="https://img.shields.io/badge/specification-frozen%20(v1)-2f81f7?style=flat-square" alt="specification frozen v1"></a>
<a href="https://github.com/anthropics/rattle"><img src="https://img.shields.io/badge/language-Rattle-8957e5?style=flat-square" alt="Rattle"></a>
<a href="PROGRESS.md"><img src="https://img.shields.io/badge/full%20build-green%20(e95ebbf)-2da44e?style=flat-square" alt="full build green"></a>
<a href="third_party/jpeg/README.md"><img src="https://img.shields.io/badge/JPEG%20baseline-libjpeg--turbo%202.1.5-6e7781?style=flat-square" alt="libjpeg-turbo 2.1.5"></a>
</p>

> **What is libultrahdr?** Google's library for *Ultra HDR*: it puts an HDR
> gain map into an ordinary JPEG so that the same file looks normal on an SDR
> display and vivid on an HDR display. **What is Rattle?** A programming
> language whose compiler can check mathematical proofs about programs, rather
> than relying only on tests. **What is this repository?** A rewrite of
> libultrahdr in Rattle, with machine-checked proofs for safety and math, fast
> optimizations that are proved to give exactly the same results as the simple
> versions, and benchmarks against the original libraries.

## Abstract

We reimplemented Google's [libultrahdr](https://github.com/google/libultrahdr)
(locked to upstream commit `e9d95e2`) in [Rattle](https://github.com/anthropics/rattle).
The work covers the public encoder/decoder behaviour, the JPEG-container
("JPEGR") assembly and metadata, the colour and gain-map mathematics, tone
mapping and image effects, and a baseline JPEG encoder/decoder written in
Rattle itself. The codebase is **66 Rattle source files (~38,000 lines)**,
**78 mathematical specification files (~14,500 lines)**, and **92 proof files
(~79,000 lines)**.

Three outcomes matter to a user:

1. **It is proved safe and mathematically faithful.** Public entry points are
   machine-checked to terminate, never panic, and stay within bounds on
   arbitrary input bytes and sizes; the state machines, validation rules and
   error behaviour match the specification; the floating-point implementation
   stays within declared error bounds of exact-real formulas; byte-level
   metadata and container arithmetic is exact.
2. **It is fast without changing answers.** Lookup tables, integer/fixed-point
   arithmetic, vectorized loops, wide Huffman decode tables and block-fill fast
   paths are proved *bit-for-bit identical* to the simple scalar code.
3. **It performs at or comfortably above the reference levels.** The full
   Ultra HDR 4:2:0 pipeline runs within ~0.4% of libjpeg-turbo 2.1.5 for encode
   and ~5% for decode in our recorded 512×512 benchmark; it is 4.5×/6.6× faster
   than Google's C++ libultrahdr on the same directional benchmark; and our
   end-to-end `bake` CLI is 2.1–3.1× faster than the reference
   `ultrahdr-bake` CLI **with byte-for-byte identical outputs**.

**One honest boundary:** the standard **libjpeg-turbo 2.1.5** JPEG library is
used as an external, trusted black box for baseline JPEG comparison (Google's
libultrahdr also delegates baseline JPEG to it). Everything else in this
library is proved. The proof does not cover the external C library, the compiled
executable or the system loader, and JPEG byte-parity with libjpeg-turbo is
checked by differential tests on a pinned version, not claimed as a theorem.
Only the JPEG container path is implemented so far; other container formats are
future work (named in the proof-engineer notes at the end).

## The three things compared

To keep the benchmarks readable, every comparison uses only these three names:

| Name | What it is | Why it is in the comparison |
|---|---|---|
| **Our Rattle implementation** | The rewrite in this repository: its own JPEG encoder/decoder plus the complete Ultra HDR pipeline | The subject: proved safety/math, optimized kernels |
| **libjpeg-turbo 2.1.5** | The standard, widely used JPEG library that Google's libultrahdr itself calls | JPEG-codec baseline for speed and output-byte checks; also the JPEG-kernel comparator inside the in-process pipeline |
| **Google libultrahdr (C++)** / reference **libultrahdr-rs `ultrahdr-bake`** CLI | The upstream C++ implementation, and the reference Rust command-line tool built from `libultrahdr-rs` | Directional whole-pipeline baseline and bake-CLI baseline, respectively |

There is no claim that our Rattle code and libjpeg-turbo share implementation
details; they are separate implementations compared on identical inputs.

## Headline results

| Result | Measurement | Source |
|---|---|---|
| **Full Ultra HDR pipeline at libjpeg-turbo parity** | 512×512, 4:2:0, q90, s=8: **2.021 ms** encode (7.71 ns/px) vs **2.013 ms** for libjpeg-turbo 2.1.5 in the same pipeline = **1.004× our time**; **2.748 ms** decode (10.48 ns/px) vs **2.610 ms** = **1.053× our time** | `notes/perf-plan.md` §24 |
| **4.5× / 6.6× faster than Google's C++ libultrahdr** | Same measurement, directional baseline: **4.48×** faster encode, **6.61×** faster decode (different HDR pixel formats and stream sizes; see fairness notes) | `notes/perf-plan.md` §24 |
| **Bake CLI 2.1–3.1× faster, outputs byte-identical** | Full process incl. file I/O: **2.121×** (512 synthetic), **2.739×** (30MP), **3.072×** (real gallery) vs reference `ultrahdr-bake`; outputs match reference byte-for-byte (822,840 / 45,931,682 / 59,442,582 B) | `notes/bake-cli-report.md` §20 |
| **Standalone colour JPEG decode slightly beats libjpeg-turbo** | 4:2:0 fill, 512×512 q90: **2.142 ns/px** vs **2.318 ns/px** = **0.924× time**; dense fill 2.261 vs 2.318 = 0.975× | `notes/perf-plan.md` §24.4 |

## Why the claims are trustworthy

A **machine-checked proof** is a mathematical argument checked by the computer
for every allowed input, not a sample of test runs. The full build of the
library checks both that the code is well-typed and that its stated contracts
have proofs.

- **No crashes or out-of-bounds access on untrusted inputs.** Public functions
  are proved total (they return a result or an error), non-panicking and free
  of out-of-bounds reads/writes; input validation, buffer-capacity rules,
  state-machine transitions and getter rules are proved; container parsing is
  proved bounded; the result is deterministic for identical inputs.
- **The mathematics matches the specification.** Colour transfer functions,
  gamut conversion, gain-map generation/application, tone mapping and fading
  are checked against exact-real specification formulas with declared
  floating-point error bounds. Integer paths—ISO 21496-1 metadata bytes, MPF
  and container construction—are proved exact, and the metadata
  encode/decode round trip is proved.
- **Optimizations are proved to preserve answers.** For every fast path, the
  proof relates it to the simpler scalar reference for all relevant inputs:
  Huffman lookup tables and batched bit writers, integer and vectorized DCT
  loops, fixed-point RGB→YCbCr conversion, wide Huffman decode with arbitrary
  tails, and the 4:2:0 block-fill interior/edge paths. The floating-point
  formatter used for XMP output is also proved exact against its specification.
- **Only the external JPEG library is assumed.** The proof treats
  libjpeg-turbo 2.1.5 as a black box; the build records its assumptions (24
  lines total: 22 for the external JPEG comparison path and 2 standard
  classical-logic assumptions), and no other assumptions are added. Code inside
  the external library and the final executable are trusted, not proved.
- **Independent tests agree.** Verification drivers exercise Rattle-only-vs-reference
  behaviour and exit 0: byte-exact decoding on all JPEG colour fixtures, exact
  metadata vectors, grey/4:4:4 encoder output byte-identical to libjpeg-turbo
  2.1.5 on the q90 verification fixture, and 3,115 numeric comparisons against
  the C++ implementation (2,591 exact; 524 within declared small tolerances
  caused by C++ `<cmath>` promoting float arguments to double).

## Benchmark 1 — the JPEG codec by itself (no Ultra HDR)

**What is being compared:** only the baseline JPEG encoder/decoder kernels in
our Rattle implementation versus **libjpeg-turbo 2.1.5**. There is no Ultra HDR,
no gain map, no metadata and no container work in this benchmark.

**How it is made fair:**

- Same fixed 512×512 synthetic input images at quality 90, same sampling within
  each row. A q90 gray JPEG and a q90 4:2:0 colour JPEG are created once by
  libjpeg-turbo outside the timed region, and both decoders read exactly the
  same JPEG bytes.
- Warm-up is discarded, timed calls run in memory, and 15 rounds are run
  interleaved on one pinned CPU core; we report min and median ns per pixel.
- Outputs are checked: every result is checksummed/length-checked; decoders
  are byte-exact on all verification fixtures; grey and 4:4:4 q90 encoder bytes
  are byte-identical to libjpeg-turbo 2.1.5 on the 64×48 verification fixture.
- What is not identical is stated explicitly: Rattle-only 4:2:0 encoder output is
  valid and decodable but not byte-identical to libjpeg-turbo (3305 vs 3310
  bytes on the 64×48 fixture), and 4:4:4 colour encode handles twice as many
  blocks per 512×512 image as libjpeg's default 4:2:0, so per-block ratios are
  the fairer cross-check.

| Rattle-only kernel (512×512, q90) | Fixture | Our median ns/px | Our median ms | libjpeg-turbo 2.1.5 median ns/px | Our time / libjpeg-turbo |
|---|---|---:|---:|---:|---:|
| Colour decode 4:2:0 | fill | **2.142** | 0.561 | 2.318 | **0.92× — slightly faster** |
| Colour decode 4:2:0 | dense fill | **2.261** | 0.593 | 2.318 | **0.98× — slightly faster** |
| Colour decode 4:2:0 | gradient | **7.427** | 1.947 | 6.974 | 1.065× slower |
| Gray decode | fill | **3.404** | 0.892 | 1.293 | 2.63× slower |
| Gray encode | fill | **3.015** | 0.790 | 1.636 | 1.84× slower |
| Colour encode 4:4:4 | fill | **4.030** | 1.056 | 2.152 | 1.87× slower |
| Colour encode 4:2:0 | fill | **2.377** | 0.623 | 2.152 | 1.105× slower |

Source: `notes/perf-plan.md` §24.4 (recorded 2026-12-21 at commit `01831f4`,
15 interleaved pinned-core rounds; shared host load ~11). The previous refresh
(`01831f4`'s predecessor session §23) measured colour 4:2:0 fill decode at
2.330 ns/px = 0.933× libjpeg-turbo; both sessions show slightly faster than
libjpeg-turbo for that kernel. Full tables and parity rules:
[`docs/benchmarks.md`](docs/benchmarks.md) and
[`bench/purejpeg/README.md`](bench/purejpeg/README.md).

## Benchmark 2 — the full Ultra HDR system

This is a **different benchmark sphere**: it includes gain-map generation and
application, colour/transfer math, metadata serialization, JPEGR container
assembly and the JPEG codec. Two measurements are kept apart: in-process
pipeline speed (2a) and full `bake` CLI speed (2b). Do not compare numbers
across 2a, 2b or Benchmark 1.

### 2a. In-process pipeline: encode or decode one 512×512 image in memory

**Fair setup:** 512×512 synthetic SDR/HDR gradient, gain-map scale 8, quality
90, realtime one-pass, XMP metadata off, luminance on, base colour space on;
15 interleaved rounds pinned to one CPU core. Our Rattle implementation and
the **libjpeg-turbo 2.1.5** comparison run the same Rattle pipeline and the
same image inputs; only the JPEG codec kernel differs. Outputs are checksummed
and their lengths are compared on every round; `verify/purerun` confirms
byte-exact Rattle-only-vs-libjpeg-turbo outputs on the small 16×16/17×13 fixtures
(`exact 1024/1024` and `884/884`, `guards_ok=true`).

| Pipeline, 512×512 q90 s=8 | Our Rattle implementation, median | libjpeg-turbo 2.1.5 (in the same pipeline), median | Google libultrahdr (C++) v2.0.2, directional |
|---|---:|---:|---:|
| Encode 4:2:0 | **2.021 ms** (7.71 ns/px) | 2.013 ms (7.68 ns/px) → **our time 1.004×** | 9.055 ms (34.54 ns/px) → **we are 4.48× faster** |
| Decode + render 4:2:0 | **2.748 ms** (10.48 ns/px) | 2.610 ms (9.96 ns/px) → **our time 1.053×** | 18.152 ms (69.24 ns/px) → **we are 6.61× faster** |
| Encode 4:4:4 (our variant) | **3.065 ms** (11.69 ns/px) | 2.013 ms (4:2:0 baseline — not same sampling) | 9.055 ms → 2.95× faster (directional) |
| Decode + render 4:4:4 (our variant) | **4.500 ms** (17.17 ns/px) | 2.610 ms (4:2:0 baseline — not same sampling) | 18.152 ms → 4.03× faster (directional) |

![In-process UltraHDR pipeline latency](docs/assets/e2e-latency.svg)

**What is and is not the same in 2a:**

- The 4:2:0 rows compare the same image input, settings and pipeline stages.
  Our 4:2:0 JPEGR stream is 213,046 B and the libjpeg-turbo 2.1.5 stream is
  212,694 B: both are valid and close, but not byte-identical because the two
  encoders convert/downsample chroma differently. Checksums and lengths stay
  unchanged across all 15 rounds and all lines report `bad=0`.
- The 4:4:4 rows are our 4:4:4 variant (401,157 B primary) against a 4:2:0
  baseline stream (212,694 B); read them as variant performance, not an
  equal-sampling ratio.
- **Google libultrahdr (C++) is directional, not bit-identical.** Its API
  rejects RGBA8888 HDR intent, so the harness packs the same gradient as
  32bppRGBA1010102/HLG, and its decode uses defaults (64bppRGBAHalfFloat/
  LINEAR/FLT_MAX) while the Rattle driver renders RGBA8888/LINEAR/weight 1.0.
  Its stream is 399,974 B. The 4.48×/6.61× numbers compare whole systems with
  different HDR pixel formats; state them as directional.
- Gradient, dense-fill and real-photo fixtures are all measured with matched
  same-fixture controls in `notes/perf-plan.md` §24.3: for 4:2:2 and 4:4:0 the
  two decoders read the **same libjpeg-encoded JPEG bytes**; our decode is
  faster on 4:2:2 dense (0.965×) and 4:4:0 dense (0.732×), while 4:4:4
  gradient is 2.058× slower on the larger 4:4:4 stream.

Source: `notes/perf-plan.md` §24 (recorded 2026-12-21 at commit `01831f4`,
shared host load ~13.2). Full tables, component breakdown and per-fixture rows:
[`docs/benchmarks.md`](docs/benchmarks.md) and
[`bench/purepipeline/README.md`](bench/purepipeline/README.md).

### 2b. End-to-end `bake` CLI: full process, file I/O included

The `bake` CLI combines an HDR Ultra HDR JPEG input with an SDR JPEG and writes
a merged Ultra HDR JPEG, mirroring the reference `ultrahdr-bake` CLI. It is a
helper/benchmark tool (`proved = False`), not part of the proved library core.

**Fair setup:** both binaries read the same two input files and use the same
explicit `--hdr`/`--sdr` invocation; wall time includes process startup, file
reads, compute and output writes on both sides. Warm-up is discarded and runs
are interleaved on one pinned CPU core. 512 synthetic uses 15 rounds, 30MP
derived 5 rounds, real gallery 3 rounds. Outputs are compared byte-for-byte and
at this refresh are identical. The reference is
**libultrahdr-rs `ultrahdr-bake`** (vendored libultrahdr v2.0.2), which defaults
to BestQuality two-pass, preserves the SDR base and may use multiple threads;
our CLI is pinned to one core. That asymmetry is noted; the claim is the
measured wall time at byte-identical output.

| Case (full process, I/O included) | Our Rattle `bake` CLI, median | Reference `libultrahdr-rs` `ultrahdr-bake`, median | Speedup (ref/ours) | Output check |
|---|---:|---:|---:|---|
| 512 synthetic (15 rounds) | **26.68 ms** | 56.60 ms | **2.121×** | byte-identical, 822,840 B |
| 30MP derived (5 rounds) | **1,991.83 ms** | 5,455.04 ms | **2.739×** | byte-identical, 45,931,682 B |
| Real gallery (3 rounds) | **1,768.81 ms** | 5,433.45 ms | **3.072×** | byte-identical, 59,442,582 B |

![bake CLI speedup](docs/assets/bake-speedup.svg)

`bake_cli check` verifies all three outputs (`probe_stage=0`, `decode_ok=true`,
decoded checksums 114,913,538 / 10,910,326,950 / 8,662,596,780). An earlier
cleaner-load session measured 25.23 vs 56.35 ms (2.23×), 1,852.83 vs 5,438.38 ms
(2.94×) and 1,763.50 vs 5,429.33 ms (3.08×), but those outputs still differed
from the reference by +14/−135/−777 bytes; the final parity fixes closed those
gaps, giving the byte-identical results above. Source:
`notes/bake-cli-report.md` §20 (2026-12-21, base `bd740ee` + bake parity
commit). **Do not compare these full-process numbers with the in-process
numbers in 2a.**

## How it is built

```mermaid
flowchart TD
    G["Goal: reimplement Ultra HDR in Rattle"] --> S["Frozen specification<br/>SPEC.md + SPEC.lock.md"]
    S --> M["Mathematical models<br/>specs/*.antt"]
    M --> C["Rattle implementation<br/>src/*.rt · 66 files · 38,368 lines"]
    C --> P["Machine-checked proofs<br/>proofs/*.antt · 92 files · 78,719 lines"]
    P --> F["Full build check<br/>bazel build //:uhdr"]
    C --> R["Rattle JPEG codec + Ultra HDR pipeline"]
    R --> B["bake CLI<br/>//bake:bake_cli (helper, unproved)"]
    C -.->|JPEG baseline comparison| LJ["libjpeg-turbo 2.1.5<br/>(external, trusted)"]
    C --> T["Differential tests<br/>verify/ drivers"]
    T -.->|checks| LJ
```

The proved library is `//:uhdr`. Benchmark and verification executables are
separate unproved observation tools; they never count as proof evidence.

## Run it yourself

The build needs Bazel (`9.3.1`, see `.bazelversion`) and a sibling Rattle
compiler checkout at `../rattle/rattle` (declared in `MODULE.bazel`).

```bash
# Full machine-checked build (theorem + typing check of the library)
bazel build //:uhdr --jobs=1

# Fast editing loop
bazel run //:uhdr.dev --jobs=2
```

On a shared machine the team caps Bazel memory with this wrapper (optional on
a normal workstation):

```bash
systemd-run --user --scope --collect --unit=b-uhdr -p MemoryMin=10G \
  bash -c 'bazel build //:uhdr --jobs=1'
```

Build and run verification drivers, the bake CLI, and the benchmarks:

```bash
# Verification drivers (most build targets are separate unproved observers)
bazel build //verify/purerun:purerun_verify //verify/planardiff:planardiff \
  //verify/colordiff:colordiff --jobs=1
bazel-bin/verify/purerun/purerun_verify
./verify/planardiff/run.sh
./verify/colordiff/run.sh

# Bake CLI over the Rattle implementation library
bazel build //bake:bake_cli //bake/fixture:mkfixture --jobs=1
bazel-bin/bake/fixture/mkfixture /tmp/bake_fixtures
bazel-bin/bake/bake_cli --hdr /tmp/bake_fixtures/hdr_src.jpg \
  --sdr /tmp/bake_fixtures/sdr.jpg -o /tmp/out.jpg
bazel-bin/bake/bake_cli check /tmp/out.jpg

# Benchmark harnesses (see docs/benchmarks.md for full commands and fixtures)
bazel build //bench/purejpeg:purejpeg_perf \
  //bench/purepipeline:purepipeline_perf --jobs=1
SKIP_BUILD=1 ./bench/purejpeg/run.sh /tmp/purejpeg_raw.txt
# The pipeline harness also needs a local Google libultrahdr static build
# and a real-photo source JPEG for the optional matched fixtures:
SKIP_BUILD=1 UHDR_LIBDIR=/path/to/uhdr-build REALSRC=/path/to/photo.jpg \
  ./bench/purepipeline/run.sh /tmp/purepipeline_raw.txt
```

The benchmark commands above need the fixture-generation details recorded in
[`bench/METHODOLOGY.md`](bench/METHODOLOGY.md) and
[`docs/benchmarks.md`](docs/benchmarks.md); `bake/bench.py` runs the CLI
comparison. The short version: same inputs, same settings, one pinned CPU core,
interleaved rounds, min/median, checksummed outputs.

## Fairness, scope and limitations

- **Like with like.** Each benchmark row uses the same image fixture and
  sampled parameters on both sides, pinned to one CPU core, repeated in
  interleaved rounds, with outputs checksummed or byte-compared. Gradient,
  dense-fill and real-photo fixtures are different workloads and are never
  mixed.
- **Absolute times move with the host.** Runs were recorded on a shared
  12-vCPU x86-64 machine while other builds ran (load averages ~4.6–13.2 in
  the main refresh). The reported same-session ratios and min/median are the
  stable evidence; no absolute millisecond value is a hardware floor. The last
  full in-process refresh is dated 2026-12-21 at commit `01831f4`; later code
  commits were not included in a fresh full run. The bake table is the later
  §20 byte-parity refresh.
- **Not every row is an equal-work comparison.** The 4:4:4 pipeline rows use a
  4:4:4 stream against a 4:2:0 baseline stream; Google's C++ libultrahdr
  baseline uses different HDR pixel formats and decoder defaults (directional);
  standalone 4:4:4 encode handles twice the blocks of default 4:2:0 encode; and
  the bake reference may use multiple threads while our CLI is pinned to one
  core. These caveats are repeated next to the affected numbers.
- **What the proof does not cover.** Only the external libjpeg-turbo 2.1.5
  library is treated as trusted; its JPEG behaviour is checked by pinned-build
  differential tests, not proved. The compiled executable, the system loader
  and libc are outside the proof, as usual for this style of development.
- **Incomplete scope.** Only the JPEG container path is implemented so far;
  other container formats are future work (named in the proof-engineer notes
  below). GPU, hand-written NEON, Java bindings and benchmark tools are outside
  the specification.
- **Honest secondary conditions.** A few secondary proof statements carry
  explicit conditions (a range hypothesis for a fractional-boost helper, a
  strengthened compiler-library contract for the XMP float formatter, and a
  canonical-Huffman-table model boundary); they are listed in the proof-engineer
  notes below so the headline claims are not overstated.

## Repository map

| Path | Contents |
|---|---|
| `SPEC.md`, `SPEC.lock.md` | Frozen specification, SHA-256 and lock record |
| `amendments/` | Recorded scope additions and clarifications (001–008) |
| `specs/` | Mathematical models in AnTT: exact reals, byte models, containers, colours, gain maps |
| `src/` | Rattle implementation (66 `.rt` files, 38,368 lines) |
| `proofs/` | Machine-checked proofs (92 `.antt` files, 78,719 lines) |
| `shim/` | C helper sources (`codec.c`, `BUILD.bazel`) |
| `verify/` | Differential/verification drivers and scripts |
| `bench/` | `METHODOLOGY.md`, the JPEG-codec harness and the UltraHDR pipeline harness |
| `bake/` | Unproved `bake` CLI, fixture generator and benchmark script |
| `notes/` | Detailed records: `perf-plan.md`, `bake-cli-report.md`, `planar-diff-report.md`, `gainmap-math.md`, `formats-metadata.md`, `api-pipeline.md`, `jpeg-codec-boundary.md`, `fmtg6-core-blocker.md` |
| `docs/` | `benchmarks.md` and the two source-cited SVG charts in `docs/assets/` |

## Plain-language glossary

- **Rattle** — the programming language and compiler used here, whose checker
  verifies machine-checked mathematical proofs about programs.
- **Ultra HDR / gain map** — a JPEG carrying an extra low-resolution "gain"
  image that tells an HDR display how much brighter each region can be;
  ordinary displays simply see the base JPEG.
- **JPEGR** — the JPEG file structure combining a primary JPEG, an appended
  gain-map JPEG, and metadata (ISO 21496-1 / Apple XMP style).
- **Machine-checked proof** — a proof checked by a computer for every allowed
  input, not a test that samples examples.
- **bake CLI** — the command-line helper that merges an HDR Ultra HDR JPEG input
  and an SDR JPEG into a new Ultra HDR JPEG.

## Scope notes (for proof engineers)

State at HEAD `e95ebbf` (2026-12-22): `SPEC.md` remains byte-identical to its
locked SHA-256 `8afef01d…` recorded in `SPEC.lock.md`; all scope changes are
append-only `amendments/001`–`008`. The full `bazel build //:uhdr` theorem+typing
verdict is green at this commit (confirmed by the 420-fill proof series;
`verify/purerun` exit 0: 420 lengths 2942/2983, 444 3123/3117,
the comparison reports `total=0`, `exact=1024/884`, `guards_ok=true`;
`verify/planardiff` exits 0 with `tolerance_bad=0`; the 96-case colour
differential and 3,115-case C++ numeric differential are recorded in
`verify/*/last_run_summary.txt`).

- `//:uhdr` is a proved library, not `proved = False`; `proved = False` occurs
  only in benchmark, bake and verification observer binaries. The verified
  driver for the optional libjpeg-turbo reference comparison exits 0 and its
  generated assumption file lists 24 lines — 22 external JPEG-helper contracts
  plus the 2 classical logic assumptions `Prim.Axiom.lem` and
  `Prim.Axiom.ac` — with no other axioms. The repository also keeps that
  optional C helper for the libjpeg-turbo reference comparison; it is not part
  of the proved Rattle implementation.
- **Proved fast paths:** `proofs/JpegFast.antt` (range mask, ISLOW quantizer
  including reciprocal multiply, bit-writer/accumulator, canonical Huffman
  LUT); `proofs/JpegQ20.antt` (Q20-vs-binary32 byte equality for every RGB
  triple, including chroma tie cases and Y near-guard fallback);
  wide-Huffman arbitrary-tail equality (`fbWideDecodeM` and joins in
  `JpegFast.antt`); vectorized FDCT loop proofs (`JpegIfdct.antt`,
  `Invariants.antt`); 4:2:0 fill block-model equality and source-content
  ensures (`JpegFill420.antt`, `JpegFillFastContent.antt`,
  `JpegFillLowerContent.antt`, `JpegFillUpperContent.antt`,
  `JpegFillAssembly.antt`). Malformed non-canonical Huffman table entries
  outside the canonical `decLutTable`/`wideLutTable` model are explicitly out
  of model.
- **`fmt_g6`:** `src/xmpfmt.rt` now has `ensures { result ≡ fmtG6 x }`, proved
  in `proofs/RefineFmt5.antt`; this relies on the `rounded_word` contract
  strengthening carried in `notes/fmtg6-core-patch.diff` (applied in the local
  Rattle compiler checkout). `fmt_g6` is total and vector-tested as before.
- **Refinement caveat:** `fraction_to_float`'s exponential-finiteness
  (`ExpFinite`) is conditional on the stronger range hypothesis
  `MetaRangeBound126` (`proofs/RefineFin.antt`); the binary32 error bounds and
  metadata round-trip (`RoundTrip.antt`) are proved.
- **Scope limits:** HEIF/AVIF are placed in scope by amendment 002 via a future
  libheif boundary but are deferred (TODO-extern; no libheif path implemented).
  GPU, platform NEON, Java/JNI, Android.bp, fuzzers and benchmark tools remain
  excluded per SPEC §0.2 (platform SIMD must be bit-identical to scalar
  reference, not to libultrahdr NEON). `//bench:bench_dev` has `cc_deps = []`
  fixed. `notes/perf-plan.md` §24 and `notes/bake-cli-report.md` §20 are the
  source records for all quoted numbers; benchmark harnesses and outputs were
  not modified for this documentation.

## Links and citation

- Repository: <https://github.com/Enter-tainer/libultrahdr-rattle>
- Rattle language/compiler: <https://github.com/anthropics/rattle>
- Google libultrahdr (locked source `e9d95e2`):
  <https://github.com/google/libultrahdr>
- Reference bake CLI implementation (`libultrahdr-rs`):
  <https://github.com/Enter-tainer/libultrahdr-rs>
- Pinned JPEG headers/runtime provenance:
  [`third_party/jpeg/README.md`](third_party/jpeg/README.md)

If you cite this work, please use:

> mgt. *libultrahdr in Rattle: a machine-checked Ultra HDR implementation.*
> 2026. <https://github.com/Enter-tainer/libultrahdr-rattle>
