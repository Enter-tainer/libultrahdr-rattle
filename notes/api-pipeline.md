# libultrahdr — encode/decode API state machine and pipeline semantics

Notes for the AnTT/Rattle rewrite. Source snapshot: `google/libultrahdr` at `e9d95e2` (2026-12-18), working tree `/home/mgt/projects/libultrahdr`. No repo files were modified.

Citation convention: `path:line` or `path:line-line`.

---

## 0. Scope, vocabulary, and architecture

Public C API is C++-implemented in `lib/src/ultrahdr_api.cpp` behind opaque `uhdr_codec_private_t`; header docs and enums are in `ultrahdr_api.h:101-941`. The API has two independent stateful objects:

- **Encoder context** (`struct uhdr_encoder_private : uhdr_codec_private`) — declared in `lib/include/ultrahdr/ultrahdrcommon.h:388-419`.
- **Decoder context** (`struct uhdr_decoder_private : uhdr_codec_private`) — declared in `lib/include/ultrahdr/ultrahdrcommon.h:421-446`.

Common base `uhdr_codec_private` contains an ordered effect list `m_effects`, optional OpenGL ES context + enable flag, and the terminal-state flag `m_sailed` (`lib/include/ultrahdr/ultrahdrcommon.h:388-397`).

Terminology:

- **Intent**: label from `uhdr_img_label_t`: `UHDR_HDR_IMG`, `UHDR_SDR_IMG`, `UHDR_BASE_IMG`, `UHDR_GAIN_MAP_IMG` (`ultrahdr_api.h:167-172`).
- **Raw image**: `uhdr_raw_image_t` (`ultrahdr_api.h:227-246`) with `fmt, cg, ct, range, w, h, planes[3], stride[3]`.
- **Compressed image**: `uhdr_compressed_image_t` (`ultrahdr_api.h:249-256`) with `data, data_sz, capacity, cg, ct, range`.
- **Memory block**: `uhdr_mem_block_t` (`ultrahdr_api.h:259-263`).
- **Gainmap metadata**: `uhdr_gainmap_metadata_t` (`ultrahdr_api.h:266-283`) — all fields in linear scale.
- **API-0..4**: encoder scenarios defined in `README.md:33-47` and documented in `ultrahdr_api.h:507-585`.
- **Sailed** (`m_sailed`): context has entered terminal/end state via `uhdr_encode()` or `uhdr_decode()`; no longer configurable until `uhdr_reset_*()` (`lib/include/ultrahdr/ultrahdrcommon.h:394`, error text `lib/src/ultrahdr_api.cpp:875-881`, `1916-1924`).

Pipeline decomposition (internal C++ classes):

- `UltraHdr` common base (`lib/include/ultrahdr/ultrahdrcommon.h:477-687`): `parseGainMapMetadata`, `toneMap`, `generateGainMap`, `applyGainMap`, `convertYuv`.
- `JpegR : UltraHdr` (`lib/include/ultrahdr/jpegr.h:52-391`): JPEG/MPF encode/decode pipeline, XMP/ISO payload assembly, probing.
- `HeifUltraHdr : UltraHdr` (`lib/include/ultrahdr/heifultrahdr.h:43-185`) and `AvifUltraHdr : UltraHdr` (`lib/include/ultrahdr/avifultrahdr.h:43-185`): libheif-backed HEIF/AVIF encode/decode. Their `.cpp` implementations are near-identical clones (diff shows only class/method names and codec selection; `avifultrahdr.cpp:361-898` vs `heifultrahdr.cpp:361-898`).
- **Important actual dependency:** AVIF is implemented through **libheif's AV1 compression format** (`heif_compression_AV1`), not libavif; encoder selection at `heifultrahdr.cpp:544-545`. Documentation agrees (`docs/building.md:14-15`, `docs/api_changes_v1.5_to_v2.0.md:49-54`).
- `JpegDecoderHelper` / `JpegEncoderHelper` wrap libjpeg/libjpeg-turbo (`lib/include/ultrahdr/jpegdecoderhelper.h`, `lib/include/ultrahdr/jpegencoderhelper.h`).
- `IccHelper` builds/parses ICC profiles (`lib/include/ultrahdr/icc.h`).
- `uhdr_gainmap_metadata_frac` serializes/deserializes ISO 21496-1 rational metadata (`lib/include/ultrahdr/gainmapmetadata.h:24-93`).
- Editor effects: `lib/include/ultrahdr/editorhelper.h:20-161`, implemented `lib/src/editorhelper.cpp`.
- SMPTE 2094-50 AGTM path is an optional internal C++ API (`lib/include/ultrahdr/agtm.h:19-42`, `lib/src/agtm.cpp:19-280`), not reachable from the public C API.

---

## 1. Public API surface, limits, defaults, ownership

### 1.1 Enums (public contract)

Defined in `ultrahdr_api.h:106-213`:

- Image formats: `UHDR_IMG_FMT_UNSPECIFIED=-1`, `24bppYCbCrP010=0`, `12bppYCbCr420=1`, `8bppYCbCr400=2`, `32bppRGBA8888=3`, `64bppRGBAHalfFloat=4`, `32bppRGBA1010102=5`, `24bppYCbCr444=6`, `16bppYCbCr422=7`, `16bppYCbCr440=8`, `12bppYCbCr411=9`, `10bppYCbCr410=10`, `24bppRGB888=11`, `30bppYCbCr444=12` (`ultrahdr_api.h:106-133`).
- Color gamuts: `UNSPECIFIED=-1`, `BT_709=0`, `DISPLAY_P3=1`, `BT_2100=2` (`ultrahdr_api.h:136-141`).
- Color transfers: `UNSPECIFIED=-1`, `LINEAR=0`, `HLG=1`, `PQ=2`, `SRGB=3` (`ultrahdr_api.h:144-150`).
- Ranges: `UNSPECIFIED=-1`, `LIMITED=0`, `FULL=1` (`ultrahdr_api.h:153-157`).
- Codecs: `UHDR_CODEC_JPG`, `UHDR_CODEC_HEIF`, `UHDR_CODEC_AVIF` (`ultrahdr_api.h:160-164`).
- Error codes: `UHDR_CODEC_OK`, `ERROR`, `UNKNOWN_ERROR`, `INVALID_PARAM`, `MEM_ERROR`, `INVALID_OPERATION`, `UNSUPPORTED_FEATURE`, `LIST_END` (`ultrahdr_api.h:181-207`).
- Mirror directions: `UHDR_MIRROR_VERTICAL` (flip over x axis), `UHDR_MIRROR_HORIZONTAL` (flip over y axis) (`ultrahdr_api.h:210-213`). Note implementation mapping below contradicts prose naming subtly; see §7.

`uhdr_error_info_t` = `{error_code, has_detail, detail[256]}` (`ultrahdr_api.h:220-224`); success constant `g_no_error = {UHDR_CODEC_OK, 0, ""}` (`lib/include/ultrahdr/ultrahdrcommon.h:157`).

### 1.2 Size limits

Defined in `lib/src/jpegdecoderhelper.cpp:48-60`:

- `kMinWidth = kMinHeight = 8`.
- `UHDR_MAX_DIMENSION` defaults to **8192**, overridable at compile time via CMake `-DUHDR_MAX_DIMENSION=...` (`CMakeLists.txt:693-694`, `docs/building.md:68`).
- `kMaxWidth = kMaxHeight = UHDR_MAX_DIMENSION`.
- Some pipelines (e.g. effects add) also cap at `kMaxWidth/kMaxHeight` (`lib/src/ultrahdr_api.cpp:332`, `500-509`).

### 1.3 Encoder defaults (after `uhdr_create_encoder()` -> `uhdr_reset_encoder()`)

`lib/src/ultrahdr_api.cpp:925-932`, `1808-1840`; constants in `lib/include/ultrahdr/ultrahdrcommon.h:452-475`:

| Setting | Reset value |
|---|---|
| raw images / compressed images / effects / exif | empty |
| quality map `m_quality` | HDR=95, SDR=95, BASE=95, GAINMAP=95 (`kBaseCompressQualityDefault`, `kMapCompressQualityDefault`) |
| output format | `UHDR_CODEC_JPG` |
| gainmap scale factor | `1` (`kMapDimensionScaleFactorDefault`; max 128) |
| use multi-channel gainmap | `true` (`kUseMultiChannelGainMapDefault`) |
| gainmap gamma | `1.0f` |
| encoder preset | `UHDR_USAGE_BEST_QUALITY` (`kEncSpeedPresetDefault`) |
| min / max content boost | `FLT_MIN` / `FLT_MAX` (sentinel = unset) |
| target display peak brightness | `-1.0f` (sentinel = unset) |
| gles enabled | `false` (only if `UHDR_ENABLE_GLES`) |
| output buffer | null; encode status = OK |
| `m_metadata` | **not reset in `uhdr_reset_encoder`** (no assignment; see §10 open issues) |

Encoded JPEG version constant: `kJpegrVersion = "1.0"` (`lib/include/ultrahdr/ultrahdrcommon.h:475`).

### 1.4 Decoder defaults (after `uhdr_create_decoder()` -> `uhdr_reset_decoder()`)

`lib/src/ultrahdr_api.cpp:1876-1883`, `2455-2493`:

| Setting | Reset value |
|---|---|
| compressed input image | null |
| output format | `UHDR_IMG_FMT_64bppRGBAHalfFloat` |
| output color transfer | `UHDR_CT_LINEAR` |
| max display boost | `FLT_MAX` |
| probed flag / sailed flag | `false` / `false` |
| decoded image / gainmap buffers, dims, metadata, exif/icc/base/gainmap compressed buffers | cleared / zeroed |
| probe status / decode status | `UHDR_CODEC_OK` |
| effects / gles flag | cleared / false |

### 1.5 Ownership and borrowed-data contract

- **Raw image input to encoder**: deep-copied via `copy_raw_image(img)` into `uhdr_raw_image_ext_t` (`lib/src/ultrahdr_api.cpp:1370-1379`); caller may free buffer after `uhdr_enc_set_raw_image()` returns OK.
- **Compressed image input to encoder**: `uhdr_enc_set_compressed_image` scans JPEG and copies the **first valid JPEG image** into an owned `uhdr_compressed_image_ext_t` (`lib/src/ultrahdr_api.cpp:884-920`); caller data not retained. If multiple JPEGs exist, only first is stored and a warning is logged (`907-913`).
- **Compressed input to decoder**: `uhdr_dec_set_image` copies `img->data_sz` bytes (`lib/src/ultrahdr_api.cpp:1926-1929`); caller data not retained.
- **EXIF input**: copied into `std::vector<uint8_t>` (`lib/src/ultrahdr_api.cpp:1488-1490`).
- **Returned buffers**: owned internally; pointers valid until next mutation/reset/release. `uhdr_get_encoded_stream` returns pointer to internal compressed image (`lib/src/ultrahdr_api.cpp:1795-1806`). Decoder getters return pointers into internal vectors/buffers (`2209-2326`, `2429-2453`).
- **HEIF/AVIF encode**: libheif writes into a `MemoryWriter` (`malloc`/`realloc`-owned) transferred into `uhdr_owned_buffer_t` (`lib/src/heifultrahdr.cpp:33-89`, `lib/src/ultrahdr_api.cpp:1689-1724`, `1733-1782`). Fixed destination variant copies into caller buffer and checks capacity (`lib/src/ultrahdr_api.cpp:81-98`; `heifultrahdr.cpp:370-379`).

### 1.6 Error/status conventions

- Public functions return `uhdr_error_info_t` by value; detail is a fixed 256-byte message (`ultrahdr_api.h:220-224`). Internally, `UHDR_ERR_CHECK` returns the `uhdr_error_info_t` unchanged (`lib/include/ultrahdr/ultrahdrcommon.h:124-130`).
- Wrong/null handle types are normalized to `UHDR_CODEC_INVALID_PARAM` via `dynamic_cast` checks; e.g. encoder functions report “received nullptr for uhdr codec instance” (`lib/src/ultrahdr_api.cpp:945-950` etc.), decoder functions same (`1895-1898`).
- Encoder stores last `uhdr_encode()` result in `m_encode_call_status` and returns it again on repeated call after sailing (`lib/src/ultrahdr_api.cpp:1549-1555`). Decoder stores probe and decode results separately (`lib/src/ultrahdr_api.cpp:2040-2044`, `2337-2344`).
- Getters generally return null/`-1` when handle invalid or prerequisite status failed, rather than an error struct (`lib/src/ultrahdr_api.cpp:2209-2326`, `2429-2453`).

---

## 2. Encoder state machine (formal extraction)

### 2.1 State components

For an encoder context `E`:

- `sailed : bool` — end-state latch.
- `raw_images : map<label, raw_image_ext>` — registered raw HDR/SDR inputs.
- `compressed_images : map<label, compressed_image_ext>` — registered compressed SDR/BASE/GAIN_MAP inputs.
- `quality : map<label, int 0..100>` — initialized for 4 labels, default 95 each.
- `exif : bytes` — optional EXIF blob (copied).
- `metadata : uhdr_gainmap_metadata_t` — copy of gainmap metadata supplied to `uhdr_enc_set_gainmap_image`; used only for compressed base+gainmap (API-4) path.
- scalar config: `output_format`, `gainmap_scale_factor`, `use_multi_channel_gainmap`, `gamma`, `enc_preset`, `min_content_boost`, `max_content_boost`, `target_disp_max_brightness`.
- `effects : ordered deque<effect>`.
- `enable_gles : bool` (only meaningful when compiled with GLES).
- `output_buffer : compressed_image_ext?`, `encode_call_status : error`.

### 2.2 States

- **E-Configure**: `sailed == false`. All configuration setters and effects additions allowed (subject to parameter validation). `uhdr_encode()` allowed and is the only transition to E-End.
- **E-End**: `sailed == true`. Configuration setters/effects/GPU API return `UHDR_CODEC_INVALID_OPERATION` after parameter validation; `uhdr_encode()` returns cached `encode_call_status` without re-running; `uhdr_get_encoded_stream()` returns pointer iff `sailed && encode_call_status == OK` (`lib/src/ultrahdr_api.cpp:1549-1555`, `1795-1806`). `uhdr_reset_encoder()` returns to E-Configure.

No separate "no data" state: `uhdr_encode()` itself validates resource availability and can fail while still entering E-End.

### 2.3 Creation / destruction

```
uhdr_create_encoder() -> new uhdr_encoder_private(); uhdr_reset_encoder(handle); return handle
```
`lib/src/ultrahdr_api.cpp:925-932`. Allocation failure is not explicitly checked beyond `new`; docs say returns nullptr on allocation failure (`ultrahdr_api.h:296-301`).

`uhdr_release_encoder(enc)` deletes iff `dynamic_cast<uhdr_encoder_private*>` succeeds; destroying decoder handle with encoder release is a no-op (`lib/src/ultrahdr_api.cpp:934-939`). Destructor deletes effects (`lib/src/ultrahdr_api.cpp:843-846`).

### 2.4 Transition table: configuration setters

All setters follow this pattern:

1. Argument validation (handle type / pointer / numeric range / enum). On failure return error, **no state mutation**.
2. If valid and `sailed == true`, return `UHDR_CODEC_INVALID_OPERATION` (message says context no longer configurable, call reset), **no mutation**.
3. Mutate field / map.

Exception/order notes are listed per API below.

| API | Argument validation (before sailed check) | Mutation | Citation |
|---|---|---|---|
| `uhdr_enc_set_raw_image(enc,img,intent)` | `enc` encoder, `img` nonnull, intent in `{HDR,SDR}`, format allowed for intent, cg in `{BT709,P3,BT2100}`, ct rules, even dims for 420/P010, dims in `[8,8192]`, planes/stride/range checks, resolution match against other raw intent of opposite kind | copy image into `raw_images[intent]` | `lib/src/ultrahdr_api.cpp:1166-1382` (validation `1170-1334`, cross-intent resolution `1336-1360`, sailed `1361-1368`, copy/store `1370-1379`) |
| `uhdr_enc_set_compressed_image(enc,img,intent)` | intent in `{HDR,SDR,BASE}` only; then validates enc/img/data/capacity and scans JPEG, requiring ≥1 valid JPEG image | copy first JPEG payload and cg/ct/range into `compressed_images[intent]` | `lib/src/ultrahdr_api.cpp:1384-1399`, `848-923` |
| `uhdr_enc_set_gainmap_image(enc,img,metadata)` | **first** validate metadata (nonnull, finite fields, min≤max, min>0, gamma>0, offsets≥0, capacity max>min, capacity min≥1); then validate compressed image; then sailed check inside compressed validator | store image under `UHDR_GAIN_MAP_IMG`, then `memcpy` metadata into `m_metadata` | `lib/src/ultrahdr_api.cpp:1401-1414`, `533-605` |
| `uhdr_enc_set_quality(enc, quality, intent)` | quality ∈ [0,100], intent ∈ `{HDR,SDR,BASE,GAIN_MAP}` | `quality[intent]=quality` | `lib/src/ultrahdr_api.cpp:1416-1453` |
| `uhdr_enc_set_exif_data(enc, exif)` | exif nonnull, data nonnull, capacity ≥ data_sz | copy `exif->data_sz` bytes into `m_exif` | `lib/src/ultrahdr_api.cpp:1455-1493` |
| `uhdr_enc_set_using_multi_channel_gainmap(enc, int)` | only handle check; any int accepted, stored in bool (`0`→false, nonzero→true) | set `m_use_multi_channel_gainmap` | `lib/src/ultrahdr_api.cpp:941-966` |
| `uhdr_enc_set_gainmap_scale_factor(enc, int)` | range `(0,128]` | set scale | `lib/src/ultrahdr_api.cpp:968-1002` |
| `uhdr_enc_set_gainmap_gamma(enc, float)` | finite and > 0 | set gamma | `lib/src/ultrahdr_api.cpp:1004-1036` |
| `uhdr_enc_set_min_max_content_boost(enc, min,max)` | finite, max≥min, min>0 | set both | `lib/src/ultrahdr_api.cpp:1073-1127` |
| `uhdr_enc_set_target_display_peak_brightness(enc,float)` | finite and in `[203,10000]` (sentinel `-1` is **rejected** by this setter) | set target | `lib/src/ultrahdr_api.cpp:1129-1164` |
| `uhdr_enc_set_preset(enc,preset)` | one of `{REALTIME,BEST_QUALITY}` | set preset | `lib/src/ultrahdr_api.cpp:1038-1071` |
| `uhdr_enc_set_output_format(enc, codec)` | codec must be valid for build: if `UHDR_ENABLE_HEIF` → `{JPG,AVIF,HEIF}`, else only `JPG`; invalid returns **`UHDR_CODEC_UNSUPPORTED_FEATURE`**, not `INVALID_PARAM` | set output format | `lib/src/ultrahdr_api.cpp:1495-1536` |
| `uhdr_enable_gpu_acceleration(codec, enable)` | nonnull only; if GLES compiled, sets enabled=enable; without GLES accepted but no effect | set `m_enable_gles` under `#ifdef UHDR_ENABLE_GLES` | `lib/src/ultrahdr_api.cpp:2495-2521` |
| `uhdr_add_effect_mirror(codec,dir)` | nonnull, dir ∈ `{HORIZONTAL,VERTICAL}` | append mirror effect | `lib/src/ultrahdr_api.cpp:2523-2556` |
| `uhdr_add_effect_rotate(codec,deg)` | nonnull, deg ∈ `{90,180,270}` | append rotate effect | `lib/src/ultrahdr_api.cpp:2558-2589` |
| `uhdr_add_effect_crop(codec,l,r,t,b)` | nonnull; **no coordinate validation at add time** | append crop effect | `lib/src/ultrahdr_api.cpp:2591-2615` |
| `uhdr_add_effect_resize(codec,w,h)` | nonnull; **no size validation at add time** | append resize effect | `lib/src/ultrahdr_api.cpp:2617-2640` |

Validation-order facts:

- For `uhdr_enc_set_raw_image`, cross-intent resolution consistency is checked **before** `m_sailed` check (`lib/src/ultrahdr_api.cpp:1336-1368`), so an invalid resolution on a sailed encoder yields `INVALID_PARAM`, not `INVALID_OPERATION`.
- For `uhdr_enc_set_output_format`, an invalid codec on a sailed encoder yields `UNSUPPORTED_FEATURE` (or build-specific check), because codec check precedes sailed check (`1503-1531`).
- Effects added with crop/resize may fail later during `uhdr_encode()` when dimensions are resolved against the actual image (e.g. crop width ≤0, odd crop dimensions for 4:2:0/P010, resize >max/odd constraints) (`lib/src/ultrahdr_api.cpp:252-366`).

### 2.5 Transition: `uhdr_encode()`

Algorithm with exact order (`lib/src/ultrahdr_api.cpp:1538-1793`):

1. If `enc` not encoder → `INVALID_PARAM` (no state change) (`1539-1545`).
2. If `sailed` → return cached `m_encode_call_status` (`1549-1551`).
3. Set `sailed = true`; bind `status = m_encode_call_status` (`1553-1555`). **All subsequent failure leaves encoder in E-End.**
4. **Effect gating** (`1557-1600`):
   - If compressed images contain both `BASE` and `GAIN_MAP` (API-4-like inputs): any effect → `INVALID_OPERATION`, return (`1559-1565`).
   - Else if raw `HDR` exists:
     - no compressed `SDR` and no raw `SDR` (API-0): if effects nonempty, run `apply_effects(handle)`; errors return (`1567-1573`).
     - compressed `SDR` exists and raw `SDR` does not (API-3): any effect → `INVALID_OPERATION` (`1574-1583`).
     - raw `SDR` exists:
       - compressed `SDR` absent (API-1): if effects nonempty, run `apply_effects(handle)`; errors return (`1584-1589`).
       - compressed `SDR` present (API-2): any effect → `INVALID_OPERATION` (`1590-1597`).
   - Note: if no raw HDR, this gating does nothing; those cases fail later as missing resources or unsupported feature depending format.
5. Build EXIF block `{data= m_exif.data, capacity=data_sz=size}` if nonempty (`1602-1606`).
6. Dispatch on `m_output_format`:

   **JPEG (`UHDR_CODEC_JPG`)** (`1608-1671`):
   - Construct `JpegR(nullptr, scale_factor, quality[GAIN_MAP], use_multi_channel, gamma, preset, min_boost, max_boost, target_brightness)` (`1609-1613`). Note `quality[BASE]` is passed explicitly to encode calls; `quality[GAIN_MAP]` is constructor arg.
   - If `compressed_images` has both `BASE` and `GAIN_MAP` (API-4):
     - allocate output buffer of `max(64*1024, 2*(base.data_sz + gainmap.data_sz))` (`1619-1622`);
     - construct `uhdr_gainmap_metadata_ext_t metadata(handle->m_metadata, kJpegrVersion)` (`1624`);
     - call `jpegr.encodeJPEGR(base, gainmap, &metadata, out)` (`1626-1628`).
     - **External EXIF (`m_exif`) is not passed** on API-4; base JPEG's embedded EXIF is extracted inside `appendGainMap` (`jpegr.cpp:1288-1321`). API-4 external EXIF only via `m_exif` is ignored.
   - Else if raw `HDR` exists:
     - allocate output buffer of `max(64*1024, hdr.width * hdr.height * 3 * 2)` (`1632-1634`);
     - if no compressed SDR and no raw SDR → **API-0**: `encodeJPEGR(hdr, dest, quality[BASE], exif? &exif:nullptr)` (`1636-1641`);
     - else if compressed SDR exists and raw SDR absent → **API-3**: `encodeJPEGR(hdr, compressed_sdr, dest)` (`1642-1648`);
     - else if raw SDR exists:
       - compressed SDR absent → **API-1**: `encodeJPEGR(hdr, sdr, dest, quality[BASE], exif?)` (`1649-1657`);
       - compressed SDR present → **API-2**: `encodeJPEGR(hdr, sdr, compressed_sdr, dest)` (`1658-1664`).
     - If some combination not matched (e.g. base/gainmap alone, no HDR raw), falls to else at `1666-1670` → `INVALID_OPERATION` “resources required ... not present”.
   - `m_output_format == HEIF/AVIF` handled below.

   **HEIF / AVIF (`UHDR_CODEC_HEIF`, `UHDR_CODEC_AVIF`, compiled only when `UHDR_ENABLE_HEIF`)** (`1673-1790`):
   - Construct `AvifUltraHdr` or `HeifUltraHdr` with same config (`1675-1679`, `1733-1737`).
   - If compressed `BASE` and `GAIN_MAP` both present → `UNSUPPORTED_FEATURE` “heif/avif encoding is supported only with raw intents” (`1680-1685`, `1738-1743`).
   - Else if raw `HDR` exists:
     - no compressed SDR and no raw SDR → **API-0**: `encode{Avif,Heic}UltraHdrToOwnedBuffer(hdr, &output, quality[BASE], exif?)` (`1691-1696`, `1749-1754`);
     - compressed SDR exists and raw SDR absent → `UNSUPPORTED_FEATURE` (`1697-1703`, `1755-1761`);
     - raw SDR exists:
       - compressed SDR absent → **API-1**: `encode...ToOwnedBuffer(hdr, sdr, &output, quality[BASE], exif?)` (`1704-1711`, `1762-1769`);
       - compressed SDR present → `UNSUPPORTED_FEATURE` (`1712-1717`, `1770-1775`).
     - On `OK`, wrap owned output into `m_compressed_output_buffer` (`1719-1724`, `1777-1782`); on failure no output assigned.
   - Else (no raw HDR) → `INVALID_OPERATION` resources missing (`1725-1730`, `1783-1788`).
7. Return `status` (`1792`).

### 2.6 Encoder reset

`uhdr_reset_encoder(enc)`: if encoder handle: delete effects, reset GLES context and `m_enable_gles=false` (if compiled), `sailed=false`, clear raw/compressed/quality, reinsert four quality defaults, clear exif, reset output format/scale/multi/gamma/preset/min/max/target, reset output buffer, `m_encode_call_status = g_no_error`; **does not touch `m_metadata`** (`lib/src/ultrahdr_api.cpp:1808-1840`). Called at creation (`929`).

### 2.7 Encoder invariants

- E-Configure: `sailed=false`; `m_encode_call_status == OK` after reset (encode either stays in configure? no, it latches E-End; so in configure status is always the reset OK).
- E-End: `sailed=true`; all config maps/scalars frozen; repeated `uhdr_encode` returns identical cached status; `get_encoded_stream` non-null iff status OK and output buffer exists.
- Every valid configuration API requires `sailed=false`; every state-changing operation is either rejected without mutation or updates one field/map (except failed `uhdr_encode`, which intentionally latches End).
- Output buffer capacity for JPEG is an estimate; write helper enforces capacity and can fail mid-encode with `UHDR_CODEC_MEM_ERROR` (`lib/src/jpegrutils.cpp:90-106`). For HEIF/AVIF owned output grows dynamically.
- Effects are applied only for raw-input API-0/API-1 (or decoder post-decode); compressed-input API-2/3/4 reject effects at encode (`lib/src/ultrahdr_api.cpp:1557-1600`).

---

## 3. Decoder state machine (formal extraction)

### 3.1 State components

For decoder context `D`:

- `probed : bool`, `sailed : bool`.
- `input : compressed_image_ext?` (owned copy of compressed input + cg/ct/range).
- output config: `output_fmt`, `output_ct`, `output_max_disp_boost`.
- `probe_call_status`, `decode_call_status`.
- probe-populated metadata: `img_wd, img_ht, gainmap_wd, gainmap_ht, gainmap_num_comp, m_metadata`; for JPEG also `exif`, `icc`, `base_img`, `gainmap_img` and their `m_*_block` views; for HEIF/AVIF these compressed blocks stay empty/null.
- decode-populated buffers: `decoded_img_buffer`, `gainmap_img_buffer`.
- `effects`, optional `enable_gles` / GL context.

### 3.2 States and transitions

States:

- **D-Config**: `probed=false`, `sailed=false`. Setters allowed; `uhdr_dec_probe` and `uhdr_decode` run probe.
- **D-Probed**: `probed=true`, `sailed=false`. Set-image and output setters → `INVALID_OPERATION`; `uhdr_dec_probe` returns cached probe status (no re-probe); `uhdr_decode` may run and transition to D-End. Probe failure still leaves D-Probed (sticky), with `probe_call_status` error.
- **D-End**: `probed=true`, `sailed=true` (set in `uhdr_decode` after successful probe, even if decode then fails). Config setters → `INVALID_OPERATION`; repeated `uhdr_decode` returns cached `decode_call_status`; getters as below. `uhdr_reset_decoder` returns to D-Config.

Transition details:

1. `uhdr_dec_set_image(dec,img)`:
   - validates handle/image/data/capacity; then if `probed` → `INVALID_OPERATION` (note guard checks `m_probed`, not `m_sailed`; probe always sets probed) (`lib/src/ultrahdr_api.cpp:1892-1932`, guard `1916-1924`);
   - copies `data_sz` bytes and cg/ct/range (`1926-1929`).
2. `uhdr_dec_set_out_img_format(dec,fmt)`: fmt must be one of RGBA8888, RGBAHalfFloat, RGBA1010102, then probed guard; set (`1934-1965`).
3. `uhdr_dec_set_out_color_transfer(dec,ct)`: ct must be one of HLG, PQ, LINEAR, SRGB, then guard (`1967-1998`).
4. `uhdr_dec_set_out_max_display_boost(dec,boost)`: finite and ≥1.0, then guard (`2000-2029`).
5. `uhdr_dec_probe(dec)`:
   - if not decoder handle → `INVALID_PARAM` (`2032-2038`);
   - if `!probed`: set `probed=true` **before** validation (`2043-2044`);
     - if no input image → `INVALID_OPERATION` “did not receive any image for decoding” (`2046-2051`), cached, sticky;
     - container routing and parsing (§6.1);
   - if `probed` already → return cached probe status (`2043` condition false; status is reference `m_probe_call_status`).
6. `uhdr_decode(dec)`:
   - if invalid handle → `INVALID_PARAM` (`2329-2335`);
   - if `sailed` → return cached `m_decode_call_status` (`2339-2341`);
   - call `status = uhdr_dec_probe(dec)`; if error return it (does **not** set sailed; still D-Probed) (`2343-2345`);
   - set `sailed=true` (`2347`);
   - validate output format/transfer pair (§6.2); if invalid set status `INVALID_PARAM` and return (still D-End) (`2349-2359`);
   - allocate decoded image buffer: requested `output_fmt`, `cg=UNSPECIFIED`, `ct=output_ct`, `range=UNSPECIFIED`, primary dims `img_wd × img_ht`, align 1 (`2361-2363`);
   - allocate gainmap image buffer: if `gainmap_num_comp == 1` → `8bppYCbCr400`, else `32bppRGBA8888`; `cg/ct/range=UNSPECIFIED`, gainmap dims, align 1 (`2365-2368`);
   - decode per container (§6.3-6.4), applying effects to decoded base+gainmap on success (`2370-2426`);
   - return status (`2426`).
7. `uhdr_get_decoded_image` / `uhdr_get_decoded_gainmap_image`: return null unless decoder handle && `sailed` && `decode_call_status == OK` (`2429-2453`).
8. `uhdr_reset_decoder`: clears effects and GLES, `sailed=false`, clears input image, sets output defaults (F16/LINEAR/FLT_MAX), `probed=false`, resets buffers/dims/metadata/status, clears exif/icc/base/gainmap vectors and blocks (`2455-2493`).

### 3.3 Decoder getter prerequisites

`lib/src/ultrahdr_api.cpp:2209-2326`:

| Getter | Returns value iff | Otherwise |
|---|---|---|
| `uhdr_dec_get_image_width/height` | handle && `probed` && probe status OK | `-1` |
| `uhdr_dec_get_gainmap_width/height` | same | `-1` |
| `uhdr_dec_get_exif` / `uhdr_dec_get_icc` | same | null (returns block pointer, even if empty) |
| `uhdr_dec_get_base_image` / `uhdr_dec_get_gainmap_image` | same && block.data != null && block.data_sz != 0 | null |
| `uhdr_dec_get_gainmap_metadata` | handle && `probed` && probe status OK | null |
| `uhdr_get_decoded_image` / `uhdr_get_decoded_gainmap_image` | handle && `sailed` && decode status OK | null |

Consequences: after a successful JPEG probe, `get_base_image`, `get_gainmap_image`, `get_exif`, `get_icc`, metadata/dims are available before decoding; after successful HEIF/AVIF probe, compressed base/gainmap getters are null (probe does not copy those payloads) while dims/metadata are available (`tests/ultrahdr_api_test.cpp:1370-1377`, `1555-1559`).

### 3.4 Decoder invariants

- `sailed ⇒ probed` (set only after probe success).
- `probed` is destructive: calling probe even on failure permanently disables configuration until reset; probe status is sticky.
- Failed decode after successful probe permanently latches End; no retry with corrected output settings without reset.
- Decoder getters return null/`-1` on any failed precondition; no partial result guarantee on failure (buffers may be allocated but status is error).
- `output_ct == SRGB` requires `fmt == RGBA8888`; HLG/PQ require `fmt == RGBA1010102`; LINEAR requires `fmt == RGBAHalfFloat` (`lib/src/ultrahdr_api.cpp:2349-2359`, `lib/src/jpegr.cpp:1781-1790`).

---

## 4. Encode scenario resolution (API-0..4)

### 4.1 Documented scenarios

`README.md:33-47`:

| Scenario | Raw HDR | Raw SDR | Compressed SDR | Compressed gainmap | Quality | EXIF | Use case |
|---|---:|---:|---:|---:|---|---|---|
| API-0 | yes | no | no | no | optional | optional | tone-map HDR→SDR, compute gainmap, compress SDR+GM, combine |
| API-1 | yes | yes | no | no | optional | optional | compute gainmap from HDR+raw SDR, compress both, combine |
| API-2 | yes | yes | yes | no | no | no | compute gainmap from HDR+raw SDR, keep compressed SDR base, compress GM, combine |
| API-3 | yes | no | yes | no | no | no | decode compressed SDR, compute gainmap, keep compressed SDR base, compress GM, combine |
| API-4 | no | no | yes (as BASE) | yes | no | no | combine compressed base + compressed GM + metadata only |

Header docs: API-2/3/4 for JPEG only; HEIF/AVIF support API-0 and API-1 only (`ultrahdr_api.h:543-558`). API-4 requires base compressed image registered as `UHDR_BASE_IMG` and gainmap via `uhdr_enc_set_gainmap_image`; API-2/3 register compressed SDR as `UHDR_SDR_IMG` (`ultrahdr_api.h:543-558`, `examples/ultrahdr_app.cpp:757-765`).

### 4.2 Implementation decision table (JPEG)

Conditions checked in order after effect gating and setup (`lib/src/ultrahdr_api.cpp:1614-1671`):

```
if BASE in compressed && GAIN_MAP in compressed:        API-4 (base compressed + gainmap compressed + m_metadata)
else if HDR in raw:
    if SDR not in compressed && SDR not in raw:          API-0 (raw HDR only)
    else if SDR in compressed && SDR not in raw:         API-3 (raw HDR + compressed SDR)
    else if SDR in raw:
        if SDR not in compressed:                        API-1 (raw HDR + raw SDR)
        else:                                            API-2 (raw HDR + raw SDR + compressed SDR)
else:                                                    INVALID_OPERATION resources required
```

Note ordering: base+gainmap compressed takes priority over raw HDR if both are present; API-4 branch ignores raw HDR. If `compressed BASE` is present without `GAIN_MAP` and no HDR raw, resources-missing error.

### 4.3 Implementation decision table (HEIF/AVIF)

`lib/src/ultrahdr_api.cpp:1680-1730`, `1738-1788`:

```
if BASE in compressed && GAIN_MAP in compressed: UNSUPPORTED_FEATURE ("only with raw intents")
else if HDR in raw:
    if SDR not in compressed && SDR not in raw:       API-0 (ToOwnedBuffer)
    else if SDR in compressed && SDR not in raw:      UNSUPPORTED_FEATURE
    else if SDR in raw:
        if SDR not in compressed:                     API-1 (ToOwnedBuffer)
        else:                                         UNSUPPORTED_FEATURE
else:                                                 INVALID_OPERATION resources required
```

Compressed intents on HEIF/AVIF always unsupported; tests: `tests/ultrahdr_api_test.cpp:1500-1512` (HEIF), `2017-2029` (AVIF); build with `UHDR_ENABLE_HEIF` disabled yields `UNSUPPORTED_FEATURE` at `uhdr_enc_set_output_format` (`2070-2081`).

### 4.4 Scenario-level validation facts

- Raw image allowed formats by intent (`lib/src/ultrahdr_api.cpp:1183-1230`):
  - HDR intent: `P010`, `RGBA1010102`, `RGBAHalfFloat`.
  - SDR intent: `YUV420`, `RGBA8888`; `ct` must be `SRGB`.
  - HDR transfer rules: HalfFloat ⇔ LINEAR; P010/RGBA1010102 ⇒ HLG or PQ (not LINEAR/SRGB).
  - Color gamut must be one of BT709/P3/BT2100 (no UNSPECIFIED).
  - P010/YUV420 dimensions must be even; all dims in `[kMinWidth, kMinHeight]..[kMaxWidth, kMaxHeight]`; P010/YUV420 range restrictions: YUV420 requires FULL; P010 allows FULL/LIMITED; RGBA formats require FULL; strides ≥ width (chroma stride ≥ width/2 for YUV420).
- Raw HDR and raw SDR must have equal dimensions; enforcement at setting second raw intent (`1336-1360`). API-2 compressed SDR dimensions are compared to HDR dimensions in `JpegR::encodeJPEGR` (`lib/src/jpegr.cpp:402-413`); API-3 decoded compressed dimensions compared to HDR (`465-473`).
- API-3/API-2 compressed SDR color gamut resolution:
  - API-3 decodes compressed JPEG; if ICC present, reads gamut via `IccHelper::readIccColorGamut`; rejects UNSPECIFIED or mismatch with configured `sdr_intent_compressed->cg`; else sets `sdr_intent.cg=cg`; if no ICC, requires configured cg in valid range, else sets from descriptor (`lib/src/jpegr.cpp:432-463`).
  - API-2 base `sdr_intent` descriptor raw SDR is used; compressed SDR is only decompressed for dimension check and carried through as base JPEG; `generateGainMap` uses raw SDR + HDR (`lib/src/jpegr.cpp:396-426`).
- API-4 base/gainmap compressed images: base and gainmap scanned by `JpegDecoderHelper::parseImage` for ICC presence; if metadata `use_base_cg == false`, gainmap compressed JPEG must contain ICC, else `UNSUPPORTED_FEATURE` (`lib/src/jpegr.cpp:494-513`). If base lacks ICC, IccHelper generates ICC from base descriptor cg, else reuses base ICC (`515-533`). Metadata version enforced to `"1.0"` in `applyGainMap` (`1792-1801`), but encode API-4 metadata constructor is from ext (version set from `kJpegrVersion`) (`lib/src/ultrahdr_api.cpp:1624`).

---

## 5. Encoding pipelines in detail

### 5.1 Common `generateGainMap` (JPEG APIs 0-3 and HEIF/AVIF APIs 0-1)

Implementation `lib/src/jpegr.cpp:632-1172`, base class `UltraHdr` (`lib/include/ultrahdr/ultrahdrcommon.h:477-687`).

Inputs/validation (`632-665`):
- SDR format must be one of `24bppYCbCr444`, `16bppYCbCr422`, `12bppYCbCr420`, `32bppRGBA8888` (note: raw SDR API setter only allows 420/RGBA8888, but internal callers may use more).
- HDR format must be one of `24bppYCbCrP010`, `30bppYCbCr444`, `32bppRGBA1010102`, `64bppRGBAHalfFloat`.
- Requires available transfer function inverse OETF for HDR ct, luminance function for HDR cg, OOTF function for HDR ct, reference display peak luminance, YUV→RGB & luminance functions for SDR cg, sample-pixel functions for both formats. Missing feature → `UNSUPPORTED_FEATURE` (`666-788`).

Metadata/geometry initialization (`794-836`):
- `map_width = image_width / mMapDimensionScaleFactor`, `map_height = image_height / mMapDimensionScaleFactor`.
- If map_w or map_h == 0 (scale factor too big relative to image), recompute scale factor: `min(image_w,image_h) / 8` if ≥8 else 1; update `mMapDimensionScaleFactor` (`798-808`).
- Gainmap output format: `24bppRGB888` if multi-channel else `8bppYCbCr400`; gainmap dims `map_width × map_height`, align stride 64; copied color aspects initialized from HDR intent cg/ct/range (`816-819`; comment explains ICC/color association).

Gamut/color-space choice (`707-741`):
- `use_sdr_cg = true` iff same cg, or (`kWriteXmpMetadata` true) or **not** (`hdr.cg==BT2100` or (`hdr.cg==P3` and `sdr.cg!=BT2100`)).
- If `use_sdr_cg`: convert HDR pixel to SDR cg via gamut conversion; SDR stays identity.
- Else: convert SDR pixel to HDR cg; HDR stays identity.
- `gainmap_metadata->use_base_cg = use_sdr_cg`.

Metadata formula constants (`lib/include/ultrahdr/gainmapmath.h:44-48`, `563-564`):
`kSdrWhiteNits=203`, `kHlgMaxNits=1000`, `kPqMaxNits=10000`, `kSdrOffset=1/64`, `kHdrOffset=1/64`.
`getReferenceDisplayPeakLuminanceInNits`: LINEAR/PQ→10000, HLG→1000, SRGB→203, UNSPECIFIED→-1 (`lib/src/gainmapmath.cpp:21-34`).

Two modes by `mEncPreset`:
- `UHDR_USAGE_REALTIME` → **one-pass** (`generateGainMapOnePass`, `821-937`; selected at `1165-1166`).
- `UHDR_USAGE_BEST_QUALITY` (and any other valid preset) → **two-pass** (`939-1163`; selected `1167-1169`).

#### One-pass (realtime)

- Metadata fixed before pixel pass (`826-836`):
  - `max_content_boost[0..2] = hdr_white_nits / 203`
  - `min_content_boost = 1.0`
  - `gamma = mGamma`
  - `offset_sdr = offset_hdr = 0`
  - `hdr_capacity_min = 1.0`
  - `hdr_capacity_max = mTargetDispPeakBrightness / 203` if target set (`!= -1`), else `max_content_boost[0]`.
- Per output gainmap pixel (sampling SDR/HDR at map scale factor):
  - SDR RGB gamma → inverse sRGB OETF (LUT optional) → SDR gamut conversion → clip negatives (`858-874`).
  - HDR RGB gamma → inverse HDR OETF → HDR OOTF (`hdrOotfFn`) → HDR gamut conversion → clip negatives (`876-887`).
  - SDR nits = `sdr_rgb*203`; HDR nits = `hdr_rgb*(203 if hdr.ct==LINEAR else hdr_white_nits)` (`853-854`, `890-891`).
  - Multi-channel: each channel uses `encodeGain(sdr_nits,hdr_nits,metadata,log2Min,log2Max,channel)` (`889-901`).
  - Single-channel: if `use_luminance` true uses luminance function, else max(r,g,b), on each image; then `encodeGain` (`902-916`).
- Does **not** recompute metadata range from content; fixed boost range.
- `encodeGain` formula (`lib/src/gainmapmath.cpp:777-795`):
  ```
  gain = (y_sdr > 0) ? y_hdr / y_sdr : 1
  gain = clamp(gain, min_content_boost[c], max_content_boost[c])
  n = (log2(gain) - log2Min) / (log2Max - log2Min)
  out_u8 = uint8(pow(n, gamma[c]) * 255)
  ```
  (if min==max denominator zero; metadata validation prevents max<min but equal allowed? validation requires only max>=min; API setter min<=max; one-pass with default fixed range could collapse only if config equal; see two-pass epsilon guard.)

#### Two-pass (best quality)

- Allocates temp float gainmap plane(s), tracks min/max per channel (`947-951`, `969-970`).
- Pixel pass computes unquantized log2 gain:
  - `computeGain(sdr_nits, hdr_nits, sdr_offset_nits, hdr_offset_nits) = log2((hdr + hdr_offset)/(sdr + sdr_offset))`; if `sdr < 2/255` clamp max gain to `2.3` (`lib/src/gainmapmath.cpp:801-810`). Offsets in nits: `kSdrOffset*203`, `kHdrOffset*203` (`lib/src/jpegr.cpp:944-945`).
  - Per-channel for multi-channel; single channel luminance/max as above (`1006-1038`).
- After pixel pass (`1079-1100`):
  - allow gain range clamp `[-14.3, 15.6]` for logged gain (covers representable HDR/SDR ratios).
  - client min/max content boost recommendations are applied only where they overlap computed `[gainmap_min,gainmap_max]`; if no overlap keep computed range; guard `fabs(max-min) < FLT_EPSILON → max += 0.1`.
  - If `kWriteXmpMetadata` true, merge channels by min-of-min / max-of-max and fill all 3 (`1066-1077`); XMP supports single-channel metadata only.
- Encode temp plane with `affineMapGain(gain,min,max,gamma)` (`lib/src/gainmapmath.cpp:812-820`):
  ```
  if !(max > min) or !(gain > min): return 0
  if gain >= max: return 255
  n = clamp((gain-min)/(max-min), 0,1)
  if gamma != 1: n = pow(n, gamma)
  return clip(round(n*255), 0,255)
  ```
  Multi-channel writes RGB888 plane; single writes Y plane (`1102-1129`).
- Final metadata from observed range (`1145-1162`):
  - multi: `max_content_boost[i] = exp2(gainmap_max[i])`, `min_content_boost[i] = exp2(gainmap_min[i])`.
  - single: same channel 0 replicated to 3.
  - `gamma = mGamma`, `offset_sdr=kSdrOffset`, `offset_hdr=kHdrOffset`.
  - `hdr_capacity_min = 1.0`; `hdr_capacity_max = target_brightness/203` if set else `hdr_white_nits/203`.
- Threading: job queue with `min(CPU cores,4)` worker threads; row-granularity jobs; output deterministic in pixel math despite parallel scheduling (`lib/src/jpegr.cpp:841-856`, `924-936`, `954-972`, `1051-1064`).

### 5.2 JPEG API-0 (`encodeJPEGR(hdr, dest, quality, exif)`)

`lib/src/jpegr.cpp:281-346`:

1. Choose SDR format from HDR format: P010→YUV420, 30bppYCbCr444→24bppYCbCr444, RGBA1010102/RGBAHalfFloat→RGBA8888; else `INVALID_PARAM` (`283-298`).
2. Allocate `sdr_intent` with chosen fmt, UNSPECIFIED cg/ct/range, same dims, align 64 (`299-301`).
3. `toneMap(hdr, sdr)` (`304`).
4. **Force `mEncPreset = UHDR_USAGE_REALTIME`** regardless of configured preset (`306-308`).
5. `generateGainMap(sdr, hdr, &metadata, gainmap, sdr_is_601=false, use_luminance=false)` (`311-315`).
6. Compress gainmap with `JpegEncoderHelper` via `compressGainMap(gainmap, &jpeg_enc_obj_gm)` (`318-320`).
7. Base ICC = `IccHelper::writeIccProfile(UHDR_CT_SRGB, sdr.cg)` (`322`).
8. If SDR format is RGB, convert raw RGB→YCbCr (`325-334`; NEON variant if compiled); compress SDR with `compressImage(sdr_yuv, quality, icc data, icc len)` (`336-340`); set compressed descriptor cg from sdr cg (`340`).
9. `appendGainMap(&sdr_compressed, &gainmap_compressed, exif, /*pIcc*/nullptr, /*icc_size*/0, &metadata, dest)` (`343-344`).

### 5.3 JPEG API-1 (`encodeJPEGR(hdr, sdr, dest, quality, exif)`)

`lib/src/jpegr.cpp:349-393`:

1. `generateGainMap(sdr,hdr,&metadata,gainmap)` with defaults `sdr_is_601=false, use_luminance=true` (`353-355`).
2. Compress gainmap (`358-360`).
3. ICC base from `(SRGB, sdr.cg)` (`362`).
4. If SDR fmt RGB, convert raw RGB→YCbCr (`364-373`).
5. Convert YUV encoding gamut to `UHDR_CG_DISPLAY_P3` (`376-380`, comment “convert to bt601 YUV encoding for JPEG encode”; actual call `convertYuv(sdr_yuv, sdr.cg, DISPLAY_P3)`).
6. Compress SDR with quality + ICC (`383-387`), set cg (`387`).
7. Append GM with exif, no extra ICC (`390-391`).

### 5.4 JPEG API-2 (`encodeJPEGR(hdr, sdr, sdr_compressed, dest)`)

`lib/src/jpegr.cpp:396-426`:

1. `JpegDecoderHelper::decompressImage(sdr_compressed->data, size, PARSE_STREAM)` parses compressed SDR; checks dimensions vs HDR: if mismatch `INVALID_PARAM` (`399-413`).
2. `generateGainMap(sdr, hdr, &metadata, gainmap)` defaults (`416-418`).
3. Compress gainmap (`421-423`).
4. Call `encodeJPEGR(sdr_compressed, &gainmap_compressed, &metadata, dest)` — i.e. API-4 combine path; base compressed JPEG is preserved, no external EXIF parameter in API-2 (`425`).

### 5.5 JPEG API-3 (`encodeJPEGR(hdr, sdr_compressed, dest)`)

`lib/src/jpegr.cpp:429-487`:

1. Decode compressed SDR via `JpegDecoderHelper::decompressImage` (`433-435`).
2. Determine `sdr_intent.cg` from ICC if present; validate ICC gamut vs descriptor cg (`438-463`). If no ICC, use valid configured cg else reject.
3. Check dims match HDR (`465-473`).
4. `generateGainMap(&sdr_intent, hdr, &metadata, gainmap, sdr_is_601=true)` (`476-479`).
5. Compress gainmap (`482-484`).
6. Combine compressed SDR + gainmap metadata via API-4 path (`486`).

### 5.6 JPEG API-4 (`encodeJPEGR(base_compressed, gainmap_compressed, metadata, dest)`)

`lib/src/jpegr.cpp:490-536`:

1. `JpegDecoderHelper::parseImage(base)` (header-only parse) to detect ICC (`496-497`).
2. If `!metadata->use_base_cg`: parse gainmap JPEG; require gainmap ICC size > 0, else `UNSUPPORTED_FEATURE` (`499-513`).
3. If base has ICC: `appendGainMap(base,gainmap,nullptr,/*icc*/nullptr,0,metadata,dest)` (reuses base ICC via append fallback) (`516-518`).
4. If base lacks ICC: require base compressed descriptor cg valid (`> UNSPECIFIED && <= BT_2100`); generate new ICC `(SRGB, base.cg)` and append with it (`520-533`).
5. No gainmap compression or metadata mutation in this path; `metadata` is supplied by caller / API encoder `m_metadata`.

### 5.7 JPEG container assembly (`JpegR::appendGainMap`)

Implementation `lib/src/jpegr.cpp:1219-1539`; format diagram comments `1174-1218`.

Preconditions:
- If `kWriteXmpMetadata` compile-time true:
  - `!metadata->use_base_cg` → `UNSUPPORTED_FEATURE` (XMP cannot signal alternate application space) (`1224-1232`);
  - `!metadata->are_all_channels_identical()` → `UNSUPPORTED_FEATURE` (`1234-1241`).
- At least one of `kWriteXmpMetadata` / `kWriteIso21496_1Metadata` must be true by static assert (`lib/src/jpegr.cpp:53-61`), controlled by `UHDR_WRITE_XMP` (default false) and `UHDR_WRITE_ISO` (default true) (`CMakeLists.txt:76-77`, `docs/building.md:69-70`).

Assembly steps:

1. **Compute metadata payloads** (for primary and secondary length calculations):
   - XMP secondary packet via `generateXmpForSecondaryImage(*metadata)`; primary XMP packet embeds secondary image length (`1251-1260`, `1367-1377`).
   - ISO secondary metadata via `gainmapMetadataFloatToFraction` + `encodeGainmapMetadata` (`1262-1275`).
   - Secondary image size = gainmap JPEG length + wrappers for XMP and/or ISO metadata as enabled (`1278-1284`).
2. **Extract/normalize EXIF**:
   - Parse base JPEG with `JpegDecoderHelper` (`1288-1289`).
   - If base has EXIF (`getEXIFPos() >= 0`) and caller also supplied `pExif` → `INVALID_PARAM` “unsure which one to use” (`1304-1313`).
   - Else if base has EXIF: copy base JPEG without EXIF segment (`copyJpegWithoutExif`), and set `pExif` to extracted EXIF (`1314-1321`; helper implementation `253-278`).
3. **ICC fallback**: if `pIcc == nullptr && base has ICC`, use base ICC bytes/size so it is emitted (avoids silently dropping ICC during marker skip) (`1326-1332`).
4. Write to `dest` with `Write` (bounds-checked against `dest->capacity`; failure `MEM_ERROR`) (`lib/src/jpegrutils.cpp:90-106`):
   - SOI bytes FF D8 (`1334-1338`).
   - Copy APP0 JFIF segment from base if present at base offset 2 (validates segment fits base) (`1340-1352`).
   - If `pExif`: APP1 marker FF E1, length=2+exif_size, EXIF bytes (`1354-1364`).
   - If XMP enabled: primary XMP APP1 marker/namespace/payload (`1366-1378`).
   - If `pIcc && icc_size>0`: APP2 marker, length=icc_size+2, ICC bytes (`1380-1390`).
   - If ISO enabled: APP2 marker with namespace `urn:iso:std:iso:ts:21496:-1` and 4 zero version bytes (min=0, writer=0) (`1392-1407`).
5. **Reorder primary JPEG** (`1409-1496`):
   - Skip base SOI and APP0 JFIF (already emitted).
   - Iterate base marker segments until SOS (0xDA), handling repeated 0xFF fill, standalone markers, bounds; skip APPn markers except APP13 (preserve APP13 payloads); write remaining DQT/SOF/DHT/etc. (`1429-1459`).
   - Require SOS found; else `INVALID_PARAM` (`1462-1471`).
   - Compute `primary_image_size = bytes_written + 2 + MPF_length + (base_size - sos_offset)`; secondary offset relative to TIFF; generate MPF with primary size, primary offset 0, secondary size/offset (`1473-1492`).
   - Write APP2 marker + MPF payload (`1485-1492`).
   - Copy base bytes from SOS through EOI (`1495-1497`).
6. **Secondary image**:
   - SOI FF D8 (`1499-1502`).
   - If XMP enabled: secondary XMP APP1 namespace + payload (`1504-1515`).
   - If ISO enabled: secondary ISO APP2 namespace + payload (`1517-1528`).
   - Append gainmap JPEG bytes skipping its first 2 bytes (SOI) (`1530-1532`).
7. Set `dest->data_sz = pos` (`1534-1535`).

`generateMpf`/`calculateMpfSize` are in `lib/src/multipictureformat.cpp`; strict MPF association parser is documented in §6.1.

### 5.8 HEIF/AVIF encoding pipelines

Entered only from `uhdr_encode()` for output format HEIF/AVIF and API-0/API-1 (`lib/src/ultrahdr_api.cpp:1673-1790`). Implementation clone in `lib/src/heifultrahdr.cpp` / `lib/src/avifultrahdr.cpp`; codec selected by `mCodec == UHDR_CODEC_AVIF ? heif_compression_AV1 : heif_compression_HEVC` (`heifultrahdr.cpp:544-545`).

`uhdr_owned_buffer_t` is move-only malloc-owned output; `MemoryWriter` grows with realloc, transfers ownership via `release()` (`heifultrahdr.cpp:33-89`); fixed-destination variant rejects null data with `INVALID_PARAM` (`invalidOutputDestination`, `lib/src/ultrahdr_api.cpp:73-79`, `heifultrahdr.cpp:370-379`) and copies with capacity check (`81-98`). Owned variant resets output at entry and leaves empty on failure (`heifultrahdr.cpp:381-395`, `464-477`); tests confirm (`tests/ultrahdr_api_test.cpp:1445-1498`, `2167-2212`).

#### HEIF/AVIF API-0 (`encodeHeicUltraHdrToOwnedBuffer(hdr, dest, quality, exif)`)

`heifultrahdr.cpp:381-448`:

1. Validate `dest` nonnull; `dest->reset()`; `hdr` nonnull (`385-395`).
2. Choose SDR format from HDR format (`P010→YUV420`, `30bppYCbCr444→24bppYCbCr444`, `RGBA1010102`/`RGBAHalfFloat→RGBA8888`); else `INVALID_PARAM` (`396-411`).
3. Allocate SDR image desc same dims, align 64 (`412-414`).
4. `toneMap(hdr, sdr)` (`417`).
5. Force `mEncPreset = UHDR_USAGE_REALTIME` (`421`).
6. `generateGainMap(sdr, hdr, &metadata, gainmap, sdr_is_601 = (sdr.cg == DISPLAY_P3), use_luminance=false)` (`424-428`).
7. If SDR fmt RGB, convert raw RGB→YCbCr (`431-440`).
8. Base ICC `writeIccProfile(UHDR_CT_SRGB, sdr.cg)`; alternate ICC `writeIccProfile(gainmap.ct, gainmap.cg)` (`442-444`).
9. Call common `encodeHeicUltraHdr(sdr_yuv, base_alpha_source=hdr, gainmap, &metadata, dest, quality, exif, baseIcc, alternateIcc)` (`446-447`).

#### HEIF/AVIF API-1 (`...ToOwnedBuffer(hdr, sdr, dest, quality, exif)`)

`heifultrahdr.cpp:464-501`:

1. Validate dest/hdr/sdr nonnull; reset dest (`467-477`).
2. `generateGainMap(sdr, hdr, &metadata, gainmap, sdr_is_601 = (sdr.cg==DISPLAY_P3))` (`479-482`).
3. If SDR fmt RGB convert raw RGB→YCbCr (`484-493`).
4. Base ICC `writeIccProfile(SRGB, sdr.cg)`; alternate ICC `writeIccProfile(gainmap.ct, gainmap.cg)` (`495-497`).
5. Common `encodeHeicUltraHdr(sdr_yuv, base_alpha_source=sdr, gainmap, &metadata, dest, quality, exif, baseIcc, alternateIcc)` (`499-500`).

#### Common HEIF/AVIF container encode (`heifultrahdr.cpp:503-712`)

1. Allocate libheif context; get encoder for format (`544-545`); set base lossy quality = `quality` (`548`).
2. Map SDR fmt to heif chroma via `map_fmt_to_heif_chroma_vars`: 420/422/444 only; computes chroma dims (`252-275`; implementation `heifultrahdr.cpp:252-275`). Create YCbCr `heif_image`; fill Y/Cb/Cr planes from raw descriptor (`551-562`).
3. **Alpha**: `add_alpha_plane(baseImage, base_alpha_source)` (defined `108-159`) only if alpha source fmt is RGBA8888/RGBA1010102/RGBAHalfFloat and any alpha byte !=255; extracts:
   - RGBA8888: byte `(pixel>>24)`.
   - RGBA1010102: 2-bit `(pixel>>30)*85`.
   - RGBAHalfFloat: channel 3 half→float, NaN→0, clamp [0,1], round*255.
   Adds 8-bit `heif_channel_Alpha`, sets `heif_image_set_premultiplied_alpha(image, 0)` (straight alpha); skips if fully opaque (`127-158`; helper `get_alpha_value` `108-125`). Alpha source is HDR intent in API-0, SDR intent in API-1.
4. If baseIcc: set raw ICC profile skipping `ICC_PROFILE` identifier header (`564-568`; `kICCIdentifierSize=14`, `lib/include/ultrahdr/icc.h:80-83`).
5. Base nclx profile (`569-597`): primaries/gamut mapping, transfer mapping, matrix coefficients (for DISPLAY_P3 uses BT.601 matrix recognized special-case `sdr_cg_matrix = sdr.cg==P3 ? UHDR_CG_BT_601 : sdr.cg`, `582-584`), full range flag; options save_two_colr_boxes, save_alpha, output nclx; set nclx on image; encode primary image (`598`); if exif nonnull add EXIF metadata to base handle (`599-601`).
6. Gainmap encode:
   - If multi-channel: convert gainmap RGB888 to YCbCr with `chroma_sampling_enabled=true` (`604-607`), which produces `12bppYCbCr420` (`gainmapmath.cpp:1496-1500` region; exact branch at `convert_raw_input_to_ycbcr` for RGBA/RGB with sampling enabled); then map chroma (420), create YCbCr image, fill Y/Cb/Cr, set encoder chroma (`608-623`).
   - Else single-channel: create monochrome image with Y plane; set encoder parameter `chroma=420` (`624-632`).
   - Gainmap nclx: primaries unspecified, transfer unspecified, matrix coefficients BT.601, full_range from gainmap range (`633-649`; note `gainmap_img_yuv->range`).
   - Convert metadata to fractional form and encode ISO bytes (`651-655`): `gainmapMetadataFloatToFraction` + `encodeGainmapMetadata`.
   - HDR/tmap nclx allocated from gainmap_img cg/ct/range (`657-672`); TODO notes: alternateIcc unused, clli not written (`655-656`, `672`).
   - Set encoder lossy quality = `mMapCompressQuality` (`673`).
   - Call `heif_context_encode_gain_map_image(ctx, baseHandle, encoder, secondaryImage, options, iso_data, iso_data.size(), hdrNclx, &secondaryHandle)` (`674-676`). This stores primary + gainmap derived item in ISO BMFF container (docs: tmap item / dimg / altr / nclx; `docs/api_changes_v1.5_to_v2.0.md:97-106`).
7. Write container with custom writer to `MemoryWriter`, release to `dest` (`678-687`); cleanup all libheif objects (`689-711`). Any `HEIF_ERR_CHECK` sets `UHDR_CODEC_ERROR` with libheif message; memory allocation error codes explicit in some branches (`632-640`, `657-664`); output write maps `heif_error_Memory_allocation_error` to `UHDR_CODEC_MEM_ERROR` (`679-685`).

HEIF/AVIF encode supported SDR internal formats include 420/422/444, but public raw SDR setter allows only 420/RGBA8888; `convert_raw_input_to_ycbcr` maps RGB→YCbCr444 without chroma sampling and →YCbCr420 with sampling; RGBA1010102→30bppYCbCr444 without sampling and P010 with sampling (`gainmapmath.cpp:1380-1600`). Encoder plugin absence (HEVC/AV1 not available) surfaces as `UHDR_CODEC_ERROR` detail containing “Unsupported file-type” or “No encoder”; tests skip/record this (`tests/ultrahdr_api_test.cpp:1342-1351`, `1527-1536`, `1690-1695`).

---

## 6. Decoding pipeline in detail

### 6.1 Probe / container detection

`uhdr_dec_probe` (`lib/src/ultrahdr_api.cpp:2031-2207`):

- Requires input image; sets `probed=true` before checking (`2043-2051`).
- **HEIF/AVIF route (if `UHDR_ENABLE_HEIF`)**: calls `heif_check_filetype(data,size)`; if result `yes_supported` or `maybe` (`2054-2057`):
  - allocate libheif context, `heif_context_read_from_memory_without_copy` (`2058-2062`);
  - primary image handle (`2064-2066`);
  - store primary width/height; validate `is_supported_heif_dimensions` (`width>0 && height>0 && width<=kMaxWidth && height<=kMaxHeight`, helper `638-642`) → `UHDR_CODEC_ERROR` if unsupported (`2067-2075`);
  - get gainmap handle `heif_image_handle_get_gain_map_image_handle` (`2077-2079`);
  - if gainmap handle obtained: store dims; detect monochrome vs multi via `heif_image_handle_get_preferred_decoding_colorspace` (`2082-2091`; `m_gainmap_num_comp=1` if monochrome else 3);
  - get metadata size; validate gainmap dims supported else `UHDR_CODEC_ERROR`; if metadata size >0 get bytes and decode via `uhdr_gainmap_metadata_frac::decodeGainmapMetadata` + `gainmapMetadataFractionToFloat`, copy into `m_metadata`; if metadata size==0 → `INVALID_PARAM` “gain map metadata is empty” (`2093-2134`);
  - errors with gainmap handle/metadata propagate; at end release base/handle/context and **return status** early (`2148-2150`). Thus HEIF probe does not run JPEG fallback when it got a primary handle. If context read or primary handle fails, it frees/falls through to JPEG parser (`2151-2155`).
  - **Probe is structural metadata parse**, does not decode pixels; does not populate compressed base/gainmap/EXIF/ICC blocks.
- **JPEG fallback route** (`2158-2204`):
  - `JpegR::getJPEGRInfo(input, &info)` (`2165`; wrapper `jpegr.cpp:1541-1544` -> `getJPEGRInfo(..., copy=true, require_mpf=false)`);
  - `extractPrimaryImageAndGainMap` scans JPEG via `JpegScanner`, requires at least 1 image, requires ≥2 images for gainmap (only 1 → `INVALID_PARAM` “does not contain gainmap image”), does **not** require valid MPF association in legacy probe, uses image range 0 as primary and range 1 as gainmap, warns if >2 (`lib/src/jpegr.cpp:2157-2234`);
  - `parseJpegInfo` decodes header info (no pixels) for primary/gainmap, copies compressed bytes/icc/exif/xmp/iso into `jpeg_info_struct` (`2236-2280`);
  - `parseGainMapMetadata` from gainmap ISO (preferred) else gainmap XMP (with primary EXIF passed for Apple fallback) → error if neither (`lib/src/jpegr.cpp:1569-1603`); validates/decode fractions→float (`gainmapmetadata.cpp:341-391` calls `uhdr_validate_gainmap_metadata_descriptor`; rejects backward direction flag and invalid ratios);
  - copy metadata into `m_metadata`; dims from parsed info; `m_gainmap_num_comp` from gainmap JPEG components; move primary EXIF/ICC/base JPEG bytes and gainmap JPEG bytes into internal vectors and create `m_*_block` views (`lib/src/ultrahdr_api.cpp:2168-2204`).

**Legacy `is_uhdr_image(data,size)`** (`lib/src/ultrahdr_api.cpp:1842-1870`): creates decoder, sets image, runs `uhdr_dec_probe`; returns 1 iff probe OK, else 0. Header docs call it structural check and warn it does not guarantee runtime can decode (`ultrahdr_api.h:609-621`). Tests show:
- ordinary JPEG → 0 (`tests/ultrahdr_api_test.cpp:539-547`);
- truncated input/null/size<4 → 0 (`1843`, test `539-547`);
- valid HEIF gainmap fixture → 1 even if HEVC decoder unavailable (`896-903`); in HEIF-disabled/no item API conditions nuances below.

**Strict routing predicate `uhdr_is_supported_gainmap_image(data,size)`** (`ultrahdr_api.cpp:1872-1874` → `inspect_gainmap_image_for_c_api` `829-839` → `inspect_gainmap_image` `816-827`):
- null/empty → 0 (`817`).
- JPEG magic `FF D8 FF` → `inspect_jpeg_gainmap` (`611-635`): calls `JpegR::getJPEGRInfoForProbe` (`1546-1549` = getJPEGRInfo copy=false, require_mpf=true) and `parseGainMapMetadata` on gainmap ISO/XMP with primary EXIF. Strict MPF validation (`require_mpf_association`) requires:
  - exactly 2 image ranges;
  - valid MPF segment found at `kMpf`, `MPF\0` signature, big or little endian TIFF, IFD offset bounds, tag count ≤64;
  - valid MPF version `0100` (tags 0xB000), NumberOfImages tag count=1 value=2, MPEntries tag count≥32? (`count < 2*kMPEntrySize` rejected), exactly 2 entries, proper format/type attributes, primary attrs type primary, secondary attrs JPEG, primary offset 0, secondary offset/size exactly match second image range (`jpegr.cpp:2032-2153`); primary-size bookkeeping intentionally tolerated (`2149-2152`). This strict path is used only by routing probe; legacy `uhdr_dec_probe` uses non-strict extraction.
  - ordinary JPEG / two random JPEGs without exact MPF → 0.
- HEIF/AVIF route only if `UHDR_ENABLE_HEIF && UHDR_HAS_HEIF_ITEM_API` (`822-826`; CMake sets compile option when `libheif/heif_items.h` available, `CMakeLists.txt:653-658`):
  - `heif_check_filetype` yes_supported/maybe (`748-750`);
  - read context, primary handle, primary is primary (`752-765`);
  - get gainmap handle (`767-773`);
  - metadata size nonzero and ≤64KiB; decode fractions→float and validate (`775-791`);
  - support policy: primary/gainmap dims >0 and ≤max (`793-798`); layouts: primary `is_supported_heif_layout(handle, allow_monochrome=false)` accepts heif_colorspace_RGB or YCbCr chroma 420/422/444, rejects chroma other; gainmap allows monochrome only if allowed (`658-670`); direct coding only: item type must be `av01` → AV1 or `hvc1`/`hev1` → HEVC (`672-684`), and `heif_have_decoder_for_format` must be true for both (`800-809`);
  - alpha dependencies: `inspect_heif_alpha_dependencies` (`693-743`) returns true if no alpha; if alpha, auxiliary count must be 1..16, all auxiliary alpha type recognized (`urn:mpeg:avc...`, `urn:mpeg:hevc...`, `urn:mpeg:mpegB...`), exactly one alpha, no nested alpha on aux, aux dims/layout supported (monochrome allowed), aux item directly coded and decoder available; any unresolved/other dependency rejects;
  - docs clarify result is routing hint, not decode guarantee, and strict validator covers exact MPF association unlike legacy probe (`ultrahdr_api.h:623-655`).
- if HEIF compiled but no item API, HEIF/AVIF returns 0 (`823-826`; test helper `expectSupportedHeifGainmap`, `tests/ultrahdr_api_test.cpp:220-230`).
- Tests: valid HEIF fixture returns 1 iff HEVC decoder available (`896-903`); ordinary AVIF returns 0 (`924-935`); gainmap-side alpha AVIF accepted (`938-970`).
- **Note discrepancy / verification item**: comment/test at `tests/ultrahdr_api_test.cpp:932-935` says legacy `is_uhdr_image(ordinary_avif)==1`, but the current `uhdr_dec_probe` HEIF branch sets `UHDR_CODEC_ERROR` if gainmap handle is absent (`lib/src/ultrahdr_api.cpp:2078-2146`). Unless patched libheif returns a non-null gainmap handle for ordinary AVIF (not expected), this test expectation conflicts with the code path; flag for spec decision (legacy predicate laxness vs parser behavior). See §10.

### 6.2 Decode output validation/allocation

- Allowed output `(fmt,ct)` pairs (`ultrahdr_api.cpp:2349-2359`; docs `ultrahdr_api.h:700-713`, README table `README.md:53-56`):
  - RGBA8888 + SRGB
  - RGBAHalfFloat + LINEAR
  - RGBA1010102 + HLG or PQ
  - anything else → `INVALID_PARAM` “unsupported output pixel format and output color transfer pair”.
- Decode allocations before dispatch:
  - `dest` = `uhdr_raw_image_ext_t(output_fmt, UNSPECIFIED, output_ct, UNSPECIFIED, img_wd, img_ht, 1)`.
  - gainmap = fmt `8bppYCbCr400` if `gainmap_num_comp==1` else `32bppRGBA8888`, strides align 1, dims gainmap w/h, aspects UNSPECIFIED.
  - `lib/src/ultrahdr_api.cpp:2361-2368`.
- The output raw image descriptor's `fmt` is used by applyGainMap to check supported output transfer/format; applyGainMap additionally rejects `output_ct==SRGB` (handled as shortcut instead) and enforces format pair `LINEAR↔HalfFloat`, `HLG/PQ↔1010102` (`lib/src/jpegr.cpp:1771-1790`).

### 6.3 JPEG decode (`JpegR::decodeJPEGR`, reached for non-HEIF containers)

`lib/src/jpegr.cpp:1606-1668`, called from `uhdr_decode` `lib/src/ultrahdr_api.cpp:2396-2404` (GLES context init if enabled and `output_ct != SRGB || effects nonempty`, `2387-2399`):

1. `extractPrimaryImageAndGainMap(input, primary, gainmap)` (non-strict MPF; requires ≥2 JPEG images; sees all concatenated images) (`1611-1614`).
2. Decode primary JPEG:
   - `JpegDecoderHelper::decompressImage(primary, mode = (output_ct == SRGB ? DECODE_TO_RGB_CS : DECODE_TO_YCBCR_CS))` (`1615-1618`). (SDR base copied as RGB only for SDR output; otherwise decoded to YCbCr full planes.)
3. If `gainmap_img != nullptr || output_ct != SRGB`: decode gainmap JPEG `DECODE_STREAM`; copy to requested `gainmap_img` if nonnull; set `gainmap.cg` from gainmap ICC via `readIccColorGamut` (`1620-1631`). (API `uhdr_decode` always passes nonnull gainmap buffer, so API path always decodes gainmap; direct C++ calls may skip for SRGB output without gainmap request.)
4. If `gainmap_metadata != nullptr || output_ct != SRGB`: `parseGainMapMetadata` using gainmap ISO, else gainmap XMP, passing primary EXIF; copy to output metadata if requested (`1633-1654`).
5. Get SDR descriptor from base decoder; set `sdr.cg = readIccColorGamut(base ICC)` (`1656-1658`). Requires readable ICC for gamut mapping; if unrecognized returns UNSPECIFIED and later apply may error/fallback? `applyGainMap` uses sdr cg; if UNSPECIFIED uses `BT709` fallback (`1834-1836`).
6. If `output_ct == SRGB`: copy raw SDR to `dest` and return (`1659-1662`). No gain map application, **no metadata validation/format**.

   Note: `decodeJPEGR` assumes base image transfer is sRGB (comments `jpegr.cpp:172-174`; inverse sRGB OETF in apply `1921-1926`).
7. Else `applyGainMap(&sdr_intent, &gainmap, &metadata, output_ct, output_format, max_display_boost, dest)` (`1664-1665`).

`JpegDecoderHelper` validation/behavior (`lib/src/jpegdecoderhelper.cpp`):
- JPEG header parse validates dimensions ≥1 and ≤kMax/kMax, num components 1 or 3, sampling factors 1..4 and product limit ≤10, chroma planes not upsampled relative luma (`~307-378`); failure `UHDR_CODEC_ERROR`.
- Decode to RGB if JPEG color space must be YCbCr or RGB (`407-428`); decode to YCbCr if color space must be YCbCr or grayscale (`430-447`); single channel output 8bpp400, multi-channel output determined by subsampling (444/440/422/420/411/410) (`180-205`; decode section `398-497`). Extracts XMP/EXIF/ICC/ISO markers (`~250-300`).
- `parseImage` = `decompressImage(..., PARSE_STREAM)` only parses header/metadata (`jpegdecoderhelper.h:40-58`).

### 6.4 HEIF/AVIF decode (reached when `heif_check_filetype` indicates supported/maybe)

API dispatch `lib/src/ultrahdr_api.cpp:2370-2385` uses `HeifUltraHdr heifApp; heifApp.decodeHeicUltraHdr(...)` for **both** HEIF and AVIF inputs (AVIF decode method exists but is not called from API; `heifultrahdr.cpp:715-894`). Implementation is codec-agnostic libheif decode.

`decodeHeicUltraHdr` (`heifultrahdr.cpp:715-894`):

1. Allocate libheif context; read from borrowed memory (`744-753`); get primary handle (`754`); `get_image_size` validates declared (`ispe`/`clap`) width/height >0 and ≤max, else `UHDR_CODEC_ERROR` (`755`, helper `161-172`).
2. Decode primary to **RGB interleaved RGBA** always (`756-760`): allocate decoding options; `heif_decode_image(..., heif_colorspace_RGB, heif_chroma_interleaved_RGBA)`; map to uhdr fmt (`765`, returns RGBA8888).
3. Resolve primary color aspects from nclx handle or image profile (`761-774`): default `sdr_cg=BT709`, `sdr_ct=SRGB`, `sdr_range=FULL_RANGE`; map primaries/transfer/range inverse; allocate `sdr_intent` fmt RGBA8888 with stride align 64 and copy interleaved plane (`775-783`: `copy_img_plane` copies `width*4` bytes/row into packed plane with stride*4 bytes; `174-200` checks decoded plane is at least declared size, rejecting container size > decoded).
4. If `gainmap_img != nullptr || gainmap_metadata != nullptr || output_ct != SRGB`:
   - get gainmap image handle (`785`); get declared gainmap size with validation (`786`);
   - `heif_get_gainmap_metadata(base_handle,&metadata)` (`787`; helper `341-359`: size, get bytes, decode fraction→float; validates through `gainmapMetadataFractionToFloat` → includes backward direction rejection / ranges);
   - if caller wants metadata copy fields (`789-800`);
   - get preferred decoding colorspace/chroma for gainmap (`801-802`); if not monochrome force RGB interleaved RGBA (`803-806`); decode; if monochrome decode fails, retry as RGBA (`807-814`); errors → `UHDR_CODEC_ERROR`;
   - resolve gainmap nclx: first from gainmap handle/image; `gm_cg = map_matrix_inverse(nclx->matrix_coefficients)` default BT709; `gm_ct = map_transfer_inverse(nclx->transfer_characteristics)` default SRGB; `gm_range` default full (`821-836`);
   - allocate gainmap raw image with stride align 64 and format from `map_heif_chroma_vars_to_fmt` (`825`, `835-836`): monochrome→8bpp400; RGBA→32bppRGBA8888;
   - copy plane(s): monochrome Y → plane0 with bpp 1; else interleaved RGBA → packed with `stride*4` (`841-849`; `copy_img_plane` checks bounds);
   - then override gainmap cg/ct/range from **derived image nclx profile** `heif_image_handle_get_derived_image_nclx_color_profile(base_handle,&nclx)` if available; otherwise use primary sdr aspects (`850-859`); free nclx;
   - if gainmap output requested, `copy_raw_image(gainmap, gainmap_img)` (`864-867`).
5. If `output_ct != UHDR_CT_SRGB`: `applyGainMap(sdr, gainmap, metadata, output_ct, output_format, max_display_boost, dest)`; else `copy_raw_image(sdr, dest)` (`870-875`). Note in SRGB output, if gainmap was decoded (because metadata requested or output) it is still available; `copy_raw_image` copies base.

Container size hardening tests: HEIF rejects container `ispe`/`clap` larger than decoded image (`tests/ultrahdr_api_test.cpp:1801-1833`), missing/oversized `ispe` rejects probe (`1860-1907`); `copy_img_plane` checks decoded plane ≥ declared (`heifultrahdr.cpp:182-187`), `get_image_size` checks declarations (`161-172`). Metadata errors propagate `UNSUPPORTED_FEATURE` for backward flag (`tests/ultrahdr_api_test.cpp:1681-1743`; metadata helper `heifultrahdr.cpp:341-359`; frac-to-float rejects backward at `gainmapmetadata.cpp:367-374`).

### 6.5 Applying a gain map (`UltraHdr::applyGainMap`)

`lib/src/jpegr.cpp:1714-2028`; math helpers `lib/src/gainmapmath.cpp`; constants `lib/include/ultrahdr/gainmapmath.h`.

Validation (`1714-1801`):
- inputs nonnull: sdr, gainmap, metadata; nonzero dims (`1727-1736`);
- dest nonnull and packed plane nonnull; dest dims equal sdr dims; dest stride ≥ sdr width (`1737-1753`);
- max_display_boost finite and ≥1 (`1763-1770`);
- output_ct ∈ {LINEAR,HLG,PQ} (not SRGB) (`1771-1780`);
- dest fmt matches output ct (LINEAR→HalfFloat; HLG/PQ→1010102) (`1781-1790`);
- metadata version must equal `"1.0"` (`1792-1800`);
- `uhdr_validate_gainmap_metadata_descriptor` (`1801`, implementation `lib/src/ultrahdr_api.cpp:533-605`): finite fields, max≥min, min>0, gamma>0, offset_sdr/offset_hdr≥0, hdr_capacity_max > hdr_capacity_min, hdr_capacity_min≥1;
- sdr fmt ∈ {YUV444, YUV422, YUV420, RGB888, RGBA8888}; gainmap fmt ∈ {YCbCr400, RGB888, RGBA8888} (`1802-1830`); plane/stride validation helper `1670-1712`;
- color aspects (`1834-1849`):
  - `sdr_cg = sdr.cg == UNSPECIFIED ? BT709 : sdr.cg`; `hdr_cg = gainmap.cg == UNSPECIFIED ? sdr_cg : gainmap.cg`; `dest.cg = hdr_cg`.
  - if `metadata.use_base_cg` true: `hdrGamutConversionFn = gamut(hdr_cg→sdr_cg)`, `sdrGamutConversionFn = identity`.
  - if false: `hdrGamutConversionFn = identity`, `sdrGamutConversionFn = gamut(hdr_cg→sdr_cg)`.
  - missing conversion fn → `UHDR_CODEC_ERROR`.
- GLES fast path: if GLES context and eligible format/size/contiguity conditions → `applyGainMapGLES` with boost clamped to min(max_display_boost,hdr_capacity_max) (`1851-1866`). This path is optional acceleration; same math contract expected.
- CPU path:
  - `display_boost = min(max_display_boost, metadata.hdr_capacity_max)` (`1873`); `gainmap_weight`:
    ```
    if display_boost != hdr_capacity_max:
      w = (log2(display_boost) - log2(hdr_capacity_min)) /
          (log2(hdr_capacity_max) - log2(hdr_capacity_min))
      w = clamp(w, 0, 1)
    else w = 1
    ```
    (`1875-1884`).
  - `GainLUT(metadata,w)` builds per-channel factor LUT indexed 0..1023 with gamma inverse and `exp2(logBoost*w)` (`lib/include/ultrahdr/gainmapmath.h:464-498`); or scalar `applyGain` if LUT disabled (`lib/src/gainmapmath.cpp:822-838`, `861-877`).
  - Gainmap sampler `GainMapBilinearSampler(gainmap_img, sdr.w, sdr.h)` (`jpegr.cpp:1869-1872`; comment says matches GLES linear sampling at output pixel centers; class defined `jpegr.cpp:72-128`). Support same-size direct `(x,y)` vs scaled bilinear sample (`1929-1946`).
  - Per output pixel:
    - read base SDR pixel via `getPixelFn(sdr.fmt)`; if YUV, convert YUV→RGB via `p3YuvToRgb` (note **always p3YuvToRgb**, not cg-specific; `1915-1920`); then inverse sRGB OETF (LUT optional) → `rgb_sdr` (gamma→linear); `sdrGamutConversionFn` → `rgb_sdr` (`1921-1927`).
    - monochrome gainmap: sample scalar gain; apply gain; multi: sample Color gain; apply gain (`1929-1946`). `applyGain` formula:
      ```
      g = pow(gain, 1/gamma[c])  if gamma[c] != 1
      logBoost_c = log2(min_content_boost[c])*(1-g) + log2(max_content_boost[c])*g
      factor_c = exp2(logBoost_c * gainmap_weight)
      out_c = (base_linear_c + offset_sdr[c]) * factor_c - offset_hdr[c]
      ```
      (`lib/src/gainmapmath.cpp:843-877`; LUT `getGainFactor` matches, index rounds `gain*(1023)+0.5`, clamps; `gainmapmath.h:490-496`).
    - output conversion (`jpegr.cpp:1949-1993`):
      - LINEAR: `hdrGamutConversionFn`; `clampPixelFloatLinear` [0, 10000/203]; pack half-float RGBA with alpha fixed 1.0 (`colorToRgbaF16`, `lib/src/gainmapmath.cpp:1375-1378`); store 64-bit.
      - HLG: scale `rgb * 203/1000`; `hdrGamutConversionFn`; `clampPixelFloat` [0,1]; `hlgInverseOotfApprox`; `hlgOetf` (LUT optional); convert to RGBA1010102; store 32-bit.
      - PQ: scale `rgb * 203/10000`; `hdrGamutConversionFn`; clamp [0,1]; `pqOetf`; convert RGBA1010102.
      - `colorToRgbaF16`/`colorToRgba1010102` in `gainmapmath.cpp` (tests referenced `tests/gainmapmath_test.cpp:2022-2055`).
  - Threading: up to min(cores,4) worker threads over row chunks; scheduling uses aspect ratio delta heuristic but sampling always from original gainmap dims (`1999-2025`).

### 6.6 Post-decode effects

Both JPEG and HEIF/AVIF paths call `apply_effects(dec)` iff effect list nonempty and decode pO status OK (`ultrahdr_api.cpp:2380-2382`, `2406-2408`, `2387-2425` GLES context readback after effects). Decoder effects apply sequentially to **both** `m_decoded_img_buffer` and `m_gainmap_img_buffer` (crop/resize gainmap coordinates scaled by display/gainmap dimension ratios; rotate/mirror same op; details §7). If an effect returns null → `UHDR_CODEC_UNKNOWN_ERROR`; crop invalid dims → `INVALID_PARAM`; resize out-of-range dims → `INVALID_PARAM` (`lib/src/ultrahdr_api.cpp:391-531`).

---

## 7. Editor effects (shared pre-encode/post-decode)

API declarations and docs `ultrahdr_api.h:885-939`; effect descriptors `lib/include/ultrahdr/editorhelper.h:20-96`; implementations `lib/src/editorhelper.cpp`.

### 7.1 Effect list semantics

- Stored in `std::deque<uhdr_effect_desc*>`; API appends (`ultrahdr_api.cpp:2553`, `2586`, `2612`, `2637`); applied in insertion order (`for (auto& it : dec->m_effects)` `ultrahdr_api.cpp:414`; encoder `234`).
- Encoder applies only after effect gating: API-0/API-1 raw paths only (see §2.5); decoder applies after decode for all formats.
- Each effect consumes the current image and produces a new `uhdr_raw_image_ext_t` (align stride 64), preserving fmt/cg/ct/range for rotate/mirror/resize; crop preserves fmt/cg/ct/range (`editorhelper.cpp:268-539`).

### 7.2 Supported raw formats and op semantics

Effect core routines (`editorhelper.cpp:21-87`):
- `rotate_buffer_clockwise(degree 90/180/270)`:
  - 90: `dst[i*dst_stride+j] = src[(src_h-j-1)*src_stride+i]`; dst dims = `(src_h, src_w)`.
  - 180: reverse both axes; dims unchanged.
  - 270: `dst[i*dst_stride+j] = src[j*src_stride + (src_w-i-1)]`; dims `(src_h, src_w)`.
  (Covered by `tests/editorhelper_test.cpp:275-301`.)
- `mirror_buffer`:
  - `UHDR_MIRROR_VERTICAL`: reverses rows (`dst[(src_h-i-1)*dst_stride + j] = src[i*src_stride+j]` effectively via row memcpy) → vertical flip over horizontal axis.
  - `UHDR_MIRROR_HORIZONTAL`: reverses each row (`dst[i*dst_stride+j] = src[i*src_stride + (src_w-j-1)]`).
  (`editorhelper.cpp:52-66`; tests `302-325`.)
- `crop_buffer`: copies `wd × ht` subrect starting `(left, top)` using row memcpy (`69-75`).
- `resize_buffer`: legacy nearest-neighbor-ish `dst[i,j] = src[i*(src_h/dst_h), j*(src_w/dst_w)]` (`79-87`); newer `resize_image_into` uses bicubic interpolation with clamped sampling coordinates (`89-186`), `resize_image` allocates dst and calls it (`188-204`).

Per-format dispatch:
- `apply_rotate` (`268-341`):
  - handles `24bppYCbCrP010`: luma 16-bit plane and UV 32-bit plane (width/2, height/2; strides halved);
  - `12bppYCbCr420`: Y 8-bit + U/V 8-bit planes at half dims;
  - `8bppYCbCr400`: Y plane only;
  - `32bppRGBA1010102` / `32bppRGBA8888`: 32-bit packed;
  - `64bppRGBAHalfFloat`: 64-bit packed;
  - `24bppYCbCr444`: three 8-bit planes;
  - `30bppYCbCr444`: three 16-bit planes;
  - else returns null (caller sees UNKNOWN_ERROR in effects loop).
  - GLES fast path if fmt in {RGBA1010102, RGBA8888, RGBAHalfFloat, YCbCr400} and GL texture exists (`273-279`).
- `apply_mirror` (`343-407`): same format dispatch and GLES fast path (`348-353`).
- `apply_crop` (`409-473`): GLES path for same packed/mono formats (`414-421`); per-format crop; for P010 UV uses left/2/top/2/wd/2/ht/2 and UV stride/2 (`425-433`); YUV420 U/V likewise half coords and strides (`439-445`); **source quirk** for `30bppYCbCr444` (`464-470`): uses `stride[UHDR_PLANE_PACKED]` for all three planes instead of `stride[i]`; record only if 30bpp444 effects are in spec scope.
- `apply_resize` (`475-539`): GLES path (`479-486`); per-format resize dispatch; P010 luma 16-bit full dims and UV 32-bit half dims (`490-499`); YUV420/400 Y plane and U/V half dims (`500-512`); packed 32/64-bit (`513-523`); 444 planar 8/16-bit (`523-537`).

Effect validation in `apply_effects`:
- **Encoder** (`ultrahdr_api.cpp:233-385`):
  - `apply_rotate`/mirror per current raw HDR and optional raw SDR; error if any result null (`369-377`).
  - crop: clamps `left=max(0,left)`, `right=min(hdr.w,right)`, `top=max(0,top)`, `bottom=min(hdr.h,bottom)`; rejects width≤0/height≤0 (`255-289`); for P010 rejects odd crop width/height (`267-276`, `290-299`); if raw SDR present rejects odd crop width/height when SDR fmt is YUV420 (`304-323`); applies crop to HDR and SDR (`300-325`). Note clamping differs from decoded crop check (decoder rejects `right<=left` after clamp? see below).
  - resize: rejects `dst_w<=0 || dst_h<=0 || >max` (`329-340`); rejects odd dims for P010 (`341-349`); rejects odd dims for YUV420 SDR (`354-363`); applies resize.
  - After each effect both HDR and SDR entries replaced/updated (`378-381`).
- **Decoder** (`ultrahdr_api.cpp:391-531`):
  - optional GPU texture creation if GLES enabled, contiguous buffers and resize effect present (`394-412`).
  - crop: `left=max(0,left); right=min(disp.w,right);` rejects `right<=left`; `top/bottom` similarly (`428-456`); computes gainmap crop coords by dimension ratios `wd_ratio=disp.w/gm.w`, `ht_ratio=disp.h/gm.h`, integer divisions `left/ratio`, etc.; rejects gm crop width/height ≤0 (`458-484`); applies crop to display and gm (`486-489`).
  - resize: computes `dst_gm_w = dst_w / (disp.w/gm.w)` integer truncation, similarly height; rejects nonpositive or >max for both display and gm (`490-509`); applies (`511-516`).
  - Both buffers replaced; null result → `UNKNOWN_ERROR` (`519-528`).
- **Effect semantics in tests**: multiple sequence equivalence (`tests/editorhelper_test.cpp:405-493`: mirror H, rotate 180, mirror H, rotate 180 returns original; rotations/mirrors compose; resize dims ×2; crop dims exact); parameterized formats include P010, YUV420, YCbCr400, RGBA1010102, RGBAHalfFloat, RGBA8888 (`494-501`); move of invalid effects tests `547` onward.
- **GPU/GLES**: `uhdr_enable_gpu_acceleration` sets flag; GLES build optional (`UHDR_ENABLE_GLES` default false, `CMakeLists.txt:68`, `docs/building.md:64`). GPU path is allowed to have no effect per header docs (`ultrahdr_api.h:873-883`); API accepts enable in all builds (no-op if not compiled). On decoder JPEG path GLES context initialized only if flag and (`output_ct != SRGB` or effects present) (`ultrahdr_api.cpp:2387-2395`); HEIF decode path in `ultrahdr_api.cpp:2374-2384` does not call `init_opengl_ctxt()`, so GLES acceleration is effectively wired to the JPEG decode path and no-GL context for HEIF in this API flow.

---

## 8. Data formats and metadata semantics

### 8.1 Gain map metadata (public struct → ISO 21496-1 fractions)

Public fields (`ultrahdr_api.h:266-283`): `max_content_boost[3]`, `min_content_boost[3]`, `gamma[3]`, `offset_sdr[3]`, `offset_hdr[3]`, `hdr_capacity_min`, `hdr_capacity_max`, `use_base_cg` (last is int in header; internal ext adds `version` string and conversion helpers `ultrahdrcommon.h:228-257`).

Internal fractional representation (`gainmapmetadata.h:24-93`):
- fields per channel: `gainMapMinN/D`, `gainMapMaxN/D`, `gainMapGammaN/D` (all fraction pairs; gamma numerator/denominator unsigned), `baseOffsetN/D`, `alternateOffsetN/D`; headroom pairs `baseHdrHeadroomN/D`, `alternateHdrHeadroomN/D`; flags `backwardDirection`, `useBaseColorSpace`.
- Flags constants: `kIsMultiChannelMask = 1<<7`, `kUseBaseColorColorSpaceMask = 1<<6` (`gainmapmetadata.h:18-19`).

`gainmapMetadataFloatToFraction(from,to)` (`gainmapmetadata.cpp:394-469`):
- sets `backwardDirection=false`, `useBaseColorSpace=from->use_base_cg`;
- channel count = 1 if `from->are_all_channels_identical()` else 3;
- stores **log2** of content boosts and headrooms as signed/unsigned rationals:
  - `gainMapMax = log2(max_content_boost)`, `gainMapMin = log2(min_content_boost)`;
  - `gainMapGamma = gamma`;
  - `baseOffset = offset_sdr`, `alternateOffset = offset_hdr`;
  - `baseHdrHeadroom = log2(hdr_capacity_min)`, `alternateHdrHeadroom = log2(hdr_capacity_max)`;
- replicates channel 0 to 1,2 when single-channel; failure to represent float as rational → `INVALID_PARAM` (`408-444`).

Wire encode (`gainmapmetadata.cpp:114-193`):
- little-endian stream:
  - `u16 min_version = 0`, `u16 writer_version = 0`;
  - `u8 flags`: bit7 multi-channel, bit6 `useBaseColorSpace`, bit2 backwardDirection (always 0 on encode), bit3 common-denominator bit **reserved must be 0** (always emits independent fraction pairs);
  - `u32 baseHdrHeadroomN`, `u32 baseHdrHeadroomD`, `u32 alternateHdrHeadroomN`, `u32 alternateHdrHeadroomD`;
  - for each stored channel: `s32 gainMapMinN`, `u32 gainMapMinD`, `s32 gainMapMaxN`, `u32 gainMapMaxD`, `u32 gainMapGammaN`, `u32 gainMapGammaD`, `s32 baseOffsetN`, `u32 baseOffsetD`, `s32 alternateOffsetN`, `u32 alternateOffsetD`.
- Preconditions: nonnull; **backwardDirection true → `UNSUPPORTED_FEATURE`**; no denominator zero (headroom and channel denominators) → `INVALID_PARAM`; nothing appended on validation failure (tests `tests/gainmapmetadata_test.cpp:549-560`; reserved bit test `413-443`).

Wire decode (`gainmapmetadata.cpp:196-322`):
- reads version; min_version !=0 → `UNSUPPORTED_FEATURE` (writer_version not enforced); flags; channel count from bit7 (1 or 3); `useBaseColorSpace`; `backwardDirection=(flags&4)!=0`; common denominator bit (`flags&8`) supported for legacy compact format:
  - if common denominator: read u32 denominator (0 → invalid), read headroom numerators and channel numerators `min,max,gamma,baseOff,altOff`; denominators all set common;
  - else independent pairs.
- reject zero headroom/channel denominators → `INVALID_PARAM`; replicate channel0 into missing channels for single-channel;
- returns fraction fields; decode checks only `min_version == 0` (writer_version is read but not enforced beyond that; flags reserved bits 0/1 are ignored except defined bits).

`gainmapMetadataFractionToFloat` (`gainmapmetadata.cpp:341-391`):
- checks nonnull, all denominators nonzero; checks for each channel `max/min` rational ordering (`gainMapMaxN/gainMapMaxD < gainMapMinN/gainMapMinD` → `INVALID_PARAM` “decoded gain map maximum content boost is less than minimum”); **backwardDirection true → `UNSUPPORTED_FEATURE`** (“hdr intent as base rendition is not supported”);
- sets `version = kJpegrVersion` (`"1.0"`); converts:
  - `max_content_boost[c] = exp2(gainMapMaxN/D)`, `min_content_boost[c] = exp2(gainMapMinN/D)`;
  - `gamma[c] = gammaN/gammaD`;
  - `offset_sdr[c] = baseOffsetN/D`, `offset_hdr[c] = alternateOffsetN/D`;
  - `hdr_capacity_max = exp2(alternateHeadroomN/D)`, `hdr_capacity_min = exp2(baseHeadroomN/D)`;
  - `use_base_cg = useBaseColorSpace`;
- finally calls `uhdr_validate_gainmap_metadata_descriptor(to)` (`ultrahdr_api.cpp:533-605`) — further finite/range validation.
- Tests cover independent/legacy common denominator layouts, malformed ratios, zero denominators, backward direction (`tests/gainmapmetadata_test.cpp:186-560`).

### 8.2 XMP / Apple compatibility / EXIF (JPEG)

- XMP GContainer writer generates primary packet containing container directory (primary + gainmap item with secondary length) and secondary packet with `hdrgm:Version/GainMapMin/GainMapMax/Gamma/OffsetSDR/OffsetHDR/HDRCapacityMin/HDRCapacityMax/BaseRenditionIsHDR` values in log2 scale (`lib/src/jpegrutils.cpp:892-...`; constants `451-476`). XMP mode only single-channel metadata (`appendGainMap` precondition, `jpegr.cpp:1234-1241`; two-pass merges channels when XMP enabled `1066-1077`).
- XMP parser `getMetadataFromXMP` strips XMP wrapper, parses XML with `XmlReader`/`XMPXmlHandler`; validates namespace `http://ns.adobe.com/xap/1.0/`; required fields for normal files: Version, MaxContentBoost/HDRCapacityMax; defaults for optional fields (`lib/src/jpegrutils.cpp:659-...`; tests `tests/jpegr_test.cpp:2218`, etc.).
- **Apple compatibility** (`jpegrutils.cpp:736-770`):
  - detects `HDRGainMapVersion` / `HDRGainMapHeadroom` attribute path; if Apple:
    - `version="1.0"`, `gamma=1`, `min_content_boost=1`, `offset_sdr/hdr=0`, `hdr_capacity_min=1`, `use_base_cg=true` (gain map applied in base image color space; no gainmap ICC);
    - max_content_boost and hdr_capacity_max from XMP `HDRGainMapHeadroom` if present, else parse Apple MakerNote EXIF headroom (`getExifAppleHeadroom`, `527-...`); if neither → `UHDR_CODEC_ERROR`.
  - EXIF Apple headroom parser validates TIFF bounds/offsets and Apple Maker Notes header; tests `tests/jpegr_test.cpp:2333-2464` (`readAppleHeadroomFromExif`, `rejectAppleExifOffsetsPastEnd`, `decodeApple`). Recent commit title `e9d95e2` mentions Apple gainmap use base cg.
- `parseGainMapMetadata` precedence (`jpegr.cpp:1569-1603`): if ISO block nonempty (size > 0): require size ≥ namespace length+1; strip namespace bytes; decode fraction→float; ISO wins over XMP; else if XMP nonempty: `getMetadataFromXMP(xmp, exif)`; else `INVALID_PARAM`. (EXIF only passed to XMP parser for Apple fallback.)
- JPEG `parseJpegInfo` extracts XMP/EXIF/ICC/ISO marker payloads into vectors (`jpegr.cpp:2254-2273`); decoder getters expose EXIF/ICC for JPEG probe; HEIF probe does not expose them (blocks empty).

### 8.3 ICC

- Writer supports `BT_709`, `DISPLAY_P3`, `BT_2100` (Rec2020) primaries and transfer profiles; maps gamut to XYZ tags; produces profile with description, primaries, white point, CICP etc. `icc.cpp:404-...`; `readIccColorGamut` reads identifier, validates bounds/tag count, checks CICP primaries (`srgb=BT709`, P3, Rec2020) else XYZ primaries; returns UNSPECIFIED on invalid/validation failure (`icc.cpp:640-720`).
- Base image encoder writes ICC for SDR base: JPEG API0/1 `writeIccProfile(SRGB,sdr.cg)` then passes ICC to JPEG encoder (`jpegr.cpp:322`, `362`); API3/4 if base compressed lacks ICC, generate ICC or reject for base cg invalid (`lib/src/jpegr.cpp:516-533`). Gainmap JPEG ICC written in `compressGainMap` only when `kWriteXmpMetadata` false (`622-630`), i.e. default ISO-only mode; when XMP enabled, no gainmap ICC (XMP metadata carries info). API4 `use_base_cg=false` requires gainmap JPEG ICC (`499-513`).
- tests `tests/icchelper_test.cpp:35-80`.

### 8.4 HEIF/AVIF container mapping

- SDR/gainmap libheif chroma mapping and nclx maps (`heifultrahdr.cpp:202-339`):
  - primaries: BT709→ITU_R_BT_709_5, P3→SMPTE_EG_432_1, BT2100→ITU_R_BT_2020_2_and_2100_0, internal BT601→ITU_R_BT_601_6, unspecified.
  - transfer: LINEAR→linear, PQ→ITU_R_BT_2100_0_PQ, HLG→ITU_R_BT_2100_0_HLG, SRGB→IEC_61966_2_1, unspecified; inverse accepts legacy `ITU_R_BT_709_5` as SRGB (`237-238`).
  - matrix: BT709→709_5, P3→chromaticity_derived_non_constant_luminance, BT2100→2020_2_non_constant_luminance, BT601→601_6, unspecified.
  - formats: 420↔heif_chroma_420, 422↔422, 444↔444, mono↔monochrome, interleaved RGB/RGBA ↔ RGB888/RGBA8888 (`252-315`).
- Decoder: primary decoded RGBA; gainmap decoded mono `heif_channel_Y` or RGBA; uses derived image nclx override if present; size checks before allocation/copy (`161-200`).
- HEIF/AVIF metadata is ISO bytes only (no XMP); encoded with `heif_context_encode_gain_map_image(..., iso_data, ...)` (`651-676`); docs describe tmap derived item / dimg / altr (`docs/api_changes_v1.5_to_v2.0.md:97-106`).
- Alpha: straight 8-bit alpha preserved for RGBA HDR/SDR inputs in HEIF/AVIF; gainmap itself is encoded as non-alpha image; tests `tests/ultrahdr_api_test.cpp:2031-2068`, 938-970.

### 8.5 JPEG container / MPF

- Format layout documented in `jpegr.cpp:1174-1218` and `appendGainMap`; primary JPEG + appended secondary JPEG (gainmap) with MPF APP2 before SOS; primary XMP/ISO/EXIF/ICC inserted.
- `extractPrimaryImageAndGainMap` uses `image_io` JPEG scanner (`JpegScanner`, `JpegInfoBuilder` limit 2 images) to find image byte ranges; supports concatenated JPEG streams (`jpegr.cpp:2157-2234`); requires 2 ranges for decode; strict probe `hasValidMpfAssociation` validates MPF TIFF tags (version 0x0100, NumberOfImages=2, 2 entries, secondary range exact) (`2032-2153`).
- `copyJpegWithoutExif` removes EXIF segment and returns allocated copy; validates positions/size (`jpegr.cpp:253-278`).
- `Write` bounds checks capacity and returns `UHDR_CODEC_MEM_ERROR` if exceeded (`jpegrutils.cpp:90-106`).

---

## 9. Feature inventory and dependency matrix

Legend: “API” = public C API; “internal” = C++ class/helper; “build” = compile-time; “runtime” = codec/plugin availability.

### 9.1 Public encode/decode features

| Feature | Where | Dependencies / limits | Tests / docs |
|---|---|---|---|
| Encoder context lifecycle/create/reset/release | `ultrahdr_api.cpp:925-939`, `1808-1840` | none beyond C++ runtime | API tests; header `ultrahdr_api.h:296-310`, `595-603` |
| Encoder API-0 raw HDR only (tone map→SDR) | `jpegr.cpp:281-346` (JPEG), `heifultrahdr.cpp:381-448` (HEIF/AVIF) | input HDR formats P010/RGBA1010102/RGBAHalfFloat; tone map & gain map math; JPEG or libheif codec | README API-0; tests `ultrahdr_api_test.cpp:676-808`, `1333-1404`, `1518-1586`; app `668-826` |
| Encoder API-1 raw HDR + raw SDR | `jpegr.cpp:349-393`, `heifultrahdr.cpp:464-501` | raw SDR YUV420/RGBA8888, sRGB; codec backend | README API-1; tests `809-830`, `1406-1443`, `1588-1624` |
| Encoder API-2 raw HDR + raw SDR + compressed SDR | `jpegr.cpp:396-426` | JPEG path only; requires compressed SDR JPEG; dimension match; raw SDR used for gainmap; reuses compressed base | README API-2; legacy tests `jpegr_test.cpp:889...`; API test misnamed `832-855` actually registers compressed SDR only (API-3 conditions) — verify test naming |
| Encoder API-3 raw HDR + compressed SDR | `jpegr.cpp:429-487` | JPEG only; decodes compressed SDR for gainmap; ICC/cg validation; needs JPEG decoder | README API-3; API test `832-855`; legacy `jpegr_test.cpp:1176...` |
| Encoder API-4 compressed base + compressed gainmap + metadata | `jpegr.cpp:490-536`, API dispatch `ultrahdr_api.cpp:1614-1628` | JPEG only; metadata via `set_gainmap_image`; base/gainmap JPEG parsers; ISO metadata writer; XMP disabled unless compatible | README API-4; legacy `jpegr_test.cpp:1342-1435`, `1436-1508` (APP13 preserve) |
| HEIF encode (HEIC/HEVC) | `heifultrahdr.cpp:361-712` | build `UHDR_ENABLE_HEIF` + libheif with ISO gain map API; runtime HEVC encoder plugin; only API-0/1 | `docs/api_changes...`; tests `ultrahdr_api_test.cpp:1333-1512`; app extension `.heic/.heif` |
| AVIF encode (AV1) | `avifultrahdr.cpp:361-712` via libheif AV1 | same + runtime AV1 encoder plugin; only API-0/1 | tests `1518-1680`; app `.avif` |
| Decoder context lifecycle/probe/decode/reset | `ultrahdr_api.cpp:1876-1998`, `2000-2029`, `2031-2453` | JPEG decoder + optional libheif | API tests; header |
| Decoder JPEG probe/decode | `jpegr.cpp:1541-1567`, `1606-1668`, `2157-2234` | JPEG parser/decoder (libjpeg), MPF scanner, metadata parser | tests `ultrahdr_api_test.cpp:676-855`, `jpegr_test.cpp:2465...` |
| Decoder HEIF/AVIF probe/decode | `ultrahdr_api.cpp:2053-2156`, `2370-2385`; `heifultrahdr.cpp:715-894` | libheif; runtime codec decoder plugin (HEVC/AV1); container size hardening; alpha decode | tests `1333-1443`, `1518-1624`, `1804-1907`, `2031-2068`; docs |
| Decoder output formats: RGBA8888/SRGB, RGBAHalfFloat/LINEAR, RGBA1010102/HLG,PQ | validation `ultrahdr_api.cpp:2349-2359`; apply `jpegr.cpp:1951-1990` | color math OETF/transfer; format conversions; LUTs | README table `53-56`; tests |
| Decode applies gain map / display boost weight | `jpegr.cpp:1714-2028`; math `gainmapmath.cpp:777-920` | metadata, sampler, gamut conversions, LUT; `max_display_boost >=1` | math tests `gainmapmath_test.cpp:1645-1777`, `2057-2276`; apply tests `jpegr_test.cpp:1590...`, `1868...`, `1943...`, `2006...` |
| Getter surface (dims, metadata, exif, icc, compressed base/gainmap, decoded images) | `ultrahdr_api.cpp:2209-2326`, `2429-2453` | prerequisites documented §3.3 | tests `1370-1377`, `1555-1559` |
| Routing probes (`is_uhdr_image`, `uhdr_is_supported_gainmap_image`) | `ultrahdr_api.cpp:611-839`, `1842-1874` | JPEG scanner/MPF, optional libheif item API (`UHDR_HAS_HEIF_ITEM_API`), runtime decoders | tests `539-547`, `896-970`; header docs `609-655` |

### 9.2 Modifiable encoder settings / pipelines

| Feature | Implementation | Dependency / behavior |
|---|---|---|
| Quality (base/gainmap, [0,100]) | `ultrahdr_api.cpp:1416-1453`; used `jpegr.cpp:338,385,626`, `api 1609-1613,1640,1656,1695,1711,1753,1769`; HEIF `heifultrahdr.cpp:548,673` | libjpeg `jpeg_set_quality`; libheif `heif_encoder_set_lossy_quality`; defaults 95; setter accepts HDR/SDR labels but only BASE/GAIN_MAP consumed |
| Gainmap scale factor (downsample map) | `ultrahdr_api.cpp:968-1002`; geometry `jpegr.cpp:794-819`; resizing/sampling | range (0,128]; if map dims zero, auto-adjusts scale factor (`798-808`); applies only encode (not base); affects map dims & sampling |
| Multi-channel gainmap (RGB) vs single-channel (mono) | `ultrahdr_api.cpp:941-966`; generation `jpegr.cpp:816-819`, `889-917`, `1006-1038`; apply `1929-1946`; HEIF `604-632`; metadata flags `gainmapmetadata.cpp:133-142` | 3 channels vs 1; HEIF gainmap: multi-channel converted to YCbCr420 (with sampling enabled) or single-channel monochrome; metadata channel count |
| Gain map gamma | `ultrahdr_api.cpp:1004-1036`; formulas `gainmapmath.cpp:782-795`, `822-877`; metadata encode/decode | positive finite; applied in encode quantization (`pow(n,gamma)`) and decode inverse (`pow(gain,1/gamma)`); LUT inversion |
| Min/max content boost recommendation | `ultrahdr_api.cpp:1073-1127`; two-pass application `jpegr.cpp:1085-1100`; one-pass fixed ignores recommendation (`826-836`); tests | linear scale; finite; max≥min; min>0; recommendation only applied to overlapping range in 2-pass; default sentinel FLT_MIN/FLT_MAX; equal endpoints accepted by setter (edge case §10.2) |
| Target display peak brightness (nits) | `ultrahdr_api.cpp:1129-1164`; metadata capacity `jpegr.cpp:832-836`, `1158-1162` | finite [203,10000] in setter; -1 sentinel only internal default (rejected if passed); sets `hdr_capacity_max = nits/203` |
| Encoding preset realtime / best quality | `ultrahdr_api.cpp:1038-1071`; two-pass vs one-pass `jpegr.cpp:1165-1169`; API-0 overrides to realtime `308`, `421` | enum; controls gainmap generation algorithm; force realtime for internally tone-mapped API-0 |
| Output format JPG/HEIF/AVIF | `ultrahdr_api.cpp:1495-1536`, dispatch `1608-1790`; build HEIF | `UHDR_ENABLE_HEIF`; HEIF/AVIF only API0/1; invalid enum gives UNSUPPORTED_FEATURE |
| EXIF insertion | `ultrahdr_api.cpp:1455-1493`; JPEG append `1304-1364`; HEIF `599-601`; conflict with base EXIF `1304-1313`; API-4 ignores external | copies bytes; no validation; conflicts -> INVALID_PARAM; HEIF `heif_context_add_exif_metadata` |
| ICC profile generation/parsing | `icc.cpp:404-720`; base/gainmap use `jpegr.cpp:322,362,516-533,622-630`; HEIF `564-568,633-676` | BT709/P3/BT2100; sRGB transfer assumption for base; gainmap ICC in JPEG only when XMP disabled; HEIF nclx/ICC path |
| APP13 preservation | `jpegr.cpp:1453-1457` (reorder loop skips APP0-APP15 markers except APP13/0xED, so APP13 segments are copied through to output) test `1436-1508` | JPEG remux preserving Photoshop/IPTC payloads |
| JPEG APP0 JFIF preservation/reorder | `jpegr.cpp:1340-1352`, `1422-1426` | JPEG marker reorder contract |
| MPF writer / strict parser | `multipictureformat.cpp`, `jpegr.cpp:1473-1492`, `2032-2153` | 2 image MPF; strict validation for routing |
| Gain map metadata write ISO 21496-1 | `jpegr.cpp:1262-1275`; `gainmapmetadata.cpp:114-193`; `heifultrahdr.cpp:651-655` | compile option `UHDR_WRITE_ISO` default ON; required unless XMP on; exact wire layout §8.1 |
| Gain map metadata write XMP | `jpegr.cpp:1254-1260,1366-1377,1504-1515`; `jpegrutils.cpp:892+` | compile option `UHDR_WRITE_XMP` default OFF; only single-channel identical metadata & `use_base_cg=true`; writes log2 values |
| Gain map metadata read precedence ISO > XMP | `jpegr.cpp:1569-1603`; HEIF `heifultrahdr.cpp:341-359,787` | ISO namespace check; XMP parser/Apple; fraction validation; version `"1.0"` |
| Apple gainmap compatibility | `jpegrutils.cpp:736-770`, `527-...`; decode test `jpegr_test.cpp:2333-2464` | XMP Apple keys + EXIF MakerNote headroom fallback; defaults use_base_cg true |
| Alpha preservation (HEIF/AVIF) | `heifultrahdr.cpp:108-159`, `563`; decode `803-849` | straight alpha; RGBA formats; only when non-opaque; tests `ultrahdr_api_test.cpp:2031-2068` |
| Raw RGB→YCbCr conversion for base | `jpegr.cpp:327-334`, `366-373`; HEIF `433-440`, `486-493`; math `convert_raw_input_to_ycbcr` in `gainmapmath` | supports RGBA8888/RGBA1010102/RGBAHalfFloat; NEON variant when ARM intrinsics; tests `gainmapmath_test.cpp:559-698` |
| YUV gamut conversion for JPEG base | `jpegr.cpp:376-380`; `UltraHdr::convertYuv` `538-620` | matrix coefficients for 709/P3/BT2100; 420/444 planar transform; NEON optional |
| Tone mapping HDR→SDR (API-0) | `jpegr.cpp:2322-2559`; `globalTonemap` `2282-2313` | HDR formats P010/30bpp444/RGBA1010102/RGBAHalfFloat; sdr formats YUV420/444/RGBA8888; headroom `hdr_white/203`; ReinhardMap; SDR cg=P3 ct=sRGB range=full; tests via API-0 round trips (math core tested indirectly) |
| JPEG encode/decode wrappers | `jpegencoderhelper.cpp`, `jpegdecoderhelper.cpp`, `jpegrutils`, `image_io` | libjpeg/libjpeg-turbo ABI; marker extraction; JPEG max dims/components/sampling checks; tests `jpegencoderhelper_test.cpp`, `jpegdecoderhelper_test.cpp` |
| HEIF/AVIF container writer/reader | `heifultrahdr.cpp`, `avifultrahdr.cpp` (identical) | libheif with ISO 21496-1 gain map API; HEVC/AV1 encoder/decoder plugins; ISO BMFF; tests with plugin availability skips |
| Buffer sizing / owned output | JPEG estimate `ultrahdr_api.cpp:1619-1622`, `1632-1634`; HEIF owned dynamic `1689-1724`; `copyOwnedBufferToCompressedImage` `81-98`; `Write` | `UHDR_CODEC_MEM_ERROR` on fixed buffer too small, output untouched in copy helper tests `1191-1217`, `1475-1498`, `1656-1680`, `2167-2212` |
| Hardened input validation | all API setters; `uhdr_validate_gainmap_metadata_descriptor`; `inspect_*`; `validateApplyGainMapImagePlanes`; size limits; checked arithmetic in ext constructors | No panics on null/invalid; tests invalid args `jpegr_test.cpp:461-...`, `ultrahdr_api_test.cpp:539-670`, `gainmapmetadata_test.cpp:263-560` |

### 9.3 Effects / acceleration / auxiliary features

| Feature | Where | Dependencies / notes |
|---|---|---|
| Mirror effect | `ultrahdr_api.cpp:2523-2556`; `editorhelper.cpp:52-66,343-407`; apply both buffers | dir VERTICAL/HORIZONTAL; supported formats; GLES optional; tests `editorhelper_test.cpp:302-325,405-493` |
| Rotate effect | `ultrahdr_api.cpp:2558-2589`; `editorhelper.cpp:21-49,268-341` | 90/180/270 clockwise; changes dims for 90/270; GLES optional |
| Crop effect | `ultrahdr_api.cpp:2591-2615`; encoder clamp/check `233-325`; decoder `428-489`; `editorhelper.cpp:69-75,409-473` | API takes `left,right,top,bottom`; encoder clamps to image bounds, rejects ≤0/odd for subsampled; decoder scales gainmap coords; no validation at add |
| Resize effect | `ultrahdr_api.cpp:2617-2640`; encoder `327-366`; decoder `490-516`; `editorhelper.cpp:79-204,475-539` | validates destination dims at encode/decode; P010/YUV420 odd dims restrictions; gainmap destination scaled in decoder; GPUs optional |
| Multi-effect ordering | `m_effects` deque; loops encoder `234-382`, decoder `414-529` | applied in configured order; tests `editorhelper_test.cpp:405-493` |
| GPU/GLES acceleration | `ultrahdr_api.cpp:2495-2521`, GLES internals `lib/src/gpu` (not read in detail), `editorhelper.cpp` GLES guards | build `UHDR_ENABLE_GLES` (CMake `356-378`, default OFF), EGL/GLES3; optional fast path; API hint can do nothing (`ultrahdr_api.h:873-883`) |
| ARM NEON intrinsics | `UHDR_ENABLE_INTRINSICS` build (default ON); `gainmapmath.cpp` conditional kernels, `editorhelper.cpp:225-250`; tests `gainmapmath_test.cpp:1041...`, `1281...` | ARM NEON only; x86 no SIMD effect; build option `docs/building.md:63` |
| Multithreading (encode/decode) | `JobQueue` in `jpegr.cpp:130-222`, used generateGainMap/toneMap/applyGainMap; max 4 workers | `std::thread` / `Threads` CMake dependency; deterministic math |
| SMPTE 2094-50 AGTM (dynamic metadata) | `agtm.h`, `agtm.cpp:19-280`; build option `UHDR_ENABLE_SMPTE2094_50` default OFF (`CMakeLists.txt:70`, `docs/building.md:66`); tests `tests/agtm_test.cpp:44-...` | internal `smpte2094_50` dependency (pchip/utils); generates gainmap from HDR + dynamic metadata; **not connected to public encode/decode API** in current code |
| Java/JNI wrapper | `java/` (`UltraHdrApp.java`, `jni/ultrahdr-jni.cpp`); CMake `UHDR_BUILD_JAVA` `CMakeLists.txt:62,438-454` | optional build; Android build `Android.bp` |
| Benchmark | `benchmark/`, `UHDR_BUILD_BENCHMARK` `CMakeLists.txt:59,484...` | downloads resources at configure (`CMakeLists.txt:812-830`) |
| Fuzzers | `fuzzer/ultrahdr_enc_fuzzer.cpp`, `ultrahdr_dec_fuzzer.cpp`, `ultrahdr_legacy_fuzzer.cpp`; docs `docs/fuzzers.md:1-75` | `UHDR_BUILD_FUZZERS` forces deps (`CMakeLists.txt:94`), sanitizers; fuzz API calls including effects/GPU |
| Android build integration | `Android.bp:36-121` sets `UHDR_ENABLE_INTRINSICS`, `UHDR_WRITE_ISO`, `UHDR_WRITE_XMP`; builds separate `libjpegencoder`/`libjpegdecoder`; on `android` target adds `lib/src/gpu/*` and `-DUHDR_ENABLE_GLES`; arm/arm64 add NEON sources; does **not** list HEIF/AVIF sources, so Android.bp is JPEG-only | NDK/Android; `libimage_io`, `libjpeg`, `liblog`, EGL/GLESv3 on Android |
| Build/platform options | `CMakeLists.txt:55-77`, `docs/building.md:42-71` | shared/static, examples/tests/benchmark/fuzzers/java/packaging, logs, install, intrinsics, GLES, Werror, SMPTE, HEIF, XMP/ISO, sanitize, `UHDR_MAX_DIMENSION` |
| Demo CLI app | `examples/ultrahdr_app.cpp:1435-1794`; encode `668-826`, decode `828-907` | reads raw files, sets API based on flags, auto output container from output extension `.jpg/.jpeg`, `.heic/.heif`, `.avif` (`770-783`); probe mode `-P` only prints metadata (`854-861`); PSNR/support converters `910-1434` |
| Logging | `ultrahdrcommon.h:36-118`, CMake `UHDR_ENABLE_LOGS` default OFF | `ALOG*` macros; compile-time logging flag |
| Tests framework | `tests/*`, CMake `UHDR_BUILD_TESTS`, GoogleTest; fixtures in `tests/data` | see test list below |

### 9.4 Test coverage map (useful as spec examples)

- `tests/ultrahdr_api_test.cpp`:
  - routing probes/invalid input `539-547`; invalid setter immutability `549-578`; content boost overlap `582-670`;
  - JPEG API-0/1/2(names) tiny matrix decode `676-855`;
  - HEIF decode/AVIF decode/probe codec availability `896-970`, `1333-1624`, `1681-1743`, `1801-1907`, `2031-2068`, `2070-2092` (HEIF disabled), `2085-2165` (boost floor/gamma), alpha preservation;
  - API output buffer validation `1191-1217`, `1475-1498`, `1656-1680`, `2167-2213`; metadata propagation errors `1681-1743`.
- `tests/jpegr_test.cpp`:
  - legacy API invalid arg matrices API0 `461-611`, API1 `614-887`, API2 `889-1175`, API3 `1176-1341`, API4 `1342-1435`, APP13 preserve `1436-1508`, decode invalid args `1509-1546`, legacy decode descriptor preservation `1548-1583`, applyGainMap invalid/extreme/sampling `1590-2217`, XMP/Apple tests `2218-2464`, encode/decode parameterized tests `2465-3308`, profiling `3309-3403`, copyJpegWithoutExif `3404-3442`.
- `tests/gainmapmetadata_test.cpp` wire format/round trips/zero denominators/backward flag `186-560`.
- `tests/editorhelper_test.cpp` ops/order/arg validation/GLES texture test `275-...`, `506-...`, `547-...`.
- `tests/gainmapmath_test.cpp` math/color/conversions/NEON/LUT/gain compute/apply `446-2276`.
- `tests/agtm_test.cpp` AGTM `44-...`.
- `tests/icchelper_test.cpp`, `jpegencoderhelper_test.cpp`, `jpegdecoderhelper_test.cpp`.

---

## 10. Notes for writing the AnTT/Rattle formal spec

### 10.1 Suggested AnTT model structure

1. **Pure data types**:
   - `ImageFmt`, `Gamut`, `Transfer`, `Range`, `Intent`, `Codec`, `ErrCode`, `RawImage` (width/height/format/aspects/planes+strides abstracted as total byte buffers with size invariants), `CompressedImage`, `GainMapMetadata`, effect descriptor union (`Mirror|Rotate|Crop|Resize`).
   - Real-valued color model (`R,G,B` floats) and rational `GainFrac` fields for ISO metadata; separate integer wire types.
2. **State machine as inductive datatype**:
   ```
   EncState = EncConfigure(ConfigState) | EncEnd(ConfigState, EncodeResult)
   DecState = DecConfig(DecInputState) | DecProbed(DecProbedState, ProbeResult)
            | DecEnd(DecProbedState, DecodeResult)
   ```
   with `ConfigState`, `DecInputState`, etc. as records corresponding to §2.1/§3.1.
3. **Transitions**:
   - Pure update functions for each setter: preconditions (handle type, parameter predicates, `state` variant = Configure) and postcondition (state unchanged & error or state updated & OK).
   - `encode` transition: consumes EncConfigure, produces EncEnd with `result = encode_impl(config)`, with all validation/effects/dispatch order encoded exactly (including `sailed` latching even on failure). `get_encoded_stream` projection returns output iff result OK.
   - `probe` transition: DecConfig → DecProbed(result, probed_fields); DecProbed → same cached result; `decode`: DecConfig → probe result (stay DecConfig if probe fails? In implementation probe sets `probed=true` even on failure, so after probe failure state is DecProbed; decode returns error without sailing. For formal purity: `decode` from DecConfig first runs probe which always transitions to DecProbed; if probe OK then to DecEnd with decode result; else remains DecProbed). Model carefully.
   - Reset transitions to initial config state.
4. **Functional pipelines**:
   - Define `generate_gain_map(sdr,hdr,cfg) -> (metadata,gainmap)` with one-pass/two-pass branch; prove metadata constraints (`min>0`, `max>=min`, `hdr_capacity_max>hdr_capacity_min`, etc.) for 2-pass under assumptions; document one-pass metadata may violate min<=max if configured equal? `uhdr_validate_gainmap_metadata_descriptor` only requires max>=min, so equal allowed at API setter; `encodeGain` division by zero if max==min? `uhdr_enc_set_min_max_content_boost` allows min==max (only `max<min` rejected) → `encodeGain` denominator `log2(max)-log2(min)=0` → NaN; potential spec obligation: either restrict min<max or specify behavior. Flag as edge case!
   - Define `apply_gain_map(base,gm,metadata,display_boost,output_cfg)` per formulas §6.5; prove monotonic/bounds properties if needed.
   - Define `tone_map(hdr) -> sdr` with exact formula/pixel formats; define `append_gainmap`, `parse_gainmap_metadata`, `pack/unpack ISO fractions`, `parse/build MPF`, `build/parse XMP`.
   - Define effect ops and composition; prove order semantics and dimensions/bounds.
5. **Theorems/invariants to state**:
   - Setter non-interference: invalid call `post state = pre state ∧ result ≠ OK` (for all setters; valid call in sailed state `INVALID_OPERATION` and no mutation, respecting validation order exceptions).
   - Probe sticky/caching; getter gates as exact `null`/`-1` predicates.
   - Encode end-state latch: `uhdr_encode` called twice returns same status; no effects re-applied.
   - Metadata round-trip: `decode(encode(m))` returns float metadata within rational approximation error (positive ranges), rejects backward direction and malformed denominators; ISO wire layout exactly §8.1.
   - Gainmap encode/apply inverse relationship within quantization error for simple single/multi channel and `use_base_cg` cases.
   - Buffer safety: all reads/writes within declared dimensions/capacity; output never written past capacity; failures return error and (where specified) leave destination untouched (HEIF fixed copy; metadata encode validation).
   - Container invariants: JPEG output contains primary+gainmap ranges with MPF pointing exactly to secondary; `is_uhdr_image`/strict routing predicates match structural conditions; HEIF output contains primary tmap metadata; no out-of-bounds reads from untrusted container sizes.

### 10.2 Ambiguities / source quirks to decide before formalizing

1. **HEIF legacy probe test vs implementation** (§6.1): `tests/ultrahdr_api_test.cpp:932-935` expects `is_uhdr_image` of ordinary AVIF =1, while `uhdr_dec_probe` code returns error when gainmap handle missing (`lib/src/ultrahdr_api.cpp:2077-2146`). Confirm intended legacy semantics or whether patched libheif returns non-null handle; otherwise tests/spec disagree.
2. **Encoder `m_metadata` reset omission**: `uhdr_reset_encoder` does not initialize `m_metadata` (`lib/src/ultrahdr_api.cpp:1808-1840`), while `uhdr_decoder_private::m_metadata` is zeroed in reset (`2489`). API-4 only reaches metadata after `uhdr_enc_set_gainmap_image` copies it, so likely benign, but formal state reset should specify metadata cleared or unobservable.
3. **Output format setter wrong error code**: invalid `media_type` returns `UNSUPPORTED_FEATURE` (`1495-1520`) while header doc says `INVALID_PARAM` for invalid param and `UNSUPPORTED_FEATURE` for unsupported media type; decide exact classification.
4. **Target brightness sentinel**: `-1.0f` is internal “unset” (`ultrahdr_api.cpp:1835`, `jpegr.cpp:832-836,1158-1162`, jpegr legacy validation `2632-2638` allows -1), but public setter rejects `<203` including -1 (`1140-1148`). Only reachable as default; formal setter spec must reflect this.
5. **Content boost equal endpoints**: public setter allows `min == max` (`1073-1127`), while one-pass `encodeGain` divides by `log2(max)-log2(min)` (`gainmapmath.cpp:791-794`) and two-pass guards epsilon (`jpegr.cpp:1097-1099`); one-pass with equal explicit min/max may produce NaN/unspecified. Decide restriction or spec of degenerate behavior.
6. **Effect direction naming/compat**: header prose labels `UHDR_MIRROR_VERTICAL` “flip over x axis”, `HORIZONTAL` “flip over y axis” (`ultrahdr_api.h:210-213`), implementation’s VERTICAL reverses rows (bottom-to-top) and HORIZONTAL reverses columns (`editorhelper.cpp:54-64`). Formal spec should use matrix definitions in §7.2.
7. **`uhdr_enc_set_raw_image` cross-intent resolution check before sailed** (and output format codec check before sailed): error precedence matters for callers; encode exact order in AnTT transition guards.
8. **API-4 metadata/EXIF handling**: `m_exif` from `uhdr_enc_set_exif_data` is ignored in API-4 (encode path passes no exif; `appendGainMap` uses base embedded EXIF only) (`ultrahdr_api.cpp:1624-1628`, `jpegr.cpp:1286-1321`); API-4 `m_metadata.version` is set from `kJpegrVersion` at copy construction even though public metadata has no version field (`1624`). Decide expected spec.
9. **HEIF probe/decoder item inspection**: strict `uhdr_is_supported_gainmap_image` depends on `UHDR_HAS_HEIF_ITEM_API`; if absent returns 0 for HEIF/AVIF, while legacy `is_uhdr_image` and HEIF decode may still work (`ultrahdr_api.cpp:822-826`; docs `623-655`). This is build-conditional behavior to encode as config parameter.
10. **API-2/API-3 naming in tests**: `JpegEncodeApi2AndDecode` test at `tests/ultrahdr_api_test.cpp:832-855` registers only raw HDR + compressed SDR (no raw SDR), which is API-3 per README/implementation; legacy tests cover API-2 separately (`jpegr_test.cpp:889-1175`). Do not rely on test name for scenario mapping.
11. **GH issue / fuzzer path not inspected**: GLES implementation (`lib/src/gpu`), AGTM submodule details, Java JNI wrapper semantics are auxiliary; if in Rattle scope, need separate reads (we only noted API-level hooks/constraints).
12. **HEIF/AVIF output format support docs vs build**: header docs say HEIF/AVIF `UHDR_CODEC_HEIF` supported when built `UHDR_ENABLE_HEIF` (`ultrahdr_api.h:495-505`), but enum includes AVIF too; actual setter accepts both under HEIF build (`1503-1512`). AVIF is HEIF-container with AV1 codec via libheif (`heifultrahdr.cpp:544-545`).

---

## 11. Quick source map (for follow-up spec implementation)

- State machine + validation: `lib/src/ultrahdr_api.cpp` (all API functions; critical ranges §2-§4).
- Encoder/decoder JPEG pipeline, gainmap compute/apply, metadata parse, tone map, MPF/JPEG assembly: `lib/src/jpegr.cpp`.
- Gainmap math/color conversions/LUTs/pixel access: `lib/src/gainmapmath.cpp`, `lib/include/ultrahdr/gainmapmath.h`.
- ISO metadata fraction serialization/validation: `lib/src/gainmapmetadata.cpp`, `lib/include/ultrahdr/gainmapmetadata.h`.
- XMP/EXIF/Apple parser + MPF writer: `lib/src/jpegrutils.cpp`, `lib/src/multipictureformat.cpp`, `lib/include/ultrahdr/jpegrutils.h`.
- JPEG codec wrappers: `lib/src/jpegdecoderhelper.cpp`, `lib/src/jpegencoderhelper.cpp`.
- ICC generation/reading: `lib/src/icc.cpp`, `lib/include/ultrahdr/icc.h`.
- Effects: `lib/src/editorhelper.cpp`, `lib/include/ultrahdr/editorhelper.h`.
- HEIF/AVIF containers: `lib/src/heifultrahdr.cpp`, `lib/src/avifultrahdr.cpp` (near-identical), headers.
- Internal types/defaults: `lib/include/ultrahdr/ultrahdrcommon.h`; public header `ultrahdr_api.h`.
- Scenario docs: `README.md`, `ultrahdr_api.h:507-585`, `docs/api_changes_v1.5_to_v2.0.md`.
- Build/deps/options: `CMakeLists.txt`, `Android.bp`, `docs/building.md`.
- Example semantics: `examples/ultrahdr_app.cpp`; tests as §9.4.
