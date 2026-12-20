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

Latest measurement on master `b5fbaea` (2026-12-20, 15 interleaved pinned-core
rounds on a clean-ish host load ~2-3; includes #136/#138 encfast3/4, #135
decfast3, #141 decfast4, #130 applyrem, #132/#139 bake parity, #134 genopt2):
`enc_pure` (420 default) median 13.487 ns/px (min 13.416, 3.536 ms/img;
**1.400x faster** vs section 16's 18.884 ns/px, **2.51x faster than C++**
33.827 ns/px / 8.868 ms, still 1.70x slower than shim 7.917 ns/px / 2.075 ms);
`dec_pure` (420 default) median 20.167 ns/px (min 20.115, 5.287 ms/img;
**1.205x faster** vs section 16's 24.301 ns/px, **3.36x faster than C++**
67.826 ns/px / 17.780 ms, still 1.49x slower than shim 13.535 ns/px /
3.548 ms).  4:4:4 pure variants: `enc_pure_444` 22.573 (5.917 ms),
`dec_pure_444` 34.237 (8.975 ms).  Pure 420 stream 213046 B vs shim 212694 B,
pure 444 401157 B, C++ 399974 B.  All fixture checks (`bad=0`, `chk`,
lengths) match section 16 / `purepipeline_raw420.txt` exactly; component
breakdown medians: 420 encode colour 2.768 ms = 78.3% of pure encode,
prepare 0.627 ms, gray 0.046 ms, finalize 0.027 ms (444 colour 5.162 ms);
decode colour 3.621 ms = 68.5%, apply 1.646 ms = 31.1%, gray 0.046 ms (444
colour 7.308 ms).  Raw `purepipeline_raw_bench4_clean.txt`;
`verify/purerun` passes (420 2942/2983, 444 3123/3117, exact 1024/884,
guards_ok=true).  See `notes/perf-plan.md` section 18 for methodology,
before->after table, ratios, standalone kernel and bake numbers, and caveats;
sections 10/12/13/14/15/16 and earlier README values are historical baselines.
