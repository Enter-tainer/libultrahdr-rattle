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
- **Fast encode/decode.** Full Ultra HDR encode/decode is **4.48× / 6.61× faster** than Google's C++ libultrahdr on the same fixture, and our baseline JPEG decoder is already **faster than libjpeg-turbo 2.1.5** on fill/dense colour images. The remaining JPEG kernel gaps are being closed now.


## Benchmarks — encode/decode only

**Only encode and decode are timed.** No CLI, no wrapper. The benchmark variables are image size, JPEG sampling profile (gray, 4:2:0, 4:2:2, 4:4:0, 4:4:4) and image content (gradient, dense fill, real photo); representative 512×512 q90 rows are below, with the full profile/fixture breakdown in [`docs/benchmarks.md`](docs/benchmarks.md) and the protocol in [`bench/METHODOLOGY.md`](bench/METHODOLOGY.md).

*Fairness:* same image and settings on both sides; one pinned CPU core; warm-up discarded; repeated interleaved rounds (15); outputs checksummed or byte-compared. Absolute ms vary with host load, so same-session ratios are the evidence. Non-identical work is noted next to the number.

### 1) Baseline JPEG encode/decode — vs libjpeg-turbo 2.1.5

In memory, 512×512 q90. Decoders read the exact same JPEG bytes; gray and 4:4:4 q90 encoder output is byte-identical to libjpeg-turbo on the small verification fixture.

| Profile | Operation | Content | Our time / libjpeg-turbo |
|---|---|---|---:|
| colour 4:2:0 | decode | fill | **0.92× — faster** (2.142 vs 2.318 ns/px) |
| colour 4:2:0 | decode | dense fill | **0.98× — slightly faster** |
| colour 4:2:0 | decode | gradient | 1.07× slower |
| colour 4:2:2 / 4:4:0 | decode | dense (same bytes) | **0.97× / 0.73× — faster** |
| colour 4:2:0 | encode | fill | 1.10× slower |
| colour 4:4:4 | encode | fill | 1.87× slower |
| gray | decode | fill | 2.63× slower |
| gray | encode | fill | 1.84× slower |

### 2) Ultra HDR encode/decode — vs Google libultrahdr (C++)

In-process 512×512, q90, gain-map scale 8; 4:2:0 and 4:4:4 profiles.

| Operation | Profile | Our Rattle | Google libultrahdr (C++) | Speedup |
|---|---|---:|---:|---:|
| Encode | 4:2:0 | **2.021 ms** | 9.055 ms | **4.48×** |
| Decode + render | 4:2:0 | **2.748 ms** | 18.152 ms | **6.61×** |
| Encode | 4:4:4 | 3.065 ms | 9.055 ms | **2.95×** |
| Decode + render | 4:4:4 | 4.500 ms | 18.152 ms | **4.03×** |

The C++ column is directional: different HDR pixel formats/stream sizes; 4:4:4 rows are our 4:4:4 variant vs C++'s default 4:2:0 stream (not equal sampling). The optional control "same Rattle Ultra HDR pipeline with libjpeg-turbo only as its baseline JPEG step" — libjpeg-turbo has no HDR features — runs 2.013 ms encode / 2.610 ms decode for 4:2:0, i.e. within 0.4% / 5.3% of our own codec.

<p align="center"><img src="docs/assets/e2e-latency.svg" width="620" alt="in-process pipeline latency"></p>

## Run it

```bash
bazel build //:uhdr --jobs=1

bazel build //verify/purerun:purerun_verify //verify/jpegcolordec:jpegcolordec_verify \
  //verify/jpeggraydec:jpeggraydec_verify //verify/jpegcolorenc:jpegcolorenc_verify --jobs=1
bazel-bin/verify/purerun/purerun_verify
```

Needs Bazel 9.3.1 and a sibling Rattle compiler checkout at `../rattle/rattle`.

## Fine print

- **Proof boundary:** the standard **libjpeg-turbo 2.1.5** JPEG library is treated as a trusted black box (Google's libultrahdr delegates baseline JPEG to it too); its byte parity is checked by differential tests on a pinned version, not proved. Everything else here is proved. The compiled executable, system loader and libc are outside the proof.
- **Scope:** JPEG / Ultra HDR path implemented; HEIF/AVIF containers and GPU/Java bindings are future work. Detailed proof records and secondary conditions: [`docs/technical-notes.md`](docs/technical-notes.md).
- **Numbers:** recorded in `notes/perf-plan.md` §24 (2026-12-21, commit `01831f4`; later optimization commits are tracked there as they land). On a shared host absolute ms move; ratios/min/median are the evidence.

## Links

[Repository](https://github.com/Enter-tainer/libultrahdr-rattle) · [Rattle](https://github.com/anthropics/rattle) · [Google libultrahdr](https://github.com/google/libultrahdr) · [Progress](PROGRESS.md) · [Benchmark details](docs/benchmarks.md) · [Technical notes](docs/technical-notes.md)

> mgt. *libultrahdr in Rattle: a machine-checked Ultra HDR implementation.* 2026.
