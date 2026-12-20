# purepipeline: end-to-end pure JPEGR pipeline vs shim and C++

Unproved benchmark harness (separate Bazel package, `proved = False`; no
`src/`, `specs/` or `proofs/` changes) that times the full pure-Rattle JPEGR
drivers (`purerun`: `encode_jpegr_full_pure` / `decode_render_full_pure`)
against the libjpeg-shim drivers (`encrun` / `decrun`: `encode_jpegr_full` /
`decode_render_full`) on the same 512x512 synthetic SDR/HDR RGBA8888 gradient
inputs (s=8, q=90, realtime one-pass, XMP off, luminance on, base-cg on), plus
a C++ libultrahdr v2.0.2 baseline.

## Files

- `src/main.rt` - Rust-dialect Rattle benchmark binary (`purepipeline_perf`
  O3 whole-program).  One warmup + `ITERS=5`
  timed calls per `E2E` line (`enc_pure`, `enc_shim`, `dec_pure`, `dec_shim`)
  and per `COMP` line (component breakdown: `enc_prepare`, `enc_imggen`,
  `enc_color_pure`, `enc_gray_pure`, `enc_finalize`, `enc_color_shim`,
  `enc_gray_shim`, `dec_probe` (1000 calls), `dec_color_pure`, `dec_gray_pure`,
  `dec_apply`, `dec_color_shim`, `dec_gray_shim`).
- `bench.cpp` - C++ libultrahdr baseline (static `libuhdr.a` v2.0.2, g++ -O3):
  encodes the same gradient (HDR intent packed as 32bppRGBA1010102/HLG since
  the C++ API rejects RGBA8888 HDR intent) and decodes that stream with the
  decoder defaults (64bppRGBAHalfFloat/LINEAR/FLT_MAX boost).  Directional
  baseline only; input HDR packing, output format/transfer and decoder boost
  weighting differ from the Rattle driver.  Encoded stream size is close
  (C++ 399974 B vs pure 401157 B; both main JPEGs are 4:4:4, versus the
  shim/libjpeg 4:2:0 212694 B stream).
- `run.sh` - builds the O3 Rattle binary (unless `SKIP_BUILD=1`), g++s
  `bench.cpp`, runs the executables 15 times interleaved (rotating order)
  pinned with `taskset -c 5`, and prints min/median via Python `statistics`.
- `BUILD.bazel` - the unproved `rattle_binary` target (`cc_deps = []`).

## Build and run

```bash
systemd-run --user --scope --collect --unit=b-purerunbench -p MemoryMin=10G \
  bash -c 'cd /home/mgt/projects/libultrahdr-benchpure4 && \
    bazel build //bench/purepipeline:purepipeline_perf --jobs=1'
SKIP_BUILD=1 ./bench/purepipeline/run.sh /home/mgt/.hermes/cache/scratch/purepipeline_raw.txt
```

C++ baseline build (inside `run.sh`):

```bash
g++ -O3 -std=c++17 \
  -I /home/mgt/projects/libultrahdr -I third_party/jpeg/include \
  bench/purepipeline/bench.cpp /home/mgt/.hermes/cache/scratch/uhdr-build/libuhdr.a \
  -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lpthread -lm -o purepipeline_cpp
```

`UHDR_LIBDIR` can point at another local `libuhdr.a` build.  Pure and shim
encode use the same SDR/HDR input; each decode consumes the JPEGR produced by
that path (pure 4:4:4 primary + 64x64 gray gain map vs shim/libjpeg 4:2:0
primary + 64x64 gray gain map).  The requested O3 whole-program build is the
only Rattle build timed here; a dev-build scratch attempt succeeded for
encode/encode-components but trace-trapped (SIGTRAP) in 512x512 pure colour
decode (likely unoptimised recursion stack/table exhaustion), so dev numbers
are not reported.

Latest measurement on master `bfce08a` (2026-12-20, 15 interleaved pinned-core
rounds, includes #108 fused 8-lane apply and #109 batched 64-bit bit-writer):
`enc_pure` median 31.064 ns/px (8.143 ms/img; 1.10x faster vs section 14's
34.144 ns/px, **1.13x faster than C++** (35.187 ns/px), still 3.76x shim);
`dec_pure` median 38.077 ns/px (9.982 ms/img; 1.04x faster vs section 14's
39.736 ns/px, **1.84x faster than C++** (70.172 ns/px), still 2.14x shim).
See `notes/perf-plan.md` section 10 for the pre-optimization run, section 12
for the earlier after-wave run, section 13 for the linear apply path, section
14 for the preceding measurement, and section 15 for the current numbers,
component breakdown (pure colour encode 89.9% of pure encode, pure colour
decode 71.9% / apply 27.3% of pure decode) and caveats.

Latest measurement on `pure420` (master `fca1a79` + 420 default/see section
16; 15 interleaved pinned-core rounds, 512x512 s=8 q90): `enc_pure` (420
default) median 18.884 ns/px (4.950 ms/img; **1.77x faster than C++**,
2.37x shim); `dec_pure` (420 default) median 24.301 ns/px (6.370 ms/img;
**2.77x faster than C++**, 1.43x shim); `enc_pure_444` 30.760 (8.064 ms),
`dec_pure_444` 36.982 (9.695 ms); pure stream 213046 B vs shim 212694 B,
C++ 399974 B; pure-420 encode->decode byte-exact vs shim on verify fixtures.
