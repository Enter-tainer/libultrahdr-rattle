# purejpeg: Rattle-only JPEG codec kernels vs libjpeg-turbo 2.1.5

> **Benchmark sphere A — JPEG codec only (no UltraHDR).** This harness times standalone baseline JPEG encode/decode kernels only. For the fairness protocol, output-parity rules and the list of non-like-for-like caveats see `bench/METHODOLOGY.md` and `docs/benchmarks.md`. Historical raw-log/target labels such as `*_shim` denote the **libjpeg-turbo 2.1.5** comparison path; they are not Google libultrahdr. All harness binaries are unproved observations.


Unproved benchmark harness (separate Bazel package, `proved = False`; no
`src/`, `specs/` or `proofs/` changes) that times the pure-Rattle JPEG codec
modules against the real libjpeg-turbo shim (`shim/codec.c`) and direct
libjpeg, on fixed synthetic 512x512 images at quality 90.

## Files

- `src/main.rt` - Rust-dialect Rattle benchmark binary (`purejpeg_perf` is O3
  whole-program; `purejpeg_perf_dev` is the default dev build).  One warmup
  call and `ITERS=5` timed calls per kernel; prints one `KERNEL ... ns=
  ns_per_px=` line per kernel plus `MICRO ... ns_per_call=` component lines.
  Pure color encode has both `enc_color_pure` (4:4:4) and
  `enc_color420_pure` (4:2:0 box chroma) kernels.
- `bench.c` - C counterpart: same inputs/fixtures/kernels, measuring both the
  exact `shim/codec.c` entry points (`*_shimc`, the path a Rattle program
  enters over FFI) and direct libjpeg-turbo 2.1.5 calls (`*_libjpeg`,
  `jpeg_mem_src`/`jpeg_mem_dest`, same colorspaces/`JDCT_ISLOW` as the shim).
- `run.sh` - builds the O3/dev Rattle binaries (unless `SKIP_BUILD=1`), gccs
  `bench.c` + `shim/codec.c`, runs the three executables 15 times interleaved
  (rotating which goes first) pinned with `taskset -c 5`, and prints min/median
  ns/px and ns/call via Python `statistics`.
- `BUILD.bazel` - the two unproved `rattle_binary` targets (`cc_deps = []`, as
  required when a dependency reaches foreign code).

## Inputs and fixtures

Synthetic bytes `byte[i] = (i * 37 + 11) mod 256` identical in both harnesses.
Gray input is 512x512 1-channel (262144 B); color input is 512x512 RGBA8888
(1048576 B).  The q90 gray and color JPEG fixtures are produced once by the
shim (`jpeg_encode_gray`/`jpeg_encode_rgba`), outside the timed region, and
both pure and shim decoders consume the same bytes.  In addition, the Rattle
harness times the pure colour encoders on the exact `bench/purepipeline` SDR
gradient bytes (`*_grad` lines, identical `make_rgba` gradient) so the
standalone kernel and pipeline colour stage are directly comparable; the
legacy fill-fixture lines remain unchanged.  Matched output checks confirm
identity: gradient `warm_len`/`len_sum` 397042/1985210 (4:4:4) and
208931/1044655 (4:2:0) equal the pipeline COMP lines; fill lines equal the
legacy 206127/1030635 and 105748/528740.

- `gray_bytes = 66762` (q90 grayscale JPEG)
- `color_bytes = 86478` (q90 libjpeg-default 4:2:0 JPEG from the RGBA input)

Encode outputs are not the same size because sampling differs by design:
pure `encode_color_jpeg` only implements 4:4:4 and emits **205424 B**; the shim
`jpeg_encode_rgba` uses libjpeg defaults (4:2:0) and emits **86478 B** (gray:
pure 79754 B, shim 66762 B).  Pure `encode_color_jpeg_420` emits its own 4:2:0
file (box-downsampled chroma, **105748 B** on the same RGBA input).  Color
encode is therefore not block-count-equal:
pure does 3 blocks per 8x8 pixel origin (12288 blocks/image) while libjpeg
4:2:0 does 6 blocks per 16x16 (6144 blocks/image), so per-block ratios are the
fairer cross-check (see notes/perf-plan.md section 9).

## Build and run

Bazel through the repo convention:

```bash
systemd-run --user --scope --collect --unit=b-pureperf -p MemoryMin=10G \
  bash -c 'cd /home/mgt/projects/libultrahdr-pureperf && \
    bazel build //bench/purejpeg:purejpeg_perf \
                //bench/purejpeg:purejpeg_perf_dev --jobs=1'
```

Run the benchmark (C harness compile is inside the script):

```bash
SKIP_BUILD=1 ./bench/purejpeg/run.sh /home/mgt/.hermes/cache/scratch/purejpeg_raw.txt
```

Standalone C compile:

```bash
gcc -O3 -Wall -Wextra -I third_party/jpeg/include \
  bench/purejpeg/bench.c shim/codec.c \
  -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lm -o bench_c
```

The micro-kernel lines imported from the library are:
`jpegdct::fdct`, `jpegislow::idct_islow`, `jpeggrayenc::quantize_safe`,
`jpeggrayenc::huff_put`, `jpegcolor::rgb_to_ycbcr`, `jpegcolor::ycbcr_to_rgb`,
`jpegcolor::level_shift`, `jpegbits::huff_encode_symbol`, `jpegbits::put_bits`.
They are timed with varying inputs in tight loops; use them as attribution
estimates, not exact in-codec cycle shares (inlining differs between call sites
and build levels).

## Results (2026-12-20, 15 interleaved rounds, `taskset -c 5`)

Host: 12 vCPU x86-64 ("Genuine Intel(R) 0000"), kernel 6.8.0-155-generic;
load average ~6-12 during the run because sibling worktrees were compiling, so
medians are inflated relative to clean-host runs; min-of-15 is the stablest
estimate and median shows typical contention.

| Kernel | Build/path | min ns/px | median ns/px | median ms/image |
|---|---|---:|---:|---:|
| dec_gray_pure | Rattle O3 whole-program | 8.831 | 10.205 | 2.675 |
| dec_gray_pure | Rattle dev | 18.219 | 26.485 | 6.943 |
| dec_gray_shim | Rattle O3 -> C shim | 1.285 | 1.415 | 0.371 |
| dec_gray_shim | Rattle dev -> C shim | 1.317 | 1.441 | 0.378 |
| dec_gray_shimc | C -> C shim direct | 1.308 | 1.491 | 0.391 |
| dec_gray_libjpeg | C -> libjpeg direct | 1.299 | 1.446 | 0.379 |
| dec_color_pure | Rattle O3 whole-program | 29.104 | 32.454 | 8.508 |
| dec_color_pure | Rattle dev | 68.567 | 95.795 | 25.112 |
| dec_color_shim | Rattle O3 -> C shim | 2.345 | 2.572 | 0.674 |
| dec_color_shim | Rattle dev -> C shim | 2.360 | 2.620 | 0.687 |
| dec_color_shimc | C -> C shim direct | 2.378 | 2.652 | 0.695 |
| dec_color_libjpeg | C -> libjpeg direct | 2.325 | 2.630 | 0.690 |
| enc_gray_pure | Rattle O3 whole-program | 32.995 | 36.139 | 9.474 |
| enc_gray_pure | Rattle dev | 50.059 | 88.648 | 23.238 |
| enc_gray_shim | Rattle O3 -> C shim | 1.627 | 1.751 | 0.459 |
| enc_gray_shim | Rattle dev -> C shim | 1.606 | 1.756 | 0.460 |
| enc_gray_shimc | C -> C shim direct | 1.634 | 1.769 | 0.464 |
| enc_gray_libjpeg | C -> libjpeg direct | 1.683 | 1.842 | 0.483 |
| enc_color_pure | Rattle O3 whole-program | 125.572 | 138.614 | 36.337 |
| enc_color_pure | Rattle dev | 197.320 | 306.861 | 80.442 |
| enc_color_shim | Rattle O3 -> C shim | 2.131 | 2.276 | 0.597 |
| enc_color_shim | Rattle dev -> C shim | 2.084 | 2.333 | 0.612 |
| enc_color_shimc | C -> C shim direct | 2.223 | 2.373 | 0.622 |
| enc_color_libjpeg | C -> libjpeg direct | 2.250 | 2.446 | 0.641 |

O3 whole-program buys about 2.2-3.0x over the dev build on all four kernels.
Rattle calls into the shim match the C -> shim direct numbers within run
noise, and the shim adds little over direct libjpeg except on gray decode
(~0.04 ns/px here; setjmp/calloc overhead is small at this image size).

Ratios (median, O3 pure vs shim): dec_gray ~7.2x, dec_color ~12.6x,
enc_gray ~20.6x, enc_color ~60.9x (and ~18x per encoded block after the
4:4:4/4:2:0 block-count difference: pure 12288 blocks vs shim 6144).

Component micro-kernels (O3 / dev median ns per call):

| Primitive | O3 ns/call | dev ns/call | O3 derived ns/px |
|---|---:|---:|---:|
| fdct (per 8x8 block) | 1631.44 | 978.23 | 25.491 |
| idct_islow (per 8x8 block) | 218.92 | 258.75 | 3.421 |
| quantize_safe (per coeff) | 1.94 | 5.14 | 1.936 |
| rgb_to_ycbcr (per pixel) | 5.12 | 12.94 | 5.115 |
| ycbcr_to_rgb (per pixel) | 4.49 | 10.94 | 4.487 |

Derived ns/px assumes 4096 blocks / 262144 calls for gray scale and 1 call/px
for the per-pixel helpers.  Interpretation:

- Gray encode (36.1 ns/px O3): `fdct` at 25.5 ns/px accounts for ~70%; quantize
  ~1.9 ns/px (~5%); the remaining ~25% is block sampling, Huffman bit emission
  and Vec growth/copies.
- Color encode (138.6 ns/px O3): 12288 blocks x 1631 ns = ~20.0 ms (~55%);
  quantize (3 per pixel) ~5.8 ns/px (~4%); rgb_to_ycbcr ~5.1 ns/px (~4%);
  remaining ~37% is RGB sampling/YCbCr packing, block scan and Huffman
  emission.
- Gray decode (10.2 ns/px O3): `idct_islow` 3.4 ns/px (~33%); the rest is
  Huffman decode, AC coefficient assembly and pixel writes (plus input-scanned
  header parsing).
- Color 4:2:0 decode (32.5 ns/px O3): 6144 blocks x 218.9 ns = 5.1 ns/px
  (~16%), ycbcr_to_rgb 4.5 ns/px (~14%), leaving ~70% in Huffman decode,
  chroma upsampling and RGBA output assembly.

`fdct` is the standout hotspot: a scalar 8x8 block taking ~1.6 us under O3
(and oddly faster in the isolated dev micro-loop, 978 ns; the full encoder is
still 2.2-2.6x faster under O3 because quantize/color helpers improve much
more).  The implementation is an unrolled 128-call tree of row/column helper
functions (`fdct_row_f`/`fdct_col_f`) each doing canonicalized
`mul_f32`/`add_f32` MaybeNan arithmetic, so call/bounds/canonicalization
overhead dominates.  Decode's `idct_islow` is ~7x cheaper per block than fdct,
so decode is closer to libjpeg than encode; still 7-13x slower overall because
of remaining per-block Huffman/loop overhead.

Caveats: pure decode/encode include their output `Vec` allocation, whereas
the shim writes into a caller-reused buffer (for encode the shim also mallocs
and memcpys); direct libjpeg encode uses `jpeg_mem_dest` malloc/free.  No full
pure end-to-end pipeline exists in this worktree (`purerun` is not present and
`decrun`/`encrun` still call the libjpeg shim), so no end-to-end number is
claimed here.  No optimization was attempted and no `src/`/`specs/`/`proofs/`
files were changed; `bazel build //:uhdr --jobs=1` was re-run green.

## Results after `jpegifdct` wiring (2026-12-20, 15 interleaved rounds, `taskset -c 5`)

The pure encoders now use `jpegifdct::fdct_islow` (libjpeg-turbo JDCT_ISLOW
integer FDCT + `q << 3` quantization) instead of binary32 `jpegdct::fdct`.
Same fixtures/builds/runner; medians (min in parentheses) in ns/px:

| Kernel | Before O3 | After O3 | Before dev | After dev |
|---|---:|---:|---:|---:|
| enc_gray_pure | 36.139 (32.995) | **9.669** (9.611) | 88.648 (50.059) | 32.787 (32.433) |
| enc_color_pure | 138.614 (125.572) | **53.219** (52.989) | 306.861 (197.320) | 141.134 (140.184) |
| dec_gray_pure | 10.205 (8.831) | 8.892 (8.770) | 26.485 (18.219) | 18.271 (18.037) |
| dec_color_pure | 32.454 (29.104) | 28.928 (28.597) | 95.795 (68.567) | 69.009 (67.255) |

The decode deltas are host-load noise from the rerun (decoder unchanged).
O3 encode gains: gray ~3.7x, color 4:4:4 ~2.6x. The component micro table now
includes `ifdct_islow` (same 20000-call varying-input loop as `fdct`):

| Primitive | O3 ns/call | dev ns/call | O3 derived ns/px |
|---|---:|---:|---:|
| `jpegdct::fdct` (old binary32) | 1477.82 (min 1467.74) | 870.62 (814.48) | 23.091 |
| **`jpegifdct::fdct_islow`** | **90.17** (87.26) | 120.94 (119.61) | 1.409 |
| `jpegislow::idct_islow` | 200.53 (200.09) | 233.34 (232.59) | 3.133 |
| `quantize_safe` (old float helper) | 1.77 | 4.72 | 1.769 |
| `rgb_to_ycbcr` | 4.70 | 12.00 | 4.698 |
| `ycbcr_to_rgb` | 4.09 | 10.94 | 4.085 |

`fdct_islow` is ~16x faster per 8x8 block than the old `fdct` under O3 and is
now ~15% of gray encode instead of ~70%; the remaining pure-encode gap to
libjpeg (~6x gray) is sampling/entropy/Vec overhead. Output consistency:
`verify/jpegifdct` checks the compiled jfdctint.c pat8 vector (0 diff), decodes
pure encoder output through the libjpeg shim (valid dims/bytes), and compares
encoder bytes: gray and 4:4:4 color output are now byte-identical to
libjpeg-turbo 2.1.5 (`jpeg_encode_gray` / `jpeg_encode_ycbcr444`) on the 64x48
q90 fixture (2551/2551 and 5862/5862 bytes, pixel decode 0 diff). 4:2:0 output
is valid/decodable but not byte-identical (3305 vs 3310 bytes): libjpeg's RGBA
input conversion and fancy h2v2 chroma downsample differ from the pure
encoder's binary32 YCbCr + box 2x2 rounding path.

## Peripheral-kernel optimization pass (branch `optenc`)

Before/after on the same 512x512 synthetic fixtures, q90, `taskset -c 5`;
before was 5 interleaved rounds and after 10 rounds.  The unchanged `fdct`
micro stays at ~1.475 us O3 in both runs, so the comparison is not skewed by
host load.  All pure-encoder fixture hashes in `verify/jpeggrayenc` and
`verify/jpegcolorenc` (gray 8x8/17x13; color 4:4:4 8x8/17x13/23x11 and 4:2:0
8x8/17x13/23x11/5x3/1x1) are byte-identical before/after.

| Kernel | before min / med | after min / med | change |
|---|---:|---:|---:|
| enc_gray_pure O3 (ns/px) | 32.72 / 32.86 | 29.17 / 29.27 | -10.8% |
| enc_gray_pure dev | 51.26 / 83.17 | 31.69 / 32.38 | -38% / -61% |
| enc_color_pure O3 (ns/px) | 124.64 / 124.81 | 111.86 / 112.30 | -10.0% |
| enc_color_pure dev | 283.73 / 284.13 | 141.92 / 143.22 | -50% |
| huff_encode_symbol O3 (ns/call) | 24.11 / 24.11 | 1.06 / 1.06 | 22.7x |
| huff_put O3 (ns/call) | 49.24 / 49.24 | 11.84 / 11.93 | 4.1x |
| put_bits O3 (ns/call) | 6.84 / 6.84 | 1.62 / 1.65 | 4.2x |
| level_shift O3 (ns/call) | 0.69 / 0.69 | 0.65 / 0.65 | ~6% |
| rgb_to_ycbcr O3 / dev | 4.69 / 11.86 | 4.69 / 10.80 | O3 same, dev -9% |
| quantize_safe O3 / dev | 1.76 / 4.71 | 1.76 / 4.52 | O3 same, dev -4% |

What changed (all proved against the existing exact specs; `fdct` untouched):
`jpegbits::put_bits` is now an iterative `while` loop with `put_bit` inlined
(loop invariant `bwPutBits` equality + length bound); canonical Huffman encode
uses a flat 256-entry lookup (`lut_code/lut_len/lut_has` built by
`build_lookup_loop`, guarded by a `HuffTable` ghost invariant tying it to
`huffEncodeSymbol`) instead of a per-symbol linear scan.  Small color/entropy
helpers gained `#[inline(always)]` (`level_shift`, `clamp_round_mn`,
`rgb_to_ycbcr`, `ycbcr_to_rgb`, `quantize_coeff`, `quantize_safe`, `huff_put`,
`emit_value`, gray slice/block accessors); the O3 whole-program build already
inlined them, while dev builds benefit substantially.  No extra MaybeNan
removal was attempted because the finite arithmetic is already lowered to
plain scalar SSE operations under O3 (micro numbers unchanged).

## Counted-loop FDCT vectorization (branch `vecfdct`)

`jpegifdct::fdct_islow` now runs the row pass as a counted `for y in 0..8`
loop (`fwd_rows`) and the column pass as a counted `for u in 0..8` loop
(`fwd_cols`), with loop invariants and init/preserved/returns proofs in
`proofs/Invariants.antt` and `proofs/JpegIfdct.antt`; the exact
`fwdTmpListF` / `fwdColsFromTmpF` / `ifdctF` relation and all fixed fixtures
are unchanged.  The 64-bit wrapping helpers and `fwd_kernel` are now
`#[inline(always)]`.

Before/after on the same 512x512 q90 synthetic fixtures, two O3
whole-program binaries (baseline `60967ca` vs candidate), 15 interleaved
rounds each with alternating order, pinned with `taskset -c 5` (host load
average ~5-6 during the runs; medians in ns):

| Kernel | Before min / med | After min / med | Change (med) |
|---|---:|---:|---:|
| `fdct_islow` micro (ns/block) | 72.87 / 73.19 | 73.34 / 74.90 | +2.3% |
| `enc_gray_pure` O3 (ns/px) | 3.317 / 3.350 | 3.255 / 3.289 | -1.8% |
| `enc_color_pure` O3 (ns/px) | 12.803 / 12.863 | 12.897 / 13.017 | +1.2% |
| `enc_color420_pure` O3 (ns/px) | 8.026 / 8.114 | 8.083 / 8.122 | +0.1% |

Disassembly of the O3 binary (`objdump -d`): `fwd_cols` is a 580-insn
function with 231 `ymm` instructions (vector `vpaddq`/`vpsubq`/`vpsrlq`/
`vpsllq`/`vpmuludq`, `vinserti128`, 8 branches); `fdct_islow` is 786 insns
with 25 `ymm` (array zero-fills) and calls `fwd_cols`.  The row pass loop
strides 64 bytes per turn, outside the loop vectorizer's 1/2/4/8-byte
address scales, so it stays scalar (fully unrolled); only the column pass
gets lanes.  `fwd_cols` is `#[inline(never)]` so its input is a far slice
pointer instead of the inlined caller's local array (a local array load
makes the vectorizer decline).  Honest caveat: the net effect is within
host-noise / ~1-2%: AVX2 lacks a native 64-bit multiply (lanes are built
from three 32-bit products) and the non-inlined call copies the 512-byte
`tmp` block, offsetting most of the vectorized column pass.  Bit-exactness
is unchanged: `verify/jpegifdct` reports 0 C-vector diff, gray 2551/2551 and
4:4:4 5862/5862 bytes identical to libjpeg-turbo, 4:2:0 unchanged; all
`verify/jpeggrayenc` / `verify/jpegcolorenc` fixture hashes are unchanged.

## Entropy bit-writer pass (branch `vecbitwrite`)

Before/after on the same 512x512 synthetic fixtures, q90, Rattle O3
whole-program, 15 interleaved pinned-core (`taskset -c 5`) rounds from
baseline HEAD `60967ca` vs this branch:

| Kernel | before min / med (ns/px) | after min / med (ns/px) | median change |
|---|---:|---:|---:|
| enc_gray_pure | 3.314 / 3.319 | **3.090 / 3.105** | **-6.5%** (1.069x) |
| enc_color_pure (4:4:4) | 12.759 / 12.846 | **12.407 / 12.444** | **-3.1%** (1.032x) |
| enc_color420_pure (4:2:0) | 8.036 / 8.072 | **7.821 / 7.866** | **-2.6%** (1.026x) |

All 15 fixture hash/length lines in `verify/jpeggrayenc` (gray 8x8/17x13) and
`verify/jpegcolorenc` (color 4:4:4 8x8/17x13/23x11 and 4:2:0
8x8/17x13/23x11/5x3/1x1/32x32/33x17, plus guards and SIMD exhaustive check)
are byte-identical before/after.  `bazel run //:uhdr.dev` and
`bazel build //:uhdr` are green (full verdict); existing `proofs/JpegFast.antt`
spec-equality lemmas still match the same `putFastF` byte model, and loop
invariants for the new loops are in `proofs/Invariants.antt`.

What changed (bit-writer/entropy helpers only; sampling, quant loops, FDCT and
SIMD kernels untouched):
- `jpegcolorenc::put_bits_fast` emits up to four bytes with unrolled forward
  branches (direct shifts from `total`, mask table `k_bit_mask64`) instead of
  a per-byte while loop; `CombHuff` stores one sentinel `fast_len[s]` (valid
  total in 1..32, else 33) plus pre-masked `shifted[s]`, replacing the old
  `meta` flag/length checks.  `value_bits_fast` looks up precomputed
  `k_cat_mask[cat]` instead of shifting/dividing per coefficient.
- AC scan (`ac_run_terms_fast`) batches bits into a 64-bit accumulator
  (`put_symbol_acc`/`flush_acc`): the fast case masks the symbol once, flushes
  only enough high bytes to keep the shift within 64 bits, and flushes complete
  bytes in batches with exact 0xFF stuffing; `put_symbol_bits_slow` is
  `#[inline(never)]` so the hot loop stays small and inlined into
  `encode_block_blk`.
- Gray writer: `gray_put_bits` uses unrolled byte emission and a shift/or
  accumulator; `GrayComb` (`build_gray_comb`) precomputes `fast_len` and
  pre-masked `shifted` per symbol for `put_symbol_gray_fast`, whose cold
  fallback `put_symbol_gray_slow` is out of line; `ac_run_terms`, `encode_block`
  and the scan rows use `GrayComb`.

Remaining hotspots (same harness, temporary AC-skip attribution run, not part
of the 15-round table): gray AC quantization+entropy still costs about
1.3-1.5 ns/px (dominant piece is the per-coefficient `div` in
`quantize_islow_fast`, deliberately untouched as a quant-loop task); color
4:4:4 AC symbol emission still costs ~2.2 ns/px (~18% of encode) after the
accumulator pass, color 4:2:0 ~1.5 ns/px; `fdct_islow` remains ~73 ns/block
(~1.1 ns/px gray, ~3.4 ns/px color 4:4:4) and RGB->YCbCr/block fill is the
other major color cost.  Output Vec is still pre-sized by the existing
estimates (no reallocation on these fixtures); per-byte `Vec` pushes remain in
the batched flush loops, the main residual bit-writer cost.

## Encoder entropy/quantisation residual pass (encarr4)

Scope: `src/jpeggrayenc.rt` quantiser and entropy paths, `src/jpegcolorenc.rt`
AC/flush/edge paths, with proofs in `proofs/JpegFast.antt`,
`proofs/JpegGrayEnc.antt`, and `specs/JpegGrayEnc.antt`.

15 interleaved pinned-core (core 5) O3 rounds, baseline `bfce08a` binary vs
final candidate binary, same `purejpeg_perf` fixture (ns/px min / median):

| Kernel | before min / med | after min / med | median change |
|---|---:|---:|---:|
| enc_gray_pure | 3.007 / 3.027 | **3.002 / 3.012** | **-0.5%** |
| enc_color_pure (4:4:4) | 12.468 / 12.539 | 12.546 / 12.602 | unchanged code (+layout/measurement) |
| enc_color420_pure (4:2:0) | 7.803 / 7.841 | **7.774 / 7.821** | **-0.3%** |

All 15 fixture hash/length lines in `verify/jpeggrayenc` and
`verify/jpegcolorenc` are byte-identical to the baseline; `bazel run
//:uhdr.dev` and `bazel build //:uhdr` (full verdict) are green.

What changed:
- Gray `quantize_islow_fast` now uses the exact reciprocal multiplier table
  `k_quant_magic` (`quantMagicF q = ceil(2^32/(8q))`) with the one-step
  `z0*8q > sum` correction instead of an integer `div`; the runtime clamp was
  removed and the i16 cast range is proved from `quant_recipidexact` /
  `quant_recip_z_lt` in `proofs/JpegGrayEnc.antt` (`cast-result` and
  `returns` goals), with supporting lemmas in `proofs/JpegFast.antt`.

What was measured and deliberately reverted (all regressed in this harness):
- Color packed `CombHuff` entries (u32/u64 shift extraction) + unified DC
  accumulator: +2-4% because the two-array `fast_len`/`shifted` loads issue in
  parallel and the packed shifts lengthen the hot dependency chain.
- Batched `extend_from_bytes` flushes and 8-byte register byte combiner:
  +1-14%; per-byte inline `Vec::push` is cheaper than copying via a temporary
  buffer, and the combiner branch costs more than the pushes saved.
- Branchless AC emit using a no-op table index (executes symbol path for all
  63 coefficients) or direct duplicated emit sites / cold ERL-EOB call sites:
  +6-48%; single merged call site with `if emit` gives the best code layout.
- Per-block zigzag-ordered quantised array (scatter writes in the quant vector
  loop) and direct `k_zigzag_nat` access: slowed ~18% / neutral; the four-lane
  contiguous quant loop is essential.
- Color/gray edge-fill nesting/clamped helpers: grow or alter the inlined
  `encode_mcu_color` / `sample_block` register allocation, regressing 2% and
  15% respectively even when the edge branch is never taken; edge paths remain
  baseline scalar.

Remaining hotspots: color 4:4:4 AC symbol emission (temporary AC-skip
attribution ~2.6 ns/px; per-nonzero-symbol loop ~40 instructions/block
dominates), gray AC quant+entropy (~1.3-1.5 ns/px), `fdct_islow` ~73 ns/block,
and per-byte Vec pushes in the baseline flush loops (measured only ~0.03
ns/px directly, not the main bottleneck).  The gray reciprocal change only
trims ~0.5%; further gains need algorithmic AC sparsity work or keeping more
state in registers, which previous experiments show must not disturb the
inlined hot-loop layout.

## Master `b5fbaea` kernel refresh after encfast3/4 + decfast3/4 + applyrem (2026-12-20)

15 interleaved pinned-core (core 5) rounds of O3/dev/C-shim/direct-libjpeg on
the same fixed 512x512 q90 fill fixture, clean-ish host load ~2-3
(`purejpeg_raw_bench4_clean.txt`; see `notes/perf-plan.md` §18 for the full
report).  O3 whole-program `ns/px` min / med (med ms/image):

| Kernel | Prior master | §18 min / med | med ms | Change (med) | vs libjpeg med |
|---|---:|---:|---:|---:|---:|
| `dec_gray_pure` | 3.400 | 3.313 / **3.394** | 0.890 | flat (-0.2%) | 2.64x slower (1.285) |
| `dec_color_pure` | 4.095 (5.771 pre-decfast) | 2.681 / **2.717** | 0.712 | -33.7% (2.12x vs pre-wave) | **1.17x slower** (2.317) |
| `enc_gray_pure` | 3.633 | 3.481 / **3.536** | 0.927 | -2.7% (flat) | 2.14x slower (1.649) |
| `enc_color_pure` (444) | 9.329 | 5.152 / **5.246** | 1.375 | **-43.8% (1.78x)** | 2.37x slower (2.212) |
| `enc_color420_pure` | 5.373 | 3.064 / **3.128** | 0.820 | **-41.8% (1.72x)** | 1.41x slower (2.212) |

Prior master values are the latest documented on master before this refresh
(encoders: `notes/colenc-opt2-report.md` after; decoders: `notes/dec420-pass4-report.md`
baseline 4.095, wave start 5.771 in `notes/dec420-pass2-report.md`).
C-shim med: dec_gray 1.294, dec_color 2.358, enc_gray 1.584, enc_color 2.148
(includes 4:2:0 for enc_color; pure `enc_color420_pure` 1.45x slower than shim
colour).  Dev med: 6.801 / 6.598 / 8.328 / 10.330 / 6.258 (O3 is 1.97-2.43x
faster).  All kernel checks are unchanged from earlier raw: `dec_gray`
chk=1260, `dec_color` chk=2615, `enc_gray`/`enc_color`/`enc_color420` chk=2360,
warm_len/len_sum identical (pure enc_gray 80586/402930, enc_color
206127/1030635, enc_color420 105748/528740; dec_gray 262144/1310720,
dec_color 1048576/5242880), all shim/C lines `bad=0`, fixtures
`gray_bytes=66762 color_bytes=86478`.  The older tables above are historical
baselines; `last_run_summary.txt` now holds the clean §18 summary.

## Fixture reconciliation and 128-bit AC bit writer (2026-12-21)

Clean 15 interleaved pinned-core (core 9, host load ~12 decaying, no heavy
sibling rattle compile during the measured session) before/after on the same
harness (`encpipe_final_jpeg_raw.txt`; before = base HEAD `8decc5a`, after =
128-bit pending-bit AC writer in `jpegcolorenc`), O3 whole-program ns/px:

| Kernel | Before min / med | After min / med | After med ms | Change (med) |
|---|---:|---:|---:|---:|
| `enc_color420_pure` (fill) | 2.373 / 2.414 | 2.415 / 2.445 | 0.641 | +1.3% |
| `enc_color420_pure_grad` (gradient) | 7.918 / 7.949 | **5.514 / 5.549** | 1.455 | **-30.2% (1.432x)** |
| `enc_color_pure` (444 fill) | 4.101 / 4.154 | 4.179 / 4.222 | 1.107 | +1.6% |
| `enc_color_pure_grad` (444 gradient) | 14.638 / 14.705 | **10.150 / 10.211** | 2.677 | **-30.6% (1.440x)** |
| `enc_color_shim` (fill control) | 2.056 / 2.072 | 2.057 / 2.070 | 0.543 | flat |
| `dec_color_pure` (control) | 2.370 / 2.382 | 2.368 / 2.390 | 0.626 | flat |
| `dec_gray_pure` (control) | 3.352 / 3.419 | 3.330 / 3.399 | 0.891 | flat |
| `enc_gray_pure` (control) | 3.493 / 3.587 | 3.508 / 3.604 | 0.945 | flat |

The gradient kernel matches the pipeline component: before 2.084 ms vs
pipeline `enc_color_pure420` 2.115 ms (1.015x), after 1.455 ms vs 1.479 ms
(1.016x); fill kernel matches pipeline fill COMP 0.633 vs 0.640 ms before and
0.641 vs 0.648 ms after.  This resolves the old §18 gap (pipeline gradient
2.768 ms vs standalone fill 0.820 ms): it was fixture selectivity — gradient
blocks have ~43 nonzero quantized AC coefficients vs ~7 for fill (streams
208931 B vs 105748 B), so bit emission dominates dense blocks (temporary
skip-AC attribution before the change: gradient colour420 17.50 -> 5.47 ns/px
loaded, ~69% bit emission; fill only 7.02 -> 5.12).  The new writer packs
symbols into a 128-bit two-word pending accumulator and emits the top 8 bytes
at once through `flush_acc` when >=64 bits accumulate, keeping `nacc <= 63`
between symbols; fast symbol path/slow fallback semantics and every output
byte are unchanged (all fixture hashes below identical, `warm_len`/`len_sum`/
`chk`/fixture checks unchanged).  Sparse fill kernels show a small +1.3-1.6%
layout trade-off.  Since the collapse is in `ac_run_terms_bits`'s bit packing,
the residual gradient colour cost is the per-symbol lookup chain
(`zigzag_nat` -> `qcz` -> `k_ac_info` -> `fast_len/shifted`) plus fixed
FDCT/quant/fill.  `verify/jpegcolorenc` all 4:4:4/4:2:0 hashes unchanged and
`simd_rgb_exhaustive_2p24_bad=0`; `verify/purerun` exact 1024/884; `bazel build
//:uhdr` theorem+typing green (300.5 s), no proof/axiom edits.

## Final reproducible refresh on master `ab9b73f` (branch `bench5`, 2026-12-21)

15 interleaved pinned-core (core 5) rounds of O3 whole-program, dev, C shim
and direct libjpeg (512x512 q90 fill fixture; gradient kernels use the matched
pipeline gradient fixture).  `run.sh` now sets `ulimit -s unlimited` so the
dev build's recursive 512x512 gradient decode does not SIGTRAP; O3 is
unaffected.  Host load ~7 during this run; raw
`/home/mgt/.hermes/cache/scratch/bench5/purejpeg_raw.txt`, full discussion
`notes/perf-plan.md` §22.  O3 ns/px min / med (med ms/img):

| Kernel | min / med ns/px | med ms | vs §18/§19 | vs libjpeg/shim med |
|---|---:|---:|---:|---:|
| `dec_gray_pure` | 3.303 / **3.352** | 0.879 | -1.2% (flat control) | 2.59x slower than libjpeg 1.292 (shimc 1.310) |
| `dec_color_pure` (420 fill) | 2.175 / **2.190** | 0.574 | **-19.4%** vs §18 2.717 | **0.945x libjpeg** 2.318 (shimc 2.366) — faster |
| `dec_color_pure_fill` (dense) | 2.308 / **2.325** | 0.609 | — | 1.003x libjpeg 2.318 (parity) |
| `dec_color_pure_grad` (420 gradient) | 7.471 / **7.496** | 1.965 | matches pipeline 7.738 | 1.072x shim grad 6.994 |
| `dec_color_pure_grad_lj` | 7.468 / **7.500** | 1.966 | libjpeg fixture, same pure decoder | — |
| `enc_gray_pure` | 3.475 / **3.564** | 0.934 | +0.8% vs §18 3.536 (flat) | 2.26x slower than libjpeg 1.636 (shim 1.575) |
| `enc_color_pure` (444 fill) | 4.129 / **4.171** | 1.093 | **-20.5%** vs §18 5.246 | 1.99x slower than libjpeg 2.147 (shim 2.076) |
| `enc_color420_pure` (fill) | 2.408 / **2.426** | 0.636 | **-22.4%** vs §18 3.128 | 1.13x slower than libjpeg 2.147 (shim 2.076) |
| `enc_color_pure_grad` (444) | 9.245 / **9.283** | 2.433 | -9.1% vs §19 10.211 | matches pipeline 9.283 |
| `enc_color420_pure_grad` | 5.306 / **5.312** | 1.392 | -4.3% vs §19 5.549 | matches pipeline 5.341 |

Dev med ns/px: `dec_color_pure` 5.683 (1.490 ms), `enc_color_pure` 7.540
(1.977 ms), `enc_color420_pure` 4.443 (1.165 ms) — O3 2.59x/1.81x/1.83x
faster.  C controls: `dec_color_shimc` 2.366, `dec_color_libjpeg` 2.318,
`enc_color_shimc` 2.097, `enc_color_libjpeg` 2.147.  Micro O3 med ns/call:
`fdct` 1478.07, `ifdct_islow` 70.96, `idct_islow` 279.66, `quantize_safe`
1.79, `rgb_to_ycbcr` 4.70, `ycbcr_to_rgb` 4.08, `huff_encode_symbol` 1.06,
`huff_decode_fast` 5.21, `huff_decode_slow` 7.51, `huff_put` 4.42, `put_bits`
1.79, `level_shift` 0.65.

Checksums/lengths unchanged across all 15 rounds and identical to
`purejpeg_raw_bench4_clean.txt` on all common lines: `dec_gray` chk=1260,
`dec_color` chk=2615, `dec_color_pure_grad` chk=2200,
`dec_color_pure_grad_lj`/`dec_color_shim_grad` chk=2205, fill encoders
chk=2360 with warm_len/len_sum unchanged (gray 80586/402930, 444
206127/1030635, 420 105748/528740), gradient encoders chk=2360
(397042/1985210 and 208931/1044655), all shim/C `bad=0`, fixtures
`gray_bytes=66762 color_bytes=86478`.  Exact rows: `last_run_summary.txt`.

## Final reproducible refresh on master `4717a8b` (branch `benchfinal`, 2026-12-21)

15 interleaved pinned-core (core 5) rounds of O3/dev/C-shim/direct-libjpeg
on the 512x512 q90 fill fixture plus matched gradient kernels.  Host load
~14 (sibling work); raw
`/home/mgt/.hermes/cache/scratch/benchfinal/purejpeg_raw.txt`, full
discussion `notes/perf-plan.md` §23.  O3 ns/px min / med (med ms/img):

| Kernel | min / med ns/px | med ms | vs §22 / comparator |
|---|---:|---:|---|
| `dec_gray_pure` | 3.529 / **3.664** | 0.960 | +9.3% (control drift); 2.61x slower libjpeg 1.403 (shimc 1.437) |
| `dec_color_pure` (420 fill) | 2.181 / **2.330** | 0.611 | +6.4%; **0.933x libjpeg** 2.497 (shimc 2.537) — faster |
| `dec_color_pure_fill` (dense) | 2.349 / **2.498** | 0.654 | 1.000x libjpeg 2.497 parity (shim 2.517) |
| `dec_color_pure_grad` (420 gradient) | 8.054 / **8.212** | 2.153 | 1.108x shim grad 7.413 |
| `dec_color_pure_grad_lj` | 7.976 / **8.113** | 2.127 | libjpeg fixture, same decoder |
| `enc_gray_pure` | 3.065 / **3.260** | 0.854 | -8.5%; 1.80x slower libjpeg 1.815 (shim 1.698) |
| `enc_color_pure` (444 fill) | 4.099 / **4.361** | 1.143 | +4.6%; 1.82x slower libjpeg 2.394 (shim 2.254) |
| `enc_color420_pure` (fill) | 2.460 / **2.573** | 0.675 | +6.1%; 1.075x slower libjpeg 2.394 (shim 2.254) |
| `enc_color_pure_grad` (444) | 9.280 / **9.860** | 2.585 | 1.07x pipeline colour 9.183 |
| `enc_color420_pure_grad` | 5.152 / **5.355** | 1.404 | 1.06x pipeline colour 5.030 |

Dev med ns/px: `dec_color_pure` 8.907 (2.335 ms), `enc_color_pure` 7.812
(2.048 ms), `enc_color420_pure` 4.656 (1.221 ms); O3 3.82x/1.79x/1.81x
faster.  C controls rose with load: `dec_color_shimc` 2.537,
`dec_color_libjpeg` 2.497, `enc_color_shimc` 2.356, `enc_color_libjpeg` 2.394,
`enc_gray_shimc` 1.733, `enc_gray_libjpeg` 1.815, `dec_gray_shimc` 1.437,
`dec_gray_libjpeg` 1.403.  Micro O3 med ns/call: `fdct` 1574.39,
`ifdct_islow` 74.17, `idct_islow` 296.53, `quantize_safe` 1.90,
`rgb_to_ycbcr` 4.99, `ycbcr_to_rgb` 4.33, `huff_encode_symbol` 1.12,
`huff_decode_fast` 5.52, `huff_decode_slow` 7.99, `huff_put` 4.73,
`put_bits` 1.90, `level_shift` 0.69.

All 63 raw keys have identical non-timing fields across 15 rounds and are
byte-identical to `bench5/purejpeg_raw.txt` (`dec_gray` chk=1260, `dec_color`
chk=2615, gradient dec chk=2200/2205, fill enc chk=2360 warm_len/len_sum
80586/402930, 206127/1030635, 105748/528740, gradient enc 397042/1985210 and
208931/1044655, all shim/C `bad=0`, fixtures `gray_bytes=66762
color_bytes=86478`).  Exact run rows: `last_run_summary.txt`.

## Final refresh on master `01831f4` (branch `benchlast`, 2026-12-21)

15 interleaved pinned-core (core 5) rounds of O3/dev/C-shim/direct-libjpeg on
the 512x512 q90 fill fixture plus matched gradient kernels.  Host load ~11.2
at end of run (sibling proof builds active); raw
`/home/mgt/.hermes/cache/scratch/benchmaster01831/purejpeg_raw.txt`, full
discussion `notes/perf-plan.md` §24.  O3 ns/px min / med (med ms/img):

| Kernel | min / med ns/px | med ms | vs §23 / comparator |
|---|---:|---:|---|
| `dec_gray_pure` | 3.320 / **3.404** | 0.892 | -7.1%; 2.63x slower libjpeg 1.293 (shimc 1.305) |
| `dec_color_pure` (420 fill) | 2.126 / **2.142** | 0.561 | -8.1%; **0.924x libjpeg** 2.318 (shimc 2.372) — faster |
| `dec_color_pure_fill` (dense) | 2.249 / **2.261** | 0.593 | 0.975x libjpeg 2.318 (shim 2.372) — slightly faster |
| `dec_color_pure_grad` (420 gradient) | 7.396 / **7.427** | 1.947 | 1.065x shim grad 6.974 |
| `dec_color_pure_grad_lj` | 7.419 / **7.436** | 1.949 | libjpeg fixture, same pure decoder |
| `enc_gray_pure` | 3.006 / **3.015** | 0.790 | -7.5%; 1.84x slower libjpeg 1.636 (shim 1.579) |
| `enc_color_pure` (444 fill) | 4.002 / **4.030** | 1.056 | -7.6%; 1.87x slower libjpeg 2.152 (shimc 2.099) |
| `enc_color420_pure` (fill) | 2.358 / **2.377** | 0.623 | -7.6%; 1.105x slower libjpeg 2.152 (shim 2.099) |
| `enc_color_pure_grad` (444) | 9.028 / **9.070** | 2.378 | 1.001x pipeline colour 9.064 |
| `enc_color420_pure_grad` | 4.953 / **4.970** | 1.298 | 0.996x pipeline colour 4.988 |

Dev med ns/px: `dec_color_pure` 5.663 (1.485 ms), `enc_color_pure` 7.094
(1.860 ms), `enc_color420_pure` 4.232 (1.109 ms); O3 2.64x/1.76x/1.78x faster.
C controls fell with load: `dec_color_shimc` 2.372, `dec_color_libjpeg` 2.318,
`enc_color_shimc` 2.099, `enc_color_libjpeg` 2.152, `enc_gray_shimc` 1.579,
`enc_gray_libjpeg` 1.636, `dec_gray_shimc` 1.305, `dec_gray_libjpeg` 1.293.
Micro O3 med ns/call: `fdct` 1477.30, `ifdct_islow` 71.68, `idct_islow`
280.22, `quantize_safe` 1.79, `rgb_to_ycbcr` 4.70,
`ycbcr_to_rgb` 4.08, `huff_encode_symbol` 1.06, `huff_decode_fast` 5.20,
`huff_decode_slow` 7.52, `huff_put` 4.42, `put_bits` 1.78, `level_shift` 0.65.

All raw key/tag records (65 including fixture rows) have identical non-timing
fields across 15 rounds and match both `bench5/purejpeg_raw.txt` and
`benchfinal/purejpeg_raw.txt` programmatically (0 diffs, 0 missing/extra,
`bad=0`; `dec_gray` chk=1260, `dec_color` chk=2615, gradient dec chk=2200/
2205, fill enc chk=2360, gradient enc chk=2360, fixtures `gray_bytes=66762
color_bytes=86478`, lengths/warm_len/len_sum unchanged).  Build green;
`//:uhdr` full theorem+typing verdict passed.  Exact run rows:
`last_run_summary.txt`.
