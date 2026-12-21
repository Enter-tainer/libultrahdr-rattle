# Amendment 005 — planar sampling, RGB888, stride and ICC/COM library entry

Status: accepted 2026-12-21. `SPEC.md` and `SPEC.lock.md` are unchanged
(hashes below remain valid); this file only extends the codec FFI boundary
defined by amendments 001/004 with four additional shim contracts, records
the corrected COM readback selection, and records the new pure-Rattle
library entry for ICC/COM scanning. All codec payload parity remains
test-level evidence, not a new Rattle theorem.

## Lock metadata

| field | value |
|---|---|
| amendment | 005 |
| date | 2026-12-21T01:32:13Z |
| base spec | `SPEC.md` v1 (locked), sha256 `8afef01d48a072482accb5532e16730e958c8e0b1319828fe391082f3a9657e` |
| base lock | `SPEC.lock.md` sha256 `99d06523fd31bf7f1b1963a597a3947a55ae77345974737a6d4ade411c9312c2` |
| locked source | google/libultrahdr @ `e9d95e2` |
| authored on | branch `planar2`, base HEAD `dd498d7` |
| base files modified | **none** (`SPEC.md`, `SPEC.lock.md` byte-identical to lock) |
| status | additive qualification of amendments 001/004 for 4:2:2/4:4:0/4:1:1/4:1:0/4:0:0, RGB888, strides, and last-COM scan |

## Declared extensions to amendment 004 / 001 §3

1. `shim_jpeg_decode_ycbcr_planar` (existing contract, widened output formats)
   — keeps `JCS_YCbCr`, `raw_data_out=TRUE` and the same `JpegPlanarDims`
   layout, but now accepts source sampling 4:4:0 (`out_fmt=8`), 4:1:1
   (`out_fmt=9`) and 4:1:0 (`out_fmt=10`) in addition to 4:2:0/4:2:2/4:4:4,
   with component 0 at max sampling and components 1/2 at 1x1.  The Rattle
   axiom's `out_fmt` set is widened to `{1,6,7,8,9,10}`.

2. `shim_jpeg_encode_ycbcr_samp(y,u,v,width,height,quality,h_samp,v_samp,`
   `y_stride,u_stride,v_stride,out,out_len)`
   — `JCS_YCbCr`, `raw_data_in=TRUE`, luma sampling pair
   `(h_samp,v_samp) ∈ {(2,2),(2,1),(1,2),(4,1),(4,2)}` (420/422/440/411/410),
   chroma 1x1.  Padded plane geometry matches the pure decoder:
   `nmx = ceil(width/(h_samp*8))`, `nmy = ceil(height/(v_samp*8))`, Y stride
   `≥ nmx*h_samp*8`, Y rows `nmy*v_samp*8`, Cb/Cr stride `≥ nmx*8`, rows
   `nmy*8`.  Callers pass per-plane row strides (custom `≥` padded width is
   allowed) and slices covering `rows*stride` bytes; C validates sampling,
   strides and coverage, returning status 3 on violation.  Status semantics
   match `shim_jpeg_encode_ycbcr420` (0 with `4 ≤ out_len ≤ |out|`, 4 with
   `out_len` required capacity, 1 libjpeg error, 3 invalid).

3. `shim_jpeg_encode_gray_planar(gray,width,height,quality,stride,out,out_len)`
   — `JCS_GRAYSCALE`, `raw_data_in=TRUE`, 1x1 single component, padded stride
   `≥ align8(width)` and rows `align8(height)`; C validates padded coverage
   and returns status 3 when short.  Same status/capacity semantics as (2).
   This is the 400 (8bppYCbCr400) planar raw path; 400 decode remains via the
   already-contracted `shim_jpeg_decode_gray8` (`out_fmt=2`).

4. `shim_jpeg_encode_rgb888(rgb,width,height,quality,out,out_len)` and
   `shim_jpeg_decode_rgb888(input,dims,out,out_written)`
   — packed 24bpp RGB888 (`JCS_RGB`; 3 bytes/pixel) encode/decode.  Encode
   uses libjpeg defaults (YCbCr 4:2:0) and status/capacity semantics identical
   to the RGBA8888 encoder; decode writes 3*width*height bytes and reports
   `JpegPlanarDims`-independent `JpegDecodeDims` `{width,height,source
   num_components,out_fmt=11}` (24bppRGB888), with status 4 and required
   capacity in `out_written` when the slice is short.  Grayscale sources are
   expanded to RGB by libjpeg (source component count reported in dims).

5. `shim_jpeg_read_com` selection correction (amendment 004 note) — the
   pinned libjpeg-turbo 2.1.5 saved-marker list is ordered oldest-first (file
   order), not newest-first.  The shim now walks the list to the **last**
   `JPEG_COM` marker in the file, matching the pure library scan's last-COM
   semantics; single-COM behavior is unchanged.  Status/capacity contract is
   unchanged.

## Pure-Rattle library entry (no new FFI boundary)

`src/jpegseg.rt` now exports proved `#[total]` functions:

- `scan_icc_com(bytes) -> (Vec<u8>, usize, usize, Vec<u8>, usize, bool)`:
  scans header markers from SOI before SOS/EOI, reassembles APP2 ICC_PROFILE
  chunks in sequence order, keeps the last COM payload, and returns
  `(icc, icc_chunks, icc_total, last_com, com_count, ok)`.
- Its semantics are specified in `specs/JpegSeg.antt` (`metaSkipFill`,
  `iccComFinal`, `iccChunkOk`, `scanIccCom`, `scanIccComStream`), with
  termination sizes in `proofs/Invariants.antt`.  The differential driver now
  calls this library entry instead of carrying a private scanner loop.

`specs/JpegColorDec.antt` adds `yccRatioOk rh rv` documenting that the pure
planar YCbCr decoder accepts ratios `{1..4} × {1..4}` while `ratioOk` (packed
RGB rendering) remains `{1,2} × {1,2}`; `src/jpegcolordec.rt` widens
`decode_color_jpeg_ycc` (and its internal geometry/block helpers) accordingly
for 4:1:1/4:1:0.  No existing spec or proof is weakened.

## Boundary / proof statement

- Four new `#[total]` functions are added to the existing `unsafe extern "C"`
  block in `src/codecshim.rt`, with proved totality/bounds wrappers
  (`jpeg_decode_rgb`, `jpeg_encode_rgb`, `jpeg_encode_gray_planar`,
  `jpeg_encode_ycbcr_samp`).  The verdict now lists **18** shim foreign axioms
  (14 previous + 4 new) plus the two existing logic axioms; `//:uhdr` remains
  a proved `rattle_library` and no axiom outside the shim boundary was added.
- C memory ownership/error-frame rules and `#[repr(C)]` layout (`JpegHeaderInfo`,
  `JpegDecodeDims`, `JpegPlanarDims`) remain trusted assumptions with
  advisory C `_Static_assert`s.  All padded geometry, stride arithmetic, slice
  coverage checks, and payload/status handling on the Rattle side are proved;
  the C-side padded-layout validation is part of the trusted shim contract.
- The expanded `verify/planardiff` harness (`proved = False`) adds 4:2:2/4:4:0/
  4:1:1/4:1:0 `raw_data_in` encode + raw planar decode exactness vs pure
  `decode_color_jpeg_ycc`, 400 padded grayscale encode + pure/shim gray decode
  parity, RGB888 encode/decode parity (shim RGBA decode and pure colour decode),
  stride-padded encode equivalence, capacity/status-4 and short-slice status-3
  probes, and two multi-COM fixtures over the proved library scan.  These
  remain pinned-build differential-test facts only; codec pixel/byte parity,
  C memory safety, ABI layout, linkage, and the final executable are not
  theorem-level.
