# Amendment 008 — Unified encode sampling selector and 3-component gray padded decode

Status: accepted 2026-12-21. `SPEC.md` and `SPEC.lock.md` are unchanged
(hashes below remain valid); this file extends the unified encoder contract
defined by amendment 006 with an optional luma sampling selector and
explicitly qualifies the padded gray400 decode contract for 3-component YCbCr
sources. All codec payload parity remains pinned-build differential-test
evidence, not a new Rattle theorem.

## Lock metadata

| field | value |
|---|---|
| amendment | 008 |
| date | 2026-12-21T07:16:07Z |
| base spec | `SPEC.md` v1 (locked), sha256 `8afef01d48a072482accb5532e16730e958c8e0b1319828fe391082f3a9657e` |
| base lock | `SPEC.lock.md` sha256 `99d06523fd31bf7f1b1963a597a3947a55ae77345974737a6d4ade411c9312c2` |
| locked source | google/libultrahdr @ `e9d95e2` |
| authored on | branch `planar5`, base HEAD `01831f4` |
| base files modified | **none** (`SPEC.md`, `SPEC.lock.md` byte-identical to lock) |
| status | additive qualification of amendment 006 for unified luma sampling selection and 3-component YCbCr padded gray decode |

## 1. Unified encoder sampling selector

`shim_jpeg_encode` and the proved Rattle wrapper `jpeg_encode` gain two
optional luma sampling parameters immediately after `quality`:

```
shim_jpeg_encode(fmt, width, height, quality, h_samp, v_samp,
                 y, y_len, u, u_len, v, v_len, icc, icc_len, com, com_len,
                 y_stride, u_stride, v_stride, out, out_cap, out_len)
jpeg_encode(fmt, width, height, quality, h_samp, v_samp,
            y, u, v, icc, com, y_stride, u_stride, v_stride, out, out_len)
```

- `(h_samp, v_samp) = (0, 0)` preserves the amendment 006 behavior and
  defaults byte-for-byte: RGBA8888 (`3`) and RGB888 (`11`) use libjpeg's
  default 4:2:0, gray (`2`) 1x1, YCbCr444 (`6`) 1x1, and planar raw formats
  `1/7/8/9/10` their fmt-implied sampling `(2,2)/(2,1)/(1,2)/(4,1)/(4,2)`.
- Any valid nonzero selector pair is one of
  `(1,1)/(2,2)/(2,1)/(1,2)/(4,1)/(4,2)` with chroma 1x1. A partially zero
  pair (`h=0` xor `v=0`) or any other pair returns status `3`.
- RGB888 (`fmt=11`, packed scanline rows with optional byte row stride)
  accepts every valid selector pair as luma sampling with chroma 1x1; output
  is byte-identical to `shim_jpeg_encode_rgb888_samp` for the same inputs,
  sampling and stride. `(1,1)` matches libultrahdr's RGB888 gain-map profile.
- YCbCr444 (`fmt=6`, interleaved full-resolution `y/u/v`) accepts only `(0,0)`
  or `(1,1)`; any other selector returns `3`.
- Planar raw YCbCr formats `1/7/8/9/10` accept `(0,0)` or the pair matching
  the format's fixed sampling; a mismatching pair returns `3` (the padded
  input plane geometry remains defined by `fmt`).
- RGBA8888 (`fmt=3`) and gray8/400 (`fmt=2`) require `(0,0)`; a nonzero
  selector returns `3`.
- Status set, capacity semantics, ICC/COM handling, stride validation and
  slice coverage are unchanged from amendment 006. Existing per-format shims
  and wrappers are preserved. Unified decode needs no selector: source
  sampling continues to be reported by `out_fmt` (with mismatch status `3`),
  and packed RGB888 decode already supports all six upsamplings.

## 2. Padded gray400 decode for 3-component YCbCr sources

Pinned libjpeg-turbo 2.1.5 (`libjpeg.so.8`) probe result: with
`raw_data_out = TRUE` and a 3-component YCbCr JPEG, `out_color_space =
JCS_GRAYSCALE` is accepted (`output_components = 1`) but libjpeg performs no
color conversion and still writes all three native component planes through
`jpeg_read_raw_data` (component 0 = full-resolution luma Y, components 1/2 =
Cb/Cr at 1x1). A separate probe showed libjpeg's packed `JCS_GRAYSCALE`
scanline decode of a YCbCr source is the luma component (component 0) exactly
(0 differing samples in the real `width x height` region), so extracting the
raw component-0 plane is the padded analogue of that grayscale conversion.

Accordingly `shim_jpeg_decode_gray_planar(input, dims, y)` now accepts:
- unchanged 1-component grayscale sources (native `JCS_GRAYSCALE`
  `raw_data_out`, 1x1 sampling); and
- 3-component **YCbCr** sources whose component 0 is full resolution
  (`h_samp == max_h`, `v_samp == max_v`), chroma components 1/2 are 1x1, and
  the geometry is one of the six supported sampling ratios
  `420/422/440/444/411/410` (`tight = align8(width)`, `rows = align8(height)`).
  The decoder runs `raw_data_out` with `out_color_space = JCS_YCbCr`, decodes
  the chroma planes into internal scratch buffers (freed on every exit),
  discards them, and delivers component 0 as the padded gray400 plane.

Output fields stay `out_fmt = 2`, `num_components = 1`, `width/height` source
dims, `y_stride = align8(width)` (or a larger prefilled requested stride),
`y_rows = align8(height)`, `y_bytes = y_stride * y_rows`, `u/v` zero; statuses
remain `{0,1,3,4}` with the same stride/slice/capacity rules. This explicitly
qualifies amendment 006's "3-component sources return 1": standard YCbCr
3-component sources now return `0` (or `4` on capacity short); non-YCbCr
color spaces (e.g. RGB JPEG), non-full-resolution luma, non-1x1 chroma,
unsupported geometry or malformed streams still return `1`. No silently
relaxed parity claim is implied: the verification asserts the real region is
byte-equal to packed `jpeg_decode_gray` (which is luma for YCbCr), the full
padded plane is byte-equal to the raw planar decode's component-0 Y plane, and
the padded region stays within the existing 64-sample bound versus the
edge-clamped input luma.

## Boundary / proof statement

- No new foreign function is added: `shim_jpeg_encode`'s signature is extended
  and its existing `#[total]` axiom contract remains; `shim_jpeg_decode_gray_planar`
  keeps its existing signature/axiom. The verdict still lists **22** shim
  foreign axioms plus the two logic axioms (`Prim.Axiom.ac`,
  `Prim.Axiom.lem`), total **24** axiom lines in
  `codecshim_verify.verdict.axioms`. `//:uhdr` remains a proved
  `rattle_library`; per-format shims/wrappers and all existing pure proofs are
  unchanged.
- C memory ownership/error-frame rules, `#[repr(C)]` layout, sampling/stride/
  slice validation and libjpeg raw behavior remain trusted shim contract
  assumptions with advisory C `_Static_assert`s. Internal chroma scratch is
  owned by the per-call C decode context and freed on success/error/longjmp.
- `verify/planardiff` expands with:
  - 576 unified RGB888 selector encodes (`96` cases × six pairs) byte-equal to
    per-format `jpeg_encode_rgb_samp`, 576 strided-RGB unified selector encodes
    byte-equal to tight, and unified selector validation probes (malformed
    pairs / RGBA / gray / per-planar mismatches status `3`, capacity `4`,
    short input `3`);
  - 576 unified planar explicit selector encodes (six planar/444 formats per
    case) byte-equal to per-format shim bytes, plus 6 mismatch probes per case;
  - 576 3-component padded gray decode checks (six stream samplings per case):
    dims, real-region exact vs packed gray, full padded plane exact vs raw
    planar Y plane, padded vs edge-clamped input luma ≤ 64 bound, strided
    content/sentinel, bad-stride `3`, capacity `4`; plus unified packed gray
    decode of 3-component stream (`fmt=2`).
  These remain pinned-build differential-test facts only; codec pixel/byte
  parity, C memory safety, ABI layout, linkage and the final executable are
  not theorem-level. No `decode ∘ encode = identity` or lossy pixel-identity
  claim is introduced.
