# Differential test report: pure-Rattle grayscale JPEG encode/decode vs libjpeg shim

Branch `diffgray`, worktree `/home/mgt/projects/libultrahdr-diffgray`.
Harness package: `verify/diffgray` (unproved `rattle_binary //verify/diffgray:diffgray`,
Rust-dialect driver `verify/diffgray/src/main.rt`), runner `verify/diffgray/run.sh`,
summary `verify/diffgray/last_run_summary.txt`.

## 1. Coverage

288 deterministic synthetic cases: 6 sizes (`8x8`, `16x16`, `17x13`, `23x19`,
`32x8`, `64x48`) × 4 patterns (`gradient`, `checker`, `noise`, `highfreq`) ×
3 grayscale range variants (`full` 0..255, `dark` 0..63, `bright` 128..255) ×
4 qualities (75, 85, 90, 95). 206,688 total pixels. All cases ran with
`encode_jpeg_gray_pure` non-None (288/288) and `jpeg_encode_gray` status 0
(288/288).

Per case the driver records:
- **A**: pure encoder → bytes → libjpeg shim decode, dims/status/written,
  diffs vs original and vs libjpeg-encoded/libjpeg-decoded pixels, encoder
  lengths for both encoders.
- **B**: libjpeg shim encode → bytes → pure decoder (`decode_jpeg_gray_pure`)
  vs libjpeg shim decode of the same bytes, pixel-exact counts/max/mean diffs;
  pure parser (`parse_basic_jpeg`) field checks on shim bytes.
- **C**: pure encoder → pure decoder vs libjpeg shim decode of the same bytes
  and vs original; pure parser field checks on pure-encoder bytes.

## 2. Results (real run)

Summary source: `verify/diffgray/last_run_summary.txt`.

### A. Pure encoder → libjpeg shim decode

- Shim decode of pure-encoder bytes: **288/288 status 0**, all dims
  `width×height`, `num_components=1`, `out_fmt=2` (8bppYCbCr400), written =
  `w*h` (206,688 pixels total).
- Decoded pixels vs original input: total abs diff 522,872; **mean abs diff
  2.5298**, **max abs diff 39**, 134,251/206,688 pixels differ. Worst case:
  64x48 `highfreq` `dark` q=75 (sum 19,809, max 39).
- Decoded pure-encoder pixels vs decoded libjpeg-encoder pixels (shim decode
  of both streams): total abs diff 152,760; **mean abs diff 0.7391**, **max
  abs diff 19**, 85,697 differing pixels; **56/288 cases exact**. Per-quality
  exact cases: q75=21, q85=16, q90=14, q95=5. Worst difference: 8x8
  `highfreq` `bright` q=75 (sum 400, max 19).
- Encoder length distribution: pure min=340, max=3427, mean=649.74; shim
  (libjpeg) min=336, max=3431, mean=636.28. Equal lengths in 69 cases, pure
  smaller in 72, pure larger in 147; **byte-identical outputs in 0/288 cases**.

### B. Shim libjpeg encode → pure decoder vs shim decode (all cases)

- Pure decoder valid shape (exact dims/pixel count) on shim bytes: **288/288**.
- **Byte-exact pixels: 288/288 cases** (all 206,688 pixels), **total abs diff
  0, max abs diff 0, differing pixels 0**. This is the full sweep of the
  JDCT_ISLOW exactness claim over all sizes (incl. odd 17x13 and 23x19),
  patterns, grayscale ranges, and q75/85/90/95.
- Pure parser (`parse_basic_jpeg`) on shim-encoded bytes: **288/288 valid**:
  frame dims/precision=8/1 component/id=1/1x1 sampling/tq=0, SOS ns=1
  Ss=0/Se=63/Ah=0/Al=0, ≥1 DQT with 64 values, ≥2 DHT with 16 counts and
  nonempty symbols, DRI=0, entropy bounds and EOI present.
- Pure parser on pure-encoder bytes: **288/288 valid** with the same checks.

### C. Pure encoder → pure decoder roundtrip vs shim decode

- Pure decoder of pure-encoder bytes valid shape: **288/288**.
- Versus libjpeg shim decode of the *same* pure-encoder bytes: **exact
  288/288 cases**, total abs diff 0, max abs diff 0, differing pixels 0.
  (Consistent with B: the pure decoder matches libjpeg JDCT_ISLOW decode.)
- Versus original input through the pure roundtrip: total abs diff 522,872,
  mean abs diff 2.5298, max abs diff 39 (same as A, since both decoders agree
  byte-for-byte on pure-encoder bytes).

## 3. Anomalies / observations

- None of the structural constraints failed: all encodes status 0, all pure
  encodes `Some`, all dims/pixel counts correct, all parses valid, all pure
  decodes succeed.
- The only notable divergence is between the *encoders*: pure-encoder JPEG
  bytes are never byte-identical to libjpeg-turbo's bytes (0/288), with modest
  decoded-pixel differences (max 19, mean 0.7391 overall; largest at q75
  high-frequency content). This is confined to the encoding path (DCT rounding
  / quantization and encoder choices); both streams are valid baseline
  grayscale JPEGs accepted by libjpeg and the pure parser.
- The pure decoder is byte-exact against libjpeg-turbo's shim decode on every
  sample: both on all 288 libjpeg-encoded streams (B) and on all 288
  pure-encoded streams (C).

## 4. Conclusion

Pure `jpeggraydec` matches libjpeg-turbo JDCT_ISLOW byte-for-byte across all
288 tested streams (both encoder sources). Pure `jpeggrayenc` emits valid,
libjpeg-decodable baseline grayscale JPEGs across all tested sizes, patterns
and qualities, with bounded pixel error vs original and small bounded
difference vs libjpeg's own encode; `jpegmulti` parses both encoders' output
fields correctly. The `verify/diffgray` unproved harness exits 0 and is
reproducible via `verify/diffgray/run.sh`.
