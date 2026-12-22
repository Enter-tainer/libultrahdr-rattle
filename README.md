# libultrahdr in Rattle

**An Ultra HDR JPEG codec library, rewritten in Rattle — with compiler-checked proofs and faster encode/decode.**

Google's [libultrahdr](https://github.com/google/libultrahdr) puts an HDR gain map inside an ordinary JPEG, so one photo looks right on both SDR and HDR screens. We rewrote its encode/decode code in [Rattle](https://github.com/anthropics/rattle) — a programming language whose compiler checks mathematical proofs about the code it compiles — and wrote the JPEG encoder/decoder ourselves. The library is proved safe and faithful to the original math, and its encode/decode is faster.

## What is proved

- **It cannot crash.** No panics, out-of-bounds reads/writes or integer overflow on untrusted files; parser bounds, state machines and every error path follow the fixed specification.
- **The math matches.** HDR/SDR transfer, colour conversion, gain-map generation and application, tone mapping and fading match the exact formulas within stated floating-point bounds. Metadata and container bytes are exact.
- **Optimizations change nothing.** Every fast path is proved bit-for-bit identical to its simple scalar version.

## Benchmarks — encode/decode only

Only encode and decode are timed; no CLI, no wrappers. Each row is one 512×512 image at q90, same picture and settings on both sides, one pinned CPU core, 15 interleaved rounds, every output is checked by checksum, and byte-for-byte where that is claimed. On this shared host milliseconds move with load, so the ratios are the more stable evidence. Full per-profile/fixture tables: [`docs/benchmarks.md`](docs/benchmarks.md).

### Plain JPEG encode/decode — vs libjpeg-turbo 2.1.5

No HDR here: baseline JPEG only. Decoders read the exact same JPEG bytes.

| Profile | Encode: Rattle vs libjpeg-turbo | Decode: Rattle vs libjpeg-turbo |
|---|---|---|
| gray | 3.015 vs 1.636 ns/px — **1.84× slower** | fill: 3.404 vs 1.293 ns/px — **2.63× slower** |
| 4:2:0 | fill: 2.377 vs 2.152 ns/px — **1.10× slower** | fill: 2.142 vs 2.318 ns/px — **faster (0.92×)**; dense fill **faster (0.98×)**; gradient **1.07× slower** |
| 4:4:4 | fill: 4.030 vs 2.152 ns/px — **1.87× slower** (we encode 4:4:4, libjpeg default is 4:2:0) | — |

*4:2:2 and 4:4:0 decoding of the same JPEG bytes is also faster on dense fill (0.97× and 0.73× of libjpeg-turbo's time).*

### Ultra HDR encode/decode — vs Google libultrahdr (C++)

Full Ultra HDR pipeline in process: 512×512, q90, 4:2:0, gain-map scale 8.

| Operation | Our Rattle | Google libultrahdr (C++) | Speedup |
|---|---:|---:|---:|
| Encode | **2.021 ms** | 9.055 ms | **4.48×** |
| Decode + render | **2.748 ms** | 18.152 ms | **6.61×** |

*Our 4:4:4 variant takes 3.065 ms encode and 4.500 ms decode (+render).* The C++ baseline is a whole-system baseline, not bit-identical: its API takes a different HDR pixel format (10-bit/HLG vs our 8-bit RGBA), so its stream differs (399,974 B vs our 213,046 B for 4:2:0); the 4:4:4 variant is also not compared at equal sampling.

## Scope and proof boundary

Our library is all Rattle and calls no libjpeg code. The repository also keeps optional benchmark glue that calls the standard libjpeg-turbo 2.1.5 library for comparison; that external library and the glue are outside the proofs. Everything in our library is proved. The compiled executable, system loader and libc are outside the proof, as usual. Only the JPEG / Ultra HDR path is implemented; HEIF/AVIF containers and GPU/Java bindings are future work. Detailed proof records: [`docs/technical-notes.md`](docs/technical-notes.md).

Benchmark numbers are from `notes/perf-plan.md` §24 (2026-12-21, commit `01831f4`); later optimization commits are recorded there as they land. Build: `bazel build //:uhdr` (Bazel 9.3.1, Rattle compiler at `../rattle/rattle`).

## Links

[Repository](https://github.com/Enter-tainer/libultrahdr-rattle) · [Rattle](https://github.com/anthropics/rattle) · [Google libultrahdr](https://github.com/google/libultrahdr) · [Progress](PROGRESS.md) · [Benchmark details](docs/benchmarks.md) · [Technical notes](docs/technical-notes.md)
