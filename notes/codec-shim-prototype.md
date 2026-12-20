# Minimal codec FFI shim prototype (amendment 001/002)

Date: 2026-12-20, branch `codecshim`, base HEAD `8e9c70a`.

## Environment check

- C compiler: `gcc 13.3.0` (/usr/bin/gcc, /usr/bin/cc) available.
- libjpeg: runtime shared objects present (`libjpeg.so.62`, `libjpeg.so.8`), but
  **no** `/usr/include/jpeglib.h`, no `libjpeg-dev` package, and no unversioned
  `libjpeg.so` link. A vendored `jpeglib.h` exists only inside an unrelated
  `libultrahdr-rs` build artifact tree, so this prototype does not depend on it.
  libjpeg `jpeg_CreateDecompress`/read_header/decode/encode wiring is pending.
- Workaround chosen (per task fallback): pure-C bounded JPEG marker/SOF header
  probe in `shim/codec.c`; the experiment target is the Rattle `cc_deps` /
  `extern "C"` / verdict-axiom plumbing.

## What is in the worktree

- `shim/codec.c` + `shim/BUILD.bazel`: `cc_library` `//shim:codec_shim`.
  Exports `shim_jpeg_soi_ok(const u8*, usize) -> u32` (1/0) and
  `shim_jpeg_parse(const u8*, usize, JpegHeaderInfo*) -> u32` (0 ok / 1 codec
  error / 3 invalid param). Pure C, no allocation/globals/exit; walks JPEG
  marker segments and reads the first SOF (dims, components, sampling factors,
  ceiling-scaled plane sizes, raw libjpeg color_space). C `_Static_assert`s pin
  the 76-byte `JpegHeaderInfo` layout. No libjpeg calls yet; no encode function.
- `src/codecshim.rt`: `unsafe extern "C"` declarations for the two shim
  functions, plus proved wrappers `jpeg_soi_ok`, `jpeg_parse`
  (`requires 2 ≤ length input.now`), `jpeg_probe` (returns `Some(info)` only
  after `jpeg_header_ok` + scalar dims validation) and `jpeg_probe_dims_ok`.
- `specs/CodecShim.antt` + `proofs/CodecShim.antt`: status/SOI/dims predicates
  and `refl` vectors including the 23-byte SOF0 fixture fields.
- `verify/`: separate verified `rattle_binary` (`cc_deps = []`, `logic = "//:logic"`,
  `axioms = ["Prim.Axiom.lem", "Prim.Axiom.ac", "uhdr::codecshim::*"]`) whose
  `codecshim_verify.verdict.axioms` lists the shim contracts and `repr(C)`
  reliance. Its runtime exit 0 checks the fixture dims (64x32, 3 comps, 4:2:0
  plane sizes), non-SOI 2-byte error 1, and SOI 1/0.
- `BUILD.bazel`: `//:uhdr` gains `cc_deps = ["//shim:codec_shim"]`; `logic` target
  made public for the verifier. `MODULE.bazel` adds `rules_cc 0.2.18`.

## Foreign axioms introduced (exact printed clauses)

- `uhdr::codecshim::shim_jpeg_soi_ok`: `#[total]`, `ensures { result ≡ 0 ⊎ result ≡ 1 }`.
- `uhdr::codecshim::shim_jpeg_parse`: `#[total]`,
  `requires { 2 ≤ length input.now }`,
  `ensures { result ≡ 0 ⊎ result ≡ 1 ⊎ result ≡ 3 }`.
  Raw `JpegHeaderInfo` fields are trusted outputs; Rattle proves
  `jpeg_header_ok`/`jpegHeaderOk` validation over them. Verdict prints reliance
  on `#[repr(C)] struct uhdr::codeciface::JpegHeaderInfo {...}`.
- Existing logic axioms `Prim.Axiom.lem`, `Prim.Axiom.ac` remain unchanged.

## Verified commands

- `bazel build //:uhdr --jobs=1` — green (proved library, conditional theorem
  on the two foreign contracts); full theorem/typing took ~210 s incremental.
- `bazel build //verify:codecshim_verify --jobs=1` — green, verdict includes
  both foreign axioms + `repr(C)` reliance + logic axioms.
- `bazel-bin/verify/codecshim_verify` — runtime exit 0 (hosted check of the C
  shim; observation, not proof claim).

## Remaining / limits

- Replace the pure-C SOF probe with libjpeg header parse (+ decode/encode) once
  dev headers/libjpeg build are pinned; keep the same ABI/status/struct shape.
- No JPEG encode-to-RGBA8888 or HEIF/AVIF shim functions yet; amendment 002
  HEIF/AVIF externs remain TODO-extern in `codeciface` plan.
- C shim layout asserts are advisory; `#[repr(C)]` layout, C memory safety,
  libc/linker, and pixel/codec correctness stay trusted (conditional verdict,
  MIR only). No `decode ∘ encode = identity` or differential tests yet.
