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

*Plain JPEG is directional and mixed: our encoder is faster at q100 for every size (0.868–0.936 of baseline time), at q95 and q90 for ≤2304×3456, but slower at q50/q75 for every size (1.009–1.134), at q90 for 3168×4752/4472×6708 (1.022) and at q95 for 4472×6708 (1.042). Decode is slower at q50/q75 (1.076–1.373), at q90 everywhere (1.010–1.204) and at q95 for ≥1632×2448 (1.013–1.180); it is at parity or slightly faster at q95 for ≤1152×1728 (0.994–0.999) and slightly faster at q100 for 816×1224–4472×6708 (0.950–0.987), with 448×672 at parity (1.002).*

### UltraHDR pipeline vs Google libultrahdr (C++)

![UltraHDR encode throughput vs image size and q](docs/assets/uhdr-encode-vs-cpp.svg)

*UltraHDR encode throughput (MP/s, higher is better) vs size and q; same SDR/HDR gallery pair, s=8, 4:2:0, base+gain-map q; C++ baseline is Google libultrahdr v2.0.2 (directional whole pipeline: 10-bit HLG in / default decode out).*

![UltraHDR decode throughput vs image size and q](docs/assets/uhdr-decode-vs-cpp.svg)

*UltraHDR decode+render throughput (MP/s, higher is better) vs size and q, same setup and directional C++ baseline; encode and decode are never mixed in one figure.*

### Our codec at q90 — median ms/image (real photo)

| Operation | Profile | 512×512 | 2048×2048 | 6000×5000 |
|---|---|---:|---:|---:|
| Encode | gray | 0.929 | 12.187 | 69.068 |
| Encode | 4:2:0 | 1.132 | 15.861 | 96.752 |
| Encode | 4:4:4 | 1.838 | 24.172 | 145.703 |
| Decode | gray | 1.062 | 13.800 | 74.112 |
| Decode | 4:2:0 | 1.621 | 22.073 | 163.364 |
| Decode | 4:4:4 | 2.584 | 34.213 | 231.058 |
| Decode | 4:2:2 (decode-only) | 1.958 | 25.632 | 169.338 |
| Decode | 4:4:0 (decode-only) | 1.888 | 25.164 | 167.495 |

## Scope and proof boundary

Our library is all Rattle; everything in it is proved. External benchmark helpers and tooling are not part of the proved library. The compiled executable, system loader and libc are outside the proof, as usual. Only the JPEG / Ultra HDR path is implemented; HEIF/AVIF containers and GPU/Java bindings are future work. Detailed proof records: [`docs/technical-notes.md`](docs/technical-notes.md).

Benchmark numbers are from `notes/perf-plan.md` §30 (2026-12-22, base commit `5db0e14`). Build: `bazel build //:uhdr` (Bazel 9.3.1, Rattle compiler at `../rattle/rattle`).

## Links

[Repository](https://github.com/Enter-tainer/libultrahdr-rattle) · [Rattle](https://github.com/anthropics/rattle) · [Google libultrahdr](https://github.com/google/libultrahdr) · [Progress](PROGRESS.md) · [Technical notes](docs/technical-notes.md)
