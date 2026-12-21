# Amendment 006 — Unified JPEG entry, selectable planar decode strides, padded gray400 plane

Status: accepted 2026-12-21. `SPEC.md` and `SPEC.lock.md` are unchanged
(hashes below remain valid); this file extends the codec FFI boundary defined
by amendments 001/004/005 with three additional shim contracts and the
caller-selectable output strides on planar raw decode. All codec payload parity
remains pinned-build differential-test evidence, not a new Rattle theorem.

## Lock metadata

| field | value |
|---|---|
| amendment | 006 |
| date | 2026-12-21T03:01:37Z |
| base spec | `SPEC.md` v1 (locked), sha256 `8afef01d48a072482accb5532e16730e958c8e0b1319828fe391082f3a9657e` |
| base lock | `SPEC.lock.md` sha256 `99d06523fd31bf7f1b1963a597a3947a55ae77345974737a6d4ade411c9312c2` |
| locked source | google/libultrahdr @ `e9d95e2` |
| authored on | branch `planar3`, base HEAD `55c00d7` |
| base files modified | **none** (`SPEC.md`, `SPEC.lock.md` byte-identical to lock; existing specs/proofs unchanged) |
| status | additive qualification of amendments 001/004/005 for unified dispatch, selectable decode strides, and padded raw gray400 decode |

## Declared extensions to amendments 001/004/005 §3

1. `shim_jpeg_encode(fmt,width,height,quality,y,u,v,icc,com,` `y_stride,`
   `u_stride,v_stride,out,out_len)`
   — one unified encoder entry preserving every existing per-format shim
   function.  `fmt` uses raw `uhdr_img_fmt_t` codes:
   `3` = 32bppRGBA8888 packed rows in `y` (row stride `y_stride >= 4*width`),
   `11` = 24bppRGB888 packed rows in `y` (`>= 3*width`),
   `2` = 8bppYCbCr400 grayscale rows in `y` (`>= width`; padded gray planes
   with larger stride are accepted and only real rows are read),
   `6` = 24bppYCbCr444 full-resolution `y/u/v` planes (`stride >= width`),
   `1/7/8/9/10` = planar YCbCr `raw_data_in` with luma sampling
   `(2,2)/(2,1)/(1,2)/(4,1)/(4,2)`, chroma `1x1`, padded plane geometry as
   `shim_jpeg_encode_ycbcr_samp` (requested stride `>=` padded width).  A
   requested stride of `0` selects that format's tight row stride.  `u/v` are
   ignored for packed formats.  Non-empty `icc`/`com` attach APP2 ICC_PROFILE
   / last-JPEG_COM as in `shim_jpeg_encode_rgba8888_meta`.  Status set
   `{0,1,3,4}`; on `0` `4 ≤ out_len <= |out|`; on `4` `out_len` is required
   capacity `> |out|`; status `3` on invalid fmt/dims/quality/stride/slice
   coverage/null args (C validates all slice coverage).
2. `shim_jpeg_decode(input,out_fmt,dims,y,u,v)`
   — one unified decoder entry preserving every existing per-format shim
   function.  `out_fmt` selects packed RGBA8888 (`3`), RGB888 (`11`), gray8
   (`2`), or raw planar YCbCr (`1/6/7/8/9/10`, requiring the source sampling
   to match that code; mismatch returns `3` before writing).  `dims` is a
   `JpegPlanarDims` record: width/height/num_components/out_fmt are filled,
   packed outputs fill only `y_stride/y_rows/y_bytes` (`u/v` stay 0), planar
   outputs fill all three planes.  Prefilled nonzero `y/u/v_stride` are
   caller-requested output row strides (0 = tight; packed `>=` row bytes,
   planar `>=` libjpeg's tight `width_in_blocks*8`); tight rows are written
   and inter-row padding bytes are left untouched.  Status set `{0,1,3,4}`;
   on `0` all `*_bytes <=` the corresponding passed slice lengths; on `4` at
   least one slice is shorter than its `*_bytes` with dims filled; `3` invalid
   out_fmt/stride/args or planar mismatch; `1` codec error.
3. `shim_jpeg_decode_gray_planar(input,dims,y)`
   — raw_data_out padded gray400 plane decode for 1-component grayscale
   sources (`JCS_GRAYSCALE`, `raw_data_out=TRUE`, 1x1).  Produces
   `out_fmt=2`, `num_components=1`, tight stride `align8(width)` (or prefilled
   nonzero `dims->y_stride >= align8(width)`), rows `align8(height)`,
   `y_bytes = stride*rows`, `u/v` fields zero; tight rows written and stride
   padding left untouched.  3-component sources return `1` (no colour
   conversion under raw_data_out).  Statuses `{0,1,3,4}`; on `0`
   `y_bytes <= |y|`; on `4` `|y| < y_bytes` with dims filled; `3` invalid
   stride/args; `1` malformed/unsupported source.

## Caller-selectable planar decode strides

`shim_jpeg_decode_ycbcr_planar` keeps its signature and tight-layout behavior
when `dims->y_stride/u_stride/v_stride` are 0, and now reads prefilled nonzero
values as caller-requested output row strides.  A requested stride below
libjpeg's tight DCT-block row width (`comp_info[i].width_in_blocks*8`) returns
status `3` (`SHIM_INVALID_PARAM`) before writing.  Rows stay
`comp_info[i].height_in_blocks*8`; `dims.*_bytes = chosen_stride * rows`;
capacity status `4` checks each chosen plane span; on success each tight row
is written at `row_index * chosen_stride` leaving padding bytes untouched.
The Rattle-side `jpeg_decode_ycbcr_planar` wrapper contract is unchanged
(status set already `{0,1,3,4}`), and `JpegPlanarDims` documentation in
`src/codeciface.rt` records the input/output stride convention and packed
unified-dim layout.  The same convention applies to `shim_jpeg_decode` and
`shim_jpeg_decode_gray_planar`.

## Boundary / proof statement

- Three new `#[total]` functions are added to the existing `unsafe extern "C"`
  block in `src/codecshim.rt` with proved `#[total]` wrappers `jpeg_encode`,
  `jpeg_decode`, and `jpeg_decode_gray_planar`.  The verdict now lists **21**
  shim foreign axioms (18 previous + these 3) plus the two existing logic
  axioms (`Prim.Axiom.ac`, `Prim.Axiom.lem`), total 23 axiom lines.
  `//:uhdr` remains a proved `rattle_library`; existing per-format shims and
  wrappers are preserved.
- C memory ownership/error-frame rules and `#[repr(C)]` layout
  (`JpegHeaderInfo`, `JpegDecodeDims`, `JpegPlanarDims`) remain trusted
  assumptions with advisory C `_Static_assert`s.  All Rattle-side validation,
  geometry, capacity/status handling, and wrapper totality are conditional on
  the listed foreign axioms; C-side stride/slice validation is part of the
  trusted shim contract.
- The expanded unproved `verify/planardiff` driver (`proved = False`) exercises
  unified encode/decode across RGBA8888/RGB888/gray8/4:4:4/4:2:0/4:2:2/4:4:0/
  4:1:1/4:1:0, strided packed/planar encode and decode with sentinel-checked
  padding, too-small-stride status 3, capacity status 4, planar target/source
  mismatch status 3, padded gray400 raw plane decode (tight + strided, real
  region exact vs packed gray decode, 3-component rejection status 1), and
  unified metadata (ICC/COM) encode byte equality.  These remain pinned-build
  differential-test facts only; codec pixel/byte parity, C memory safety, ABI
  layout, linkage and the final executable are not theorem-level.  No
  `decode ∘ encode = identity` or pixel-exact lossy claim is introduced.
