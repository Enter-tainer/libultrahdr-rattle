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

- Only RGBA8888 packed decode/encode and grayscale8 packed decode/encode plus
  the branch-`shimmore` additions (libjpeg header probe, planar YCbCr 4:4:4,
  ICC/COM markers—see addendum below) are wired.  True planar 4:2:0/4:2:2
  encode/decode, other YCbCr format codes (4:2:2, 4:4:0, 4:1:1, 4:1:0, 4:0:0),
  RGB888 encode/decode, stride/row-padding, and header-dependent output span
  selection from amendment 001 §3 are not implemented yet; the shim's status 4
  retry convention and raw-field validation are ready for them.
- `jpeg_parse` still uses the pure-C marker probe; `jpeg_probe_libjpeg` is the
  libjpeg-backed alternative for complete streams (see addendum).  `jpeg_parse`
  reports color_space as gray=1 / 3 for any 3-component stream and leaves
  `out_fmt=0`; libjpeg probe reports the libjpeg JCS value (1 gray, 2 RGB,
  3 YCbCr) and also leaves `out_fmt=0`.
- HEIF/AVIF (libheif, HEVC/AV1) remains TODO-extern from amendment 002.
- No differential test against the pinned libultrahdr/libjpeg build yet; no
  pixel-exact or `decode∘encode = identity` claim (lossy).  Codec correctness,
  C memory safety, ABI layout, loader/linker and the final executable remain
  trusted/test-level; proofs are MIR-only and conditional on the foreign axioms.
- Error detail strings are suppressed/unchecked; only status codes are mapped.

## Extended coverage addendum (branch `shimmore`, base `59c2c3d`)

Adds a libjpeg-backed header probe, planar YCbCr 4:4:4 encode/decode, and
ICC/COM marker write/read while keeping the pure-C marker probe.  `SPEC.md`,
`SPEC.lock.md`, amendments, specs and proofs are unchanged; the shim remains
the trusted foreign kernel behind `#[total]` axioms.

### New C exports (`shim/codec.c`)

- `uint32_t shim_jpeg_probe_libjpeg(const uint8_t *data, size_t len, ShimJpegHeaderInfo *info)`
  - `jpeg_create_decompress` / `jpeg_mem_src` / `jpeg_read_header(TRUE)`.
    Fills width/height/num_components, max and per-component sampling factors
    from `comp_info`, ceiling-scaled plane_width/plane_height,
    `color_space = jpeg_color_space` (libjpeg JCS: 1 gray, 2 RGB, 3 YCbCr),
    `out_fmt = 0`.  Restricts dims to 1..8192, components to {1,3}, sampling
    factors to 1..4 (else status 1).  Requires a complete stream through SOS:
    the tiny header-only SOF fixture without SOS is rejected (status 1) by
    libjpeg, while `shim_jpeg_parse` still accepts it.  Status 3 on null
    info/data or len < 2; status 1 on libjpeg/malformed/heap failure.  No
    density fields: `JpegHeaderInfo` layout is unchanged (76 bytes).
- `uint32_t shim_jpeg_encode_ycbcr444(const uint8_t *y, size_t y_len, const uint8_t *u, size_t u_len, const uint8_t *v, size_t v_len, uint32_t width, uint32_t height, uint32_t quality, uint8_t *out, size_t out_cap, size_t *out_len)`
  - Three full-resolution planar planes, each at least `width*height` bytes
    (else status 3).  `input_components=3`, `in_color_space=JCS_YCbCr`,
    `jpeg_set_defaults` + `jpeg_set_colorspace(JCS_YCbCr)`, then forces
    `comp_info[0..2].{h,v}_samp_factor = 1` for 4:4:4;
    `jpeg_set_quality(quality, TRUE)`, `dct_method=JDCT_ISLOW`.  Rows are
    interleaved into a per-call C-heap buffer before `jpeg_write_scanlines`;
    the buffer is freed on every path including longjmp.
- `uint32_t shim_jpeg_decode_ycbcr444(const uint8_t *data, size_t len, uint32_t *out_dims, uint8_t *y_out, size_t y_cap, uint8_t *u_out, size_t u_cap, uint8_t *v_out, size_t v_cap, uint32_t *out_written)`
  - Requires a 3-component source.  `out_color_space=JCS_YCbCr`;
    `jpeg_read_scanlines` into a C-heap row buffer, then deinterleaves into
    three full-resolution planes.  4:4:4 sources need no upsampling; 4:2:2 /
    4:2:0 / 4:4:0 sources are upsampled to full-resolution chroma by libjpeg
    (true 4:2:0 planar output via raw_data_out is not implemented).
    `out_dims = {width, height, 3, out_fmt=6}` (`24bppYCbCr444`).  Per-plane
    required bytes = `width*height`; if any plane cap is too small returns
    status 4 with `*out_written = required` and no plane write.  Status 0 on
    success with `*out_written = width*height`; 1 on non-3-component,
    malformed/libjpeg error or heap failure; 3 on null/short args.
- `uint32_t shim_jpeg_encode_rgba8888_meta(const uint8_t *rgba, size_t len, uint32_t width, uint32_t height, uint32_t quality, const uint8_t *icc, size_t icc_len, const uint8_t *com, size_t com_len, uint8_t *out, size_t out_cap, size_t *out_len)`
  - RGBA8888 encode with optional metadata markers written after
    `jpeg_start_compress` and before scanlines: non-empty `icc` via
    `jpeg_write_icc_profile` (APP2 ICC_PROFILE; libjpeg splits profiles above
    one marker's capacity), non-empty `com` via
    `jpeg_write_marker(JPEG_COM, ...)`.  COM payload capped at 65533 bytes and
    ICC payload at `UINT_MAX` (status 3).  Shares the internal
    `shim_encode_kernel` with RGBA/gray/YCbCr444 encoders; existing RGBA/gray
    encode outputs are unchanged.
- `uint32_t shim_jpeg_read_icc(const uint8_t *data, size_t len, uint8_t *icc_out, size_t icc_cap, uint32_t *icc_len)`
  - Saves APP2 markers via `jpeg_save_markers` before `jpeg_read_header`, then
    `jpeg_read_icc_profile` reassembles the profile into a malloc'd buffer
    tracked in the per-call context and freed before return.  Status 0 copies
    `*icc_len <= icc_cap`; status 4 with `*icc_len = required > icc_cap` and no
    output write; status 1 when no ICC profile/malformed/libjpeg failure;
    status 3 on null/short args.  `*icc_len` is zeroed on entry.
- `uint32_t shim_jpeg_read_com(const uint8_t *data, size_t len, uint8_t *com_out, size_t com_cap, uint32_t *com_len)`
  - Saves COM markers via `jpeg_save_markers(JPEG_COM)` before header parse;
    copies the first COM marker found in libjpeg's marker list (newest-first,
    so with multiple COM markers it returns the last one in the file; single
    COM is roundtripped).  Same status/zeroing semantics as ICC read.

### Rattle attachment and axioms

`src/codecshim.rt` adds six foreign axioms and matching `#[total]` wrappers:
`shim_jpeg_probe_libjpeg` / `jpeg_probe_libjpeg` (Option with the same
`jpegProbeDimsOk` postcondition as `jpeg_probe`; raw fields still validated by
`jpeg_header_ok`), `shim_jpeg_encode_ycbcr444` / `jpeg_encode_ycbcr444`,
`shim_jpeg_decode_ycbcr444` / `jpeg_decode_ycbcr444`,
`shim_jpeg_encode_rgba8888_meta` / `jpeg_encode_rgba_meta`,
`shim_jpeg_read_icc` / `jpeg_read_icc`, `shim_jpeg_read_com` / `jpeg_read_com`.
`jpeg_probe` over `shim_jpeg_parse` is kept unchanged.  Verdict now prints 12
shim foreign axioms (6 previous + 6 new) plus the two logic axioms
`Prim.Axiom.lem`/`Prim.Axiom.ac`; `//:uhdr` remains proved with the default
tactic.  Verdict axioms file: 12545 bytes.

### Verified results (`shimmore`)

- `bazel build //:uhdr //verify:codecshim_verify --jobs=1` — green; verdict
  lists the 12 foreign axioms including the struct layout reliance on
  `JpegHeaderInfo`/`JpegDecodeDims`.
- `bazel-bin/verify/codecshim_verify` — exits 0.  New runtime observations:
  - `jpeg_probe_libjpeg` matches `jpeg_parse` on the 8x8 RGBA fixture
    (8x8/3, max sampling 2x2, chroma planes 4x4, color_space=3, out_fmt=0),
    the gray fixture (8x8/1, 1x1 sampling, plane 8x8, color_space=1) and the
    8x8 YCbCr 4:4:4 fixture (8x8/3, 1x1 sampling, planes 8x8, color_space=3);
    the header-only fixture without SOS returns `None` from
    `jpeg_probe_libjpeg` while `jpeg_parse` returns dims 64x32/3.
  - 8x8 planar YCbCr 4:4:4 planes (`Y=16*(x+y)`, `U=140+2x`,
    `V=80+2y`) encode at q85 to 642 bytes (envelope ok, header probes agree
    8x8/3 with all sampling factors 1); decode returns status 0, dims
    8x8/3/out_fmt=6, written=64 with Y/U/V values inside the ±25-ish lossy
    windows and swapped-plane checks; encode capacity (8-byte cap) returns 4
    with needed > 8; decode with a 16-byte U plane returns 4 with required 64,
    out_fmt=6 and no writes to the other planes.
  - RGBA encode with 24-byte ICC and 5-byte COM ("hello") produces an
    envelope-valid JPEG that still probes as 8x8/3 and decodes to RGBA8888
    (status 0, out_fmt=3, written=256, alpha 255).  `jpeg_read_icc` returns
    exact 24 bytes, `jpeg_read_com` exact 5 bytes; 8-byte ICC cap and 2-byte
    COM cap return status 4 with required sizes 24 and 5; plain JPEG without
    markers returns status 1 with len 0 for both.
- Standalone ASan/UBSan C harness (gcc 13.3, `-fsanitize=address,undefined`,
  linking `libjpeg.so.8`, leak detection on) passed: probe/dims/YCbCr 4:4:4
  roundtrip and capacity/invalid/malformed paths; RGBA meta encode with a
  70000-byte ICC (split across two APP2 markers; encoded 70700 bytes) and
  COM, exact ICC/COM readback, short-capacity status 4, no-marker status 1,
  COM > 65533 status 3, with no leaks/UB.
- Honest scope notes: 4:2:0/4:2:2 planar encode (`raw_data_out`/raw DCT MCU
  layout) is deferred; `decode_ycbcr444` accepts any 3-component JPEG and
  returns full-res upsampled planes.  ICC/COM metadata encode is exposed only
  on RGBA8888 (the shared kernel would allow other formats).  COM encode
  writes a single marker (<=65533 bytes) and read returns one marker.  Density
  remains outside the fixed `JpegHeaderInfo` layout.  Codec correctness, C
  memory safety, layout/ABI and linkage remain trusted/test-level, proofs
  conditional on the foreign axioms.


## Planar raw_data_in/out + differential addendum (branch `shimplanar`, base `8decc5a`)

Adds true planar raw-data kernel paths and differential coverage under the
existing FFI boundary (`amendments/004-planar-yuv-raw.md`; `SPEC.md`/lock and
all existing specs/proofs untouched).

### New C / Rattle exports

- `shim_jpeg_encode_ycbcr420` (and `jpeg_encode_ycbcr420` wrapper): libjpeg
  `JCS_YCbCr`, `raw_data_in=TRUE`, luma 2x2 / chroma 1x1.  Input planes are padded
  MCU layout matching pure decoder planes: Y stride `align16(w)`, rows
  `align16(h)`, chroma stride `align8(ceil(w/2))`, rows `align8(ceil(h/2))`.
  C checks padded lengths before reading (short -> status 3); row pointer
  arrays live in the per-call heap context; status/capacity semantics match
  other encoders.
- `shim_jpeg_decode_ycbcr_planar` (and `jpeg_decode_ycbcr_planar` wrapper):
  libjpeg `JCS_YCbCr`, `raw_data_out=TRUE`, no upsampling.  Accepts 4:2:0/4:2:2/
  4:4:4 sources (component 0 max, 1/2 at 1x1) and reports `out_fmt` 1/7/6 plus
  a new `#[repr(C)] JpegPlanarDims` (52 bytes; C `ShimJpegPlanarDims` static
  asserts): width/height/components/out_fmt, per-plane stride/rows
  (`width_in_blocks*8`, `height_in_blocks*8`, the DCT-block region libjpeg
  actually writes) and per-plane byte counts.  Status 4 when any plane slice
  is shorter; dummy block rows beyond the image are not written into caller
  buffers (clamped row pointers for ignored dummy rows).
- Verdict now lists **14** shim foreign axioms (12 previous + these two) plus
  `Prim.Axiom.lem`/`Prim.Axiom.ac`; axioms file 15,549 bytes; `//:uhdr` green
  proved library.
- Pure `decode_color_jpeg_ycc` already provided planar padded output; no new
  pure parser ffns were needed for ICC/COM (existing `parse_app2_icc_at` /
  `parse_com_at` used by the differential driver).

### Differential results (`verify/planardiff`, unproved, exits 0)

96 colour cases + 4 ICC/COM fixtures: A420 and A444 pure-vs-shim planar decode
byte-exact 96/96 each (`diffbytes=0`); pure 4:2:0/4:4:4 encode streams planar
exact 96/96 each; `raw_data_in` 420 encode valid 96/96 with probe sampling 420
and re-decode exact 96/96 (max sample error 7; bytes equal to original RGBA
encode 8/96 due to lossy re-encode non-idempotence); libjpeg header probe vs
pure `parse_basic_jpeg` 484/484 and C marker probe vs libjpeg 196/196; metadata
4/4 ok with 24-byte ICC, 70,000-byte 2-chunk ICC, and COM (9/33 bytes) exact
readback plus status-4 capacity probes.  Details in
`notes/planar-diff-report.md`.


## Planar sampling / RGB888 / library ICC-COM addendum (branch `planar2`, base `dd498d7`)

Extends the same FFI boundary under `amendments/005-planar-sampling-rgb.md`
(`SPEC.md`/`SPEC.lock.md` unchanged; specs/proofs extended for the pure
library scan and planar ratio vocabulary).

### New C / Rattle exports and changes

- `shim_jpeg_decode_ycbcr_planar` now also accepts 4:4:0 (`out_fmt=8`),
  4:1:1 (`out_fmt=9`) and 4:1:0 (`out_fmt=10`) sources in addition to
  420/422/444; the Rattle axiom's out_fmt set is widened accordingly.
- `shim_jpeg_encode_ycbcr_samp` (+ `jpeg_encode_ycbcr_samp` wrapper): padded
  `raw_data_in` encode with luma sampling `(h,v) ∈ {(2,2),(2,1),(1,2),(4,1),
  (4,2)}`, chroma 1x1, and explicit per-plane row strides (allows stride
  padding beyond the padded width); C validates sampling/strides/lengths.
- `shim_jpeg_encode_gray_planar` (+ wrapper): padded `raw_data_in` 1-component
  gray400 plane encode (stride ≥ align8(w), rows align8(h)); 400 decode stays
  the existing `jpeg_decode_gray8` (`out_fmt=2`) path.
- `shim_jpeg_encode_rgb888` / `shim_jpeg_decode_rgb888` (+ `jpeg_encode_rgb`/
  `jpeg_decode_rgb` wrappers): packed 24bpp RGB888 (`JCS_RGB`) encode/decode;
  decode reports `JpegDecodeDims.out_fmt=11`.
- `shim_jpeg_read_com` now walks libjpeg's saved-marker list (oldest-first/file
  order) to the **last** `JPEG_COM` marker, correcting the amendment 004 note;
  multi-COM fixtures verify last-COM selection on both shim and pure paths.
- Pure library `jpegseg::scan_icc_com` (proved `#[total]`) replaces the
  driver's private marker scanner: APP2 ICC_PROFILE reassembly + last-COM scan
  with exact specs in `specs/JpegSeg.antt` and termination sizes in
  `proofs/Invariants.antt`.  `specs/JpegColorDec.antt` adds `yccRatioOk`
  (`{1..4}×{1..4}`); `decode_color_jpeg_ycc` widened accordingly for 411/410.

### Verified differential results (real run, exits 0)

96 colour cases: A420/A444 exact 96/96 each; new S422/S440/S411/S410 each
encode/pure/cmp/exact 96/96 with diff=0; stride-padded variant 96/96
byte-identical; RGB888 encode=RGBA-encode 96/96 and decode=RGBA/pure RGB
channels 96/96; gray400 padded encode 96/96, probe 96/96, pure vs shim gray
decode exact 96/96 (maxdiff 36), capacity/short probes 96/96.  Header parity
966/966 pure and 582/582 C-marker; metadata 4/4 (ICC 70 KiB 2 chunks exact);
multi-COM 2/2 exact (`last COM` selected).  `tolerance_bad=0`.

### Honest scope

Still not wired: unified amendment-001 `uhdr_jpeg_encode`/`uhdr_jpeg_decode`;
caller-selectable planar decode output strides; dedicated raw_data_out gray
padded plane API; exhaustive malformed ICC/COM permutation corpus.  All codec
parity remains pinned-build test-level; shim memory/ABI/linkage trust remains
unchanged (18 shim foreign axioms = 14 existing + 4 new).


## Unified entry, output strides, gray plane (branch `planar3`, base `55c00d7`)

`SPEC.md`/`SPEC.lock.md` unchanged; `amendments/006-unified-stride-gray.md`
records the three new shim contracts and same-verdict proof status (21 shim
foreign axioms + 2 logic axioms = 23 axiom lines).

- `shim_jpeg_encode(fmt,width,height,quality,y,u,v,icc,com,strides,out,out_len)`
  (+ `jpeg_encode` wrapper): unified dispatch for RGBA8888 (3), RGB888 (11),
  gray8/400 (2), YCbCr444 (6), and planar raw YCbCr 420/422/440/411/410
  (1/7/8/9/10); explicit per-format strides (0 = tight), optional ICC/COM,
  C validates fmt/stride/coverage with status 3.
- `shim_jpeg_decode(input,out_fmt,dims,y,u,v)` (+ `jpeg_decode` wrapper):
  unified packed RGBA8888/RGB888/gray8 and planar raw YCbCr decode into a
  `JpegPlanarDims` record; prefilled nonzero `y/u/v_stride` select padded
  output row strides (tight rows written, padding untouched), status 3 on
  invalid stride/fmt or planar sampling mismatch, status 4 on capacity short.
- `shim_jpeg_decode_ycbcr_planar` now honors prefilled `dims.y/u/v_stride` as
  requested output strides (0 = existing tight layout; below tight width
  returns status 3); `*_bytes = stride*rows`.
- `shim_jpeg_decode_gray_planar(input,dims,y)`: raw_data_out padded gray400
  plane decode for 1-component grayscale sources (`out_fmt=2`,
  `num_components=1`, stride align8(w) or requested larger, rows align8(h),
  u/v zero); 3-component source returns status 1.
- Existing per-format shim functions/wrappers preserved.  `verify/planardiff`
  extended: 960 unified encode checks, 864 unified decode checks, 576 planar
  strided decode checks, 96 padded gray plane checks (all/byte-exact with
  padding sentinel checks); driver exits 0, `tolerance_bad=0`.  Codec parity
  remains pinned-build test-level; C memory/ABI/linkage remain trusted.

## RGB888 sampling / raw-mode semantics addendum (branch `planar4`, base `4717a8b`)

`SPEC.md`/`SPEC.lock.md` unchanged; `amendments/007-rgb888-sampling-raw-semantics.md`
records the new contract and raw-mode semantics (22 shim foreign axioms + 2
logic axioms = 24 axiom lines).

- `shim_jpeg_encode_rgb888_samp` (+ `jpeg_encode_rgb_samp` wrapper): packed
  RGB888 `JCS_RGB` scanline encode with caller-selected luma sampling
  `(1,1)/(2,2)/(2,1)/(1,2)/(4,1)/(4,2)`, chroma 1x1, byte row stride
  (`0` = tight `3*width`), status `{0,1,3,4}`; C validates sampling/stride/
  slice coverage.  `(1,1)` matches libultrahdr's RGB888 gain-map sampling;
  existing `jpeg_encode_rgb` / unified fmt `11` stay default 4:2:0.
- Raw-mode investigation: libjpeg-turbo 2.1.5 accepts `JCS_RGB` tags with
  `raw_data_in`/`raw_data_out` but skips RGB<->YCbCr conversion, supplying
  native JPEG component planes; no literal RGB888 planar raw API is defined.
- `verify/planardiff` adds 576 RGB888 sampling streams (encode/stride/header,
  packed RGB/RGBA and pure decode, raw planar vs pure ycc exact for all six
  samplings, unified packed strided decode, status probes), and full padded
  gray region parity vs edge-clamped input (`pad_maxdiff=36`, `pad_bound=96`)
  with exhaustive pixel counts.  Driver exits 0, `tolerance_bad=0`; header
  parity totals 1542 pure / 1158 C.  `//bench:bench_dev` now declares
  `cc_deps = []` and builds.  Colordiff rerun remains exit 0 (refreshed stale
  summary: pure 444 vs libjpeg444 exact 96/96).

## Unified sampling selector / 3-component gray (branch `planar5`, base `01831f4`)

`SPEC.md`/`SPEC.lock.md` unchanged; `amendments/008-unified-sampling-selector-gray3.md`
records the additive contract changes.  No new foreign function, so 22 shim
foreign axioms + 2 logic axioms = 24 axiom lines in
`codecshim_verify.verdict.axioms`; `//:uhdr` stays a proved library.

- `shim_jpeg_encode(fmt,width,height,quality,h_samp,v_samp,y,u,v,icc,com,`
  `y_stride,u_stride,v_stride,out,out_len)` (+ `jpeg_encode` wrapper): optional
  luma sampling selector.  `(0,0)` keeps the amendment 006 defaults exactly;
  RGB888 (`11`) accepts `(1,1)/(2,2)/(2,1)/(1,2)/(4,1)/(4,2)` with chroma 1x1
  (byte-identical to `shim_jpeg_encode_rgb888_samp` incl. byte row stride);
  YCbCr444 (`6`) accepts only `(1,1)`; planar raw `1/7/8/9/10` accept the
  matching pair (mismatch status 3); RGBA/gray require `(0,0)`; partial/other
  pairs status 3.  Existing per-format shims/wrappers preserved.
- `shim_jpeg_decode_gray_planar`: extended to standard 3-component YCbCr
  sources by decoding `raw_data_out` with `JCS_YCbCr` and extracting the
  full-resolution luma component 0 as the padded gray plane
  (`out_fmt=2,num_components=1`), discarding chroma into freed per-call
  scratch.  Probe: libjpeg-turbo 2.1.5 raw_data_out with
  `out_color_space=JCS_GRAYSCALE` on 3-component YCbCr still emits all three
  native component planes (no conversion), while packed grayscale scanline
  decode equals luma (component 0) byte-exact; RGB-color-space / non-full-res
  luma / non-1x1 chroma / unsupported sampling / malformed sources remain
  status 1.  1-component gray behavior unchanged.
- `verify/planardiff`: 576 unified RGB selector checks and 576 strided plus
  576 unified planar selector checks (`bad3=1056`, `cap4=96`, `short3=96`);
  576 3-component padded gray checks (`real_exact=576 pad_exact=576
  pad_maxdiff=36 pad_bound=576`, stride/bad3/cap4 576 each); unified packed
  gray on 3-component stream adds one decode per case.  Driver exits 0,
  `tolerance_bad=0`; summary refreshed.  `//:uhdr`, `codecshim_verify`,
  `planardiff`, `colordiff`, `//bench:bench_dev` build green.  Codec parity
  remains pinned-build differential evidence; no pixel-identity theorem.
