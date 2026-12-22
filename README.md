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

*Plain JPEG is directional and mixed: our encoder is faster at q100 for every size (0.788–0.894 of baseline time), at q95 for ≤3168×4752 (0.883–0.929; 4472×6708 is 1.029), at q90 for ≤2304×3456 (0.896–0.983; 3168×4752 1.004 and 4472×6708 1.013) and at q75 for ≤1152×1728 (0.972–0.996), but slower at q50 for every size (1.037–1.121), at q75 for ≥1632×2448 (1.006–1.090), at q90 for 3168×4752/4472×6708 (1.004–1.013) and at q95 for 4472×6708 (1.029). Decode is slower at q50/q75 (1.054–1.319), at q90 for ≥1152×1728 (1.007–1.169) and at q95 for ≥2304×3456 (1.013–1.143); it is faster at q100 for every size (0.933–0.989), at q90 for 448×672/816×1224 (0.987–0.993) and at q95 for ≤1632×2448 (0.969–0.992).*

### UltraHDR pipeline vs Google libultrahdr (C++)

![UltraHDR encode throughput vs image size and q](docs/assets/uhdr-encode-vs-cpp.svg)

*UltraHDR encode throughput (MP/s, higher is better) vs size and q; same SDR/HDR gallery pair, s=8, 4:2:0, base+gain-map q; C++ baseline is Google libultrahdr v2.0.2 (directional whole pipeline: 10-bit HLG in / default decode out).*

![UltraHDR decode throughput vs image size and q](docs/assets/uhdr-decode-vs-cpp.svg)

*UltraHDR decode+render throughput (MP/s, higher is better) vs size and q, same setup and directional C++ baseline; encode and decode are never mixed in one figure.*

### Our codec at q90 — median ms/image (real photo)

| Operation | Profile | 512×512 | 2048×2048 | 6000×5000 |
|---|---|---:|---:|---:|
| Encode | gray | 0.943 | 12.364 | 70.017 |
| Encode | 4:2:0 | 1.085 | 15.311 | 96.004 |
| Encode | 4:4:4 | 1.749 | 23.532 | 145.227 |
| Decode | gray | 1.061 | 13.802 | 74.113 |
| Decode | 4:2:0 | 1.623 | 22.090 | 165.364 |
| Decode | 4:4:4 | 2.587 | 34.291 | 232.649 |
| Decode | 4:2:2 (decode-only) | 1.959 | 25.701 | 171.249 |
| Decode | 4:4:0 (decode-only) | 1.888 | 25.311 | 169.010 |

## Scope and proof boundary

Our library is all Rattle; everything in it is proved. External benchmark helpers and tooling are not part of the proved library. The compiled executable, system loader and libc are outside the proof, as usual. Only the JPEG / Ultra HDR path is implemented; HEIF/AVIF containers and GPU/Java bindings are future work. Detailed proof records: [`docs/technical-notes.md`](docs/technical-notes.md).

Benchmark numbers are from `notes/perf-plan.md` §32 (2026-12-22, base commit `b37636b`). Build: `bazel build //:uhdr` (Bazel 9.3.1, Rattle compiler at `../rattle/rattle`).

## Links

[Repository](https://github.com/Enter-tainer/libultrahdr-rattle) · [Rattle](https://github.com/anthropics/rattle) · [Google libultrahdr](https://github.com/google/libultrahdr) · [Progress](PROGRESS.md) · [Technical notes](docs/technical-notes.md)
