# libultrahdr in Rattle

**An Ultra HDR JPEG codec library, rewritten in Rattle — with compiler-checked proofs and faster encode/decode.**

Google's [libultrahdr](https://github.com/google/libultrahdr) puts an HDR gain map inside an ordinary JPEG, so one photo looks right on both SDR and HDR screens. We rewrote its encode/decode code in [Rattle](https://github.com/anthropics/rattle) — a programming language whose compiler checks mathematical proofs about the code it compiles — and wrote the JPEG encoder/decoder ourselves. The library is proved safe and faithful to the original math, and its encode/decode is faster.

## What is proved

- **It cannot crash.** No panics, out-of-bounds reads/writes or integer overflow on untrusted files; parser bounds, state machines and every error path follow the fixed specification.
- **The math matches.** HDR/SDR transfer, colour conversion, gain-map generation and application, tone mapping and fading match the exact formulas within stated floating-point bounds. Metadata and container bytes are exact.
- **Optimizations change nothing.** Every fast path is proved bit-for-bit identical to its simple scalar version.

## Benchmarks — encode/decode only

Only encode and decode are timed; no CLI, no wrappers. The Ultra HDR rows below use one 512×512 image at q90, same settings on both sides, one pinned CPU core, 15 interleaved rounds; outputs are checksummed and byte-compared where claimed. On this shared host milliseconds move with load, so ratios are the more stable evidence. Plain-JPEG and profile/size numbers are tracked as they land in `notes/perf-plan.md`.

### Our JPEG codec — encode/decode

Standalone baseline JPEG encoder and decoder. The benchmark matrix sweeps image size and JPEG profile (gray, 4:2:0, 4:2:2, 4:4:0, 4:4:4) with gradient, dense-fill and real-photo content; encode and decode are timed separately. Current numbers after the optimization pass are recorded in `notes/perf-plan.md` and refreshed here as they land.

### Ultra HDR encode/decode — vs Google libultrahdr (C++)

Full Ultra HDR pipeline in process: 512×512, q90, 4:2:0, gain-map scale 8.

| Operation | Our Rattle | Google libultrahdr (C++) | Speedup |
|---|---:|---:|---:|
| Encode | **2.021 ms** | 9.055 ms | **4.48×** |
| Decode + render | **2.748 ms** | 18.152 ms | **6.61×** |

*Our 4:4:4 variant takes 3.065 ms encode and 4.500 ms decode (+render).* The C++ baseline is a whole-system baseline, not bit-identical: its API takes a different HDR pixel format (10-bit/HLG vs our 8-bit RGBA), so its stream differs (399,974 B vs our 213,046 B for 4:2:0); the 4:4:4 variant is also not compared at equal sampling.

## Scope and proof boundary

Our library is all Rattle; everything in it is proved. External benchmark helpers and tooling are not part of the proved library. The compiled executable, system loader and libc are outside the proof, as usual. Only the JPEG / Ultra HDR path is implemented; HEIF/AVIF containers and GPU/Java bindings are future work. Detailed proof records: [`docs/technical-notes.md`](docs/technical-notes.md).

Benchmark numbers are from `notes/perf-plan.md` §24 (2026-12-21, commit `01831f4`); later optimization commits are recorded there as they land. Build: `bazel build //:uhdr` (Bazel 9.3.1, Rattle compiler at `../rattle/rattle`).

## Links

[Repository](https://github.com/Enter-tainer/libultrahdr-rattle) · [Rattle](https://github.com/anthropics/rattle) · [Google libultrahdr](https://github.com/google/libultrahdr) · [Progress](PROGRESS.md) · [Technical notes](docs/technical-notes.md)
