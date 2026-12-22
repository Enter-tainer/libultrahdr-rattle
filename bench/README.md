# Benchmarks

Two separate benchmark spheres live here — please keep them apart when reading
or citing numbers:

- **Sphere A — JPEG codec only:** `bench/purejpeg/` compares the standalone
  Rattle-only baseline JPEG encoder/decoder with **standard libjpeg-turbo 2.1.5**
  (direct C calls). No UltraHDR, no gain maps,
  no metadata, no container.
- **Sphere B — UltraHDR system:** `bench/purepipeline/` times the in-process
  JPEGR encode/decode pipeline (Rattle-only vs Google's C++ libultrahdr). No
  CLI timings.

Read **[METHODOLOGY.md](METHODOLOGY.md)** for the exact fair-comparison rules,
fixtures, output-parity gates, and the list of non-like-for-like bits.
Worked numbers and their commit/date/section citations are in
**[../docs/benchmarks.md](../docs/benchmarks.md)**.

The remaining docs in this directory are historical run logs for each sphere;
comparison rows against the standard JPEG library mean **libjpeg-turbo 2.1.5**, never Google libultrahdr. Older logs retain their original labels.

| Directory / file | Sphere | What it times |
|---|---|---|
| `purejpeg/` | A | Standalone Rattle JPEG codec kernels vs libjpeg-turbo 2.1.5 |
| `purepipeline/` | B1 | In-process JPEGR encode/decode + components vs libjpeg-turbo 2.1.5 / Google C++ libultrahdr |

All harnesses are test helpers; none is proof evidence.
