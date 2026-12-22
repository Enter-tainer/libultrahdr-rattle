# Benchmarks

Public benchmark results are encode/decode **performance only** — no quality
metrics. Harness code is in **`matrix/`**;
methodology, round schedule and caveats are in **[METHODOLOGY.md](METHODOLOGY.md)**;
full numbers and data citations are in
**[../docs/benchmarks.md](../docs/benchmarks.md)**.

## Figures (from committed CSV data, drawn by `matrix/plot_curves.py`)

| Figure | What it shows |
|---|---|
| `../docs/assets/jpeg-encode-vs-libjpeg-turbo.svg` | Plain JPEG encode throughput (MP/s) vs image size (MP) and q, our Rattle vs libjpeg-turbo 2.1.5 C++ baseline |
| `../docs/assets/jpeg-decode-vs-libjpeg-turbo.svg` | Plain JPEG decode throughput (MP/s) vs size and q, our Rattle vs libjpeg-turbo 2.1.5 C++ baseline |
| `../docs/assets/uhdr-encode-vs-cpp.svg` | UltraHDR pipeline encode throughput (MP/s) vs size and q, our Rattle vs Google libultrahdr (C++) |
| `../docs/assets/uhdr-decode-vs-cpp.svg` | UltraHDR pipeline decode throughput (MP/s) vs size and q, our Rattle vs Google libultrahdr (C++) |

Data sources: `../notes/benchmatrix-perf.csv` (q90 codec matrix),
`../notes/benchmatrix-jpeg-size-q.csv`, `../notes/benchmatrix-uhdr-size-q.csv`,
`../notes/benchmatrix-sizes.csv`. Raw logs and caveats: `../notes/perf-plan.md`
§30.

## Directories

| Directory / file | Role |
|---|---|
| `matrix/` | Clean pure-Rattle codec matrix, size × q throughput sweeps, C++ baselines and figure scripts |
| `purejpeg/`, `purepipeline/` | Legacy exploratory harnesses superseded publicly by `matrix/`; historical internal records are in `notes/perf-plan.md` |

All harnesses are test helpers; none is proof evidence.
