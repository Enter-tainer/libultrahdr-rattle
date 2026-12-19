# libultrahdr in Rattle — survey & plan (not locked)

Source: google/libultrahdr @ e9d95e2 (shallow clone at ~/projects/libultrahdr), 2026-12-18.

## What libultrahdr is

~17k LOC C++ under lib/, public C API in ultrahdr_api.h (941 lines).
Turns {HDR, SDR} pair into a backward-compatible file: SDR base image (JPEG / HEIF / AVIF)
+ gain map image (greyscale, 1/2/3 channels) + gain map metadata (ISO 21496-1).
Decoding: base + gain map + metadata (+ display max boost) -> SDR / HDR PQ / HDR HLG / HDR linear.

### Modules (lib/src)
- ultrahdr_api.cpp      2640  public API state machine (encoder/decoder contexts, setters, validation)
- jpegr.cpp             3229  core encoder/decoder pipelines (JPEG path)
- gainmapmath.cpp       1815  color math: sRGB/P3/BT.2100 transfer (OETF/invOETF, PQ, HLG), YUV<->RGB,
                              pixel format accessors, gain map compute + apply, tone mapping, LUTs
- jpegrutils.cpp         958  EXIF/XMP/GContainer parsing, gain map metadata serialize/parse
- gainmapmetadata.cpp    472  uhdr_gainmap_metadata <-> ISO 21496-1 fields, scaling
- jpegdecoderhelper.cpp  610  wrap libjpeg (decode base/gain map, parse dims/ICC/EXIF)
- jpegencoderhelper.cpp  311  wrap libjpeg (encode)
- icc.cpp                751  ICC profile generation/parsing (PQ/HLG/P3/709 profiles, CICP)
- editorhelper.cpp       541  rotate / mirror / crop / resize / composite
- agtm.cpp               204  Apple gain map metadata (AGTM) support
- multipictureformat.cpp  87  MPF (Multi-Picture Format) box parser/writer
- heifultrahdr.cpp       898  HEIF container path (libheif + libde265/libx265 ...)
- avifultrahdr.cpp       898  AVIF container path (libavif + aom)
- dsp/arm/*                    NEON kernels (gainmapmath_neon, editorhelper_neon)
- gpu/*                        OpenCL/GL fast paths for apply-gainmap / editor ops

### External deps
libjpeg-turbo (JPEG entropy codec), zlib, libheif/libavif (+ codecs), GL/OpenCL for gpu path.

## Feature surface (from ultrahdr_api.h)
- Encoder scenarios API-0..4 (README): HDR raw only (tone map hdr->sdr), HDR+SDR raw, HDR+SDR raw+compressed SDR,
  HDR raw + compressed SDR, compressed SDR + compressed gainmap + metadata (remux only).
- Settings: quality, gainmap scale factor, multi-channel gainmap, gamma, min/max content boost,
  target display peak brightness, preset (realtime/best quality), output format (JPG/HEIF/AVIF), EXIF.
- Decoder: probe metadata, set output format (RGBA8888, P010, RGBA1010102, RGBAHalfFloat),
  set display max boost, apply gain map, get gainmap / metadata / EXIF / ICC.
- Raw image formats: P010, YCbCr 420/422/440/444/411/410 (8/10-bit), 400, RGBA8888, RGBA1010102, RGBAF16, RGB888.
- Color gamuts: BT.709, DISPLAY_P3, BT.2100; transfers: LINEAR, HLG, PQ, SRGB; ranges: limited/full.

## Draft spec shape (AnTT)

1. Math model (real numbers):
   - color types, transfer functions (srgb/pq/hlg OETF & inverse), gamut matrices, YUV<->RGB.
   - gain map: compute_gain_map(hdr, sdr, params) and apply_gain_map(base, gm, metadata, display_boost),
     per ISO 21496-1 / Android HDR image format formulas.
   - tone mapping hdr->sdr (encoder API-0), metadata scaling, gamma, offsets, capacity min/max.
2. Serialization/format model:
   - ISO 21496-1 metadata: bytes <-> fields (rationals with common denominator), round-trip theorem.
   - GContainer XMP, MPF index, EXIF passthrough, ICC profiles: parse(build(x)) = x.
3. Safety contracts (Rattle):
   - total, no panic, bounds on plane sizes/strides/format combinations, validated params, error codes on bad input.
4. Implementation & refinement:
   - float/fixed implementation, proof implementation == spec within stated error bound (or exact for integer paths).
   - optimizations (SIMD, LUT, fixed point) proven bit-identical to scalar reference.
5. End-to-end:
   - encode/decode round-trip: decode(encode(hdr, sdr)) matches hdr within a bound derived from quantization + JPEG loss,
     or exact at the level of the lossless gain map pipeline.

## Open scope questions
- Boundary with external codecs: libjpeg / libheif / libavif (FFI axioms) vs own JPEG codec in Rattle.
- Equivalence criterion: math-formula spec + error bound, or bit-exact with libultrahdr output.
- Container formats: JPEG path first, HEIF/AVIF later?
- GPU path (OpenCL/GL): out of scope (host-specific)?
