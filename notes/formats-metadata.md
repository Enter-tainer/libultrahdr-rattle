# libultrahdr metadata & container formats — byte-level notes

Repo root: `/home/mgt/projects/libultrahdr` (read-only while extracting). All paths below are
relative to that root. Citations are `file:line` ranges. This file is a source-reading spec,
not an implementation: where the source is ambiguous, the ambiguity is called out explicitly.

Shorthand used in this note:

- `u8`, `u16`, `u32`, `s32` are byte-aligned integers. Unless a layout says otherwise, multi-byte
  fields in serialized metadata/ICC/MPF are **big-endian** (this is done explicitly by the writers).
- `C` is the number of encoded gain-map channels: `1` when all channels are identical, else `3`.
- “Fraction stream” means the ISO/IEC 21496-1 gain-map metadata byte stream of
  `lib/src/gainmapmetadata.cpp`.

---

## 1. Gain-map metadata data model

### 1.1 Public / float descriptors

- `uhdr_gainmap_metadata_t` (public C struct) has 3-element float arrays
  `max_content_boost[3]`, `min_content_boost[3]`, `gamma[3]`, `offset_sdr[3]`, `offset_hdr[3]`,
  plus scalar floats `hdr_capacity_min`, `hdr_capacity_max`, and `int use_base_cg`.
  All values are in **linear** scale; this differs from XMP where boost/capacity are stored in
  log2 space (`ultrahdr_api.h:265-283`, `lib/include/ultrahdr/ultrahdr.h:92-98`).
- `uhdr_gainmap_metadata_ext_t` derives from `uhdr_gainmap_metadata`, adds
  `std::string version`, and has `are_all_channels_identical()` comparing the five float arrays
  channel-wise (`lib/include/ultrahdr/ultrahdrcommon.h:227-257`).
- The current format version string is `kJpegrVersion = "1.0"` (`lib/include/ultrahdr/ultrahdrcommon.h:475`);
  `applyGainMap` rejects any other metadata version (`lib/src/jpegr.cpp:1792-1800`).

### 1.2 Fraction descriptor (`uhdr_gainmap_metadata_frac`)

Struct fields and defaults (`lib/include/ultrahdr/gainmapmetadata.h:25-44`):

| Field | Type | Default |
|---|---|---|
| `gainMapMinN[3]` | `int32_t` | `{0,0,0}` |
| `gainMapMinD[3]` | `uint32_t` | `{1,1,1}` |
| `gainMapMaxN[3]` | `int32_t` | `{1,1,1}` |
| `gainMapMaxD[3]` | `uint32_t` | `{1,1,1}` |
| `gainMapGammaN[3]` | `uint32_t` | `{1,1,1}` |
| `gainMapGammaD[3]` | `uint32_t` | `{1,1,1}` |
| `baseOffsetN[3]` | `int32_t` | `{0,0,0}` |
| `baseOffsetD[3]` | `uint32_t` | `{1,1,1}` |
| `alternateOffsetN[3]` | `int32_t` | `{0,0,0}` |
| `alternateOffsetD[3]` | `uint32_t` | `{1,1,1}` |
| `baseHdrHeadroomN` | `uint32_t` | `0` |
| `baseHdrHeadroomD` | `uint32_t` | `1` |
| `alternateHdrHeadroomN` | `uint32_t` | `1` |
| `alternateHdrHeadroomD` | `uint32_t` | `1` |
| `backwardDirection` | `bool` | `false` |
| `useBaseColorSpace` | `bool` | `true` |

Flags masks (`lib/include/ultrahdr/gainmapmetadata.h:20-21`):

- `kIsMultiChannelMask = 1 << 7` (`0x80`)
- `kUseBaseColorSpaceMask = 1 << 6` (`0x40`)

`allChannelsIdentical()` compares all ten per-channel N/D arrays across channels 0, 1, 2 only
(not the two headroom rationals) (`lib/src/gainmapmetadata.cpp:101-112`).

### 1.3 Fraction ↔ float conversion

Fraction -> float (`lib/src/gainmapmetadata.cpp:341-392`):

- Requires non-null inputs.
- Every denominator checked non-zero (`baseHdrHeadroomD`, `alternateHdrHeadroomD`, and for all 3
  channels `gainMapMaxD`, `gainMapGammaD`, `gainMapMinD`, `baseOffsetD`, `alternateOffsetD`)
  (`:343-365`).
- Exact cross-multiplied range check per channel:
  `int64(maxN)*minD >= int64(minN)*maxD`; otherwise invalid (`:360-365`).
- `backwardDirection == true` is rejected with `UHDR_CODEC_UNSUPPORTED_FEATURE` (`:367-374`).
- Sets `to->version = "1.0"`, then for each of 3 channels:
  - `max_content_boost[i] = exp2((float)gainMapMaxN[i] / gainMapMaxD[i])`
  - `min_content_boost[i] = exp2((float)gainMapMinN[i] / gainMapMinD[i])`
  - `gamma[i] = (float)gainMapGammaN[i] / gainMapGammaD[i]`
  - `offset_sdr[i] = (float)baseOffsetN[i] / baseOffsetD[i]`
  - `offset_hdr[i] = (float)alternateOffsetN[i] / alternateOffsetD[i]`
  - scalars: `hdr_capacity_max = exp2(alternateHdrHeadroomN / alternateHdrHeadroomD)`,
    `hdr_capacity_min = exp2(baseHdrHeadroomN / baseHdrHeadroomD)`
  - `use_base_cg = useBaseColorSpace`
  (`:376-389`).
- Returns `uhdr_validate_gainmap_metadata_descriptor(to)` result (`:391`).

Float -> fraction (`lib/src/gainmapmetadata.cpp:394-470`):

- `to->backwardDirection = false`, `to->useBaseColorSpace = from->use_base_cg` (`:405-406`).
- `isSingleChannel = from->are_all_channels_identical()`; loop over 1 or 3 channels (`:430-444`):
  - signed rational for `log2(max_content_boost[i])`, `log2(min_content_boost[i])`,
    `offset_sdr[i]`, `offset_hdr[i]`
  - unsigned rational for `gamma[i]`
  - unsigned rational for `log2(hdr_capacity_min)` and `log2(hdr_capacity_max)` outside the loop
    (`:463-467`).
- If single channel, copies channel 0 into channels 1 and 2 (`:446-461`).
- Rational conversion uses continued fractions with max 39 iterations and max numerator
  `INT32_MAX` (signed) or `UINT32_MAX` (unsigned); negative values only allowed for signed
  conversion (`lib/src/gainmapmath.cpp:1748-1813`). Note `floatToUnsignedFractionImpl` rejects
  `v < 0`, `NaN`, `v > maxNumerator` (`:1749-1757`).

### 1.4 Float metadata validation

`uhdr_validate_gainmap_metadata_descriptor` (`lib/src/ultrahdr_api.cpp:533-605`) requires, per
channel `i` in `0..2`:

- all floats finite (not NaN/inf): `min_content_boost`, `max_content_boost`, `offset_sdr`,
  `offset_hdr`, `hdr_capacity_min`, `hdr_capacity_max`, `gamma` (`:542-557`);
- `max_content_boost[i] >= min_content_boost[i]` (`:558-564`);
- `min_content_boost[i] > 0` (`:565-571`);
- `gamma[i] > 0` (`:572-576`);
- `offset_sdr[i] >= 0` and `offset_hdr[i] >= 0` (`:577-588`);
- `hdr_capacity_max > hdr_capacity_min` and `hdr_capacity_min >= 1` (`:589-600`).
  Return code is `UHDR_CODEC_INVALID_PARAM` for any failure.

---

## 2. ISO/IEC 21496-1 fraction stream (`encodeGainmapMetadata`)

All facts in this section: `lib/src/gainmapmetadata.cpp` and
`tests/gainmapmetadata_test.cpp`.

### 2.1 Primitive codecs

Writer (`lib/src/gainmapmetadata.cpp:21-40`):

- `u8`: 1 literal byte.
- `u16`: `[value>>8 & 0xff, value & 0xff]` (big-endian).
- `u32` and `s32`: `[value>>24 & 0xff, value>>16 & 0xff, value>>8 & 0xff, value & 0xff]`
  (big-endian; two's complement bits for `s32`).

Reader (`lib/src/gainmapmetadata.cpp:42-99`):

- `streamReadU8` requires `pos < size`.
- `streamReadU16` requires at least 2 bytes remaining; value `(b0<<8)|b1`.
- `streamReadU32` / `streamReadS32` require at least 4 bytes remaining; value big-endian.
- All short reads return `UHDR_CODEC_MEM_ERROR` with `has_detail=1`.
- `decodeGainmapMetadata` uses `UHDR_ERR_CHECK` after every read (`lib/include/ultrahdr/ultrahdrcommon.h:124-130`).

### 2.2 Header and flags

Encoder validation happens **before any byte is appended** (`lib/src/gainmapmetadata.cpp:116-164`):

- null pointer -> `UHDR_CODEC_INVALID_PARAM`;
- `backwardDirection == true` -> `UHDR_CODEC_UNSUPPORTED_FEATURE`;
- `baseHdrHeadroomD == 0` or `alternateHdrHeadroomD == 0` -> invalid param;
- any channel's `gainMapMinD`, `gainMapMaxD`, `gainMapGammaD`, `baseOffsetD`,
  `alternateOffsetD` == 0 -> invalid param.

Header written (`lib/src/gainmapmetadata.cpp:168-174`):

| Offset | Size | Field | Value / encoding |
|---|---:|---|---|
| 0 | 2 | `min_version` | `u16 = 0x0000` |
| 2 | 2 | `writer_version` | `u16 = 0x0000` |
| 4 | 1 | `flags` | `u8` bitfield below |

Flags bitfield (`lib/include/ultrahdr/gainmapmetadata.h:20-21`,
`lib/src/gainmapmetadata.cpp:133-142,172-174,221-234`):

| Bit | Mask | Name | Writer behavior | Reader behavior |
|---:|---:|---|---|---|
| 7 | `0x80` | multi-channel | set iff `channelCount == 3` (`:135-139`) | `channelCount = ((flags & 0x80) != 0) ? 3 : 1` (`:223`) |
| 6 | `0x40` | use base color space | set iff `useBaseColorSpace` (`:140-142`) | stored in `useBaseColorSpace` (`:232`) |
| 5..4 | `0x30` | reserved | always 0 | ignored |
| 3 | `0x08` | legacy/common denominator | **always 0** (reserved by ISO/IEC 21496-1 per comment; encoder always emits independent pairs) (`:172-174`) | selects legacy layout when set (`:234-264`) |
| 2 | `0x04` | backward direction | encoder rejects `backwardDirection` before writing (`:125-131`) | stored in `backwardDirection` (`:233`); later rejected by float conversion (`:367-374`) |
| 1..0 | `0x03` | reserved | always 0 | ignored |

Tested invariants:

- flags byte is byte index 4 (`tests/gainmapmetadata_test.cpp:436-441`);
- encoder output always has bit 3 clear (`tests/gainmapmetadata_test.cpp:413-442,498-501`);
- encoded legacy bit 3 stream decodes (`tests/gainmapmetadata_test.cpp:453-474`);
- setting bit 2 survives decode into `backwardDirection` but float conversion rejects it
  (`tests/gainmapmetadata_test.cpp:275-287`);
- rejected metadata leaves caller's `std::vector<uint8_t>` byte-for-byte untouched
  (`tests/gainmapmetadata_test.cpp:263-273,549-558`).

Decoder checks `min_version == 0`, otherwise `UHDR_CODEC_UNSUPPORTED_FEATURE`; `writer_version`
is read but not range-checked (`lib/src/gainmapmetadata.cpp:207-220`).

### 2.3 Layout A: independent fraction pairs (current writer, flags bit 3 = 0)

Byte layout (`lib/src/gainmapmetadata.cpp:176-191` writer; `:265-281` reader). All fields are
big-endian. There are `C ∈ {1,3}` channel records, each **40 bytes**:

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 2 | u16 | `min_version` (= 0) |
| 2 | 2 | u16 | `writer_version` (= 0) |
| 4 | 1 | u8 | flags |
| 5 | 4 | u32 | `baseHdrHeadroomN` |
| 9 | 4 | u32 | `baseHdrHeadroomD` |
| 13 | 4 | u32 | `alternateHdrHeadroomN` |
| 17 | 4 | u32 | `alternateHdrHeadroomD` |
| 21 + 40·c | 4 | s32 | `gainMapMinN[c]` |
| 25 + 40·c | 4 | u32 | `gainMapMinD[c]` |
| 29 + 40·c | 4 | s32 | `gainMapMaxN[c]` |
| 33 + 40·c | 4 | u32 | `gainMapMaxD[c]` |
| 37 + 40·c | 4 | u32 | `gainMapGammaN[c]` |
| 41 + 40·c | 4 | u32 | `gainMapGammaD[c]` |
| 45 + 40·c | 4 | s32 | `baseOffsetN[c]` |
| 49 + 40·c | 4 | u32 | `baseOffsetD[c]` |
| 53 + 40·c | 4 | s32 | `alternateOffsetN[c]` |
| 57 + 40·c | 4 | u32 | `alternateOffsetD[c]` |

Total size: `21 + 40·C` bytes = **61 bytes** for 1 channel, **141 bytes** for 3 channels.
The test vectors assert these sizes (`tests/gainmapmetadata_test.cpp:186-204`), and the offsets
`5..8`, `9..12`, `21..24`, `25..28` are called out in the test comments
(`tests/gainmapmetadata_test.cpp:507-524`).

Writer loops `c = 0 .. channelCount-1` where `channelCount = allChannelsIdentical() ? 1 : 3`
(`lib/src/gainmapmetadata.cpp:135,180-191`). When the decoder sees `C == 1`, after validating it
copies all per-channel fields from channel 0 into channels 1 and 2 (`lib/src/gainmapmetadata.cpp:307-319`).
For `C == 1`, flags bit 7 is 0; for `C == 3`, bit 7 is 1.

Zero-denominator checks after decoding (both layouts) reject any zero headroom/channel
denominator with `UHDR_CODEC_INVALID_PARAM` (`lib/src/gainmapmetadata.cpp:284-305`; tests:
`tests/gainmapmetadata_test.cpp:476-526`).

Test vectors in Layout A (exact bytes are literals in `tests/gainmapmetadata_test.cpp:119-165`):

| Test vector | Bytes | Flags | `useBaseColorSpace` | Channels | Test assertions |
|---|---:|---:|---|---:|---|
| `kSingleEqualDenominators` | 61 | `0x40` | true | 1 | `:119-126,186-189` |
| `kSingleMixedDenominators` | 61 | `0x00` | false | 1 | `:128-135,191-194` |
| `kThreeEqualDenominators` | 141 | `0xC0` | true | 3 | `:137-150,196-199` |
| `kThreeMixedDenominators` | 141 | `0xC0` | true | 3 | `:152-165,201-204` |

Annotated `kSingleEqualDenominators` (`tests/gainmapmetadata_test.cpp:119-126`):

- bytes `0..3 = 00 00 00 00` (min/writer versions);
- byte `4 = 0x40` (single-channel independent layout, `useBaseColorSpace=true`);
- `baseHdrHeadroom = 0/64` (`00000000 00000040` at 5..12);
- `alternateHdrHeadroom = 192/64` (`000000c0 00000040` at 13..20);
- channel 0: `min=-64/64`, `max=128/64`, `gamma=64/64`, `baseOffset=1/64`,
  `alternateOffset=2/64` (fields at 21,25,29,33,37,41,45,49,53,57).

The test constructs that vector in `singleEqualDenominators()` at
`tests/gainmapmetadata_test.cpp:56-67`; `singleMixedDenominators()` at `:69-89`;
three-channel variants at `:91-108`.

Malformed-ratio rejection tests (`tests/gainmapmetadata_test.cpp:366-410`) check:

- `max_content_boost < min_content_boost` via exact rational cross-multiplication, even when
  the floats would round to the same value (`:400-409`);
- inverted `hdr_capacity_max <= hdr_capacity_min` (`:392-398);
- all return `UHDR_CODEC_INVALID_PARAM` from `gainmapMetadataFractionToFloat` (`:389-390`).

### 2.4 Layout B: legacy compact/common-denominator stream (decoder only, flags bit 3 = 1)

When `flags & 0x08 != 0`, decoder reads `commonDenominator` once and assigns it to every
denominator (`lib/src/gainmapmetadata.cpp:234-264`):

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 2 | u16 | `min_version` (= 0) |
| 2 | 2 | u16 | `writer_version` |
| 4 | 1 | u8 | flags (bit 3 set; bit 7 gives C) |
| 5 | 4 | u32 | `commonDenominator` (must be non-zero) |
| 9 | 4 | u32 | `baseHdrHeadroomN` (D = common) |
| 13 | 4 | u32 | `alternateHdrHeadroomN` (D = common) |
| 17 + 20·c | 4 | s32 | `gainMapMinN[c]` (D = common) |
| 21 + 20·c | 4 | s32 | `gainMapMaxN[c]` (D = common) |
| 25 + 20·c | 4 | u32 | `gainMapGammaN[c]` (D = common) |
| 29 + 20·c | 4 | s32 | `baseOffsetN[c]` (D = common) |
| 33 + 20·c | 4 | s32 | `alternateOffsetN[c]` (D = common) |

Total size: `17 + 20·C` bytes = **37 bytes** for 1 channel and **77 bytes** for 3 channels.
Exact vectors:

- `kLegacySingleEqualDenominators` = 37 bytes, flags `0x48`, common denominator 64
  (`tests/gainmapmetadata_test.cpp:167-172`; decode assertions `:206-230`);
  bytes: `00 00 00 00 48 00 00 00 40 00 00 00 00 00 00 00 c0 ff ff ff c0 00 00 00 80 00 00 00 40 00 00 00 01 00 00 00 02`.
- `kLegacyThreeEqualDenominators` = 77 bytes, flags `0xC8`, common denominator 64
  (`tests/gainmapmetadata_test.cpp:174-182`; decode assertions `:232-261`).

A synthetic legacy stream with bit 3 and common denominator 1000 is decoded in
`tests/gainmapmetadata_test.cpp:453-474`; a legacy stream with common denominator 0 is rejected
with `UHDR_CODEC_INVALID_PARAM` in `tests/gainmapmetadata_test.cpp:528-547`.

### 2.5 Encoder zero-denominator behavior

`encodeGainmapMetadata` rejects zero headroom denominators and zero per-channel denominators
before writing any bytes (`lib/src/gainmapmetadata.cpp:125-164`). Tests cover:

- zero `baseHdrHeadroomD`: `tests/gainmapmetadata_test.cpp:444-451`;
- each of the five channel denominator fields individually: `tests/gainmapmetadata_test.cpp:560-607`;
- no partial bytes appended on rejection: `tests/gainmapmetadata_test.cpp:549-558`.

---

## 3. JPEGR container (JPEG multi-image stream)

### 3.1 Compile-time presence of XMP/ISO records

The JPEG writer emits XMP APP1 and/or ISO APP2 blocks depending on build macros:

- `UHDR_WRITE_XMP` -> `kWriteXmpMetadata = true`; otherwise false
  (`lib/src/jpegr.cpp:52-56`).
- `UHDR_WRITE_ISO` -> `kWriteIso21496_1Metadata = true`; otherwise false
  (`lib/src/jpegr.cpp:57-61`).
- At least one must be enabled (`static_assert`, `lib/src/jpegr.cpp:66-67`).
- CMake defaults: `UHDR_WRITE_XMP` FALSE, `UHDR_WRITE_ISO` TRUE (`CMakeLists.txt:76-77`);
  Android.bp defines both (`Android.bp:39-40`).

The byte-level stream shape (comments at `lib/src/jpegr.cpp:1174-1218`):

```
SOI  (ff d8)
[optional APP1 EXIF]        ff e1 | len=2+len(exif)   | EXIF payload
[required APP1 XMP]         ff e1 | len=2+29+len(XMP) | "http://ns.adobe.com/xap/1.0/\0" | XML
[optional APP2 ICC]         ff e2 | len=2+len(ICC)    | ICC payload (incl. ICC_PROFILE\0 + chunk hdr)
[required APP2 ISO primary] ff e2 | len=2+28+4        | "urn:iso:std:iso:ts:21496:-1\0" | 00 00 00 00
[required APP2 MPF]         ff e2 | len=2+86         | MPF block (86 bytes)
base JPEG scan-data reachable at SOS (ff da) through EOI (ff d9)
secondary/gain-map JPEG:
SOI (ff d8)
[required APP1 XMP]         ff e1 ... same namespace prefix
[required APP2 ISO full]    ff e2 ... same namespace prefix | full fraction stream
gain-map JPEG body copied from source offset 2 to end (includes EOI)
```

Exact writer sequence is in `JpegR::appendGainMap` (`lib/src/jpegr.cpp:1219-1538`). Important
consequences of the implementation:

- Primary image starts with `FF D8` (`lib/src/jpegr.cpp:1334-1338`).
- If base JPEG starts with `FF E0`, the entire APP0 segment is copied right after SOI, at
  offset 2, before EXIF/XMP/ICC/ISO (`lib/src/jpegr.cpp:1340-1352`). The base copy loop then
  skips the original APP0 (`:1422-1426`).
- EXIF APP1 payload is written as raw `pExif->data` of length `pExif->data_sz`; segment length
  field is `2 + pExif->data_sz` (`lib/src/jpegr.cpp:1354-1364`). The payload must include the
  `Exif\0\0` prefix if parser detection is desired (`lib/src/jpegdecoderhelper.cpp:39-41,276-278`).
- XMP APP1 length field is `2 + 29 + strlen(xmp_xml)`; payload is the 29-byte namespace
  `"http://ns.adobe.com/xap/1.0/\0"` followed immediately by XML text (`lib/src/jpegr.cpp:1366-1378`
  for primary; `:1504-1515` for gain-map XMP). The namespace source is
  `kXmpNameSpace` (`lib/src/jpegr.cpp:63`), and `xmpNameSpaceLength = kXmpNameSpace.size() + 1 = 29`
  (`:1243`; comments at `:1256-1258,1272-1274`).
- ICC APP2: length field = `icc_size + 2`; payload is `pIcc` bytes verbatim; `pIcc` includes
  the `"ICC_PROFILE\0"` + 2-byte chunk header (`lib/src/jpegr.cpp:1380-1390`; see §6.1).
- Primary ISO APP2: length field = `2 + 28 + 4 = 34`; payload = 28-byte namespace
  `"urn:iso:std:iso:ts:21496:-1\0"` followed by four zero bytes `00 00 00 00`
  (min_version 0, writer_version 0, no flags/body) (`lib/src/jpegr.cpp:1392-1407`).
- Base marker copy loop preserves all non-APPn marker segments (DQT/SOF/DHT/etc.) byte-for-byte
  until SOS; it drops APP0..APP15 except APP13 (`0xED`), which is copied through
  (`lib/src/jpegr.cpp:1409-1460`; OOB guards at `:1449-1452`). It requires finding `FF DA`
  (SOS); otherwise it returns `UHDR_CODEC_INVALID_PARAM` (`:1462-1471`).
- MPF APP2 is inserted immediately before SOS (`lib/src/jpegr.cpp:1473-1493`):
  - length field = `2 + calculateMpfSize() = 2 + 86 = 88` (`0x0058`);
  - first 8 segment bytes are `ff e2 00 58 4d 50 46 00` (comment at `:1482`);
  - followed by the 86-byte MPF block from `generateMpf` (§5).
  - `primary_image_size = pos + 2 + length + (base_size - sos_offset)` (`:1478-1480`);
  - `secondary_image_offset = primary_image_size - pos - 8` (`:1481-1485`);
  - `generateMpf(primary_image_size, 0, secondary_image_size, secondary_image_offset)` (`:1486-1487`).
- After MPF, the bytes from base `sos_offset` through end of base (`base_size - sos_offset`) are
  copied verbatim; this includes SOS, entropy-coded data and EOI of primary (`:1495-1497`).
- Gain-map/secondary image then starts with its own `FF D8` (`:1499-1502`), followed by XMP APP1
  (`:1504-1515`) and full ISO APP2 (`:1517-1528`), then the gain-map JPEG body copied from
  `gainmap_compressed->data + 2` for `data_sz - 2` bytes (thus excluding the source SOI but
  including its EOI) (`:1530-1535`). Final `dest->data_sz = pos` (`:1534-1535`).
- `secondary_image_size` included in the primary XMP `Item:Length` is calculated as:
  gain-map JPEG `data_sz`, plus (if XMP) `2 + xmp_secondary_length`, plus (if ISO)
  `2 + iso_secondary_length` (`lib/src/jpegr.cpp:1278-1284`).
- In XMP mode `appendGainMap` rejects `use_base_cg == false` and rejects non-identical channels
  with `UHDR_CODEC_UNSUPPORTED_FEATURE` (`lib/src/jpegr.cpp:1224-1241`). Comment notes XMP
  metadata cannot signal multichannel metadata (`lib/src/jpegr.cpp:1066`).

### 3.2 Decoder marker extraction and metadata selection

JPEG marker constants in decoder (`lib/src/jpegdecoderhelper.cpp:25-28`):
`APP0=0xE0`, `APP1=0xE1`, `APP2=0xE2`, `APP13=0xED`.

Payload signatures (`lib/src/jpegdecoderhelper.cpp:30-46`):

- ICC: `"ICC_PROFILE\0"` (12 bytes incl. NUL, `kICCSig`).
- XMP: `"http://ns.adobe.com/xap/1.0/\0"` (29 bytes incl. NUL, `kXmpNameSpace`).
- EXIF: `"Exif\0\0"` (6 bytes, `kExifIdCode`).
- ISO 21496-1: `"urn:iso:std:iso:ts:21496:-1\0"` (28 bytes incl. NUL, `kIsoMetadataNameSpace`).

Decode flow (`lib/src/jpegdecoderhelper.cpp:121-178,258-296`):

- libjpeg saves APP0, APP1, APP2, APP13 markers (`:258-262`).
- `jpeg_extract_marker_payload` copies each marker's `marker->data` into separate buffers when
  the marker code matches and payload starts with the signature (`:121-141,273-296`).
- Stored buffers are: `mXMPBuffer`, `mEXIFBuffer`, `mICCBuffer`, `mIsoMetadataBuffer`
  (`lib/include/ultrahdr/jpegdecoderhelper.h:104-126,146-160`). The XMP/ISO/ICC buffers retain
  their full namespace/identifier prefix; EXIF buffer retains `"Exif\0\0"`.
- `mExifPayLoadOffset` is computed by rescanning raw bytes with `findMarkerPayloadOffset`
  (`lib/src/jpegdecoderhelper.cpp:143-178,279-291`), which starts at SOI (requires `ff d8` at
  0,1), walks JPEG segments, skips fill `0xFF` bytes, rejects `0xD9`/`0xDA`, reads 16-bit
  segment length at `pos..pos+1` and matches marker code + payload bytes (`:148-177`).
- `getEXIFPos()` returns the payload offset excluding marker and length field; `-1` if absent
  (`lib/include/ultrahdr/jpegdecoderhelper.h:128-132,160`).

Metadata extraction and precedence (`lib/src/jpegr.cpp:1569-1603`):

- `parseGainMapMetadata(iso_data, iso_size, xmp_data, xmp_size, exif_data, exif_size, out)`:
  - if `iso_size > 0`: requires `iso_size >= kIsoNameSpace.size()+1 = 27+1 = 28`;
    constructs `iso_vec` by copying bytes from offset `kIsoNameSpace.size()+1 = 28`
    (i.e. after the 27-byte ISO namespace plus its NUL) to end; decodes fraction stream;
    converts to float (`:1572-1590`);
  - else if `xmp_size > 0`: calls `getMetadataFromXMP(xmp_data, xmp_size, exif_data, exif_size, out)`
    (`:1591-1592`);
  - else returns `UHDR_CODEC_INVALID_PARAM` (`:1593-1600`).
- In `decodeJPEGR`, metadata is parsed from the **gain-map JPEG** decoder’s ISO/XMP buffers and
  the **primary JPEG** decoder’s EXIF buffer (`lib/src/jpegr.cpp:1633-1639`).
- Thus the primary’s 4-byte ISO block is only a version-bearing placeholder; the full fraction
  stream resides in the gain-map image’s APP2 ISO block (§3.1).
- Documented precedence: ISO block preferred over XMP if both exist
  (`lib/include/ultrahdr/ultrahdrcommon.h:488-491`).

### 3.3 Multi-image container extraction

`JpegR::extractPrimaryImageAndGainMap` (`lib/src/jpegr.cpp:2157-2234`):

- Runs `JpegScanner` with `jpeg_info_builder.SetImageLimit(2)` (`:2164-2173`).
- `image_ranges[0]` = primary image byte range, `image_ranges[1]` = gain-map image byte range;
  returns pointers/lengths into original buffer (`:2199-2225`).
- No gain map (`image_ranges.size()==1`) -> `UHDR_CODEC_INVALID_PARAM` (`:2204-2211`).
- If `require_mpf_association` (used by `getJPEGRInfoForProbe`, `lib/src/jpegr.cpp:1541-1549`),
  validates MPF association with `hasValidMpfAssociation` (`:2213-2220`); otherwise legacy
  `getJPEGRInfo` does not require it (`:1541-1544,1556-1557`).

---

## 4. GContainer XMP metadata

### 4.1 Namespaces and names

Literal URIs/prefixes (`lib/src/jpegrutils.cpp:426-476`):

| Purpose | URI | Prefix | Names used |
|---|---|---|---|
| Container | `http://ns.google.com/photos/1.0/container/` | `Container` | `Container:Directory`, `Container:Item` |
| Item | `http://ns.google.com/photos/1.0/container/item/` | `Item` | `Item:Length`, `Item:Mime`, `Item:Semantic` |
| Gain map | `http://ns.adobe.com/hdr-gain-map/1.0/` | `hdrgm` | `hdrgm:Version`, `hdrgm:GainMapMin`, `hdrgm:GainMapMax`, `hdrgm:Gamma`, `hdrgm:OffsetSDR`, `hdrgm:OffsetHDR`, `hdrgm:HDRCapacityMin`, `hdrgm:HDRCapacityMax`, `hdrgm:BaseRenditionIsHDR` |

Semantic values (`lib/src/jpegrutils.cpp:445-448`): `Primary`, `GainMap`, `image/jpeg`.
Apple XMP element names (`lib/src/jpegrutils.cpp:475-476`): `HDRGainMapVersion`,
`HDRGainMapHeadroom`.

### 4.2 Primary-image XMP packet (GContainer directory)

Generated by `generateXmpForPrimaryImage(secondary_image_length, metadata)`
(`lib/src/jpegrutils.cpp:892-929`; commented example `lib/include/ultrahdr/jpegrutils.h:89-130`).
Exact element/attribute tree:

- `x:xmpmeta` with `xmlns:x="adobe:ns:meta/"` and `x:xmptk="Adobe XMP Core 5.1.2"` (`:899-901`);
- `rdf:RDF` with `xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#"` (`:902-903`);
- `rdf:Description` with:
  - `xmlns:Container="http://ns.google.com/photos/1.0/container/"`;
  - `xmlns:Item="http://ns.google.com/photos/1.0/container/item/"`;
  - `xmlns:hdrgm="http://ns.adobe.com/hdr-gain-map/1.0/"`;
  - attribute `hdrgm:Version = metadata.version` (currently `"1.0"`);
  (`:904-908`);
- `Container:Directory` containing `rdf:Seq` (`:910`);
- first `rdf:li` with `rdf:parseType="Resource"` containing
  `Container:Item` with `Item:Semantic="Primary"`, `Item:Mime="image/jpeg"`
  (`:912-917`);
- second `rdf:li` with `rdf:parseType="Resource"` containing
  `Container:Item` with `Item:Semantic="GainMap"`, `Item:Mime="image/jpeg"`,
  `Item:Length="<secondary_image_length>"` (`:919-924`).

The primary XMP is the directory mapping the two JPEG images; the gain-map image length is the
decimal string of the `secondary_image_size` value described in §3.1.

### 4.3 Gain-map-image XMP packet (hdrgm attributes)

Generated by `generateXmpForSecondaryImage(metadata)` (`lib/src/jpegrutils.cpp:931-955`;
commented example `lib/include/ultrahdr/jpegrutils.h:140-157`):

- `x:xmpmeta` (`xmlns:x="adobe:ns:meta/"`, `x:xmptk="Adobe XMP Core 5.1.2"`), `rdf:RDF`,
  `rdf:Description` with `rdf:about=""` and `xmlns:hdrgm="http://ns.adobe.com/hdr-gain-map/1.0/"`
  (`:936-943`);
- attributes written in this order (`:944-952`):
  - `hdrgm:Version` = `metadata.version`
  - `hdrgm:GainMapMin` = `log2(metadata.min_content_boost[0])`
  - `hdrgm:GainMapMax` = `log2(metadata.max_content_boost[0])`
  - `hdrgm:Gamma` = `metadata.gamma[0]`
  - `hdrgm:OffsetSDR` = `metadata.offset_sdr[0]`
  - `hdrgm:OffsetHDR` = `metadata.offset_hdr[0]`
  - `hdrgm:HDRCapacityMin` = `log2(metadata.hdr_capacity_min)`
  - `hdrgm:HDRCapacityMax` = `log2(metadata.hdr_capacity_max)`
  - `hdrgm:BaseRenditionIsHDR` = `"False"` (exact capitalized string in writer).

Only channel 0 is emitted; XMP write path rejects non-identical channels
(`lib/src/jpegr.cpp:1234-1241`).

### 4.4 XMP parser behavior and defaults

`getMetadataFromXMP` (`lib/src/jpegrutils.cpp:659-890`):

- Requires `xmp_size >= nameSpace.size()+2 = 28+2 = 30` (`nameSpace` c-string has 28 chars;
  `size()` excludes its implicit NUL), verifies the first 28 bytes equal
  `"http://ns.adobe.com/xap/1.0/"`, then advances past `nameSpace.size()+1 = 29` wire bytes
  (28 chars + NUL) (`:661-685`).
- Strips the XML packet processing-instruction wrapper around the first `<` and last `>`, and
  trailing padding, before XML parsing (`:687-719`).
- XML parser errors return `UHDR_CODEC_ERROR`/`UNKNOWN_ERROR` (`:721-734`).
- Recognizes `rdf:Description` and hdrgm attribute names via handler (`:109-243,435-476`).
- Apple branch: if `HDRGainMapVersion` element was seen (`getIsApple()`), initializes:
  `version=kJpegrVersion`, `gamma=1`, `min_content_boost=1`, `offset_sdr=0`, `offset_hdr=0`,
  `hdr_capacity_min=1`, `use_base_cg=true` (`:736-747`).
  - maximum boost comes from `HDRGainMapHeadroom` element content parsed as float then
    `exp2(val)` (`:161-176,255-269,749-755`); if absent/missing, falls back to EXIF Apple
    headroom parser (`:756-761`); else returns `UHDR_CODEC_ERROR` (`:762-770`);
  - sets all 3 channels' `max_content_boost` to that value and `hdr_capacity_max` equal to it
    (`:751-761`).
- Standard branch required attributes (missing -> `UHDR_CODEC_ERROR`, `:782-806`):
  `hdrgm:Version`, `hdrgm:GainMapMax`, `hdrgm:HDRCapacityMax`.
- Defaults if optional attributes absent (`:807-861`):
  - `min_content_boost[0] = 1.0`
  - `gamma[0] = 1.0`
  - `offset_sdr[0] = 1.0f / 64.0f`
  - `offset_hdr[0] = 1.0f / 64.0f`
  - `hdr_capacity_min = 1.0`
  - if present but unparseable as float -> `UHDR_CODEC_ERROR`.
- Parsing conversions (`:255-365`):
  - `GainMapMax`, `GainMapMin`, `HDRCapacityMin`, `HDRCapacityMax`: stream-read float then
    `exp2(val)`;
  - `Gamma`, `OffsetSDR`, `OffsetHDR`: stream-read float directly.
- `BaseRenditionIsHDR`: accepted strings are `"False"` -> false, `"True"` -> true; missing ->
  false; `True` then produces `UHDR_CODEC_ERROR` (“hdr intent as base rendition is not
  supported”) (`:367-381,863-881`).
- Standard branch sets `metadata->use_base_cg = true` and copies channel 0 values to channels
  1 and 2 (`:882-888`); then calls `uhdr_validate_gainmap_metadata_descriptor` (`:889`).

### 4.5 Apple EXIF headroom fallback (`getExifAppleHeadroom`)

`lib/src/jpegrutils.cpp:527-657`:

- Output initialized to `0.0f` (`:528`).
- TIFF header location:
  - if `size >= 6` and prefix is `"Exif\0\0"`, TIFF header begins at offset 6 (`:531-547`);
  - else scans for `II*\0` (`0x49 0x49 0x2A 0x00`) or `MM\0*` (`0x4D 0x4D 0x00 0x2A`) at any
    offset and uses that offset (`:535-544`).
- If found, requires 4 bytes for byte order + magic; `isBigEndian = (exif[offset] == 'M')`;
  advances past 4-byte TIFF header (`:549-551`); reads `offsetToIfd` as u32 in TIFF endianness
  (`:553-554`).
- Apple maker-notes header constant is **14 bytes**:
  `{'A','p','p','l','e',' ','i','O','S',0x00,0x00,0x01,'M','M'}`
  (`:556-558`).
- IFD traversal: max 3 IFDs, each IFD:
  - starts at `tiffHeaderOffset + offsetToIfd`; reads 16-bit field count (`:565-578`);
  - each entry is 12 bytes: `tagId u16`, `dataFormat u16`, `numComponents u32`, `tagData u32`
    (`:580-588`);
  - `tagId == 0x8769` (Exif subIFD): next IFD offset = `tagData`, stop scanning current IFD
    (`:590-593`);
  - `tagId == 0x927c` (Maker Notes): if `tagData + 14` fits and `tagData` points to the Apple
    header bytes, next IFD = `tagData + 14`, switch to big-endian, enter maker-note mode
    (`:594-606`);
  - otherwise if in maker notes and `tagId == 33 || tagId == 48` and `dataFormat == 10`
    (SRATIONAL): reads a signed numerator `s32` and unsigned denominator `u32` from offset
    `(ifdOffset - 14) + tagData` in big-endian; stores `numerator/denominator` as `maker33`
    (tag 33) or `maker48` (tag 48) if denominator != 0 (`:607-628`);
  - next IFD pointer read at end of IFD if not already set (`:631-634`).
- If neither tag 33 nor 48 found, returns false (`:636-638`).
- Headroom calculation (`:640-656`):
  - if `maker33 < 1.0`:
    - `maker48 <= 0.01`: `stops = -20.0*maker48 + 1.8`
    - else: `stops = -0.101*maker48 + 1.601`
  - else:
    - `maker48 <= 0.01`: `stops = -70.0*maker48 + 3.0`
    - else: `stops = -0.303*maker48 + 2.303`
  - `*altHeadroom = pow(2.0, stops)`.

---

## 5. MPF (Multi-Picture Format) APP2 block

### 5.1 Constants and total size

`lib/include/ultrahdr/multipictureformat.h`:

- `USE_BIG_ENDIAN_IN_MPF` defaults to `true` (`:20-22`); writer emits big-endian marker/fields
  by default (`:24-33,31-35`).
- `kNumPictures = 2` (`:37`); `kMpEndianSize = 4` (`:38`); `kTagSerializedCount = 3` (`:39`);
  `kTagSize = 12` (`:40`).
- Tag type codes: `kTypeLong = 0x4`, `kTypeUndefined = 0x7` (`:42-43`).
- Signature `"MPF\0"` = `4D 50 46 00` (`:45`).
- Endian markers: LE `II*\0` = `{0x49,0x49,0x2A,0x00}`; BE `MM\0*` = `{0x4D,0x4D,0x00,0x2A}`
  (`:46-47`).
- Tags:
  - version `0xB000`, type `0x7`, count `4`, value `{'0','1','0','0'}` (`:49-53`);
  - number of images `0xB001`, type `0x4`, count `1` (`:55-57`);
  - MP entry `0xB002`, type `0x7`, entry size `16` (`:59-61`).
- MP entry attributes: format JPEG `0x000000`, primary type `0x030000` (`:63-64`).

Total block size (`lib/src/multipictureformat.cpp:14-22`):

```
4 (signature) + 4 (endian) + 4 (Index IFD offset) + 2 (tag count)
+ 3*12 (tags) + 4 (attribute IFD offset) + 2*16 (two MP entries) = 86 bytes
```

### 5.2 Byte layout of the 86-byte MPF block

Offsets are relative to the first `'M'` of `"MPF\0"` (i.e. immediately after the APP2 marker
and 2-byte length field). All multi-byte values are big-endian on the default writer path
(`lib/src/multipictureformat.cpp:24-84`, `lib/include/ultrahdr/multipictureformat.h:20-33`):

| Offset | Size | Value / field | Source |
|---:|---:|---|---|
| 0 | 4 | `4D 50 46 00` (`"MPF\0"`) | `lib/src/multipictureformat.cpp:30` |
| 4 | 4 | endian marker; default BE `4D 4D 00 2A`; LE alternative `49 49 2A 00` | `:31-35`, header `:46-47` |
| 8 | 4 | u32 `indexIfdOffset = 8` (relative to byte 4, i.e. TIFF header start; lands at block byte 12) | `:37-39` |
| 12 | 2 | u16 tag count `= 3` | `:41-42` |
| 14 | 2 | tag ID `0xB000` | `:45` |
| 16 | 2 | tag type `0x0007` (undefined) | `:46` |
| 18 | 4 | count `= 4` | `:47` |
| 22 | 4 | value bytes `30 31 30 30` (`"0100"`) | `:48` |
| 26 | 2 | tag ID `0xB001` | `:51` |
| 28 | 2 | tag type `0x0004` (LONG) | `:52` |
| 30 | 4 | count `= 1` | `:53` |
| 34 | 4 | value `2` (`kNumPictures`) | `:54`, header `:37` |
| 38 | 2 | tag ID `0xB002` | `:57` |
| 40 | 2 | tag type `0x0007` | `:58` |
| 42 | 4 | count `= 2*16 = 32` | `:59` |
| 46 | 4 | value `mpEntryOffset = 50` (relative to byte 4, lands at block byte 54) | `:60-65` |
| 50 | 4 | attribute IFD offset `= 0` | `:67-68` |
| 54 | 16 | MP entry 0 (primary) | `:70-75` |
| 70 | 16 | MP entry 1 (secondary/gain map) | `:77-82` |

MP entry field layout (16 bytes each; writer `:70-82`):

| Entry offset | Size | Field | Primary value | Secondary value |
|---:|---:|---|---|---|
| 0 | 4 | u32 attributes | `0x00030000` (`format JPEG | primary type 0x030000`) | `0x00000000` |
| 4 | 4 | u32 image size | `primary_image_size` | `secondary_image_size` |
| 8 | 4 | u32 image offset | `primary_image_offset` (passed `0` by `appendGainMap`) | `secondary_image_offset` |
| 12 | 2 | u16 dependent image 1 entry | `0` | `0` |
| 14 | 2 | u16 dependent image 2 entry | `0` | `0` |

Offset convention confirmed by writer arithmetic: all MPF offsets are relative to the start of
the TIFF header, which is block byte 4 (right after `"MPF\0"`):

- `indexIfdOffset = kMpEndianSize + sizeof(kMpfSig) = 8` points to block byte `4+8=12`
  (`lib/src/multipictureformat.cpp:37-39`).
- `mpEntryOffset` computed after writing the three tag headers:
  `getBytesWritten()=46`, `46 - 4 (sig) + 4 + 4 = 50`, points to block byte `4+50=54`
  (`lib/src/multipictureformat.cpp:60-65`).
- In `appendGainMap`, MPF block starts at `pos+4` (after `FF E2` and length) and TIFF header at
  `pos+8`; `secondary_image_offset = primary_image_size - pos - 8` points from `pos+8` to the
  secondary image start `primary_image_size` (`lib/src/jpegr.cpp:1473-1487`).

Segment placement and length: MPF APP2 is written immediately before SOS; `length = 2 + 86 = 88`
=> bytes `FF E2 00 58`, then MPF block starting `4D 50 46 00` (`lib/src/jpegr.cpp:1473-1492`;
comment `:1482`).

### 5.3 MPF parser validation (`hasValidMpfAssociation`)

`lib/src/jpegr.cpp:2032-2153`:

- Requires exactly 2 image ranges (`:2054-2055`); finds MPF JPEG segment via
  `info.GetSegmentInfo(0, kMpf)` (`:2056-2057`).
- Segment range bounds checked against `image->data_sz`; must contain at least 4-byte segment
  header + 4-byte signature (`:2058-2068`).
- Signature at `mpf_range.GetBegin()+4` must equal `"MPF\0"` (`:2069-2070`).
- TIFF header starts at `signature + 4`; must have 4-byte endian marker + 4-byte offset field
  (`:2072-2075`).
- Endian marker must equal BE `MM\0*` or LE `II*\0`; reader selects endianness accordingly
  (`:2076-2077,2032-2051`).
- Reads u32 IFD offset at `tiff + 4`, must not exceed segment end; IFD starts at
  `tiff + ifd_offset` (`:2079-2084`).
- Tag count u16 must be readable and `<= 64` (`:2085-2088`).
- Tag entries are 12 bytes (`tag += 12`): `id u16` at +0, `type u16` at +2, `count u32` at +4,
  `value u32` at +8 (`:2096-2107`):
  - `0xB000` must be type 7, count 4, value bytes exactly `"0100"`; exactly one (`:2108-2113`);
  - `0xB001` must be type 4, count 1; value = image count; exactly one (`:2114-2117`);
  - `0xB002` must be type 7, count >= `2*16`; exactly one; saves `entries_offset=value` and
    `entries_size=count` (`:2118-2123`).
- Must have all three tags, `image_count == 2`, `entries_size == 32`, entries offset bounds valid
  (`:2125-2129`).
- Entries at `tiff + entries_offset`:
  - primary attributes masked with `0x0fffffff` must equal `0x030000` (primary JPEG);
  - secondary attributes masked with `0x0fffffff` must equal `0x000000` (JPEG format);
  - `primary_offset == 0` is required;
  - `secondary_offset` within data size (`:2131-2147`);
  - exact association: `tiff + secondary_offset == image_ranges[1].GetBegin()` and
    `secondary_size == image_ranges[1].GetLength()` (`:2149-2152`).
- Note comment: Apple-authored files may use legacy primary size bookkeeping, so primary
  `size` is not compared (`:2149-2150`).

---

## 6. ICC profile format (`IccHelper`) and APP2 embedding

### 6.1 JPEG embedding / chunk header

- `IccHelper::writeIccProfile` output **includes** the JPEG embedding identifier and chunk
  information, but not the APPx marker/length (`lib/include/ultrahdr/icc.h:261-265`).
- Identifier layout (`lib/include/ultrahdr/icc.h:80-83`; writer `lib/src/icc.cpp:553-558`):
  - 12 bytes: `'I','C','C','_','P','R','O','F','I','L','E','\0'` (`"ICC_PROFILE"` + NUL;
    header defines `char kICCIdentifier[] = "ICC_PROFILE"` whose `sizeof` is 12);
  - byte 12: chunk count = `1`;
  - byte 13: chunk ID/index = `1`;
  - so `kICCIdentifierSize = 14` bytes total before ICC profile payload.
- In the JPEG stream, ICC APP2 length field is `icc_size + 2`, payload is all `icc_size` bytes
  verbatim (identifier + 1,1 + profile) (`lib/src/jpegr.cpp:1380-1390`).
- `readIccColorGamut(icc_data, icc_size)` expects the 14-byte identifier at start, compares the
  first 12 bytes to `kICCIdentifier`, then sets profile start at `icc_data+14` and
  `profile_size = icc_size - 14` (`lib/src/icc.cpp:640-668`).

### 6.2 ICC profile header (132 bytes including tag count)

`kICCHeaderSize = 128 + 4 = 132`: 128-byte ICC header plus 4-byte tag count
(`lib/include/ultrahdr/icc.h:85-88,192-233`). Exact field order/sizes (all offsets relative to
start of profile, i.e. after the 14-byte chunk header):

| Offset | Size | Field | Value / encoding |
|---:|---:|---|---|
| 0 | 4 | `size` | u32 BE = profile size (`132 + 12*len(tags) + sum(tag lengths)`) |
| 4 | 4 | `cmm_type` | 0 (default) |
| 8 | 4 | `version` | u32 BE; default `0x04300000` (4.3); set to `0x04400000` if CICP tag present |
| 12 | 4 | `profile_class` | `'mntr'` (`kDisplay_Profile`, BE) |
| 16 | 4 | `data_color_space` | `'RGB '` (`Signature_RGB`, BE) |
| 20 | 4 | `pcs` | `'XYZ '` (BE); set to `'Lab '` for PQ |
| 24 | 12 | `creation_date_time` | 12 zero bytes |
| 36 | 4 | `signature` | `'acsp'` (BE) |
| 40 | 4 | `platform` | 0 |
| 44 | 4 | `flags` | 0 |
| 48 | 4 | `device_manufacturer` | 0 |
| 52 | 4 | `device_model` | 0 |
| 56 | 8 | `device_attributes` | 8 zero bytes |
| 64 | 4 | `rendering_intent` | `1` (BE) |
| 68 | 4 | `illuminant_X` | fixed 16.16 BE of `0.9642` |
| 72 | 4 | `illuminant_Y` | fixed 16.16 BE of `1.0000` |
| 76 | 4 | `illuminant_Z` | fixed 16.16 BE of `0.8249` |
| 80 | 4 | `creator` | 0 |
| 84 | 16 | `profile_id` | 16 zero bytes |
| 100 | 28 | `reserved` | 28 zero bytes |
| 128 | 4 | `tag_count` | u32 BE = number of tags |

Citations: struct layout `lib/include/ultrahdr/icc.h:192-233`; D50 constants `:59-62`;
fixed conversion `floor(x*65536+0.5)` saturated to int32 (`:169-177`); header population
`lib/src/icc.cpp:560-565`; version 4.4 when CICP present `lib/src/icc.cpp:472-475`;
`data_color_space = RGB` and `pcs = XYZ/Lab` at `lib/src/icc.cpp:561-562`.

### 6.3 Tag table

- Starts at profile offset 132; each entry is 12 bytes (`kICCTagTableEntrySize = 12`)
  (`lib/include/ultrahdr/icc.h:90-91`; `lib/src/icc.cpp:542-596`).
- Entry fields: tag signature u32 BE, absolute offset u32 BE relative to profile start, size
  u32 BE (`lib/src/icc.cpp:574-588`).
- Tag data starts immediately after the tag table; `last_tag_offset` begins at
  `sizeof(header) + tag_table_size = 132 + 12*N`; each next offset adds previous tag's length
  (`lib/src/icc.cpp:574-588`).
- Profile `size` field is set to the same `profile_size = 132 + 12*N + tag_data_size`
  (`lib/src/icc.cpp:543-565`). Test `icchelper_test.cpp:54-64` verifies the first 4 bytes of
  profile equal total output length minus 14, big-endian.

Tag creation order in `writeIccProfile` (`lib/src/icc.cpp:404-541`):

1. `desc` (mluc)
2. `rXYZ`, `gXYZ`, `bXYZ`
3. `wtpt`
4. TRC tags: `rTRC`, `gTRC`, `bTRC` if `tf != PQ`:
   - HLG: 65-entry `curv` table built from `hlgOetf(x) * compute_tone_map_gain(tf,y)`;
   - sRGB: `para` parametric `kSRGB_TransFun`;
   - LINEAR: `para` parametric `kLinear_TransFun`;
   (`lib/src/icc.cpp:443-470`)
5. `cicp` only if `tf ∈ {HLG, PQ, LINEAR}` (`lib/src/icc.cpp:472-497`)
6. `A2B0` and `B2A0` only if `tf == PQ` (`lib/src/icc.cpp:499-537`)
7. `cprt` (mluc text `"Google Inc. 2022"`) (`lib/src/icc.cpp:539-540`)

Matrix/tag values:

- `rXYZ/gXYZ/bXYZ` come from the first/second/third column of `toXYZD50` for the selected gamut
  (`kSRGB`, `kDisplayP3`, `kRec2020`; matrices at `lib/include/ultrahdr/icc.h:125-145`;
  writes at `lib/src/icc.cpp:414-438`).
- `wtpt` is always D50 (`0.9642, 1.0, 0.8249`) (`lib/src/icc.cpp:440-441`).
- CICP primaries constants: unspecified 2, sRGB 1, P3 12, Rec2020 9
  (`lib/include/ultrahdr/icc.h:147-150`); transfer constants unspecified 2, sRGB 1, Linear 8,
  PQ 16, HLG 18 (`:152-156`).
- Description string (`lib/src/icc.cpp:119-156`): `"sRGB"|"Display P3"|"Rec2020"` + `" Gamut with "` +
  `"sRGB"|"Linear"|"PQ"|"HLG"` + `" Transfer"`.

### 6.4 Exact tag payload layouts

All tag payloads begin with a 4-byte BE type signature and 4-byte reserved field unless noted.

#### 6.4.1 `desc` / `cprt`: `mluc` text tag

`write_text_tag` (`lib/src/icc.cpp:158-186`):

| Offset | Size | Field | Value |
|---:|---:|---|---|
| 0 | 4 | type | `'mluc'` BE (`kTAG_TextType`) |
| 4 | 4 | reserved | 0 |
| 8 | 4 | record count | u32 BE = 1 |
| 12 | 4 | record size | u32 BE = 12 |
| 16 | 4 | language | u32 BE = `'enUS'` (`SetFourByteTag('e','n','U','S')`) |
| 20 | 4 | string byte length | u32 BE = `2*strlen(text)` |
| 24 | 4 | string offset | u32 BE = 28 |
| 28 | `2*n` | string | each ASCII char encoded as `00 <char>` (UTF-16BE) |

Total allocation is `(((28 + 2*n) + 2) >> 2) << 2` (4-byte aligned with the source's `+2`
formula; zero padding comes from `DataStruct` memset) (`lib/src/icc.cpp:170-172`;
`lib/src/jpegrutils.cpp:42-47`).

#### 6.4.2 `rXYZ` / `gXYZ` / `bXYZ` / `wtpt`: `XYZ ` tag

`write_xyz_tag` (`lib/src/icc.cpp:188-199`):

| Offset | Size | Field | Value |
|---:|---:|---|---|
| 0 | 4 | type | `'XYZ '` BE (`kXYZ_PCSSpace`) |
| 4 | 4 | reserved | 0 |
| 8 | 4 | X | fixed 16.16 BE of float `x` |
| 12 | 4 | Y | fixed 16.16 BE of float `y` |
| 16 | 4 | Z | fixed 16.16 BE of float `z` |

Total 20 bytes (`kColorantTagSize`, `lib/include/ultrahdr/icc.h:93-95`).

#### 6.4.3 `rTRC` / `gTRC` / `bTRC`: `curv` table or `para` parametric

**`curv` table** (`write_trc_tag(int table_entries, const void* table_16)`,
`lib/src/icc.cpp:201-214`):

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | type `'curv'` BE (`kTAG_CurveType`) |
| 4 | 4 | reserved 0 |
| 8 | 4 | u32 BE entry count `table_entries` |
| 12 | `2*n` | `n` u16 BE values (table values) |

Allocation length = `(((12 + 2*n) + 2) >> 2) << 2` (4-byte aligned, zero padded)
(`lib/src/icc.cpp:203-205`). HLG uses `n = kTrcTableSize = 65`
(`lib/include/ultrahdr/icc.h:237`; `lib/src/icc.cpp:446-460`); each value is
`float_round_to_unorm16(hlgOetf(i/64) * tone_map_gain)` where unorm16 is
`clamp(x*65535+0.5, 0, 65535)` and stored BE (`lib/include/ultrahdr/icc.h:179-188`).

**`para` parametric** (`write_trc_tag(const TransferFunction&)`, `lib/src/icc.cpp:216-240`):

- If `a==1 && b==0 && c==0 && d==0 && e==0 && f==0` (exponential identity):
  total 16 bytes:
  - 0..3 type `'para'` BE (`kTAG_ParaCurveType`)
  - 4..7 reserved 0
  - 8..11 function type + reserved: code writes `write32(Endian_SwapBE16(kExponential_ParaCurveType))`
    where function type is 0 -> bytes `00 00 00 00`
  - 12..15 fixed 16.16 BE of `g`.
  (`lib/src/icc.cpp:217-225`; enum values `lib/include/ultrahdr/icc.h:158-164`)
- Else writes GABCDEF (40 bytes):
  - 0..3 `'para'` BE; 4..7 reserved 0;
  - 8..11 function type 4: `write32(Endian_SwapBE16(4))` produces bytes `00 04 00 00`
    (2-byte BE type 4 + 2 reserved bytes) (`lib/src/icc.cpp:231`);
  - 12..39 seven fixed 16.16 BE values in order `g, a, b, c, d, e, f`
    (`lib/src/icc.cpp:232-238`).
- `TransferFunction` constants:
  - `kLinear_TransFun = {1,1,0,0,0,0,0}` (criteria above -> 16-byte exponential `para`)
  - `kSRGB_TransFun = {2.4, 1/1.055, 0.055/1.055, 1/12.92, 0.04045, 0, 0}` (40-byte GABCDEF)
  (`lib/include/ultrahdr/icc.h:54-57`).

#### 6.4.4 `cicp` tag

`write_cicp_tag` (`lib/src/icc.cpp:268-278`; size `kCicpTagSize = 12`, `icc.h:97-99`):

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | type `'cicp'` BE |
| 4 | 4 | reserved 0 |
| 8 | 1 | color primaries |
| 9 | 1 | transfer characteristics |
| 10 | 1 | RGB matrix = 0 |
| 11 | 1 | full range = 1 |

CICP primaries chosen from gamut: BT709 -> 1, P3 -> 12, BT2100 -> 9, else 2; transfer chosen
from tf: sRGB -> 1, Linear -> 8, PQ -> 16, HLG -> 18, else 2
(`lib/src/icc.cpp:477-496`).

#### 6.4.5 `A2B0` / `B2A0`: `mAB ` / `mBA ` tags

`write_mAB_or_mBA_tag` (`lib/src/icc.cpp:340-402`); header is 32 bytes:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | type `'mAB '` (A2B0) or `'mBA '` (B2A0), BE |
| 4 | 4 | reserved 0 |
| 8 | 1 | input channels = 3 |
| 9 | 1 | output channels = 3 |
| 10 | 2 | reserved 0 |
| 12 | 4 | u32 BE B-curve offset = 32 |
| 16 | 4 | u32 BE matrix offset = 0 |
| 20 | 4 | u32 BE M-curve offset = 0 |
| 24 | 4 | u32 BE CLUT offset |
| 28 | 4 | u32 BE A-curve offset |

- Always writes 3 B curves, each a linear `para` tag (16 bytes) (`:350-353,390-394`).
- If A-curves enabled (`A2B0`, PQ only): `CLUT offset = 32 + 3*16 = 80`; then 3 A curves of
  linear `para` (16 bytes each); A-curve offset = `clut_offset + clut_length`
  (`:355-367,369-400`).
- CLUT layout (`write_clut`, `lib/src/icc.cpp:313-338`):
  - bytes 0..15: 16 grid-size bytes: first 3 bytes = `grid_points[i]` (all 17 for PQ), remaining
    13 bytes zero;
  - byte 16: grid byte width = `2`;
  - bytes 17..19: three reserved zero bytes;
  - bytes 20..: `value_count = 3 * grid_points[0]*grid_points[1]*grid_points[2]` = 3*17^3 =
    14,739 values, each u16 BE (from `float_XYZD50_to_grid16_lab`);
  - total = `(((20 + 2*14739) + 2) >> 2) << 2 = 29,500` bytes (includes 2 zero padding bytes
    because 29,498 rounds up to 29,500 under `+2` formula) (`:320-335`).
- CLUT values: `float_XYZD50_to_grid16_lab` converts XYZ D50 to normalized Lab:
  `v = xyz / kD50_{x,y,z}`, cube-root-like branch `v > 0.008856 ? cbrt(v) : 7.787*v + 16/116`,
  `L = 116*v.y -16`, `a = 500*(v.x-v.y)`, `b = 200*(v.y-v.z)`, normalized
  `L/100`, `(a+128)/255`, `(b+128)/255`, encoded as BE u16 unorm16 (`lib/src/icc.cpp:93-117`).
- Input grid values computed by `compute_lut_entry` (`lib/src/icc.cpp:280-311`):
  `rgb[i] = pqOetf(rgb[i])`; transform source gamut to Rec2020 via
  `XYZD50_to_rec2020 * src_to_XYZD50`; compute BT.2100 luminance; multiply by PQ tone-map gain;
  convert Rec2020 linear to XYZD50.
- `B2A0` (PQ) has `has_a_curves=false`: CLUT offset and A-curve offset both 0, only 32-byte
  header + 3 B curves = **80 bytes** (`lib/src/icc.cpp:531-537,340-388`). With A curves, `A2B0`
  total is `32 + 3*16 + 29500 + 3*16 = 29628` bytes (header `:369-379`, sizes `:320-335`).

### 6.5 ICC gamut reader (`readIccColorGamut`)

`lib/src/icc.cpp:640-749`:

- Requires `icc_size >= sizeof(ICCHeader)+kICCIdentifierSize` (132+14) and identifier matches
  (`:644-650`).
- Reads `header->tag_count` as BE u32 from profile offset 128 (after alignment copy if needed)
  and rejects if `tag_count > (profile_size - 132)/12` (`:652-675`).
- Scans tag table entries `entry = profile + 132 + 12*i`; entry fields at +0 signature,
  +4 offset, +8 size (`:682-700`):
  - finds first `rXYZ`, `gXYZ`, `bXYZ`, and `cicp` entries (`:687-699`).
- If valid `cicp` tag with size 12 and bounds: `primaries = cicp_payload[8]`; maps 1 -> BT709,
  12 -> P3, 9 -> BT2100 (`:702-718`).
- Otherwise requires all three `rXYZ/gXYZ/bXYZ` tags present, each size 20 (`kColorantTagSize`),
  offsets/sizes in bounds (`:720-728`), then compares their fixed X/Y/Z values (at tag offsets
  8/12/16) against `kSRGB`, `kDisplayP3`, `kRec2020` with tolerance `0.001` (`:601-638,730-743`).
  Mismatch/insufficient info returns `UHDR_CG_UNSPECIFIED` (`:745-748`).

---

## 7. SMPTE 2094-50 (`agtm.cpp`) outputs — no separate wire bytes

`lib/src/agtm.cpp` is compiled only when `UHDR_ENABLE_SMPTE2094_50` is defined
(`lib/include/ultrahdr/agtm.h:19-43`). It does **not** define or parse any extra container
bytes; it consumes an in-memory `smpte2094_50::DynamicMetadata` and produces an
`uhdr_gainmap_metadata_ext_t` plus an RGB888 gain-map image. Format-relevant behavior:

- `generateGainMap(image, metadata, gainmap_metadata, gainmap_img, hdr_capacity_max=-1)`
  (`lib/src/agtm.cpp:37-41`):
  - `PopulateImplicitParameters` called; errors map to `UHDR_CODEC_INVALID_PARAM` (`:42-51`);
  - `max_headroom_log2 = max(baseline_hdr_headroom_log2, max over rule.alternate_hdr_headroom_log2)`;
    if `hdr_capacity_max < 0`, set `hdr_capacity_max = exp2(max_headroom_log2)` (`:53-58`);
  - output metadata: `hdr_capacity_min = 1.0`, `hdr_capacity_max = hdr_capacity_max`;
    for each of 3 channels `min_content_boost=1`, `max_content_boost=hdr_capacity_max`,
    `gamma=1`, `offset_sdr=0`, `offset_hdr=0` (`:122-130`);
  - computes `log2MinBoost[i] = log2(1)=0` and `log2MaxBoost[i] = log2(max_content_boost)`;
    if `fabs(max-min) < FLT_EPSILON`, adds `0.0001` to `log2MaxBoost[i]` (`:132-140`);
  - output image is `UHDR_IMG_FMT_24bppRGB888`, same `cg`, `ct`, `range`, `w`, `h` as input,
    stride alignment 64 (`:142-143`);
  - evaluates tone-mapping rules into 1024-entry LUTs (`kGainFactorNumEntries = 1 << 10 = 1024`,
    `lib/include/ultrahdr/gainmapmath.h:461-462`); per pixel computes `logGain` by linear
    interpolation in sorted evaluators, baseline gives 0, and writes each channel byte as
    `affineMapGain(logGain, log2MinBoost[c], log2MaxBoost[c], gamma[c])` (`lib/src/agtm.cpp:68-121,145-198`).
- `affineMapGain` byte mapping (`lib/src/gainmapmath.cpp:812-820`): returns 0 if
  `max<=min` or `gain<=min`; 255 if `gain>=max`; otherwise
  `clamp((gain-min)/(max-min),0,1)^gamma * 255`, rounded with `+0.5` and clipped to 0..255.
- Tests confirm output metadata `max_content_boost[0]=2.0` for headroom factor 2, RGB888 packed
  pixels, and pixel values 255 / 0 for the documented cases (`tests/agtm_test.cpp:44-125`).

---

## 8. Cross-format quick reference / quirks

- **Endianness:** fraction stream, MPF, ICC all serialize multi-byte fields big-endian; default
  MPF writer emits `MM\0*` big-endian (`lib/src/gainmapmetadata.cpp:23-40`,
  `lib/src/multipictureformat.cpp:31-35`, `lib/src/icc.cpp:574-588`). `USE_BIG_ENDIAN_IN_MPF`
  can be overridden at build time (`lib/include/ultrahdr/multipictureformat.h:20-22`) and the
  parser accepts either marker (`lib/src/jpegr.cpp:2076-2077`).
- **XMP vs ISO source of truth:** primary JPEG carries XMP GContainer + 4-byte ISO version
  placeholder; gain-map JPEG carries full ISO fraction stream (and optional XMP attributes);
  decoder parses metadata from gain-map ISO first, then gain-map XMP, using primary EXIF only
  for Apple XMP headroom fallback (`lib/src/jpegr.cpp:1366-1407,1504-1528,1569-1603,1633-1639`).
- **XMP defaults differ from fraction defaults:** XMP parser defaults `offset_sdr` and
  `offset_hdr` to `1/64`, while default `uhdr_gainmap_metadata_frac` fields have offsets `0/1`
  (`lib/src/jpegrutils.cpp:838,849`; `lib/include/ultrahdr/gainmapmetadata.h:33-36`). This is a
  compatibility quirk to preserve if matching XMP parse behavior.
- **Channel count:** ISO stream `C` is 1 iff all 10 per-channel rational arrays match across
  channels; XMP writer only supports `C=1` (`lib/src/gainmapmetadata.cpp:101-112,135`;
  `lib/src/jpegr.cpp:1234-1241`).
- **Legacy ISO:** decoder supports bit-3 common-denominator layout; encoder never emits it
  (`lib/src/gainmapmetadata.cpp:172-174,234-264`).
- **MPF offsets:** all MPF offsets are relative to TIFF header start (= MPF block byte 4);
  primary MP entry offset field is always 0 and parser requires 0; secondary association is exact
  range match (`lib/src/multipictureformat.cpp:37-65`, `lib/src/jpegr.cpp:2139-2152`).
- **Test-vector oracle:** exact byte vectors for both ISO layouts are in
  `tests/gainmapmetadata_test.cpp:119-182`, with round-trip, flag, zero-denominator, and
  malformed-ratio tests through `:610`.
