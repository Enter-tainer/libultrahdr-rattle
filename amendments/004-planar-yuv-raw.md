# Amendment 004 — Planar YCbCr raw_data_in/out boundary extension

Status: accepted 2026-12-20. `SPEC.md` and `SPEC.lock.md` are unchanged (hashes
below remain valid); this file only extends the codec FFI boundary defined by
amendment 001 §3 with two additional shim contracts and records that the new
differential coverage is test-level, not a new proof.

## Lock metadata

| field | value |
|---|---|
| amendment | 004 |
| date | 2026-12-20T23:53:38Z |
| base spec | `SPEC.md` v1 (locked), sha256 `8afef01d48a072482accb5532e16730e958c8e0b1319828fe391082f3a9657e` |
| base lock | `SPEC.lock.md` sha256 `99d06523fd31bf7f1b1963a597a3947a55ae77345974737a6d4ade411c9312c2` |
| locked source | google/libultrahdr @ `e9d95e2` |
| authored on | branch `shimplanar`, base HEAD `8decc5a` |
| base files modified | **none** (`SPEC.md`, `SPEC.lock.md`, existing specs/proofs unchanged; only new `verify/planardiff`, notes, and additive shim/Rattle declarations) |
| status | additive qualification of amendment 001 §3 for planar YCbCr 4:2:0/4:2:2/4:4:4 raw modes |

## Declared extension to amendment 001 §3

Amendment 001 §3 already places libjpeg-turbo behind memory-only foreign
contracts; this amendment adds the true planar raw-data kernel paths that were
previously deferred (the old `shim_jpeg_encode_ycbcr444` interleaves rows and
`shim_jpeg_decode_ycbcr444` upsamples to full-resolution planes):

1. `shim_jpeg_encode_ycbcr420(y, u, v, width, height, quality, out, out_len)`
   — `JCS_YCbCr`, `raw_data_in = TRUE`, luma 2x2 / chroma 1x1 sampling.
   Input planes use the padded MCU layout matching the pure decoder's planes:
   Y stride `align16(width)`, rows `align16(height)`; Cb/Cr stride
   `align8(ceil(width/2))`, rows `align8(ceil(height/2))`.  Statuses
   `{0,1,3,4}`; on 0 `4 ≤ out_len ≤ |out|`; on 4 `out_len > |out|`; C checks
   padded plane lengths and returns 3 when short.
2. `shim_jpeg_decode_ycbcr_planar(input, dims, y, u, v)`
   — `JCS_YCbCr`, `raw_data_out = TRUE`, no upsampling/RGB conversion.
   Supports source sampling 4:2:0 (`out_fmt = 1`), 4:2:2 (`7`), 4:4:4 (`6`)
   with component 0 at max sampling and components 1/2 at 1x1.  Output planes
   are tightly packed over libjpeg's actual DCT-block region: stride
   `width_in_blocks * 8`, rows `height_in_blocks * 8`; dummy blocks beyond the
   image dimensions are not written.  A new `#[repr(C)] JpegPlanarDims`
   (52 bytes; C `ShimJpegPlanarDims` static asserts) carries width, height,
   `num_components = 3`, `out_fmt`, per-plane strides/rows and required/written
   byte counts.  Statuses `{0,1,3,4}`; on 0 each `*_bytes ≤ |plane|`; on 4 at
   least one plane slice is shorter than its `*_bytes`.

## Boundary and proof status

- Both functions are declared inside the existing `unsafe extern "C"` block in
  `src/codecshim.rt` with `#[total]` contracts, and proved `#[total]` wrappers
  `jpeg_encode_ycbcr420` / `jpeg_decode_ycbcr_planar`; the verdict now lists 14
  shim foreign axioms (12 previous + these 2) plus the two existing logic
  axioms.  `//:uhdr` remains a proved `rattle_library`; no existing contract,
  spec, or proof is weakened or edited.
- All memory handling remains the C shim's trusted responsibility (heap
  contexts, error manager longjmp only inside the C frame, all allocations
  freed before return).  Padded plane layout and DCT-block region geometry are
  shim raw outputs validated/standardized by Rattle wrappers and checked in the
  unproved differential harness; ABI layout remains a trusted static-assert
  reliance, not a proof.
- The new `verify/planardiff` harness (`proved = False`) compares pure Rattle
  planar decode (`decode_color_jpeg_ycc`) byte-for-byte with
  `shim_jpeg_decode_ycbcr_planar` on shim and pure 4:2:0/4:4:4 streams,
  re-encodes pure planes through `raw_data_in`, and compares libjpeg header
  fields with pure `parse_basic_jpeg`, plus shim ICC/COM readback with pure
  `parse_app2_icc_at`/`parse_com_at` header scanning.  These are pinned-build
  differential-test facts only; codec correctness, C memory safety, linkage
  and the final executable remain trusted/test-level.  No
  `decode ∘ encode = identity` or pixel-exact lossy claim is introduced.
