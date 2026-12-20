# Differential test report: pure-Rattle colour JPEG encode/decode vs libjpeg shim

Branch `colordiff`, worktree `/home/mgt/projects/libultrahdr-colordiff` (HEAD base
`4d7bdb2`). Harness package: `verify/colordiff` (unproved
`rattle_binary //verify/colordiff:colordiff`, Rust-dialect driver
`verify/colordiff/src/main.rt`), runner `verify/colordiff/run.sh`, summary
`verify/colordiff/last_run_summary.txt`. Driver exits 0.

## 1. Coverage

96 deterministic synthetic RGBA colour cases: 6 sizes (`8x8`, `16x16`, `17x13`,
`23x19`, `32x8`, `64x48`) × 4 patterns (`gradient`, `checker`, `noise`,
`colorbars`) × 4 qualities (75, 85, 90, 95), 68,896 total pixels (206,688 RGB
samples). Every case exercises:

- **A (decoder exactness, shim bytes):**
  - `A420`: libjpeg shim `jpeg_encode_rgba` (4:2:0 RGBA) → bytes → pure
    `decode_color_jpeg` vs shim `jpeg_decode_rgba` of the same bytes.
  - `A444`: libjpeg shim `jpeg_encode_ycbcr444` (4:4:4 YCbCr via
    `rgb_to_ycbcr` planes) → bytes → pure `decode_color_jpeg` vs shim
    `jpeg_decode_rgba` of the same bytes.
- **B (pure encoder validity/tolerance):** pure `encode_color_jpeg` (4:4:4) →
  bytes → (i) shim `jpeg_decode_rgba`, (ii) pure `decode_color_jpeg`; checks
  status/dims/components/out_fmt/written, RGB pixel diffs vs original, vs
  libjpeg 4:4:4 `jpeg_encode_ycbcr444` decode, and vs libjpeg 4:2:0
  `jpeg_encode_rgba` decode; encoder lengths.
- **C (self-consistency/parser):** pure encode → pure decode vs shim decode of
  the same bytes, plus pure `parse_basic_jpeg` structural checks on pure,
  shim 4:2:0 and shim 4:4:4 streams.

## 2. Results (real run)

Source: `verify/colordiff/last_run_summary.txt`.

### A. Decoder exactness on libjpeg-encoded streams

- `A420`: shim decode valid 96/96, pure decode valid shape 96/96, compared
  96/96, **byte-exact 96/96**; total abs diff 0, **max diff 0**, differing
  bytes 0 (all four RGBA channels; exactness implies alpha = 255).
- `A444`: shim decode valid 96/96, pure decode valid shape 96/96, compared
  96/96, **byte-exact 96/96**; total abs diff 0, **max diff 0**, differing
  bytes 0.
- Thus the pure decoder matches libjpeg-turbo shim RGBA decode byte-for-byte on
  all 192 shim-encoded colour streams (4:2:0 and 4:4:4, including odd sizes
  17x13 / 23x19 and q75–q95).

### B. Pure encoder (4:4:4) validity and tolerance

- Pure `encode_color_jpeg` succeeded (Some) 96/96; shim 4:2:0 encode status 0
  96/96; shim 4:4:4 encode status 0 96/96. No unchecked cases.
- Shim decode of pure-encoded bytes valid 96/96 (status 0, exact dims,
  `num_components=3`, `out_fmt=3`, written = `4*w*h`). Pure decode of
  pure-encoded bytes valid 96/96.
- Pixels vs original (RGB channels): total abs diff 673,154; **mean abs diff
  3.2569**, **max abs diff 98**, 63,114/68,896 pixels differ. Worst case:
  `64x48 noise q75` (sum 140,398, max 98). Per-quality max: q75=98, q85=48,
  q90=37, q95=18.
- Pixels vs libjpeg 4:4:4 encode (both decoded through shim): total abs diff
  149,382; **mean abs diff 0.7227**, **max abs diff 28**, 33,432/68,896 pixels
  differ; **exact 11/96 cases** (q75=5, q85=3, q90=1, q95=2). Worst case:
  `64x48 noise q75` (sum 20,246, max 28). Per-pattern max: noise 28, checker
  9, colorbars 9, gradient 6.
- Pixels vs libjpeg 4:2:0 encode (approximate reference): total abs diff
  4,609,063; mean abs diff 22.2996, max abs diff 221, 63,548/68,896 pixels
  differ. This is a sampling-format difference (4:4:4 vs 4:2:0), analysed
  below.
- Encoder lengths (bytes): pure min=652, max=7943, mean=1391.771; libjpeg 4:4:4
  min=641, max=7962, mean=1320.302; libjpeg 4:2:0 min=649, max=4191,
  mean=1025.781. Pure vs libjpeg 4:4:4: equal lengths 10, pure shorter 14,
  pure longer 72, **byte-identical 0/96**. Pure output averages ~5.4% longer
  than libjpeg 4:4:4.
- Guard/tolerance sanity: no case exceeded the driver's structural/tolerance
  bounds (`tolerance_bad=0`; thresholds orig max ≤ 128 and 444-delta max ≤ 64).

### C. Pure encode → pure decode and parser validity

- Pure decode shape valid 96/96; versus shim decode of the *same* pure-encoder
  bytes **byte-exact 96/96** (total abs diff 0, max diff 0, differing bytes 0).
- Pure roundtrip vs original equals B metrics (sum 673,154, mean 3.2569,
  max 98, 63,114 differing pixels) since both decoders agree byte-for-byte.
- Pure parser `parse_basic_jpeg` valid **96/96** on pure bytes, **96/96** on
  shim 4:2:0 bytes, **96/96** on shim 4:4:4 bytes. Checks: SOF0 precision 8,
  exact width/height, 3 components with ids 1/2/3, sampling 2x2 for Y only in
  4:2:0 and 1x1 for all in 4:4:4 / pure, quantization table selectors
  0/1/1; SOS 3 components with table selectors 0/0, 1/1, 1/1, Ss=0, Se=63,
  Ah=0, Al=0; ≥2 DQT tables of 64 values, ≥4 DHT tables with 16 counts and
  non-empty symbols; DRI=0, EOI present, entropy offsets in bounds.

## 3. Anomalies / observations

- No structural failures: all shim and pure encodes succeeded, all shim
  decodes were status 0 with expected dims/3 components/out_fmt=3/written, all
  pure decodes returned valid shapes, all parses passed.
- **Encoder 4:4:4 vs libjpeg 4:2:0 mismatch is expected and tolerated:** the
  approximate 4:2:0 reference shows much larger pixel deltas (mean 22.3,
  max 221, notably on `17x13 noise q90` max 221 and `64x48 noise q75` sum
  446,384) because chroma is subsampled in libjpeg 4:2:0 while the pure encoder
  is 4:4:4. Against the same-sampling libjpeg 4:4:4 encoder the delta is small
  (mean 0.72, max 28), confirming the difference is dominated by sampling
  format, not the pure encoder's DCT/quantization path. The pure encoder's
  output is still fully accepted by libjpeg-turbo and the pure decoder/parser.
- Pure encoder bytes are never byte-identical to libjpeg 4:4:4 (0/96), with
  modest decoded-pixel differences (11/96 exact cases, mean 0.72, max 28 at
  worst-case high-frequency noise q75); consistent with encoder-side DCT
  rounding/quantization/header-choice differences seen in the grayscale
  differential suite. Lengths differ modestly (pure longer on average ~5.4%).
- Decoder exactness is perfect across both libjpeg sampling formats and all
  sizes/patterns/qualities; no anomalies there.

## 4. Conclusion

Pure `jpegcolordec::decode_color_jpeg` matches libjpeg-turbo shim RGBA decode
byte-for-byte across all 192 shim-encoded colour streams (4:2:0 and 4:4:4) and
on all 96 pure-encoder streams. Pure `jpegcolorenc::encode_color_jpeg` emits
valid, libjpeg-decodable baseline 4:4:4 colour JPEGs across all 96 tested
size/pattern/quality cases, with bounded mean/max error vs original (3.26 / 98)
and small bounded difference vs libjpeg's own 4:4:4 encoder (0.72 / 28).
`jpegmulti::parse_basic_jpeg` validates all three encoder streams' structural
fields (96/96 each). The unproved `verify/colordiff` harness exits 0 and is
reproducible via `verify/colordiff/run.sh`.
