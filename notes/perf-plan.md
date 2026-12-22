# Native execution & performance baseline plan

Status date: 2026-12-19, branch `nativebench`, main crate HEAD `ce82964`.
No files under `src/`, `specs/`, or `proofs/` were changed. The benchmark lives in a separate
Bazel package `bench/` and is deliberately unproved; `//:uhdr` remains a proved library target.

## 0. What actually ran (short answer)

- Native execution is real and cheap to build: Rattle's backend emits an x86-64 Linux ELF
  directly (static-pie executable, no C/Rust transpile step). Both the direct compiler CLI
  (`/home/mgt/projects/rattle/rattle/build/rattle build --unproved ...`) and a separate Bazel
  `rattle_binary` target (`//bench:bench`, `proved = False`) built and ran.
- A benchmark harness for two representative hot functions now exists:
  `bench/src/main.rt` (Rattle, unproved binary) and `bench/cpp/{sample,apply}_bench.cpp` (C++
  baselines). It measures `pixloop::sample_rgba8888` over a 512x512 RGBA8888 buffer and
  `imapply::apply_gainmap_rgba8888` over a 512x512 base + 256x256 gain map.
- Real wall-clock numbers were recorded (section 5). Rattle O3 whole-program is ~1.7x slower than
  C++ on the bit-identical `sampleRgba8888` microbenchmark (3.60 vs 2.10 ns/px median); the scalar
  single-thread apply path is ~109 ns/px versus a C++ 4-thread LUT path at ~16 ns/px wall
  (~64 ns/px per-core equivalent; formats/threading differ, see caveats).
- `~/projects/libultrahdr` has no build tree and its CMake configure currently fails here because
  libjpeg (turbo) development headers are not installed. Existing prebuilt static artifacts from
  the `libultrahdr-rs` vendored v2.0.2 checkout (`libuhdr.a`, turbojpeg headers/`libjpeg.a`) were
  used for the C++ microbenchmarks; instructions for a local build are included below.

## 1. Rattle execution model: native code, entry point, tests

### 1.1 Compilation path

- Rattle source (`.rt`, or `.rs` in the Rust dialect) is elaborated to MIR and lowered by
  Rattle's own backend to x86-64 machine code and a Linux ELF executable. The binary is
  `static-pie linked`; code runs natively on the CPU (no interpreter, no generated C).
- Only x86-64 Linux is supported (`#![targets("x86_64-linux")]` in our library root). The default
  proof processor target is `x86-64-v3` (AVX2); `--processor` can select
  `x86-64-v4+vbmi2+vnni+vpopcntdq` for `asm fn` verdicts.
- Two compilation/verification modes (`rattle --help`, `docs/REFERENCE.md`):
  - `rattle build --unproved` / Bazel `proved = False`: compiles and links native code, skipping
    proofs. It prints `note: this build checks no proof, so no theorem covers it`. This is the
    right mode for a timing harness; it does **not** weaken the proved `//:uhdr` library build.
  - Proved build (`rattle verdict ...`, Bazel `proved = True`): AnTT checks the MIR against the
    contracts and the verdict compiles that verified MIR whole-program. `bazel build //:uhdr`
    stays in this mode.
- `rattle build` CLI (one process, no proofs) accepts source crates directly or already-built
  crates as `NAME=path/to/name.rti`; each crate is `NAME=ROOT[,DEPENDENCY]...`, dependencies
  must be listed before dependents, and the `--library-crates core,os,access,heap,global,alloc,std`
  list tells the compiler which crates are the standard library. It needs `--unproved` for
  `build`/`link`. `--threads N` controls compiler workers. `-O3` enables all optimization passes;
  `--whole-program` (requires `-O3`) optimizes all crates together; default is a dev build
  (fuel-budgeted specialization/inlining). `--baseline` selects the baseline generator.
- Already-built dependency artifact roles:
  - `.rti`: interface (signatures/types) that dependents type-check against; also the root passed
    as `NAME=.../name.rti`.
  - `.rtc`: codegen interface (type layouts) beside `.rti`.
  - `.rtb`: MIR bodies (used for O3/whole-program compilation).
  - `.rtg`: exports of generic and inline bodies (used by dev builds when linking).
  - `.rts`: dev object; `rattle build` default level reads `.rts` + `.rtg`.
  - `.rto`: baseline object (in Bazel rattle rules, for ordinary libraries such as `//:uhdr`,
    `objects` = baseline `.rto`, `o3_objects` = `.crates.rts`, `whole_program_object` =
    `.program.rts`, `dev_objects` = `.rts`; for crates under `@rattle//library/<std crate>`,
    rules ship the std library at O3 and `.rts` is a symlink to the O3 `.rto`, with a separate
    `.baseline.rto`). The direct CLI command used here avoids depending on any prebuilt library
    object files by passing every crate's source root.
  - `.rtm`: MIR for the interpreter (`rattle interpret`).
- FFI / C ABI route (not needed here, documented for completeness): `rattle_exports(name, crate)`
  builds a C-callable library from exported names; `rattle_join` links it with a foreign image and
  produces an executable **not covered by a verdict**. `rattle_binary` with `cc_deps`/`rust_deps`
  starts from a foreign `main` and gets only a conditional verdict. For a normal executable,
  using a binary crate with `fn main` is simpler and is what the harness does.
- Interpreter: `rattle interpret MIR...` runs MIR with the step interpreter. It is useful for
  semantic debugging (program-test `_interpreter_test` targets) but not for native timing.

### 1.2 `main` entry support

- A library crate root is `src/lib.rt`; it has no process entry point.
- A binary crate root is `src/main.rt` and must define `main`. In our unproved Rust-dialect binary
  `fn main()` works (also `-> u8` exit status; a `Result` main is supported, see
  `tests/main/*.rt` and `tests/first_programs/bank/src/main.rt`). Without a clause in a
  Rust-dialect crate, `main` is unconfined and may do IO/print; in a proved plain-Rattle crate
  `main` needs appropriate `io` clauses or `#[unconfined]`.
- A program starts at `main`; the executable has no types/functions exported to C unless the
  FFI exports path above is used.

### 1.3 How `#[test]` and `rattle_test` actually work

There is **no standalone `rattle_test` binary/CLI** in the Rattle repo; `rattle_test` is a Bazel
macro in `bazel/rules.bzl` (`tests/runner/README.md`, example `tests/runner/stack/BUILD.bazel`).
It:

1. Declares `NAME.tests`, a copy of the crate built with `--tests` (tests retained).
2. Declares two harness binaries with `rattle_binary`: `NAME_harness` from
   `bazel/harness/plain.rt` (tests with no `io` clauses) and `NAME_io_harness` from
   `bazel/harness/with_io.rt` (tests with `io` clauses). The harness is a Rust-dialect program
   whose `main` invokes `builtin # with_tests` via `with_tests!(run_requested)`; the protocol in
   `bazel/harness/protocol.rt` takes a hex test id as `argv[1]` and returns:
   `50` after a test returns, `51` if a test result is `Err`/nonzero `u8`, `52` if the id is
   absent. Panics abort with SIGILL (`132`), stack/heap/table exhaustion with SIGTRAP (`133`).
3. Declares a test target whose script runs `bazel/run_tests.sh NAME_harness NAME_io_harness
   NAME.test-list`: the list comes from the `test-list` step (id, name, expected outcome,
   expected panic text); `run_tests.sh` runs each test in its own process via `timeout 60
   "$executable" "$id" < /dev/null` and checks status/message (`--tests` supplies `ForTests.antt`
   contracts for the test crate).
4. `rattle_test` requires `proved = False` when the crate is unproved or has unproved test
   modules; a proved crate's `#[test]` functions are proved by every build unless listed in
   `unproved_tests`. The harness uses `std`, so it cannot test code inside `std`.

For performance work `#[test]`/`rattle_test` is the wrong measurement vehicle: it spawns one
process per test and adds the harness dispatch; it is useful for correctness assertions and
would work for a fixed functional sanity test if desired (`#[test] fn ...` + `rattle_test`,
`proved = False`). The benchmark uses a plain `rattle_binary` with `main` instead.

## 2. Exact native execution recipe used for the harness

Layout: the main crate's `src/lib.rt` is a library crate in package root (`//:uhdr`), so it cannot
also hold `main`. A separate package `bench/` has its own `src/main.rt` and `BUILD.bazel`, and
depends on `//:uhdr`; Rattle crates are named after their Bazel target (`bench`, `uhdr`).

`bench/BUILD.bazel`:

```python
load("@rattle//bazel:rules.bzl", "rattle_binary")

rattle_binary(
    name = "bench",
    deps = ["//:uhdr", "@rattle//library/std"],
    o3 = True,
    whole_program = True,
    proved = False,
)
rattle_binary(
    name = "bench_dev",
    deps = ["//:uhdr", "@rattle//library/std"],
    proved = False,
)
```

Bazel commands (must use the workspace's bazel invocation; here `--jobs=1` was used under a
memory-min scope to match the repo's convention):

```bash
cd /home/mgt/projects/libultrahdr-nativebench
bazel build //bench:bench //bench:bench_dev --jobs=1
# executables: bazel-bin/bench/bench  (O3 whole-program), bazel-bin/bench/bench_dev (dev)
./bazel-bin/bench/bench
```

Verified result: both targets build with no proofs for the bench crate (`//:uhdr` code/interface
steps run unproved as a dependency; no proof target is requested), and both execute. This did
not alter `//:uhdr`'s sources/specs/proofs; `bazel build --nobuild //:uhdr` still analyzes.

Direct CLI equivalent (used for timing without Bazel; compiles std and `uhdr` from source in the
requested level, so it needs no prebuilt `.rts`/`.rto` artifacts):

```bash
cd /home/mgt/projects/rattle/rattle
./build/rattle build --unproved [--fuel N | -O3 --whole-program] \
  --crate-name bench --output /path/to/bench_bin --threads 4 \
  --library-crates core,os,access,heap,global,alloc,std \
  core=library/core/src/lib.rt \
  os=library/os/src/lib.rt,core \
  access=library/access/src/lib.rt,core,os \
  heap=library/heap/src/lib.rt,core,access,os \
  global=library/global/src/lib.rt,core \
  alloc=library/alloc/src/lib.rt,core,global \
  std=library/std/src/lib.rt,core,access,alloc,global,heap,os \
  uhdr=/home/mgt/projects/libultrahdr-nativebench/src/lib.rt,core,std \
  bench=/home/mgt/projects/libultrahdr-nativebench/bench/src/main.rt,core,std,uhdr
```

Observed build times in this machine (fresh source compile, `--threads 4`):
dev ~0.45 s -> ~145 KB ELF; `-O3 --whole-program` ~0.57 s -> ~165 KB ELF (Bazel O3 copy ~200 KB).
(Output of `file`: `ELF 64-bit LSB pie executable, x86-64, ..., static-pie linked, not stripped`.)

If instead passing prebuilt crates as `.rti` roots, each such dependency needs its adjacent
`.rti`/`.rtc` and the matching `.rts`+`.rtg` (dev), `.rto` (baseline), or `.rtb` (O3) files; e.g.
the Rattle README's `build/bank` example does this for the standard library after
`bazel build --output_groups=code //library/{core,os,access,heap,global,alloc,std}`.

Input preconditions honored by the harness (matching the contracts; unproved build does not check
them at runtime, so they are fixed deliberately):
- `sample_rgba8888`: 512x512 buffer (length `512*512*4`), `s=8`, `x,y in 0..64`, so
  `(x+1)*s <= 512`, `(y+1)*s <= 512`, `s*s < 2^24`.
- `apply_gainmap_rgba8888`: base length `512*512*4`, gain map length `256*256`, width/height 512,
  gm_w/gm_h 256, `src_cg=dst_cg=0`, `weight=1.0`, metadata max=4/min=1/gamma=1/offsets=0,
  capacities 4/1, `use_base_cg=true`. Output length is `512*512*4` (1,048,576 bytes).
- Synthetic bytes: `byte[i] = (i * 37 + 11) mod 256` in both Rattle and C++ benchmarks.

## 3. Native execution limitations / gotchas to keep in mind

- `proved = False` / `--unproved` skips the theorem: safe code can still have UB in such builds;
  the produced binary makes no claim. Use it for measurement, not correctness evidence.
- A proved binary can only depend on proved crates; an unproved binary may depend on the proved
  `//:uhdr` library (as here) without re-proving it. Keep proof and benchmark targets separate.
  If a proved benchmark binary is desired later, either (a) keep its `main` tiny with explicit
  contracts + `logic`/`axioms` matching the lib, proving the call preconditions (synthetic fixed
  sizes make this tractable but requires AnTT work), or (b) use `rattle_exports` / `rattle_join`
  with a C driver (no verdict covers the joined executable). A separate crate that `bazel_dep`s
  the proof library is the recommended shape; do not put benchmark code into `//:uhdr`'s
  `src/specs/proofs` contract just to time it.
- Backend/runtime limits: `panic!` aborts with SIGILL (no unwind/destructors); stack overflow
  aborts with SIGTRAP; generic-code tables reserve 256 MiB of address space by default
  (`--table-space`, may abort if filled; `ulimit -v` below it can SIGSEGV); stack size default 8
  MiB with `--stack-size` for large `ulimit -s`; type nesting limit `--max-type-depth` (128);
  executables have function names but no line/unwind debug info, and O3 inlines can erase names
  (`--fuel 0` disables inlining). No `static mut`, `repr(packed/C)`, `asm!`, `core::arch`, proc
  macros, build scripts, package manager, or process spawning; no `mmap`/`mprotect` in `os::linux`.
- `main` returning a nonzero status is an easy way to signal failure; printing diagnostics from an
  unproved/Rust-dialect crate is supported (`println!` via `std`). In a plain proved crate printing
  requires `io` clauses; `rattle_test` tests that do IO use the `with_io` harness.

## 4. Representative benchmark harness files

- `bench/BUILD.bazel` — `bench` (O3 whole-program) and `bench_dev` (dev), both `proved=False`,
  both depend on `//:uhdr` + `@rattle//library/std`.
- `bench/src/main.rt` — Rust-dialect unproved `main`; wraps each timed region in
  `std::time::Instant`, does one warmup call per function, and prints a parseable line with
  iteration count, pixel count, checksum/bytes, `ns`, and `ns_per_px`.
  - `sample_rgba8888`: 10 iterations × 4096 blocks (64×64) over 512×512 = 262,144 px/iter.
  - `apply_gainmap_rgba8888`: 5 iterations over 512×512 = 262,144 px/iter; consumes `out.len()`
    and first/last bytes for checksum.
  - Observed checksums: sample sum `61357.9052734375`; apply `warm_len=1048576`,
    `bytes_out=5242880`, `checksum=1280`.
- `bench/cpp/sample_bench.cpp` — exact C++ counterpart `ultrahdr::sampleRgba8888` (from
  `lib/src/gainmapmath.cpp:518-552`, internal header `ultrahdr/gainmapmath.h`) over the same
  synthetic buffer, s=8, 10 iterations.
- `bench/cpp/apply_bench.cpp` — C++ `UltraHdr::applyGainMap`
  (`lib/src/jpegr.cpp:1714-2023`) on the same base/gain map sizes and metadata, `output_ct=LINEAR`,
  `dest` RGBAHalfFloat (required by C++ validation), using libultrahdr's LUTs and up to 4 worker
  threads. This is an approximate (not bit-identical) baseline for our RGBA8888 scalar
  `apply_gainmap_rgba8888`.

## 5. Measured numbers on this machine (2026-12-19)

Machine: 12 vCPUs, x86-64 Linux `6.8.0-155-generic`; other workloads were active (load average
~4-6 during measurement), so absolute numbers are noisy. Values below are min / median of 12
interleaved runs of each executable (best-of-N reduces scheduler/frequency outliers; medians give
the typical all-core result). `ns/px` is wall time divided by pixels actually processed per
iteration (262,144 for both functions).

| Implementation | Build | Function | min ns/px | median ns/px | derived per-iteration time (median) |
|---|---|---:|---:|---:|---:|
| Rattle `bench` (direct CLI, `--unproved`, default dev) | dev (fuel) | `sample_rgba8888` | 5.504 | 5.692 | ~1.49 ms / 262,144 px |
| Rattle `bench` (direct CLI, `--unproved -O3 --whole-program --threads 4`) | O3 whole-program | `sample_rgba8888` | 3.464 | 3.604 | ~0.94 ms / 262,144 px |
| Rattle `bench` (direct CLI, default dev) | dev | `apply_gainmap_rgba8888` | 112.638 | 122.628 | ~32.1 ms / 262,144 px |
| Rattle `bench` (direct CLI, `-O3 --whole-program`) | O3 whole-program | `apply_gainmap_rgba8888` | 108.961 | 109.969 | ~28.8 ms / 262,144 px |
| Rattle `bazel-bin/bench/bench` (Bazel, `o3=True, whole_program=True, proved=False`) | O3 whole-program | both | same as CLI O3: ~3.5 / ~109 | — | confirmed several runs match direct O3 |
| C++ `sample_cpp` (`g++ -O3`, prebuilt `libuhdr.a` v2.0.2) | Release `/O3` via CMake | `ultrahdr::sampleRgba8888` | 2.025 | 2.095 | ~0.55 ms / 262,144 px |
| C++ `apply_cpp` (`g++ -O3`, prebuilt `libuhdr.a`, 4 worker threads, LUTs) | Release `/O3` | `UltraHdr::applyGainMap` (LINEAR→RGBAHalfFloat) | 14.421 | 16.137 | ~4.23 ms wall / 262,144 px |

Interpretation:

- `sample_rgba8888`: Rattle O3 is about **1.7x slower** than C++ (`3.604 / 2.095` median; `3.464 /
  2.025` best). The sample checksum is identical to the C++ sum at printed precision
  (`61357.9052734375` Rattle vs `61357.90527344` C++), so this is a clean apples-to-apples
  function-level gap; Rattle's dev build is ~2.7x slower than C++ O3 and O3 buys ~1.6x.
- `apply_gainmap_rgba8888`: Rattle scalar single-thread O3 is ~109 ns/px; C++ wall is ~16 ns/px
  using 4 threads and LUTs, i.e. ~6.8x faster wall-clock. Per-core-equivalent C++ work is
  ~16×4 ≈ 64 ns/px, still ~1.7x faster than Rattle's single core. Caveats: C++ writes
  RGBAHalfFloat (not RGBA8888), uses precomputed sRGB/apply-gain LUTs, and is multithreaded;
  Rattle's O3 barely helps this path (109.97 vs 113.47 dev median), which is expected for
  scalar `pow/ln/exp` calls (libm) and recursion. This is the main optimization target (LUTs,
  SIMD via `Simd<T,N>`, avoiding libm in hot loops, then threading/comparison).
- Shared-host noise was significant (individual runs could double on a busy core); collect
  min/median over repeated interleaved runs or use an isolated CPU/cgroup for final claims.

## 6. C++ baseline build instructions

### 6.1 State of `~/projects/libultrahdr` now

`~/projects/libultrahdr` (snapshot `e9d95e2`, version 2.0.2) has no build directory and no
prebuilt binary. Attempting a local CMake configure without extra packages fails:

```bash
cd /home/mgt/projects/libultrahdr
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DUHDR_BUILD_EXAMPLES=ON -DUHDR_ENABLE_HEIF=OFF
# CMake Error: Could NOT find JPEG (missing: JPEG_LIBRARIES JPEG_INCLUDE_DIRS) ...
```

Reasons/options: runtime libjpeg libraries exist, but `jpeglib.h`/dev package is missing. Choose
one:
1. Install the dev package (needs sudo/network): `sudo apt-get install libjpeg-turbo8-dev`
   (or `libjpeg-dev`), then re-run CMake.
2. Build dependencies from source with `-DUHDR_BUILD_DEPS=1` (ExternalProject clones
   libjpeg-turbo; libheif can stay off via `-DUHDR_ENABLE_HEIF=OFF`; slower and needs network).

A local static build for microbenchmarks (gives `build/libuhdr.a`, `build/libcore.a`, and the
sample app):

```bash
cmake -S ~/projects/libultrahdr -B ~/projects/libultrahdr/build \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
  -DUHDR_BUILD_EXAMPLES=ON -DUHDR_ENABLE_HEIF=OFF -DUHDR_ENABLE_INSTALL=OFF
cmake --build ~/projects/libultrahdr/build --target uhdr ultrahdr_app -j"$(nproc)"
```

`ultrahdr_app` is the C++ sample/CLI. Decode mode example (from `examples/ultrahdr_app.cpp`
usage): `./build/ultrahdr_app -m 1 -j tests/data/minnie-320x240-yuv-icc.jpg`; encode example:
`./build/ultrahdr_app -m 0 -p <hdr.raw> -y <sdr.raw> -w W -h H -q 97 -a 0`. For timing, use
`external time`/`hyperfine` or add a block in `benchmark/benchmark_test.cpp` (its CMake option
`UHDR_BUILD_BENCHMARK=ON` needs Google Benchmark fetched; not built here). Existing fixtures are
in `tests/data/` (4.8 MB; e.g. `minnie-320x240-yuv-icc.jpg`, `jpeg_image.jpg`).

### 6.2 C++ microbenchmark compile/run commands actually used

There was already a complete prebuilt Release static library from the `libultrahdr-rs` vendored
v2.0.2 build (same public version; `samplePixels`/`getRgba8888Pixel` code matches the snapshot):

```bash
LIBROOT=/home/mgt/projects/libultrahdr-rs/target/release/build/ultrahdr-sys-cffea3421254f499/out
# (find the exact hash dir with glob: target/release/build/ultrahdr-sys-*/out)
g++ -O3 -std=c++17 -fno-omit-frame-pointer \
  -I/home/mgt/projects/libultrahdr -I/home/mgt/projects/libultrahdr/lib/include \
  -I"$LIBROOT/libultrahdr-src/third_party/turbojpeg/src" \
  -I"$LIBROOT/build/turbojpeg/src/turbojpeg-build" \
  bench/cpp/sample_bench.cpp \
  "$LIBROOT/build/libuhdr.a" "$LIBROOT/build/turbojpeg/src/turbojpeg-build/libjpeg.a" \
  -lpthread -o /tmp/sample_cpp

g++ -O3 -std=c++17 -fno-omit-frame-pointer \
  -I/home/mgt/projects/libultrahdr -I/home/mgt/projects/libultrahdr/lib/include \
  -I"$LIBROOT/libultrahdr-src/third_party/turbojpeg/src" \
  -I"$LIBROOT/build/turbojpeg/src/turbojpeg-build" \
  bench/cpp/apply_bench.cpp \
  "$LIBROOT/build/libuhdr.a" "$LIBROOT/build/turbojpeg/src/turbojpeg-build/libjpeg.a" \
  -lpthread -o /tmp/apply_cpp

/tmp/sample_cpp
/tmp/apply_cpp
```

If building locally from `~/projects/libultrahdr` instead (after resolving JPEG headers):
compile the same `bench/cpp/*.cpp` with `-I~/projects/libultrahdr -I~/projects/libultrahdr/lib/include`
and link `~/projects/libultrahdr/build/libuhdr.a -ljpeg -lpthread` (or the CMake build's
turbojpeg include/library paths when using `-DUHDR_BUILD_DEPS=1`). `sample_bench.cpp` uses the
internal header `ultrahdr/gainmapmath.h`, which transitively includes `jpeglib.h` via
`jpegr.h`/`jpegdecoderhelper.h`, hence the JPEG include path is required.

## 7. Recommended next steps

1. Keep `bench/` unproved and separate; use direct CLI or `//bench:bench` for quick timing and
   `//:uhdr` proved build for correctness. Add a small proved/functional test only if needed for
   regression checking, not for performance numbers.
2. Make the benchmark protocol canonical: fixed N, one warmup, repeat R≥10 interleaved, record
   min and median with CPU model/load; later pin/isolate CPU if final numbers are compared to
   upstream claims. Extend output with a machine-readable line (or JSON) once the benchmark set
   grows beyond these two functions.
3. Build a true single-thread C++ scalar apply counterpart (same RGBA8888 output, same sampler
   coordinate convention, LUTs disabled via `USE_*_LUT 0`/copy) if an apples-to-apples apply
   metric is required; current `apply_bench.cpp` is a directional 4-thread LUT baseline.
4. Once `libultrahdr` is buildable locally, add end-to-end `ultrahdr_app` encode/decode timings
   on `tests/data/` fixtures (and later the 12 MP synthetic scenes from `benchmark/benchmark_test.cpp`)
   as the top-level comparison against Google libultrahdr.
5. Optimize the Rattle hot path in order: LUTs for sRGB inverse OETF / apply gain; SIMD
   (`Simd<T,N>`, AVX2) for row loops; avoid scalar libm `pow/ln/exp` in per-pixel code; then
   multithreading (Rattle `std::thread` with proved IO/effects contracts or first unproved bench
   to measure scaling).

## 8. ImgGen one-pass loop hoisting (branch `optgen`)

Measured with the unproved scratch harness (`rattle build --unproved -O3 --whole-program`),
512x512 RGBA8888 inputs, s=8 (64x64 = 4096 map pixels per call), 5 iterations/call,
little-endian synthetic bytes `(i*37+11) mod 256`, `use_luminance=true`,
min=1.0, max=1000/203, gamma=1, hdr_sample_nits=1000. Min/median of 20 interleaved
runs pinned to core 5 under a busy ~22-load host:

| Implementation | min ns per map px | median ns per map px | checksum (5 iters) |
|---|---:|---:|---:|
| baseline | 381.430 | 388.294 | 5222400 |
| optgen (hoisted log bounds) | 376.718 | 385.005 | 5222400 |

The six-byte-per-pixel `sample_rgba8888` work dominates (~340 ns/map px); the scalar
encode path was ~17 ns/map px. `make_encode_gain_pre` computes `log2(min_b)`,
`log2(max_b)` and their span once per image; `encode_gain_with_pre` reuses them,
fuses `sub`+`div` into one maybe-NaN chain, and keeps bit-identical results.
Also verified bit-identical output hashes vs the baseline across 8 metadata/size
cases (gamma 1/2.2/0.5/1.3/2, luminance on/off, s=1/3/4/8).


### 8.1 optgen2: 256-entry normY8f LUT + inlineable sampler loops

Branch `optgen2` (HEAD before this work `bbf01b4`). Same unproved O3
whole-program harness and 512x512/s=8 inputs; min/median of 20 interleaved
runs pinned to core 5:

| Implementation | min ns per map px | median ns per map px | checksum (5 iters) |
|---|---:|---:|---:|
| baseline | 366.0 | 369.6 | 5222400 |
| optgen2 | 154.0 | 157.4 | 5222400 |

Cause: `gen_gainmap_rgba8888` samples `s*s = 64` base pixels from *both* SDR and
HDR per map pixel (128 normalisations). The baseline `rgba8888_row` emitted a
`vdivss` for every byte lane (`(b as f32)/255.0`) and called the recursive
`rgba8888_rows`/`rgba8888_row` helpers out of line: 2 outer calls plus 16 row
calls per map pixel. `sample_rgba8888`'s own 2.7 ns/base-px micro number times
128 base px accounts for the ~340 ns/map-px sampling cost, so there was no
missing mystery factor; the win came from cutting the per-pixel normalise/div
and call overhead.

Change: `pixloop` gains `rgba8888_at_lut`, `rgba8888_row_lut`,
`rgba8888_rows_lut` and `sample_rgba8888_lut`, all `#[inline(always)]` and
written as `while` loops (not recursive helpers, which the backend refuses to
inline). They look up each byte lane in the existing proved 256-entry
`NormLutOut` table built by `imapply::build_norm_lut()`; `norm_lut_at`'s
contract gives `result ≡ normY8f idx`, so the sequential binary32 accumulation
is exactly `rgba8888RowF`/`rgba8888RowsF` and output is bit-identical to the
baseline across all 8 metadata/size cases (checked `eq_main` diff). The public
`sample_rgba8888` is unchanged; `imggen` builds the table once per call and
threads it through `gen_rows`/`gen_row` with new internal `norm_lut`
preconditions, while `gen_gainmap_rgba8888`'s public contract and ensures
(`GenMapOut`, length) are unchanged. Proofs: append-step lemmas
`rgba8888_rowF_step`/`rgba8888_rowsF_step`, LUT-at return finiteness, loop
invariants and preservation/return goals in `proofs/PixLoop.antt`,
`proofs/Invariants.antt`, and updated `proofs/ImgGen.antt`. `bazel run //:uhdr.dev`
and `bazel build //:uhdr` are green.

## 9. Pure-Rattle JPEG codec kernels vs libjpeg shim (branch `pureperf`)

Status date: 2026-12-20, branch `pureperf`, base HEAD `4d7bdb2` (gray decoder/encoder
and 4:4:4 colour decoder/encoder pure modules). No `src/`, `specs/` or `proofs/`
changes; the harness is the separate unproved Bazel package `bench/purejpeg/`
(`purejpeg_perf` O3 whole-program, `purejpeg_perf_dev` dev, `proved=False`,
`cc_deps=[]`) plus `bench/purejpeg/bench.c` for C -> shim / C -> libjpeg timing.
See `bench/purejpeg/README.md` for exact build/run commands and caveats.

### 9.1 Method

- Inputs: 512x512 (262144 px) synthetic `byte[i] = (i*37+11) mod 256`, gray
  1-channel and RGBA8888; q90.  Fixtures are generated once with the shim
  (`gray_bytes=66762`, `color_bytes=86478`, libjpeg defaults 4:2:0) and are the
  same bytes for pure and shim decoders.  Pure colour encode emits 4:4:4
  (`205424` B, 12288 blocks/image) while the shim emits 4:2:0 (`86478` B, 6144
  blocks/image); gray encode pure 79754 B vs shim 66762 B.
- Each process measures every kernel with 1 warmup + 5 timed calls using
  `std::time::Instant` (Rattle) / `clock_gettime` (C), printing ns_per_px.
  15 rounds, rotating run order, each executable pinned with `taskset -c 5`;
  min/median over the 15 per-process values.  Host: 12 vCPU x86-64 (Genuine
  Intel 0000), kernel 6.8.0-155-generic, load average ~6-12 during measurement
  because sibling worktrees were building, so medians are inflated and min is
  the cleanest estimate.  Rattle-calls-shim numbers include the FFI wrapper and
  match C->shim direct within noise; direct libjpeg (`jpeg_mem_src`/
  `jpeg_mem_dest`, same colorspaces/`JDCT_ISLOW`) establishes the baseline.
- Pure encode/decode include their output `Vec` allocations; the shim decodes
  into a caller-reused buffer and for encode mallocs+memcpys; direct libjpeg
  encode uses `jpeg_mem_dest` malloc/free.

### 9.2 Measured numbers (ns/px; median ms/image in parentheses)

| Kernel | Rattle O3 min / med | Rattle dev min / med | Rattle O3 -> shim min / med | C -> shim min / med | C -> libjpeg min / med |
|---|---:|---:|---:|---:|---:|
| dec_gray 512x512 | 8.831 / 10.205 (2.675 ms) | 18.219 / 26.485 | 1.285 / 1.415 | 1.308 / 1.491 | 1.299 / 1.446 (0.379 ms) |
| dec_color 512x512 4:2:0 | 29.104 / 32.454 (8.508 ms) | 68.567 / 95.795 | 2.345 / 2.572 | 2.378 / 2.652 | 2.325 / 2.630 (0.690 ms) |
| enc_gray 512x512 q90 | 32.995 / 36.139 (9.474 ms) | 50.059 / 88.648 | 1.627 / 1.751 | 1.634 / 1.769 | 1.683 / 1.842 (0.483 ms) |
| enc_color 512x512 RGBA q90 | 125.572 / 138.614 (36.337 ms) | 197.320 / 306.861 | 2.131 / 2.276 | 2.223 / 2.373 | 2.250 / 2.446 (0.641 ms) |

- O3 whole-program vs dev: ~2.2-3.0x faster on all four kernels.
- Rattle O3 pure vs shim (median): dec_gray ~7.2x slower, dec_color ~12.6x,
  enc_gray ~20.6x, enc_color ~60.9x.  The colour encode ratio is inflated by
  sampling: pure emits 4:4:4 (12288 blocks) vs libjpeg 4:2:0 (6144 blocks), so
  per encoded 8x8 block it is ~18x slower (pure ~2.96 us/block, shim ~0.60 ms /
  6144 = ~98 ns/block); gray encode is ~20.6x per block as well (2.31 us vs
  112 ns).  These are not apples-to-apples at the file/bytes level for colour
  encode; decoders consume identical files.
- The C shim adds little over direct libjpeg (gray decode ~1.49 vs 1.45 ns/px
  median, other kernels within noise); Rattle's shim path is indistinguishable
  from C->shim.  So the gap is in the pure-Rattle codec code, not FFI/shim.

### 9.3 Hotspot attribution (component micro-kernels, O3 median ns/call)

Timed in isolation with varying inputs in `bench/purejpeg/src/main.rt`
(`MICRO` lines); derived ns/px assumes 4096 blocks per 262144-px image
(=1/64 ns/px per block) or one call per pixel:

| Primitive | O3 ns/call | dev ns/call | O3 derived ns/px (gray-encode count) |
|---|---:|---:|---:|
| `jpegdct::fdct` (8x8 block) | 1631.44 | 978.23 | 25.491 |
| `jpegislow::idct_islow` (8x8 block) | 218.92 | 258.75 | 3.421 |
| `jpeggrayenc::quantize_safe` (coeff) | 1.94 | 5.14 | 1.936 |
| `jpegcolor::rgb_to_ycbcr` (pixel) | 5.12 | 12.94 | 5.115 |
| `jpegcolor::ycbcr_to_rgb` (pixel) | 4.49 | 10.94 | 4.487 |

- Gray encode 36.1 ns/px: `fdct` is ~25.5 ns/px (~70%), quantize ~1.9 (~5%),
  remainder ~25% is block sampling/edge clamp, Huffman emission, Vec growth.
- Colour encode 138.6 ns/px: 12288 blocks x 1631 ns = ~20 ms (~55%); quantize
  (3/px) ~5.8 ns/px (~4%); rgb_to_ycbcr ~5.1 ns/px (~4%); ~37% remains in
  sampling/YCbCr packing, block scan and Huffman emission.
- Gray decode 10.2 ns/px: `idct_islow` 3.4 ns/px (~33%), rest is Huffman
  decode/fill_ac, block writes and header scan.
- Colour 4:2:0 decode 32.5 ns/px: 6144 blocks x 218.9 ns = 5.1 ns/px (~16%),
  ycbcr_to_rgb 4.5 (~14%), ~70% remains in Huffman decode, chroma upsampling
  and RGBA assembly.
- `fdct` is the dominant pure hotspot.  It is an unrolled tree of 128
  `fdct_row_f`/`fdct_col_f` helper calls using canonicalised
  `mul_f32`/`add_f32` MaybeNan arithmetic, so call/bounds/canonicalisation
  overhead dominates (~1.6 us per 8x8 block).  Note the isolated micro-loop
  measured `fdct` faster under dev (978 ns) than O3 (1631 ns), yet the full
  encoder is 2.2-2.6x faster under O3 because quantize/color helpers improve
  much more; the micro numbers are attribution estimates (inlining differs by
  call site), not exact in-codec cycle shares.  `idct_islow` is ~7x cheaper
  per block, which is why decode is relatively closer to libjpeg.
- No end-to-end pure pipeline number: `purerun` is not present in this
  worktree and `decrun`/`encrun` still call the libjpeg shim.  No optimization
  was attempted; `bazel build //:uhdr --jobs=1` remains green.

## 10. After JDCT_ISLOW integer FDCT (`jpegifdct`, branch optfdct)

`src/jpegifdct.rt` mirrors libjpeg-turbo `jfdctint.c` (CONST_BITS=13,
PASS1_BITS=2, 64-bit wrapping JLONG helpers, natural output `v*8+u`, x8 scale)
with exact spec/proofs (`specs/JpegIfdct.antt`, `proofs/JpegIfdct.antt`) and
the jcdctmgr.c ISLOW quantizer (divisor `q << 3`, sign-magnitude rounding,
clamp i16).  The gray and color encoders (4:4:4 and 4:2:0) now call it; the
header order was aligned to libjpeg (SOF before DHT).  Measured with the same
`bench/purejpeg` harness (15 rounds, 512x512 q90, taskset -c 5), medians:

| Kernel | Before O3 | After O3 | Before dev | After dev |
|---|---:|---:|---:|---:|
| enc_gray_pure ns/px | 36.139 | 9.669 | 88.648 | 32.787 |
| enc_color_pure ns/px | 138.614 | 53.219 | 306.861 | 141.134 |
| `fdct` old ns/block | 1631.44 | 1477.82 | 978.23 | 870.62 |
| `fdct_islow` ns/block | — | 90.17 | — | 120.94 |

Gray encode ~3.7x faster O3, color 4:4:4 ~2.6x; `fdct_islow` is ~16x cheaper
per block than binary32 `fdct`.  `verify/jpegifdct` confirms the compiled C
jfdctint.c pat8 vector is bit-exact (0 diff), pure gray and color 4:4:4 bytes
are byte-identical to libjpeg-turbo shim encodes on the 64x48 q90 fixture, and
4:2:0 output decodes validly (non-identical bytes: libjpeg RGBA conversion /
fancy h2v2 downsample differs from pure binary32 YCbCr + box 2x2).  Full
`bazel build //:uhdr` and `bazel run //:uhdr.dev` green.
## 10. Pure-Rattle JPEG decoder hot-path optimization (branch `optdec`)

Status date: 2026-12-20, branch `optdec`, base HEAD `7c5898a`.  Sources touched:
`src/jpegislow.rt`, `src/jpegbits.rt`, `src/jpeggraydec.rt`,
`src/jpegcolordec.rt`, and loop-invariant records in `proofs/Invariants.antt`.
All existing public/internal ensures remain exact and are proved
(`bazel build //:uhdr` green, 272 s verdict build); `bazel run //:uhdr.dev`
passes.  `verify/jpeggraydec` and `verify/jpegcolordec` still report all
fixtures bit-exact (`libjpeg_islow_exact=true`, color `exact=true`,
diff_pixels=0), and bench checksums are unchanged from the baseline
(`dec_gray chk=1260`, `dec_color chk=2615`, same lengths).

Changes:
- `#[inline(always)]` on `jpegislow` arithmetic/dequant/range-mask helpers,
  `islow_kernel`, `islow_col`, `islow_row`, `idct_islow`, plus `jpegbits`
  bit-reader/table helpers and decoder read-ext/sign-extend helpers.  The
  isolated `idct_islow` micro-kernel drops from ~203 ns/block to ~34.5 ns (~5.9x).
- Recursive per-block/per-pixel/per-coefficient loops replaced by while/nested
  loops: `fill_ac`, `write_block` (plus a k=0 aligned 8x8 fast path),
  `decode_blocks` in grayscale; `write_plane_block`, `decode_comp_blocks`,
  `decode_mcus`, `render_row`, `render_rows` in color.  Simple loop invariants
  are supplied in `proofs/Invariants.antt` and discharged automatically.
- Color 4:2:0 renderer `render_rows_420`: caches each chroma column sum once
  per output row instead of re-reading it for every pixel (same h2v2 fancy
  triangle filter; byte-identical output), and preallocates the output Vec with
  `Vec::with_capacity(pix_bytes)` instead of growing from empty.
- Decoder hot path now uses a wider `FastBits` bit buffer (`nbits<=32`,
  same 0xFF 0x00 stuffing skip and 0xFF marker/end-of-data stop as `get_bit`),
  with iterative canonical Huffman decode over it (`huff_decode_fb_fast`);
  marker/EOF and range validation semantics are unchanged on valid streams and
  verify malformed cases still return None.  Existing recursive spec functions
  (`get_bits`, `huff_decode_symbol`, `decode_blocks`, `decode_mcus`, ...) are
  kept with their proofs; the new fast helpers carry totality/reader-invariant
  contracts (and are not spec-equality linked to `readBits`/`huffDecodeFrom`,
  which is the honest remaining formal gap vs the old paths).

Measured with `bench/purejpeg/run.sh` O3 whole-program, same synthetic 512x512
q90 fixtures, 15 interleaved rounds, `taskset -c 5` (2026-12-20):

| Kernel | Baseline O3 min / med ns/px | This branch min / med ns/px | Speedup (median) | Ratio vs shim (med) |
|---|---:|---:|---:|---:|
| dec_gray pure | 8.779 / 8.822 | 5.284 / 5.326 | 1.66x | 4.14x (was 6.83x) |
| dec_color pure 4:2:0 | 28.801 / 29.126 | 12.660 / 12.745 | 2.29x | 5.45x (was 12.43x) |

Micro-kernels (O3 median): `idct_islow` 203.2 -> 34.51 ns/block
(derived 0.54 ns/px); `ycbcr_to_rgb` unchanged ~4.07 ns/px (now a noticeable
share of color decode).  Remaining hotspots: canonical Huffman decode still
walks bits symbol-by-symbol (no 8-bit lookup table yet), coefficient fill /
block loop overhead, and the color rendering path (bounds checks in
`plane_sample`/`colsum_v`, YCbCr integer conversion, RGBA packing); gray is
~4.1x and color ~5.5x above libjpeg-turbo.
## 10. End-to-end pure JPEGR pipeline vs shim drivers and C++ (branch `purerunbench`)

Status date: 2026-12-20, branch `purerunbench`, base HEAD `7c5898a` (`purerun`
pure encode/decode drivers present).  No `src/`, `specs/` or `proofs/` changes;
the harness is the separate unproved Bazel package `bench/purepipeline/`
(`purepipeline_perf`, O3 whole-program, `proved=False`, `cc_deps=[]`) plus
`bench/purepipeline/bench.cpp` for the C++ libultrahdr baseline and
`bench/purepipeline/run.sh` for the interleaved driver.  Summary output is in
`bench/purepipeline/last_run_summary.txt`; raw lines in
`/home/mgt/.hermes/cache/scratch/purepipeline_raw.txt`.

### 10.1 Method and inputs

- Fixed 512x512 (262144 px) synthetic SDR/HDR RGBA8888 gradient, the
  `verify/purerun` `make_rgba` pattern (`r=(x*17+y*7+3)%256`, etc., bright
  branch `(v*3+k)/2%256` for HDR).  Parameters match `verify/purerun`:
  `s=8`, `rgb_quality=90`, `gm_quality=90`, `realtime=true`, `min_log2=0`,
  `max_log2=8`, boost request 1/1000, `gamma=1`, `hdr_white_nits=1000`,
  `target_disp_peak=-1`, `write_xmp=false`, `hdr_is_linear=false`,
  `use_luminance=true`, `use_base_cg=true`; decode render calls
  `(out_tf=0, src_gamut=0, dst_gamut=0)`.
- Pure/shim encode use the same SDR/HDR pair.  Pure encode emits
  `399770` B JPEGR (4:4:4 primary `395660` B + 64x64 gray gain map `2362` B +
  container); shim encode emits `212694` B (libjpeg 4:2:0 primary `208579` B +
  64x64 gray `2367` B + container).  Pure decode consumes the pure JPEGR;
  shim decode consumes the shim JPEGR.  The synthetic gradient is much noisier
  than section 9's ramp pattern, so absolute stream sizes and per-pixel costs
  are not comparable across sections.
- Each executable does 1 warmup + `ITERS=5` timed calls per E2E driver and per
  component, printing `ns` and `ns_per_px` (`E2E`) or `ns_per_call` (`COMP`).
  15 rounds interleaved (`o3` Rattle vs `c` C++ rotating first), each process
  pinned with `taskset -c 5`; min/median over the 15 per-process values.
  Host: 12 vCPU x86-64 ("Genuine Intel(R) 0000"), kernel 6.8.0-155-generic;
  load average ~3 at start because sibling worktrees were building, C++ runs
  showed ~8% min-vs-median spread (a single earlier C++ run under load ~8 was
  ~2x slower), Rattle O3 spread ~1%.  Treat min as the cleaner estimate and
  median as typical under this shared host.
- C++ baseline: local Release static `libuhdr.a` v2.0.2 from the earlier
  `difftest` CMake build (`/home/mgt/.hermes/cache/scratch/ultrahdr-build/`),
  g++ `-O3 -std=c++17`, linked against `libjpeg.so.8 -lpthread`.  C++ raw HDR
  intent rejects RGBA8888, so the same 8-bit HDR gradient is packed into
  `32bppRGBA1010102` with HLG transfer (10-bit values rounded from the 8-bit
  samples), SDR stays RGBA8888/SRGB; realtime preset, q90 both, scale 8,
  single-channel gain map, gamma 1, boost 1/1000, target peak 1000.  Decode
  uses libultrahdr defaults (64bppRGBAHalfFloat, LINEAR, max display boost
  FLT_MAX) whereas Rattle renders RGBA8888/LINEAR with weight 1.0.  Both main
  JPEGs are 4:4:4 and stream sizes are close (`399974` vs `399770` B), so the
  C++ comparison is directional, not bit-identical.  Keep the C++ build
  directory/link line in `bench/purepipeline/README.md`.

### 10.2 Measured end-to-end numbers (512x512, s=8, q90; min/median of 15)

| Pipeline | Build/path | min ns/px | median ns/px | median ms/image | median ratio |
|---|---|---:|---:|---:|---:|
| `enc_pure` (`encode_jpegr_full_pure`) | Rattle O3 whole-program | 209.616 | 211.489 | 55.441 | 23.34x shim, 5.84x C++ |
| `enc_shim` (`encode_jpegr_full`, shim) | Rattle O3 -> libjpeg shim | 7.957 | 9.061 | 2.375 | 1.0 |
| `enc_cpp` (`uhdr_encode`, 4:4:4) | C++ libultrahdr v2.0.2 | 33.445 | 36.242 | 9.501 | 4.0x shim |
| `dec_pure` (`decode_render_full_pure`) | Rattle O3 whole-program | 121.552 | 122.807 | 32.193 | 2.57x shim, 1.72x C++ |
| `dec_shim` (`decode_render_full`, shim) | Rattle O3 -> libjpeg shim | 47.033 | 47.758 | 12.519 | 1.0 |
| `dec_cpp` (`uhdr_decode`, HalfFloat/LINEAR) | C++ libultrahdr v2.0.2 | 67.971 | 71.341 | 18.702 | 1.49x shim |

- Pure encode is **23.3x** slower than the shim drivers and **5.8x** slower
  than the C++ reference; pure decode is **2.57x** slower than the shim path
  and **1.72x** slower than C++ (C++ decode uses a different output format/
  transfer/boost).  The encode gap is the dominant end-to-end issue.
- The C++ encode/decode paths are slower than invoking only libjpeg through
  the shim (`enc_cpp` 9.5 ms vs shim driver 2.4 ms; `dec_cpp` 18.7 ms vs shim
  driver 12.5 ms) because they include libultrahdr's own conversion/gain-map/
  apply pipeline and metadata work, not just the codec calls.

### 10.3 Component breakdown (Rattle O3; min/median ns per call, n=15)

One call per 512x512 pipeline image unless noted; median ms = median ns / 1e6.
`enc_prepare` includes metadata derivation/validation + `imggen`; `enc_imggen`
is timed separately.  `dec_probe` is 1000 calls per process to stabilise the
~0.2 us probe.  `dec_apply` is the shared `apply_decoded` stage used by both
drivers.

| Component | What | min ns/call | median ns/call | median ms/image | share of driver |
|---|---|---:|---:|---:|---:|
| `enc_prepare` | `prepare_encode` | 628867.20 | 640980.40 | 0.641 | 1.16% of pure enc |
| `enc_imggen` | `gen_gainmap_rgba8888` (64x64 map) | 629449.20 | 637423.80 | 0.637 | 1.15% of pure enc (99.4% of prepare) |
| `enc_color_pure` | `encode_color_jpeg` 4:4:4 q90 | 53914211.40 | 54540970.00 | 54.541 | 98.38% of pure enc |
| `enc_gray_pure` | `encode_jpeg_gray_pure` 64x64 q90 | 184749.40 | 189181.60 | 0.189 | 0.34% of pure enc |
| `enc_finalize` | `finalize_encode` | 24264.00 | 27820.00 | 0.028 | 0.05% of pure enc |
| `enc_color_shim` | `jpeg_encode_rgba` (4:2:0) | 1192869.60 | 1219197.00 | 1.219 | shim enc color stage |
| `enc_gray_shim` | `jpeg_encode_gray` 64x64 | 14862.80 | 15087.80 | 0.015 | shim enc gray stage |
| `dec_probe` | `probe_plan` | 176.59 | 192.87 | 0.0002 | negligible |
| `dec_color_pure` | `decode_color_jpeg` 4:4:4 | 21443551.20 | 21550248.60 | 21.550 | 66.94% of pure dec |
| `dec_gray_pure` | `decode_jpeg_gray_pure` 64x64 | 74749.40 | 76756.00 | 0.077 | 0.24% of pure dec |
| `dec_apply` | `apply_decoded` (shared) | 10423623.20 | 10476833.40 | 10.477 | 32.54% of pure dec / 83.7% of shim dec |
| `dec_color_shim` | `jpeg_decode_rgba` (4:2:0) | 1826078.60 | 1847908.80 | 1.848 | shim dec color stage |
| `dec_gray_shim` | `jpeg_decode_gray` 64x64 | 20156.40 | 20578.40 | 0.021 | shim dec gray stage |

Sum checks: pure encode components sum to 55.399 ms vs E2E 55.441 ms
(+0.042 ms guard/returns); shim encode components 1.903 ms vs E2E 2.375 ms
(+0.472 ms — `encrun` zeroes a 2 MB primary buffer + 64 KB gain-map buffer per
call and copies both out); pure decode components 32.104 ms vs E2E 32.193 ms
(+0.089 ms output `Vec`s); shim decode components 12.346 ms vs E2E 12.519 ms
(+0.173 ms — 1 MB base buffer zeroing/copies).

### 10.4 Hotspots and interpretation

- **Pure encode = pure colour encode.**  `enc_color_pure` alone is 98.4% of
  the 55.4 ms pure encode; `imggen` is only 1.15% (0.64 ms) at s=8 because the
  map is 64x64, gray encode 0.34%, finalize 0.05%.  Pure colour encode is
  44.7x slower than the shim colour encode (`54.541` vs `1.219` ms).  The pure
  encoder emits 12288 8x8 blocks (4:4:4) vs libjpeg's 6144 (4:2:0), so
  normalising by blocks still leaves ~22x per-block overhead.  Using section
  9's isolated `fdct` ~1.63 us/block gives ~20 ms of the 54.5 ms (~37%) as DCT
  work; the rest is per-pixel YCbCr/sampling, block scan and Huffman emission
  on this noisier gradient (pure primary 395.7 KB vs section 9's 205.4 KB on
  the ramp pattern).  The same `fdct`/Huffman path is the primary encode
  optimisation target.
- **Pure decode = colour decode + shared apply.**  `dec_color_pure` is 66.9%
  (21.55 ms) and the shared `apply_decoded` 32.5% (10.48 ms).  Pure colour
  decode is 11.7x slower than shim colour decode (`21.55` vs `1.848` ms) on the
  same 4:4:4 file, but because the 10.48 ms apply stage dominates the 12.5 ms
  shim decode, the end-to-end pure decode ratio is only 2.57x.  Gray gain-map
  decode/encode are tiny at s=8 (0.08/0.19 ms).
- **Shim path overhead is driver allocations**, notably in `encrun` (~0.47 ms
  of its 2.38 ms encode, ~20%), not the codec shim itself.
- **Optimization priorities from these numbers:** (1) pure colour encoder
  `fdct`/Huffman/per-pixel path (biggest absolute win, ~54 ms/image); (2)
  pure colour decoder (~21.5 ms/image); (3) `imggen` (~0.64 ms) and gray
  codecs are minor at s=8; apply is shared and already ~10.5 ms/image
  (~40 ns/px).  No optimisation was attempted in this task.
- Dev-build scratch note: a temporary default dev binary built and ran the
  encode drivers/components but trace-trapped (SIGTRAP) in the 512x512 pure
  colour decode (likely unoptimised recursion stack/table exhaustion), so only
  the requested O3 whole-program build is reported; the dev target was removed
  from the committed harness.  `bazel build //:uhdr --jobs=1` was re-run green
  after the harness work, and no `src/`, `specs/` or `proofs/` files changed.

## 11. Pure colour encoder overhead (branch `optcolorenc`)

Status date: 2026-12-20, branch `optcolorenc`, base HEAD `f349952`.  Sources
touched: `src/jpegcolorenc.rt` plus loop/reader proof entries in
`proofs/Invariants.antt` and `proofs/JpegColorEnc.antt`.  `bazel build //:uhdr`
(proved theorem/verdict), `//bench/purejpeg:purejpeg_perf` and
`//verify/jpegcolorenc:jpegcolorenc_verify` are green; all 4:4:4 and 4:2:0
fixture hashes in the verify driver are unchanged (`guards_ok=true`).

Changes in `src/jpegcolorenc.rt`:
- 4:4:4 sampling now converts each RGBA8888 pixel RGB->YCbCr once per block
  (the three blocks share one 64-pixel pass) instead of one full conversion per
  component per sample (`sample_block_comp` ran three full conversions per
  pixel).  The arrays are filled in place via `fill_blocks_color` into three
  reusable `JIBlock`s; full interior blocks use an unclamped nested row/column
  fast path (`fill_blocks_color_interior`) with direct slice indexing from the
  `length rgba = width*height*4` precondition.  The 4:2:0 path still uses the
  existing sampling helpers.
- Local `rgb_to_ycbcr_fast` keeps the exact JFIF binary32 operation chain and
  constants but relies on the saturating u8 cast directly after `+0.5` (the
  redundant pre-clamp to 0..255 is not needed for finite RGB values); an
  exhaustive C check over all 2^24 RGB triples against the old clamp chain
  gives 0 differences.
- Quantization: local `quantize_islow_fast` replaces the per-coefficient
  `quantize_islow_safe` division with a 256-entry reciprocal table
  (`k_quant_magic[q] = ceil(2^32/(8q))`, exact for numerators < 2,130,440;
  actual FDCT outputs imply numerator <= 9212) and falls back to the old
  checked quantizer for `|coeff| > 200000`, keeping the i16 clamp.  An
  exhaustive C check over `coeff=-20000..20000`, every `q=0..255` (plus edge
  values incl. i64 ends) matches the old quantizer exactly.  `qtab_at` uses
  direct slice indexing with an in-bounds lemma.
- Entropy: `ac_run_terms_fast` is an iterative 64-position loop instead of
  recursive `ac_run_terms`; `put_bits_fast` packs whole bytes in one u64
  accumulation/loop instead of one bit per iteration; `put_symbol_bits_fast`
  appends Huffman code + amplitude bits in one packed write when the combined
  length <= 32 (same output as `huff_put` + `emit_value` including absent
  symbols and the 32-bit guards).  Writer state invariant ensures are kept.
- Output growth: entropy `Vec` is created with `Vec::with_capacity(width *
  height)` and the final output `Vec` with `ent.len() + 1024`, removing
  repeated reallocations; header/EOI assembly order is unchanged.

Proofs: new loop invariants for `fill_blocks_color`, its interior helper,
`put_bits_fast` and `ac_run_terms_fast` are in `proofs/Invariants.antt`; the
`qtab_at` returns lemma and the `Vec::with_capacity` output-empty step update
are in `proofs/JpegColorEnc.antt`.  Existing `rgba_channel` and top-level
`ColorEncOut` ensures remain proved.  Honest formal gap: the new fast
helpers carry totality/loop/writer-invariant contracts and are not
spec-equality-linked to the old recursive `ac_run_terms`/`rgbToYcbcrF`/
`quantISLOWF` specs (same shape as the optimized decoder fast paths); the
byte-identical outputs are checked by the unchanged verify hashes and the
exhaustive checks above.

Measured with `bench/purejpeg` O3 whole-program, 512x512 q90, 21 interleaved
rounds, `taskset -c 5` (2026-12-20; baseline `optcolorenc_bench_base` built
from `f349952`, final from this branch; same host/load conditions):
- `enc_color_pure` (4:4:4): baseline min 44.29 / median 45.41 ns/px ->
  final min 16.17 / median ~16.6 ns/px (p25 16.45; one 43.6 outlier under
  sibling load) = ~2.7x faster (median and min), ~2.8x vs baseline p25.
- `enc_gray_pure` unchanged in both binaries (~7.0 min / ~7.5 median ns/px),
  serving as the host-noise reference; `enc_color_pure` 4:2:0 was not in the
  bench harness, only its verify hashes/guards were checked.
- Breakdown after the changes (same harness, variant with AC loop skipped):
  sampling + `fdct_islow` + DC entropy ~10.4 ns/px (~65%), AC quant/entropy
  loop ~5.5 ns/px (~35%) at ~16 ns/px total (clean p25).  Remaining hotspots:
  RGB->YCbCr binary32 conversion + 3 blocks/MCU FDCT (fdct_islow still ~95
  ns/block = ~4.5 ns/px), the per-coefficient AC loop (`zigzag_nat`,
  quantize, branches/huff), and 4:2:0 still re-converting per component.
## 11. Color decoder render/placement overhead pass (branch `optdeccolor`)

Status date 2026-12-20, base HEAD `f349952`.  Sources touched: only
`src/jpegcolordec.rt`, `specs/JpegColorDec.antt`, `proofs/JpegColorDec.antt`
and loop-invariant records in `proofs/Invariants.antt`.  All existing public
ensures remain exact; new table build/lookup helpers carry predicate contracts
(`ZLutOut`/`ZLutAppendOut`) tying them to the existing `jdcolor.c` terms
(`rAdjZ`, `bAdjZ`, `gCbZ`, `gCrZ`), with manual `fill_gcb/gcr` and lookup
returns proofs plus the generic `ZLutOut_at` lemma.  `bazel build //:uhdr`
(verdict/proofs), `bazel run //:uhdr.dev`, and `verify/jpegcolordec` all pass;
all 4:2:0/4:4:4/4:2:2/4:4:0 fixtures remain byte-exact (diff_bytes=0).

Changes:
- `render_rows_420`: hoists Y/chroma row base offsets once per output row,
  reads through one-guard `flat_sample`/`colsum_rows` helpers (one compare per
  sample instead of the old per-axis product/overflow/column checks), writes
  through a single `store_rgba` helper over a pre-sized `vec![0u8; pix_bytes]`
  output (one guarded 4-byte store instead of four grow-checked `Vec::push`es),
  and replaces the chroma colsum index multiplications with precomputed bases.
- Fast row renderers for the other ratios: `render_rows_444` (direct flat
  planar reads), `render_rows_422` (h2v1 fancy filter with cached
  prev/current chroma columns), `render_rows_440` (h1v2 vertical fancy filter
  with hoisted row bases), dispatched once per image; generic `render_rows`
  remains for the `dw<=2` box-upsample fallback.
- RGB conversion: per-image 256-entry `i64` term tables built once per decode
  (`build_r_lut`/`build_b_lut`/`build_gcb_lut`/`build_gcr_lut`) and consumed by
  `rgb_from_luts`, replacing the four 64-bit multiplies per pixel with four
  table lookups and one G shift; exact output and proved equal to
  `yccRInt`/`yccGInt`/`yccBInt`.
- Block placement: `write_plane_block` fast path writes full in-bounds 8x8
  blocks as 8 guarded rows via `write_row8` (eight unrolled byte stores per
  row, one range guard per row instead of five per sample); hoists
  `mcu_x*h`/`mcu_y*v` out of the per-block loop and replaces the runtime
  `bi % h`/`bi / h` idivs with literal `/2`/`/` fast paths for h=1,2.
- Store guard in `store_rgba` simplified to one `len.saturating_sub(3)` compare.

Measured with `bench/purejpeg` O3 whole-program `dec_color_pure` on the same
512x512 q90 4:2:0 fixture (`color_bytes=86478`, `chk=2615`), 15 interleaved
rounds of the baseline binary (`f349952`) and this branch's binary, both
pinned with `taskset -c 5` in the same session (host load ~24-32 from sibling
worktrees compiling; min/median of per-process ns/px):

| Kernel | Build | min ns/px | med ns/px | med ms/img |
|---|---|---:|---:|---:|
| dec_color_pure 4:2:0 | baseline O3 | 13.602 | 14.050 | 3.683 |
| dec_color_pure 4:2:0 | optdeccolor O3 | **12.310** | **12.727** | **3.336** |

Delta: -1.29 ns/px min (-9.5%), -1.32 ns/px median (-9.4%), ~1.10x.  The
remaining pure colour decode is dominated by the still-symbol-by-symbol
canonical Huffman bit decode in `jpegbits`/`fill_ac_fast` (not included in
this branch; the sibling gray-decoder task's fast Huffman tables are expected
to merge separately), with `idct_islow` ~0.5 ns/px and the remaining per-sample
one-guard branches in the row renderers.  Generic fallback paths and the
table-build loop are unchanged/small; no `jpegbits.rt`, `jpeggraydec.rt` or
`jpegcolor.rt` edits were made.
## 12. 4:2:0 color encoder fast shared sampling (branch `enc420opt`)

Status date: 2026-12-20, branch `enc420opt`, base HEAD `7b3964e`.  Sources
touched: `src/jpegcolorenc.rt` and loop invariants in
`proofs/Invariants.antt` (plus new 32x32 / 33x17 4:2:0 verify cases and the
`enc_color420_pure` bench kernel).  `bazel run //:uhdr.dev` and
`bazel build //:uhdr` are green; all existing 4:4:4 and 4:2:0 hashes in
`verify/jpegcolorenc` are unchanged, and the new interior/mixed cases match
baseline (`32x32` hash `025ea515928b0e06`, `33x17` hash
`ab467590bcf69687`).

Changes:
- `encode_mcu_color_420` no longer calls per-component `encode_block_comp` /
  `encode_chroma_block_420` (which recomputed RGB->YCbCr for every sample and
  for every chroma component).  It now fills six reusable `JIBlock`s via
  `fill_blocks_color_420` and encodes them with the shared `encode_block_blk`
  (same fast quantizer/AC entropy/DC predictor path as 4:4:4).
- `fill_quadrant_color_420_interior` processes each 8x8 quadrant in 4x4
  chroma cells: four pixels are converted once each with the fast JFIF chain
  `rgb_to_ycbcr_fast`; the Y byte fills the quadrant Y block and the Cb/Cr
  bytes are averaged as `(b00 + b01 + b10 + b11 + 2) / 4` (existing rounding)
  into the matching cell of the 8x8 Cb/Cr blocks.  Interior MCUs
  (`x0 + 16 <= width && y0 + 16 <= height`) use direct slice reads with
  hoisted row bases; edge MCUs use `fill_quadrant_color_420_edge` with the
  same per-pixel conversion and `pixel_ycbcr_at` edge clamp.  No temporary
  `Color`/component recomputation remains on the active 4:2:0 path.
- The existing 4:4:4 `fill_blocks_color` / `encode_mcu_color` path is
  unchanged, and the old per-component 4:2:0 sampling helpers remain in the
  file but are no longer called by `encode_color_jpeg_420`.
- Fast chain equivalence (`rgb_to_ycbcr_fast` vs clamped `rgb_to_ycbcr`) was
  re-checked exhaustively over all 2^24 RGB triples in C (0 differences);
  exact 4:2:0 byte equality is checked by the verify hashes above.

Proofs: loop invariants for `fill_quadrant_color_420_interior` and
`fill_quadrant_color_420_edge` (`loop-cy`/`loop-cx` bounds and measures) are
added to `proofs/Invariants.antt`; the existing `encode_color_jpeg_420`
`ColorEncOut` proof and `rgba_channel`/`qtab_at` lemmas remain proved.  The
new fill helpers carry totality/read-bounds/edge-clamp contracts (same shape
as the fast 4:4:4 interior helper) and are not spec-equality-linked to the
old recursive block specs; byte identity is checked by verify.

Measured with `bench/purejpeg` O3 whole-program on the 512x512 q90 synthetic
RGBA fixture (`enc_color420_pure` kernel added to the harness), 15 interleaved
rounds of the pre-change baseline binary vs this branch's binary, both pinned
with `taskset -c 5` in the same session (host load ~6; unchanged kernels
`enc_gray_pure` and `enc_color_pure` 4:4:4 served as noise controls and both
binaries agreed within <1%):

| Kernel | Baseline min / med ns/px | enc420opt min / med ns/px | Change |
|---|---:|---:|---:|
| `enc_color420_pure` (4:2:0) | 26.354 / 26.431 | **9.639 / 9.696** | 2.73x min / 2.73x median (~-63%) |
| `enc_color_pure` (4:4:4, unchanged) | 13.687 / 13.922 | 13.831 / 13.911 | same |
| `enc_gray_pure` (host control) | 3.322 / 3.345 | 3.320 / 3.338 | same |

A separate earlier interleaved session under much heavier host load (~20)
gave the same direction and ratio (46.95 -> 20.53 ns/px, 2.29x) with the
unchanged controls matched, so the speedup is not a load artifact.  Output
bytes are unchanged on the 512x512 fixture too (`warm_len=105748`, 5-call
`len_sum=528740`, `chk=2360` identical before/after; pure 4:2:0 decode of
every verify fixture reports `diff_bytes=0` vs the libjpeg shim decode).  The
libjpeg 4:2:0 byte gap (3305 vs 3310 on the 64x48 fixture) remains due to
libjpeg's RGB conversion and fancy h2v2 downsampling, not addressed here.

## 12. After-optimization end-to-end pure JPEGR pipeline (branch `benchpure2`)

Status date: 2026-12-20, base/current HEAD `7b3964e`.  No `src/`, `specs/` or
`proofs/` changes; only the benchmark result/report files were refreshed
(`bench/purepipeline/last_run_summary.txt`, `bench/purepipeline/README.md`)
and this section.  Method and inputs are identical to section 10
(512x512 noisy synthetic SDR/HDR gradient, `s=8`, q90, realtime one-pass,
15 interleaved rounds rotating `o3` Rattle O3 whole-program vs `c` C++
libultrahdr v2.0.2, each process pinned with `taskset -c 5`;
1 warmup + `ITERS=5` timed calls per line).  `bench/purepipeline/run.sh` with
`SKIP_BUILD=1`, raw lines in
`/home/mgt/.hermes/cache/scratch/purepipeline_raw.txt`.  Current fixture line:
pure JPEGR `401157` B (was `399770` B in section 10), shim/libjpeg
`212694` B, C++ `399974` B.  Islow FDCT/Huffman wiring now makes the pure
4:4:4 encoder byte-identical to libjpeg for q90 fixtures (see the earlier
optimization sections), which plausibly explains the small pure stream-size
change vs section 10; the C++/shim streams are unchanged.

### 12.1 Measured end-to-end numbers (min/median of 15, same host session)

| Pipeline | Build/path | min ns/px | median ns/px | median ms/image | median ratio |
|---|---|---:|---:|---:|---|
| `enc_pure` | Rattle O3 whole-program | 51.115 | 52.361 | 13.726 | 5.27x slower shim; 1.30x slower C++ |
| `enc_shim` | Rattle O3 -> libjpeg shim | 9.650 | 9.941 | 2.606 | 1.0 |
| `enc_cpp` | C++ libultrahdr v2.0.2 | 39.474 | 40.180 | 10.533 | 4.04x slower shim |
| `dec_pure` | Rattle O3 whole-program | 68.942 | 70.315 | 18.433 | 1.41x slower shim; **1.07x faster C++** |
| `dec_shim` | Rattle O3 -> libjpeg shim | 48.394 | 49.728 | 13.036 | 1.0 |
| `dec_cpp` | C++ libultrahdr v2.0.2 | 71.777 | 75.144 | 19.698 | 1.51x slower shim |

- **Improvement vs section 10:** `enc_pure` median `211.489 -> 52.361` ns/px
  (**4.04x** faster; min `209.616 -> 51.115`, 4.10x); `dec_pure` median
  `122.807 -> 70.315` ns/px (**1.75x** faster; min `121.552 -> 68.942`,
  1.76x).  This wave closed the bulk of the encode gap and most of the decode
  gap reported in section 10.
- **Does pure beat C++/shim now?**  `dec_pure` now **beats C++** on both
  median (70.315 vs 75.144 ns/px, 1.07x faster) and min (68.942 vs 71.777,
  1.04x faster), but is still **1.41x slower than the shim driver**.  `enc_pure`
  does **not** beat either: it is still 5.27x slower than shim and 1.30x
  slower than C++ (median; min ratios 1.29x C++).  C++ encode/decode remain
  slower than the shim-only driver because they include libultrahdr conversion,
  gain-map and metadata pipeline work.

### 12.2 Component breakdown (Rattle O3; min/median ns per call, n=15)

One call per 512x512 pipeline image unless noted; median ms = median ns / 1e6.
Same definitions as section 10 (`enc_prepare` includes metadata + imggen;
`enc_imggen` is separately timed; `dec_apply` is shared by both drivers).

| Component | min ns/call | median ns/call | median ms/image | share of driver |
|---|---:|---:|---:|---:|
| `enc_prepare` | 648533.80 | 667049.80 | 0.667 | 4.86% of pure enc |
| `enc_imggen` | 640529.80 | 669147.60 | 0.669 | 4.88% (99.7% of prepare) |
| `enc_color_pure` | 12207140.80 | 12608663.60 | 12.609 | 91.86% of pure enc |
| `enc_gray_pure` | 51601.80 | 55096.00 | 0.055 | 0.40% of pure enc |
| `enc_finalize` | 66808.60 | 74755.40 | 0.075 | 0.54% of pure enc |
| `enc_color_shim` | 1224408.00 | 1291877.00 | 1.292 | shim enc colour stage |
| `enc_gray_shim` | 15101.40 | 15942.00 | 0.016 | shim enc grey stage |
| `dec_probe` | 177.11 | 185.99 | 0.0002 | negligible |
| `dec_color_pure` | 7274085.20 | 7462533.80 | 7.463 | 40.48% of pure dec |
| `dec_gray_pure` | 47622.80 | 52646.20 | 0.053 | 0.29% of pure dec |
| `dec_apply` | 10544403.20 | 10826456.00 | 10.826 | 58.73% of pure dec / 83.1% of shim dec |
| `dec_color_shim` | 1847192.80 | 1928382.00 | 1.928 | shim dec colour stage |
| `dec_gray_shim` | 20424.40 | 21563.60 | 0.022 | shim dec grey stage |

- `enc_color_pure`: median `54.541 ms -> 12.609 ms` (**4.33x** faster), now
  `48.1 ns/px` vs shim colour `4.93 ns/px` (still 9.76x slower per pixel;
  pure is 4:4:4/12288 blocks vs shim 4:2:0/6144).  `enc_color_pure` is still
  91.9% of pure encode, so the remaining encode gap is the colour encoder.
- `dec_color_pure`: median `21.550 ms -> 7.463 ms` (**2.89x** faster), now
  `28.47 ns/px` vs shim colour `7.36 ns/px` (3.87x slower, same 4:4:4 stream
  but shim is libjpeg-turbo).  Pure decode is now **dominated by the shared
  `dec_apply` (58.7%, 41.3 ns/px, ~10.83 ms/image)** rather than pure colour
  decode (40.5%); that is why end-to-end pure decode is only 1.41x behind shim
  and ahead of C++.
- Gray kernels are tiny at s=8 (64x64 gain map): pure gray enc 0.055 ms /
  13.45 ns/px vs shim 0.016 ms / 3.89 ns/px; pure gray dec 0.053 ms /
  12.85 ns/px vs shim 0.022 ms / 5.26 ns/px; both are <0.4% of end-to-end.
- Sum checks: pure encode components (`prepare` + `color` + `gray` +
  `finalize`, excluding separately-timed `imggen`) sum 13.406 ms vs E2E
  13.726 ms (+0.320 ms guard/returns); pure decode components sum 18.342 ms vs
  E2E 18.433 ms (+0.091 ms output `Vec`s).  Shim enc colour+gray 1.308 ms and
  shim dec `dec_apply` + colour/gray sum 12.777 ms vs shim E2E 13.036 ms
  (+0.259 ms allocations/copies).
- **Caveats:** host was heavily loaded during this run (load average ~29-32
  from sibling worktrees compiling; 12 vCPU).  Min-vs-median spread is ~1.2%
  for `enc_pure`, ~2% for `dec_pure`, ~1-5% for shim/C++, with one C++
  encode outlier at 58.87 ns/px and one shim encode outlier at 12.30 ns/px;
  treat min as cleaner and median as typical.  C++ baseline is directional
  (HLG 1010102 input, HalfFloat/LINEAR/FLT_MAX decode vs Rattle RGBA8888/
  LINEAR/weight 1.0) as in section 10.  Dev-build instability note from
  section 10 was not retested; only the O3 whole-program build is reported.
  Sanity: `verify/purerun:purerun_verify` exited 0 with
  `pure_vs_shim exact` and `guards_ok=true`; `bazel build //:uhdr
  //bench/purepipeline:purepipeline_perf --jobs=1` completed green.

## 13. `apply_gainmap_rgba8888` linear-path optimization (branch `optapply`)

Status date: 2026-12-20, worktree HEAD `a5bc6c4` plus apply-path changes in
`src/imapply.rt` (no codec-source changes).  Scope: the RGBA8888 LINEAR apply
kernel `imapply::apply_gainmap_rgba8888`, which section 12 measured as 58.7%
of pure decode (`dec_apply` ~10.83 ms/image).  Method: same 512x512 s=8 q90
`//bench/purepipeline:purepipeline_perf` fixture, 15 interleaved pinned-core
(`taskset -c 5`) rounds alternating the pre-change baseline binary
(`pp_base_optapply`) and the post-change O3 binary (`pp_final`); both
reported `bad=0`, `chk=2640` for `dec_apply` / `dec_pure` (bit-identical
checksum) and `chk=2650` for `dec_color_pure`.

### 13.1 What changed in the linear apply path

- Hoisted per-column bilinear geometry (`x0`, `x1`, `fx`) into three parallel
  precomputed slices (`xt0`, `xt1`, `xtf`, via `make_x_geom` / `fill_x_table`)
  and carried row byte bases `y0*gm_w` / `y1*gm_w` in `GainRowGeom`; the row
  sampler now reads gain-map bytes directly with proved bounds (`XGeomOut`,
  `XTableOut`, `GainRowPreOut`) instead of recomputing coordinate/floor/index/
  frac per pixel.
- Removed redundant per-operation canonical-NaN wrappers where proved
  equivalent: `bilinear_coord_fast`, `gain_factor_pre`'s log-boost/scaled
  arithmetic, `quant_u8_pre`; kept/restored canonicalization at the public
  `bilinear_channel_fast`, `apply_factor_pre` and `bilinear_frac_fast`
  boundaries where the specs require exact canonical Float values.
- Added the same-gamut identity branch in `apply_pixel_pre` using
  `output_linear_pre_ident` (canonicalize + linear clamp, skip the generic
  gamut-conversion dispatch) and kept direct slice writes / preallocated
  output capacity.  No weakened contracts or axioms; `//:uhdr` theorem,
  `//bench/purepipeline:purepipeline_perf`, `verify/purerun:purerun_verify`
  and `verify/decrun:decrun_verify` are green; `purerun_verify` reports
  `pure_vs_shim exact=1024/1024` and `exact=884/884` (`guards_ok=true`).

### 13.2 Measured before/after (min / median of 15, pinned core 5)

| Metric | Baseline min | Baseline med | Optimized min | Optimized med | Change |
|---|---:|---:|---:|---:|---|
| `E2E dec_pure` ns/px | 69.390 | 69.525 | 49.433 | 49.481 | 1.405x faster (-20.04 ns/px) |
| `E2E dec_pure` ms/image | — | 18.225 | — | 12.971 | -5.254 ms |
| `COMP dec_apply` ns/px | 39.557 | 39.718 | 19.438 | 19.488 | **2.038x faster** (-20.23 ns/px) |
| `COMP dec_apply` ms/image | — | 10.412 | — | 5.109 | -5.303 ms |
| `COMP dec_color_pure` ns/px | 29.653 | 29.726 | 29.642 | 29.728 | unchanged |
| `COMP dec_gray_pure` ns/px | 0.165 | 0.173 | 0.165 | 0.171 | unchanged |

- `dec_apply` median per image fell `10.412 -> 5.109 ms` (**2.04x**); endpoints
  `dec_pure` median `69.525 -> 49.481 ns/px` (**1.41x**), with pure color
  decode unchanged at `7.79 ms/image`.  In the optimized breakdown
  `dec_color_pure` is ~60.1% and `dec_apply` ~39.4% of pure decode, so the
  apply path is no longer an absolute majority; pure color decode is now the
  dominant kernel.
- Earlier single-change probes on the same harness (not committed):
  dropping `exp2_f32` in gain boost (~3.9 ns/px, changes `chk` to 2595) and
  replacing `bilinear_channel_fast` with its `s00` tap (~2.6 ns/px) show the
  remaining apply costs are dominated by `exp2` gain boost, bilinear channel
  blend, and the safe identity-path canonicalize+linear-clamp
  (`output_linear_pre_ident` cost ~2.6 ns/px vs raw direct write).
- `purerun_verify` cases 16x16 and 17x13 both exit 0 with identical pure vs
  shim buffers; benchmark fixture checksum `chk=2640` matches baseline.

## 14. End-to-end pure JPEGR pipeline after the newest optimization wave (branch `benchpure3`)

Status date: 2026-12-20, worktree HEAD `60967ca` (branch `benchpure3`).  No
`src/`, `specs/` or `proofs/` changes in this change; only the measured
numbers/report (`bench/purepipeline/last_run_summary.txt`,
`bench/purepipeline/README.md`, this section).  Fresh O3 whole-program build
of `//bench/purepipeline:purepipeline_perf` (Bazel under
`systemd-run --user --scope --collect --unit=b-benchpure3 -p MemoryMin=10G`,
`--jobs=1`) and fresh g++ `-O3` C++ baseline (`libuhdr.a` v2.0.2) timed on
the same 512x512 s=8 q90 fixture (realtime one-pass, XMP off, luminance on,
base-cg on), 15 interleaved rounds pinned to core 5 with
`SKIP_BUILD=1 ./bench/purepipeline/run.sh
/home/mgt/.hermes/cache/scratch/purepipeline_raw_60967ca.txt`.  Since the
section 12 measurement (`7b3964e`) the tree includes the 4:2:0 fast sampling,
counted IDCT and gray/bit-writer waves plus 8-lane SIMD apply (#104), 8-lane
integer RGB->YCbCr / combined Huffman (#101), counted color render (#103) and
the related proof commits.

### 14.1 Measured end-to-end numbers (min/median of 15, pinned core 5)

| Pipeline | Build | min ns/px | median ns/px | median ms/img | time ratio vs shim (med) | time ratio vs C++ (med) |
|---|---|---:|---:|---:|---:|---:|
| `enc_pure` | Rattle O3 | 33.822 | 34.144 | 8.951 | 4.12x slower | **0.965x (1.04x faster)** |
| `enc_shim` | Rattle O3 | 7.943 | 8.295 | 2.174 | 1.00x | 0.234x (4.27x faster) |
| `enc_cpp` | C++ libultrahdr | 34.412 | 35.375 | 9.273 | 4.27x slower | 1.00x |
| `dec_pure` | Rattle O3 | 39.176 | 39.736 | 10.417 | 2.06x slower | **0.572x (1.75x faster)** |
| `dec_shim` | Rattle O3 | 19.224 | 19.299 | 5.059 | 1.00x | 0.278x (3.60x faster) |
| `dec_cpp` | C++ libultrahdr | 67.767 | 69.516 | 18.223 | 3.60x slower | 1.00x |

- **Does `enc_pure` beat C++/shim now?**  It **beats C++** on both median
  (34.144 vs 35.375 ns/px, 1.04x faster; 8.951 vs 9.273 ms/img) and min
  (33.822 vs 34.412, 1.02x faster), but is still **4.12x slower than the
  shim driver** (median; 4.26x on min).  This is the first end-to-end
  measurement here where pure encode is ahead of the C++ v2.0.2 baseline.
- **`dec_pure` margin:** 39.736 ns/px (10.417 ms/img) is **1.75x faster than
  C++** (69.516 ns/px, 18.223 ms/img; min 67.767 vs 39.176, 1.73x faster)
  and **2.06x slower than the shim driver** (19.299 ns/px, 5.059 ms/img; min
  2.04x slower).

Versus section 12 (`7b3964e`, same fixture/session methodology):

| Pipeline | section 12 med ns/px | section 14 med ns/px | Change |
|---|---:|---:|---:|
| `enc_pure` | 52.361 | 34.144 | **1.53x faster** (-18.217 ns/px) |
| `enc_shim` | 9.941 | 8.295 | 1.20x faster (host-load drift) |
| `enc_cpp` | 40.180 | 35.375 | 1.14x faster (host-load drift) |
| `dec_pure` | 70.315 | 39.736 | **1.77x faster** (-30.579 ns/px) |
| `dec_shim` | 49.728 | 19.299 | **2.58x faster** (shared SIMD apply) |
| `dec_cpp` | 75.144 | 69.516 | 1.08x faster (host-load drift) |

The unchanged shim-encode/C++ endpoints moved 8-20% between sessions, so
cross-session absolute deltas include host-load drift; the pure-vs-comparator
ratios within this session are the robust comparison.  `dec_shim` also drops
from the shared `dec_apply` acceleration (it calls the same pure apply).

### 14.2 Component breakdown (Rattle O3; min/median ns per call, n=15)

One call per 512x512 pipeline image unless noted; median ms = median ns / 1e6;
ns/px = median ns / 262144.

| Component | min ns/call | median ns/call | median ms/image | ns/px | share of driver |
|---|---:|---:|---:|---:|---:|
| `enc_prepare` | 634345.80 | 643168.40 | 0.643 | 2.453 | 7.18% of pure enc |
| `enc_imggen` | 632486.20 | 637792.80 | 0.638 | 2.433 | 99.2% of prepare |
| `enc_color_pure` | 8077158.20 | 8125482.00 | 8.125 | 30.996 | 90.78% of pure enc |
| `enc_gray_pure` | 48929.80 | 54299.60 | 0.054 | 0.207 | 0.61% of pure enc |
| `enc_finalize` | 25109.20 | 29769.40 | 0.030 | 0.114 | 0.33% of pure enc |
| `enc_color_shim` | 1189656.80 | 1199006.00 | 1.199 | 4.574 | shim enc colour stage |
| `enc_gray_shim` | 14806.60 | 15013.40 | 0.015 | 0.057 | shim enc gray stage |
| `dec_probe` | 173.12 | 175.00 | 0.0002 | ~0 | negligible |
| `dec_color_pure` | 7108102.60 | 7155434.20 | 7.155 | 27.296 | 68.69% of pure dec |
| `dec_gray_pure` | 45984.40 | 50499.20 | 0.050 | 0.193 | 0.48% of pure dec |
| `dec_apply` | 3130180.40 | 3144411.80 | 3.144 | 11.995 | 30.19% of pure dec / 62.1% of shim dec |
| `dec_color_shim` | 1827077.20 | 1838518.20 | 1.839 | 7.013 | shim dec colour stage |
| `dec_gray_shim` | 20255.80 | 20544.60 | 0.021 | 0.078 | shim dec gray stage |

- `enc_color_pure`: median `12.609 ms -> 8.125 ms` (**1.55x** faster vs
  section 12), now `30.996 ns/px` vs shim colour `4.574 ns/px` (6.78x slower
  per pixel, down from 9.76x; pure is 4:4:4/12288 blocks vs shim 4:2:0/6144).
  It is still 90.8% of pure encode; the remaining encode gap is the colour
  encoder.  `enc_finalize` also fell `0.075 -> 0.030 ms` (2.51x).
- `dec_color_pure`: median `7.463 ms -> 7.155 ms` (1.04x faster vs section
  12; `28.47 -> 27.296 ns/px`), still 3.89x slower per pixel than shim colour
  (`7.013 ns/px`; same 4:4:4 stream, shim is libjpeg-turbo).  Pure color
  decode is 68.7% of pure decode and remains the dominant pure decode kernel.
- `dec_apply`: median `10.826 ms -> 3.144 ms` (**3.44x** faster vs section
  12; `41.3 -> 11.995 ns/px`, matching the #104 apply work from the section
  13 baseline `19.488 ns/px`).  At 30.2% of pure decode it is no longer the
  majority; the shared apply is also why shim end-to-end dropped to 5.059 ms.
- Gray kernels are tiny at s=8 (64x64 gain map): pure gray enc 0.054 ms /
  0.207 ns/px vs shim 0.015 ms / 0.057 ns/px; pure gray dec 0.050 ms /
  0.193 ns/px vs shim 0.021 ms / 0.078 ns/px; each is <0.7% of end-to-end.
- Sum checks: pure encode components (`prepare` + `color` + `gray` +
  `finalize`, excluding separately-timed `imggen`) sum 8.853 ms vs E2E
  8.951 ms (+0.098 ms guard/returns); pure decode components sum 10.351 ms
  vs E2E 10.417 ms (+0.066 ms output `Vec`s); shim enc `prepare` + colour +
  gray + finalize 1.887 ms vs shim E2E 2.174 ms (+0.287 ms allocations/copies);
  shim dec `apply` + colour + gray + probe 5.004 ms vs shim E2E 5.059 ms
  (+0.055 ms allocations/copies).
- **Caveats:** host load at run start was ~4.3/5.6/8.1 (1/5/15-min) with a
  sibling worktree Bazel build active (much lighter than section 12's ~29-32,
  hence the 8-20% drift on untouched shim-encode/C++ endpoints).  Pure
  rounds had a few scheduler outliers: `enc_pure` 36.61 and 69.28 ns/px
  (other 13 rounds 33.82-34.32), `dec_pure` 43.39, 61.64 and 88.42 ns/px
  (other 12 rounds 39.18-40.05); min and median are both reported, typical
  spread is <2%.  C++ baseline is directional exactly as in sections 10/12:
  HDR intent packed as 32bppRGBA1010102/HLG (the C++ API rejects RGBA8888 HDR
  intent), decoder defaults 64bppRGBAHalfFloat/LINEAR/FLT_MAX boost vs Rattle
  RGBA8888/LINEAR/weight 1.0; stream sizes C++ 399974 B, pure 401157 B (both
  4:4:4 main JPEGs), shim 212694 B (4:2:0).  Fixture checks: all benchmark
  lines report `bad=0`; `chk=2360` for encode and C++ decode, `chk=2640` for
  pure decode, `chk=2635` for shim decode, and lengths (`pure_bytes=401157`,
  `shim_bytes=212694`, `cpp_bytes=399974`) match section 12.
  `verify/purerun:purerun_verify` exited 0 with `PURERUN 16x16 ... exact=1024`,
  `PURERUN 17x13 ... exact=884`, `guards_ok=true`; `bazel build //:uhdr
  //bench/purepipeline:purepipeline_perf --jobs=1` completed green.

## 15. End-to-end pure JPEGR pipeline after #108/#109 (branch `benchpure4`)

Status date: 2026-12-20, worktree HEAD `bfce08a` (branch `benchpure4`).  No
`src/`, `specs/` or `proofs/` changes in this change; only the measured
numbers/report (`bench/purepipeline/last_run_summary.txt`,
`bench/purepipeline/README.md`, this section).  Fresh O3 whole-program build
of `//bench/purepipeline:purepipeline_perf` together with `//:uhdr` and
`//verify/purerun:purerun_verify` (Bazel under
`systemd-run --user --scope --collect --unit=b-benchpure4 -p MemoryMin=10G`,
`--jobs=1`; 275 actions, 995 s) and fresh g++ `-O3` C++ baseline (`libuhdr.a`
v2.0.2) timed on the same 512x512 s=8 q90 fixture (realtime one-pass, XMP off,
luminance on, base-cg on), 15 interleaved rounds pinned to core 5 with
`SKIP_BUILD=1 ./bench/purepipeline/run.sh
/home/mgt/.hermes/cache/scratch/purepipeline_raw_bfce08a_r2.txt`.  Since the
section 14 measurement (`60967ca`/`648229a`) the tree includes explicit 8-lane
non-identity gamut/clamp/quantise apply fusion (#108, `dec_apply`
3.132->2.723 ms, `dec_pure` 39.14->37.54 in the isolated branch bench),
batched 64-bit bit-writer accumulator/amplitude tables for gray/color entropy
(#109: gray 3.319->3.105, color 12.846->12.444, 4:2:0 8.072->7.866 ns/px),
plus the counted-loop vectorisable FDCT pass and finite-cast/RGB render proofs.

### 15.1 Measured end-to-end numbers (min/median of 15, pinned core 5)

| Pipeline | Build | min ns/px | median ns/px | median ms/img | time ratio vs shim (med) | time ratio vs C++ (med) |
|---|---|---:|---:|---:|---:|---:|
| `enc_pure` | Rattle O3 | 30.791 | 31.064 | 8.143 | 3.76x slower | **0.883x (1.13x faster)** |
| `enc_shim` | Rattle O3 | 8.046 | 8.265 | 2.167 | 1.00x | 0.235x (4.26x faster) |
| `enc_cpp` | C++ libultrahdr | 34.012 | 35.187 | 9.224 | 4.26x slower | 1.00x |
| `dec_pure` | Rattle O3 | 37.748 | 38.077 | 9.982 | 2.14x slower | **0.543x (1.84x faster)** |
| `dec_shim` | Rattle O3 | 17.651 | 17.759 | 4.655 | 1.00x | 0.253x (3.95x faster) |
| `dec_cpp` | C++ libultrahdr | 68.268 | 70.172 | 18.395 | 3.95x slower | 1.00x |

- **`enc_pure` vs C++/shim:** 31.064 ns/px (8.143 ms/img) is **1.13x faster
  than C++** (35.187 ns/px, 9.224 ms/img; min 30.791 vs 34.012, 1.10x faster)
  and **3.76x slower than the shim driver** (8.265 ns/px, 2.167 ms/img; min
  3.83x slower).  It beats C++ on both median and min.
- **`dec_pure` vs C++/shim:** 38.077 ns/px (9.982 ms/img) is **1.84x faster
  than C++** (70.172 ns/px, 18.395 ms/img; min 37.748 vs 68.268, 1.81x faster)
  and **2.14x slower than the shim driver** (17.759 ns/px, 4.655 ms/img; min
  2.14x slower).

Versus section 14 (`60967ca`, same fixture/methodology):

| Pipeline | section 14 med ns/px | section 15 med ns/px | Change |
|---|---:|---:|---:|
| `enc_pure` | 34.144 | 31.064 | **1.10x faster** (-3.080 ns/px) |
| `enc_shim` | 8.295 | 8.265 | 1.00x flat |
| `enc_cpp` | 35.375 | 35.187 | 1.01x flat |
| `dec_pure` | 39.736 | 38.077 | **1.04x faster** (-1.659 ns/px) |
| `dec_shim` | 19.299 | 17.759 | 1.09x faster (shared fused apply, #108) |
| `dec_cpp` | 69.516 | 70.172 | 0.99x flat |

The unchanged comparators in this run are within ~1% of section 14 except
`dec_shim` (-8%, expected: it executes the same pure `dec_apply`), so the
comparator drift is much smaller than in section 14 and the pure gains are
not explained by host load.

### 15.2 Component breakdown (Rattle O3; min/median ns per call, n=15)

One call per 512x512 pipeline image unless noted; median ms = median ns / 1e6;
ns/px = median ns / 262144.

| Component | min ns/call | median ns/call | median ms/image | ns/px | share of driver |
|---|---:|---:|---:|---:|---:|
| `enc_prepare` | 636588.80 | 643580.40 | 0.644 | 2.455 | 7.90% of pure enc |
| `enc_imggen` | 633901.80 | 641655.80 | 0.642 | 2.448 | 99.7% of prepare |
| `enc_color_pure` | 7254882.60 | 7320932.80 | 7.321 | 27.927 | 89.90% of pure enc |
| `enc_gray_pure` | 44921.60 | 48539.20 | 0.049 | 0.185 | 0.60% of pure enc |
| `enc_finalize` | 26657.40 | 28326.00 | 0.028 | 0.108 | 0.35% of pure enc |
| `enc_color_shim` | 1190537.00 | 1210024.80 | 1.210 | 4.616 | shim enc colour stage |
| `enc_gray_shim` | 14809.40 | 15014.80 | 0.015 | 0.057 | shim enc gray stage |
| `dec_probe` | 175.12 | 179.78 | 0.0002 | ~0 | negligible |
| `dec_color_pure` | 7120213.60 | 7172176.60 | 7.172 | 27.360 | 71.85% of pure dec |
| `dec_gray_pure` | 45688.20 | 50503.60 | 0.051 | 0.193 | 0.51% of pure dec |
| `dec_apply` | 2717891.00 | 2727218.20 | 2.727 | 10.404 | 27.32% of pure dec / 58.6% of shim dec |
| `dec_color_shim` | 1819412.40 | 1835123.60 | 1.835 | 7.000 | shim dec colour stage |
| `dec_gray_shim` | 20180.00 | 20498.60 | 0.020 | 0.078 | shim dec gray stage |

- **#108 apply fusion is visible:** `dec_apply` median `3.144 ms -> 2.727 ms`
  (**1.15x** faster vs section 14; `11.995 -> 10.404 ns/px`, -0.417 ms),
  matching the branch-level 3.132->2.723 ms measurement.  It lowers both
  `dec_pure` (38.077 ns/px) and `dec_shim` (17.759 ns/px), which shares the
  pure apply; apply is now 27.3% of pure decode and 58.6% of shim decode.
- **#109 bit-writer batching:** isolated kernels gained 3.2% gray / 3.1%
  colour / 2.6% 4:2:0; at end-to-end stage level `enc_gray_pure` fell
  `0.054 ms -> 0.049 ms` (1.12x; 64x64 gain map, 11.85 ns/gain px) while
  `enc_color_pure` fell `8.125 ms -> 7.321 ms` (1.11x, -0.805 ms; `27.927
  ns/px`), larger than the isolated entropy-kernel delta and partly run
  noise.  `dec_gray_pure` (0.051 ms) and `dec_color_pure` (7.172 ms, 1.00x vs
  section 14, 27.360 ns/px) are flat, consistent with #109 targeting the
  encoder bit-writer and #108 targeting decode apply.
- **Colour stages vs shim:** pure colour encode is 6.05x slower per pixel
  than shim colour (was 6.78x; pure is 4:4:4/12288 blocks vs shim 4:2:0/6144);
  pure colour decode is 3.91x slower per pixel than shim colour (was 3.89x;
  both 4:4:4, shim is libjpeg-turbo).  Pure colour encode remains 89.9% of
  pure encode and pure colour decode 71.9% of pure decode, so the remaining
  end-to-end gaps are dominated by those two kernels.
- Gray kernels at s=8 (64x64 gain map) are tiny: pure gray encode 0.049 ms
  (0.185 ns/px) vs shim 0.015 ms (0.057 ns/px); pure gray decode 0.051 ms
  (0.193 ns/px) vs shim 0.020 ms (0.078 ns/px); each <0.7% of end-to-end.
- Sum checks: pure encode components (`prepare` + `color` + `gray` +
  `finalize`, excluding separately-timed `imggen`) sum 8.041 ms vs E2E
  8.143 ms (+0.102 ms guard/returns); pure decode components sum 9.950 ms vs
  E2E 9.982 ms (+0.032 ms output `Vec`s); shim enc `prepare` + colour + gray
  + finalize 1.897 ms vs shim E2E 2.167 ms (+0.270 ms allocations/copies);
  shim dec `apply` + colour + gray + probe 4.583 ms vs shim E2E 4.655 ms
  (+0.072 ms allocations/copies).
- **Caveats:** host load at run start was ~13.5/27.3/25.7 (1/5/15-min) with
  sibling worktree Bazel proof builds (`rattle`) active; an earlier 15-round
  run at load ~29/36/28 was discarded as load-disturbed (all endpoints
  inflated: `enc_pure` 34.125, `dec_pure` 41.815, `enc_cpp` 39.645,
  `dec_cpp` 75.734 ns/px, `dec_apply` 2.962 ms).  In the reported run each
  endpoint had 1-3 scheduler outliers (e.g. `enc_pure` 64.31/67.45,
  `dec_pure` 55.56/83.46, `enc_cpp` 80.73/84.21, `dec_cpp` 94.64/123.01/123.58
  ns/px; typical rounds <2-3% spread), hence min and median are both
  reported.  C++ baseline is directional exactly as in sections 10/12/14:
  HDR intent packed as 32bppRGBA1010102/HLG (the C++ API rejects RGBA8888 HDR
  intent), decoder defaults 64bppRGBAHalfFloat/LINEAR/FLT_MAX boost vs Rattle
  RGBA8888/LINEAR/weight 1.0; stream sizes C++ 399974 B, pure 401157 B (both
  4:4:4 main JPEGs), shim 212694 B (4:2:0).  Fixture checks: all benchmark
  lines report `bad=0`; `chk=2360` for the encode lines and C++ encode,
  `chk=2640` for pure decode, `chk=2635` for shim decode, `chk=1800` for C++
  decode; lengths (`pure_bytes=401157`, `shim_bytes=212694`, `cpp_bytes=399974`)
  match section 12/14.  `bazel-bin/verify/purerun/purerun_verify` exited 0
  with `PURERUN 16x16 encode=Some len=3123 probe_stage=0`, `pure_vs_shim
  exact=1024`, `PURERUN 17x13 encode=Some len=3117 probe_stage=0`,
  `pure_vs_shim exact=884`, `guards_ok=true`; `bazel build //:uhdr
  //bench/purepipeline:purepipeline_perf //verify/purerun:purerun_verify
  `--jobs=1` completed green.

## 16. Pure pipeline default 4:2:0 primary (`pure420`, 2026-12-20)

- Master: `fca1a79` + `pure420` branch.  `purerun` gains
  `encode_jpegr_full_pure_420` (primary via pure 4:2:0 encoder); verify and
  bench cover both the new 420 default (`enc_pure`/`dec_pure`) and the 4:4:4
  regression (`enc_pure_444`/`dec_pure_444`).  512x512 s=8 q=90, 15 interleaved
  pinned-core rounds, host loaded by sibling worktrees (relative comparisons
  reliable; see raw `/home/mgt/.hermes/cache/scratch/purepipeline_raw420.txt`).
- **End-to-end median (min) ns/px**: `enc_pure` 18.884 (18.788) =
  4.950 ms/img, **1.77x faster than C++** (33.411 / 8.759 ms), 2.37x slower
  than shim (7.980 / 2.092 ms).  `dec_pure` 24.301 (24.218) = 6.370 ms/img,
  **2.77x faster than C++** (67.311 / 17.645 ms), 1.43x slower than shim
  (17.043 / 4.468 ms).  4:4:4 pure variants remain: `enc_pure_444` 30.760
  (8.064 ms), `dec_pure_444` 36.982 (9.695 ms).
- **Stream size**: pure 420 213046 B vs shim 212694 B, C++ 399974 B (4:4:4),
  pure 444 401157 B.  Fixture checks `bad=0`; lengths as above.
- **Breakdown med**: `enc_color_pure420` 4.135 ms (4.135/4.950 = 83.5% of pure
  420 encode), `enc_prepare` 0.665, gray 0.046, finalize 0.027;
  `dec_color_pure420` 3.769 ms, `dec_apply` 2.563 ms, gray 0.045 (sum 6.377
  vs E2E 6.370).
  (Enc 444 component 7.282 ms in this run; dec 444 component 7.093 ms.)
- **Verification**: `verify/purerun` exit 0 — 420 16x16 len=2942, 17x13
  len=2983; both pure-vs-shim exact 1024/1024 and 884/884; 444 len=3123/3117
  exact too; `guards_ok=true`.  `verify/jpegcolorenc` hashes unchanged,
  `simd_rgb_exhaustive_2p24_bad=0`.  Full `//:uhdr` build green.
- **Why**: libultrahdr's normal primary JPEG is 4:2:0; pure 420 cuts stream
  from 401157 to 213046 B (matching shim) and halves color encode/decode
  cost (444 encode 7.28 ms -> 420 4.14 ms; 444 decode 7.09 -> 3.77 ms),
  making end-to-end pure enc/dec 1.77x / 2.77x faster than C++ while keeping
  pure-encoded->pure-decoded bytes identical to libjpeg-shim decode of the
  same pure stream.  Caveat (as before): C++ baseline is directional
  (1010102/HLG HDR pack, HalfFloat/LINEAR/FLT_MAX decode vs Rattle
  RGBA8888/LINEAR/weight 1.0).

## 17. Core gainmap generation raw-arithmetic fast path (branch `genopt2`)

Status date: 2026-12-20, branch `genopt2`, base HEAD `42c4abb`. Sources
touched: `src/gain.rt`, `src/gainflow.rt`, `src/imggen.rt`, plus proof entries
in `proofs/GainF.antt`, `proofs/GainFlow.antt`, `proofs/ImgGen.antt`.
New microbenchmark package `bench/gengain/` (`gengain_perf`, unproved O3
whole-program, `proved=False`, `cc_deps=[]`).  No sampler/pixloop code or
spec contracts changed; all public `EncodeGainScaledOut`/`GenerateGainEncodedOut`/
`GenMapOut`/`GenMultiMapOut` ensures remain exact and proved
(`bazel build //:uhdr //bench/gengain:gengain_perf
//verify/purerun:purerun_verify --jobs=1` green; `bazel run //:uhdr.dev`
passes; `verify/purerun` exits 0 with all 420/444 cases exact and
`guards_ok=true`).

Profiling (512x512 SDR/HDR synthetic gradient, s=8 -> 64x64 = 4096 map px,
also 6000x5000 -> 750x625 = 468750 map px; 10 / 2 iterations; min/median of
15 interleaved runs alternating pre-change and post-change direct-CLI
unproved O3 whole-program binaries, pinned core 9):

| Metric | Baseline min / med | Optimized min / med | Median change |
|---|---:|---:|---:|
| `gen_gainmap_rgba8888` 512 ns/map px | 162.55 / 173.98 | 154.34 / 168.12 | 1.035x (0.713 -> 0.689 ms/img) |
| `gen_gainmap_rgba8888_multi` 512 ns/map px | 198.63 / 217.66 | 179.56 / 196.45 | 1.108x (0.892 -> 0.805 ms/img) |
| `sample_rgba8888_lut` alone 512 ns/map px | 126.20 / 136.67 | 123.69 / 132.99 | unchanged (noise; sampler untouched) |
| `generate_gain_encoded_scalar_pre` math-only 512 ns/map px | 28.20 / 30.85 | 22.69 / 24.72 | -6.1 ns/px absolute |
| `gen_gainmap_rgba8888` 6000x5000 ns/map px | 160.79 / 172.47 | 154.97 / 168.06 | 1.026x (80.8 -> 78.8 ms) |
| `gen_gainmap_rgba8888_multi` 6000x5000 ns/map px | 199.45 / 214.93 | 182.21 / 195.90 | 1.097x (100.7 -> 91.8 ms) |

Sampling is ~72% of the one-channel cost (~124 ns/map px for the two 8x8
boxes, 128 base pixels) and the raw math change accounts for ~6 ns (single) /
~18 ns (three channels).  The generated bytes are bit-identical at both sizes:
FNV hashes of the warmed maps match baseline (`gen_gainmap_rgba8888` 512
`6650674380319650341`, 30 MP `13339969988867063858`; multi 512
`1832893517442980965`, 30 MP `1339542695633568050`).  A direct
`prepare_encode` microbenchmark (512x512 s=8 realtime one-pass, 15 paired
runs) gives median `693451 -> 672598` ns/call (1.031x; `enc_prepare` is
~99% imggen) with the same map hash.

Changes:
- `src/gain.rt`: new internal raw helpers (`raw_of`, `canon_f32`, `add_raw`,
  `sub_raw`, `mul_raw`, `div_raw`) and `encode_gain_with_pre_fast` /
  `encode_gain_scaled_pre_fast`; they keep the exact same expression order
  (ratio, clamps, log2, subtract/divide by hoisted span, powf, `* 255`) but
  canonicalise only at the spec boundaries (subtraction input and final
  `* 255` result) instead of every intermediate binary32 operation.  Raw
  helpers and fast functions carry `#[inline(always)]`.  Raw wrappers use
  `MaybeNan` operations with `raw_of` (no per-op NaN branch) and exact
  `EncodeGainOut`/`EncodeGainScaledOut` ensures; proofs in `proofs/GainF.antt`
  (`gain-encode_gain_scaled_pre_fast-returns`) use the existing `mul` blind
  identities.
- `src/gainflow.rt`: `generate_gain_encoded_scalar_pre_fast` computes nits
  luma with `canon_f32(mul_raw(luma, factor))` and calls the fast scaled
  encoder; exact `GenerateGainEncodedOut` ensured; proof added in
  `proofs/GainFlow.antt` reusing `luma_value` and `mul_forget_nan`.
- `src/imggen.rt`: `gen_pixel` and `gen_multi_channel` call the fast flow;
  only the called-step name changed in `proofs/ImgGen.antt`.  No weakened
  contracts or axioms; new public declarations only add the fast helpers.

Remaining:
- Sampling (`sample_rgba8888_lut`) is already near scalar optimum (~0.8 ns
  per base sample); scratch experiments with 3-byte direct reads + hoisted
  geometry/incremental offsets/unrolled s=8 loops were equal or slower
  (110-120 vs 106-115 ns/map px), and `f32x4::gather_or` RGB accumulation was
  ~2x slower due to scalar gather lowering.  8-lane across map pixels still
  needs a real gather instruction or strided-load path.
- Per-pixel math still calls `powf` even when `gamma == 1` (e.g. the pipeline
  fixture); bypassing it saves ~10-11 ns/map px per channel in scratch
  measurements, but `EncodeGainOut` has no gamma==1 branch (unlike
  `GainFactorOut`), so it needs a proved `Near32 (elemPowf x kOneF) x`
  elementary-model lemma or a speculative split; not added here.
- Recursion-to-while rewrites in `gen_row`/`gen_rows` measured no clear win
  in the unproved harness (tail-call/loop codegen already good); left as is.

## 18. Full benchmark refresh on master after encfast3/4, decfast3/4, applyrem and bake parity (branch `bench4`)

Status date: 2026-12-20, worktree HEAD `b5fbaea` (branch `bench4`, base
master).  No `src/`, `specs/`, `proofs/` or benchmark source changes in this
task: numbers/documentation only (`notes/perf-plan.md`,
`bench/purepipeline/README.md` + `last_run_summary.txt`,
`bench/purejpeg/README.md` + `last_run_summary.txt`).  This is the first full
refresh after the master optimization wave: #136/#138 encfast3/4, #135
decfast3, #141 decfast4, #130 applyrem, #132/#139 bake parity, #134 genopt2.
Build (repo convention, `--jobs=1`):
`systemd-run --user --scope --collect --unit=b-bench4 -p MemoryMin=10G bash -c
'cd /home/mgt/projects/libultrahdr-bench4 && bazel build //:uhdr
//bench/purepipeline:purepipeline_perf //bench/purejpeg:purejpeg_perf
//bench/purejpeg:purejpeg_perf_dev //bake:bake_cli
//verify/purerun:purerun_verify --jobs=1'` completed green (`//:uhdr` theorem
and typing checked; all bench/bake/verify binaries built; `purerun_verify`
retrieved from cache, 14 actions).  Methodology as sections 15/16: 512x512
synthetic RGBA/SDR/HDR gradient, s=8, q=90, realtime one-pass, XMP off,
luminance on, base-cg on; 15 interleaved pinned-core (core 5) rounds of the O3
whole-program Rattle harness, the g++ `-O3` C++ baseline (static `libuhdr.a`
v2.0.2) and the libjpeg shim drivers, summary via `run.sh`; standalone
`bench/purejpeg` 15 interleaved rounds of O3/dev/C-shim/direct-libjpeg;
`bake/bench.py` explicit mode with `taskset -c 5`, 512 15 rounds, 30MP 5
rounds, gallery 3 rounds.  Reported run is the clean-ish session (load ~2-3);
an earlier session under sibling proof-build load ~15-24 gave `enc_pure`
14.125 / `dec_pure` 20.386 ns/px and bake 46.18 / 3804.7 / 8386.4 ms; the
loaded ratios agree with the clean run except gallery absolute times (~2x
inflated for both binaries).  Raw logs in `/home/mgt/.hermes/cache/scratch/`:
`purepipeline_raw_bench4_clean.txt`, `purejpeg_raw_bench4_clean.txt`,
`bake_bench4_512_clean.txt`, `bake_bench4_30mp_clean.txt`,
`bake_bench4_gallery_clean.txt`.  Host 12 vCPU x86-64, kernel
6.8.0-155-generic.

### 18.1 End-to-end pipeline: section 16 -> section 18 and comparators

| Pipeline | Build | §16 med ns/px | §18 min ns/px | §18 med ns/px | §18 med ms/img | Change (med) |
|---|---|---:|---:|---:|---:|---|
| `enc_pure` (420 default) | Rattle O3 | 18.884 | 13.416 | **13.487** | **3.536** | **1.400x faster** (-28.6%) |
| `enc_pure_444` | Rattle O3 | 30.760 | 22.480 | **22.573** | **5.917** | **1.363x faster** (-26.6%) |
| `enc_shim` | Rattle O3 | 7.980 | 7.777 | 7.917 | 2.075 | flat (0.992x) |
| `enc_cpp` | C++ libultrahdr | 33.411 | 33.397 | 33.827 | 8.868 | flat (1.012x) |
| `dec_pure` (420 default) | Rattle O3 | 24.301 | 20.115 | **20.167** | **5.287** | **1.205x faster** (-17.0%) |
| `dec_pure_444` | Rattle O3 | 36.982 | 34.145 | **34.237** | **8.975** | **1.080x faster** (-7.4%) |
| `dec_shim` | Rattle O3 | 17.043 | 13.460 | 13.535 | 3.548 | 1.259x faster (-20.6%) |
| `dec_cpp` | C++ libultrahdr | 67.311 | 67.171 | 67.826 | 17.780 | flat (1.008x) |

- **Encode:** `enc_pure` 13.487 ns/px (3.536 ms/img) is **2.51x faster than
  C++** (33.827 ns/px, 8.868 ms; min 33.397/13.416 = 2.49x) and **1.70x slower
  than the shim driver** (7.917 ns/px, 2.075 ms; min 1.72x slower).  It is
  1.400x faster than section 16's 18.884 ns/px (-5.397 ns/px, 4.950->3.536
  ms/img, 1.414 ms saved per 512x512 image).  `enc_shim` and `enc_cpp` stayed flat within
  1.2%, and section 16's comparators (33.411 / 67.311) match this clean
  session (33.827 / 67.826), so the pure gain is not host drift.
- **Decode:** `dec_pure` 20.167 ns/px (5.287 ms/img) is **3.36x faster than
  C++** (67.826 ns/px, 17.780 ms; min 3.34x) and **1.49x slower than the shim
  driver** (13.535 ns/px, 3.548 ms; min 1.49x).  vs section 16: 1.205x faster
  (-4.134 ns/px).  `dec_shim` also improved 1.259x because it shares the pure
  `dec_apply` stage (the shim still uses libjpeg for the colour decode);
  `dec_cpp` was flat (+0.8%).  4:4:4 pure variants remain slower:
  `enc_pure_444` 22.573 ns/px (5.917 ms), `dec_pure_444` 34.237 (8.975 ms).

### 18.2 Component breakdown: section 16 -> section 18 (Rattle O3; min/med ns/call, n=15)

One call per 512x512 pipeline image; median ms = median ns / 1e6; ns/px =
median ns / 262144.  "Share" is of the matching pure 420 driver unless
labelled 444; `enc_imggen` is separately timed (~99.6% of `enc_prepare`).

| Component | §16 med ms | §18 min ns/call | §18 med ns/call | §18 med ms | ns/px | Change vs §16 | Share of driver |
|---|---:|---:|---:|---:|---:|---:|---:|
| `enc_prepare` | 0.665 | 621163.20 | 627174.60 | 0.627 | 2.392 | -5.7% | 17.7% of pure enc |
| `enc_imggen` | 0.664 | 619886.20 | 624485.00 | 0.624 | 2.382 | -6.0% | 99.6% of prepare |
| `enc_color_pure` (444) | 7.282 | 5145478.80 | 5161566.60 | 5.162 | 19.690 | -29.1% | 87.2% of 444 enc |
| `enc_color_pure420` | 4.135 | 2757621.60 | 2767833.80 | 2.768 | 10.558 | **-33.1%** | **78.3% of pure enc** |
| `enc_gray_pure` | 0.046 | 44395.40 | 45534.60 | 0.046 | 0.174 | -1.1% | 1.29% of pure enc |
| `enc_finalize` | 0.027 | 22722.20 | 26647.60 | 0.027 | 0.102 | -1.4% | 0.75% of pure enc |
| `enc_color_shim` | 1.196 | 1185459.20 | 1195114.40 | 1.195 | 4.559 | -0.1% | shim colour stage |
| `enc_gray_shim` | 0.015 | 14668.80 | 15075.40 | 0.015 | 0.058 | -0.1% | shim gray stage |
| `dec_probe` | 0.0002 | 175.52 | 183.34 | 0.0002 | ~0 | +1.5% | negligible |
| `dec_color_pure` (444) | 7.093 | 7295170.60 | 7307622.40 | 7.308 | 27.876 | +3.0% | 81.4% of 444 dec |
| `dec_color_pure420` | 3.769 | 3606434.60 | 3621244.80 | 3.621 | 13.814 | -3.9% | **68.5% of pure dec** |
| `dec_gray_pure` | 0.045 | 43172.80 | 45530.40 | 0.046 | 0.174 | +0.1% | 0.86% of pure dec |
| `dec_apply` | 2.563 | 1642244.60 | 1646019.00 | 1.646 | 6.279 | **-35.8% (1.56x)** | **31.1% of pure dec** |
| `dec_color_shim` | 1.830 | 1819568.00 | 1832686.40 | 1.833 | 6.991 | +0.1% | shim colour stage |
| `dec_gray_shim` | 0.020 | 20017.20 | 20347.60 | 0.020 | 0.078 | -0.3% | shim gray stage |

- **Encode colour still dominates:** `enc_color_pure420` 2.768 ms is 78.3% of
  the 3.536 ms pure encode and fell 33.1% from 4.135 ms; `enc_color_pure`
  (4:4:4) 5.162 ms is 87.2% of 5.917 ms (was 7.282 ms).  Per pixel pure 420
  colour encode is 10.558 ns/px vs shim colour 4.559 ns/px = 2.32x slower
  (section 16 was 3.46x; both are 4:2:0 blocks, though pure uses box chroma
  and the shim reports a different 212694 vs 213046 B stream).
  `enc_prepare` remains the second stage at 0.627 ms (17.7%) and is ~99.6%
  gain-map generation (`enc_imggen` 0.624 ms; cf. section 17 sampling ~72% of
  map cost).  The 64x64 s=8 gain-map gray encode (0.046 ms) and finalize
  (0.027 ms) are negligible.
- **Decode colour still dominates:** `dec_color_pure420` 3.621 ms (68.5%)
  only improved 3.9% vs section 16's 3.769 ms, while `dec_apply` fell 35.8%
  from 2.563 to 1.646 ms (#130 applyrem) and is now 31.1% of pure decode
  (~47% of the shim decode path).  Pure 420 colour decode is 13.814 ns/px vs
  shim colour 6.991 ns/px = 1.98x slower (was 2.06x).  The 4:4:4 colour
  decode component is 7.308 ms (+3.0% vs section 16's 7.093 ms, i.e. flat
  within host noise; the 4:4:4 decoder path was not part of decfast4), 81.4%
  of `dec_pure_444`, whose E2E still improved 7.4% via `dec_apply`.
- **Sum checks:** encode components (`prepare` + `color420` + `gray` +
  `finalize`, excluding separately-timed `imggen`) sum 3.467 ms vs E2E
  3.536 ms (+0.069 ms, 2.0% guard/returns overhead; §16 sum 4.873 vs 4.950
  ms, +0.077); decode components (`color420` + `gray` + `apply` + `probe`)
  sum 5.313 ms vs E2E 5.287 ms (-0.026 ms, run noise; §16 6.377 vs 6.370).
  Shim encode components sum 1.237 ms vs shim E2E 2.075 ms (allocations and
  copies); shim decode components sum 3.499 ms vs E2E 3.548 ms (+0.049 ms).
  `enc_color_shim` 1.195 ms and `dec_color_shim` 1.833 ms stayed unchanged as
  controls.

### 18.3 Standalone codec kernels (`bench/purejpeg`, 512x512 q90, n=15)

Fixed synthetic fill fixture; ns/px min/med and med ms/image (O3 whole-program
Rattle).  "Prior master" is the latest documented value on master before
this refresh (colenc-opt2 report after/eed86e3 for encoders, dec420-pass4
report baseline/final for decoders; the decfast wave started from 5.771
ns/px in notes/dec420-pass2-report).

| Kernel | Prior master ns/px | §18 min ns/px | §18 med ns/px | §18 med ms/img | Change (med) | vs C libjpeg med |
|---|---:|---:|---:|---:|---:|---:|
| `dec_gray_pure` | 3.400 (control) | 3.313 | **3.394** | 0.890 | flat (-0.2%) | 2.64x slower (1.285) |
| `dec_color_pure` (420) | 4.095 (pass4 base; 5.771 pre-wave) | 2.681 | **2.717** | 0.712 | **-33.7%** vs pass4 base (2.12x vs 5.771) | **1.17x slower** (2.317) |
| `enc_gray_pure` | 3.633 | 3.481 | **3.536** | 0.927 | -2.7% (flat) | 2.14x slower (1.649) |
| `enc_color_pure` (444) | 9.329 | 5.152 | **5.246** | 1.375 | **-43.8% (1.78x)** | 2.37x slower (2.212) |
| `enc_color420_pure` (420) | 5.373 | 3.064 | **3.128** | 0.820 | **-41.8% (1.72x)** | 1.41x slower vs libjpeg 2.212 (shim 2.148: 1.45x) |

- `enc_color420_pure` 3.128 ns/px and `enc_color_pure` 5.246 confirm the
  encfast3/4 colour gains independently of the end-to-end pipeline (median
  -41.8% / -43.8% vs the previous master encoder baseline); `dec_color_pure`
  2.717 ns/px confirms decfast4 (-33.7% vs pass4 base 4.095, or 2.12x vs the
  pre-decfast wave 5.771; notes/dec420-pass4 measured 2.698 on its base).
  Color 4:2:0 decode is now only 1.17x slower than libjpeg (was 12.6x in the
  initial README table, 1.8x at decfast pass3 4.118 ns/px); enc_color444 is 2.37x slower (was
  60.9x initial, 5.2x after encarr4).  `enc_gray_pure` at 3.536 is flat vs
  the immediately preceding encoder baseline 3.633 (the older 3.012 figure
  in the encarr4 table came from a different intermediate tree); its O3
  micro `fdct` is 1478.78 ns/block (derived 23.106 ns/px) or `ifdct_islow`
  71.45 ns/block (1.116 ns/px).
- O3 whole-program vs dev build: dec_gray 2.00x, dec_color 2.43x, enc_gray
  2.36x, enc_color444 1.97x, enc_color420 2.00x (`dev` med 6.801 / 6.598 /
  8.328 / 10.330 / 6.258 ns/px).
- **Checksums unchanged:** identical to earlier raw (`purejpeg_after1_raw.txt`)
  on every kernel across all 15 rounds — `dec_gray` chk=1260,
  `dec_color` chk=2615, `enc_gray`/`enc_color`/`enc_color420` chk=2360; warm_len
  and len_sum identical (e.g. pure enc_gray 80586/402930, enc_color
  206127/1030635, enc_color420 105748/528740; dec_gray 262144/1310720,
  dec_color 1048576/5242880); all shim/C lines `bad=0`; fixtures
  `gray_bytes=66762 color_bytes=86478`.  Micro O3 med ns/call: `idct_islow`
  279.63 (4.369 ns/px deriv), `ifdct_islow` 71.45 (1.116), `quantize_safe`
  1.78, `rgb_to_ycbcr` 4.70, `ycbcr_to_rgb` 4.11, `huff_encode_symbol` 1.06,
  `huff_decode_fast` 5.21, `huff_decode_slow` 7.64, `huff_put` 4.84,
  `put_bits` 1.93, `level_shift` 0.65.

### 18.4 Bake CLI: sizes/validity and speed vs reference (`ultrahdr-bake`)

Pinned core 5 interleaved `bake/bench.py` (`--hdr/--sdr` explicit mode):
512 synthetic = `bake_fixtures/{hdr_src.jpg,sdr.jpg}` (15 rounds); 30MP =
`bake_big/{img1_hdr.uhdr.jpg,img1_sdr.jpg}` (5 rounds); gallery =
`gallery-20261121-MGT07181-merge.jpg` HDR + `gallery-primary.jpg` SDR
(3 rounds).

| Case | §11 ours med ms | §18 ours min / med ms | §11 ref med ms | §18 ref min / med ms | §18 ref/ours med (min) | ours / ref bytes |
|---|---:|---:|---:|---:|---:|---:|
| 512 synthetic | 98.93 | **45.19 / 45.47** | 116.28 | 56.06 / 56.50 | **1.243x** (1.240x) | 823,365 / 822,840 (1.00064x) |
| 30MP derived | 4460.86 | **3639.01 / 3657.71** | 8269.20 | 5445.85 / 5483.86 | **1.499x** (1.497x) | 46,803,066 / 45,931,682 (1.01897x) |
| real gallery | 4286.92 | **4223.61 / 4230.34** | 5856.76 | 5470.84 / 5471.17 | **1.293x** (1.295x) | 60,606,443 / 59,442,582 (1.01958x) |

- **Outputs unchanged:** bytes and sha256 identical to section 11 on all
  three cases — 512 `702c6fad852a3d89...` (823,365 B), 30MP
  `ba9ba154be74baae...` (46,803,066 B), gallery `f714cde76d33e0b3...`
  (60,606,443 B); reference outputs are the same 822,840 / 45,931,682 /
  59,442,582 B.  `bake_cli check` on all three: `probe_stage=0`,
  `decode_ok=true`; 512 512x512 primary/secondary checksum 117,868,215;
  30MP 4472x6708 decoded 119,992,704 B checksum 11,325,748,577; gallery
  4472x6708 decoded 119,992,704 B checksum 8,678,294,406.
- **Speed:** cleaner-session ratios are 1.243x / 1.499x / 1.293x ref/ours
  (all faster than reference), vs section 11's loaded-ratio 1.175x / 1.854x
  / 1.366x.  Absolute times: 512 dropped to ~45 ms (section 11 98.93 was
  load-inflated; reference also 116.28 -> 56.50), 30MP ours 3657.7 ms (-18%)
  and ref 5483.9 ms (-34%), gallery ours ~flat (4230 vs 4287 ms, ref 5471 vs
  5857).  The 30MP/gallery gaps are still dominated by the float parity
  render/decode chain and 3-component 4:4:4 RGB gain-map JPEG encode
  (remaining +1.9-2.0% size from pure q100 RGB JPEG +2.6% vs libjpeg and
  +11 B secondary XMP); the 512 45.47 ms is now ~17% slower than the
  pre-bakefloat 38.88 ms (§10.4) due to exact reference float/ICC parity,
  but still 1.24x faster than reference.

### 18.5 Verification and remaining hotspots

- **Build / verify:** `//:uhdr` full theorem+typing verdict green together
  with all bench/bake/verify binaries (`--jobs=1`).  `purerun_verify` exits 0:
  `420-16x16 len=2942`, `420-17x13 len=2983`, `444-16x16 len=3123`,
  `444-17x13 len=3117`, `probe_stage=0`, pure-vs-shim `exact=1024`/`884`
  (total 0 diff), `guards_ok=true`.
- **Pipeline checksums/lengths unchanged vs §16:** all 23 E2E/COMP lines in
  the clean raw have identical `bad`/`chk`/`len_sum`/`warm_len` to
  `purepipeline_raw420.txt`.  Fixture: `pure_bytes=213046`,
  `pure444_bytes=401157`, `shim_bytes=212694`, `cpp_bytes=399974`; E2E
  checks `chk=2360` (all enc + C++ enc), `dec_pure chk=2630`,
  `dec_pure_444 chk=2640`, `dec_shim chk=2635`, `dec_cpp chk=1800`; all
  `bad=0`.  Component checks unchanged (e.g. `enc_color420 warm_len=208931
  chk=2360`, `dec_color_pure420 chk=2200`, `dec_apply chk=2630`,
  `dec_color_pure chk=2650`, `enc_gray_pure warm_len=2367`).
- **Remaining hotspots / analysis:** pure encode (3.536 ms) is 1.70x slower
  than shim and 2.51x faster than C++; its 78.3% colour420 stage is still
  2.32x slower per pixel than the shim colour (`enc_color420_pure` 3.128
  ns/px, 1.45x slower than shim colour / 1.41x libjpeg) with per-block
  FDCT/quant/AC-emit as the residual (per colenc420x/opt4 attribution);
  gainmap `enc_prepare` is 17.7%, where sampling dominates section 17's
  analysis.  Pure decode (5.287 ms) is 1.49x slower than shim and 3.36x
  faster than C++; colour420 68.5% is still 1.98x shim colour (13.81 vs
  6.99 ns/px), apply 31.1% at 1.646 ms (1.56x faster than §16, now close
  to its floor), gray/ probe negligible.  Standalone `dec_color_pure` is now
  nearly libjpeg-parity (1.17x slower), `enc_gray_pure` 2.14x slower with
  FDCT ~70 ns/block remaining the largest kernel share.  4:4:4 pipeline
  components 5.162 ms enc / 7.308 ms dec remain ~87%/81% colour and 444 is
  no longer the default.
- **Caveats:** C++ baseline remains directional exactly as in sections
  10/12/14/15/16 (HDR intent 32bppRGBA1010102/HLG vs RGBA8888; decoder
  defaults 64bppRGBAHalfFloat/LINEAR/FLT_MAX vs RGBA8888/LINEAR/weight 1.0;
  stream sizes C++ 399974 B, pure 401157 B 4:4:4, shim 212694 B 4:2:0).
  Bake reference uses BestQuality two-pass, preserves the SDR compressed base
  and may use multiple threads; our CLI is pinned one core in the
  interleaved script.  Absolute timings move with host load; the
  interleaved min/median and ratios are the stable comparison and the clean
  rerun (load ~2-3) is reported here.

## 19. Fixture reconciliation, warm-vs-repeated profile and 128-bit AC bit writer (branch `encpipe`, 2026-12-21)

Status date: 2026-12-21, worktree HEAD `8decc5a` + branch `encpipe`.  Sources
touched: `src/jpegcolorenc.rt` (`ac_run_terms_bits`, new `put_symbol_acc128`
helper; `put_symbol_acc`/`flush_acc`/all other encode code untouched), plus
benchmark/docs only (`bench/purepipeline/src/main.rt` + `run.sh`,
`bench/purejpeg/src/main.rt` + `run.sh`, READMEs, last_run_summary files,
this section).  No `specs/` or `proofs/` edits; no axioms or weakened
ensures.  Build (repo convention, `--jobs=1`):
`systemd-run --user --scope --collect --unit=b-encpipe-final -p MemoryMin=10G
bash -c 'cd /home/mgt/projects/libultrahdr-encpipe && bazel build //:uhdr
//bench/purepipeline:purepipeline_perf //bench/purejpeg:purejpeg_perf
//bench/purejpeg:purejpeg_perf_dev //verify/purerun:purerun_verify
//verify/jpegcolorenc:jpegcolorenc_verify --jobs=1'` completed green (the
`//:uhdr` full theorem+typing verdict ran 300.5 s on a loaded host; all
proofs green).  Final clean measurement session: 15 interleaved pinned-core
(core 9, host load ~12 decaying, no heavy sibling rattle compile during the
measured session) rounds of the before (base `8decc5a` source) and after
binaries built from the same updated bench source; `before` and `after`
alternate/rotate order, min/median via Python `statistics`.  Raw:
`/home/mgt/.hermes/cache/scratch/encpipe_final_pipeline_raw.txt`,
`encpipe_final_jpeg_raw.txt`, summaries `encpipe_final_pipeline_summary.txt`,
`encpipe_final_jpeg_summary.txt`.  Earlier loaded sessions (sibling proof
builds) were also run; their ratios/control flatness agree where reported.

### 19.1 Resolving the pipeline-vs-kernel gap: fixture skew, not wrapper overhead

Section 18 compared `enc_color_pure420` in the pipeline (2.768 ms, 10.558
ns/px) against standalone `enc_color420_pure` in `bench/purejpeg` (3.128
ns/px -> 0.820 ms for 262144 px), an apparent 3.38x kernel gap despite the
same function call.  Inspection of both harnesses shows different inputs:

- `bench/purepipeline` `sdr` is the structured gradient
  `r=(17x+7y+3)%256`, `g=(5x+19y+31)%256`, `b=(13x+29y+77)%256`, alpha 255
  (shared with the C++ baseline).  Its q90 4:2:0 output is 208931 B and
  quantized 8x8 blocks have ~43 nonzero AC coefficients on average.
- `bench/purejpeg` uses `make_fill(PX*4)` = `(i*37+11)%256` for all bytes
  (the source of its shim/C fixture too).  Its q90 4:2:0 output is 105748 B
  with ~7 nonzero AC coefficients per block (sparse after quantization).

Both harnesses now time both fixtures on byte-identical input (the new
`bench/purepipeline` `enc_color_pure420_fill`/`enc_color_pure_fill` COMP
lines use `make_fill`, and the new `bench/purejpeg` `enc_color420_pure_grad`/
`enc_color_pure_grad` KERNEL lines use the exact pipeline `make_rgba`
gradient).  Cross-harness output checks prove identity: gradient lines have
`warm_len=397042/208931`, `len_sum=1985210/1044655`, `chk=2360` in both
binaries; fill lines have `warm_len=206127/105748`,
`len_sum=1030635/528740`, `chk=2360` in both.  Matched before/after medians:

| Measurement (before, base) | Pipeline harness | Standalone harness | Ratio |
|---|---:|---:|---:|
| gradient colour420 | 2.115 ms (8.100 ns/px) | 2.084 ms (7.949 ns/px) | 1.015x |
| gradient colour444 | 3.875 ms (14.847 ns/px) | 3.855 ms (14.705 ns/px) | 1.005x |
| fill colour420 | 0.640 ms (2.441 ns/px) | 0.633 ms (2.414 ns/px) | 1.011x |
| fill colour444 | 1.080 ms (4.121 ns/px) | 1.089 ms (4.154 ns/px) | 0.991x |

The old 3.38x pipeline-vs-standalone gap was therefore **fixture
selectivity** (gradient vs fill: 2.115 vs 0.640 ms in the same harness, ~3.3x)
and not wrapper/segment/allocation/bench-methodology overhead.  After the
change the matched pairs remain equal (gradient pipeline 1.479 vs standalone
1.455 ms, 1.016x; fill 0.648 vs 0.641 ms, 1.011x).

### 19.2 Stage profile and warm vs repeated calls

A temporary skip-AC experiment (uncommitted source edit removing the
`ac_run_terms_bits` call, timed by the same interleaved harness) isolated the
gradient encode cost: gradient colour420 fell 17.50 -> 5.47 ns/px loaded
(~69% of gradient colour encode is `ac_run_terms_bits` bit emission); fill
colour420 fell 7.02 -> 5.12 (~27%).  Within `ac_run_terms_bits`, a second
temporary no-flush variant (pack lookups kept, accumulator/Vec flush removed)
left gradient colour420 at 10.84 ns/px, splitting the pre-change gradient
colour stage roughly half symbol lookup / half pending-bit byte flush.  This
motivated the 128-bit pending-bit writer for the flush half.

After-binary `WARM` lines (timed first call) vs repeated medians (512x512
gradient, s=8, q=90, one call per image):

| Stage | Warm med (ms) | Repeated med (ms) | Warm / repeated |
|---|---:|---:|---:|
| `enc_pure` E2E | 2.607 (min 2.547) | 2.241 (min 2.219) | +16.3% |
| `enc_pure_444` E2E | 3.744 (min 3.711) | 3.461 (min 3.441) | +8.2% |
| `enc_prepare` | 0.666 (min 0.625) | 0.630 (min 0.618) | +5.6% |
| `enc_color_pure420` | 1.506 (min 1.499) | 1.479 (min 1.470) | +1.8% |
| `enc_color_pure` (444) | 2.769 (min 2.730) | 2.706 (min 2.692) | +2.3% |
| `enc_gray_pure` (64x64) | 0.066 (min 0.063) | 0.046 (min 0.044) | +20 µs |
| `enc_finalize` | 0.047 (min 0.033) | 0.048 (min 0.045) | ~noise |

`enc_prepare` is ~99% `enc_imggen` (0.621 ms repeated vs 0.630 prepare).
After components sum (prepare 0.630 + colour420 1.479 + gray 0.046 +
finalize 0.048) = 2.203 ms vs E2E 2.241 ms leaves 0.038 ms (1.7%) driver
wrapper/return/alloc overhead.  The warm call's extra ~0.366 ms over repeated
E2E is first-call allocator/page-fault/cache warmup (large entropy/out Vecs),
not per-call table rebuilding: standard Huffman combined tables are const
precomputed (`std_comb_*`), and the two `build_qtable` + `build_nat_qtab`
calls cost only ~1.4-2.3 µs per encode call (section 5/`colenc-opt5`).

### 19.3 Optimization: 128-bit pending-bit AC writer

`ac_run_terms_bits` (`src/jpegcolorenc.rt`) now keeps the pending bit buffer
as two u64 words (`acc` low 64 bits, `hi` overflow) with count `nacc` and
emits the top 8 bytes at once via the existing `flush_acc(bytes, chunk, 64)`
whenever an append makes `nacc >= 64`, leaving `nacc = nacc+n-64 <= 31`
between symbols (`put_symbol_acc128` fast path: `new_lo=(acc<<n)|low`,
`new_hi=(hi<<n)|(acc>>(64-n))`, `chunk = V >> s` where `s=nacc+n-64`, remainder
`new_lo & ((!0u64) >> (64-s))` for `s>0`, and `flush_acc` handles exact
MSB-first byte order, 0xFF stuffing and the rare byte-by-byte fallback; slow
cases flush to the 7-bit writer state and call `put_symbol_bits_slow` exactly
as `put_symbol_acc` did).  The final block flush still uses `flush_acc` on the
remaining `acc/nacc` (`hi` is always 0 between symbols because `nacc<64`).
Output bytes are byte-identical (`verify/jpegcolorenc` hashes and
`verify/purerun` exactness below); no specs/proofs changed, the new helper
carries its `nacc ≤ 64`/result bound and the full theorem verdict is green.
(An initial mask expression `(1u64<<s)-1` created one theorem overflow goal
requiring a `2^s mod 2^64` pow lemma; replaced by the right-shift all-ones
form above, after which the theorem is green with no proof edits.)

### 19.4 Before/after clean measurements

End-to-end pipeline (15 interleaved, core 9, after minus before):

| Metric | Before min / med | After min / med | After med ms | Change (med) |
|---|---:|---:|---:|---:|
| `enc_pure` (420) | 10.872 / 10.987 ns/px | **8.465 / 8.548** | 2.241 | **-22.2% (1.286x)** |
| `enc_pure_444` | 17.513 / 17.593 | **13.127 / 13.201** | 3.461 | **-25.0% (1.333x)** |
| `enc_shim` (control) | 7.758 / 7.863 | 7.785 / 7.843 | 2.056 | flat (-0.3%) |
| `enc_color_pure420` (gradient) | 2097519.6 / 2114801.8 ns | **1470319.6 / 1479006.0** | 1.479 | **-30.1% (1.430x)** |
| `enc_color_pure` (444 gradient) | 3848443.8 / 3875160.6 | **2691835.6 / 2706067.4** | 2.706 | **-30.2% (1.432x)** |
| `enc_color_pure420_fill` | 634387.6 / 639905.0 | 641929.8 / 647542.2 | 0.648 | +1.2% |
| `enc_color_pure_fill` | 1070813.2 / 1080182.2 | 1093553.6 / 1098638.0 | 1.099 | +1.7% |
| `enc_prepare` | 622338.2 / 628357.0 | 617675.4 / 630325.0 | 0.630 | flat (+0.3%) |
| `enc_imggen` | 618206.8 / 622293.8 | 616582.6 / 621149.6 | 0.621 | flat (-0.2%) |
| `enc_gray_pure` | 43610.6 / 46603.0 | 44277.4 / 46004.6 | 0.046 | flat (-1.3%) |
| `enc_finalize` | 45563.4 / 49518.4 | 45132.8 / 48000.4 | 0.048 | -3.1% (noise) |
| `dec_pure` (control) | 14.963 / 15.030 | 14.958 / 15.037 | 3.942 | flat (1.000x) |
| `dec_pure_444` (control) | 26.362 / 26.418 | 26.334 / 26.409 | 6.923 | flat (1.000x) |
| `dec_shim` (control) | 10.660 / 10.688 | 10.645 / 10.689 | 2.802 | flat (1.000x) |

`enc_pure` after is **1.090x slower** than shim (min 8.465 vs 7.785 =1.087x)
vs 1.397x before in this session; gradient colour420 is 1.26x slower than
shim colour (`enc_color_shim` 1.196 ms repeated) vs 1.77x before.  C++ was
not re-timed in this clean A/B; its baseline is unchanged (see §18).
Decode components (`dec_color_pure420` 3.027->3.024 ms, `dec_apply`
0.894->0.893 ms) and controls are flat within 0.2%.

Standalone `bench/purejpeg` O3 kernels (same session, ns/px):

| Kernel | Before min / med | After min / med | After med ms | Change (med) |
|---|---:|---:|---:|---:|
| `enc_color420_pure` (fill) | 2.373 / 2.414 | 2.415 / 2.445 | 0.641 | +1.3% |
| `enc_color420_pure_grad` (gradient) | 7.918 / 7.949 | **5.514 / 5.549** | 1.455 | **-30.2% (1.432x)** |
| `enc_color_pure` (444 fill) | 4.101 / 4.154 | 4.179 / 4.222 | 1.107 | +1.6% |
| `enc_color_pure_grad` (444 gradient) | 14.638 / 14.705 | **10.150 / 10.211** | 2.677 | **-30.6% (1.440x)** |
| `enc_color_shim` (control) | 2.056 / 2.072 | 2.057 / 2.070 | 0.543 | flat |
| `enc_gray_pure` (control) | 3.493 / 3.587 | 3.508 / 3.604 | 0.945 | flat |
| `dec_color_pure` / `dec_gray_pure` | 2.382 / 3.419 | 2.390 / 3.399 | — | flat |

The fill slight +1.3-1.6% is code-layout trade-off from the larger inlined
128-bit fast path (`encode_block_blk32` grows 0x2120 -> 0x3e6b bytes); the
dense gradient gain is ~30%, so kept.

### 19.5 Verification, outputs and remaining gaps

- **Exact output / verification:** `verify/jpegcolorenc` exit 0, all
  fixture hashes identical to pass 5: 4:4:4 8x8 `4cf24b45acff660f`, 17x13
  `5f766c026b2174c6`, 23x11 q50 `0ce593ee6cd7c6b4`, 32x32
  `72f9ba2404537910`; 4:2:0 8x8 `e09f3001263256ef`, 17x13
  `ebb64530eb3ab8f5`, 23x11 `15f0706d2b672fea`, 5x3 `d0034c98a756de8c`,
  1x1 `e9ec56e0b400eefa`, 32x32 `025ea515928b0e06`, 33x17
  `ab467590bcf69687`; `guards_ok=true` both; `simd_rgb_exhaustive_2p24_bad=0`.
  `verify/purerun` exit 0: 420 16x16 len=2942, 17x13 len=2983; 444 3123/3117;
  all pure-vs-shim exact 1024/884; `guards_ok=true`.  Pipeline FIXTURE
  `pure_bytes=213046 pure444_bytes=401157 shim_bytes=212694`; all 23 E2E/COMP
  non-timing fields (`bad`, `len_sum`, `chk`, `warm_len`) identical
  before/after and match §16/§18 (`chk=2360` enc, dec checks unchanged).  Full
  `bazel build //:uhdr` theorem+typing verdict green (no new axioms, no
  weakened ensures, no proof edits).
- **Remaining gaps:** `enc_pure` after 2.241 ms (8.548 ns/px) is ~1.09x the
  shim driver (2.056 ms); gradient colour420 1.479 ms is 66% of encode and
  1.26x shim colour (1.196 ms); `enc_prepare` 0.630 ms is 28% of encode and
  dominated by `imggen` sampling (genopt3 scope, untouched); gray and finalize
  ~2% total.  Residual colour cost after the writer rewrite is the per-symbol
  lookup chain (`zigzag_nat` load -> `qcz` load -> `k_ac_info` load ->
  `fast_len`/`shifted` loads) plus FDCT+quant+fill fixed work.  The standalone
  fill fixture (sparse) is ~flat/+1.5% due layout; dense gradient fixture
  (the realistic pipeline input) gains ~30%.  C++ baseline remains
  directional as in §10-18 (different HDR intent packing/output format).

## 20. Core gainmap generation v3: gamma-1 powf bypass + direct 3ch channel path (branch genopt3)

### 20.1 Changes kept

- **Gamma-1 `powf` bypass in the fast scalar gain path.** `encode_gain_with_pre_fast`
  now checks `gamma == 1.0f` and returns the normalised exponent `gn` directly
  (`src/gain.rt`), avoiding the `f32::powf` call (~10-11 ns/map px/ch
  in the isolated math-only scratch check).  The non-fast
  `encode_gain_with_pre` remains on the unconditional `powf` chain so the
  existing proof paths/specs are untouched.  New lemma `powf_one_near32` in
  `proofs/GainF.antt` proves `Near32 (elemPowf x kOneF) x`: special cases
  (`nan`, `±inf`, `±0`, `1.0f`) by the Elementary clauses, finite nonzero by
  `round_rat` self-rounding (`round_fin32`/`rounds_fin32`, modelled on the
  core faithful-clamp lemma; binary32 `fits` comes from the generated
  `InRange` facts), `float_eq g kOneF ≡ true` + `fits binary32 g` implies
  `g ≡ kOneF` (`eq_one_eq` via `eq_iff`, `same_val`), and the raw fast-path
  `forget_nan_bits gn ≡ div ...` is bridged by `powf_one_forget`
  (`powf_canon_nan_near` for NaN).  No new axioms; the exact `EncodeGainOut`
  obligation for `encode_gain_with_pre_fast` is proved by the new goal proof
  in `proofs/GainF.antt`.
- **Direct multi-channel channel nits.** New
  `generate_gain_encoded_channel_pre_fast` (`src/gainflow.rt`, specified by
  `GenerateGainChannelEncodedOut` in `specs/GainFlow.antt`) computes the
  monochrome channel luma directly as `sdr_ch * 203.0f` / `hdr_ch * hdr_nits`
  without constructing `mono_color` or selecting `max_channel`; `gen_multi_channel`
  (`src/imggen.rt`) now calls it.  `proofs/GainFlow.antt` proves the new
  channel-return goal, and `proofs/ImgGen.antt` adds `mono_luma_nits`
  (`maxChannelF v v v = v` -> `gainLumaNitsF (monoColorF v) false = mul v`)
  to bridge it to the existing `GenMultiChannelByteOut`/`GenerateGainEncodedOut`
  spec, so the 1ch/3ch per-channel contract, and the output bytes, stay exact.
  The sampler is still called once per pixel and reused for all three channels.
- **Sampler experiments (not kept).** Scratch variants in `bench/genexp`
  precomputing row/column geometry into a contiguous LUT offset table, and
  vectorised `Vec`/lane gather variants (4/8 lanes), produced identical output
  hashes but no consistent timing win (mixed/slower vs the existing scalar
  `sample_rgba8888_lut`; `SAMPLE_ONLY` remains ~115 ns/map px).  The existing
  sampler and its proofs are unchanged.
- **Output push/preallocation (not kept).** Scratch `vec![0u8; n]` +
  indexed-store variants of both 1ch and 3ch loops had identical output hashes
  but were slightly slower on the pinned 30MP fixture (push 138.6 vs
  preallocated 139.7 ns/map px for 1ch; push 142.3 vs preallocated 143.4 for
  3ch), so `Vec::push` with the existing `with_capacity` preallocation and
  append specs/proofs is retained.
- Recorded verification: `//:uhdr` theorem+typing build green; `verify/diff`
  `rattle_out.tsv` is byte-identical to the saved baseline
  `/home/mgt/.hermes/cache/scratch/diff-run/rattle_out.tsv` (same C++ differential
  summary); `verify/purerun_verify` exits 0 with pure-vs-shim `total=0`,
  `exact=1024` (420/444 16x16) and `exact=884` (17x13), `guards_ok=true`;
  `verify` targets and `bench/gengain` build green.

### 20.2 `bench/gengain` pinned interleaved before/after (taskset -c 9, 5 rounds)

Same binary/source `bench/gengain/src/main.rt` before/after; each round ran
BEFORE then AFTER back-to-back on the same host load.  Values are median
ns/map px over 5 rounds (512x512 s=8: 4096 map pixels, 15 iters; 6000x5000
s=8: 468750 map px, 2 iters).

| Case | Metric | Before (genopt2) | After (genopt3) | Change |
|---|---|---:|---:|---:|
| 512 s=8 | GEN1 (1ch) | 157.30 | **142.45** | **-9.4%** |
| 512 s=8 | GEN3 (3ch) | 180.32 | **154.50** | **-14.3%** |
| 6000x5000 s=8 | GEN1 (1ch) | 154.76 | **140.14** | **-9.5%** |
| 6000x5000 s=8 | GEN3 (3ch) | 180.54 | **147.05** | **-18.6%** |

- `SAMPLE_ONLY` before/after: medians 114.94/115.37 on 512 (unchanged within
  run noise; the sampler is not modified).  `MATH_ONLY` stays 22.76/22.77
  because the benchmark's math-only line still calls the non-fast
  `generate_gain_encoded_scalar_pre` (the kept gamma bypass is in the fast
  path used by `gen_gainmap_rgba8888`); an isolated scratch math-only
  measurement of the gamma-1 fast path measured ~10.5 ns/map px/ch vs ~23
  for the unconditional-powf chain.
- **Hashes unchanged** on every run: 512 GEN1 warm hash `6650674380319650341`,
  GEN3 `1832893517442980965`; 30MP GEN1 `13339969988867063858`, GEN3
  `1339542695633568050` (all also equal the before binary).
- With sampling unchanged at ~115 ns/map px, the sampler's share of the
  remaining 1ch cost is now ~82% (115/140), making the LUT sampler the clear
  next target; the gamma-1 bypass and direct 3ch path account for the
  measured ~9-19% reductions above.

## 20. Decode pass 8: high-AC gradient AC decode, honest gradient/fill 420/422/444 comparison (branch `decfast8`, 2026-12-21)

Base `dd498d7` (pass 7).  Sources touched: `src/jpegcolordec.rt` (AC decode
only: left-aligned 64-bit AC bit buffer inside `fill_ac_fast`, split
`lut_len`/`lut_sym` tables in `DecHuff`, 10-bit combined AC code+magnitude
lookup `ac10: [u32; 1024]` built per table, safe exit guards, new small
helpers `refill_left_slow`/`huff_left_slow_fallback`/`huff_left_64`;
`jpegbits`/`jpeggraydec`/`imapply`/`jpegcolorenc` untouched), `proofs/
Invariants.antt` (new loop records), `proofs/JpegColorDec.antt`
(`div-pow64-lt`/`div-pow64-le` lemmas + goal answers; no ensures weakened, no
axioms), and benchmark/docs only (`bench/purepipeline/src/main.rt`,
`gen422.c`, `run.sh`, READMEs, this section, `notes/dec420-pass8-report.md`).
Exactness: `verify/jpegcolordec` all 420/444/422/440 + all DRI fixtures exact
(diff_bytes=0), `verify/purerun` exact 1024/884 `guards_ok=true`,
`verify/colordiff` 96 cases A420/A444 exact=96 diffbytes=0, full `bazel build //:uhdr` green.

Fixture reconciliation: `bench/purepipeline` now times **both** the pipeline
gradient fixture and the dense `make_fill` fixture for 420, 444 and 422
(libjpeg-generated 422 JPEGs consumed by both pure and shim decoders on the
same bytes), plus shim controls for each fixture.  Gradient 4:2:0 has 43.28
nonzero AC/block (270,360 AC symbols, 98.16% code length <=8); dense fill has
6.66 AC/block (47,040 symbols, 38.37% code length >8, 34.4% length 16).  This
quantifies why pipeline gradient decode is ~3.3x the dense fixture and why
the old pipeline-vs-standalone gap was fixture skew.

15 interleaved pinned-core (core 9) before/after, O3 whole-program, same
updated bench source; host load ~20-50 so raw absolute medians drift with CPU
frequency but paired per-round ratios are primary; untouched shim controls
flat 0.996-1.006.  Raw:
`/home/mgt/.hermes/cache/scratch/decfast8/final_ab_15_raw.json`.

| Line | Before med | After med | Paired B/A | Change |
|---|---:|---:|---:|---:|
| `dec_pure` (420 pipeline E2E) | 13.896 ns/px (3.643 ms) | 12.630 ns/px (3.311 ms) | 1.1105 | **-9.6%** |
| `dec_pure_444` (444 pipeline E2E) | 23.9 ns/px (6.27 ms) | 21.5 ns/px (5.64 ms) | 1.1068 | **-9.8%** |
| `dec_color_pure420` (gradient) | 2.596 ms | 2.242 ms | 1.1587 | **-13.7%** |
| `dec_color_pure420_fill` (dense) | 0.760 ms | 0.718 ms | 1.0522 | **-5.5%** |
| `dec_color_pure` (444 gradient) | 5.186 ms | 4.604 ms | 1.1213 | **-11.2%** |
| `dec_color_pure_fill` (444 dense) | 1.699 ms | 1.636 ms | 1.0420 | **-3.7%** |
| `dec_color_pure422_grad` (gradient) | 3.826 ms | 3.415 ms | 1.1186 | **-10.8%** |
| `dec_color_pure422_fill` (dense) | 1.298 ms | 1.283 ms | 1.0098 | **-1.2%** |
| `dec_color_shim` / `_fill` (controls) | 2.002 / 0.670 ms | 1.995 / 0.669 ms | 1.003 / 1.001 | flat |
| `dec_color_shim422_grad/fill` | 2.592 / 0.802 ms | 2.580 / 0.802 ms | 1.006 / 0.996 | flat |

All `chk`, `len_sum`, `bad=0`, stream lengths identical before/after.  All
420/422/444 paths improve or stay non-regressing on dense; 422/444 benefit via
the shared `fill_ac_fast` AC decode though their generic MCU dispatch and
per-block `write_plane_block` were not ratio-specialised.  Remaining shares on
gradient 420 (~2.24 ms): AC entropy/block decode ~55-60%, IDCT ~18% (~0.40 ms),
fixed parse+plane/pixel alloc+render ~17% (~0.39 ms); dense (~0.72 ms) is
dominated by those fixed costs and sparse row-only IDCT.  Full details and
reverted experiments: `notes/dec420-pass8-report.md`.
## 21. Apply stage pass 4: clip-free cast and dead-block cleanup (branch applyfast4)

### 21.1 Changes kept

- **`cast_words8` drops the per-lane float clamps entirely.** Callers already
  return lanes inside the [0,255] quantisation clip, so the vector cast now
  runs `trunc` + the `2^23` (`0x4B000000`) magic add and integer subtraction
  directly: removed the `simd_min`/`simd_max` clip and the pre-cast clamp
  sets per channel (the previous pass's `vminps/vmaxps/vcmpltps/vpblendvb`
  chains around the pack).  A new `requires clipped_ok { BlockInClip ... }`
  states the lane contract:
  `InClip x = least (greatest x kZeroF) k255F ≡ x` (`specs/ImApply.antt`).
  New proof lemmas `quantScaled_inclip` (the `quantScaledF k255F` output is
  fixed by that clip), `raw_if_inclip` (an `InClip` lane is non-NaN and equals
  its `floats`/forgotten self), `zero_lt_255` / `inclip_zero` / `inclip_255`
  and `lane_magic_clip` close the bit proof; the cast proof uses
  `clamp_trunc_eq` + `magicBits` per lane and no longer needs the
  clamp-select facts.  Note this is the "redundant clamp before magic cast"
  fusion that can be proven without a finiteness contract; the earlier linear
  clamp in `apply_quant8` is separate and kept (see §21.3).
- **Dead scalar/vector apply blocks removed.** `apply_block8` (the old scalar
  per-pixel 8-block wrapper), `bilinear8`, `apply_factor8`, `clamp_linear8`
  and `quant_scale8` had no remaining callers after `apply_block8_ht`; deleting
  them removes ~2.4k lines of stale proof answers, their `needs` imports and
  `taps_row` requires goals.  Remaining hot vector helpers (`bilinear_vert8`,
  `gain_factor8`, `apply_factor8_raw`, `row8`, `gamut_convert8`,
  `apply_quant8`, `clamp_quant8`, `cast_words8`) and the scalar fallback path
  stay.  `canon8` stays after `bilinear_vert8`, and `canon_f32` stays in
  `bilinear_top_fast` / geometry helpers.
- Specs comments record the two unresolved closure gaps: (1) removing the
  first linear clamp in `apply_quant8` needs a `quantU8f` clamp-absorption
  lemma (`float_as_unsigned 8` equal for `quantScaledF 255 x` and
  `quantScaledF 255 (clampPixelFloatLinearF x)` across negative finite lanes
  and f32 overflow); (2) removing `canon8` after the vertical blend /
  `canon_f32` in `bilinear_top_fast` needs `HTableOut` rows `VIsFinite` and
  bounded in [0,1] (from `NormLutOut` values and `bilinearTopF` bounds) plus
  `XTableOut` `fx` finite in [0,1], so the raw lane is non-NaN and
  `forget_eq_notnan` identifies it with the canonical lane.  Neither bound is
  currently in `HTableOut` / `NormLutOut` / `XTableOut`.

### 21.2 Before/after measurements (15 interleaved, taskset -c 9)

Pinned-core 15 interleaved rounds of `purepipeline_perf` (before = HEAD
`dd498d7`; after = this commit).  Each round ran before then after
back-to-back on the same host load; values are median (min in parentheses).

| Metric | Before | After | Change |
|---|---:|---:|---:|
| `COMP dec_apply` (ms/call) | 0.9607 (0.9111) | **0.8130 (0.7896)** | **-15.4% (1.18x)** |
| `E2E dec_pure` (ns/px) | 13.9866 | **13.2293** | **-5.4%** |
| `E2E dec_pure_444` (ns/px) | 23.7228 | **23.1950** | **-2.2%** |

All 30 runs had `bad=0 len_sum=5242880 chk=2630` (and chk=2640 for 444);
the remaining gap on the apply stage is dominated by work still proven under
the original contracts: the linear clamp in `apply_quant8`, the `canon8` after
the vertical blend, `canon_f32` in table prep, and scalar `fill_hrow` /
table prep; earlier unproved scratch variants that also dropped the linear
clamp and the canon/table-canon branches reached ~0.65 ms/call on the same
benchmark, so those two closures are the main remaining apply headroom.

### 21.3 Verification and remaining gaps

- Full `bazel build //:uhdr` exit 0 (theorem/typing verdict green; no new
  axioms, no weakened ensures).  Proof file shrank by ~3.4k lines from dead
  answer removal; new lemmas are in `proofs/ImApply.antt`.
- `verify/purerun` exit 0: 420 16x16 len=2942, 17x13 len=2983; 444 3123/3117;
  every pure-vs-shim case exact (`exact=1024`/`884`, `total=0`),
  `guards_ok=true`.
- `verify/diff` O3 run output (`/tmp/rattle_new.tsv`, 3115 lines) is
  byte-identical to the saved baseline
  `/home/mgt/.hermes/cache/scratch/diff-run/rattle_out.tsv`.
- Remaining apply cost breakdown (disassembly + binary comparisons): the
  per-lane linear clamp in `apply_quant8` and its dependency chain is the
  largest proven-away-able chunk (scratch no-clamp variant ~0.14 ms/call
  combined with the canon removals); `canon8` and `canon_f32` NaN branches
  are small per-lane/per-entry checks; `fill_hrow`/table prep is a scalar
  recursive push loop (vectorising it would need a `HTableOut` vector-segment
  spec/proof); gamma≠1 still takes the exact lane-wise `powf` library path
  (gamma==1 fast path already proved in #145); width % 8 tail remains the
  existing no-alloc slice path.

## 22. Final full reproducible benchmark refresh on latest master after encfast7/8, decfast7/8/9, applyfa, genopt3 and bakeopt2 (branch `bench5`, 2026-12-21)

Status: worktree `/home/mgt/projects/libultrahdr-bench5`, HEAD `ab9b73f`
(identical to `origin/master` at run time; base includes the encfast7/8,
decfast7/8/9, applyfa, genopt3, bakeopt2 and bakefloat parity waves).  No
`src/`, `specs/` or `proofs/` changes in this task; docs plus one benchmark
runner fix only: `bench/purejpeg/run.sh` sets `ulimit -s unlimited` because
the dev build's recursive 512x512 gradient decode otherwise trap-crashes
(SIGTRAP) while the O3 binary is unaffected; no benchmark output or timing
field changes.  Build via the repo convention (`systemd-run --user --scope
--collect ... bazel build //:uhdr //bench/purepipeline:purepipeline_perf
//bench/purejpeg:purejpeg_perf //bench/purejpeg:purejpeg_perf_dev
//bake:bake_cli //verify/purerun:purerun_verify --jobs=1`), `//:uhdr` full
theorem+typing verdict green (941.8 s elapsed, critical path 737.9 s under
shared host load; 8 actions).

Methodology as sections 15/16/18: 512x512 synthetic RGBA/SDR/HDR gradient,
s=8, q=90, realtime one-pass, XMP off, luminance on, base-cg on; 15
interleaved pinned-core (core 5) O3 whole-program `purepipeline_perf` rounds
vs the g++ `-O3` C++ baseline (`libuhdr.a` freshly built from
`~/projects/libultrahdr` v2.0.2 static, vendored JPEG headers + host
`libjpeg.so.8`) and libjpeg shim drivers, with all optional fixtures enabled:
`genratios.c` 422/440 gradient+dense and `genreal.c` real-photo 420/444/422/440
from `REALSRC=/home/mgt/.hermes/cache/scratch/gallery-primary.jpg` (bilinear
512x512 resize).  15 interleaved core-5 rounds of standalone `bench/purejpeg`
(O3/dev/C-shim/direct-libjpeg) and `bake/bench.py` explicit mode core-5 for
512 (15 rounds), 30MP (5 rounds), gallery (3 rounds).  **Load caveat:** host
is a shared 12-vCPU x86-64 host with sibling Bazel proof builds and ours
occasionally active; load average was ~32 decaying to ~12 during pipeline,
~7 during purejpeg and ~12 during bake (earlier sessions ranged ~2-50).
Interleaved per-round min/median and paired ratios are the stable comparison;
absolute times still move with load/frequency, so differences of a few percent
are noise and no single absolute number should be read as a hardware floor.
Raw logs in `/home/mgt/.hermes/cache/scratch/bench5/`:
`purepipeline_raw.txt` + `purepipeline_summary.txt`,
`purejpeg_raw.txt` + `purejpeg_summary.txt`, `bake_512.txt`, `bake_30mp.txt`,
`bake_gallery.txt`, and `bake_out_{512,30mp,gallery}/{ours,ref}.jpg`.

### 22.1 End-to-end pipeline: section 18/19/21 -> section 22 and comparators

| Pipeline | Build | §18 med ns/px | §22 min ns/px | §22 med ns/px | §22 med ms/img | Change vs §18 (med) | vs comparator (med) |
|---|---|---:|---:|---:|---:|---:|---:|
| `enc_pure` (420 default) | Rattle O3 | 13.487 | 7.926 | **7.983** | **2.093** | **1.690x faster** (-40.8%) | **1.058x slower than shim** (7.546); **4.20x faster than C++** (33.517) |
| `enc_pure_444` | Rattle O3 | 22.573 | 11.803 | **11.883** | **3.115** | **1.900x faster** (-47.4%) | 4.68x slower than shim; 2.82x faster than C++ |
| `enc_shim` | Rattle O3 | 7.917 | 7.485 | **7.546** | **1.978** | 1.049x faster (control moved -4.7%) | control |
| `enc_cpp` | C++ libultrahdr | 33.827 | 33.317 | **33.517** | **8.786** | flat (-0.9%) | control |
| `dec_pure` (420 default) | Rattle O3 | 20.167 | 10.421 | **10.457** | **2.741** | **1.928x faster** (-48.1%) | **1.058x slower than shim** (9.881); **6.47x faster than C++** (67.708) |
| `dec_pure_444` | Rattle O3 | 34.237 | 17.032 | **17.080** | **4.477** | **2.005x faster** (-50.1%) | 1.73x slower than shim; 3.96x faster than C++ |
| `dec_shim` | Rattle O3 | 13.535 | 9.845 | **9.881** | **2.590** | 1.370x faster (shared apply/path gains) | control |
| `dec_cpp` | C++ libultrahdr | 67.826 | 67.061 | **67.708** | **17.749** | flat (-0.2%) | control |

- **Against recent waves:** vs §19 (`encpipe` after 128-bit AC writer)
  `enc_pure` 8.548 -> 7.983 ns/px (**-6.6%**, 1.071x) and `enc_pure_444`
  13.201 -> 11.883 (**-10.0%**, 1.111x); vs §21 (`applyfast4` after)
  `dec_pure` 13.229 -> 10.457 ns/px (**-20.9%**, 1.265x) and `dec_pure_444`
  23.195 -> 17.080 (**-26.4%**, 1.358x).  The 420/444 pipeline decoders now
  also include decfast8/9 (both 420/444 gradient/dense/real hold their chk),
  with the shim controls moving in the same session so paired
  pure-vs-shim is now only **1.06x** for both encode and decode (was 1.70x /
  1.49x in §18).  Pure is **4.20x** faster than C++ encode (min 4.20x) and
  **6.47x** faster than C++ decode (min 6.44x).
- **Structural note:** the shim E2E driver now also benefits from the shared
  pure apply stage and the unified shim entry/driver changes on master
  (`dec_shim` 13.535 -> 9.881, `enc_shim` 7.917 -> 7.546); the pure driver's
  gain over §18 is still larger (1.69x/1.93x), and C++ stayed flat.

### 22.2 Component breakdown: Rattle O3, one call per 512x512 image (n=15, min/med)

Median ms = med ns/1e6, ns/px = med ns/262144.

| Component | min / med ns/call | med ms | ns/px | Change vs §18/§19 | Share / ratio |
|---|---:|---:|---:|---:|---|
| `enc_prepare` | 555,184.2 / **559,313.2** | 0.559 | 2.134 | -10.8% vs §18 0.627 ms (genopt3) | 26.7% of pure enc |
| `enc_imggen` | 553,266.0 / **557,165.2** | 0.557 | 2.125 | -10.7% vs §18 0.624 ms | 99.6% of prepare |
| `enc_color_pure420` (gradient) | 1,394,427.6 / **1,400,232.6** | **1.400** | 5.341 | -5.3% vs §19 1.479 ms; **-49.4% vs §18 2.768 ms** | **66.9% of pure enc**; 1.173x shim colour (1.194 ms, 4.553 ns/px) |
| `enc_color_pure` (444 gradient) | 2,419,389.8 / **2,433,376.2** | **2.433** | 9.283 | -10.1% vs §19 2.706 ms; **-52.9% vs §18 5.162 ms** | 78.1% of 444 enc; 2.039x shim colour |
| `enc_color_pure420_fill` (dense) | 636,500.8 / **640,762.4** | 0.641 | 2.444 | -1.1% vs §19 0.648 ms (layout) | 0.537x shim colour |
| `enc_color_pure_fill` (444 dense) | 1,071,951.8 / **1,078,002.4** | 1.078 | 4.112 | -1.9% vs §19 1.099 ms | 0.903x shim colour |
| `enc_gray_pure` | 44,198.2 / **45,031.6** | 0.045 | 0.172 | flat (-1.3% vs §19) | 2.15% of pure enc |
| `enc_finalize` | 45,461.8 / **47,552.0** | 0.048 | 0.181 | flat | 2.27% of pure enc |
| `enc_color_shim` / `enc_gray_shim` | 1,186,410.8 / 1,193,632.4; 14,869.4 / 15,047.6 | 1.194; 0.015 | 4.553; 0.057 | +0.2% / +0.1% vs §19 (controls) | shim stages |
| `dec_probe` | 173.19 / **174.35** | 0.0002 | 0.001 | flat | negligible |
| `dec_color_pure420` (420 gradient) | 2,018,815.0 / **2,028,545.8** | **2.029** | 7.738 | -32.9% vs §19 3.024 ms; **-43.9% vs §18 3.621 ms** | **74.0% of pure dec**; 1.108x shim colour (1.831 ms, 6.986 ns/px) |
| `dec_color_pure` (444 gradient) | 3,761,701.8 / **3,767,935.6** | **3.768** | 14.374 | -37.2% vs §19 6.004 ms; **-48.4% vs §18 7.308 ms** | 84.2% of 444 dec; 2.057x shim colour |
| `dec_gray_pure` | 45,560.6 / **47,953.8** | 0.048 | 0.183 | flat | 1.75% of pure dec |
| `dec_apply` | 685,709.4 / **688,429.6** | **0.688** | 2.626 | **-58.2% vs §18 1.646 ms** (2.39x); -15.4% vs §21 after 0.813 ms | **25.1% of pure dec**; 0.694 ms context matches applyfa |
| `dec_color_shim` / `dec_gray_shim` | 1,821,363.0 / 1,831,334.4; 20,299.2 / 20,601.8 | 1.831; 0.021 | 6.986; 0.079 | flat controls | shim stages |

- Component sums: encode (`prepare` + `color420` + `gray` + `finalize`, excluding
  separately-timed `imggen`) = 2.052 ms vs E2E 2.093 ms (+0.041 ms, 2.0%
  wrapper/return/alloc overhead); decode (`color420` + `gray` + `apply` +
  `probe`) = 2.765 ms vs E2E 2.741 ms (-0.024 ms, run noise); shim encode
  components 1.209 ms vs shim E2E 1.978 ms, shim decode 1.852 ms vs 2.590 ms.
- Colour encode is still the dominant pure encode stage (66.9% at 1.400 ms,
  1.17x shim colour), with prepare/imggen 26.7%; decode is colour 74.0% +
  apply 25.1%, and pure colour decode is only 1.11x shim colour now.
  `enc_prepare` dropped via genopt3's gamma-1 powf bypass/direct 3ch path
  (section 20), `enc_color` via encfast7/8 and `dec_apply` via applyfa.

### 22.3 Per-sampling / per-fixture decode (all ratios available)

Pure decoder component medians/min in ns/px (ms/image in parentheses) with
matching libjpeg shim control on the same fixture bytes; gradient = pipeline
512x512 q90 gradient, dense = `make_fill`, real = 512x512 q90 from real
photo source (`gallery-primary.jpg`).  All have identical
`bad=0`, `len_sum=5242880`, `chk` equal to shim; stream lengths in bytes.

| Sampling / fixture | Stream B (pure=shim where JS) | Pure min / med ns/px | Pure med ms | Shim med ns/px (ms) | Pure/shim med |
|---|---:|---:|---:|---:|---:|
| 4:2:0 gradient | 213046 (pure JPEGR) / 212694 (shim) | 7.701 / **7.738** | 2.029 | 6.986 (1.831) | 1.108x |
| 4:2:0 dense | 105748 pure / 86478 shim | 2.515 / **2.528** | 0.663 | 2.336 (0.612) | 1.082x |
| 4:2:0 real | 177901 | 7.015 / **7.037** | 1.845 | 6.308 (1.654) | 1.116x |
| 4:4:4 gradient | 401157 pure (444 JPEGR) / 212694 shim | 14.350 / **14.374** | 3.768 | 6.986 (1.831) | 2.057x |
| 4:4:4 dense | 206127 pure / 86478 shim | 3.946 / **3.969** | 1.040 | 2.336 (0.612) | 1.699x |
| 4:4:4 real | 276354 | 11.414 / **11.441** | 2.999 | 10.119 (2.653) | 1.131x |
| 4:2:2 gradient | 273470 | 10.134 / **10.171** | 2.666 | 9.053 (2.373) | 1.123x |
| 4:2:2 dense | 111217 | 2.689 / **2.703** | 0.709 | 2.817 (0.738) | **0.960x** (faster) |
| 4:2:2 real | 209480 | 8.529 / **8.567** | 2.246 | 7.542 (1.977) | 1.136x |
| 4:4:0 gradient | 268160 | 9.560 / **9.600** | 2.517 | 9.669 (2.535) | **0.993x** (faster) |
| 4:4:0 dense | 115250 | 2.636 / **2.658** | 0.697 | 3.653 (0.958) | **0.728x** (faster) |
| 4:4:0 real | 206252 | 8.380 / **8.408** | 2.204 | 8.264 (2.166) | 1.017x |

Decode pass 9 ratio-specialized paths show in the shape: 4:4:0 dense is
0.73x shim, 4:2:2 dense 0.96x, 4:4:0 gradient 0.99x, all real ratios
1.02-1.14x, while 4:4:4 gradient/dense remain the largest gaps (2.06x/1.70x).
Fixtures: 422/440 gradient/dense files hash `fb2cf747...`/`fdbc0855...` and
`81c05c82...`/`938bd965...`; real 420/444/422/440 `38d1162c...`/`3599ff8e...`/
`10be7cef...`/`354dce04...`.

### 22.4 Standalone codec kernels (`bench/purejpeg`, n=15, O3 unless noted)

512x512 q90 fixed fill fixture; gradient kernels also time the matched
pipeline gradient fixture.  ns/px min/med, med ms/image.

| Kernel | §18 med ns/px | §22 min / med ns/px | §22 med ms | Change vs §18 | vs libjpeg/shim med |
|---|---:|---:|---:|---:|---:|
| `dec_gray_pure` (O3) | 3.394 | 3.303 / **3.352** | 0.879 | -1.2% (flat control) | 2.59x slower than libjpeg 1.292 (shimc 1.310) |
| `dec_color_pure` (420 fill) | 2.717 | 2.175 / **2.190** | 0.574 | **-19.4%** (1.24x) | **0.945x** libjpeg 2.318 (shimc 2.366) — now faster |
| `dec_color_pure_fill` (dense) | — | 2.308 / **2.325** | 0.609 | — | 1.003x libjpeg 2.318 (parity); 0.991x shim 2.347 |
| `dec_color_pure_grad` (420 gradient) | — | 7.471 / **7.496** | 1.965 | matches pipeline 7.738 (1.03x) | 1.072x shim grad 6.994 |
| `dec_color_pure_grad_lj` | — | 7.468 / **7.500** | 1.966 | libjpeg-encoded fixture, same pure decoder | — |
| `enc_gray_pure` | 3.536 | 3.475 / **3.564** | 0.934 | +0.8% (flat) | 2.26x slower than libjpeg 1.636 (shim 1.575) |
| `enc_color_pure` (444 fill) | 5.246 | 4.129 / **4.171** | 1.093 | **-20.5%** (1.26x) | 1.99x slower than libjpeg 2.147 (shim 2.076) |
| `enc_color420_pure` (fill) | 3.128 | 2.408 / **2.426** | 0.636 | **-22.4%** (1.29x) | 1.13x slower than libjpeg 2.147 (shim 2.076) |
| `enc_color_pure_grad` (444) | §19 10.211 | 9.245 / **9.283** | 2.433 | -9.1% vs §19 | matches pipeline 9.283 |
| `enc_color420_pure_grad` | §19 5.549 | 5.306 / **5.312** | 1.392 | -4.3% vs §19 | matches pipeline 5.341 |

- Dev build (with `ulimit -s unlimited`): `dec_color_pure` 5.578 / **5.683**
  (1.490 ms), `enc_color_pure` 7.499 / **7.540** (1.977 ms),
  `enc_color420_pure` 4.417 / **4.443** (1.165 ms); O3 is 2.59x / 1.81x /
  1.83x faster on these kernels.  C shim controls: `dec_color_shimc` 2.366,
  `dec_color_libjpeg` 2.318, `enc_color_shimc` 2.097,
  `enc_color_libjpeg` 2.147 ns/px; all timings unchanged in shape from
  §18/§19, and the new gradient kernels confirm the encfast7/8 colour gains
  independently of E2E.
- O3 micro med: `fdct` 1478.07 ns/block (23.095 ns/px derived), `ifdct_islow`
  70.96 (1.109), `idct_islow` 279.66 (4.370), `quantize_safe` 1.79,
  `rgb_to_ycbcr` 4.70, `ycbcr_to_rgb` 4.08, `huff_encode_symbol` 1.06,
  `huff_decode_fast` 5.21, `huff_decode_slow` 7.51, `huff_put` 4.42,
  `level_shift` 0.65.  (Exact per-kernel rows are in
  `bench/purejpeg/last_run_summary.txt` and `purejpeg_summary.txt`.)
- **Checksums unchanged:** all common kernel lines/fields are byte-identical
  to `purejpeg_raw_bench4_clean.txt` (and legacy `purejpeg_after1_raw.txt`):
  `dec_gray` chk=1260, `dec_color` chk=2615, `dec_color_pure_grad` chk=2200,
  `dec_color_pure_grad_lj`/`dec_color_shim_grad` chk=2205, `enc_gray`/
  `enc_color`/`enc_color420` fill chk=2360 with warm_len/len_sum identical
  (80586/402930, 206127/1030635, 262144/1310720, 1048576/5242880), gradient
  enc chk=2360 (397042/1985210; 208931/1044655), all shim/C `bad=0`,
  fixtures `gray_bytes=66762 color_bytes=86478`.

### 22.5 Bake CLI: all three fixtures vs reference and §13/§18

Pinned core 5 interleaved `bake/bench.py` explicit mode; 512 synthetic
`bake_fixtures/{hdr_src.jpg,sdr.jpg}` 15 rounds, 30MP
`bake_big/{img1_hdr.uhdr.jpg,img1_sdr.jpg}` 5 rounds, gallery
`gallery-20261121-MGT07181-merge.jpg` + `gallery-primary.jpg` 3 rounds.

| Case | §18 ours med ms | §13.5 ours med ms (loaded) | §22 ours min / med ms | §22 ref min / med ms | ref/ours med (min) | §22 ours / ref bytes |
|---|---:|---:|---:|---:|---:|---:|
| 512 synthetic | 45.47 | 35.43 | **25.23 / 25.82** | 56.59 / 57.18 | **2.214x** (2.242x) | 823,365 / 822,840 (1.00064x) |
| 30MP derived | 3657.71 | 2440.66 | **1850.59 / 1902.59** | 5457.34 / 5519.99 | **2.901x** (2.949x) | 46,803,066 / 45,931,682 (1.01897x) |
| real gallery | 4230.34 | 2381.26 | **1838.51 / 2025.67** | 5602.91 / 6334.00 | **3.127x** (3.048x) | 60,606,443 / 59,442,582 (1.01958x) |

- Ours improved vs §18 (clean prior) by 1.76x / 1.92x / 2.09x and vs
  §13.5 loaded by -27% / -22% / -15% (gallery only 3 rounds so noisy); the
  reference was faster too in this cleaner session (57 vs §18 56.5 ms for
  512; 5520 vs 5484 ms 30MP; 6334 vs 5471 ms gallery under 3-round noise).
  All three are now ~2.2-3.1x faster than the reference, versus 1.24x/1.50x/
  1.29x in §18 and 1.79x/2.41x/2.48x in §13.5; context bakeopt2 absolute
  baselines (512 34.15 ref 61.28; 30MP 2303 vs 5706; gallery 2381 vs 5911)
  are all older/loaded and are superseded by this clean-ish refresh.
- **Outputs byte-identical to sections 11/13/18:** 512 823,365 B sha256
  `702c6fad6f...` (full `702c6fad852a3d894761ac0064c0824070bd27f641a6326cd038c28ebb6957e8`),
  30MP 46,803,066 B `ba9ba154...`, gallery 60,606,443 B `f714cde7...`;
  reference 822,840 / 45,931,682 / 59,442,582 B (sha256
  `5db6d1f1...`/`5d128c42...`/`7e62274a...`).  `bake_cli check` on all three:
  probe_stage=0, decode_ok=true, decoded checksums 117,868,215 /
  11,325,748,577 / 8,678,294,406 unchanged; 512 meta max_boost=7704.684,
  30MP 2369.471, gallery 25.089 (cap_max ~4.925-4.926).

### 22.6 Verification and honest caveats

- `verify/purerun:purerun_verify` exit 0: 420 16x16 len=2942, 17x13 len=2983,
  444 16x16 len=3123, 17x13 len=3117, `pure_vs_shim` total=0, `exact=1024`/884,
  `guards_ok=true`.
- Pipeline fixture/lengths: `pure_bytes=213046`, `pure444_bytes=401157`,
  `shim_bytes=212694`, `cpp_bytes=399974`; all 25+ new/existing COMP lines
  have `bad=0` and identical `chk`/`len_sum`/`warm_len` across all 15 rounds
  (e.g. `enc_color_pure420` chk=2360 warm_len=208931 len_sum=1044655;
  `dec_color_pure420` chk=2200; `dec_color_pure422_grad` and shim chk=2575;
  `dec_color_pure440_fill` chk=2145; real 420/444/422/440 chk 2280/2225/2325/2250
  matching their shims; `dec_apply` chk=2630; `enc_pure` E2E chk=2360
  len_sum=1065230).  Every common field matches `purepipeline_raw_bench4_clean.txt`
  byte-for-byte; all §16/§18/§19/§21 checks remain unchanged.
- Full `bazel build //:uhdr` theorem+typing verdict green (no source/spec/proof
  changes in this task); all bench/bake/verify binaries built.  `//:uhdr` and
  benchmark targets built with `--jobs=1` via the repo systemd-run convention.
- **Load caveats:** measurements ran on the shared host while sibling Bazel
  proof builds were active (load ~32->12 pipeline, ~7 purejpeg, ~12 bake);
  CPU frequency/load drift affects absolute medians (a few percent to ~2x for
  bake gallery in prior loaded sessions); interleaved paired min/median and
  ratios on pinned core 5 are the reported comparison.  C++ baseline remains
  directional exactly as §10/12/14/15/16/18 (HDR intent 32bppRGBA1010102/HLG
  vs RGBA8888; decoder RGBAHalfFloat/LINEAR/FLT_MAX vs RGBA8888/LINEAR/weight
  1.0; stream sizes 399974 C++, 401157 pure 444, 212694 shim 420).
  Bake reference uses BestQuality two-pass, preserves the SDR compressed base
  and may use multiple threads while our CLI is pinned one core.  All
  benchmark outputs and checks are unchanged from prior sessions.

## 23. Final full reproducible benchmark refresh on master `4717a8b` after encfast9, decfast10 and applyfa2 (branch `benchfinal`, 2026-12-21)

Status: worktree `/home/mgt/projects/libultrahdr-benchfinal`, HEAD `4717a8b`
(identical to `origin/master` at run time; includes encfast9 #169,
decfast10 #170, applyfa2 #168 and fastproof15 docs/proofs with no code change,
on top of `ab9b73f`).  No `src/`, `specs/` or `proofs/` changes and no harness
changes in this task; only benchmark runs and docs.  Build via the repo
convention (`systemd-run --user --scope --collect --unit=b-benchfinal
-p MemoryMin=10G ... bazel build //:uhdr
//bench/purepipeline:purepipeline_perf //bench/purejpeg:purejpeg_perf
//bench/purejpeg:purejpeg_perf_dev //bake:bake_cli
//verify/purerun:purerun_verify --jobs=1`): 314 actions, 515.9 s elapsed,
critical path 230.2 s, green; `//:uhdr` theorem+typing verdict passed with no
new axioms.

Methodology identical to sections 18/22: 512x512 synthetic RGBA/SDR/HDR
gradient, s=8, q=90, realtime one-pass, XMP off, luminance on, base-cg on; 15
interleaved pinned-core (core 5) O3 whole-program `purepipeline_perf` rounds
vs the g++ `-O3` C++ baseline (static `libuhdr.a` from
`/home/mgt/.hermes/cache/scratch/bench5/uhdr-build`, v2.0.2) and libjpeg shim
drivers, with all optional fixtures enabled: `genratios.c` 422/440
gradient+dense and `genreal.c` real-photo 420/444/422/440 from
`REALSRC=/home/mgt/.hermes/cache/scratch/benchfinal/gallery-primary.jpg`.
15 interleaved core-5 rounds of standalone `bench/purejpeg`
(O3/dev/C-shim/direct-libjpeg) and `bake/bench.py` explicit mode for 512 (15
rounds), 30MP (5 rounds), gallery (3 rounds).  **Load caveat:** shared 12-vCPU
x86-64 host with sibling Bazel work; load average ~14-13 during pipeline,
~14 during purejpeg, ~16-22 during bake (decaying from ~16).  Interleaved
min/median and paired same-session ratios are primary; absolute times move
with load/frequency, so differences of a few percent across sessions are
noise and no absolute number is a hardware floor.  Raw logs in
`/home/mgt/.hermes/cache/scratch/benchfinal/`: `purepipeline_raw.txt` +
`purepipeline_summary.txt`, `purejpeg_raw.txt` + `purejpeg_summary.txt`,
`bake_512.txt`, `bake_30mp.txt`, `bake_gallery.txt`, and
`bake_out_{512,30mp,gallery}/{ours,ref}.jpg`.

### 23.1 End-to-end pipeline: section 22 -> section 23 and comparators

| Pipeline | Build | §22 med ns/px | §23 min ns/px | §23 med ns/px | §23 med ms/img | Change vs §22 (med) | vs comparator (med) |
|---|---|---:|---:|---:|---:|---:|---:|
| `enc_pure` (420 default) | Rattle O3 | 7.983 | 7.691 | **7.998** | **2.097** | flat (+0.2%) | **0.972x vs shim** (8.229; shim control moved +9.1%); **4.51x faster than C++** (36.098) |
| `enc_pure_444` | Rattle O3 | 11.883 | 11.760 | **12.143** | **3.183** | +2.2% | 1.476x slower than shim; 2.97x faster than C++ |
| `enc_shim` | Rattle O3 | 7.546 | 7.764 | **8.229** | **2.157** | +9.1% | control |
| `enc_cpp` | C++ libultrahdr | 33.517 | 34.992 | **36.098** | **9.463** | +7.7% | control |
| `dec_pure` (420 default) | Rattle O3 | 10.457 | 10.509 | **10.719** | **2.810** | +2.5% | **1.062x slower than shim** (10.091); **6.62x faster than C++** (70.943) |
| `dec_pure_444` | Rattle O3 | 17.080 | 17.123 | **17.564** | **4.604** | +2.8% | 1.741x slower than shim; 4.04x faster than C++ |
| `dec_shim` | Rattle O3 | 9.881 | 9.974 | **10.091** | **2.645** | +2.1% | control |
| `dec_cpp` | C++ libultrahdr | 67.708 | 69.656 | **70.943** | **18.597** | +4.8% | control |

- **Against §22 / recent waves:** in this session the C++ baseline rose
  +7.7% / +4.8%, `enc_shim` +9.1%, `dec_shim` +2.1%, while pure 420 encode
  stayed flat (+0.2%) and pure decoders moved +2.5-2.8%; pure-vs-shim 420
  encode is now **0.972x** (slightly faster in this session; §22 1.058x) and
  decode **1.062x** (similar to §22 1.058x).  Pure is 4.51x / 6.62x faster
  than C++.  Paired wave reports on these commits recorded encfast9 E2E
  420 -4.58%, 444 -2.08%, gradient420 -6.31%, dense420 -1.88%; decfast10
  direction ratios -1-2.9%; applyfa2 `dec_apply` -1.1%; fastproof15 had no
  code change.  In this unpaired refresh the encode colour stage reproduces
  the encfast9 direction (gradient420 -5.9%, 444 gradient -1.1%, dense 420
  -0.5%) and `dec_apply` is 0.697 ms (+1.3% vs §22 0.688 with flat shim
  controls), so the small decode/apply paired gains are below this
  session's load drift; absolute E2E comparisons are dominated by the host
  movement above and same-session ratios are the stable result.

### 23.2 Component breakdown: Rattle O3, one call per 512x512 image (n=15, min/med)

Median ms = med ns/1e6, ns/px = med ns/262144.

| Component | min / med ns/call | med ms | ns/px | Change vs §22 | Share / ratio |
|---|---:|---:|---:|---:|---|
| `enc_prepare` | 564,564.2 / **569,093.6** | 0.569 | 2.171 | +1.8% vs 0.559 ms | 27.1% of pure enc |
| `enc_imggen` | 558,125.4 / **563,148.6** | 0.563 | 2.148 | +1.1% vs 0.557 ms | 98.9% of prepare |
| `enc_color_pure420` (gradient) | 1,305,869.2 / **1,318,474.8** | **1.318** | 5.030 | **-5.9% vs §22 1.400 ms** | **62.9% of pure enc**; 1.092x shim colour (1.208 ms, 4.606 ns/px) |
| `enc_color_pure` (444 gradient) | 2,378,981.4 / **2,407,179.8** | **2.407** | 9.183 | -1.1% vs §22 2.433 ms | 75.6% of 444 enc; 1.993x shim colour |
| `enc_color_pure420_fill` (dense) | 628,565.0 / **637,607.2** | 0.638 | 2.432 | -0.5% vs §22 0.641 ms | 0.528x shim colour |
| `enc_color_pure_fill` (444 dense) | 1,061,431.2 / **1,076,061.4** | 1.076 | 4.105 | -0.2% vs §22 1.078 ms | 0.891x shim colour |
| `enc_gray_pure` | 43,236.4 / **44,985.6** | 0.045 | 0.172 | flat | 2.15% of pure enc |
| `enc_finalize` | 51,442.4 / **60,636.0** | 0.061 | 0.231 | +12 µs (noise) | 2.89% of pure enc |
| `enc_color_shim` / `enc_gray_shim` | 1,194,544.0 / 1,207,522.0; 14,795.0 / 15,107.6 | 1.208; 0.015 | 4.606; 0.058 | +1.2% / flat (controls) | shim stages |
| `dec_probe` | 172.57 / **173.37** | 0.0002 | 0.001 | flat | negligible |
| `dec_color_pure420` (420 gradient) | 2,029,029.2 / **2,062,015.6** | **2.062** | 7.866 | +1.6% vs §22 2.029 ms | **73.4% of pure dec**; 1.125x shim colour (1.832 ms, 6.990 ns/px) |
| `dec_color_pure` (444 gradient) | 3,790,453.4 / **3,859,112.6** | **3.859** | 14.721 | +2.4% vs §22 3.768 ms | 80.1% of 444 dec; 2.106x shim colour |
| `dec_gray_pure` | 46,091.2 / **49,108.4** | 0.049 | 0.187 | flat | 1.75% of pure dec |
| `dec_apply` | 693,714.2 / **697,046.8** | **0.697** | 2.659 | +1.3% vs §22 0.688 ms (applyfa2 paired -1.1% masked by load) | **24.8% of pure dec** |
| `dec_color_shim` / `dec_gray_shim` | 1,823,679.2 / 1,832,351.2; 20,354.0 / 20,595.0 | 1.832; 0.021 | 6.990; 0.079 | flat controls (≤0.5%) | shim stages |

- Component sums: encode (`prepare` + `color420` + `gray` + `finalize`,
  excluding separately-timed `imggen`) = 1.993 ms vs E2E 2.097 ms (+0.104 ms,
  5.0% wrapper/return/alloc/load; §22 gap was 2.0%); decode (`color420` +
  `gray` + `apply` + `probe`) = 2.808 ms vs E2E 2.810 ms (-0.002 ms, noise).
  Shim encode components 1.223 ms vs shim E2E 2.157 ms, shim decode 1.853 ms
  vs 2.645 ms.
- Colour encode remains the dominant pure stage (62.9% at 1.318 ms, 1.09x
  shim colour); decode is colour 73.4% + apply 24.8%, and pure colour decode
  is 1.13x shim colour.

### 23.3 Per-sampling / per-fixture decode (all ratios available)

Pure decoder component medians/min in ns/px (ms/image in parentheses) with
matching libjpeg shim control on the same fixture bytes; gradient =
pipeline 512x512 q90 gradient, dense = same-fixture dense fill, real =
512x512 q90 from real photo source (`gallery-primary.jpg`).  All have
`bad=0` and `chk` identical to shim and identical to §22; stream lengths in
bytes unchanged.

| Sampling / fixture | Stream B (pure=shim where JS) | Pure min ns/px | Pure med ns/px | Pure med ms | Shim med ns/px (ms) | Pure/shim med |
|---|---:|---:|---:|---:|---:|---:|
| 4:2:0 gradient | 213046 (pure JPEGR) / 212694 (shim) | 7.740 | **7.866** | 2.062 | 6.990 (1.832) | 1.125x |
| 4:2:0 dense | 105748 pure / 86478 shim | 2.549 | **2.578** | 0.676 | 2.348 (0.615) | 1.098x |
| 4:2:0 real | 177901 | 7.051 | **7.136** | 1.871 | 6.328 (1.659) | 1.128x |
| 4:4:4 gradient | 401157 pure (444 JPEGR) / 212694 shim | 14.459 | **14.721** | 3.859 | 6.990 (1.832) | 2.106x |
| 4:4:4 dense | 206127 pure / 86478 shim | 4.004 | **4.075** | 1.068 | 2.348 (0.615) | 1.736x |
| 4:4:4 real | 276354 | 11.486 | **11.633** | 3.050 | 10.149 (2.660) | 1.146x |
| 4:2:2 gradient | 273470 | 10.174 | **10.285** | 2.696 | 9.086 (2.382) | 1.132x |
| 4:2:2 dense | 111217 | 2.749 | **2.803** | 0.735 | 2.840 (0.745) | **0.987x** (faster) |
| 4:2:2 real | 209480 | 8.587 | **8.715** | 2.285 | 7.576 (1.986) | 1.150x |
| 4:4:0 gradient | 268160 | 9.629 | **9.768** | 2.561 | 9.711 (2.546) | 1.006x |
| 4:4:0 dense | 115250 | 2.688 | **2.729** | 0.715 | 3.664 (0.961) | **0.745x** (faster) |
| 4:4:0 real | 206252 | 8.437 | **8.638** | 2.264 | 8.304 (2.177) | 1.040x |

Ratios are within ~1-2% of §22 across all 12 cells (e.g. 4:4:0 dense 0.745x
vs 0.728x, 4:2:2 dense 0.987x vs 0.960x, 4:4:4 gradient 2.106x vs 2.057x);
4:4:0/4:2:2 dense remain faster than the shim and 4:4:4 gradient remains
the largest gap.  Fixture files are byte-identical to §22 (`cmp` equal on all
eight 422/440/real JPEGs; sha256 prefix `fb2cf747...`/`fdbc0855...`,
`81c05c82...`/`938bd965...`, real `38d1162c...`/`3599ff8e...`/`10be7cef...`/
`354dce04...`; sizes 177901/276354/209480/206252 bytes).

### 23.4 Standalone codec kernels (`bench/purejpeg`, n=15, O3 unless noted)

512x512 q90 fixed fill fixture; gradient kernels also time the matched
pipeline gradient fixture.  ns/px min/med, med ms/image.

| Kernel | §22 med ns/px | §23 min / med ns/px | §23 med ms | Change vs §22 | vs libjpeg/shim med |
|---|---:|---:|---:|---:|---:|
| `dec_gray_pure` (O3) | 3.352 | 3.529 / **3.664** | 0.960 | +9.3% (control drift) | 2.61x slower than libjpeg 1.403 (shimc 1.437) |
| `dec_color_pure` (420 fill) | 2.190 | 2.181 / **2.330** | 0.611 | +6.4% | **0.933x libjpeg** 2.497 (shimc 2.537) — faster |
| `dec_color_pure_fill` (dense) | 2.325 | 2.349 / **2.498** | 0.654 | +7.4% | 1.000x libjpeg 2.497 (parity); 0.993x shim 2.517 |
| `dec_color_pure_grad` (420 gradient) | 7.496 | 8.054 / **8.212** | 2.153 | +9.6% | 1.108x shim grad 7.413 |
| `dec_color_pure_grad_lj` | 7.500 | 7.976 / **8.113** | 2.127 | +8.2% | libjpeg-encoded fixture, same pure decoder |
| `enc_gray_pure` | 3.564 | 3.065 / **3.260** | 0.854 | -8.5% | 1.80x slower than libjpeg 1.815 (shim 1.698) |
| `enc_color_pure` (444 fill) | 4.171 | 4.099 / **4.361** | 1.143 | +4.6% | 1.82x slower than libjpeg 2.394 (shim 2.254) |
| `enc_color420_pure` (fill) | 2.426 | 2.460 / **2.573** | 0.675 | +6.1% | 1.075x slower than libjpeg 2.394 (shim 2.254) |
| `enc_color_pure_grad` (444) | 9.283 | 9.280 / **9.860** | 2.585 | +6.2% | 1.07x pipeline colour 9.183 |
| `enc_color420_pure_grad` | 5.312 | 5.152 / **5.355** | 1.404 | +0.8% | 1.06x pipeline colour 5.030 |

- Dev build (`ulimit -s unlimited`): `dec_color_pure` 7.947 / **8.907**
  (2.335 ms), `enc_color_pure` 7.423 / **7.812** (2.048 ms),
  `enc_color420_pure` 4.419 / **4.656** (1.221 ms); O3 is 3.82x / 1.79x /
  1.81x faster on these kernels.  C controls rose with load (dec_color_shimc
  2.537 vs §22 2.366, libjpeg 2.497 vs 2.318; enc_color_shimc 2.356 vs
  2.097, libjpeg 2.394 vs 2.147; enc_gray shimc 1.733, libjpeg 1.815;
  dec_gray shimc 1.437, libjpeg 1.403), so kernel-vs-libjpeg ratios are the
  stable comparison and all remain in the same shape as §22.
- O3 micro med: `fdct` 1574.39 ns/block (24.600 ns/px derived), `ifdct_islow`
  74.17 (1.159), `idct_islow` 296.53 (4.633), `quantize_safe` 1.90,
  `rgb_to_ycbcr` 4.99, `ycbcr_to_rgb` 4.33, `huff_encode_symbol` 1.12,
  `huff_decode_fast` 5.52, `huff_decode_slow` 7.99, `huff_put` 4.73,
  `put_bits` 1.90, `level_shift` 0.69.  (Exact per-kernel rows in
  `bench/purejpeg/last_run_summary.txt`.)

### 23.5 Bake CLI: all three fixtures vs reference and §22

Pinned core 5 interleaved `bake/bench.py` explicit mode; 512 synthetic
`bake_fixtures/{hdr_src.jpg,sdr.jpg}` 15 rounds, 30MP
`bake_big/{img1_hdr.uhdr.jpg,img1_sdr.jpg}` 5 rounds, gallery
`gallery-20261121-MGT07181-merge.jpg` + `gallery-primary.jpg` 3 rounds.
Note: 30MP/gallery ran while host load rose to ~16-22.

| Case | §22 ours med ms | §23 ours min / med ms | §23 ref min / med ms | ref/ours med (min) | §23 ours / ref bytes | vs §22 ours / ref |
|---|---:|---:|---:|---:|---:|---:|
| 512 synthetic (15 rounds) | 25.82 | **27.66 / 29.04** | 61.55 / 63.28 | **2.179x** (2.225x) | 823,365 / 822,840 (1.00064x) | +12.5% / +10.7% |
| 30MP derived (5 rounds) | 1902.59 | **2075.39 / 2321.14** | 5891.45 / 6468.19 | **2.787x** (2.839x) | 46,803,066 / 45,931,682 (1.01897x) | +22.0% / +17.2% |
| real gallery (3 rounds) | 2025.67 | **1904.73 / 1984.29** | 5798.58 / 5877.64 | **2.962x** (3.044x) | 60,606,443 / 59,442,582 (1.01958x) | -2.0% / -7.2% |

- Ratios are 2.18x / 2.79x / 2.96x (min 2.23x / 2.84x / 3.04x) vs 2.21x /
  2.90x / 3.13x in §22; absolute times both moved with host load in the same
  direction, so ratios remain ~2.2-3.0x faster than the reference.
- **Outputs byte-identical to §11/§14/§22:** ours 512 823,365 B sha256
  `702c6fad6f...` (full
  `702c6fad852a3d894761ac0064c0824070bd27f641a6326cd038c28ebb6957e8`),
  30MP 46,803,066 B `ba9ba154be...`, gallery 60,606,443 B `f714cde76d...`;
  reference 822,840 / 45,931,682 / 59,442,582 B (`5db6d1f1...`/`5d128c42...`/
  `7e62274a...`).  `bake_cli check` all three: `probe_stage=0`, bytes match,
  `decode_ok=true`, decoded checksums 117,868,215 / 11,325,748,577 /
  8,678,294,406 unchanged; meta max_boost 7704.684 / 2369.471 / 25.089,
  cap_max 4.926/4.926/4.925.

### 23.6 Verification and honest caveats

- `//:uhdr` full theorem+typing verdict green (314 actions, 515.9 s elapsed,
  critical path 230.2 s; no source/spec/proof changes).
- `verify/purerun:purerun_verify` passes: 420 16x16 len=2942, 17x13 len=2983,
  444 16x16 len=3123, 17x13 len=3117, `pure_vs_shim total=0`,
  `exact=1024`/884, `guards_ok=true`.
- **Checksums/lengths unchanged:** all 52 pipeline raw keys and all 63
  purejpeg raw keys have identical non-timing fields across all 15 rounds and
  are byte-identical to the §22 `bench5` raw logs (verified programmatically:
  0 mismatches, 0 diffs, all `bad=0`); pipeline fields include
  `pure_bytes=213046`, `pure444_bytes=401157`, `shim_bytes=212694`,
  `cpp_bytes=399974`; fixture files 422/440 273470/111217 and 268160/115250 B
  and real 177901/276354/209480/206252 B; purejpeg fixtures
  `gray_bytes=66762 color_bytes=86478`.
- **Load caveats:** pipeline load ~14-13, purejpeg ~14, bake ~16-22 on the
  shared host with sibling Bazel builds active; absolute medians moved
  +1-10% (some controls) relative to §22 while same-session paired ratios
  stayed stable.  Interleaved min/median and ratios on pinned core 5 are the
  reported result; C++ baseline remains directional (HDR intent
  32bppRGBA1010102/HLG vs RGBA8888; stream 399974 vs 401157/212694 B).
  Bake reference uses BestQuality two-pass, preserves SDR base and may use
  multiple threads while our CLI is pinned one core.  All benchmark outputs and
  checks unchanged from prior sessions.

## 24. Final benchmark refresh on master `01831f4` with new bakesize2 outputs (branch `benchlast`, 2026-12-21)

Status: worktree `/home/mgt/projects/libultrahdr-benchlast`, HEAD `01831f4`
(identical to `origin/master` at run time; includes `d571973` bakesize2 exact
encoder/new bake outputs, `ecef6e8` planar4 and the wideproof/Q20 proof
commits, on top of `4717a8b`).  No `src/`, `specs/`, `proofs/` or harness
changes in this task; only benchmark runs and docs.  Build via the repo
convention (`systemd-run --user --scope --collect --unit=b-benchlast
-p MemoryMin=10G ... bazel build //:uhdr
//bench/purepipeline:purepipeline_perf //bench/purejpeg:purejpeg_perf
//bench/purejpeg:purejpeg_perf_dev //bake:bake_cli
//verify/purerun:purerun_verify --jobs=1`): green; full `//:uhdr`
theorem+typing verdict passed with no new axioms.  Final validation build
177.2 s elapsed, critical path 162.7 s, 309 action-cache hits + 4 executed
sandbox processes (314 cumulative target actions).

Methodology identical to sections 22/23: 512x512 synthetic RGBA/SDR/HDR
gradient, s=8, q=90, realtime one-pass, XMP off, luminance on, base-cg on; 15
interleaved pinned-core (core 5) O3 whole-program `purepipeline_perf` rounds
vs the g++ `-O3` C++ baseline (static `libuhdr.a` from
`/home/mgt/.hermes/cache/scratch/bench5/uhdr-build`, v2.0.2) and libjpeg shim
drivers, with all optional fixtures enabled: `genratios.c` 422/440
gradient+dense and `genreal.c` real-photo 420/444/422/440 from
`REALSRC=/home/mgt/.hermes/cache/scratch/benchfinal/gallery-primary.jpg`.
15 interleaved core-5 rounds of standalone `purejpeg` (O3/dev/C-shim/direct
libjpeg) and `bake/bench.py` explicit mode for 512 (15 rounds), 30MP (5
rounds), gallery (3 rounds) with the existing fixture inputs.  **Load caveat:**
shared 12-vCPU x86-64 host with sibling Bazel proof work; observed end-of-run
load average was ~13.2 (~13.4 15-min) during pipeline, ~11.2 (~13.0 15-min)
during purejpeg, ~9.6 during 512 bake and ~4.6 during 30MP/gallery
(load fell as sibling builds ended).  Interleaved min/median and paired
same-session ratios are primary; absolute times fell with the lighter host
relative to §23 (which ran at ~13-22) and are not a hardware floor.  Raw logs
in `/home/mgt/.hermes/cache/scratch/benchmaster01831/`:
`purepipeline_raw.txt` + `purepipeline_summary.txt`,
`purejpeg_raw.txt` + `purejpeg_summary.txt`,
`bake_512.txt`, `bake_30mp.txt`, `bake_gallery.txt`, and
`bake_out_{512,30mp,gallery}/{ours,ref}.jpg`.

### 24.1 End-to-end pipeline: section 23 -> section 24 and comparators

| Pipeline | Build | §23 med ns/px | §24 min ns/px | §24 med ns/px | §24 med ms/img | Change vs §23 (med) | vs comparator (med) |
|---|---|---:|---:|---:|---:|---:|---:|
| `enc_pure` (420 default) | Rattle O3 | 7.998 | 7.572 | **7.709** | **2.021** | -3.6% (load) | **1.004x slower than shim** (7.679; 2.013 ms); **4.48x faster than C++** (34.543; 9.055 ms) |
| `enc_pure_444` | Rattle O3 | 12.143 | 11.599 | **11.691** | **3.065** | +3.7% (load) | 1.522x slower than shim; 2.95x faster than C++ |
| `enc_shim` | Rattle O3 | 8.229 | 7.498 | **7.679** | **2.013** | -6.7% | control |
| `enc_cpp` | C++ libultrahdr | 36.098 | 33.285 | **34.543** | **9.055** | -4.3% | control |
| `dec_pure` (420 default) | Rattle O3 | 10.719 | 10.394 | **10.482** | **2.748** | -2.2% | **1.053x slower than shim** (9.957; 2.610 ms); **6.61x faster than C++** (69.244; 18.152 ms) |
| `dec_pure_444` | Rattle O3 | 17.564 | 17.038 | **17.165** | **4.500** | -2.3% | 1.724x slower than shim; 4.03x faster than C++ |
| `dec_shim` | Rattle O3 | 10.091 | 9.857 | **9.957** | **2.610** | -1.3% | control |
| `dec_cpp` | C++ libultrahdr | 70.943 | 67.054 | **69.244** | **18.152** | -2.4% | control |

- **Against §23:** all controls and pure paths fell 1-7% with the lighter host
  (shim encode -6.7%, C++ encode/decode -4.3%/-2.4%, pure encode/decode
  -3.6%/-2.2%); paired ratios keep the same shape: pure 420 encode is
  **0.996x shim** (essentially parity, slightly faster; §23 0.972x), 444
  encode 1.522x shim, pure 420 decode **1.053x** shim (slightly better than
  §23 1.062x), 444 decode 1.724x shim, and pure is 4.48x / 6.61x faster
  than the directional C++ baseline.  Streams and checks are unchanged after
  bakesize2/planar4 (planar4 only adds sampling/stride exposure; default
  420/444 pipeline outputs identical).

### 24.2 Component breakdown: Rattle O3, one call per 512x512 image (n=15, min/med)

Median ms = med ns/1e6, ns/px = med ns/262144.

| Component | min / med ns/call | med ms | ns/px | Change vs §23 | Share / ratio |
|---|---:|---:|---:|---:|---|
| `enc_prepare` | 556,076.0 / **564,454.4** | 0.564 | 2.153 | -0.9% vs 0.569 ms | 27.9% of pure enc |
| `enc_imggen` | 555,297.2 / **557,120.6** | 0.557 | 2.125 | -1.1% vs 0.563 ms | 98.7% of prepare |
| `enc_color_pure420` (gradient) | 1,300,314.8 / **1,307,534.0** | **1.308** | 4.988 | -0.8% vs §23 1.318 ms | **64.7% of pure enc**; 1.095x shim colour (1.195 ms, 4.559 ns/px) |
| `enc_color_pure` (444 gradient) | 2,365,579.6 / **2,376,090.0** | **2.376** | 9.064 | -1.3% vs §23 2.407 ms | 77.5% of 444 enc; 1.988x shim colour |
| `enc_color_pure420_fill` (dense) | 624,144.0 / **631,277.2** | 0.631 | 2.408 | -1.1% vs §23 0.638 ms | 0.528x shim colour |
| `enc_color_pure_fill` (444 dense) | 1,052,915.2 / **1,071,094.8** | 1.071 | 4.086 | -0.5% vs §23 1.076 ms | 0.896x shim colour |
| `enc_gray_pure` | 43,245.2 / **43,968.4** | 0.044 | 0.168 | -2.2% (noise) | 2.18% of pure enc |
| `enc_finalize` | 45,036.4 / **54,014.4** | 0.054 | 0.206 | -11.5% (noise) | 2.67% of pure enc |
| `enc_color_shim` / `enc_gray_shim` | 1,187,728.0 / 1,195,067.6; 14,798.2 / 14,993.2 | 1.195; 0.015 | 4.559; 0.057 | -1.1% / flat (controls) | shim stages |
| `dec_probe` | 171.63 / **173.38** | 0.0002 | 0.001 | flat | negligible |
| `dec_color_pure420` (420 gradient) | 2,021,201.8 / **2,028,489.6** | **2.028** | 7.738 | -1.6% vs §23 2.062 ms | **73.8% of pure dec**; 1.106x shim colour (1.834 ms, 6.996 ns/px) |
| `dec_color_pure` (444 gradient) | 3,757,139.8 / **3,774,370.6** | **3.774** | 14.398 | -2.2% vs §23 3.859 ms | 84.0% of 444 dec; 2.058x shim colour |
| `dec_gray_pure` | 44,247.6 / **49,315.8** | 0.049 | 0.188 | flat | 1.79% of pure dec |
| `dec_apply` | 687,034.4 / **694,750.8** | **0.695** | 2.650 | -0.3% vs §23 0.697 ms | **25.3% of pure dec** |
| `dec_color_shim` / `dec_gray_shim` | 1,816,670.4 / 1,833,892.6; 20,051.0 / 20,606.8 | 1.834; 0.021 | 6.996; 0.079 | +0.1% / flat controls | shim stages |

- Component sums: encode (`prepare` + `color420` + `gray` + `finalize`,
  excluding separately-timed `imggen`) = 1.970 ms vs E2E 2.021 ms (-0.051 ms,
  -2.5% timing overlap/noise; §23 gap +5.0%); decode (`color420` + `gray` +
  `apply` + `probe`) = 2.772 ms vs E2E 2.748 ms (+0.024 ms, +0.9% noise).
  Shim encode components 1.210 ms vs shim E2E 2.013 ms, shim decode 1.855 ms
  vs 2.610 ms.
- Colour encode remains the dominant pure stage (64.7% at 1.308 ms, 1.095x
  shim colour); decode is colour 73.8% + apply 25.3%, pure colour decode
  1.106x shim colour; pure dense fill decoders 0.669 ms / 1.051 ms.

### 24.3 Per-sampling / per-fixture decode (all ratios available)

Pure decoder component medians/min in ns/px (ms/image in parentheses) with
matching libjpeg shim control on the same fixture bytes; gradient =
pipeline 512x512 q90 gradient, dense = same-fixture dense fill, real =
512x512 q90 from real photo source (`gallery-primary.jpg`).  All have
`bad=0` and `chk` identical to shim and identical to §22/§23; stream lengths in
bytes unchanged.

| Sampling / fixture | Stream B (pure=shim where JS) | Pure min ns/px | Pure med ns/px | Pure med ms | Shim med ns/px (ms) | Pure/shim med |
|---|---:|---:|---:|---:|---:|---:|
| 4:2:0 gradient | 213046 (pure JPEGR) / 212694 (shim) | 7.710 | **7.738** | 2.028 | 6.996 (1.834) | 1.106x |
| 4:2:0 dense | 105748 pure / 86478 shim | 2.522 | **2.553** | 0.669 | 2.338 (0.613) | 1.092x |
| 4:2:0 real | 177901 | 7.019 | **7.030** | 1.843 | 6.311 (1.654) | 1.114x |
| 4:4:4 gradient | 401157 pure (444 JPEGR) / 212694 shim | 14.332 | **14.398** | 3.774 | 6.996 (1.834) | 2.058x |
| 4:4:4 dense | 206127 pure / 86478 shim | 3.963 | **4.010** | 1.051 | 2.338 (0.613) | 1.715x |
| 4:4:4 real | 276354 | 11.395 | **11.464** | 3.005 | 10.111 (2.651) | 1.134x |
| 4:2:2 gradient | 273470 | 10.109 | **10.163** | 2.664 | 9.046 (2.371) | 1.123x |
| 4:2:2 dense | 111217 | 2.704 | **2.722** | 0.714 | 2.820 (0.739) | **0.965x** (faster) |
| 4:2:2 real | 209480 | 8.509 | **8.567** | 2.246 | 7.571 (1.985) | 1.132x |
| 4:4:0 gradient | 268160 | 9.563 | **9.602** | 2.517 | 9.705 (2.544) | **0.989x** |
| 4:4:0 dense | 115250 | 2.647 | **2.680** | 0.703 | 3.659 (0.959) | **0.732x** (faster) |
| 4:4:0 real | 206252 | 8.405 | **8.450** | 2.215 | 8.281 (2.171) | 1.020x |

Ratios are within ~1-2% of §23 across all 12 cells (e.g. 4:4:0 dense 0.732x
vs 0.745x, 4:2:2 dense 0.965x vs 0.987x, 4:4:4 gradient 2.058x vs 2.106x);
4:4:0/4:2:2 dense remain faster than the shim and 4:4:4 gradient remains
the largest gap.  Fixture files are byte-identical to bench5/benchfinal
(sha256 `fb2cf747...`/`fdbc0855...`, `81c05c82...`/`938bd965...`, real
`38d1162c...`/`3599ff8e...`/`10be7cef...`/`354dce04...`; sizes
273470/111217/268160/115250 and 177901/276354/209480/206252 bytes).

### 24.4 Standalone codec kernels (`bench/purejpeg`, n=15, O3 unless noted)

512x512 q90 fixed fill fixture; gradient kernels also time the matched
pipeline gradient fixture.  ns/px min / med, med ms/image.

| Kernel | §23 med ns/px | §24 min / med ns/px | §24 med ms | Change vs §23 | vs libjpeg/shim med |
|---|---:|---:|---:|---:|---:|
| `dec_gray_pure` (O3) | 3.664 | 3.320 / **3.404** | 0.892 | -7.1% (host) | 2.63x slower than libjpeg 1.293 (shimc 1.305) |
| `dec_color_pure` (420 fill) | 2.330 | 2.126 / **2.142** | 0.561 | -8.1% | **0.924x libjpeg** 2.318 (shimc 2.372) — faster |
| `dec_color_pure_fill` (dense) | 2.498 | 2.249 / **2.261** | 0.593 | -9.5% | 0.975x libjpeg 2.318 (shim 2.372) — slightly faster |
| `dec_color_pure_grad` (420 gradient) | 8.212 | 7.396 / **7.427** | 1.947 | -9.6% | 1.065x shim grad 6.974 |
| `dec_color_pure_grad_lj` | 8.113 | 7.419 / **7.436** | 1.949 | -8.4% | libjpeg-encoded fixture, same pure decoder |
| `enc_gray_pure` | 3.260 | 3.006 / **3.015** | 0.790 | -7.5% | 1.84x slower than libjpeg 1.636 (shim 1.579) |
| `enc_color_pure` (444 fill) | 4.361 | 4.002 / **4.030** | 1.056 | -7.6% | 1.87x slower than libjpeg 2.152 (shimc 2.099) |
| `enc_color420_pure` (fill) | 2.573 | 2.358 / **2.377** | 0.623 | -7.6% | 1.105x slower than libjpeg 2.152 (shim 2.099) |
| `enc_color_pure_grad` (444) | 9.860 | 9.028 / **9.070** | 2.378 | -8.0% | 1.001x pipeline colour 9.064 |
| `enc_color420_pure_grad` | 5.355 | 4.953 / **4.970** | 1.298 | -7.2% | 0.996x pipeline colour 4.988 |

- Dev build (`ulimit -s unlimited`): `dec_color_pure` 5.663 (1.485 ms),
  `enc_color_pure` 7.094 (1.860 ms), `enc_color420_pure` 4.232 (1.109 ms);
  O3 2.64x / 1.76x / 1.78x faster.  C controls fell with host load
  (dec_color_shimc 2.372 vs §23 2.537, libjpeg 2.318 vs 2.497; enc_color_shimc
  2.099 vs 2.356, libjpeg 2.152 vs 2.394; enc_gray shimc 1.579, libjpeg
  1.636; dec_gray shimc 1.305, libjpeg 1.293), so kernel-vs-libjpeg ratios
  remain the stable comparison: pure 420 decode matches/slightly beats
  libjpeg (0.924x), dense fill 0.975x, encode fill 1.105x/1.87x, gray 1.84x.
- O3 micro med: `fdct` 1477.30 ns/block (23.083 ns/px derived), `ifdct_islow`
  71.68 (1.120), `idct_islow` 280.22 (4.378), `quantize_safe` 1.79,
  `rgb_to_ycbcr` 4.70, `ycbcr_to_rgb` 4.08, `huff_encode_symbol` 1.06,
  `huff_decode_fast` 5.20, `huff_decode_slow` 7.52, `huff_put` 4.42,
  `put_bits` 1.78, `level_shift` 0.65.  (Exact rows in
  `bench/purejpeg/last_run_summary.txt`.)

### 24.5 Bake CLI with new bakesize2 outputs: all three fixtures vs reference

Pinned core 5 interleaved `bake/bench.py` explicit mode with the existing
fixtures (no source/CLI changes): 512 synthetic
`bake_fixtures/{hdr_src.jpg,sdr.jpg}` 15 rounds, 30MP
`bake_big/{img1_hdr.uhdr.jpg,img1_sdr.jpg}` 5 rounds, gallery
`gallery-20261121-MGT07181-merge.jpg` + `gallery-primary.jpg` 3 rounds.
Reference binary `/home/mgt/.hermes/cache/scratch/libultrahdr-rs-bake-ref/target/release/ultrahdr-bake`.
Load fell from ~9.6 during 512 to ~4.6 during 30MP/gallery.

| Case | §15 ours / ref med ms | §23 ours / ref med ms | §24 ours min / med ms | §24 ref min / med ms | ref/ours med (min) | §24 ours / ref bytes | bytes ratio |
|---|---:|---:|---:|---:|---:|---:|---:|
| 512 synthetic (15 rounds) | 27.08 / 58.67 | 29.04 / 63.28 | **24.82 / 25.23** | 55.96 / 56.35 | **2.233x** (2.255x) | 822,854 / 822,840 | 1.000017x (+14 B) |
| 30MP derived (5 rounds) | 1872.54 / 5465.73 | 2321.14 / 6468.19 | **1850.87 / 1852.83** | 5434.86 / 5438.38 | **2.935x** (2.936x) | 45,931,547 / 45,931,682 | 0.999997x (-135 B) |
| real gallery (3 rounds) | 2004.86 / 5984.55 | 1984.29 / 5877.64 | **1759.28 / 1763.50** | 5427.61 / 5429.33 | **3.079x** (3.085x) | 59,441,805 / 59,442,582 | 0.999987x (-777 B) |

- **New bake outputs match bakesize2 §15.3 exactly, and closed the old §23
  size gap:** ours 512 822,854 B sha256
  `9a44bd98499a2a387725690bed8f673c2e472e1b49ec2fd93433a27b5056a5b6`;
  30MP 45,931,547 B
  `95bb8cccc770db753e3c2cd4fc9028fea825b3cd50a69c62a39dc87b50b3996a`;
  gallery 59,441,805 B
  `d28fe4969e22f0355317733c63bcefa50dfc49364f86ae796f89fc2353179ea2`;
  old §23 sizes were 823,365 / 46,803,066 / 60,606,443 B.  Reference
  822,840 / 45,931,682 / 59,442,582 B (`5db6d1f1...`/`5d128c42...`/`7e62274a...`).
  `bake_cli check` all three new outputs: `probe_stage=0`, `decode_ok=true`,
  checksums 117,841,965 / 11,318,533,659 / 8,677,787,852; meta max_boost
  7704.684 / 2369.471 / 25.089, cap_max 4.926 / 4.926 / 4.925 (matches
  §15.3).
- **Speed vs bakesize2 §15** (measured on 4717a8b before planar4): ours med
  27.08 -> 25.23 (-6.8%), ref 58.67 -> 56.35 (-4.0%), ratio 2.166x ->
  2.233x; 30MP ours 1872.54 -> 1852.83 (-1.1%), ref 5465.73 -> 5438.38
  (-0.5%), ratio 2.919x -> 2.935x; gallery ours 2004.86 -> 1763.50 (-12.0%),
  ref 5984.55 -> 5429.33 (-9.3%), ratio 2.985x -> 3.079x.  Vs loaded §23,
  new absolute times fell 13.1% / 20.2% / 11.1% (ours) and 11.0% / 15.9% /
  7.6% (ref) with the lighter host, so ratios 2.23x / 2.94x / 3.08x are the
  stable result (was 2.18x / 2.79x / 2.96x); still 2.2-3.1x faster than the
  BestQuality reference.

### 24.6 Verification and honest caveats

- `//:uhdr` full theorem+typing verdict green (no source/spec/proof changes;
  full target set with bench instantiations and `bake_cli` built; final
  validation 177.2 s, 309 cached + 4 executed, 314 cumulative actions).
- `verify/purerun:purerun_verify` passes: 420 16x16 len=2942, 17x13 len=2983,
  444 16x16 len=3123, 17x13 len=3117, `pure_vs_shim total=0`,
  `exact=1024`/884, `guards_ok=true`.
- **Checksums/lengths unchanged vs bench5 and benchfinal:** all raw key/tag
  records (53 pipeline records incl. fixture rows; 65 purejpeg records incl.
  fixture rows) have identical non-timing fields across all 15 rounds and
  match both `bench5` and `benchfinal` logs programmatically: 0 missing, 0
  extra, 0 diffs, all lines `bad=0`.  Pipeline fields include
  `pure_bytes=213046`, `pure444_bytes=401157`, `shim_bytes=212694`,
  `cpp_bytes=399974`; fixture files byte-identical to bench5/benchfinal
  (422/440 273470/111217 and 268160/115250 B; real 177901/276354/209480/
  206252 B); purejpeg fixtures `gray_bytes=66762 color_bytes=86478`.
- `bake_cli check` verified on all three new outputs (above) and reference
  outputs; outputs byte-identical to bakesize2 §15.3 shas/sizes and
  `decode_ok=true`.
- **Load caveats:** shared host with sibling Bazel proof builds; observed
  load average 13.2 (pipeline), 11.2 (purejpeg), 9.6 (512 bake), 4.6
  (30MP/gallery).  Both binaries' absolute times fell vs §23 while paired
  same-session ratios stayed stable; C++ baseline remains directional (HDR
  intent 32bppRGBA1010102/99.7 nits target vs RGBA8888; stream 399974 vs
  401157/212694 B).  Bake reference is BestQuality two-pass, preserves SDR
  base and may use multiple threads while ours is pinned one core; only
  existing fixtures/settings exercised.  No benchmark output or check changed
  from prior sessions beyond the expected bakesize2 new bake outputs.
- Directory totals at `01831f4`: `src/*.rt` 66 files / 37,883 lines,
  `specs/*.antt` 76 files / 13,847 lines, `proofs/*.antt` 84 files / 60,907
  lines.

## 25. Gray JPEG decode: beat/parity libjpeg-turbo via shared 64-bit LUT + SIMD ISLOW fast path (branch `graydec`, 2026-12-22, base `e06c0bf`)

Target was the recorded §24.4 grayscale baseline: pure Rattle
`dec_gray_pure` fill 512x512 q90 3.404 ns/px vs libjpeg-turbo 2.1.5
1.293 ns/px (2.63x slower), aiming for ≤1.00x on the same fixture without
regressing other fixtures/kernels.  All optimisations preserve byte-exact
decoded output and the existing contracts/proofs.

### 25.1 Changes kept

1. **Reuse the proven colour-decoder fast kernels for aligned grayscale
   frames (`src/jpeggraydec.rt`, `src/jpegcolordec.rt` visibility only).**
   When `width % 8 == 0 && height % 8 == 0` the gray decoder now uses the
   shared `jpegcolordec` fast path: `DecHuff` (8-bit prefix LUT plus 10-bit
   combined AC lookup `ac10` and 16-bit full lookup `wide`), the 64-bit
   left-aligned entropy buffer with four-byte unstuffed refills, `decode_block_fast`
   (DC/AC decode + exact SIMD/32-bit ISLOW IDCT with sparse row-only/column-only
   fast paths and 64-bit fallback above the `maxd <= 35000` guard), and
   `write_block_full` for direct full 8x8 block stores into the width-wide
   raster.  Only visibility (`pub`) was added to `Bits64`, `DecHuff`,
   `make_dec_huff`, `build_wide_lut`, `decode_block_fast`, `write_block_full`;
   no contracts changed and omitted helpers keep their old path.  Odd/cropped
   frame sizes (e.g. 17x13, 23x19, 31x17 DRI fixtures) still take the old
   `FastBits`/`idct_islow` path unchanged.
2. **Aligned-path DRI support (`wb_restart`)** consumes the expected
   RST0..RST7 marker, resets the DC predictor and handles `restart_interval`
   exactly like the legacy path.
3. **Proof/invariant wiring (`proofs/Invariants.antt`).** Added the
   `jpeggraydec-decode_gray_aligned` loop record (`wb_l` 64-bit cursor bounds,
   countdown `rest_l ≥ 1`, `rst_num ≤ 7`, decreasing `rem_l`) so the new loop
   proves without weakening any contract/requires, without new axioms and
   without `proved = False`.  No goal answers were needed beyond the default
   tactic.
4. **Benchmark/verification harness additions.** `bench/purejpeg` now decodes
   three additional grayscale fixtures from files (gradient, high-frequency
   dense, real-photo `gallery-primary.jpg` resize via `gen_gray.c`) in both
   the Rattle and C harnesses, prints a whole-buffer FNV-1a 64 checksum (`full=`)
   on every gray decoder line, and uses the exact same JPEG bytes for
   pure/shim/shimc/libjpeg.  `verify/jpeggraydec` adds a 16x16 aligned DRI
   (RI=2) fixture to cover the new aligned restart path.

### 25.2 Measurements: 15 interleaved pinned-core O3, same-session before/after + libjpeg-turbo control

Same harness source, O3 whole-program binaries:
`before` = base `e06c0bf` decoder, `after` = this branch, plus C harness
(`gray_bench_c`) for direct libjpeg-turbo 2.1.5 and the shim path.  All runs
alternate order each round on core 9 (`taskset -c 9`) and consume byte-identical
JPEG streams.  Raw log: `/home/mgt/.hermes/cache/scratch/gray_ab15_raw.txt`.
Paired same-round ratios are primary; absolute min/median shown for reference
(host load ~13, so absolute times are host-dependent).

| Fixture (512x512 q90, stream bytes) | Before pure med ns/px | After pure med ns/px | After min ns/px | Libjpeg med ns/px | Shim med ns/px | Paired B/A speedup | Paired After/Libjpeg |
|---|---:|---:|---:|---:|---:|---:|---:|
| fill/dense built-in (`66762`) | 3.418 | **0.885** | 0.875 | 1.298 | 1.290 (shimc 1.324) | **3.864x** | **0.680x** (beats) |
| gradient (`142874`) | 6.284 | **3.205** | 3.163 | 3.846 | 3.860 (shimc 3.886) | **1.962x** | **0.832x** (beats) |
| dense high-freq (`195121`) | 15.217 | **5.296** | 5.283 | 5.693 | 5.682 (shimc 5.680) | **2.874x** | **0.931x** (beats) |
| real photo (`150835`) | 12.771 | **4.547** | 4.528 | 4.784 | 4.808 (shimc 4.802) | **2.808x** | **0.950x** (beats) |

- Paired after/shimc: fill 0.679x, gradient 0.827x, dense 0.932x, real 0.949x;
  paired before/libjpeg: fill 2.629x (matches recorded §24.4 2.63x baseline),
  gradient 1.642x, dense 2.680x, real 2.673x.  Same-round paired min/max
  ranges: fill B/A 1.978-4.155, gradient 1.851-2.177, dense 2.294-3.905,
  real 2.796-3.090.
- **Checksums/bytes verified:** every measured line has `bad=0` and identical
  `chk`, `len_sum`, `stream_len`, `iters`, `px` across before/after and
  pure/shim/shimc/libjpeg; FNV-1a whole-output `full` matches exactly on all
  four fixtures: fill `11457704077128799107`, gradient
  `14549630751022515219`, dense `14744268570133511379`, real
  `1191128592572648623` (chk 1260/1205/660/1100).  Before binary also matches
  the same bytes/checksums, so the speedup is not a fixture change.
- Rattle shim controls (`dec_gray_shim_*`) are flat (paired B/A 0.9965-1.0014,
  i.e. within ±0.4%), confirming the host drift is small relative to the
  median; `dec_gray_libjpeg` is ~1.298 ns/px on fill, consistent with §24.4.
- All existing kernels in the same benchmark run unchanged (same binary also
  times colour encode/decode and micro kernels; no code paths in those kernels
  changed, only visibility of shared helpers).

### 25.3 Verification

- `bazel build //:uhdr --jobs=1`: full theorem/typing verdict green (42 total
  actions, exit 0; no new axioms, no `proved=False`, no weakened
  contracts/requires; new invariant record only).
- `verify/jpeggraydec:jpeggraydec_verify`: gray8x8 (aligned new path),
  gray17x13, gray23x19 exact vs libjpeg (`libjpeg_islow_exact=true`,
  `diff_pixels=0`); DRI `16x16 RI=2` (new aligned path), `17x13 RI=2`,
  `23x19 RI=1`, `31x17 RI=3` all exact; `huff_ok=true` (both 65536-prefix
  exhaustive tables matched 65536/65536), `bad_ok=true`.
- `verify/diffgray:diffgray`: 288/288 cases, A/B/C exact=288, `sum=0 max=0`
  for shim-decoder-vs-pure and pure-decoder-vs-shim, 0 unchecked; `verify/purerun:purerun_verify`
  unchanged (`pure_vs_shim total=0`, exact 1024/884, `guards_ok=true`).
  `verify/dri` manual aligned 512x512 RI=2 fixture also matched libjpeg full
  hash (15018247792462895067) in the bench harness.

### 25.4 Reverts / honest remaining

- **Reverts:** none in the final branch; the only interim fix was aliasing the
  `decode_block_fast` import in `src/jpeggraydec.rt` to avoid colliding with
  the legacy gray helper of the same name (no behaviour change).
- Remaining gaps: aligned fast path is gated on both dimensions being multiples
  of 8; non-multiple-of-8 frames (including the odd DRI verify fixtures) keep
  the old slower right-aligned 32-bit `FastBits` path (correct but ~3.4 ns/px
  on equivalent 512 fill work).  The 16-bit AC wide LUT is 65536 u16 entries
  built per decode; on tiny/near-uniform images that fixed allocation/fill cost
  could dominate (not measured here).  Byte-exact decoded output remains
  differential-verified (as before); the formal top-level contract is still
  `grayImageOk` shape, while the shared fast kernels carry their existing
  total/bounds contracts and the exact 64-bit fallback above `maxd <= 35000`.
## 25. Colour encoder uniform-row fast paths (branch `colorenc`, 2026-12-22)

- Base `e06c0bf` on `colorenc`; measured 512x512 q=90 colour JPEG encode with
  the committed `//bench/purejpeg:purejpeg_perf` O3 whole-program binary
  (`bench.c` libjpeg-turbo control), pinned one free core (`taskset -c 5`),
  15 interleaved same-session rounds of baseline, candidate and C control,
  alternating process order; values are ns/px medians (min in parentheses).
- Available encoder fixtures are `fill` (dense) and `gradient`; no real-photo
  colour *encode* fixture is wired into the committed purejpeg harness (real
  fixtures in §24 are decode/verification fixtures).  Pipeline spot check also
  run for fill/checksum confirmation.

| kernel | base med (min) | candidate med (min) | base→cand | libjpeg control med (min) | cand / libjpeg |
|---|---:|---:|---:|---:|---:|
| colour 4:4:4 fill | 4.029 (3.994) | **2.064** (2.024) | 0.512x | 2.211 (2.127) | **0.933x** |
| colour 4:2:0 fill | 2.396 (2.355) | **1.588** (1.529) | 0.663x | 2.211 (2.127) | **0.718x** |
| colour 4:4:4 gradient | 9.066 (9.032) | 9.153 (9.106) | 1.010x | — | — |
| colour 4:2:0 gradient | 4.997 (4.949) | 4.984 (4.951) | 0.997x | — | — |
| shim 4:2:0 control | 2.063 (2.045) | 2.099 (2.052) | 1.018x | C shim 2.137 (2.087) | — |
| decode colour control | 2.209 (2.195) | 2.204 (2.183) | 0.998x | — | — |
| decode gray control | 3.385 (3.323) | 3.375 (3.335) | 0.997x | — | — |

- **Target: both fill paths ≤ 2.152 ns/px met:** 4:4:4 2.064 ns/px
  (-4.1% vs absolute target; 3.994 min), 4:2:0 1.588 ns/px (-26.2%).
  Caveat retained: 4:4:4 does 2× blocks per pixel area versus libjpeg's
  default 4:2:0 control, so cand/libjpeg ratios are not equal-work ratios;
  the absolute 2.152 target and same-session base→cand reductions are the
  stated comparison.
- Fill gains come from uniform-row specialization: 4:4:4 -48.8%, 4:2:0
  -33.7% vs base; gradient is +1.0% (4:4:4) / -0.3% (4:2:0).  Standalone gray
  encode control moved +17.9% (3.024→3.564) but its generated instruction
  stream is byte-for-byte identical apart from relocated addresses (pure
  code-layout/alignment effect from a larger colour section; gray/decoder
  code and contracts untouched).  Decode colour/gray controls are flat.
- Host load caveat: shared host load average ~6.4-11.8 during the final
  session (sibling proof worktrees); base/candidate/control were interleaved
  and the C control shifted 2.15→2.21 med versus §24, so absolute medians are
  directional while paired base→cand and control ratios are stable.  All 15
  rounds had `bad=0`; every non-timing log field matched baseline exactly
  (programmatic key comparison: 0 mismatched keys), fixture lengths/checksums
  unchanged.
- Retained changes:
  - `src/jpegifdct.rt`: `fdct_quant_uniform_rows_into` + scalar row-0
    quantization helper.  When all eight i32 sample rows equal row 0, runs
    the horizontal LL&M butterfly pass on that single row, uses the exact
    analytic vertical frequencies (row 0 gets a 2× vertical gain then
    descale15, rows 1..7 are exactly zero), and quantizes row 0 with the
    bounded signed magnitude formula; rows 1..7 of `out` are left untouched
    because the uniform AC scan reads only natural row 0.
  - `src/jpegcolorenc.rt`: `fill_blocks_color_interior` detects uniform raw
    RGBA rows (32-byte compare to row 0) and replicates the row-0 conversion
    result instead of re-converting identical rows, propagating row-0 near
    bits so the existing exact fallback still repairs edge cases; split
    `encode_block_blk32` into an inline(always) dispatch wrapper and
    `encode_block_uniform32`/`encode_block_generic32`; uniform path runs the
    FDCT fast path and `ac_run_terms_row0_bits` (counted natural 1..7 loop,
    packed zigzag positions, fast-only Huffman append with out-of-line guarded
    fallback, batched ZRL/EOB tail via `put_raw_acc_fast`).
  - `proofs/Invariants.antt`: loop invariants for `ac_run_terms_row0_bits`
    (`nat ≤ 8`, `t2 ≤ 64`, `nacc ≤ 64`, `1 ≤ prevp ≤ 64` with measures).
  - `verify/jpegifdct/src/main.rt`: adds `uniform_diff` differential check
    (2048 uniform-row blocks incl. all 256 constant values) comparing the
    uniform fast path coefficient-for-coefficient against the generic fused
    path; `uniform_diff=0`.
- Verification: full `//:uhdr` theorem/typing/proof build green (final
  source build 143.5 s, 6 actions: 1 cached + 5 executed, contracts before
  the `requires` unchanged, no new axioms/requires/proved=False changes);
  `verify/jpegcolorenc:jpegcolorenc_verify` exit 0 with
  `simd_rgb_exhaustive_2p24_bad=0`, `guards_ok=true`, all 4:4:4/4:2:0 fixture
  hashes and lengths unchanged (e.g. 444 32x32 `72f9ba2404537910` len 2363,
  420 32x32 `025ea515928b0e06` len 1516, 17x13 444
  `5f766c026b2174c6` len 1129, 420 `ebb64530eb3ab8f5` len 945);
  `verify/jpegifdct:jpegifdct_verify` exit 0 (`c_vector diff=0`,
  `fast_diff=0`, `oor_diff=0`, `uniform_diff=0`, gray/444 byte-identical);
  `verify/purerun:purerun_verify` exit 0 (`exact=1024/884`,
  `pure_vs_shim total=0`, `guards_ok=true`); `verify/planardiff:planardiff`
  exit 0 (`unchecked=0`, all planar/sampling/stride/rgb/gray/meta summaries
  diff=0).  Pipeline spot run `bad=0`, lengths 206127/105748/397042/208931
  and chk=2360 unchanged; sample fill component 547314 ns (4:4:4) /
  416538 ns (4:2:0) per call.
- Reverted/rejected experiments (measured, not kept): full-width
  constant-preload and explicit transposed fused FDCT rewrites (`c1`/`c2`/
  `c3`) gave no consistent win and up to ~4-8% slower plus larger kernels;
  removing block-end `flush_acc` from the uniform path was 4-6% slower on
  fill; vector 8-lane row-0 quantization was ~18% slower than the scalar
  bounded row-0 quantization; an early-exit first-two-row equality check
  improved gradient ~1% but slowed fill 0.6-0.9% and was reverted to protect
  the fill target margin; the temporary profiling harness edit to
  `bench/purejpeg/src/main.rt` was restored to the committed harness; a
  temporary reordering of the new `jpegifdct` helpers was neutral and
  restored to the original placement.
## 25. Gray JPEG encode fast path (branch `grayenc`; mainline resolves union)

Date 2026-12-22; worktree `/home/mgt/projects/libultrahdr-grayenc`, branch
`grayenc`, base `e06c0bf`.  Scope: pure-Rattle gray JPEG q90 encode on the
512x512 fixture from §24.4 (baseline 3.015 ns/px vs libjpeg-turbo 2.1.5
1.636 ns/px, 1.84x slower), target ≤1.636 ns/px / ≤1.00x, no regressions,
byte-identical gray output.

### 25.1 Changes

- `src/jpeggrayenc.rt`: gray encode now samples to centered `i32` 8x8
  (`sample_block32`, `sample_at32`, `sample_row_direct32`; interior blocks
  do eight direct row reads under one hoisted bounds check plus bounded
  `x0,y0 < 65536` guard, cold edge goes to `sample_block32_edge`/`sample_at32`),
  runs `jpegifdct::fdct_islow_fast_i32_quant_into` directly into a local
  `[i32;64]` scratch with `qt: [u32;320]` from `build_nat_qtab`, and writes
  entropy through the 64-bit accumulator path (`value_bits_fast`,
  `put_symbol_acc_fast`, `ac_run_terms_bits`, `flush_acc`) built from
  `CombHuff` (`build_comb_huff`).  `encode_block` is `inline(always)`.
  Legacy `sample_block`/`GrayComb`/`ac_run_terms`/`quantize_islow_fast`
  remain in the file for existing tests/proofs.
- `src/jpegifdct.rt`: `fdct_islow_fast_i32_quant_into` changed from
  `inline(never)` to `inline(always)` (shared with colour path).
- `src/jpegcolorenc.rt`: exported `CombHuff` and its fields plus
  `build_comb_huff`, `build_nat_qtab`, `value_bits_fast`,
  `put_symbol_acc_fast`, `flush_acc`, `ac_run_terms_bits` as `pub`;
  behaviour unchanged for colour (color444/420 verify unchanged).
- `bench/grayfix/` (new, unproved `//bench/grayfix:grayfix_perf`): 512x512
  q90 gray fixture benchmark for pure (`enc_gray_pure_<f>`) and shim
  (`enc_gray_shim_<f>`), plus `bench/grayfix/bench.c` for direct libjpeg-turbo
  and shim C controls.  Internal fixtures: `fill` (`(i*37+11)%256`), `grad`
  (`(77*r+150*g+29*b)>>8` from the purepipeline gradient), `dense`
  (`(x*x/37+y*y/53+x*y/97)&255`), optional `real` raw 512x512 gray file.
  Prints full FNV-1a hash of warmed output bytes.

### 25.2 Proofs and contracts

- No weakened contracts, no added `requires`/axioms, no `proved = False`.
- `proofs/JpegGrayEnc.antt`: imported `levelShiftZ` and
  `jpeggrayenc-sample_row_direct32-returns-goal`; added proof
  `jpeggrayenc-sample_row_direct32-returns` showing each of the eight direct
  lane loads satisfies `result.i ≡ levelShiftZ (get_or gray.now (b+i) 0)`
  (using `get_elem?-eq-get_or`, `get_elem?` value and `from_gives`), so the
  direct path is formally the same centered byte values as the reference
  sampling.  `sample_at32` has its guarantees discharged; `sample_block32`
  direct arithmetic/bounds and `encode_block`/`scan_row` calls are proved
  (including the `x0,y0 < 65536` guard making plain base arithmetic exact).
- `proofs/Invariants.antt`: updated `jpeggrayenc-scan_row-size` and
  `jpeggrayenc-scan_rows-size` argument list `qt dc_table ac_table state
  prev_dc` (same arity, renamed `qtab`→`qt` to match the new `[u32;320]`
  table).  Reused the existing proved colour fast-path helper contracts and
  loop invariants for `build_comb_huff`, `value_bits_fast`,
  `put_symbol_acc_fast`, `flush_acc`, `ac_run_terms_bits` and the fused
  `fdct_islow_fast_i32_quant_into`.
- `bazel run //:uhdr.dev -- --only jpeggrayenc` passes its trial;
  `bazel build //:uhdr` full theorem+typing verdict **green** (elapsed
  562.6 s, critical path 357.2 s, 14 processes executed / 59 cache hits,
  73 total actions; log
  `/home/mgt/.hermes/cache/scratch/grayenc_fullbuild.log`).

### 25.3 Measure: 15 interleaved pinned-core rounds, before/after + controls

Same-session harness with baseline binary built from HEAD `e06c0bf`
(`/home/mgt/.hermes/cache/scratch/grayfix_base`, `purejpeg_base`) and after
binary current (`grayfix_after`, `purejpeg_after`), plus C direct
libjpeg-turbo 2.1.5 (`grayfix_c` `enc_gray_libjpeg_*`) and shim C
(`enc_gray_shimc_*`) on the same raw fixtures.  15 interleaved rounds per
core, order rotated `base/after/c`; cores 7 and 11 (15 rounds each; an
earlier same-session suite also ran cores 9 and 7 and a stress core 5) to
avoid a single-core artifact.  Host was shared with sibling Bazel
theorem builds: load average ~11.7-15.9 during the core 7/11/5 suite
(~21 during the earlier core 9/7 suite), so absolute times are inflated
~16% (direct libjpeg fill 1.907/1.955 med vs its §24.4 1.636); paired
ratios are the stable result.

Raw 512x512 q90 ns/px min/med (15 rounds each):

| Fixture | core | baseline pure min/med | after pure min/med | libjpeg direct min/med | after/libjpeg med | after/baseline med |
|---|---:|---:|---:|---:|---:|---:|---:|
| fill | 7 | 3.547 / 3.667 | **1.804 / 1.831** | 1.816 / 1.907 | **0.960x** | **0.499x** |
| fill | 11 | 3.586 / 3.694 | **1.760 / 1.850** | 1.828 / 1.955 | **0.947x** | **0.501x** |
| grad | 7 | 11.037 / 11.161 | 3.607 / 3.667 | 3.962 / 4.034 | 0.909x | 0.329x |
| grad | 11 | 11.006 / 11.329 | 3.509 / 3.706 | 4.007 / 4.095 | 0.905x | 0.327x |
| dense | 7 | 9.743 / 9.930 | 3.611 / 3.690 | 3.864 / 3.964 | 0.931x | 0.372x |
| dense | 11 | 9.613 / 10.055 | 3.583 / 3.713 | 3.867 / 3.980 | 0.933x | 0.369x |
| real | 7 | 10.529 / 10.856 | 3.383 / 3.586 | 3.806 / 3.871 | 0.926x | 0.330x |
| real | 11 | 10.728 / 10.791 | 3.455 / 3.566 | 3.812 / 3.932 | 0.907x | 0.330x |

- **Fill target:** paired median after/libjpeg **0.947-0.960x** on cores 7
  and 11; scaled to the §24.4 direct-libjpeg control 1.636 ns/px that is
  **1.55-1.57 ns/px** (≤1.636 / ≤1.00x), and the min values 1.760-1.804
  vs direct 1.816-1.828 are also ≤0.993x.  Absolute measured values are
  1.83-1.85 because of the sibling proof load noted above.  Same-session
  earlier core 9/7 suite (15 rounds, load ~21) gave fill after/libjpeg
  1.020x on core 9 and 0.953x on core 7; core 5 stress suite gave 1.026x
  (all absolute 2x inflated on core 5, base 7.825).  The pair ratio on
  cores 7/11 and the earlier `purejpeg_after` vs shim check (1.569 vs
  1.587 ns/px) show the fill path is at/just past libjpeg parity.
- Grad/dense/real are also faster than both baseline and direct libjpeg
  after the change: baseline→after 2.0x-3.0x speedup; after/libjpeg med
  0.905-0.933x on cores 7/11 (core 5 0.988-1.001x under 2x load).
- Shim control medians (core 7/11, fill) 1.731/1.766; Rattle→shim `enc_gray_shim_fill`
  1.762/1.792; direct libjpeg includes `jpeg_mem_dest` malloc/free per
  iteration as in §24.4 bench.c.

### 25.4 Verification, bytes/checksums

- `verify/jpegifdct:jpegifdct_verify`: gray 64x48 q90 pure/shim
  **2551/2551 bytes, same_bytes=2551, first_diff=-1**, gray pixels
  pure_vs_shim `diff_bytes=0` (byte-identical gray q90 output to
  libjpeg-turbo 2.1.5 on the verification fixture preserved); color444
  5862/5862 same_bytes, color420 3305 vs 3310 same prefix 828 (unchanged).
- `verify/jpeggrayenc:jpeggrayenc_verify`: 8x8 q90 `enc_len=375
  enc_hash=f563c5ad86c41f58 status=0`; 17x13 q90 `enc_len=426
  enc_hash=a70d2247959addc0 status=0`; `guards_ok=true` — both hashes identical
  to pre-change baseline (no output change on these fixtures).
- `verify/diffgray`: baseline vs after binaries produced **identical 288
  CASE lines** (0 diffs across q75-95, sizes/patterns) and after vs shim
  same_bytes=158, `vs_shim_exact=288`, `parse_pure_ok=288`, `puredec_ok=288`.
- 512x512 fixture outputs baseline vs after **byte-identical** on all four
  fixtures (non-timing `warm_len len_sum chk full` fields all equal; raw
  `gray_grayfix_ab15_raw*.txt` checked programmatically): pure warmed
  lengths/hashes: fill 80586
  `full=13318445897157562901`; grad 146341 `full=12617478409609026395`;
  dense 152744 `full=13941434357312681437`; real 133076
  `full=17764686458156571719` (real raw input sha/FNV full
  `14358581381791371771`).  Pure 512 stream lengths remain the legacy
  trailing-ZRL codings, not libjpeg-minimal (fill 80586 vs libjpeg 66762,
  same decoded pixels/exact decode verified by `diffgray`); byte identity
  to libjpeg is the 64x48 verification fixture as required.

### 25.5 Reverts / rejected experiments

- **SIMD sampling** (`u8x8::cast<i32>()` in green `sample_row_fast32`):
  regressed ~7% (b-grayenc4 1.66 vs 1.62 ns/px) — reverted to scalar
  direct row loads.
- **Shared caller scratch `[i32;64]` through scan recursion**: paired A/B
  medians A (reverted local scratch) 1.825 vs B (shared scratch) 1.852
  ns/px — reverted to local `[i32;64]`.
- **Exact trailing-EOB AC coder** (`ac_run_terms_bits_exact`, matches
  libjpeg jchuff trailing zeros): measured 1.5668-1.5858 ns/px and produced
  66762 B matching libjpeg on 512 fill, but changed the legacy gray stream
  hash on 17x13 (406 vs 426, hash 21ad8dfb505389ef vs a70d2247959addc0);
  reverted to `ac_run_terms_bits` to preserve output hashes.  The 64x48
  verification fixture was byte-identical to libjpeg with either coder.
- **Hoisted interior bounds only** without `x0,y0 < 65536` guard: direct
  read requires precondition could not be proved from wrapping arithmetic
  (goal `sample_block32-call-sample_row_direct32-requires` open); added
  the bound guard and plain base arithmetic, trial passes, bytes unchanged.
- **`inline(never)` fused FDCT**: 1.607-1.691 med; changed to
  `inline(always)` and inlined `encode_block` gave the main 7-10% gain
  (A/B 1.66 vs 1.78 med on core 9; 1.56-1.57 clean).

### 25.6 Remaining caveats

- Host contention (sibling theorem builds saturating all 12 cores during
  the official interleaved suite) inflates absolute times; the paired
  ratios, normalized 1.55-1.57 ns/px fill estimate, and min-after vs
  min-libjpeg 0.963-0.993x are the evidence for the ≤1.636 target.  A
  quiet-host rerun is recommended when sibling builds finish.
- Pure 512 gray stream is intentionally not byte-identical to libjpeg
  (legacy trailing-ZRL policy); only the 64x48 `jpegifdct`/verification
  fixture is byte-identical, and all fixtures decode exact via `diffgray`.
  The exact-tail variant is kept out of the tree (see revert above).
- Core 9/5 stress runs showed the paired fill ratio as 1.020-1.026x under
  ~2x load; no code regression was observed vs baseline (0.50x baseline).
- `bench/grayfix` is an unproved benchmark package (`proved = False`), not
  part of `//:uhdr` proof surface; raw real fixture was generated from
  `benchfinal/gallery-primary.jpg` with PIL Lanczos 512x512 grayscale.

## 25. colordec branch: JPEG colour decode gradient parity + in-process decode (4:2:0)

Branch `colordec`, base `e06c0bf`.  Mainline may also have `colorenc` / `graydec`
sections; this section is the colordec union entry (keep it alongside theirs).

### 25.1 What changed (all kept, with reverts below)

- **4:2:0 append render (`jpegcolordec.rt`)**: new total
  `render_420_block32_append` / `render_rows_420_append` append RGBA bytes into a
  `Vec::with_capacity(pix_bytes)` output instead of pre-zeroing the 1 MiB pixel
  buffer and writing through slices; `decode_color_jpeg` checks exact resulting
  length then returns the same `ColorImage` (falls back to `None` on mismatch).
  New `proofs/Invariants.antt` record `jpegcolordec-render_rows_420_append`
  supplies the three loop invariants; no contracts/axioms weakened.  (Rejected:
  generalising append to planes is impossible with random block writes, and
  non-append 420/444/422/440 renderers remain unchanged.)
- **Entropy-end scan (`jpegmulti.rt`, shared parser)**: `skip_entropy_from`
  fast-skips 4 non-`0xFF` bytes at a time using four `byte_at` checks (keeps
  `byte_at`'s `rd8` ensures so the exact `skipEntropyFrom` model proof stayed
  automatic).  Saves ~3.4% gradient with neutral fill/dense.  (Rejected: direct
  u32/u64 bit-has-FF tricks made proofs heavier, and 8-byte chunking regressed
  the dense fill stream by ~2.4% due to its ~7.9% FF density; 4-byte `byte_at`
  version is kept.)
- **IDCT generic path (`jpegcolordec.rt`)**: explicit two-source shuffle
  `transpose8_i32_rows` replaces both full-vector interleave transposes;
  second-transpose output packs low bytes with `to_le_bytes().swizzle([0,4,...])`
  into sequential rows (fusing the old `transpose8_i32_rows` +
  `transpose8_u8_cols` stage); 10-bit range mask simplified to unsigned
  `((m^512) min 639) saturating_sub 384` (4 vector ops); `write_block_full`
  hoists one `as_mut_slice()` so the plane pointer is not reloaded per row;
  `extend_signed_nz` was restored to its original threshold/smask form after a
  branchless rewrite only added cast proof goals (extended path is ~6.8% of
  gradient symbols; measured gain negligible).
- **No changes** to `render_rows_444/422/440`, `decode_mcus_*` inner entropy
  loop (AC loop/Huffman tables unchanged), `dec_apply` gainmap math, or encoder
  code.  `decode_color_jpeg`'s 420 fast branch is the only new path; branch
  cleanup removes the dead old 420 fallback after the proven `if false` test.

### 25.2 Benchmark methodology and raw results

15 interleaved pinned-core (`taskset -c 5`) O3 runs in the same session:
baseline binary built from HEAD `e06c0bf` (`/home/mgt/.hermes/cache/scratch/base_*`),
final binary from this branch (`.../final_*`), plus C libjpeg control (purejpeg)
and Rattle/JNI shim controls.  Host load was high/shared (load avg ~10–12),
so absolute medians move with load; paired same-session ratios and identical
checksums/lengths/`bad=0` are the stable comparison.  Raw logs:
`/home/mgt/.hermes/cache/scratch/colordec_final_ab2.txt`,
`.../colordec_final_pp2.txt`.

#### JPEG codec standalone (`bench/purejpeg`, 512x512 q90, n=15, O3; ns/px)

| Kernel / fixture | base med | final med | final/base | control med | final/control | chk (base=final) |
|---|---:|---:|---:|---:|---:|---|
| `dec_color_pure` (420 fill, libjpeg stream) | 2.206 | **2.020** | 0.9156 | C libjpeg 2.318 (shim 2.341) | **0.871x C** | 2615 |
| `dec_color_pure_fill` (420 dense, pure stream) | 2.332 | **2.180** | 0.9351 | C libjpeg 2.318 (shim 2.340) | **0.940x** | 2610 |
| `dec_color_pure_grad` (420 gradient, pure stream) | 7.349 | **6.981** | 0.9499 | Rattle shim grad 6.971 (base 6.984) | 1.001x (paired ~0.998–1.001) | 2200 |
| `dec_color_pure_grad_lj` (420 gradient, libjpeg stream) | 7.359 | **6.984** | 0.9490 | libjpeg fixture same pure decoder | n/a | 2205 |
| `dec_color_shim_grad` (control) | 6.984 | 6.971 | 0.9982 | C control | — | 2205, bad=0 |
| `dec_color_shim` (dense control) | 2.341 | 2.348 | 1.0029 | C libjpeg 2.318 | — | 2615, bad=0 |

- Quiet-direct 10-round interleaved A/B later gave final grad median **6.962**
  vs shim 6.983 (ratio **0.997**), and a heavy-host 15-round run gave final
  12.931 vs shim 13.584 (**0.952**; base 14.975).  Thus gradient is at parity
  with the same-fixture libjpeg-turbo control (within ±0.2% at quiet load; the
  §24 target 6.974 was 6.981 in the first 15-round run, 0.1% high, and 6.962 in
  the direct A/B run); fill/dense standalone rows improve 6.5–8.4%.
- `dec_color_shim_grad`/`dec_color_shim` controls also moved with load but stayed
  within 0.3% of baseline in both binaries; all checksum/len_sum/warm_len fields
  matched and `bad=0`.

#### In-process pipeline + component rows (`bench/purepipeline`, n=15 interleaved; fixtures 422/440 grad+fill, real 420/444/422/440)

| Row | base med | final med | final/base | same-session control | note |
|---|---:|---:|---:|---:|---|
| E2E `dec_pure` (ms/img) | 2.638 | **2.526** | 0.9578 | shim 2.541 base / 2.561 final | **≤2.610 ms target met**, 0.986–0.994x control |
| E2E `dec_pure_444` (ms/img) | 4.310 | **4.115** | 0.9548 | — | |
| `dec_color_pure420` gradient (ms) | 1.985 | **1.883** | 0.9490 | shim420 1.828/1.829 (final ratio 1.030x) | chk2200/bad0 |
| `dec_color_pure420_fill` dense (ms) | 0.651 | **0.644** | 0.9899 | shim 420 dense ~? (unchanged) | chk2610/bad0 |
| `dec_color_pure` 444 primary (ms) | 3.660 | **3.466** | 0.9469 | shim 1.829 (different fixture) | chk2650/bad0 |
| `dec_color_pure420_real` (ms) | 1.808 | **1.698** | 0.9397 | shim420_real 1.655/1.655 | chk2280/bad0 |
| `dec_color_pure444_real` (ms) | 2.892 | **2.703** | 0.9343 | shim444_real 2.650 | chk2225/bad0 |
| `dec_color_pure422_real` (ms) | 2.136 | **2.004** | 0.9382 | — | chk2325/bad0 |
| `dec_color_pure440_real` (ms) | 2.095 | **1.962** | 0.9365 | — | chk2250/bad0 |
| `dec_color_pure_fill` (pure-encoded 444 dense, ms) | 0.987 | 1.012 | **1.0251** | — | layout-sensitive +2.5% caveat; standalone dense rows above improved; not targeted |
| `dec_apply` gainmap (ms) | 0.626 | 0.626 | 1.0008 | — | neutral, no math change |
| `dec_gray_pure` (ms) | 0.0488 | 0.0487 | 0.9973 | — | neutral |
| in-process enc rows | 7.63 / 11.65 / 1.31 / 0.633 | 7.67 / 11.75 / 1.31 / 0.637 | +0.3–0.9% | — | no encoder source change; layout/load noise |
| E2E `enc_pure` (ms) | 2.000 | 2.010 | 1.0047 | shim 1.984/1.997 | +0.5%, no encoder change |

- All pipeline rows `bad=0`; every `chk` and `len_sum` identical between base and
  final; fixture hashes/sizes unchanged (real 177901/276354/209480/206252 B,
  422/440 grad+fill as in §24).  C++ `purepipeline_cpp` control run separately
  (`dec_cpp` 68.25 ns/px ≈17.9 ms; not parsed in the table script because its
  CLI takes no fixture args).
- **Separate roles**: standalone `bench/purejpeg` rows are JPEG codec vs C
  libjpeg/shim; `bench/purepipeline` rows are the in-process UltraHDR pipeline
  (`dec_pure`/`dec_shim` E2E) plus component micro rows.  Both sets reported
  separately above.

### 25.3 Other experiments reverted (not kept)

- `transpose8_i32_rows` pair-row `u8x16` output shuffle: slower (+0.5% grad,
  more permutes) — reverted to single-row `u8x8` swizzle.
- `extend_signed_nz` threshold-formula rewrite: added proof cast goals, no
  measurable gain (6.8% extended symbols only) — restored original.
- `idct_row_only_into`/`idct_col_only_into` marked `inline(never)`: shrank
  `idct_fast_into` 0x1830→0xd90 but regressed fill/dense via call overhead —
  restored inline.
- `idct_fast_into` marked `inline(always)`: code-size/icache regression —
  restored `inline(never)`.
- `fill_ac_fast` marked `inline(never)`: fill regression (~+8%) — restored
  inline.
- Removed `if cons > n_l` check in `fill_ac_fast`: no clear gain and proof
  surface increase — kept check.
- `render_420_block32_append` two-source `u8x16` pack, `fill_wide_run`
  16-lane vector chunking, `decode_block_fast` `i16x16` zero-initialisation,
  `decode_mcus_420_fast` hoisted Y base/rowstep, `classify_sparse` `simd_ne.any`:
  all measured slower or neutral (0.1–0.5%) on A/B — reverted; only the kept
  list in §25.1 remains in the diff.
- `jpegmulti.rt` 8-byte scan (byte_at nested) improved gradient ~0.2% but hurt
  fill ~2.3%; reverted to 4-byte `byte_at` scan.

### 25.4 Proofs and verification

- `bazel build //:uhdr --jobs=1` **green** (final run 280.8s, 9 actions; no new
  axioms, no changed requires/ensures, no `proved=False`, no weakened specs).
  `//:uhdr.dev` prints `uhdr passes its trial.`
- `//:uhdr` new proof surface: total `render_420_block32_append` (requires only,
  no new contract needed) and `render_rows_420_append` loops answered by the new
  `proofs/Invariants.antt` record; `jpegmulti` fast scan stays under the exact
  `skipEntropyFrom` ensure via `byte_at` ensures (automatic tactic).  All proof
  contracts remain as before; `extend_signed_nz` is byte-identical to HEAD.
- Byte-exact checks on final source:
  - `verify/jpegcolordec:jpegcolordec_verify`: `exact=true diff_bytes=0 max_diff=0`
    for all 420 x1/x2/x3/x5, 444, 422, 440 and 420/444/422/440 DRI fixtures;
    `bad_ok=true` (mid-truncated/grayscale rejected).
  - `verify/colordiff:colordiff`: 96 cases; A420/A444 exact=96 sum=0 diffbytes=0;
    C puredec exact=96 sum=0 diffbytes=0; tolerance_bad=0.
  - `verify/purerun:purerun_verify`: 420 16x16/17x13 encode 2942/2983 bytes,
    pure_vs_shim total=0 exact=1024/884; 444 exact=1024/884; `guards_ok=true`.
  - `verify/planardiff:planardiff`: 96 cases; planar dec420/dec444 exact=96
    diffbytes=0; samp422/440/411/410 exact=96 diff=0; pure streams exact=96
    diff=0; unified/gray3/rgb_samp summaries all exact/tolerance_bad=0.
- Commit delta: `src/jpegcolordec.rt` (+260/-47), `src/jpegmulti.rt` (+10),
  `proofs/Invariants.antt` (+20); no spec changes.

## 26. Clean encode/decode benchmark matrix, size × q C++ comparisons and public figures (branch `benchmatrix`, 2026-12-22, base `b3626a0`)

Status: worktree `/home/mgt/projects/libultrahdr-benchmatrix`, branch
`benchmatrix`, base HEAD `b3626a0`; documented measurements are from that HEAD
with no `src/`, `specs/` or `proofs/` edits. New harness package `bench/matrix/`
contains: `matrix_perf` + `run.sh` (clean pure-Rattle q90 size × profile ×
content matrix), `qperf` + `jpeg_baseline.cpp` + `run_jpeg_size_q.sh` (plain
JPEG 4:2:0 throughput vs libjpeg-turbo 2.1.5 C++ baseline), `uhdr_perf` +
`uhdr_perf.cpp` + `run_uhdr_size_q.sh` (UltraHDR JPEGR encode/decode vs Google
libultrahdr v2.0.2 C++), `gen_sizes.py` (seven-size downscale of the same 30 MP
gallery photo), `gen_fixtures.c` (4:2:2/4:4:0 decode-only fixture prep for the
q90 matrix), `summarize.py`/`summarize_compare.py`/`perf_csv.py`, and
`plot_curves.py` (four committed SVG figures in `docs/assets/`). All harness
binaries are `proved = False` test helpers; `//bench/matrix:matrix_perf`,
`:qperf`, `:uhdr_perf` built green under the `systemd-run --user --scope
--collect -p MemoryMin=10G ... --jobs=1` convention. C++ baselines are built
`g++ -O3 -std=c++17` from `bench/matrix/jpeg_baseline.cpp` /
`bench/matrix/uhdr_perf.cpp` against `libjpeg.so.8` and the existing static
`bench5/uhdr-build/libuhdr.a` (Google libultrahdr v2.0.2). No quality metrics were computed for these measurements.

### 26.1 Fixtures and protocol

- **q90 pure-Rattle codec matrix** (`run.sh`, `matrix_perf`, 72 rows): sizes
  512×512, 2048×2048, 6000×5000; profiles gray / 4:2:0 / 4:4:4 encode+decode
  and gray / 4:2:0 / 4:4:4 / 4:2:2 / 4:4:0 decode; content gradient, dense fill
  (`byte[i]=(i*37+11) mod 256`) and bilinear-resized gallery real photo; q=90.
  4:2:2/4:4:0 are decode-only because the pure encoder implements gray, 4:2:0
  and 4:4:4 only; their decode streams are deterministic fixture files prepared
  by `gen_fixtures.c` ahead of timing. Gray/4:2:0/4:4:4 decode streams are
  produced pre-timing by the same pure encoder from the exact same input.
  One warm-up discarded, ITERS=5/3/2 at 512/2048/6000, 15 interleaved
  pinned-core (`taskset -c 5`) rounds rotating config and row order.
- **Size × q plain JPEG comparison** (`run_jpeg_size_q.sh`, `qperf` +
  `jpeg_baseline.cpp`, 70 rows): same downscaled gallery photo at 7 sizes
  (448×672 0.3011 MP, 816×1224 0.9988, 1152×1728 1.9907, 1632×2448 3.9951,
  2304×3456 7.9626, 3168×4752 15.0543, 4472×6708 29.9982; exact source 4472×6708
  2:3, `gen_sizes.py` Lanczos); q = 50/75/90/95/100, profile 4:2:0, RGBA8888
  in/out; both implementations read the exact same raw bytes. C++ baseline is
  the standard libjpeg-turbo 2.1.5 C API path (`JDCT_ISLOW`, default 4:2:0,
  `jpeg_mem_dest` encode, RGBA decode with fancy upsampling, reused output
  buffer); directional because conversion/upsampling internals differ from our
  binary32 YCbCr + box 4:2:0 path.
- **Size × q UltraHDR comparison** (`run_uhdr_size_q.sh`, `uhdr_perf` +
  `uhdr_perf.cpp`, 70 rows): same 7 size points and same HDR/SDR raw pair on
  both sides; HDR derived deterministically from SDR as
  `min(255, (sdr*3+17)//2)` per RGB channel, alpha 255; q = base and gain-map
  quality 50/75/90/95/100; s=8, 4:2:0 primary, realtime preset, single gain
  map, min/max boost 1/1000, gamma 1, hdr_white 1000. C++ baseline is Google
  libultrahdr v2.0.2 and packs the same HDR bytes into 32bppRGBA1010102/HLG
  while Rattle consumes 8-bit RGBA and decodes to default 64bppRGBAHalfFloat
  linear in C++ vs RGBA8888 render in Rattle; directional whole-pipeline, not
  bit-identical (streams differ).
- **Protocol/common gates:** same-session interleaved order of implementations
  and rotating configs, pinned core 5, one warm-up discarded, ITERS 5/5/5/3/3/2/1
  for ascending sizes; rounds **15** for ≤2 MP, **7** for 4–8 MP, **5** for
  15 MP, **3** for 30 MP (sizes above 2 MP reduced by cost as allowed and
  annotated in figures/docs). Median/min ns/px and ms recorded; throughput
  MP/s = 1000 / med ns/px. Every row gates `bad=0`, `valid=1` (SOI/EOI magic,
  expected dims/pixel length), length/stream length, length sum, sampled
  checksum, full FNV-1a; non-timing fields identical across rounds and encode
  output length equals decode stream length. All three sweeps passed with
  `field_diffs=0, missing=0`.

### 26.2 Raw logs and committed data

- q90 matrix raw `/home/mgt/.hermes/cache/scratch/benchmatrix_b3626a0/matrix_raw.txt`
  (1,080 lines = 72 rows × 15 rounds), summary `matrix_summary.txt`; committed
  CSV `notes/benchmatrix-perf.csv` (72 rows), generated by `perf_csv.py`.
- Plain JPEG size × q raw
  `/home/mgt/.hermes/cache/scratch/benchmatrix_b3626a0/jpeg_size_q_raw.txt`
  (1,340 lines = 70 rows × rounds), committed CSV
  `notes/benchmatrix-jpeg-size-q.csv`.
- UltraHDR size × q raw
  `/home/mgt/.hermes/cache/scratch/benchmatrix_b3626a0/uhdr_size_q_raw.txt`
  (1,340 lines = 70 rows × rounds), summary `uhdr_size_q_summary.txt`, committed
  CSV `notes/benchmatrix-uhdr-size-q.csv`.
- Size metadata committed `notes/benchmatrix-sizes.csv`; raw input fixtures in
  scratch `sizes_fix/` (461 MB) and q90 fixtures in `matrix_fix/` (not
  committed).
- Figures committed: `docs/assets/jpeg-encode-vs-libjpeg-turbo.svg`,
  `docs/assets/jpeg-decode-vs-libjpeg-turbo.svg`,
  `docs/assets/uhdr-encode-vs-cpp.svg`, `docs/assets/uhdr-decode-vs-cpp.svg`,
  each drawn by `python3 bench/matrix/plot_curves.py` from the committed CSVs.
  Each figure has x = MP (log scale), y = median throughput MP/s (1000/median
  ns/px, higher better), series = q color × implementation line/marker
  (ours solid circle, C++ dashed hollow square), marker median + bar to best
  (min-time) round; no encode/decode mixed in one figure and no quality axes.

### 26.3 Pure-Rattle q90 codec matrix tables

#### grad content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.9499 | 2.9805 | 0.7733 | 0.7813 | 147280 |
| encode | 420 | 4.9916 | 5.0582 | 1.3085 | 1.3260 | 208931 |
| encode | 444 | 9.1195 | 9.1621 | 2.3906 | 2.4018 | 397042 |
| decode | gray | 2.9844 | 3.0051 | 0.7824 | 0.7878 | 147280 |
| decode | 420 | 6.9330 | 6.9687 | 1.8174 | 1.8268 | 208931 |
| decode | 444 | 12.9674 | 13.0146 | 3.3993 | 3.4117 | 397042 |
| decode | 422 | 8.8919 | 8.9297 | 2.3310 | 2.3409 | 273470 |
| decode | 440 | 8.5988 | 8.6267 | 2.2541 | 2.2614 | 268160 |

#### grad content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.8904 | 2.9149 | 12.1231 | 12.2258 | 2351432 |
| encode | 420 | 4.8118 | 4.8334 | 20.1821 | 20.2726 | 3333549 |
| encode | 444 | 8.7661 | 8.8029 | 36.7678 | 36.9222 | 6343812 |
| decode | gray | 2.9217 | 2.9291 | 12.2546 | 12.2857 | 2351432 |
| decode | 420 | 6.5426 | 6.5692 | 27.4417 | 27.5533 | 3333549 |
| decode | 444 | 12.6673 | 12.6943 | 53.1305 | 53.2440 | 6343812 |
| decode | 422 | 8.6933 | 8.7248 | 36.4625 | 36.5943 | 4366721 |
| decode | 440 | 8.6585 | 8.7008 | 36.3165 | 36.4939 | 4281392 |

#### grad content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.9613 | 2.9936 | 88.8381 | 89.8094 | 16816615 |
| encode | 420 | 4.6561 | 4.6768 | 139.6824 | 140.3031 | 23863362 |
| encode | 444 | 8.6556 | 8.7189 | 259.6689 | 261.5674 | 45369689 |
| decode | gray | 2.9483 | 2.9594 | 88.4478 | 88.7833 | 16816615 |
| decode | 420 | 7.4678 | 7.4877 | 224.0337 | 224.6303 | 23863362 |
| decode | 444 | 13.1003 | 13.1153 | 393.0083 | 393.4598 | 45369689 |
| decode | 422 | 9.2753 | 9.3005 | 278.2603 | 279.0156 | 31230889 |
| decode | 440 | 9.1805 | 9.3810 | 275.4154 | 281.4296 | 30636278 |

#### dense content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 1.5385 | 1.5555 | 0.4033 | 0.4078 | 80586 |
| encode | 420 | 1.5651 | 1.6020 | 0.4103 | 0.4199 | 105748 |
| encode | 444 | 2.0743 | 2.1052 | 0.5438 | 0.5519 | 206127 |
| decode | gray | 0.9033 | 0.9073 | 0.2368 | 0.2378 | 80586 |
| decode | 420 | 2.1427 | 2.1573 | 0.5617 | 0.5655 | 105748 |
| decode | 444 | 3.4432 | 3.4630 | 0.9026 | 0.9078 | 206127 |
| decode | 422 | 2.4601 | 2.5290 | 0.6449 | 0.6630 | 111217 |
| decode | 440 | 2.3869 | 2.4034 | 0.6257 | 0.6300 | 115250 |

#### dense content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 1.4939 | 1.5024 | 6.2661 | 6.3016 | 1284426 |
| encode | 420 | 1.5760 | 1.6073 | 6.6101 | 6.7413 | 1682548 |
| encode | 444 | 2.1149 | 2.1279 | 8.8704 | 8.9250 | 3288687 |
| decode | gray | 0.8913 | 0.8926 | 3.7385 | 3.7437 | 1284426 |
| decode | 420 | 2.0951 | 2.1195 | 8.7875 | 8.8899 | 1682548 |
| decode | 444 | 3.6832 | 3.7337 | 15.4485 | 15.6602 | 3288687 |
| decode | 422 | 2.5679 | 2.6083 | 10.7705 | 10.9401 | 1770097 |
| decode | 440 | 2.4994 | 2.5271 | 10.4832 | 10.5993 | 1834610 |

#### dense content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.6381 | 3.6486 | 109.1416 | 109.4584 | 22282827 |
| encode | 420 | 3.4687 | 3.4808 | 104.0621 | 104.4247 | 21999379 |
| encode | 444 | 6.9943 | 7.0135 | 209.8278 | 210.4060 | 49653123 |
| decode | gray | 3.7793 | 3.7916 | 113.3785 | 113.7488 | 22282827 |
| decode | 420 | 6.1686 | 6.1924 | 185.0585 | 185.7710 | 21999379 |
| decode | 444 | 11.4848 | 11.5042 | 344.5454 | 345.1269 | 49653123 |
| decode | 422 | 7.7961 | 7.8285 | 233.8844 | 234.8555 | 30470001 |
| decode | 440 | 7.5294 | 7.5531 | 225.8826 | 226.5937 | 29312079 |

#### real content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.4400 | 3.4561 | 0.9018 | 0.9060 | 152159 |
| encode | 420 | 4.7712 | 4.8227 | 1.2507 | 1.2642 | 181661 |
| encode | 444 | 7.5987 | 7.6277 | 1.9920 | 1.9996 | 284828 |
| decode | gray | 4.3789 | 4.3913 | 1.1479 | 1.1512 | 152159 |
| decode | 420 | 6.5671 | 6.6000 | 1.7215 | 1.7302 | 181661 |
| decode | 444 | 10.5863 | 10.6462 | 2.7751 | 2.7908 | 284828 |
| decode | 422 | 7.6565 | 7.7403 | 2.0071 | 2.0291 | 209480 |
| decode | 440 | 7.4411 | 7.4844 | 1.9506 | 1.9620 | 206252 |

#### real content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.8602 | 2.8787 | 11.9966 | 12.0741 | 1807780 |
| encode | 420 | 4.1643 | 4.1915 | 17.4665 | 17.5805 | 2211460 |
| encode | 444 | 6.2656 | 6.2926 | 26.2798 | 26.3933 | 3272322 |
| decode | gray | 3.5891 | 3.5943 | 15.0539 | 15.0756 | 1807780 |
| decode | 420 | 5.6163 | 5.6431 | 23.5566 | 23.6689 | 2211460 |
| decode | 444 | 8.8634 | 8.9178 | 37.1757 | 37.4041 | 3272322 |
| decode | 422 | 6.3603 | 6.3942 | 26.6769 | 26.8191 | 2358059 |
| decode | 440 | 6.2891 | 6.3377 | 26.3785 | 26.5824 | 2333211 |

#### real content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.3008 | 2.3075 | 69.0236 | 69.2258 | 8443839 |
| encode | 420 | 3.5043 | 3.5143 | 105.1304 | 105.4296 | 10828154 |
| encode | 444 | 5.1816 | 5.1973 | 155.4493 | 155.9183 | 16431538 |
| decode | gray | 2.7520 | 2.7579 | 82.5591 | 82.7374 | 8443839 |
| decode | 420 | 5.8447 | 5.8775 | 175.3406 | 176.3262 | 10828154 |
| decode | 444 | 8.3509 | 8.3972 | 250.5272 | 251.9153 | 16431538 |
| decode | 422 | 5.9301 | 5.9490 | 177.9041 | 178.4701 | 9930732 |
| decode | 440 | 5.8938 | 5.9175 | 176.8154 | 177.5239 | 9968269 |

### 26.4 Plain JPEG size × q comparison tables (4:2:0, same downscaled image)

#### Plain JPEG 4:2:0 — our Rattle vs libjpeg-turbo 2.1.5 C++ baseline

| Impl | Size | MP | q | Rounds | Enc med ns/px | Enc MP/s | Dec med ns/px | Dec MP/s | Stream bytes |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rattle | 448x672 | 0.3011 | 50 | 15 | 3.2325 | 309.3534 | 4.1987 | 238.1678 | 90791 |
| rattle | 448x672 | 0.3011 | 75 | 15 | 3.6738 | 272.1950 | 4.8362 | 206.7738 | 122195 |
| rattle | 448x672 | 0.3011 | 90 | 15 | 4.5072 | 221.8650 | 6.1754 | 161.9330 | 186085 |
| rattle | 448x672 | 0.3011 | 95 | 15 | 5.2094 | 191.9613 | 7.3802 | 135.4981 | 249827 |
| rattle | 448x672 | 0.3011 | 100 | 15 | 6.8631 | 145.7066 | 10.1312 | 98.7054 | 433815 |
| cpp | 448x672 | 0.3011 | 50 | 15 | 2.7870 | 358.8057 | 3.3150 | 301.6628 | 71574 |
| cpp | 448x672 | 0.3011 | 75 | 15 | 3.2785 | 305.0189 | 4.1922 | 238.5370 | 108813 |
| cpp | 448x672 | 0.3011 | 90 | 15 | 4.2980 | 232.6677 | 5.7688 | 173.3469 | 180241 |
| cpp | 448x672 | 0.3011 | 95 | 15 | 5.0811 | 196.8085 | 7.0174 | 142.5023 | 247214 |
| cpp | 448x672 | 0.3011 | 100 | 15 | 6.8318 | 146.3749 | 9.3857 | 106.5449 | 433483 |
| rattle | 816x1224 | 0.9988 | 50 | 15 | 3.2478 | 307.9030 | 4.1606 | 240.3481 | 293449 |
| rattle | 816x1224 | 0.9988 | 75 | 15 | 3.6842 | 271.4262 | 4.7592 | 210.1202 | 390398 |
| rattle | 816x1224 | 0.9988 | 90 | 15 | 4.4653 | 223.9485 | 6.0477 | 165.3523 | 590903 |
| rattle | 816x1224 | 0.9988 | 95 | 15 | 5.1949 | 192.4981 | 7.2385 | 138.1508 | 794743 |
| rattle | 816x1224 | 0.9988 | 100 | 15 | 6.8655 | 145.6559 | 9.9423 | 100.5802 | 1380989 |
| cpp | 816x1224 | 0.9988 | 50 | 15 | 2.7465 | 364.1023 | 3.1833 | 314.1418 | 224632 |
| cpp | 816x1224 | 0.9988 | 75 | 15 | 3.2789 | 304.9830 | 3.9931 | 250.4326 | 339861 |
| cpp | 816x1224 | 0.9988 | 90 | 15 | 4.2672 | 234.3483 | 5.4745 | 182.6637 | 565469 |
| cpp | 816x1224 | 0.9988 | 95 | 15 | 5.0110 | 199.5600 | 6.7537 | 148.0674 | 780986 |
| cpp | 816x1224 | 0.9988 | 100 | 15 | 6.9563 | 143.7537 | 9.2206 | 108.4532 | 1377708 |
| rattle | 1152x1728 | 1.9907 | 50 | 15 | 3.1663 | 315.8285 | 4.0143 | 249.1094 | 564325 |
| rattle | 1152x1728 | 1.9907 | 75 | 15 | 3.5538 | 281.3924 | 4.5612 | 219.2392 | 742638 |
| rattle | 1152x1728 | 1.9907 | 90 | 15 | 4.2775 | 233.7813 | 5.7799 | 173.0129 | 1115577 |
| rattle | 1152x1728 | 1.9907 | 95 | 15 | 4.9989 | 200.0446 | 6.9336 | 144.2252 | 1504472 |
| rattle | 1152x1728 | 1.9907 | 100 | 15 | 6.6961 | 149.3396 | 9.5809 | 104.3739 | 2622227 |
| cpp | 1152x1728 | 1.9907 | 50 | 15 | 2.6655 | 375.1596 | 3.0493 | 327.9462 | 421918 |
| cpp | 1152x1728 | 1.9907 | 75 | 15 | 3.1608 | 316.3738 | 3.7937 | 263.5955 | 633762 |
| cpp | 1152x1728 | 1.9907 | 90 | 15 | 4.1303 | 242.1153 | 5.2034 | 192.1810 | 1058628 |
| cpp | 1152x1728 | 1.9907 | 95 | 15 | 4.8734 | 205.1972 | 6.4756 | 154.4248 | 1474506 |
| cpp | 1152x1728 | 1.9907 | 100 | 15 | 6.9184 | 144.5412 | 9.0508 | 110.4871 | 2618518 |
| rattle | 1632x2448 | 3.9951 | 50 | 7 | 3.1394 | 318.5355 | 3.9333 | 254.2420 | 1080270 |
| rattle | 1632x2448 | 3.9951 | 75 | 7 | 3.4762 | 287.6671 | 4.4553 | 224.4496 | 1401276 |
| rattle | 1632x2448 | 3.9951 | 90 | 7 | 4.1550 | 240.6717 | 5.6035 | 178.4610 | 2079033 |
| rattle | 1632x2448 | 3.9951 | 95 | 7 | 4.8455 | 206.3790 | 6.6752 | 149.8086 | 2803055 |
| rattle | 1632x2448 | 3.9951 | 100 | 7 | 6.5691 | 152.2280 | 9.2780 | 107.7815 | 4916517 |
| cpp | 1632x2448 | 3.9951 | 50 | 7 | 2.6365 | 379.2891 | 2.9087 | 343.7958 | 776106 |
| cpp | 1632x2448 | 3.9951 | 75 | 7 | 3.0894 | 323.6854 | 3.5537 | 281.3949 | 1155690 |
| cpp | 1632x2448 | 3.9951 | 90 | 7 | 3.8156 | 262.0841 | 4.8341 | 206.8642 | 1934865 |
| cpp | 1632x2448 | 3.9951 | 95 | 7 | 4.7034 | 212.6101 | 6.0782 | 164.5217 | 2724742 |
| cpp | 1632x2448 | 3.9951 | 100 | 7 | 6.8535 | 145.9100 | 8.8376 | 113.1528 | 4907137 |
| rattle | 2304x3456 | 7.9626 | 50 | 7 | 3.0582 | 326.9899 | 3.8257 | 261.3914 | 2027091 |
| rattle | 2304x3456 | 7.9626 | 75 | 7 | 3.4176 | 292.5998 | 4.3375 | 230.5464 | 2583712 |
| rattle | 2304x3456 | 7.9626 | 90 | 7 | 3.9970 | 250.1858 | 5.3369 | 187.3737 | 3774261 |
| rattle | 2304x3456 | 7.9626 | 95 | 7 | 4.6356 | 215.7233 | 6.3162 | 158.3234 | 5074311 |
| rattle | 2304x3456 | 7.9626 | 100 | 7 | 6.4069 | 156.0824 | 8.8792 | 112.6225 | 8950247 |
| cpp | 2304x3456 | 7.9626 | 50 | 7 | 2.5622 | 390.2945 | 2.7166 | 368.1019 | 1376426 |
| cpp | 2304x3456 | 7.9626 | 75 | 7 | 2.9268 | 341.6757 | 3.3011 | 302.9302 | 2034814 |
| cpp | 2304x3456 | 7.9626 | 90 | 7 | 3.6297 | 275.5018 | 4.4423 | 225.1092 | 3419149 |
| cpp | 2304x3456 | 7.9626 | 95 | 7 | 4.4735 | 223.5396 | 5.6074 | 178.3358 | 4865586 |
| cpp | 2304x3456 | 7.9626 | 100 | 7 | 6.7119 | 148.9899 | 8.4898 | 117.7887 | 8926798 |
| rattle | 3168x4752 | 15.0543 | 50 | 5 | 3.0790 | 324.7757 | 3.7266 | 268.3444 | 3583761 |
| rattle | 3168x4752 | 15.0543 | 75 | 5 | 3.3128 | 301.8550 | 4.1998 | 238.1046 | 4503047 |
| rattle | 3168x4752 | 15.0543 | 90 | 5 | 3.8592 | 259.1185 | 5.0926 | 196.3620 | 6459999 |
| rattle | 3168x4752 | 15.0543 | 95 | 5 | 4.3632 | 229.1904 | 5.9669 | 167.5899 | 8606630 |
| rattle | 3168x4752 | 15.0543 | 100 | 5 | 6.1651 | 162.2026 | 8.3646 | 119.5516 | 15195036 |
| cpp | 3168x4752 | 15.0543 | 50 | 5 | 2.4721 | 404.5186 | 2.5346 | 394.5337 | 2275259 |
| cpp | 3168x4752 | 15.0543 | 75 | 5 | 2.7521 | 363.3626 | 3.0447 | 328.4368 | 3358601 |
| cpp | 3168x4752 | 15.0543 | 90 | 5 | 3.4173 | 292.6247 | 4.0398 | 247.5373 | 5655542 |
| cpp | 3168x4752 | 15.0543 | 95 | 5 | 3.9981 | 250.1194 | 5.0826 | 196.7479 | 8081662 |
| cpp | 3168x4752 | 15.0543 | 100 | 5 | 6.0433 | 165.4722 | 8.0392 | 124.3899 | 15144295 |
| rattle | 4472x6708 | 29.9982 | 50 | 3 | 2.8027 | 356.7929 | 4.8416 | 206.5414 | 6621519 |
| rattle | 4472x6708 | 29.9982 | 75 | 3 | 3.0845 | 324.2034 | 5.3716 | 186.1639 | 8425083 |
| rattle | 4472x6708 | 29.9982 | 90 | 3 | 3.4315 | 291.4164 | 6.0796 | 164.4847 | 11349905 |
| rattle | 4472x6708 | 29.9982 | 95 | 3 | 3.8183 | 261.8948 | 6.8182 | 146.6665 | 14504026 |
| rattle | 4472x6708 | 29.9982 | 100 | 3 | 4.8263 | 207.1962 | 8.3088 | 120.3545 | 22429788 |
| cpp | 4472x6708 | 29.9982 | 50 | 3 | 2.3317 | 428.8749 | 2.3270 | 429.7443 | 3818783 |
| cpp | 4472x6708 | 29.9982 | 75 | 3 | 2.7009 | 370.2512 | 2.8837 | 346.7786 | 5954943 |
| cpp | 4472x6708 | 29.9982 | 90 | 3 | 3.1226 | 320.2443 | 3.5476 | 281.8794 | 9241059 |
| cpp | 4472x6708 | 29.9982 | 95 | 3 | 3.5750 | 279.7226 | 4.2429 | 235.6899 | 12565220 |
| cpp | 4472x6708 | 29.9982 | 100 | 3 | 4.8391 | 206.6494 | 6.5094 | 153.6234 | 22215222 |

### 26.5 UltraHDR size × q comparison tables (same SDR/HDR pair, s=8)

#### UltraHDR — our Rattle vs Google libultrahdr (C++)

| Impl | Size | MP | q | Rounds | Enc med ns/px | Enc MP/s | Dec med ns/px | Dec MP/s | Stream bytes |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rattle | 448x672 | 0.3011 | 50 | 15 | 5.6422 | 177.2355 | 6.9288 | 144.3252 | 93323 |
| rattle | 448x672 | 0.3011 | 75 | 15 | 6.1454 | 162.7231 | 7.5673 | 132.1481 | 124747 |
| rattle | 448x672 | 0.3011 | 90 | 15 | 7.0305 | 142.2367 | 8.8719 | 112.7149 | 188664 |
| rattle | 448x672 | 0.3011 | 95 | 15 | 7.7623 | 128.8274 | 10.0828 | 99.1787 | 252430 |
| rattle | 448x672 | 0.3011 | 100 | 15 | 9.2905 | 107.6374 | 12.8626 | 77.7450 | 436487 |
| cpp | 448x672 | 0.3011 | 50 | 15 | 28.0523 | 35.6477 | 60.9062 | 16.4187 | 95347 |
| cpp | 448x672 | 0.3011 | 75 | 15 | 29.0554 | 34.4170 | 62.4309 | 16.0177 | 148545 |
| cpp | 448x672 | 0.3011 | 90 | 15 | 30.6005 | 32.6792 | 65.0072 | 15.3829 | 265721 |
| cpp | 448x672 | 0.3011 | 95 | 15 | 32.4082 | 30.8564 | 66.8975 | 14.9483 | 385137 |
| cpp | 448x672 | 0.3011 | 100 | 15 | 37.0895 | 26.9618 | 73.1561 | 13.6694 | 776360 |
| rattle | 816x1224 | 0.9988 | 50 | 15 | 5.5644 | 179.7140 | 6.8238 | 146.5461 | 297070 |
| rattle | 816x1224 | 0.9988 | 75 | 15 | 5.9760 | 167.3369 | 7.4129 | 134.8994 | 394067 |
| rattle | 816x1224 | 0.9988 | 90 | 15 | 6.8066 | 146.9168 | 8.7185 | 114.6983 | 594647 |
| rattle | 816x1224 | 0.9988 | 95 | 15 | 7.4976 | 133.3759 | 9.8832 | 101.1821 | 798557 |
| rattle | 816x1224 | 0.9988 | 100 | 15 | 9.3392 | 107.0759 | 12.6276 | 79.1916 | 1384993 |
| cpp | 816x1224 | 0.9988 | 50 | 15 | 28.6900 | 34.8554 | 61.4435 | 16.2751 | 296837 |
| cpp | 816x1224 | 0.9988 | 75 | 15 | 29.5230 | 33.8718 | 62.7252 | 15.9425 | 459675 |
| cpp | 816x1224 | 0.9988 | 90 | 15 | 31.0805 | 32.1745 | 65.0681 | 15.3685 | 814060 |
| cpp | 816x1224 | 0.9988 | 95 | 15 | 33.0165 | 30.2878 | 67.2138 | 14.8779 | 1182422 |
| cpp | 816x1224 | 0.9988 | 100 | 15 | 38.0048 | 26.3125 | 73.2914 | 13.6442 | 2422427 |
| rattle | 1152x1728 | 1.9907 | 50 | 15 | 5.4725 | 182.7304 | 6.6154 | 151.1632 | 569335 |
| rattle | 1152x1728 | 1.9907 | 75 | 15 | 5.8784 | 170.1148 | 7.1542 | 139.7789 | 747762 |
| rattle | 1152x1728 | 1.9907 | 90 | 15 | 6.7709 | 147.6912 | 8.3929 | 119.1477 | 1120899 |
| rattle | 1152x1728 | 1.9907 | 95 | 15 | 7.3424 | 136.1950 | 9.5485 | 104.7289 | 1509984 |
| rattle | 1152x1728 | 1.9907 | 100 | 15 | 9.2328 | 108.3091 | 12.2204 | 81.8301 | 2628204 |
| cpp | 1152x1728 | 1.9907 | 50 | 15 | 28.9342 | 34.5612 | 61.2839 | 16.3175 | 557647 |
| cpp | 1152x1728 | 1.9907 | 75 | 15 | 29.6536 | 33.7228 | 62.6503 | 15.9616 | 854787 |
| cpp | 1152x1728 | 1.9907 | 90 | 15 | 31.1273 | 32.1262 | 64.7164 | 15.4520 | 1498200 |
| cpp | 1152x1728 | 1.9907 | 95 | 15 | 32.8213 | 30.4681 | 66.7521 | 14.9808 | 2176736 |
| cpp | 1152x1728 | 1.9907 | 100 | 15 | 38.1096 | 26.2401 | 72.9472 | 13.7085 | 4530409 |
| rattle | 1632x2448 | 3.9951 | 50 | 7 | 5.4346 | 184.0077 | 6.7699 | 147.7125 | 1088537 |
| rattle | 1632x2448 | 3.9951 | 75 | 7 | 5.7907 | 172.6895 | 7.2491 | 137.9481 | 1409813 |
| rattle | 1632x2448 | 3.9951 | 90 | 7 | 6.5430 | 152.8357 | 8.3740 | 119.4177 | 2088027 |
| rattle | 1632x2448 | 3.9951 | 95 | 7 | 7.1925 | 139.0332 | 9.4525 | 105.7916 | 2812486 |
| rattle | 1632x2448 | 3.9951 | 100 | 7 | 9.1739 | 109.0054 | 12.0957 | 82.6740 | 4927021 |
| cpp | 1632x2448 | 3.9951 | 50 | 7 | 28.9968 | 34.4866 | 60.8210 | 16.4417 | 1029746 |
| cpp | 1632x2448 | 3.9951 | 75 | 7 | 29.7348 | 33.6306 | 61.8875 | 16.1584 | 1559545 |
| cpp | 1632x2448 | 3.9951 | 90 | 7 | 31.0808 | 32.1742 | 63.7277 | 15.6918 | 2694885 |
| cpp | 1632x2448 | 3.9951 | 95 | 7 | 32.4330 | 30.8327 | 65.5524 | 15.2550 | 3904450 |
| cpp | 1632x2448 | 3.9951 | 100 | 7 | 37.1177 | 26.9413 | 71.8805 | 13.9120 | 8299198 |
| rattle | 2304x3456 | 7.9626 | 50 | 7 | 5.3294 | 187.6387 | 6.5646 | 152.3332 | 2041316 |
| rattle | 2304x3456 | 7.9626 | 75 | 7 | 5.6653 | 176.5125 | 7.0187 | 142.4756 | 2598564 |
| rattle | 2304x3456 | 7.9626 | 90 | 7 | 6.3310 | 157.9521 | 8.0641 | 124.0071 | 3790114 |
| rattle | 2304x3456 | 7.9626 | 95 | 7 | 6.9394 | 144.1051 | 9.0509 | 110.4860 | 5091175 |
| rattle | 2304x3456 | 7.9626 | 100 | 7 | 9.3954 | 106.4348 | 11.6040 | 86.1774 | 8969659 |
| cpp | 2304x3456 | 7.9626 | 50 | 7 | 28.8032 | 34.7184 | 60.4615 | 16.5394 | 1832233 |
| cpp | 2304x3456 | 7.9626 | 75 | 7 | 29.5702 | 33.8179 | 61.3646 | 16.2960 | 2748551 |
| cpp | 2304x3456 | 7.9626 | 90 | 7 | 30.7990 | 32.4685 | 62.8135 | 15.9201 | 4688828 |
| cpp | 2304x3456 | 7.9626 | 95 | 7 | 31.7795 | 31.4668 | 64.4077 | 15.5261 | 6756512 |
| cpp | 2304x3456 | 7.9626 | 100 | 7 | 36.2417 | 27.5925 | 70.5072 | 14.1829 | 14717961 |
| rattle | 3168x4752 | 15.0543 | 50 | 5 | 5.2930 | 188.9304 | 7.3624 | 135.8244 | 3609617 |
| rattle | 3168x4752 | 15.0543 | 75 | 5 | 5.5835 | 179.0993 | 7.7858 | 128.4395 | 4530255 |
| rattle | 3168x4752 | 15.0543 | 90 | 5 | 6.1774 | 161.8810 | 8.6561 | 115.5255 | 6489475 |
| rattle | 3168x4752 | 15.0543 | 95 | 5 | 6.8336 | 146.3357 | 9.5230 | 105.0092 | 8638277 |
| rattle | 3168x4752 | 15.0543 | 100 | 5 | 8.9292 | 111.9920 | 11.9297 | 83.8242 | 15232058 |
| cpp | 3168x4752 | 15.0543 | 50 | 5 | 28.7269 | 34.8106 | 60.4952 | 16.5302 | 3040654 |
| cpp | 3168x4752 | 15.0543 | 75 | 5 | 29.2467 | 34.1919 | 61.3029 | 16.3124 | 4541345 |
| cpp | 3168x4752 | 15.0543 | 90 | 5 | 30.2342 | 33.0752 | 62.5962 | 15.9754 | 7677339 |
| cpp | 3168x4752 | 15.0543 | 95 | 5 | 31.2774 | 31.9720 | 64.0586 | 15.6107 | 10989184 |
| cpp | 3168x4752 | 15.0543 | 100 | 5 | 35.6944 | 28.0156 | 71.0515 | 14.0743 | 24661462 |
| rattle | 4472x6708 | 29.9982 | 50 | 3 | 5.0273 | 198.9142 | 8.4115 | 118.8846 | 6676392 |
| rattle | 4472x6708 | 29.9982 | 75 | 3 | 5.7468 | 174.0098 | 8.9762 | 111.4054 | 8485420 |
| rattle | 4472x6708 | 29.9982 | 90 | 3 | 5.8949 | 169.6368 | 9.6643 | 103.4736 | 11419405 |
| rattle | 4472x6708 | 29.9982 | 95 | 3 | 6.3772 | 156.8089 | 10.3865 | 96.2792 | 14582334 |
| rattle | 4472x6708 | 29.9982 | 100 | 3 | 7.2796 | 137.3693 | 11.9078 | 83.9787 | 22530457 |
| cpp | 4472x6708 | 29.9982 | 50 | 3 | 28.4904 | 35.0996 | 59.6786 | 16.7564 | 5127190 |
| cpp | 4472x6708 | 29.9982 | 75 | 3 | 29.1700 | 34.2818 | 60.7960 | 16.4484 | 8028203 |
| cpp | 4472x6708 | 29.9982 | 90 | 3 | 29.5019 | 33.8961 | 61.4011 | 16.2863 | 12112448 |
| cpp | 4472x6708 | 29.9982 | 95 | 3 | 29.8597 | 33.4899 | 62.2942 | 16.0529 | 15790245 |
| cpp | 4472x6708 | 29.9982 | 100 | 3 | 32.9531 | 30.3461 | 67.2548 | 14.8688 | 32231656 |

### 26.6 Findings and caveats

- **Pure q90 matrix:** 72/72 rows valid, all non-timing fields identical across
  15 rounds. On real-photo 6000×5000: encode median 69.226 ms gray / 105.430 ms
  4:2:0 / 155.918 ms 4:4:4; decode 82.737 ms gray / 176.326 ms 4:2:0 / 251.915 ms
  4:4:4; decode-only 178.470 ms 4:2:2 / 177.524 ms 4:4:0. Gradient is slower
  than dense fill (e.g. 512 4:2:0 encode 1.326 vs 0.420 ms).
- **Plain JPEG throughput:** on 30 MP q90 our Rattle encode is 291.4 MP/s vs
  libjpeg-turbo C++ baseline 320.2 MP/s; decode 164.5 vs 281.9 MP/s; at 15 MP
  q90 encode 259.1 vs 292.6, decode 196.4 vs 247.5. Our codec is closest at
  q100 encode (207.2 vs 206.6 MP/s at 30 MP) and tracks its own size scaling;
  full 70-row CSV records all sizes/q/impl.
- **UltraHDR throughput:** our Rattle encode is ~4.8–5.3× faster than Google
  libultrahdr C++ and decode+render ~7–8× faster across sizes/q; e.g. 30 MP
  q90 encode 169.6 MP/s (14.1 ms) vs C++ 33.9 MP/s (29.5 ns/px), decode
  103.5 MP/s (9.66 ns/px) vs C++ 16.3 MP/s (61.4 ns/px). C++/ours HDR pixel
  format and decode defaults differ (directional caveat stated above).
- **Caveats:** shared 12-vCPU host; absolute values move with load; same-session
  pinned-core interleaved medians are the evidence. Large sizes use reduced
  rounds 3–7 as annotated, not 15. All size × q points use one downscaled
  gallery photo; downscaling changes effective detail, so cross-size values are
  a throughput profile of the same content. q90 real-photo matrix uses a
  separate bilinear resize to 512/2048/6000×5000. Directional C++ comparison
  baselines are explicitly labeled in public docs/charts per the final chart
  request; no quality metrics; old detailed external-comparison tables remain
  in earlier sections (§1–§25) as internal history and were removed from public
  benchmark docs. No source/spec/proof changes; public docs updated
  (README, docs/benchmarks.md, bench/METHODOLOGY.md, bench/README.md,
  bench/matrix/README.md, legacy harness READMEs, docs/technical-notes.md).

## 27. Pure Rattle real-photo JPEG encode optimisation (size × q)

Same-session pinned-core (core 9) interleaved medians on the existing
`benchmatrix_b3626a0/sizes_fix/*_sdr.rgba` real-photo fixtures, our
`qperf` vs the libjpeg-turbo C++ control (`jpeg_cpp`), 4:2:0 / real /
rounds 3,3,3,2,2,1,1 for 448x672 .. 4472x6708 (iters 15,10,7,5,4,3,2).
All rows `valid=1`, `bad=0`; exact stream lengths/checksums preserved vs the
pre-change baseline (448x672 q50 len=90791, q75 122195, q90 186085,
q95 249827, q100 433815; full hashes unchanged).

Changes landed (pure Rattle, no FFI): dropped the all-rows-equal dispatch
probe from the real/generic i32 block path; added compact AC Huffman lookup
(gap × quantized-coefficient table packing `code|amp` and length into one
u32), inlined `flush_acc`; batched trailing ZRL/EOB tail and reduced
per-symbol branches in `ac_run_terms_bits*`; a wider incremental fill-loop
index rewrite was reverted after proof-overflow burden and no sustained win
(the original cyclic fill loop is retained). `//:uhdr` full theorem build
green and `jpegcolorenc`, `purerun`, `planardiff` verify harnesses green.

Encode ratio ours/libjpeg-turbo (lower is better; target ≤1.00):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---|---|---|---|---|
| 448x672 | 1.109 | 1.025 | 0.963 | 0.948 | 0.893 |
| 816x1224 | 1.111 | 1.049 | 0.963 | 0.938 | 0.882 |
| 1152x1728 | 1.113 | 1.045 | 0.950 | 0.924 | 0.873 |
| 1632x2448 | 1.045 | 1.022 | 0.991 | 0.903 | 0.870 |
| 2304x3456 | 1.100 | 1.042 | 1.035 | 0.984 | 0.864 |
| 3168x4752 | 1.128 | 1.126 | 1.045 | 1.026 | 0.927 |
| 4472x6708 | 1.185 | 1.093 | 1.112 | 1.081 | 0.937 |

**Findings:** q90–q100 small/medium sizes now beat libjpeg-turbo (worst
q100 far under 1.00); q95/q90 at large sizes and q50/q75 everywhere remain
slower. Static instruction profile shows the dominant remaining gap is the
fixed FDCT+quantizer+color-fill path (not AC emission): the i32x8 FDCT still
executes three 8-point kernels with SLP packing/spills (~550 instructions
before quant) vs libjpeg-turbo's AVX2 16-bit packed DCT (~140), and the fill
Q20 conversion has a per-row near guard/fallback. Closing q50/q75 to ≤1.00
needs a packed 16-bit/widening-multiply DCT or equivalent register/scheduling
rewrite rather than more AC table work.

**Caveats:** shared 12-vCPU host; concurrent full theorem builds were active
during parts of this session and absolute ns/px moves with load, so only
same-session interleaved medians are evidence. Large sizes use 1–3 rounds;
the 4472x6708 single-round ratios are noisier. `notes/benchmatrix-jpeg-size-q.csv`
was not regenerated (old counts/baselines kept for comparison); §27 is the
new measured record. No README/charts changes (mainline owns public prose).

### 27.4 Continuation (branch `realenc2`, base `7c7f88b`, 2026-12-22)

Honest partial: no source/proof change landed in this continuation; the
existing master encoder remains as measured in §27.  Work focused on the
remaining fixed-cost gap (q50/q75 and large-size q90) and produced measured
negative/neutral results plus a concrete compiler limitation:

- Packed 16-bit / widening DCT prototypes were built as unproved Rattle
  benches (`pat`, `pat3`, scratch only, removed before commit):
  * `pat` transposes i16x8 rows/columns and uses 16-bit LL&M butterflies with
    widening `i16x16` multiply-add (`vpmaddwd`), verified
    coefficient-for-coefficient against `fdct_islow` (`bad=0`).
  * `pat3` mirrors the libjpeg-turbo AVX2 16-lane `jfdctint` layout; fixed an
    early odd-part rounding order bug (`d75`/`d31` must add unshifted `z3'/z4'`
    before the single `DESCALE`), after which it also matched `fdct_islow`
    (`bad=0`).
  * Microbench (`200k` blocks, pinned core): existing fused i32x8
    FDCT+quant ≈39 ns/block; packed 16-bit DCT *without* quant ≈32-35 ns/block,
    so adding quantization does not beat the current fused path.
  * Disassembly explains why: Rattle's x86 baseline lowering keeps 256-bit
    `vpmaddwd`/16-bit arithmetic only for direct loads and some two-madd
    patterns, but legalizes chained 16-bit 256-bit shuffles/transposes
    (DOTRANSPOSE, `u16l`/`u16h` single-use, cross-128 swaps) to xmm pairs;
    the packed prototypes end up with ~418-500 instructions (32 xmm
    `vpmaddwd`) vs ~335 for the current DCT+quant.  A two-independent-block
    i16x16 ymm design (each 128 half one block) avoids cross-half swaps and
    was prototyped at the instruction level but not landed because the
    compiler split the transposes and the encoder call/proof restructuring
    was too large for this pass.
- Tried and reverted (all exact output bytes/validity preserved, measured
  interleaved pinned-core):
  * `encode_block_generic32` `inline(always)` (code bloat, no win at large
    sizes); `ac_run_terms_bits_compact` `inline(always)` (~3-4% slower at
    q90); out-of-line `flush_acc` block wrapper (call/Vec tuple overhead,
    much slower); outlining the `put_symbol_acc_fast_only` 64-bit flush
    branch (smaller function but neutral timing); removing block-end
    `flush_acc` (output identical, ~4% slower q50); 256-entry per-chunk
    zmask table (16 KiB table, smaller function but L1 pressure, no win);
    const-array constants for DCT/color (compiler generated same or larger
    code); quality-based output `Vec` capacity (neutral/slower); making
    `fill_blocks_color_420_interior` out-of-line (neutral/noisy).
- `sudo perf record -e cpu-clock` on `qperf` (encode+decode combined, so
  shares are normalized within the encode symbols): at 448x672 q50 encode
  components are roughly FDCT+quant+DC 39%, AC emission 33%, colour fill
  24%, near-row fallback 2.5%, slow stuffing 1%; at 1632x2448 q90 AC
  emission ~50%, FDCT+quant ~30%, colour fill ~20%.  This confirms the
  remaining gap needs either a real 16-lane packed DCT (blocked by compiler
  lowering) or a fused quant+AC/mask path, not more table/constant tweaks.
- Verification/build with the tree restored to master source:
  `bazel build //:uhdr --jobs=1` green (cached 6 actions);
  `verify/jpegcolorenc:jpegcolorenc_verify` guards_ok, 420 32x32 len=1516
  hash `025ea515928b0e06`, 444 32x32 len=2363 hash `72f9ba2404537910`;
  `verify/jpegifdct:jpegifdct_verify` uniform_diff=0 and gray/444
  byte-identical; `verify/purerun:purerun_verify` exact=1024/884,
  pure_vs_shim=0, guards_ok=true; `verify/planardiff:planardiff` all
  summaries ok (960/960 unified, 576/576 planar, etc.).
- Same-session pinned-core (core 11) interleaved medians vs `jpeg_cpp`
  (`jpeg_baseline.cpp`, same RGBA fixture / q / 4:2:0; rounds 5/5/5/3/3/2/2
  for 448..4472, iters as §27 matrix).  All 35 rows had `valid=1`, `bad=0`,
  and unchanged stream lengths/checksums; host was shared with sibling
  `rattle` proof builds (load ~7-12), so use paired ratios rather than
  absolute ns/px.  Current ratios (ours / libjpeg-turbo):

  | size | q50 | q75 | q90 | q95 | q100 |
  |---|---:|---:|---:|---:|---:|
  | 448x672 | 1.128 | 1.025 | 0.947 | 0.928 | 0.876 |
  | 816x1224 | 1.119 | 1.046 | 0.962 | 0.931 | 0.889 |
  | 1152x1728 | 1.105 | 1.018 | 0.936 | 0.940 | 0.883 |
  | 1632x2448 | 1.126 | 1.045 | 1.015 | 0.930 | 0.897 |
  | 2304x3456 | 1.134 | 1.103 | 1.034 | 0.954 | 0.863 |
  | 3168x4752 | 1.152 | 1.170 | 1.083 | 1.017 | 0.945 |
  | 4472x6708 | 1.158 | 1.089 | 1.041 | 1.059 | 0.935 |

  (Some cells were re-measured after a sibling build spike; direction matches
  §27: q90-q100 small/medium below 1.00, q50/q75 and large q90 still above.)

## 27. Real-photo 4:2:0 JPEG decode vs libjpeg-turbo: same-bytes grid, AC LUT, sparse IDCT and reusable output (2026-12-22, branch realdec, base 686d8fe)

### 27.1 What changed in pure Rattle source

- `src/jpegcolordec.rt`:
  * AC Huffman fast table widened from 10-bit (1024 entries) to 12-bit
    (4096 entries; `ac10: [u32; 4096]`, `fill_ac10_comb` shift `12-l-size`,
    `fill_ac_fast` prefix `b_l >> 52` when `n_l >= 12`). This covers the
    standard luminance AC ZRL code `0xF0` (11-bit) and 11/12-bit symbols in
    the single-table path instead of the 16-bit wide-LUT fallback.
  * 4:2:0 block decode now uses the out-of-line `decode_block_call` wrapper
    in `decode_mcus_420_fast` (smaller hot MCU code; matches the 4:2:2/4:4:0
    wrappers).
  * IDCT range mask rewritten from unsigned saturation to signed
    `(low10 ^ 512) - 384` + `simd_max(0)` + `simd_min(255)`, and applied after
    the pass-2 transpose while packing bytes (fewer XMM splits).
  * `classify_sparse` zero tests use `simd_eq(0).all()` instead of
    `simd_eq(...).reduce_or()`.
  * `rgb_pack16_parts`: byte-interleave RGB pack for 4:2:0 block32 append
    (clamp directly to `u8x16`, interleave R/G, B/A, then u16 interleave).
  * Added `pub fn render_ycc_420_into(img: &YccImage, out: &mut Vec<u8>) ->
    Option<(usize, usize)>`: renders a decoded 4:2:0 YCC image into a
    caller-owned RGBA `Vec` (cleared, capacity reused). `decode_color_jpeg_ycc`
    + `render_ycc_420_into` is the two-stage decode path now benchmarked;
    output bytes are identical to `decode_color_jpeg`.
- Proofs:
  * `proofs/Invariants.antt`: `jpegcolordec-fill_ac10_comb` loop invariant
    updated to `count ≡ 2^(12-l)` and `l + size ≤ 12`.
  * `proofs/JpegColorDec.antt`: `pow_lt64_mod` lemma plus two new goal
    answers for the 12-bit table (`fill_ac10_comb` value-bits bound and
    `build_ac10_entries` comb requires). No axioms added, no contracts
    weakened, no `proved = False` in the library.
  * `bazel build //:uhdr --jobs=1` green after these changes.
- Bench harness:
  * `bench/matrix/src/qperf.rt` decode bench uses
    `decode_color_jpeg_ycc` + `render_ycc_420_into` with a reused output Vec.
  * `bench/matrix/src/dumpstream.rt` + `dumpstream` target dumps
    `encode_color_jpeg_420` streams for the same-bytes decode grid.
  * `bench/matrix/jpeg_baseline.cpp` accepts an optional 8th argument
    (pre-encoded JPEG bytes) so the C++ libjpeg-turbo control decodes the
    identical bytes; it already decodes into a reused output buffer.

### 27.2 Same-bytes measurement

Real-photo fixture `/home/mgt/.hermes/cache/scratch/benchmatrix_b3626a0/sizes_fix/{W}x{H}_sdr.rgba`;
35 pre-encoded streams `samebytes/{W}x{H}_q{Q}.jpg` (generated by
`bazel-bin/bench/matrix/dumpstream`, 4:2:0, q=50/75/90/95/100). Both decoders
consume identical JPEG bytes, same size and q; pinned core 5; interleaved
rounds; rattle `qperf_final` vs `jpeg_cpp_same` (`g++ -O3 ... -l:libjpeg.so.8`,
JDCT_ISLOW, fancy upsampling, RGBA, reused output). Rounds: 5 for sizes up to
14.99 MP, 3 for 29.998 MP; per-call iters as existing matrix
(15/15/15/7/7/5/3). Every timed row had `bad=0`, `valid=1`, and the full FNV
output checksum was identical between rattle and cpp (all 35 points, every
round). Ratios = median(rattle ns/px) / median(cpp ns/px):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.100 | 1.040 | 1.000 | 0.996 | 1.025 |
| 816x1224 | 1.111 | 1.061 | 1.015 | 1.007 | 1.016 |
| 1152x1728 | 1.115 | 1.060 | 1.021 | 1.002 | 1.006 |
| 1632x2448 | 1.140 | 1.088 | 1.045 | 1.020 | 1.000 |
| 2304x3456 | 1.174 | 1.105 | 1.063 | 1.036 | 0.987 |
| 3168x4752 | 1.202 | 1.164 | 1.102 | 1.071 | 0.981 |
| 4472x6708 | 1.223 | 1.208 | 1.050 | 1.129 | 1.027 |

Max ratio 1.223 (4472x6708 q50). Raw ns/px from the same run (rattle / cpp):
448 q50 4.027/3.662, q100 9.655/9.424; 3168 q50 3.579/2.978, q100
7.913/8.066; 4472 q50 3.490/2.855, q75 4.021/3.328, q90 4.784/4.556, q95
5.484/4.856, q100 7.542/7.344. (Host is a shared 12-vCPU box; one unrelated
`libultrahdr-rattle` theorem run on the same host raised load to ~11 during an
intermediate run and shifted absolute times, so only same-session interleaved
paired ratios are used.)

### 27.3 Effect attribution and remaining gap

- Output allocation cliff: a 30 MP RGBA output is 119,992,704 B > glibc
  mmap threshold; Rattle `Vec::with_capacity` + free per decode spent ~38 ms
  in mmap/madvise/page faults (probe_alloc 120 MB 39.75 ms/call; strace
  madvise 15 ms). Reusing output through `render_ycc_420_into` removed that
  cliff: 4472x6708 q50 ratio fell from ~1.62 to ~1.22; q100 from ~1.19 to
  ~1.03.
- Ablation (temporary skip-IDCT build, `idct_fast_into` replaced by zeros in
  `decode_block_fast`, same qperf loop): at 448x672 q50 full 4.22 vs no-IDCT
  2.89 ns/px -> IDCT + classify/deq ~1.33 ns/px (~31% of decode); at 3168
  q50 ~0.99 ns/px (28%); at 4472 q50 ~0.97 ns/px (28%). `idct_fast_into` is
  still the single largest block; its full path is ~522 instructions before
  sparse branches, with signed-32-bit STAGE intermediates, while
  libjpeg-turbo SIMD ISLOW uses 16-bit lanes (twice the lane count at 128-bit
  XMM). Pure Rattle `Simd` operations are left to the baseline generator in
  the O3 build (compiler notes), so the 32-bit ISLOW kernel does not map to
  16-bit packed multiplies.
- Render is ~0.67 ns/px (448x672 render stage ~0.20 ms of 4.0 ns/px full
  decode); block32 byte-pack gained only ~0.5-1.5% end-to-end. At 4:2:0 the
  render still reads full decoded planes; large sizes pay the plane
  write+read roundtrip outside cache (40-45 MB at 30 MP). Fusing IDCT/upsample
  into strip buffers is the remaining architectural win for large q50/q75.
- Tried and rejected (same-bytes paired A/B, no commit): 4-lane full IDCT
  rewrite and hybrid pass-2 halves (+5-10% slower); partial rows4..7 /
  cols4..7 kernels (+2-4% slower, sparse cases rare after classify);
  no-sparse dispatch (-1-3% at q50); moving/replacing range-mask pack via
  `cast::<u8>()` slower; pre-zeroed direct 420 render slower above ~4 MP;
  skipping wide 16-bit Huffman LUT fill moved long (15/16-bit) symbols to the
  slow canonical fallback and was not a win.
- Exactness: `verify/jpegcolordec/jpegcolordec_verify` reports
  `bad_ok=true`, summary `420=[true×7] 444=[true×2] 422=true 440=true
  dri=[true×5]`; `verify/colordiff/colordiff` all 96 cases exact (pure vs
  shim, pure vs pure, parse); `verify/planardiff/planardiff` all 576/96 checks
  ok; `verify/purerun/purerun_verify` exact 1024/884 with `guards_ok=true`.
  `bazel build //:uhdr --jobs=1` green; `//bench/matrix:qperf` and
  verify binaries green.
- Status vs target: not yet ≤1.00 across all sizes/q. q90/q95/q100 are at or
  near parity (some below 1.00), small/medium q50/q75 are 1.04-1.18, and
  large q50/q75 are 1.20-1.22. Remaining work is the 32-bit ISLOW kernel
  (16-bit packed path or fewer instructions) and fused strip rendering or
  cache-resident plane reading for large sizes.

### 27.4 Fused 4:2:0 strip decode + proof/build close-out

- Changes kept from the partial worktree, cleaned for proof:
  * `decode_color_jpeg_420_into` decodes 16-row MCU strips and renders each
    finished strip directly into the pre-sized caller `Vec` via
    `render_420_strip_into` / `render_420_block32_into` (no full-plane
    roundtrip); `qperf` decode now calls this path.
  * Conditional wide 16-bit AC LUT reuse kept (`wac1_buf`/`wac2_buf` only
    built when the scan's AC tables differ), `out` growth uses
    `clear` + `extend_from_bytes` of a zero buffer only on a length change
    (callers reuse the buffer across calls), and strip row arithmetic uses
    checked operations.
  * ISLOW pass-1/pass-2 use separate `K_ISLOW_A`/`K_ISLOW_B` constant copies
    (avoids cross-transpose constant spills); `idct_fast_into` and
    `decode_block_call` inline into the block hot path.
- Proofs: `proofs/Invariants.antt` adds loop invariants for
  `render_420_strip_into` (`loop-yl/bi/i`) and
  `decode_color_jpeg_420_into` (`loop-k/rr`); no new requires, no weakened
  contracts, no axioms, no `proved = False` in the library.
  `bazel build //:uhdr --jobs=1` green.
- Exactness: `verify/jpegcolordec` `bad_ok=true` and
  `420=[true×7] 444=[true×2] 422=true 440=true dri=[true×5]`;
  `verify/colordiff` all 96 cases exact; `verify/purerun` exact
  1024/884 with `guards_ok=true`; `verify/planardiff` all checks ok;
  `verify:codecshim_verify` rc=0. A temporary `debug420` check compared
  `decode_color_jpeg_ycc + render_ycc_420_into` against
  `decode_color_jpeg_420_into` on all 35 same-bytes streams (`bad=0` for
  every point) before the temporary target was removed.
- Same-bytes paired measurement (real fixture, 35 JPEGs, pinned core 5,
  interleaved rounds 5 for sizes ≤ 2304x3456 and 3 for 3168/4472, iters
  15/15/15/7/7/5/3; every timed row `bad=0`, `valid=1`, identical full FNV
  between rattle and libjpeg-turbo control):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.094 | 1.044 | 1.006 | 1.005 | 1.027 |
| 816x1224 | 1.094 | 1.054 | 1.019 | 1.004 | 1.013 |
| 1152x1728 | 1.090 | 1.048 | 1.016 | 0.996 | 0.996 |
| 1632x2448 | 1.104 | 1.063 | 1.030 | 1.009 | 0.982 |
| 2304x3456 | 1.128 | 1.087 | 1.049 | 1.020 | 0.973 |
| 3168x4752 | 1.144 | 1.114 | 1.069 | 1.024 | 0.964 |
| 4472x6708 | 1.189 | 1.144 | 1.089 | 1.073 | 0.994 |

  Max ratio 1.189 (4472x6708 q50), down from 1.223 in §27.2; q100 is at
  or below parity for sizes ≥ 1152x1728. Status vs target remains partial:
  not yet ≤1.00 for q50/q75 across all sizes; remaining gap is dominated
  by the 32-bit ISLOW IDCT/transpose path and fancy upsample/RGB pack.

## 28. Public benchmark refresh on master `7e087bd` after real-photo encoder/decoder merges (branch `syncbench`, 2026-12-22, base `7e087bd`)

Status: worktree `/home/mgt/projects/libultrahdr-syncbench`, branch `syncbench`,
base HEAD `7e087bd` (includes the merged real-photo encoder/decoder work from
#210/#211/#213); date 2026-12-22 UTC. Only benchmark data, figures and docs were
changed — no `src/`, `specs/` or `proofs/` edits. `//bench/matrix:matrix_perf`,
`:qperf`, `:uhdr_perf` were rebuilt with the standard `systemd-run --user
--scope --collect -p MemoryMin=10G ... --jobs=1` convention; the C++
libultrahdr v2.0.2 baseline was rebuilt `g++ -O3 -std=c++17` against
`libuhdr.a` built from `/home/mgt/projects/libultrahdr` (v2.0.2 source,
`BUILD_SHARED_LIBS=OFF`, same libjpeg-turbo 2.1.5 `libjpeg.so.8`).

### 28.1 Protocol and fixtures

- Same canonical scripts and protocol as §26: `SKIP_BUILD=1 ./bench/matrix/run.sh`,
  `run_jpeg_size_q.sh`, `run_uhdr_size_q.sh`; pinned core 5, interleaved rounds
  15/7/5/3 by size, ITERS 5/3/2 for the q90 matrix and 5/5/5/3/3/2/1 for the
  size × q sweeps; one warm-up discarded; median and min ns/px/ms recorded;
  throughput MP/s = 1000 / median ns/px. `plot_curves.py` was not changed.
- The scratch copy of `gallery-primary.jpg` was no longer on disk, so it was
  regenerated from the retained 4472×6708 SDR RGBA fixture: a lossless PNG was
  used as `gen_sizes.py` source (all 14 `sizes_fix/*.rgba` files and
  `notes/benchmatrix-sizes.csv` are bit-identical to §26, verified by `cmp`),
  and a q100 4:4:4 JPEG was used as `gen_fixtures.c` source for the q90 `real`
  content (pixels differ from §26 by max 4/255, mean 0.10, 9.7% non-zero).
  Size × q stream lengths/checksums are bit-identical to §26; the 24 q90
  `real`-content rows have slightly different stream lengths/checksums.
- Gates: q90 matrix 72 rows × 15 rounds (1,080 raw rows), plain JPEG 70 rows
  (1,340 raw rows), UltraHDR 70 rows (1,340 raw rows). All rows `bad=0`,
  `valid=1`; `summarize.py` / `summarize_compare.py` reported
  `field_diffs=0, missing=0` for all three sweeps. The four SVGs were
  regenerated by `python3 bench/matrix/plot_curves.py`; each has 70 points
  and matches its CSV median throughput/stream bytes (mismatch 0).

### 28.2 Raw logs and committed data

- Raw logs under `/home/mgt/.hermes/cache/scratch/benchmatrix_7e087bd/`
  (not committed): `matrix_raw.txt` (1,080 lines), `matrix_summary.txt`;
  `jpeg_size_q_raw.txt` (1,340 lines), `jpeg_run.out`;
  `uhdr_size_q_raw.txt` (1,340 lines), `uhdr_run.out`.
- Updated committed data: `notes/benchmatrix-perf.csv` (72 rows, via
  `perf_csv.py`), `notes/benchmatrix-jpeg-size-q.csv`,
  `notes/benchmatrix-uhdr-size-q.csv` (70 rows each), and the four
  `docs/assets/*.svg` figures. `notes/benchmatrix-sizes.csv` is unchanged.

### 28.3 Key ratios (median ns/px; lower is better)

Plain JPEG 4:2:0 encode, ours / libjpeg-turbo 2.1.5 (old §26 range 0.955–1.245,
new 0.859–1.158):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.079 | 1.042 | 0.961 | 0.939 | 0.901 |
| 816x1224 | 1.111 | 1.042 | 0.962 | 0.939 | 0.882 |
| 1152x1728 | 1.114 | 1.037 | 0.956 | 0.933 | 0.872 |
| 1632x2448 | 1.104 | 1.042 | 1.006 | 0.937 | 0.868 |
| 2304x3456 | 1.127 | 1.103 | 1.034 | 0.952 | 0.859 |
| 3168x4752 | 1.148 | 1.124 | 1.045 | 1.020 | 0.916 |
| 4472x6708 | 1.158 | 1.084 | 1.046 | 1.063 | 0.932 |

Plain JPEG 4:2:0 decode, ours / libjpeg-turbo 2.1.5 (old range 1.040–2.081,
new 0.969–1.420; e.g. 4472x6708 q90 1.714 → 1.234):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.209 | 1.108 | 1.034 | 1.017 | 1.026 |
| 816x1224 | 1.230 | 1.132 | 1.051 | 1.026 | 1.015 |
| 1152x1728 | 1.230 | 1.139 | 1.057 | 1.020 | 0.998 |
| 1632x2448 | 1.261 | 1.167 | 1.082 | 1.036 | 0.987 |
| 2304x3456 | 1.298 | 1.216 | 1.120 | 1.065 | 0.976 |
| 3168x4752 | 1.341 | 1.260 | 1.163 | 1.091 | 0.969 |
| 4472x6708 | 1.420 | 1.324 | 1.234 | 1.207 | 1.004 |

UltraHDR pipeline, ours / Google libultrahdr v2.0.2 C++ — encode range
0.173–0.240 (old 0.176–0.259), decode range 0.104–0.170 (old 0.108–0.177).
Every size/q row is faster than the C++ baseline; worst encode is 0.240
(2304x3456 q100), worst decode 0.170 (4472x6708 q100). Full per-size/q ratios
are in the committed CSV and regenerated `docs/benchmarks.md` tables.

q90 real-photo median ms/image (old §26 → new), 512×512 / 2048×2048 / 6000×5000:
encode gray 0.906→0.915 / 12.074→12.057 / 69.226→68.628; encode 4:2:0
1.264→1.149 / 17.581→16.200 / 105.430→99.109; encode 4:4:4 2.000→1.861 /
26.393→24.636 / 155.918→148.083; decode gray 1.151→1.089 / 15.076→14.134 /
82.737→76.383; decode 4:2:0 1.730→1.635 / 23.669→22.282 / 176.326→166.290;
decode 4:4:4 2.791→2.642 / 37.404→35.013 / 251.915→237.834; decode 4:2:2
2.029→1.972 / 26.819→25.931 / 178.470→172.474; decode 4:4:0 1.962→1.916 /
26.582→25.804 / 177.524→171.952.

### 28.4 Still-slower rows and caveats

- Plain JPEG encode still slower than libjpeg-turbo at q50/q75 for every size
  (ratio 1.037–1.158), at q90 for ≥4 MP (1.006–1.046) and at q95 for
  3168x4752/4472x6708 (1.020/1.063). q100 is faster at every size (0.859–0.932);
  q95 is faster for ≤2304x3456 (0.933–0.952); q90 is faster for ≤2 MP
  (0.956–0.962).
- Plain JPEG decode is still slower than libjpeg-turbo at q50/q75 for every
  size (1.108–1.420) and at q90/q95 for every size (1.017–1.234); q100 is
  slightly faster for 1152x1728–3168x4752 (0.969–0.998) and at parity/slightly
  slower for 448x672, 816x1224 and 4472x6708 (1.015–1.026). This is improved
  from §26 (decode max ratio 2.081 → 1.420) but remains a gap at low q.
- UltraHDR has no slower rows: every encode and decode point beats the Google
  C++ baseline by roughly 4.2–5.8× (encode) and 5.9–9.6× (decode).
- Caveats as §26: shared 12-vCPU host, load varies, absolute numbers move;
  only same-session interleaved pinned-core medians are evidence; large sizes
  use 3–7 rounds; C++ baselines are directional (HDR format/transfer/decode
  defaults, JPEG conversion/upsampling internals); 4:2:2/4:4:0 decode-only;
  q90 `real` rows use the reconstructed source JPEG described in §28.1.
- Public docs updated to match: root `README.md` (q90 table, honest mixed
  plain-JPEG note, base commit/§28), `docs/benchmarks.md` (all tables, sources,
  caveats), `bench/README.md`/`bench/METHODOLOGY.md`/`docs/technical-notes.md`
  §26→§28 references.

## 29. Real-photo JPEG decode continuation: wide chroma path, folded range bias, vector table fills and tail strips (branch `realdec3`, 2026-12-22, base `7567539`)

Status: honest partial; `//:uhdr` full theorem build green. Changes are
confined to `src/jpegcolordec.rt` and one obsolete invariant record removed
from `proofs/Invariants.antt`; no README/charts/CSV changes.

### 29.1 Source and proof changes

- `render_420_block32_into` now keeps the horizontal chroma blend in
  `u16x16` and calls a new `rgb_pack16_parts_w` that consumes u16 chroma
  lanes directly (values 0..255), removing the narrow/pack/re-widen round
  trip per 16 pixels; `render_420_block32_into` writes through `&mut [u8]`
  instead of re-borrowing the output `Vec` per store.
- `idct_fast_into` folds the `+512` range-mask bias into the pass-2 rounding
  constant (`131072 + 512*2^18 = 134348800`) and uses `range_mask_vec8_b`
  (mask, subtract 384, clamp; no XOR); output bytes unchanged.
- `fill_wide_run` now uses the existing 16-lane `fill_wide_vec` instead of
  recursive scalar stores; `fill_ac10_uniform` writes 8-lane `u32x8` chunks
  with scalar tail.
- `render_420_strip_into` pads the colsum arrays by 32 extra entries and
  vectorises the last partial 32-pixel strip block: tail >16 px uses the
  32-pixel block path (only when the output row has room, so the last image
  row stays scalar), tail ≥16 px uses `render_420_block16`; widths whose tail
  is <16 px keep the existing scalar tail. Extra lanes written into the next
  row's leading bytes are overwritten when that row renders later.
- Proofs: removed the obsolete `jpegcolordec-fill_wide_run-size` invariant
  record (function is no longer recursive); `render_420_block32_into` requires
  uses `length out.old` for the `&mut [u8]` output. No new axioms, no weakened
  requires, no `proved = False` in the library. `bazel build //:uhdr --jobs=1`
  green; `verify/jpegcolordec` reports `bad_ok=true` and
  `420=[true×7] 444=[true×2] 422=true 440=true dri=[true×5]`;
  `verify/colordiff` all 96 cases exact; `verify/purerun` exact 1024/884 with
  `guards_ok=true`; `verify/planardiff` all summaries ok;
  `verify:codecshim_verify` rc=0.
- Exact output: all 35 same-bytes streams (7 sizes × q50/75/90/95/100) have
  byte-identical FNV output between the base (`7567539`) and final proved
  `qperf` builds.

### 29.2 Same-session paired measurement

Real-photo fixtures `/home/mgt/.hermes/cache/scratch/benchmatrix_b3626a0/sizes_fix/*_sdr.rgba`
and the same 35 pre-encoded streams `samebytes/*.jpg`; pinned core 5,
interleaved final vs C++ `jpeg_cpp` (libjpeg-turbo 2.1.5, JDCT_ISLOW, fancy
upsampling, RGBA, reused output, same stream bytes). Rounds 9/9/9/7/7/5/5 and
per-call iters 15/15/15/7/7/5/3 for 448x672 .. 4472x6708; every timed row
`bad=0`, `valid=1`. Ratios are median of per-round paired ratios (median
ours / median cpp agrees within 0.01–0.03):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.182 | 1.084 | 1.013 | 1.004 | 1.010 |
| 816x1224 | 1.167 | 1.076 | 1.017 | 0.995 | 0.986 |
| 1152x1728 | 1.184 | 1.100 | 1.032 | 0.989 | 0.975 |
| 1632x2448 | 1.215 | 1.130 | 1.060 | 1.015 | 0.965 |
| 2304x3456 | 1.264 | 1.181 | 1.090 | 1.037 | 0.954 |
| 3168x4752 | 1.304 | 1.227 | 1.131 | 1.062 | 0.948 |
| 4472x6708 | 1.332 | 1.250 | 1.171 | 1.179 | 0.968 |

Same-session base vs final paired medians (5 rounds, sampled points) are
0.966–0.987 (448 q50/q100 0.966/0.978, 1152 q50/q90 0.978/0.971, 4472
q50/q100 0.987/0.977). Relative to §28 the 35-point grid improves at every
cell (e.g. 4472 q50 1.420→1.332, 3168 q50 1.341→1.304, 1152 q50
1.230→1.184, 1152 q100 0.998→0.975).

### 29.3 Remaining gap and caveats

- Still slower than libjpeg-turbo at q50/q75 for every size (1.076–1.332) and
  at q90/q95 for sizes ≥1632x2448 (1.015–1.179); q100 is below 1.00 for sizes
  ≥1152x1728 (0.948–0.975) and at parity/slightly above for 448x672/816x1224
  (1.010/0.986). Target ≤1.00 all 35 points remains unmet (honest partial).
- Profile (true symbol addresses after correcting perf symbol offset) shows
  the remaining gap is dominated by `decode_block_call` (~62–85%: 32-bit i32x8
  ISLOW IDCT + entropy) and `render_420_strip_into` block32 (~8–15%); ablation
  on the pre-change baseline gave IDCT ~0.93–1.0 ns/px and render ~0.67–0.74
  ns/px at q50. 16-bit packed alternatives tried as unproved probes lower to
  xmm pairs/4×vpmaddwd under Rattle's baseline generator and do not beat the
  i32x8 path; further closure needs a packed 16-bit/widening IDCT or a
  fused/simpler colour+upsample kernel.
- Rejected in this pass (measured, not committed): `range_mask_vec8` via
  `cast::<u8>()` (+5–7%), u8 byte-transpose final stage (+11–20%), pairing
  range-mask stores (+1–2% vs kept), `rgb_pack8` in block32 (+2–3%), RGB
  constant tables from rodata (+1–3%), `idct_fast_into` `inline(never)`
  (mixed, +1% at q100), `decode_mcus_420_fast` `inline(never)` (+10–13%),
  `BlockCtx` argument struct (≤1%), early DC-only check (+0.5%), non-short-
  circuit entropy scan (+2%), unrolling two block32 calls (mixed/noisy).
- Caveats: shared 12-vCPU host with load ~8–14 during this session (other
  theorem builds); absolute ns/px moved by up to ~2×, so only same-session
  paired ratios are evidence. Large sizes use 5 rounds. No source changes to
  the encoder, parser, or public docs in this pass.
## §29 Real-photo 4:2:0 encode — non-DCT bottlenecks (realenc3, base 7567539)

### 29.1 Landed changes

- **Hoisted per-row block scratch** (`src/jpegcolorenc.rt`): `scan_row_color_420`
  is now an iterative `while left > 0` row loop that allocates the four Y
  blocks, Cb/Cr blocks and quant scratch once per MCU row and passes them by
  `&mut` into `encode_mcu_color_420`, instead of recursing per MCU and
  re-initialising six 64-entry blocks plus scratch on every MCU. Proof side:
  removed the now-absent recursive `scan_row_color_420-size` abbrev, added the
  `loop-left` invariant (`left ≤ rem`, `col + left ≡ bx + rem`, `st.2 ≤ 64`)
  and measure `left` in `proofs/Invariants.antt`.
- **Precomputed AC tail tables** (`src/jpegcolorenc.rt`): `ac_run_terms_bits_compact`
  now takes a 64-entry `tail_tab` (`k_tail_lum` / `k_tail_chrom`) whose entry is
  `(blob << 6) | bit_length`, holding the concatenated standard-table ZRL/EOB
  codes for each trailing-zero length 0..63.  The old per-block
  `nzrl`/`rem` loops and repeated `put_symbol_acc_fast_only` calls collapse to
  one table load and one `put_raw_acc_fast`; `loop-t2` was removed from the
  compact-function invariants.  Max tail blob is 37 bits (lum) / 32 bits
  (chrom), so `blen = e & 63 < 64` satisfies `put_raw_acc_fast`'s precondition.
- **Branchless chunk assembly** in `put_symbol_acc_fast`,
  `put_symbol_acc_fast_only` and the compact AC loop: the `if s == 0 { new_lo }
  else { ... }` chunk select is replaced by a masked-shift expression
  `(new_lo >> (s % 64)) | ((acc >> ((64 - n) % 64)) << ((64 - s) % 64))`.
  The remainder mask keeps the original branchy `if s == 0` form because the
  Rattle overflow goal `1 ≤ (1 * 2^s) % 2^64` is not discharged from
  `s = nb2 - 64` alone without an explicit `s < 64` fact; the chunk expression
  is proven directly (all three overflow goals discharged).
- **Measurement harness** (`bench/matrix/src/encperf.rt`, `bench/matrix/BUILD.bazel`):
  encode-only timing wrapper used for A/B experiments; not wired into public
  docs/CSV.  No README/chart/CSV changes (mainline/syncbench owns those).

### 29.2 Verification

- `bazel build //:uhdr --jobs=1`: green (theorem check passes; only `proofs/Invariants.antt`
  changed on the proof side, no weakened contracts, no new requires/axioms,
  no `proved=False` encoder paths).
- `jpegcolorenc_verify`: `COLORENC_EXACT` 8x8/17x13/32x32 `ok=true`, guards ok.
- `jpegifdct_verify`: color444 pixels diff_bytes=0, color420 prefix match,
  uniform_diff=0.
- `purerun_verify`: 444-16x16/17x13 exact, guards_ok=true.
- `planardiff`: all summaries pass (unified/planar/gray/pad/stride/rgb/gray3).
- Real-photo matrix (`bench/matrix/qperf` vs `jpeg_cpp` on
  `benchmatrix_b3626a0/sizes_fix/*_sdr.rgba`, same input bytes/profile 4:2:0/q,
  pinned core 3, 3 interleaved rounds, median encode ns/px): every row
  `bad=0 valid=1`.

### 29.3 Measured ratios (ours / libjpeg-turbo 2.1.5 encode, median ns/px)

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.012 | 1.012 | 0.953 | 0.944 | 0.904 |
| 816x1224 | 1.053 | 0.997 | 0.931 | 0.925 | 0.895 |
| 1152x1728 | 1.065 | 0.974 | 0.909 | 0.931 | 0.879 |
| 1632x2448 | 1.078 | 1.008 | 0.971 | 0.920 | 0.877 |
| 2304x3456 | 1.097 | 1.049 | 1.013 | 0.908 | 0.870 |
| 3168x4752 | 1.127 | 1.021 | 1.015 | 0.971 | 0.930 |
| 4472x6708 | 1.131 | 1.034 | 1.024 | 1.040 | 0.941 |

Range: q50 1.012–1.131 (was 1.079–1.158 in §28), q75 0.974–1.049 (mixed),
q90 0.909–1.024 (faster ≤2 MP, slower ≥8 MP), q95 0.908–1.040 (faster except
4472x6708), q100 0.870–0.941 (faster every size).  A first same-session run
before the host quieted gave q50 1.035–1.124 and larger q75/q95 outliers
(3168 q75 1.143, 4472 q95 1.049); absolute ratios move with shared-host load,
so the second quieter 3-round run is recorded here and the spread is noted.

### 29.4 Still-slower rows / caveats

- Remaining honest gap: q50 slower at every size (worst 4472x6708 1.131),
  q75 slower at 448/1632/2304/3168/4472 (0.997–1.049), q90 slower at
  2304–4472 (1.013–1.024), q95 slower at 4472x6708 (1.040).  The landed
  changes target AC tail handling and per-MCU row setup; static/perf profiles
  at q50 still show `encode_block_generic32` (FDCT+quant) ~43%,
  `scan_row_color_420` (fill) ~25–31%, AC compact ~19–22%, `flush_stuff_slow`
  ~4%, so closing the remaining 3–13% needs cheaper fill/FDCT or a
  proof-compatible header-first output path.
- Experiments not landed this wave (all measured, hashes exact where noted,
  reverted): u128 flush-stuff accumulator (neutral/slower), masked AC
  quantisation in the fused quantizer (12–16% slower from register pressure),
  i32x8 transpose FDCT layout (slower), 16-pixel shared-constant fill (neutral),
  single-0xFF flush fast path (neutral), xor/sub quant sign restore (neutral),
  header-first `encode_color_jpeg_420` output (small/medium gain ~1–10% in
  noisy runs, but requires prefix-preservation ensures through the encoder to
  replace the proof that appended entropy after headers; reverted to keep the
  proof honest and green).
- Caveats as §26/§28: shared 12-vCPU host; only same-session interleaved
  pinned-core medians are evidence; large sizes use 3 rounds; `jpeg_cpp` is
  libjpeg-turbo 2.1.5 with default 4:2:0/ISLOW settings on identical RGBA
  fixtures.

## 30. Public benchmark refresh on master `5db0e14` after realenc3/realdec3 merges (branch `syncbench2`, 2026-12-22, base `5db0e14`)

Status: worktree `/home/mgt/projects/libultrahdr-syncbench2`, branch
`syncbench2`, base HEAD `5db0e14` (includes the merged realenc3/realdec3
optimizations from #215/#216); date 2026-12-22 UTC. Only benchmark data,
figures and docs were changed — no `src/`, `specs/` or `proofs/` edits.
`//bench/matrix:matrix_perf`, `:qperf`, `:uhdr_perf` and `:encperf` were built
with the standard `systemd-run --user --scope --collect --unit=b-syncbench2
-p MemoryMin=10G ... --jobs=1` convention (245 actions, 26 s). The
libjpeg-turbo C++ baseline was rebuilt `g++ -O3 -std=c++17` against the same
`libjpeg.so.8` (2.1.5); the Google libultrahdr v2.0.2 C++ baseline was linked
against the existing §28 `libuhdr.a` (`benchmatrix_7e087bd/uhdr-build`,
`BUILD_SHARED_LIBS=OFF`, unchanged v2.0.2 source).

### 30.1 Protocol and fixtures

- Same canonical scripts and protocol as §26/§28:
  `SKIP_BUILD=1 ./bench/matrix/run.sh`, `run_jpeg_size_q.sh`,
  `run_uhdr_size_q.sh`; pinned core 5, interleaved rounds 15/7/5/3 by size,
  ITERS 5/3/2 for the q90 matrix and 5/5/5/3/3/2/1 for the size × q sweeps;
  one warm-up discarded; median and min ns/px/ms recorded; throughput MP/s =
  1000 / median ns/px. `plot_curves.py` was not changed.
- Fixtures were reused from the §28 scratch run rather than rebuilt from a
  new source: `benchmatrix_7e087bd/gallery-primary.jpg` (the q100 4:4:4
  reconstruction of the retained 4472×6708 SDR RGBA) and the lossless
  `gallery-primary.png` were copied into `benchmatrix_5db0e14/` together with
  `sizes_fix/`. `gen_sizes.py` was re-run on the same PNG into the same
  `sizes_fix/`; `sha256sum` of all 14 `*_sdr.rgba`/`*_hdr.rgba` files and
  `notes/benchmatrix-sizes.csv` is unchanged (bit-identical to §28), and the
  q90 `matrix_fix` fixtures were regenerated from the same JPEG source. All
  stream lengths and checksums in the q90 matrix (all 72 rows) and both
  size × q sweeps are identical to §28; the q90 `real` rows therefore retain
  the §28 reconstructed-JPEG caveat (pixels differ from §26 by ≤4/255, mean
  0.10), while both compared implementations consume the same bytes per row.
- Gates: q90 matrix 72 rows × 15 rounds (1,080 raw rows), plain JPEG 70 rows
  (1,340 raw rows), UltraHDR 70 rows (1,340 raw rows). All rows `bad=0`,
  `valid=1`; `summarize.py` / `summarize_compare.py` reported
  `field_diffs=0, missing=0` for all three sweeps. The four SVGs were
  regenerated by `python3 bench/matrix/plot_curves.py`; each has 70 points and
  matches its CSV median throughput, ns/px, best-round ns/px and stream bytes
  (mismatch 0), with x/y positions matching the log-MP and MP/s axes.

### 30.2 Raw logs and committed data

- Raw logs under `/home/mgt/.hermes/cache/scratch/benchmatrix_5db0e14/`
  (not committed): `matrix_raw.txt` (1,080 lines), `matrix_summary.txt`;
  `jpeg_size_q_raw.txt` (1,340 lines), `jpeg_run.out`;
  `uhdr_size_q_raw.txt` (1,340 lines), `uhdr_run.out`; fixture hashes in
  `fixtures_before.sha256` / `fixtures_after.sha256` (identical).
- Updated committed data: `notes/benchmatrix-perf.csv` (72 rows, via
  `perf_csv.py`), `notes/benchmatrix-jpeg-size-q.csv`,
  `notes/benchmatrix-uhdr-size-q.csv` (70 rows each), and the four
  `docs/assets/*.svg` figures. `notes/benchmatrix-sizes.csv` is unchanged.

### 30.3 Key ratios (median ns/px; lower is better)

Plain JPEG 4:2:0 encode, ours / libjpeg-turbo 2.1.5 (old §28 range 0.859–1.158,
new 0.868–1.134):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.041 | 1.013 | 0.948 | 0.943 | 0.897 |
| 816x1224 | 1.081 | 1.019 | 0.947 | 0.939 | 0.883 |
| 1152x1728 | 1.073 | 1.009 | 0.940 | 0.926 | 0.875 |
| 1632x2448 | 1.076 | 1.013 | 0.991 | 0.925 | 0.868 |
| 2304x3456 | 1.107 | 1.067 | 0.975 | 0.926 | 0.874 |
| 3168x4752 | 1.122 | 1.033 | 1.022 | 0.998 | 0.925 |
| 4472x6708 | 1.134 | 1.070 | 1.022 | 1.042 | 0.936 |

Plain JPEG 4:2:0 decode, ours / libjpeg-turbo 2.1.5 (old range 0.969–1.420,
new 0.950–1.373; e.g. 4472x6708 q50 1.420 → 1.373, q90 1.234 → 1.204):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.176 | 1.076 | 1.010 | 0.994 | 1.002 |
| 816x1224 | 1.181 | 1.088 | 1.019 | 0.994 | 0.987 |
| 1152x1728 | 1.197 | 1.106 | 1.031 | 0.999 | 0.976 |
| 1632x2448 | 1.223 | 1.139 | 1.056 | 1.013 | 0.962 |
| 2304x3456 | 1.261 | 1.179 | 1.090 | 1.034 | 0.954 |
| 3168x4752 | 1.307 | 1.230 | 1.132 | 1.065 | 0.950 |
| 4472x6708 | 1.373 | 1.269 | 1.204 | 1.180 | 0.980 |

UltraHDR pipeline, ours / Google libultrahdr v2.0.2 C++ — encode range
0.172–0.240 (old 0.173–0.240; speedup 4.17–5.80×), decode range 0.103–0.168
(old 0.104–0.170; speedup 5.95–9.71×). Every size/q row is faster than the C++
baseline; worst encode is 0.240 (2304x3456 q100), worst decode 0.168
(4472x6708 q100). Full per-size/q ratios are in the committed CSV and
regenerated `docs/benchmarks.md` tables.

q90 real-photo median ms/image (old §28 → new), 512×512 / 2048×2048 / 6000×5000:
encode gray 0.915→0.929 / 12.057→12.187 / 68.628→69.068; encode 4:2:0
1.149→1.132 / 16.200→15.861 / 99.109→96.752; encode 4:4:4 1.861→1.838 /
24.636→24.172 / 148.083→145.703; decode gray 1.089→1.062 / 14.134→13.800 /
76.383→74.112; decode 4:2:0 1.635→1.621 / 22.282→22.073 / 166.290→163.364;
decode 4:4:4 2.642→2.584 / 35.013→34.213 / 237.834→231.058; decode 4:2:2
1.972→1.958 / 25.931→25.632 / 172.474→169.338; decode 4:4:0 1.916→1.888 /
25.804→25.164 / 171.952→167.495. Decode rows are ~1–3% faster and 4:2:0/4:4:4
encode ~1–2.5% faster than §28; encode gray is ~1% slower (within shared-host
noise; stream bytes unchanged). Ratio cells improving on §28: encode 29/35
(the six q100 cells are marginally above §28 but still <1.00), decode 35/35.

### 30.4 Still-slower rows and caveats

- Plain JPEG encode is still slower than libjpeg-turbo at q50/q75 for every
  size (ratio 1.009–1.134), at q90 for 3168x4752/4472x6708 (1.022) and at q95
  for 4472x6708 (1.042); 3168x4752 q95 is at parity (0.998). q100 is faster at
  every size (0.868–0.936); q95 is faster for ≤2304x3456 (0.925–0.943); q90 is
  faster for ≤2304x3456 (0.940–0.991).
- Plain JPEG decode is still slower than libjpeg-turbo at q50/q75 for every
  size (1.076–1.373), at q90 everywhere (1.010–1.204) and at q95 for
  ≥1632x2448 (1.013–1.180); q95 is slightly faster at 448x672/816x1224
  (0.994) and at parity at 1152x1728 (0.999); q100 is faster for
  816x1224–4472x6708 (0.950–0.987) and at parity at 448x672 (1.002). This
  improves on §28 (decode max ratio 1.420 → 1.373; all 35 decode cells
  improve) but remains a gap at low q.
- UltraHDR has no slower rows: every encode and decode point beats the Google
  C++ baseline by roughly 4.2–5.8× (encode) and 6.0–9.7× (decode).
- Caveats as §26/§28: shared 12-vCPU host (load ~2–5 during this session),
  absolute numbers move; only same-session interleaved pinned-core medians
  are evidence; large sizes use 3–7 rounds; C++ baselines are directional (HDR
  format/transfer/decode defaults, JPEG conversion/upsampling internals);
  4:2:2/4:4:0 decode-only; fixtures reused bit-identically from §28 (q90
  `real` rows use the §28 reconstructed JPEG source).
- Public docs updated to match: root `README.md` (q90 table, honest mixed
  plain-JPEG note, base commit/§30), `docs/benchmarks.md` (all tables, sources,
  caveats), `bench/README.md`/`bench/METHODOLOGY.md`/`bench/matrix/README.md`/
  `docs/technical-notes.md` §26/§28→§30 references.

## 31. Real-photo 4:2:0 JPEG decode: wide byte packing, lane-local render interleave and direct chroma strip writes (branch `realdec4`, 2026-12-22, base `983d9e2`)

### 31.1 Changes

- `rgb_pack16_parts_w` now packs clamped R/G/B (0..255) directly as two
  `u16x16` lanes `R | (G << 8)` / `B | (255 << 8)` and returns two `u8x32`
  interleaved RGBA chunks, removing the three `i16x16 -> u8x16` narrow/pack
  round trips and halving the store count per 16 pixels.
- `render_420_block32_into` uses `interleave16_lane` (x86 unpack order) for
  the chroma blend and pairs the two lane-local groups with matching 8+8
  pixel Y shuffles, replacing the four `vpermq` lane reorders per interleave;
  the four 32-byte stores remain byte-identical to the append path.
- `decode_mcus_420_fast` accepts `off1`/`off2` plane offsets so the 4:2:0
  strip loop decodes chroma directly into `cb0/cr0` (or `cb1/cr1`) rows 1..8
  instead of staging through `cbt/crt` and copying 8 rows per MCU row.  The
  write bounds are checked with explicit checked arithmetic; the stale
  `cbt/crt` fields are removed from the `decode_color_jpeg_420_into.loop-k`
  invariant record.
- IDCT, entropy/AC tables, and all output math are unchanged.

### 31.2 Protocol and exactness

- Same JPEG bytes: `/home/mgt/.hermes/cache/scratch/realdec4/samebytes/`
  (7 sizes × 5 q), `qperf <w> <h> real <q> <iters> 1 <sdr> <jpg>` vs the
  libjpeg-turbo 2.1.5 C++ baseline `jpeg_cpp`, pinned core 7, alternating
  order per round, median ns/px.
- All 35 points: `valid=1` and the `full=` FNV output hash is identical
  between `qperf` at base `983d9e2`, current `qperf`, and `jpeg_cpp`
  (`bad=0/35`).
- `jpegcolordec_verify` reports `summary: 420=[true×7] 444=[true true]
  422=true 440=true dri=[true×5]` and `bad_ok=true`; `purerun_verify`
  `guards_ok=true`; `planardiff` all exact (p420/p444/enc/dec/unified
  `exact=...`, `tolerance_bad=0`); `colordiff/run.sh` `tolerance_bad=0`,
  `A420/A444 exact=96`, `C exact_cases=96`; `//:uhdr` theorem build green.

### 31.3 Same-session ratios (ours / libjpeg, 5 rounds, core 7)

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.022 | 1.042 | 0.958 | 0.899 | 0.999 |
| 816x1224 | 1.022 | 0.960 | 1.005 | 0.945 | 0.977 |
| 1152x1728 | 1.027 | 0.940 | 0.973 | 0.961 | 0.974 |
| 1632x2448 | 1.021 | 0.996 | 1.000 | 0.954 | 0.963 |
| 2304x3456 | 1.029 | 1.012 | 1.006 | 0.979 | 0.938 |
| 3168x4752 | 1.058 | 1.046 | 1.020 | 0.990 | 0.930 |
| 4472x6708 | 1.082 | 1.057 | 1.012 | 1.013 | 0.951 |

The shared 12-vCPU host was heavily loaded by unrelated `rattle` proof
builds during parts of the grid (absolute ns/px moved by up to 2×); the
paired base-vs-current comparison (7 rounds, same JPEG bytes, no libjpeg)
is the reliable relative measure:

| size/q | base→current ratio (current/base) | speedup |
|---|---:|---:|
| 448x672 q50 | 0.9477 | 5.2% |
| 448x672 q75 | 0.9620 | 3.8% |
| 448x672 q90 | 0.9900 | 1.0% |
| 4472x6708 q50 | 0.9458 | 5.4% |
| 4472x6708 q75 | 0.9674 | 3.3% |
| 4472x6708 q90 | 0.9736 | 2.6% |

### 31.4 Remaining gap and blockers

- q50 is still 2–8% slower at 448–4472, q75 is mixed (0.94–1.06), and
  4472 q90/q95 are 1.012/1.013; all other q90/q95/q100 points are ≤1.00.
- Remaining cost is dominated by `decode_block_call` (~46% of samples):
  entropy/AC decode and the i32-lane ISLOW IDCT.  Rattle's SIMD library still
  exposes no pack/narrow or multiply-add intrinsics (no `vpmaddwd`/`vpackssdw`
  at source level), so the 16-bit two-row libjpeg IDCT layout and branchless
  entropy refills remain blocked; sparse IDCT, `cast::<u8>` range masks,
  pair-table AC lookup and 8-byte parser scans all measured slower or failed
  proof obligations and were not kept.
### 31. Real-photo encode wave: paired AC symbols, low-q compact tables, quantizer sign restore

Base `983d9e2`; worktree `/home/mgt/projects/libultrahdr-realenc4`, branch
`realenc4`; measurements on the same 7 fixtures and `bench/matrix/qperf`
(same libjpeg-turbo 2.1.5 C++ `jpeg_cpp_same`, pinned core 5, interleaved
rounds, encode-only ratios; all 35 cells `bad=0 valid=1`, `full` hashes
identical to libjpeg same-bytes streams).

Changes (all output-byte identical):
- `ac_run_terms_bits_compact`: combine two consecutive AC symbols (both runs
  <16) into one bit append when the next nonzero is close; single-symbol
  path unchanged. The pair length is masked to 6 bits for totality (standard
  compact tables have max symbol length 26, so pair length ≤52).
- New `ac_run_terms_bits_compact_small` + `k_ac_compact_{lum,chrom}_small`
  (9-bit signed index, 16×512 entries) selected for `quality ≤ 75` via
  `CombHuff.kind = 3/4`; for q≤75 the minimum standard quant entry is 5 and
  the AC FDCT bound is 8192, so quantized AC magnitudes are ≤205 (<256).
  The 32 KiB tables replace the 128 KiB tables at q50/q75.
- `quant_row_bounded`: replace compare/select sign restore with arithmetic
  shift/xor/sub sign restore.
- Added `jpegcolorenc-ac_run_terms_bits_compact_small` loop invariants in
  `proofs/Invariants.antt` and registered its given declaration.

Measured A/B vs previous HEAD qperf (same-session interleaved, medians):
small sizes q50/q75/q90 about 0.7–5.3% faster (448x672 q90 0.947×, q95
0.973×; 1152x1728 q90 0.956×), large sizes 2304x3456 q90 0.975×, q95 0.967×;
4472x6708 q90 0.984×, q95 0.974×, but q50 at 4472x6708 only ~0.03% faster
(0.9997×) and q75 ~0.35% (0.9965×).

Same-session ratio vs libjpeg-turbo (ours/libjpeg median ns/px, 3 interleaved
rounds; note host load drifted over this run, so absolute ratios are not
comparable across sessions — same-session q100 ratios came out 0.78–0.89):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 0.956 | 0.992 | 0.903 | 0.893 | 0.818 |
| 816x1224 | 1.063 | 0.983 | 0.904 | 0.887 | 0.805 |
| 1152x1728 | 1.051 | 0.997 | 0.912 | 0.869 | 0.783 |
| 1632x2448 | 1.015 | 0.956 | 0.931 | 0.887 | 0.808 |
| 2304x3456 | 1.097 | 1.060 | 0.985 | 0.862 | 0.813 |
| 3168x4752 | 1.101 | 1.096 | 1.007 | 0.974 | 0.877 |
| 4472x6708 | 1.127 | 1.067 | 1.010 | 1.014 | 0.893 |

Honest partial: still slower than libjpeg at q50 (most sizes), q75
(2304–4472), q90 (3168/4472 ~1.01) and q95 (4472 ~1.01); q100 faster all
sizes. The remaining q50 large-image gap is dominated by fixed per-block
cost (zmask build ~0.18 ns/px + tail/flush ~0.20 ns/px) and color fill/FDCT
cost, not the symbol loop. Rejected this wave: vectorized near fallback and
fill changes (would require rewriting the instruction-level JpegFill*
proofs), inline ZRL loop expansion (proof needs an unbounded `z_n` fact;
restored helper call), idx-major compact-table layout (measured neutral),
zcomb sparse combined-ZRL append (neutral), and earlier exp-1..exp-9
candidates recorded in session notes (all slower/neutral).

## 32. Public benchmark refresh on master `b37636b` after #218/#219 jpegcolordec/jpegcolorenc merges (branch `syncbench3`, 2026-12-22, base `b37636b`)

Status: worktree `/home/mgt/projects/libultrahdr-syncbench3`, branch
`syncbench3`, base HEAD `b37636b` (includes the merged jpegcolordec and
jpegcolorenc optimizations from #218/#219); date 2026-12-22 UTC. Only
benchmark data, figures and docs were changed — no `src/`, `specs/` or
`proofs/` edits. `//bench/matrix:matrix_perf`, `:qperf`, `:uhdr_perf` and
`:encperf` were built with the standard
`systemd-run --user --scope --collect --unit=b-syncbench3 -p MemoryMin=10G
... --jobs=1` convention (245 actions, 27.7 s). The libjpeg-turbo C++ baseline
was rebuilt `g++ -O3 -std=c++17` against the same `libjpeg.so.8` (2.1.5); the
Google libultrahdr v2.0.2 C++ baseline was linked against the existing §28
`libuhdr.a` (`benchmatrix_7e087bd/uhdr-build`, `BUILD_SHARED_LIBS=OFF`,
unchanged v2.0.2 source).

### 32.1 Protocol and fixtures

- Same canonical scripts and protocol as §26/§28/§30:
  `SKIP_BUILD=1 ./bench/matrix/run.sh`, `run_jpeg_size_q.sh`,
  `run_uhdr_size_q.sh`; pinned core 5, interleaved rounds 15/7/5/3 by size,
  ITERS 5/3/2 for the q90 matrix and 5/5/5/3/3/2/1 for the size × q sweeps;
  one warm-up discarded; median and min ns/px/ms recorded; throughput MP/s =
  1000 / median ns/px. `plot_curves.py` was not changed.
- Fixtures were reused from the §28/§30 scratch run rather than rebuilt from a
  new source: `benchmatrix_5db0e14/gallery-primary.png` (the lossless 4472×6708
  SDR image) and `gallery-primary.jpg` (the q100 4:4:4 reconstruction of the
  retained SDR RGBA) were copied into `benchmatrix_b37636b/` together with
  `sizes_fix/`. The canonical size × q sweeps regenerate `sizes_fix/` from the
  PNG (`REALSRC=.../gallery-primary.png`); `sha256sum` of all 14
  `*_sdr.rgba`/`*_hdr.rgba` files is identical before and after
  (`fixtures_before.sha256` / `fixtures_after.sha256`) and identical to
  §28/§30, and `notes/benchmatrix-sizes.csv` is unchanged. The q90 `matrix_fix`
  fixtures were regenerated from the same JPEG source used by `run.sh`
  (`REALSRC=.../gallery-primary.jpg`). All stream lengths and checksums in the
  q90 matrix (all 72 rows) and both size × q sweeps are identical to §30; the
  q90 `real` rows therefore retain the §28 reconstructed-JPEG caveat (pixels
  differ from §26 by ≤4/255, mean 0.10), while both compared implementations
  consume the same bytes per row.
- Fixture caveat from this session: `gen_sizes.py` accepts any image source,
  and an initial run of the size × q sweeps pointed at `gallery-primary.jpg`
  produced slightly different RGBA fixtures and stream bytes than §30. That
  run was discarded; the fixtures were restored and both size × q sweeps were
  rerun from the lossless PNG, restoring bit-identical fixtures and stream
  lengths/checksums. Canonical size × q runs must use the PNG source; the q90
  matrix `real` rows use the JPEG source.
- Gates: q90 matrix 72 rows × 15 rounds (1,080 raw rows), plain JPEG 70 rows
  (1,340 raw rows), UltraHDR 70 rows (1,340 raw rows). All rows `bad=0`,
  `valid=1`; `summarize.py` / `summarize_compare.py` reported
  `field_diffs=0, missing=0` for all three sweeps. The four SVGs were
  regenerated by `python3 bench/matrix/plot_curves.py`; each has 70 points and
  matches its CSV median throughput, ns/px, best-round ns/px and stream bytes
  (mismatch 0), with x/y positions matching the log-MP and MP/s axes.

### 32.2 Raw logs and committed data

- Raw logs under `/home/mgt/.hermes/cache/scratch/benchmatrix_b37636b/`
  (not committed): `matrix_raw.txt` (1,080 lines), `matrix_summary.txt` /
  `matrix_run.out`; `jpeg_size_q_raw.txt` (1,340 lines), `jpeg_run.out`;
  `uhdr_size_q_raw.txt` (1,340 lines), `uhdr_run.out`; fixture hashes in
  `fixtures_before.sha256` / `fixtures_after.sha256`.
- Updated committed data: `notes/benchmatrix-perf.csv` (72 rows, via
  `perf_csv.py`), `notes/benchmatrix-jpeg-size-q.csv`,
  `notes/benchmatrix-uhdr-size-q.csv` (70 rows each), and the four
  `docs/assets/*.svg` figures. `notes/benchmatrix-sizes.csv` is unchanged.

### 32.3 Key ratios (median ns/px; lower is better)

Plain JPEG 4:2:0 encode, ours / libjpeg-turbo 2.1.5 (old §30 range
0.868–1.134, new 0.788–1.121):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.037 | 0.972 | 0.896 | 0.884 | 0.807 |
| 816x1224 | 1.065 | 0.996 | 0.905 | 0.889 | 0.814 |
| 1152x1728 | 1.052 | 0.986 | 0.897 | 0.883 | 0.808 |
| 1632x2448 | 1.072 | 1.006 | 0.954 | 0.886 | 0.788 |
| 2304x3456 | 1.107 | 1.071 | 0.983 | 0.906 | 0.813 |
| 3168x4752 | 1.121 | 1.090 | 1.004 | 0.929 | 0.871 |
| 4472x6708 | 1.072 | 1.066 | 1.013 | 1.029 | 0.894 |

Plain JPEG 4:2:0 decode, ours / libjpeg-turbo 2.1.5 (old §30 range
0.950–1.373, new 0.933–1.319):

| size | q50 | q75 | q90 | q95 | q100 |
|---|---:|---:|---:|---:|---:|
| 448x672 | 1.146 | 1.054 | 0.987 | 0.969 | 0.989 |
| 816x1224 | 1.144 | 1.056 | 0.993 | 0.976 | 0.976 |
| 1152x1728 | 1.157 | 1.074 | 1.007 | 0.979 | 0.962 |
| 1632x2448 | 1.177 | 1.106 | 1.031 | 0.992 | 0.946 |
| 2304x3456 | 1.224 | 1.146 | 1.066 | 1.013 | 0.939 |
| 3168x4752 | 1.260 | 1.196 | 1.099 | 1.041 | 0.933 |
| 4472x6708 | 1.319 | 1.228 | 1.169 | 1.143 | 0.954 |

UltraHDR pipeline, ours / Google libultrahdr v2.0.2 C++ — encode range
0.173–0.230 (old 0.172–0.240; speedup 4.36–5.80×), decode range 0.103–0.171
(old 0.103–0.168; speedup 5.86–9.72×). Every size/q row is faster than the C++
baseline; worst encode is 0.230 (2304x3456 q100), worst decode 0.171
(4472x6708 q100). Full per-size/q ratios are in the committed CSV and
regenerated `docs/benchmarks.md` tables.

q90 real-photo median ms/image (old §30 → new), 512×512 / 2048×2048 /
6000×5000: encode gray 0.929→0.943 / 12.187→12.364 / 69.068→70.017; encode
4:2:0 1.132→1.085 / 15.861→15.311 / 96.752→96.004; encode 4:4:4
1.838→1.749 / 24.172→23.532 / 145.703→145.227; decode gray 1.062→1.061 /
13.800→13.802 / 74.112→74.113; decode 4:2:0 1.621→1.623 / 22.073→22.090 /
163.364→165.364; decode 4:4:4 2.584→2.587 / 34.213→34.291 / 231.058→232.649;
decode 4:2:2 1.958→1.959 / 25.632→25.701 / 169.338→171.249; decode 4:4:0
1.888→1.888 / 25.164→25.311 / 167.495→169.010. Encode 4:2:0/4:4:4 are
~2.6–4.9% faster than §30; encode gray is ~1.4–1.5% slower and decode rows
are flat to ~1.2% slower at 6000 (stream bytes/checksums unchanged; within
shared-host noise). Plain JPEG ratio cells improving on §30: encode 32/35,
decode 35/35.

### 32.4 Still-slower rows and caveats

- Plain JPEG encode is still slower than libjpeg-turbo at q50 for every size
  (ratio 1.037–1.121), at q75 for ≥1632x2448 (1.006–1.090), at q90 for
  3168x4752/4472x6708 (1.004–1.013) and at q95 for 4472x6708 (1.029). q100 is
  faster at every size (0.788–0.894); q95 is faster for ≤3168x4752
  (0.883–0.929); q90 is faster for ≤2304x3456 (0.896–0.983); q75 is faster
  for ≤1152x1728 (0.972–0.996).
- Plain JPEG decode is still slower than libjpeg-turbo at q50/q75 for every
  size (1.054–1.319), at q90 for ≥1152x1728 (1.007–1.169) and at q95 for
  ≥2304x3456 (1.013–1.143). It is faster at q100 for every size (0.933–0.989),
  at q90 for 448x672/816x1224 (0.987–0.993) and at q95 for ≤1632x2448
  (0.969–0.992). This improves on §30 (decode max ratio 1.373 → 1.319; all 35
  decode cells improve), but low-q decode remains a gap.
- UltraHDR has no slower rows: every encode and decode point beats the Google
  C++ baseline by roughly 4.4–5.8× (encode) and 5.9–9.7× (decode).
- Caveats as §26/§28/§30: shared 12-vCPU host (absolute numbers move); only
  same-session interleaved pinned-core medians are evidence; large sizes use
  3–7 rounds; C++ baselines are directional (HDR format/transfer/decode
  defaults, JPEG conversion/upsampling internals); 4:2:2/4:4:0 decode-only;
  fixtures reused bit-identically from §28/§30 (q90 `real` rows use the §28
  reconstructed JPEG source; size × q sweeps use the lossless PNG).
- Public docs updated to match: root `README.md` (q90 table, honest mixed
  plain-JPEG note, base commit/§32), `docs/benchmarks.md` (all tables, sources,
  caveats), `bench/README.md`/`bench/METHODOLOGY.md`/`bench/matrix/README.md`/
  `docs/technical-notes.md` §30→§32 references.
