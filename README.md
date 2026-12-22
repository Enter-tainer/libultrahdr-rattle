# libultrahdr in Rattle

**An Ultra HDR JPEG codec library, rewritten in Rattle — with compiler-checked proofs and faster encode/decode.**

Google's [libultrahdr](https://github.com/google/libultrahdr) puts an HDR gain map inside an ordinary JPEG, so one photo looks right on both SDR and HDR screens. We rewrote its encode/decode code in [Rattle](https://github.com/anthropics/rattle) — a programming language whose compiler checks mathematical proofs about the code it compiles — and wrote the JPEG encoder/decoder ourselves. The library is proved safe and faithful to the original math, and its Ultra HDR encode/decode is faster than Google's C++ implementation.

## What is proved

- **It cannot crash.** No panics, out-of-bounds reads/writes or integer overflow on untrusted files; parser bounds, state machines and every error path follow the fixed specification.
- **The math matches.** HDR/SDR transfer, colour conversion, gain-map generation and application, tone mapping and fading match the exact formulas within stated floating-point bounds. Metadata and container bytes are exact.
- **Optimizations change nothing.** Every fast path is proved bit-for-bit identical to its simple scalar version.

## Benchmarks — encode/decode performance only

Only encode and decode are timed; no quality metrics and no CLI/wrapper timings. Throughput figures use the same downscaled 30 MP gallery photo at 7 sizes (0.30–30 MP) and q = 50/75/90/95/100, on one pinned core with 15/7/5/3 interleaved rounds (median; bar reaches best round); outputs are length/checksum checked. Full tables and methods: [docs/benchmarks.md](docs/benchmarks.md); CSV data: `notes/benchmatrix-*.csv`.

### Plain JPEG vs libjpeg-turbo 2.1.5 C++ baseline

![Plain JPEG encode throughput vs image size and q](docs/assets/jpeg-encode-vs-libjpeg-turbo.svg)

*Encode throughput (MP/s, higher is better) vs image size MP (log scale) and q; same photo, 4:2:0, pinned-core rounds, median with best-round bar.*

![Plain JPEG decode throughput vs image size and q](docs/assets/jpeg-decode-vs-libjpeg-turbo.svg)

*Decode throughput (MP/s, higher is better) vs size and q, same setup; C++ baseline is libjpeg-turbo 2.1.5's plain-JPEG path on identical bytes (directional).*

*Plain JPEG is directional and mixed: our encoder is faster at q95–q100 for small/medium sizes and at q100 for all sizes, slower at q50/q75 everywhere and slightly slower at q90–q95 on the largest sizes; decode is slower than libjpeg-turbo except near parity or slightly faster at q100 on larger sizes.*

### UltraHDR pipeline vs Google libultrahdr (C++)

![UltraHDR encode throughput vs image size and q](docs/assets/uhdr-encode-vs-cpp.svg)

*UltraHDR encode throughput (MP/s, higher is better) vs size and q; same SDR/HDR gallery pair, s=8, 4:2:0, base+gain-map q; C++ baseline is Google libultrahdr v2.0.2 (directional whole pipeline: 10-bit HLG in / default decode out).*

![UltraHDR decode throughput vs image size and q](docs/assets/uhdr-decode-vs-cpp.svg)

*UltraHDR decode+render throughput (MP/s, higher is better) vs size and q, same setup and directional C++ baseline; encode and decode are never mixed in one figure.*

### Our codec at q90 — median ms/image (real photo)

| Operation | Profile | 512×512 | 2048×2048 | 6000×5000 |
|---|---|---:|---:|---:|
| Encode | gray | 0.915 | 12.057 | 68.628 |
| Encode | 4:2:0 | 1.149 | 16.200 | 99.109 |
| Encode | 4:4:4 | 1.861 | 24.636 | 148.083 |
| Decode | gray | 1.089 | 14.134 | 76.383 |
| Decode | 4:2:0 | 1.635 | 22.282 | 166.290 |
| Decode | 4:4:4 | 2.642 | 35.013 | 237.834 |
| Decode | 4:2:2 (decode-only) | 1.972 | 25.931 | 172.474 |
| Decode | 4:4:0 (decode-only) | 1.916 | 25.804 | 171.952 |

## Scope and proof boundary

Our library is all Rattle; everything in it is proved. External benchmark helpers and tooling are not part of the proved library. The compiled executable, system loader and libc are outside the proof, as usual. Only the JPEG / Ultra HDR path is implemented; HEIF/AVIF containers and GPU/Java bindings are future work. Detailed proof records: [`docs/technical-notes.md`](docs/technical-notes.md).

Benchmark numbers are from `notes/perf-plan.md` §28 (2026-12-22, base commit `7e087bd`). Build: `bazel build //:uhdr` (Bazel 9.3.1, Rattle compiler at `../rattle/rattle`).

## Links

[Repository](https://github.com/Enter-tainer/libultrahdr-rattle) · [Rattle](https://github.com/anthropics/rattle) · [Google libultrahdr](https://github.com/google/libultrahdr) · [Progress](PROGRESS.md) · [Technical notes](docs/technical-notes.md)
