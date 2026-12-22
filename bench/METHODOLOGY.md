# Benchmark methodology — encode/decode performance only

Public benchmark results measure **encode and decode performance only**. No
quality scores are computed or reported. All
harnesses are unproved test helpers; none is proof evidence.

## Data sets

### 1. Pure-Rattle JPEG codec matrix (quality 90)

| Axis | Values |
|---|---|
| Size | 512×512, 2048×2048, 6000×5000 |
| Profile | gray, 4:2:0, 4:4:4 encode + decode; 4:2:2, 4:4:0 decode only |
| Content | gradient, dense fill (`byte[i]=(i*37+11) mod 256`), real photo |
| Quality | 90 |

The pure encoder implements gray, 4:2:0 and 4:4:4 only, so 4:2:2 and 4:4:0
are decode-only rows on deterministic pre-encoded fixture streams. 4:2:2/4:4:0
fixtures are prepared ahead of timing by `bench/matrix/gen_fixtures.c`; gray,
4:2:0 and 4:4:4 decode streams are encoded once before timing by the same pure
encoder from the exact input bytes. Real-photo content is the gallery source
resized bilinearly to each size.

Protocol: O3 whole-program binary, one warm-up discarded, `ITERS` = 5/3/2 at
512/2048/6000, 15 interleaved pinned-core (`taskset -c 5`) rounds rotating
configuration and row order. Report min/median ns/px and min/median ms/image.
Every row gates `bad=0`, `valid=1`, SOI/EOI magic, expected dimensions/pixel
length, output length, length sum, sampled checksum, and full FNV-1a checksum;
non-timing fields must match across all rounds.

### 2. Size × quality throughput sweeps (same downscaled photo)

Source: `gallery-primary.jpg` (4472×6708, 2:3, ≈30 MP). `gen_sizes.py`
downscales the **same** image to seven 2:3 sizes; both implementations consume
the exact same raw RGBA bytes at each size.

| Size label | W×H | MP |
|---|---:|---:|
| 448x672 | 448×672 | 0.3011 |
| 816x1224 | 816×1224 | 0.9988 |
| 1152x1728 | 1152×1728 | 1.9907 |
| 1632x2448 | 1632×2448 | 3.9951 |
| 2304x3456 | 2304×3456 | 7.9626 |
| 3168x4752 | 3168×4752 | 15.0543 |
| 4472x6708 | 4472×6708 | 29.9982 |

Quality grid: q = 50, 75, 90, 95, 100.

**Plain JPEG 4:2:0, our Rattle codec vs C++ baseline.** `qperf` times
`encode_color_jpeg_420` and `decode_color_jpeg` on the RGBA bytes;
`jpeg_baseline.cpp` times the standard libjpeg-turbo 2.1.5 C API path
(`JDCT_ISLOW`, default 4:2:0, RGBA8888 input, RGBA8888 decode with fancy
upsampling) on the same bytes, size and q. Same session, interleaved
implementation order, pinned core. Rounds by size: 15 for ≤2 MP, 7 for 4–8 MP,
5 for 15 MP, 3 for 30 MP; `ITERS` 5/5/5/3/3/2/1. Directional comparison:
conversion/upsampling internals differ; same input bytes/size/q/profile.

**UltraHDR JPEGR pipeline, our Rattle vs Google libultrahdr (C++).**
`uhdr_perf` times `encode_jpegr_full_pure_420` (base+gain-map q, 4:2:0) and
`decode_render_full_pure`; `uhdr_perf.cpp` times Google libultrahdr v2.0.2
`uhdr_encode` / `uhdr_decode` with the same SDR/HDR gallery pair, s=8, q for
base and gain map, realtime preset, same min/max boost and gain-map settings.
HDR input is a deterministic brighter version of the same SDR photo:
`min(255, (sdr*3 + 17)//2)` per RGB channel. Directional whole-pipeline
comparison: C++ packs HDR as 10-bit RGBA1010102/HLG and uses its default
64bpp half-float linear decode output, while Rattle consumes 8-bit RGBA and
renders 8-bit RGBA, so streams differ besides same size/q.

## Timing protocol and gates

- One warm-up call discarded per row; `ITERS` repeated timed calls.
- Same-session interleaved rounds on one pinned CPU core; rotating config and
  implementation order. Median and min of the per-round samples are reported;
  throughput is `1000 / median ns_per_px` MP/s (higher is better).
- Every row prints and gates `bad=0`, `valid=1`, output/stream length, length
  sum, sampled checksum and full FNV-1a checksum; non-timing fields must be
  identical across rounds. Encode output length must equal the decode input
  stream length. Validity checks magic bytes, dimensions and pixel/output
  length.
- Warm-up and validation calls are outside the timed region.

## Caveats

- Shared host: absolute times move with load; pinned-core interleaved medians
  within one session are the evidence, not a hardware floor.
- 4:2:2 and 4:4:0 are decode-only; there is no encode claim for them.
- C++ baselines are directional whole-implementation comparisons on the same
  image bytes/size/q; they differ in HDR pixel format/transfer or JPEG
  conversion/upsampling internals and are not bit-identical.
- Raw logs live under `/home/mgt/.hermes/cache/scratch/` (not committed) and
  are cited in `notes/perf-plan.md` §30; committed CSV data are in `notes/`.
  Historical internal comparison records remain in `notes/perf-plan.md`.
- Do not compare across different sizes/profiles/content as if equal work.
