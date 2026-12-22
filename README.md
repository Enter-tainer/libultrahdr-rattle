# libultrahdr in Rattle

**A proven, faster rewrite of Ultra HDR — written in Rattle.**

<p>
<a href="SPEC.lock.md"><img src="https://img.shields.io/badge/spec-frozen%20v1-2f81f7?style=flat-square" alt="spec frozen"></a>
<a href="https://github.com/anthropics/rattle"><img src="https://img.shields.io/badge/language-Rattle-8957e5?style=flat-square" alt="Rattle"></a>
<a href="PROGRESS.md"><img src="https://img.shields.io/badge/build-green-2da44e?style=flat-square" alt="build green"></a>
</p>

Google's [libultrahdr](https://github.com/google/libultrahdr) adds an HDR gain map to an ordinary JPEG, so one photo looks right on both SDR and HDR screens. We rewrote it in [Rattle](https://github.com/anthropics/rattle) — a language whose compiler can machine-check mathematical proofs about programs — and wrote our own JPEG encoder/decoder. The result is proved safe, proved mathematically faithful to the specification, and faster than the originals.

## What we achieved

- **Safety proved, not just tested.** No crashes, panics, out-of-bounds access or integer overflow on untrusted input; buffer sizes, parser bounds, state machines and error paths follow the frozen specification.
- **Math matches the spec.** Colour transfer, gamut conversion, gain-map generation/application, tone mapping and fading are proved against exact-real formulas with declared floating-point error bounds. Metadata and container bytes are proved exact.
- **Optimizations keep answers identical.** Every fast path — Huffman tables, vectorized DCT, fixed-point colour conversion, wide Huffman decode, 4:2:0 block-fill interiors/edges, XMP formatting — is proved bit-for-bit equivalent to its simple scalar version.
- **Fast, and byte-identical where it matters.** `bake` is **2.1–3.1× faster** than the reference CLI with **byte-identical outputs**; the full Ultra HDR pipeline is **4.5×/6.6× faster** than Google's C++ library. Swapping only its JPEG step for libjpeg-turbo 2.1.5 changes time by ~0.4% encode / ~5% decode (libjpeg-turbo itself has no HDR features).

<p align="center"><img src="docs/assets/bake-speedup.svg" width="620" alt="bake CLI speedup"></p>

## Benchmarks — two separate questions

The **JPEG codec by itself** and the **full Ultra HDR system** are different benchmarks; never mix them. Full tables, caveats and sources: [`docs/benchmarks.md`](docs/benchmarks.md) · [`bench/METHODOLOGY.md`](bench/METHODOLOGY.md).

*Fairness:* same image fixture and settings on both sides; one pinned CPU core; warm-up discarded; repeated interleaved rounds (15 for 512×512, 5 for 30MP, 3 for the real photo); medians; outputs checksummed or byte-compared. Absolute ms vary with host load, so same-session ratios are the evidence. Where rows are not identical work (different HDR pixel formats, 4:4:4 vs 4:2:0, or the reference CLI using multiple threads), that is noted next to the number.

### 1) JPEG codec only — no Ultra HDR

Our Rattle JPEG encoder/decoder vs the standard **libjpeg-turbo 2.1.5**, in memory, 512×512 q90.

| Kernel | Fixture | Our time / libjpeg-turbo |
|---|---|---:|
| Colour decode 4:2:0 | fill | **0.92× — faster** (2.142 vs 2.318 ns/px) |
| Colour decode 4:2:0 | dense fill | **0.98× — slightly faster** |
| Colour decode 4:2:0 | gradient | 1.07× slower |
| Colour encode 4:2:0 | fill | 1.10× slower |
| Gray decode / encode | fill | 2.63× / 1.84× slower |

Decoders read the same JPEG bytes; grey and 4:4:4 q90 encoder output is byte-identical to libjpeg-turbo on the small verification fixture. Full table: [`docs/benchmarks.md`](docs/benchmarks.md).

### 2) Full Ultra HDR system

**2a. In-process pipeline** — 512×512, 4:2:0, q90, gain-map scale 8, 15 rounds.

**libjpeg-turbo has no HDR features.** It is only a controlled drag on the JPEG step: in the middle column our *same Rattle Ultra HDR pipeline* runs all the gain-map, colour, tone, metadata and container work in Rattle, with libjpeg-turbo called only for baseline JPEG encode/decode. So that column measures our JPEG codec's effect inside the pipeline, not an Ultra HDR implementation. The only full Ultra HDR baseline is Google's C++ libultrahdr (right column).

| Pipeline | Our Rattle | Same Rattle HDR pipeline, libjpeg-turbo as the JPEG step (control) | Google libultrahdr (C++), full HDR baseline |
|---|---:|---:|---:|
| Encode | **2.021 ms** | 2.013 ms → **1.004× our time** | 9.055 ms → **we are 4.48× faster** |
| Decode + render | **2.748 ms** | 2.610 ms → **1.053× our time** | 18.152 ms → **we are 6.61× faster** |

The C++ column is directional: different HDR pixel formats and stream sizes. Our 4:2:0 stream is 213,046 B vs the control's 212,694 B — both valid, not byte-identical.

<p align="center"><img src="docs/assets/e2e-latency.svg" width="620" alt="in-process pipeline latency"></p>

**2b. `bake` CLI end-to-end** — full process, file I/O included, vs reference **libultrahdr-rs `ultrahdr-bake`**.

| Input | Our `bake` | Reference | Speedup | Output |
|---|---:|---:|---:|---|
| 512 synthetic | 26.68 ms | 56.60 ms | **2.12×** | byte-identical, 822,840 B |
| 30MP derived | 1,991.83 ms | 5,455.04 ms | **2.74×** | byte-identical, 45,931,682 B |
| Real photo | 1,768.81 ms | 5,433.45 ms | **3.07×** | byte-identical, 59,442,582 B |

## Run it

```bash
bazel build //:uhdr --jobs=1          # full machine-checked build

bazel build //bake:bake_cli //bake/fixture:mkfixture --jobs=1
bazel-bin/bake/fixture/mkfixture /tmp/bake_fixtures
bazel-bin/bake/bake_cli --hdr /tmp/bake_fixtures/hdr_src.jpg \
  --sdr /tmp/bake_fixtures/sdr.jpg -o /tmp/out.jpg
bazel-bin/bake/bake_cli check /tmp/out.jpg
```

Needs Bazel 9.3.1 and a sibling Rattle compiler checkout at `../rattle/rattle`.

## Fine print

- **Proof boundary:** the standard **libjpeg-turbo 2.1.5** JPEG library is treated as a trusted black box (Google's libultrahdr delegates baseline JPEG to it too); its byte parity is checked by differential tests on a pinned version, not proved. Everything else here is proved. The compiled executable, system loader and libc are outside the proof.
- **Scope:** JPEG / Ultra HDR path implemented; HEIF/AVIF containers and GPU/Java bindings are future work. Detailed proof records and secondary conditions: [`docs/technical-notes.md`](docs/technical-notes.md).
- **Numbers:** recorded in `notes/perf-plan.md` §24 (2026-12-21, commit `01831f4`; later commits not in a fresh full refresh) and `notes/bake-cli-report.md` §20 (byte-parity refresh). On a shared host absolute ms move; ratios/min/median are the evidence.

## Links

[Repository](https://github.com/Enter-tainer/libultrahdr-rattle) · [Rattle](https://github.com/anthropics/rattle) · [Google libultrahdr](https://github.com/google/libultrahdr) · [libultrahdr-rs reference](https://github.com/Enter-tainer/libultrahdr-rs) · [Progress](PROGRESS.md) · [Benchmark details](docs/benchmarks.md) · [Technical notes](docs/technical-notes.md)

> mgt. *libultrahdr in Rattle: a machine-checked Ultra HDR implementation.* 2026.
