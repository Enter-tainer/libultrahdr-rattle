# matrix: pure-Rattle JPEG and UltraHDR benchmark harnesses

Public benchmark harnesses for our pure-Rattle codecs and Ultra HDR pipeline.
Only encode and decode are measured; no quality metrics and no
CLI/wrapper timings.

## Harnesses and figures

- **`matrix_perf` + `run.sh`** — standalone pure-Rattle JPEG codec matrix at
  quality 90 over 512×512, 2048×2048, 6000×5000 × gray/4:2:0/4:4:4 encode +
  gray/4:2:0/4:4:4/4:2:2/4:4:0 decode × gradient/dense/real content
  (4:2:2 and 4:4:0 are decode-only; the pure encoder has no such profiles).
  Data: `notes/benchmatrix-perf.csv`.
- **`qperf` + `jpeg_baseline.cpp` + `run_jpeg_size_q.sh`** — plain JPEG 4:2:0
  encode and decode throughput over 7 sizes of one downscaled gallery photo
  × q = 50/75/90/95/100, comparing our pure-Rattle codec against the
  libjpeg-turbo 2.1.5 plain-JPEG C++ baseline on identical RGBA bytes.
  Data: `notes/benchmatrix-jpeg-size-q.csv`.
- **`uhdr_perf` + `uhdr_perf.cpp` + `run_uhdr_size_q.sh`** — in-process UltraHDR
  JPEGR encode and decode+render throughput over the same 7 sizes × same q
  grid, comparing our pure-Rattle pipeline against Google libultrahdr v2.0.2
  (C++) on the same SDR/HDR gallery pair. Data:
  `notes/benchmatrix-uhdr-size-q.csv`.

`gen_sizes.py` builds the 7 downscaled raw RGBA inputs from
`gallery-primary.jpg` (4472×6708, 2:3) and records exact W×H/MP in
`notes/benchmatrix-sizes.csv`.  `gen_fixtures.c` only prepares deterministic
4:2:2/4:4:0 decode fixture files for the q90 matrix, ahead of timing.
`plot_curves.py` draws the four public SVG figures in `docs/assets/` from the
committed CSV data.

## Protocol

- Pure-Rattle binaries are Rattle O3 whole-program (`proved = False` test
  helpers; observations only).
- One warm-up call is discarded per row; then `ITERS` timed calls (5 at ≤2 MP,
  3 at 4–8 MP, 2 at 15 MP, 1 at 30 MP for size×q; 5/3/2 for the 512/2048/6000
  q90 matrix).
- Same session, pinned one CPU core (`taskset -c 5`), interleaved rounds with
  rotating configuration and implementation order. Rounds by size: 15 for
  ≤2 MP, 7 for 4–8 MP, 5 for 15 MP, 3 for 30 MP.
- Reports min and median ns/px, min/median ms/image, and median throughput
  MP/s = 1000 / median ns/px.
- Gates: every row prints `bad=0`, `valid=1`, output/stream length, length sum,
  sampled checksum and full FNV-1a checksum; non-timing fields must be
  identical across all rounds. Size×q comparison runs also require identical
  stream bytes between encode output and decode input.

## Build and run

```bash
systemd-run --user --scope --collect --unit=b-benchmatrix -p MemoryMin=10G \
  bash -c 'cd /home/mgt/projects/libultrahdr-benchmatrix && \
    bazel build //bench/matrix:matrix_perf //bench/matrix:qperf \
    //bench/matrix:uhdr_perf --jobs=1'
SKIP_BUILD=1 ./bench/matrix/run.sh
SKIP_BUILD=1 ./bench/matrix/run_jpeg_size_q.sh
SKIP_BUILD=1 ./bench/matrix/run_uhdr_size_q.sh
python3 bench/matrix/plot_curves.py
```

C++ baselines are directional implementation comparisons on the same image
bytes/size/q, not bit-identical pipelines: Google libultrahdr packs HDR as
10-bit HLG and uses its default decode output; libjpeg-turbo's plain-JPEG path
uses its own conversion/upsampling defaults.

Results and caveats: `docs/benchmarks.md`, `notes/perf-plan.md` §26.
