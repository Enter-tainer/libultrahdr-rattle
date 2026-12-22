# Benchmarks

Two separate benchmark spheres live here — please keep them apart when reading
or citing numbers:

- **Sphere A — JPEG codec only:** `bench/purejpeg/` compares the standalone
  Rattle-only baseline JPEG encoder/decoder with **standard libjpeg-turbo 2.1.5**
  (direct C calls and the optional repository helper). No UltraHDR, no gain maps,
  no metadata, no container.
- **Sphere B — UltraHDR system:** `bench/purepipeline/` times the in-process
  JPEGR pipeline (Rattle-only vs libjpeg-turbo 2.1.5 vs Google's C++ libultrahdr), and `bake/bench.py` times the end-to-end
  `bake` CLI against the reference `libultrahdr-rs` `ultrahdr-bake` CLI
  (full process, file I/O included).

Read **[METHODOLOGY.md](METHODOLOGY.md)** for the exact fair-comparison rules,
fixtures, output-parity gates, and the list of non-like-for-like bits.
Worked numbers and their commit/date/section citations are in
**[../docs/benchmarks.md](../docs/benchmarks.md)**.

The remaining docs in this directory are historical run logs for each sphere;
their raw-line labels `shim` / `*_shim` denote the **libjpeg-turbo 2.1.5** comparison path, never Google libultrahdr.

| Directory / file | Sphere | What it times |
|---|---|---|
| `purejpeg/` | A | Standalone Rattle JPEG codec kernels vs libjpeg-turbo 2.1.5 |
| `purepipeline/` | B1 | In-process JPEGR encode/decode + components vs libjpeg-turbo 2.1.5 / Google C++ libultrahdr |
| `../bake/bench.py` | B2 | Full-process `bake_cli` vs reference `ultrahdr-bake` CLI |

All harnesses are unproved (`proved = False`) observation tools; none is proof
evidence.
