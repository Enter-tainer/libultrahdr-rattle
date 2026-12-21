# Amendment 007 — RGB888 sampling/stride entry and raw-pipeline semantics

Status: accepted 2026-12-21. `SPEC.md` and `SPEC.lock.md` are unchanged
(hashes below remain valid); this file extends the codec FFI boundary defined
by amendments 001/005/006 with one additional packed-RGB888 shim contract and
records the libjpeg `raw_data_in`/`raw_data_out` color-space semantics that
preclude a literal RGB888 planar raw API. All codec payload parity remains
pinned-build differential-test evidence, not a new Rattle theorem.

## Lock metadata

| field | value |
|---|---|
| amendment | 007 |
| date | 2026-12-21T05:38:17Z |
| base spec | `SPEC.md` v1 (locked), sha256 `8afef01d48a072482accb5532e16730e958c8e0b1319828fe391082f3a9657e` |
| base lock | `SPEC.lock.md` sha256 `99d06523fd31bf7f1b1963a597a3947a55ae77345974737a6d4ade411c9312c2` |
| locked source | google/libultrahdr @ `e9d95e2` |
| authored on | branch `planar4`, base HEAD `4717a8b` |
| base files modified | **none** (`SPEC.md`, `SPEC.lock.md` byte-identical to lock) |
| status | additive qualification of amendments 005/006 for RGB888 luma sampling selection, row stride, and raw-mode color-space behaviour |

## Raw pipeline semantics (no RGB888 planar raw API)

Investigated libjpeg-turbo 2.1.5 (`libjpeg.so.8`) behavior for
`raw_data_in = TRUE` and `raw_data_out = TRUE` with RGB color-space tags:

- With `in_color_space = JCS_RGB`, `jpeg_set_colorspace(JCS_YCbCr)`,
  `raw_data_in = TRUE`, libjpeg accepts `jpeg_start_compress` /
  `jpeg_write_raw_data` for 2x2/2x1/1x1 sampling, but performs **no**
  RGB→YCbCr conversion and no downsampling. Feeding planar Y/Cb/Cr component
  planes produces the exact same JPEG bytes as a scanline `JCS_RGB` encode of
  the corresponding RGB image; feeding planar R/G/B planes produces different
  bytes (the planes are consumed as native JPEG component planes).
- With `out_color_space = JCS_RGB`, `raw_data_out = TRUE` on a YCbCr source,
  libjpeg accepts `jpeg_start_decompress` / `jpeg_read_raw_data` but performs
  **no** chroma upsampling and **no** YCbCr→RGB conversion: the delivered
  planes are the native JPEG Y/Cb/Cr component planes (identical to a
  `JCS_YCbCr` raw decode), not RGB planes.
- `libultrahdr`'s planar raw path itself sets
  `cinfo.out_color_space = cinfo.jpeg_color_space` for `raw_data_out`
  (`lib/src/jpegdecoderhelper.cpp:447-448`); its planar `raw_data_in` encoders
  set `in_color_space = JCS_YCbCr` and `raw_data_in = TRUE`
  (`lib/src/jpegencoderhelper.cpp:180-197`). Its 24bppRGB888 gain-map path is
  instead packed scanline `JCS_RGB` with 1x1 sampling factors
  (`jpegencoderhelper.cpp:41-42,165-215`).

Consequently a literal "RGB888 subsampled planar raw" API is not provided by
libjpeg and is not added. Planar raw APIs carry JPEG-native component planes
(YCbCr or gray): `shim_jpeg_encode_ycbcr_samp` / unified fmt `1/7/8/9/10`,
`shim_jpeg_encode_gray_planar`, `shim_jpeg_decode_ycbcr_planar` /
`shim_jpeg_decode_gray_planar`. RGB888 sampled JPEG streams are produced and
consumed through the packed RGB888 scanline paths below.

## Declared extension to amendments 005/006

1. `shim_jpeg_encode_rgb888_samp(rgb,len,width,height,quality,` `h_samp,`
   `v_samp,stride,out,out_cap,out_len)`
   — packed 24bpp RGB888 rows (3 bytes/pixel, `JCS_RGB` **scanline** input,
   not `raw_data_in`), with caller-selected luma sampling pair
   `(h_samp,v_samp) ∈ {(1,1),(2,2),(2,1),(1,2),(4,1),(4,2)}` and chroma 1x1.
   libjpeg performs the RGB→YCbCr conversion and chroma downsampling.
   `stride` is the RGB row stride in **bytes**: `0` selects tight `3*width`,
   otherwise it must be `>= 3*width`; the input slice must cover
   `height*stride` bytes. Status semantics match `shim_jpeg_encode_rgb888`
   (`{0,1,3,4}`): on `0` `4 ≤ out_len ≤ |out|`; on `4` `out_len` is required
   capacity `> |out|`; status `3` on invalid dims/quality/sampling/stride or
   short input; status `1` on libjpeg/internal error.  Existing
   `shim_jpeg_encode_rgb888` (packed tight rows, libjpeg default 4:2:0) and
   unified `shim_jpeg_encode` fmt `11` (packed RGB888 rows with optional
   stride, default 4:2:0) are preserved unchanged so prior contracts and
   differential expectations remain valid; `(1,1)` via the new entry matches
   libultrahdr's 4:4:4 RGB888 gain-map sampling.
2. RGB888 decode coverage clarification (no signature change): packed
   `shim_jpeg_decode_rgb888` / `shim_jpeg_decode` out_fmt `11` accept every
   source sampling handled by libjpeg (420/422/440/444/411/410) via libjpeg
   upsampling and color conversion; unified decode honors prefilled caller
   `y_stride` for packed RGB rows.

## Boundary / proof statement

- One new `#[total]` function is added to the existing `unsafe extern "C"`
  block in `src/codecshim.rt` with proved `#[total]` wrapper
  `jpeg_encode_rgb_samp`.  The verdict now lists **22** shim foreign axioms
  (21 previous + this one) plus the two existing logic axioms
  (`Prim.Axiom.ac`, `Prim.Axiom.lem`), total 24 axiom lines.  `//:uhdr`
  remains a proved `rattle_library`; existing per-format shims/wrappers are
  preserved.
- C memory ownership/error-frame rules and `#[repr(C)]` layout remain trusted
  assumptions with advisory C `_Static_assert`s.  C-side sampling/stride/slice
  validation and libjpeg behavior are part of the trusted shim contract.
- `verify/planardiff` expands to 576 RGB888 sampling streams (96 colour
  cases × six sampling pairs): encode/stride byte identity, probe sampling and
  pure/C header parity, packed RGB decode vs RGBA decode, pure packed RGB
  decode parity for ratios supported by the pure decoder
  (420/422/440/444; 411/410 recorded as pure-unsupported), raw planar decode
  vs pure ycc plane parity for all six samplings, unified packed RGB strided
  decode with sentinel padding, and capacity/short/invalid sampling+stride
  status probes (576/1152).  Padded gray decode additionally checks the full
  padded plane region (real + dummy block rows/columns) against the
  edge-clamped input plane and reports exhaustive real/padded pixel counts.
  These remain pinned-build differential-test facts only; codec pixel/byte
  parity, C memory safety, ABI layout, linkage and the final executable are
  not theorem-level.  No `decode ∘ encode = identity` or pixel-exact lossy
  claim is introduced.
