# Differential report: planar YUV raw_data_in/out, RGB888, ICC/COM, header parse

Branch `planar2`, worktree `/home/mgt/projects/libultrahdr-planar2`,
base HEAD `dd498d7` (on top of `shimplanar`).  Harness: unproved
`rattle_binary` `//verify/planardiff:planardiff` (`proved = False`), driver
`verify/planardiff/src/main.rt`, runner `verify/planardiff/run.sh`, summary
`verify/planardiff/last_run_summary.txt`.  Driver exits 0.  `SPEC.md` /
`SPEC.lock.md` unchanged (hashes in `amendments/005-planar-sampling-rgb.md`);
boundary extensions recorded in amendments 004/005; specs/proofs extended for
the pure library entry and widened planar ratio vocabulary.

## Scope exercised

96 deterministic synthetic RGBA colour cases: 6 sizes (`8x8`, `13x9`, `16x16`,
`17x13`, `23x19`, `64x48`) × 4 patterns (`gradient`, `checker`, `noise`,
`colorbars`) × 4 qualities (75, 85, 90, 95), plus 4 fixed marker fixtures and
4 metadata/multi-COM fixtures.

Per colour case:

- **A420 (planar decode exactness):** shim `jpeg_encode_rgba` 4:2:0 stream →
  shim `jpeg_decode_ycbcr_planar` (`raw_data_out`, `out_fmt=1`) vs pure
  `jpegcolordec::decode_color_jpeg_ycc` MCU-padded planes.  Comparison is over
  libjpeg's written DCT-block region (`y_stride × y_rows`, etc.; pure Y luma
  MCU padding beyond the block region is excluded).
- **A444:** shim `jpeg_encode_ycbcr444` stream → shim planar raw decode
  (`out_fmt=6`) vs pure padded planes, full written region.
- **S422/S440/S411/S410:** driver builds pure padded YCbCr planes (Y edge-
  clamped, chroma box-averaged over `h_samp × v_samp`) for luma sampling
  4:2:2 (`2x1`), 4:4:0 (`1x2`), 4:1:1 (`4x1`) and 4:1:0 (`4x2`); shim
  `jpeg_encode_ycbcr_samp` (`raw_data_in`) produces a stream that shim raw
  planar decode (`out_fmt=7/8/9/10`) and pure `decode_color_jpeg_ycc` both
  decode; planes must match byte-exact over the written block region.
- **STRIDE:** on 4:2:2, re-run `jpeg_encode_ycbcr_samp` with every row stride
  increased by 16 bytes and identical padded samples; output bytes must be
  byte-identical to the tight-stride encode and decode exact vs pure ycc.
- **PURE420 / PURE444:** pure `encode_color_jpeg_420` / `encode_color_jpeg`
  streams → pure planar vs shim raw planar decode (same byte-exact region).
- **ENC420:** pure decoded padded 4:2:0 planes fed to shim
  `jpeg_encode_ycbcr420` (`raw_data_in`).  Validates status 0, envelope,
  libjpeg header sampling 2x2 + dims, pure header parity, and decodes the
  re-encode via both shim raw planar and pure ycc (expect exact agreement)
  with max per-sample error vs the input planes bounded ≤64.
- **RGB888:** driver packs RGBA RGB bytes; `jpeg_encode_rgb` output must be
  byte-identical to `jpeg_encode_rgba` for the same RGB/quality; shim
  `jpeg_decode_rgb` (`out_fmt=11`) must match shim RGBA decode RGB channels
  and pure `decode_color_jpeg` RGB channels exactly; encode/decode capacity
  status-4 probes.  Header parity checked on the RGB encode stream.
- **GRAY400:** driver builds a padded single-component plane from luma,
  stride `align8(w)`, rows `align8(h)`; `jpeg_encode_gray_planar`
  (`raw_data_in`, 1x1) must encode status 0, match pure parser/libjpeg header
  probe, and shim `jpeg_decode_gray` must equal pure `decode_jpeg_gray_pure`
  raster byte-exact with max luma error vs input ≤64; encode/decode capacity
  status-4 and short padded slice status-3 probes.
- **Capacity probes:** shim `jpeg_decode_ycbcr_planar` with 4-byte planes
  returns status 4 with per-plane required sizes; `jpeg_encode_ycbcr_samp`
  with a 1-byte-short plane returns status 3; `jpeg_encode_ycbcr_samp` with
  an 8-byte output cap returns status 4 and required capacity.
- **HDR:** libjpeg header probe `jpeg_probe_libjpeg` fields vs pure
  `jpegmulti::parse_basic_jpeg` fields (dims, num components, sampling,
  ceiling plane dims, JCS color space) and C marker probe `jpeg_probe` vs
  libjpeg probe, on every shim/pure/re-encoded/extra stream.  Gray uses a
  dedicated 1-component header parity predicate.

Fixed metadata fixtures (16x16 / 8x8, q75/85/95) through shim
`jpeg_encode_rgba_meta`:

- `small-icc-com`: 24-byte ICC + 9-byte COM (`chunks=1 total=1`)
- `multi-icc-com`: 70,000-byte ICC split by `jpeg_write_icc_profile` into 2
  APP2 chunks + 5-byte COM (`chunks=2 total=2`)
- `no-markers`: empty ICC/COM (no APP2 ICC/COM emitted)
- `binary-com`: 24-byte ICC + 33-byte non-text COM

Each compares shim `jpeg_read_icc` / `jpeg_read_com` against the **proved
library entry** `jpegseg::scan_icc_com` (APP2 chunk reassembly in seq order 1..
total, last-COM selection), plus status-4 capacity probes on ICC read, COM
read and metadata encode.

Multi-COM fixtures (`MULTICOM`): a shim RGBA+ICC stream (70,000-byte ICC or
none) with two pure COM segments (5 and 11 bytes) inserted after SOI via
`jpegseg::write_com`.  Both `scan_icc_com` and `jpeg_read_com` must select the
last COM (11 bytes), ICC reassembly must remain exact, and header probes must
match.

## Results (real run, `verify/planardiff/last_run_summary.txt`)

- Colour cases: 96/96 executed, 0 unchecked; shim 4:2:0 and 4:4:4 encodes
  status 0 96/96 each.
- Planar decode exactness: `dec420_ok=96`, `dec444_ok=96`; **A420 96/96
  byte-exact** (`diffbytes=0`); **A444 96/96 byte-exact**.
- New planar samplings: **S422/S440/S411/S410 each enc=96, pure=96, cmp=96,
  exact=96, diff=0, dec_ok=96**.  Pure `decode_color_jpeg_ycc` extended to
  h/v ratios up to 4 matches libjpeg `raw_data_out` planes exactly.
- Stride variant: `stride ok=96 exact=96 cap4=96`; short-slice status-3
  probes `samp_short3=384` (4 per case); planar decode capacity status-4
  `planar_dec_cap4=384`.
- RGB888: `enc_ok=96 enc_eq_rgba=96 dec_ok=96 dec_eq_rgba=96 pure_ok=96
  pure_exact=96 enc_cap4=96 dec_cap4=96`.
- Gray 400: `enc_ok=96 probe_ok=96 pure_ok=96 shim_ok=96 exact=96 maxdiff=36
  cap4=96 dec_cap4=96 short3=96`.
- Pure encoder streams: pure 4:2:0 and 4:4:4 encodes succeeded 96/96 each;
  **PURE420 and PURE444 planar compares 96/96 byte-exact** (`diff=0` both).
- `jpeg_encode_ycbcr420` raw_data_in: status/envelope valid 96/96, probe
  sampling 4:2:0 + dims 96/96, header parity 96/96; re-encoded streams decode
  back with shim planar vs pure ycc **exact 96/96**; max per-sample error vs
  input planes **7** (lossy re-quantization, bound 64).  Re-encoded bytes equal
  the original shim RGBA 4:2:0 bytes in only 8/96 cases (recorded, not
  required).
- Header parse: libjpeg probe vs pure `parse_basic_jpeg` **966/966 match**
  (96 cases × 9 added/existing checks + 4 metadata + 2 multi-COM checks),
  C marker probe vs libjpeg **582/582 match** (96 × 4 + 4 metadata + 2
  multi-COM), `tolerance_bad=0`.
- Metadata fixtures: 4/4 ok; `icc_exact=3` (small, 70 KiB multi-chunk,
  binary-COM case), `icc_multichunk=1`, `com_exact=3`; capacity probes
  `icc_cap4=3`, `com_cap4=3`, `enc_cap4=4`.
- Multi-COM fixtures: 2/2 ok, `multi_com_exact=2`; both `MULTICOM` lines
  report `chunks/total/com_count` and shim readback of last COM.

## Honest limits / remaining gap

- Covered planar raw encode now 4:2:0/4:2:2/4:4:0/4:1:1/4:1:0 with raw_data_in
  sampling layouts, plus padded 4:0:0/gray400 raw_data_in; 4:4:4 raw encode
  remains via `jpeg_encode_ycbcr444` (interleaved rows) and shim RGBA default
  4:2:0.  Raw_data_out planar decode supports all six 3-component sampling
  geometries (420/422/440/444/411/410); grayscale 400 decode is the packed
  `jpeg_decode_gray8` (`out_fmt=2`) path, not a separate raw_data_out padded
  gray plane API.
- RGB888 paths are packed (`JCS_RGB` 3 bytes/pixel) encode/decode and are
  byte-parity checked against the RGBA path + pure colour decode; no RGB888
  raw_data_in/out 420-subsampled planar API is claimed.
- Custom stride support is on the planar encode side (stride-padded variant
  tested byte-identical); *decode* output plane strides remain libjpeg's
  tight DCT-block layout reported in `JpegPlanarDims`, with capacity status 4
  and short-slice behavior; there is no caller-selectable output stride.
- ICC/COM reassembly/last-COM scan now lives in proved library
  `jpegseg::scan_icc_com` (specs `JpegSeg.antt`, termination in
  `proofs/Invariants.antt`), called by the driver; no private driver loop.
  Multi-COM fixtures insert two COM segments and exercise last-COM selection;
  non-APP2 ICC edge layouts or malformed multi-COMP permutations beyond these
  fixtures are not exhaustively enumerated.
- There is still no single unified `uhdr_jpeg_encode`/`uhdr_jpeg_decode`
  entry from amendment 001 §3; the Rattle shim wrappers remain per-format.
- All codec pixel/byte parity here is pinned-build differential evidence
  (libjpeg-turbo 2.1.5 / libjpeg.so.8), not a Rattle theorem; foreign shim
  memory safety, ABI layout, linkage and the final executable remain trusted.

## Amendment 006 update (branch `planar3`, base HEAD `55c00d7`)

Unified entry + selectable output strides + padded raw gray400 plane decode.
`SPEC.md`/`SPEC.lock.md` unchanged; boundary additions recorded in
`amendments/006-unified-stride-gray.md`; 21 shim foreign axioms (18 + 3) plus
2 logic axioms = 23 axiom lines in `codecshim_verify.verdict.axioms`.

New driver coverage (same 96 colour cases + 4 metadata + 2 multi-COM):

- **UNIFIED ENCODE:** `jpeg_encode` dispatch for RGBA8888 (`3`), RGB888 (`11`),
  gray8/400 (`2`, padded plane with stride and packed tight), YCbCr444 (`6`),
  and planar raw 420/422/440/411/410 (`1/7/8/9/10`) with explicit/padded
  strides.  Byte-identical to the per-format shim encode in 960/960 cases
  (RGBA, 420 raw, 444, 4 sampling variants, RGB, 2 gray variants per colour
  case); extra strided RGBA encode 96/96 byte-identical to tight; unified meta
  (ICC/COM) encode 4/4 byte-identical to `jpeg_encode_rgba_meta`; invalid fmt
  status 3 96/96; capacity status 4 96/96.
- **UNIFIED DECODE:** `jpeg_decode` dispatch for RGBA8888, RGB888, gray8, and
  planar YCbCr matching source sampling.  864/864 decode/dims/byte checks
  (9 per colour case: 3 packed + 6 planar); packed caller-strided decode
  288/288 with padding sentinels untouched; planar target/source sampling
  mismatch status 3 96/96; packed and planar capacity status 4 96/96 each.
- **PLANAR DECODE STRIDES:** `jpeg_decode_ycbcr_planar` and unified
  `jpeg_decode` with prefilled per-plane row strides `tight+16` on all six
  samplings: dims/bytes/content match tight decode 576/576, padding sentinel
  untouched 576/576, stride below tight width status 3 576/576, strided
  capacity status 4 576/576.
- **GRAY400 PAD PLANE:** `jpeg_decode_gray_planar` on 1-component gray streams:
  status/dims (`out_fmt=2, num_components=1`, stride align8(w), rows
  align8(h)) 96/96; real width*height region exact vs packed gray decode 96/96;
  caller-strided variant content/padding 96/96 each; invalid stride status 3
  96/96; capacity status 4 96/96; 3-component source rejection status 1 96/96.
- Existing coverage unchanged: A420/A444/S422/S440/S411/S410 exact 96/96,
  RGB888, gray400, header parity 966/582, metadata 4/4, multi-COM 2/2,
  `tolerance_bad=0`; driver exits 0.

Honest remaining: no RGB888 raw_data_in/out subsampled planar API; padded gray
decode is limited to 1-component grayscale sources (3-component rejects with
status 1) and only the real width*height region is asserted against packed
gray (dummy padding samples are not claimed); exhaustive malformed ICC/COM
permutations still not enumerated.  Codec pixel/byte parity remains pinned
libjpeg-turbo 2.1.5 test evidence; shim memory safety/ABI/linkage/executable
remain trusted, no pixel-identity theorem.

## Amendment 007 update (branch `planar4`, base HEAD `4717a8b`)

RGB888 sampling/stride entry, raw-pipeline semantics, exhaustive padded-gray
region check, and `//bench:bench_dev` config fix.  `SPEC.md`/`SPEC.lock.md`
unchanged; boundary addition recorded in
`amendments/007-rgb888-sampling-raw-semantics.md`; 22 shim foreign axioms
(21 + `shim_jpeg_encode_rgb888_samp`) plus 2 logic axioms = 24 axiom lines in
`codecshim_verify.verdict.axioms`.

Raw-pipeline probe finding: libjpeg-turbo 2.1.5 accepts `raw_data_in` with
`in_color_space = JCS_RGB` and `raw_data_out` with `out_color_space = JCS_RGB`
but bypasses color conversion/upsampling in both; planes are native JPEG
component planes (Y/Cb/Cr), and a raw RGB-tag encode of YCbCr planes is
byte-identical to the equivalent scanline encode.  Therefore no literal
RGB888 planar raw API is defined; planar raw entries remain native-component
only (`jpeg_encode_ycbcr_samp`/unified `1/7/8/9/10`, gray planar; raw
`jpeg_decode_ycbcr_planar`, gray planar).  libultrahdr itself sets
`out_color_space = jpeg_color_space` for raw planar decode and uses packed
scanline `JCS_RGB` with 1x1 sampling for its RGB888 gain map.

New entry `jpeg_encode_rgb_samp` (`shim_jpeg_encode_rgb888_samp`): packed
RGB888 scanline encode with explicit luma sampling `(1,1)/(2,2)/(2,1)/(1,2)/
(4,1)/(4,2)` and chroma 1x1, byte row stride (0 = tight `3*width`), status
`{0,1,3,4}`; `(1,1)` matches libultrahdr RGB888.  Existing
`jpeg_encode_rgb` / unified fmt `11` remain default 4:2:0 as contracted.

New driver coverage (same 96 colour cases + 4 metadata + 2 multi-COM):

- **RGB_SAMP:** 576/576 streams (6 samplings per colour case): encode ok,
  stride-padded input byte-identical, header sampling + pure/C parity,
  packed RGB decode = RGBA decode channels, pure RGB decode exact 384/384 for
  420/422/440/444 (`pure_none=192` for 411/410 beyond pure ratio support),
  raw planar decode vs pure ycc byte-exact 576/576 for all six samplings,
  unified packed RGB strided decode content/padding 576/576, capacity status
  4 576/576, short input status 3 576/576, invalid sampling/stride status 3
  1152/1152.
- **GRAY400 pad:** exhaustive real-region compare (`real_pixels=66672` over
  96 cases) remains exact 96/96; full padded region (real + dummy DCT-block
  rows/cols, `pad_pixels=73728`) vs edge-clamped source within `pad_maxdiff=36`
  (`pad_bound=96/96`); tightened-vs-strided full padded content/pad 96/96.
- Header parity totals rise to `hdr_pure_ok=1542`, `hdr_c_ok=1158` (new
  RGB_SAMP streams add 576 pure/C checks); `tolerance_bad=0`; driver exits 0.
- `//bench:bench_dev` gained `cc_deps = []`; `bazel build //bench:bench_dev`
  succeeds.  `verify/colordiff` rerun stays exit 0 and refreshed its stale
  summary (pure 4:4:4 now byte-identical to libjpeg 444 in 96/96 cases).

Honest remaining: no literal RGB888 raw_data_in/out planar API (libjpeg raw
mode ignores RGB tags; documented/tested via probe); unified `jpeg_encode`
fmt `11` still selects default 4:2:0 and has no sampling selector, so
caller-selected RGB888 sampling uses the new per-format entry; padded gray
decode remains 1-component-only (3-component rejects status 1), now with
full padded-region parity against edge-clamped source under a 64-sample
bound rather than byte identity; codec parity remains pinned-build evidence.

## Amendment 008 update (branch `planar5`, base HEAD `01831f4`)

Unified encoder sampling selector and 3-component YCbCr padded gray decode.
`SPEC.md`/`SPEC.lock.md` unchanged; boundary additions recorded in
`amendments/008-unified-sampling-selector-gray3.md`.  No new foreign function
is added, so the verdict remains 22 shim foreign axioms plus 2 logic axioms
(`Prim.Axiom.ac`, `Prim.Axiom.lem`) = 24 axiom lines in
`codecshim_verify.verdict.axioms`.

Unified encode (`shim_jpeg_encode` / `jpeg_encode`) gains optional
`h_samp, v_samp` after `quality`.  `(0,0)` preserves amendment 006 defaults
and bytes: RGBA/RGB default 4:2:0, gray/YCbCr444 1x1, planar fmt-implied
sampling.  RGB888 (`fmt=11`) accepts all six luma sampling pairs
`(1,1)/(2,2)/(2,1)/(1,2)/(4,1)/(4,2)` with chroma 1x1 (byte-identical to
`jpeg_encode_rgb_samp`, tight and strided); YCbCr444 (`fmt=6`) accepts only
`(1,1)`; planar raw `1/7/8/9/10` accept the pair matching the format sampling
(mismatch status 3); RGBA/gray require `(0,0)`.  Malformed/partial pairs and
disallowed formats return status 3; capacity 4 and short slice 3 unchanged.

Padded gray400 decode (`shim_jpeg_decode_gray_planar`) now accepts both the
existing 1-component grayscale sources and standard 3-component **YCbCr**
sources, extracting the full-resolution luma component (component 0) into the
padded gray plane (`out_fmt=2`, `num_components=1`); chroma planes decode into
internal per-call scratch and are discarded.  Probe finding: libjpeg-turbo
2.1.5 `raw_data_out=TRUE` with `out_color_space=JCS_GRAYSCALE` on a 3-component
YCbCr source is accepted (`output_components=1`) but performs no colour
conversion and writes all three native component planes; its packed
`JCS_GRAYSCALE` scanline decode of a YCbCr source equals component 0 (Y)
byte-exact, so padded luma extraction is the raw-data-out analogue.  RGB-color
space JPEGs, non-full-resolution luma, non-1x1 chroma, unsupported geometry or
malformed streams still return status 1.  This explicitly qualifies amendment
006's 3-component rejection; no parity claim is silently relaxed.

New driver coverage (same 96 colour cases + 4 metadata + 2 multi-COM):

- **UNIFIED SAMPLING SELECTOR:** `usel rgb_ok=576 rgb_same=576
  rgb_stride_ok=576 rgb_stride_same=576 planar_ok=576 planar_same=576
  bad3=1056 cap4=96 short3=96` — 6 RGB888 selector encodes per case
  (tight+strided) byte-equal to `jpeg_encode_rgb_samp`; 6 planar/444 explicit
  selector encodes per case byte-equal to per-format bytes; 11 invalid-selector
  probes per case status 3 (3 RGB malformed pairs, 4 planar mismatches, fmt 1
  and fmt 6 mismatches, RGBA/gray nonzero); unified RGB selector capacity 4
  and short input 3.
- **3-COMPONENT PADDED GRAY:** `gray3 ok=576 real_exact=576 pad_exact=576
  real_pixels=400032 pad_pixels=442368 pad_maxdiff=36 pad_bound=576
  stride_ok=576 stride_content=576 stride_pad=576 bad3=576 cap4=576` — six
  streams per case (420/444/422/440/411/410): dims, real region byte-exact vs
  packed `jpeg_decode_gray`, full padded plane byte-exact vs raw planar decode
  component-0 Y plane, padded vs edge-clamped input luma within 64 bound,
  strided sentinel/content, bad stride 3, capacity 4.
- **UNIFIED PACKED GRAY ON 3-COMP:** unified `jpeg_decode` fmt `2` on the
  3-component 4:2:0 stream matches packed gray decode; unified decode checks
  rise to 960/case aggregate (`cases=960 ok=960 same=960`), packed stride
  content/pad 384/384; all prior checks remain green.
- 1-component padded gray coverage unchanged (`graypad ok=96 exact=96
  pad_maxdiff=36 pad_bound=96 ...`).  Header parity `hdr_pure_ok=1542
  hdr_c_ok=1158`; `tolerance_bad=0`; driver exits 0.

Honest remaining: no literal RGB888 planar raw API (libjpeg raw mode ignores
RGB tags; previous probe); unified encode `(0,0)` still leaves RGB888 default
at 4:2:0 for backward compatibility; 3-component padded gray decode covers
standard YCbCr six geometries with full-resolution component 0 and 1x1 chroma
(RGB-color-space or unusual 3-component sampling still status 1; libjpeg
raw_data_out does not perform color conversion—luma extraction equivalence is
tested, pinned libjpeg-turbo 2.1.5 evidence).  Codec pixel/byte parity remains
pinned-build differential-test evidence; shim memory safety/ABI/linkage/
executable remain trusted, no pixel-identity theorem.
