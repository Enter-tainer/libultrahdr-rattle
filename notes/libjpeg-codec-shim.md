# Real libjpeg shim appendix (codec FFI boundary)

Date: 2026-12-20, branch `libjpegshim`, base HEAD `f4e3036`.
This is an appendix to `notes/codec-shim-prototype.md` and amendment 001; it
records what changed when the placeholder JPEG probe was extended with the real
libjpeg decode/encode kernel.  `SPEC.md`, `SPEC.lock.md`, and amendments are
unchanged.

## Header / runtime provenance (no system apt install)

- Host runtime: `libjpeg.so.8.2.2` (`/usr/lib/x86_64-linux-gnu/libjpeg.so.8`);
  package `libjpeg-turbo8` `2.1.5-2ubuntu2` (source `libjpeg-turbo`),
  `JPEG_LIB_VERSION 80`, `BITS_IN_JSAMPLE 8`, `WITH_SIMD 1`.
- Headers acquired locally with
  `apt-get download libjpeg-turbo8-dev` (deb 2.1.5-2ubuntu2, SHA-256
  `839aec481a9f365c5f1a9e444975f4cc9e944843ff54a849b18161f5be9a963d`) and
  `dpkg-deb -x` into a scratch directory.  Only the four public headers are
  vendored at `third_party/jpeg/include/` (`jpeglib.h`, `jmorecfg.h`,
  `jerror.h`, `jconfig.h`), plus `third_party/jpeg/LICENSE.ijg` (the upstream
  IJG `README.ijg` terms) and `third_party/jpeg/README.md` with exact hashes.
  No libjpeg binary or static archive is committed.
- `jconfig.h` has `MEM_SRCDST_SUPPORTED` undefined, but `jpeg_mem_src` is
  visible because `JPEG_LIB_VERSION >= 80`; `JCS_EXT_RGBA` is available because
  `JCS_ALPHA_EXTENSIONS = 1`.  We do not use `jpeg_mem_dest` (its self-grown
  buffer is only revealed to the caller at term_destination, risking a leaked
  or stale pointer on longjmp error paths); the encoder uses a small custom
  `jpeg_destination_mgr` whose growable C-heap buffer is tracked in the per-call
  context and freed on every path.
- `shim/BUILD.bazel` depends on `//third_party/jpeg:jpeg_headers` (`-isystem`
  include path) and links the versioned runtime soname with
  `-L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8`.

## C shim additions (`shim/codec.c`)

Existing probe (`shim_jpeg_soi_ok`, `shim_jpeg_parse`) is unchanged: the marker
parser still handles the tiny header-only fixture used by the driver.

New exports (ABI matches `src/codecshim.rt`):

- `uint32_t shim_jpeg_decode_rgba8888(const uint8_t *data, size_t len, uint32_t *out_dims, uint8_t *out_buf, size_t out_cap, uint32_t *out_written)`
  - `out_dims` points to four u32 words `{width, height, num_components,
    out_fmt}` (Rattle `#[repr(C)] JpegDecodeDims`); `out_fmt = 3` is
    `uhdr_img_fmt_t RGBA8888`.  Zeroed on entry, filled after header parse.
  - libjpeg decode: `jpeg_create_decompress` / `jpeg_mem_src` /
    `jpeg_read_header(TRUE)` / `out_color_space = JCS_EXT_RGBA` /
    `dct_method = JDCT_ISLOW` / `do_fancy_upsampling = TRUE` /
    `jpeg_start_decompress` / `jpeg_read_scanlines` directly into caller rows /
    `jpeg_finish_decompress`.  Grayscale (1 component) replicates RGB with
    alpha 255; YCbCr is converted to RGB by libjpeg.
  - Validates width/height in 1..8192 and components in {1,3}; required bytes
    = `4*w*h` in u64.  If `out_cap` is too small: status 4, `out_written` =
    required bytes, dims filled, no writes.  Success: status 0, `out_written`
    = bytes written ≤ cap.  Malformed JPEG/libjpeg error/C heap failure: 1.
    Null/short input: 3.  Nothing is written outside `out_buf[0..out_cap)`.
  - Per-call heap context holds `jpeg_decompress_struct` + custom error manager
    (`jmp_buf` in the same heap context, `error_exit` calls `longjmp` only
    within the shim frame; output/emit message callbacks silenced; never exits).
    `jpeg_destroy_decompress` + `free` on every path.

- `uint32_t shim_jpeg_encode_rgba8888(const uint8_t *rgba, size_t len, uint32_t width, uint32_t height, uint32_t quality, uint8_t *out, size_t out_cap, size_t *out_len)`
  - Requires dims 1..8192, quality ≤ 100, `len ≥ 4*w*h` (else 3).  Encodes as
    `in_color_space = JCS_EXT_RGBA`, `input_components = 4`,
    `jpeg_set_defaults`, `jpeg_set_quality(quality, TRUE)`, `dct_method =
    JDCT_ISLOW`, `jpeg_write_scanlines`; alpha is ignored by libjpeg.
    Default libjpeg sampling for 3-component output is 4:2:0 (sampling factors
    2x2/1x1/1x1); no ICC/COM markers are emitted.
  - Custom destination manager grows a C-heap buffer starting at 8192 bytes;
    on finish `out_len` receives actual size.  If `out_cap < size`: status 4,
    `out_len` = required capacity > cap, nothing copied.  Success: status 0,
    `4 ≤ out_len ≤ out_cap`, first `out_len` bytes copied to `out`.  Libjpeg
    error / heap failure: 1 with `out_len = 0`.  All C heap freed before return.
  - Destination buffer ownership was verified under ASan/UBSan in a standalone
    harness (including capacity errors and malformed input: clean exit, no
    leaks).

## Rattle attachment

- `src/codeciface.rt`: added `#[repr(C)] pub struct JpegDecodeDims { width,
  height, num_components, out_fmt }` (16 bytes, C `_Static_assert`s advisory).
- `src/codecshim.rt`: extended `unsafe extern "C"` with the two new `#[total]`
  `safe fn` imports (contracts: status sets, slice-length/shape, capacity and
  dims relations) and added total `#[total]` wrappers `jpeg_decode_rgba` and
  `jpeg_encode_rgba` carrying the same clauses.  Proofs discharged directly by
  the default `auto` tactic; `//:uhdr` remains a proved library.
- Existing `specs/CodecShim.antt` / `proofs/CodecShim.antt` are unchanged; their
  status predicates remain valid (4 is already `kShimMemError`).  No new logic
  axioms were added.

## Grayscale addendum (branch `shimgray`, base `bbf01b4`)

Gain maps are frequently 1-channel, so the shim now also exposes grayscale
encode/decode with the same memory-only contract and status codes:

- `uint32_t shim_jpeg_encode_gray8(const uint8_t *gray, size_t len, uint32_t width, uint32_t height, uint32_t quality, uint8_t *out, size_t out_cap, size_t *out_len)`
  - Input is packed 1 byte/pixel (`len ≥ width*height`, dims 1..8192, quality
    ≤ 100, else status 3).  `in_color_space = JCS_GRAYSCALE`,
    `input_components = 1`, `jpeg_set_defaults` +
    `jpeg_set_colorspace(JCS_GRAYSCALE)` + `jpeg_set_quality(quality, TRUE)`,
    `dct_method = JDCT_ISLOW`; default destination manager and cleanup shared
    with the RGBA encoder.  Output is a 1-component grayscale baseline JPEG;
    status 0/4/1/3 semantics and `out_len` identical to the RGBA encoder.
- `uint32_t shim_jpeg_decode_gray8(const uint8_t *data, size_t len, uint32_t *out_dims, uint8_t *out_buf, size_t out_cap, uint32_t *out_written)`
  - `out_color_space = JCS_GRAYSCALE`; 1-component sources stay 1 byte/pixel,
    3-component sources are converted to gray by libjpeg.  `out_dims` is
    `{width, height, source num_components (1 or 3), out_fmt=2}` where 2 is
    `uhdr_img_fmt_t 8bppYCbCr400`; required bytes are `width*height`.  Status
    0/4/1/3 and cleanup semantics identical to the RGBA decoder.
- `shim_jpeg_parse` already handled 1-component SOFs: it reports
  `num_components=1`, `color_space=1`, unit sampling factors and 8x8 plane
  dims for the encoded gray gradient.

Rattle (`src/codecshim.rt`) adds the two foreign axioms
`uhdr::codecshim::shim_jpeg_decode_gray8` (status ∈ {0,1,3,4}, requires
`len ≥ 2`; on 0 `written ≤ out.len`, dims valid and `out_fmt=2`; on 4
`written > out.len`, `out_fmt=2`) and
`uhdr::codecshim::shim_jpeg_encode_gray8` (status ∈ {0,1,3,4}; requires dims
1..8192, quality ≤ 100 and `width*height ≤ gray.len`; on 0
`4 ≤ out_len ≤ out.len`; on 4 `out.len < out_len`) plus the wrappers
`jpeg_decode_gray` and `jpeg_encode_gray` with matching contracts.  Proofs
discharge via the default tactic; `//:uhdr` stays proved.  No new logic axioms
beyond `Prim.Axiom.lem`/`Prim.Axiom.ac` were added.

## Verified commands / results

- `bazel build //verify:codecshim_verify --jobs=1` — green; verdict printed
  six foreign axioms (`shim_jpeg_soi_ok`, `shim_jpeg_parse`,
  `shim_jpeg_decode_rgba8888`, `shim_jpeg_encode_rgba8888`,
  `shim_jpeg_decode_gray8`, `shim_jpeg_encode_gray8`) plus `repr(C)` reliance
  on `JpegHeaderInfo`/`JpegDecodeDims` and the existing
  `Prim.Axiom.lem`/`Prim.Axiom.ac`; `codecshim_verify.verdict.axioms` written
  (6352 bytes).
- `bazel-bin/verify/codecshim_verify` — exits 0.  Runtime observations:
  existing 64x32 header fixture passes; 8x8 RGBA gradient encodes via libjpeg
  (655 bytes at q85, SOI/EOI envelope ok) and probes as 8x8/3 components;
  capacity probe with an 8-byte destination returns status 4 with needed=655;
  decode back returns status 0, dims 8x8/3/out_fmt=3, written=256, alpha 255,
  corner/centre RGB within the ±40 lossy window; decode capacity probe with 16
  bytes returns status 4 with written=256; 8x8 synthetic gray gradient
  (value=16*(x+y)) encodes as a 1-component JPEG (status 0, probe
  8x8/1/color_space=1/envelope ok; 8-byte encode capacity probe status 4) and
  decodes back with status 0, dims 8x8/1/out_fmt=2, written=64, decoded
  corners/centre within lossy bounds (0 ≤ 40, 90..170, 224 ≥ 180); 16-byte
  gray decode capacity probe returns status 4 with out_fmt=2 and written=64;
  the 3-component RGBA JPEG decoded to gray reports source components=3,
  out_fmt=2, written=64 with converted luminance (black ≤ 60, white ≥ 150).
- `bazel build //:uhdr --jobs=1` — green.
- Standalone C harness under gcc 13.3 with `-fsanitize=address,undefined`
  linking `libjpeg.so.8` passed encode/decode/capacity/malformed cases and a
  1-channel grayscale decode (dims components=1, RGBA replicated, alpha 255)
  with no leaks/UB.  The gray addendum harness passed gray encode/decode
  roundtrip (341 bytes at q85, 8x8 gray), both capacity-too-small status 4
  paths, malformed input status 1 and 3-component→gray conversion with clean
  ASan/UBSan.

## Remaining / limits (honest scope)

- Only RGBA8888 packed decode/encode and grayscale8 packed decode/encode are
  wired.  Planar YCbCr/gray decode modes (including the encoder's raw planar
  YUV input support), YCbCr/format-code encode (4:4:4, 4:2:2, 4:4:0, 4:1:1,
  4:1:0, 4:0:0, RGB888), ICC APP2/COM gain-map markers, arbitrary
  stride/row-padding, and header-dependent output span selection from
  amendment 001 §3 are not implemented yet; the shim's status 4 retry
  convention and raw-field validation are ready for them.
- `jpeg_parse` still uses the pure-C marker probe rather than libjpeg header
  parsing; it reports color_space as gray=1 / 3 for any 3-component stream and
  leaves `out_fmt=0` (decode fills `out_fmt=3` for RGBA or `2` for gray).
  Replace once header marker
  extraction (APPn/EXIF/ICC) is wired.
- HEIF/AVIF (libheif, HEVC/AV1) remains TODO-extern from amendment 002.
- No differential test against the pinned libultrahdr/libjpeg build yet; no
  pixel-exact or `decode∘encode = identity` claim (lossy).  Codec correctness,
  C memory safety, ABI layout, loader/linker and the final executable remain
  trusted/test-level; proofs are MIR-only and conditional on the foreign axioms.
- Error detail strings are suppressed/unchecked; only status codes are mapped.
