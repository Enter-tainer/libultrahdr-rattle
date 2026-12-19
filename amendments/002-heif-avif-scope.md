# Amendment 002 — HEIF/AVIF scope via the codec FFI boundary

## Lock metadata

| field | value |
|---|---|
| amendment | 002 |
| date | 2026-12-19T22:54:19Z |
| base spec | `SPEC.md` v1 (locked), sha256 `8afef01d48a072482accb5532e16730e958c8e0b1319828fe391b082f3a9657e` |
| base lock | `SPEC.lock.md` sha256 `99d06523fd31bf7f1b1963a597a3947a55ae77345974737a6d4ade411c9312c2` |
| locked source | google/libultrahdr @ `e9d95e2` |
| locked tree commit | `866adb3bd7f2b89214398020716b07685ebe2621` |
| authored on | branch `amendffi`, base HEAD `8d73e01` |
| base files modified | **none** (`SPEC.md` and `SPEC.lock.md` byte-identical to lock) |
| policy followed | `SPEC.md` §8 and `SPEC.lock.md` Rule: append only `amendments/NNN-*.md`; `SPEC.lock.md` is frozen, so the amendment list/metadata lives in this file |
| status | normative amendment for the `amendffi` line; base SPEC unchanged except the clauses explicitly qualified below |
| depends on | amendment 001 (shared codec FFI boundary rules, axiom semantics, observability, trace); this file applies the same boundary to HEIF/AVIF |

## 1. Declared changes to SPEC clauses

This amendment **extends/qualifies only**:

- **§0.2 item 1** — the blanket exclusion of HEIF/AVIF containers and HEVC/AV1 codecs is
  replaced: HEIF/AVIF are **in scope** via libheif (HEVC via `heif_compression_HEVC`, AV1 via
  `heif_compression_AV1`; AVIF is HEIF-container/AV1 through libheif, not libavif) behind the
  memory-only FFI boundary of §3. No pure-Rattle HEVC/AV1 implementation is required or claimed.
  The out-of-scope GPU, platform-specific intrinsics, Java/JNI, Android.bp, fuzzer/benchmark and
  time/side-channel exclusions remain unchanged.
- **§7 item 4** — resolves the HEIF/AVIF stage-2 question: they are included under this
  amendment's boundary rather than deferred. If owners reject this amendment, it is withdrawn and
  §0.2 item 1's exclusion remains, with the coverage gap recorded in the final report (do not
  silently claim all functionality).
- **§2 S1/S5/S7** — as in 001, totality/bounds guarantees that reach libheif code are conditional
  on the listed `#[total]`/write-bound/thread-safety foreign axioms; Rattle proves its own
  validation, span arithmetic, metadata fraction parsing/validation, and container-size checks.
- **§3.2 R1/R3** — Rattle-produced ISO metadata bytes remain exact; HEIF/AVIF container bytes
  and coded HEVC/AV1 payloads are compared to the pinned libheif/plugin build by differential
  tests, not proven equal; roundtrip claims are conditional/test-level.
- Adds the HEIF/AVIF scope, contracts, axioms, observability/trace, version and build statements
  below. `SPEC.md` and `SPEC.lock.md` are **not edited**.

## 2. In-scope HEIF/AVIF functionality

- **Encode:** public `uhdr_enc_set_output_format` accepts `HEIF`/`AVIF` only when the build flag
  `UHDR_ENABLE_HEIF` is enabled (otherwise returns `UHDR_CODEC_UNSUPPORTED_FEATURE` by source
  precedence); encode supports **API-0 and API-1 with raw intents only**. API-2/3/4 and any
  compressed-intent combination remain `UNSUPPORTED_FEATURE` exactly per source dispatch
  (`lib/src/ultrahdr_api.cpp:1673-1790`, notes/api-pipeline §4.3).
  Pipeline: pure-Rattle tone-map/gain-map/color-convert/ICC construction (same math scope as
  JPEG), RGB→YCbCr gain-map conversion (multi-channel → YCbCr 4:2:0, single-channel → mono),
  ISO 21496-1 metadata serialization, alpha extraction (`RGBA8888`/`1010102`/`HalfFloat` straight
  alpha, skipped if opaque), nclx field mapping; libheif shim encodes base + gain-map derived
  `tmap` item with EXIF/ICC/ISO metadata and nclx profiles and writes the container into a
  caller slice via `needed`.
- **Probe (`uhdr_dec_probe`):** HEIF/AVIF branch does structural parse only (no pixel decode):
  `heif_check_filetype` yes/maybe, context read from borrowed memory, primary handle, validate
  `ispe`/`clap` declared dimensions >0 ≤ 8192, gain-map handle and dims, monochrome vs
  multi-channel via preferred colorspace (`gainmap_components` 1 or 3), metadata size/bytes then
  pure-Rattle fraction decode → float validation (empty metadata → `INVALID_PARAM`; invalid
  ratios/backward flag → errors as in §7.1 source rules); no compressed base/gain-map/EXIF/ICC
  blocks populated. If context/primary read fails, source falls through to the JPEG parser.
  Source behavior is normative for a missing gain-map handle (`UHDR_CODEC_ERROR`); the legacy
  test comment expecting `is_uhdr_image(ordinary AVIF) == 1` is recorded as a known test/source
  discrepancy, not adopted.
- **Decode:** API dispatch uses the codec-agnostic `decodeHeicUltraHdr` for both HEIF and AVIF:
  read borrowed memory, validate declared dims, decode primary to interleaved RGBA, resolve
  primary color aspects from nclx handle/image (defaults `BT709`/`SRGB`/full range), copy plane
  with pure bounds check (`decoded plane ≥ declared`), gain-map handle/dims/metadata via
  pure-Rattle fraction decode, monochrome or RGBA gain-map decode with RGBA fallback, nclx from
  gain-map handle/image with derived-image nclx override else primary aspects, copy base/gainmap;
  then pure-Rattle `applyGainMap` when `output_ct ≠ SRGB`, else copy base.
- **Strict routing (`uhdr_is_supported_gainmap_image`):** HEIF/AVIF route only when
  `UHDR_ENABLE_HEIF && UHDR_HAS_HEIF_ITEM_API` (item API compile flag; if enabled build lacks
  item API, HEIF/AVIF returns 0). Predicate checks filetype, primary is primary, gain-map handle,
  metadata nonzero and ≤ 64 KiB decoded/validated, primary/gainmap dims, supported layouts
  (primary RGB or YCbCr 420/422/444; gain-map mono allowed), **direct coding only**: item type
  `av01` → AV1 or `hvc1`/`hev1` → HEVC with `heif_have_decoder_for_format` true for both, and
  alpha-dependency inspection (aux count 1..16, recognized `urn:mpeg:*` alpha types, exactly one
  alpha, no nested alpha, aux dims/layout supported, aux directly coded and decoder available;
  other dependencies reject). Strip/minimal-format/further extensions unsupported. Result is a
  routing hint, not a decode guarantee.
- **Metadata/color/alpha mapping:** ISO 21496-1 bytes only (no XMP on HEIF/AVIF); nclx mappings
  per notes/api-pipeline §8.4 (primaries BT709/P3/BT2100/BT601/unspecified, transfer
  LINEAR/PQ/HLG/SRGB/unspecified with legacy `ITU_R_BT_709_5` read as SRGB, matrix
  BT709/P3/BT2100/BT601/unspecified, 420/422/444/mono/RGBA permutations); straight 8-bit alpha
  preserved; gain-map image is non-alpha.

## 3. External codec functions (HEIF/AVIF) — signatures and contracts

Status values and axioms are identical to amendment 001 (`SHIM_OK=0`, `SHIM_CODEC_ERROR=1`,
`SHIM_INVALID_PARAM=3`, `SHIM_MEM_ERROR=4`). All declarations below are **TODO-extern** (not
present in the pure `src/codeciface.rt` prototype). `HeifProbeInfo`, `HeifRouteInfo`,
`HeifColorInfo`, `HeifImageDesc` and `HeifDecodeInfo` are plain `#[repr(C)]` structs; fields are
`u32` except slice fields (slice passes as C address+length pair); no enums/invariants/ghosts/
callbacks in FFI structs.

```rattle
#[repr(C)]
pub struct HeifProbeInfo {
    pub width: u32, pub height: u32,
    pub gainmap_width: u32, pub gainmap_height: u32,
    pub gainmap_components: u32,   // raw 1 or 3
    pub metadata_size: u32,
    pub primary_ok: u32,
}
#[repr(C)]
pub struct HeifRouteInfo {
    pub supported: u32,            // 0/1 raw routing predicate
    pub reason_code: u32,          // diagnostic bucket only
    pub primary_format: u32, pub gainmap_format: u32, // raw item/codec ids
    pub has_alpha: u32,            // raw alpha-dependency summary bits
}
#[repr(C)]
pub struct HeifColorInfo {
    pub primaries: u32, pub transfer: u32, pub matrix: u32, pub full_range: u32,
}
#[repr(C)]
pub struct HeifDecodeInfo {
    pub width: u32, pub height: u32,
    pub gainmap_width: u32, pub gainmap_height: u32,
    pub gainmap_components: u32,   // 1 or 3
    pub want_gainmap: u32,         // 0/1
}
#[repr(C)]
pub struct HeifImageDesc<'a> {
    pub y: &'a [u8], pub cb: &'a [u8], pub cr: &'a [u8],
    pub width: u32, pub height: u32, pub chroma: u32, // 0=420,1=422,2=444,3=mono
    pub alpha: &'a [u8], pub has_alpha: u32,
}

#[total] // TODO-extern
safe fn uhdr_heif_check_filetype(input: &[u8]) -> u32
    ensures { result ∈ {0,1,2} ∧ |input.new| = |input.old| };

#[total] // TODO-extern
safe fn uhdr_heif_probe(
    input: &[u8], info: &mut HeifProbeInfo, meta_out: &mut [u8],
) -> u32
    requires { 2 ≤ |input| }
    ensures {
        result ∈ {0,1,3,4} ∧ |input.new| = |input.old| ∧ |meta_out.new| = |meta_out.old|
        ∧ (result = 0 → (info.new.metadata_size ≤ |meta_out.old|
                          ∧ first info.new.metadata_size bytes of meta_out.new are the
                            libheif gain-map metadata bytes
                          ∧ raw dims/components/primary_ok fields are the libheif values))
        ∧ result ≠ 0 → no bytes outside meta_out.old are written
    };

#[total] // TODO-extern
safe fn uhdr_heif_route(input: &[u8], info: &mut HeifRouteInfo) -> u32
    requires { 2 ≤ |input| }
    ensures {
        result ∈ {0,1,3,4} ∧ |input.new| = |input.old|
        ∧ (result = 0 → info.new fields are the raw libheif item/decoder/alpha facts)
    };

#[total] // TODO-extern
safe fn uhdr_heif_decode(
    input: &[u8], info: &HeifDecodeInfo,
    out_base: &mut [u8], out_gain: &mut [u8], want_gainmap: u32,
    out_base_color: &mut HeifColorInfo, out_gain_color: &mut HeifColorInfo,
) -> u32
    requires {
        2 ≤ |input|
        ∧ |out_base| ≥ 4·info.now.width·info.now.height
        ∧ (want_gainmap = 0 ∨ |out_gain| ≥ gainmapSpan info.now)
    }
    ensures {
        result ∈ {0,1,3,4} ∧ |input.new| = |input.old|
        ∧ |out_base.new| = |out_base.old| ∧ |out_gain.new| = |out_gain.old|
        ∧ (result = 0 → no byte outside out_base.old/out_gain.old is written
                        ∧ first base/gain spans are the decoded RGBA/mono bytes
                        ∧ raw color fields are the resolved/derived nclx values)
    };

#[total] // TODO-extern
safe fn uhdr_heif_encode(
    codec: u32, // 0 = HEVC/HEIF, 1 = AV1/AVIF
    base: &HeifImageDesc, gainmap: &HeifImageDesc,
    iso_metadata: &[u8], exif: &[u8], base_icc: &[u8],
    base_nclx: &HeifColorInfo, gain_nclx: &HeifColorInfo, hdr_nclx: &HeifColorInfo,
    base_quality: u32, gain_quality: u32,
    out: &mut [u8], needed: &mut u32,
) -> u32
    requires {
        codec ∈ {0,1} ∧ base_quality ≤ 100 ∧ gain_quality ≤ 100
        ∧ base/gainmap dims 1..8192 ∧ valid chroma ∈ {0,1,2,3}
        ∧ plane slices cover their declared dims (pure Rattle predicate)
        ∧ (base.has_alpha = 1 → |base.alpha| ≥ base.width·base.height)
    }
    ensures {
        result ∈ {0,1,3,4} ∧ |out.new| = |out.old| ∧ needed.new ∈ ℕ
        ∧ (result = 0 → 0 < needed.new ≤ |out.old|
                        ∧ first needed.new bytes are the HEIF/AVIF container)
        ∧ (result = 4 → needed.new is required capacity > |out.old|)
        ∧ no byte outside out.old is written
    };
```

- `gainmapSpan info`: pure total Rattle function: mono (`gainmap_components = 1`) →
  `gainmap_width·gainmap_height`; RGBA (`3`) → `4·gainmap_width·gainmap_height`; dims bounded
  8192 so no overflow. `HeifImageDesc` plane geometry/stride checks, monochrome vs YCbCr 420
  conversion policy, ISO metadata serialization and alpha extraction are pure Rattle.
- `uhdr_heif_check_filetype` accepts any input slice (empty allowed); result 0=no, 1=maybe,
  2=yes (raw libheif classification; version-dependent).
- `uhdr_heif_route` returns raw item/decoder/alpha facts; Rattle applies the documented policy
  (`UHDR_HAS_HEIF_ITEM_API`, supported layout/direct coding/decoder availability/alpha) and
  proves mapping/booleans from returned raw fields; the shim's item facts are assumed.
- `uhdr_heif_encode` shim uses libheif's ISO gain-map API (`heif_context_encode_gain_map_image`)
  with a caller-capacity `MemoryWriter` inside the shim and copies out; it never returns the
  malloc-owned buffer pointer to Rattle. `base_icc` passed without the 14-byte `ICC_PROFILE`
  identifier prefix per source; EXIF passed to `heif_context_add_exif_metadata`; raw nclx fields
  already mapped by pure Rattle. Plugin absence/error surfaces `SHIM_CODEC_ERROR` with
  non-normative detail (source maps to `UHDR_CODEC_ERROR`); build-disabled errors are pure
  Rattle/API `UNSUPPORTED_FEATURE`.
- `uhdr_heif_decode` always decodes primary to RGBA; gain-map mono or RGBA (fallback) as
  requested by `want_gainmap`; shim rejects decoded plane smaller than declared and copies only
  declared spans; Rattle validates dims/color/raw fields and applies gain map in pure code.

## 4. What remains proved by Rattle

- All shared pure-Rattle proofs from existing scope and amendment 001 remain intact and
  unconditional (except existing logic axioms `Prim.Axiom.lem`/`Prim.Axiom.ac`).
- HEIF/AVIF-adjacent pure code proven in Rattle: ISO 21496-1 fraction decode/validation and
  serialization; nclx↔gamut/transfer/range mapping tables and defaults; alpha extraction from
  RGBA8888/fp16/1010102; gainmap mono/RGBA span and bounds arithmetic; declared-dimension
  validation (`heifDimsOk`, `heifProbeOk`) over raw shim fields; shrink/plane-size checks
  (`decoded plane ≥ declared` where Rattle checks returned descriptors); error-code mapping
  including build-flag/plugin cases; public wrapper totality conditional on foreign axioms;
  state-machine gating and routing-policy booleans over raw route facts.
- Not proved: HEVC/AV1 encode/decode correctness, ISOBMFF/item/tmap graph correctness,
  container byte equality (pinned-build differential tests), libheif/plugin internal safety,
  plugin presence/output stability, concurrency inside libheif plugins (shim contract), C
  heap/time behavior, final executable/loader/shared-object properties.

## 5. Assumptions/axioms introduced

Same axiom kinds as 001 for the five HEIF/AVIF imports, plus:

1. **Shim serializes/contains libheif state:** per-call contexts/handles are heap-allocated and
   released before return; no shared mutable global state; no callback/allocator callback passed;
   the `#[total]`/write-bound/thread-safety axioms hold on any Rattle threads. libheif plugin
   initialization/global state is trusted to the shim design.
2. **Plugin availability is an environmental condition:** an absent HEVC/AV1 encoder/decoder
   yields `SHIM_CODEC_ERROR` (mapped to `UHDR_CODEC_ERROR` with unstable detail); tests may skip
   or record this; determinism across plugin versions is not asserted.
3. **Raw item facts from `uhdr_heif_route`** (item type, direct coding, decoder availability,
   alpha dependency checks) are assumed; Rattle proves only the policy mapping.
4. **`#[repr(C)]` layouts** for all HEIF structs are trusted to match C (slice fields as
   address+length pairs; arrays/u32 order lockstep; C static asserts advisory); `foreign_stack`
   sizing/heap ownership as in 001.
5. **Trusted base:** libheif, its HEVC/AV1 plugin libraries, C shim, linker/libc/loader, hosted
   runtime. Verdicts are MIR-only/conditional; no theorem covers the final executable.

## 6. Observability and trace interface

- Boundary observability only: slice lengths; status; raw `u32` fields of `HeifProbeInfo`,
  `HeifRouteInfo`, `HeifColorInfo`; `metadata_size`; `needed`; bytes within declared output slices.
  No `heif_*` handle/pointer/owned buffer/callback crosses to Rattle.
- Proof trace: HEIF imports are atomic opaque nodes with their contracts; the trace contains only
  the Rattle tree, not libheif heap/threads/syscalls/plugin loading/foreign memory outside passed
  slices. Verdict prints every foreign axiom (including `#[repr(C)]` struct reliance) and logic
  axioms and writes `NAME.verdict.axioms`; conditional/MIR-only.
- Runtime observations for tests (not proof claims): probe/decode status codes and raw fields;
  pure-Rattle metadata fraction validation and bounds checks; structural post-checks on metadata
  bytes; differential comparison of pixels/container bytes against the pinned libheif build and
  plugin environment. Error detail strings and plugin-specific diagnostics are not spec-stable.

## 7. Version / parity notes

- Pin libheif version and patch level (must expose ISO 21496-1 gain-map APIs:
  `heif_context_encode_gain_map_image`, `heif_image_handle_get_gain_map_image_handle`,
  `heif_image_handle_get_gain_map_metadata_size/_metadata`,
  `heif_image_handle_get_derived_image_nclx_color_profile`, plus item/auxiliary APIs
  `heif_image_handle_get_list_of_auxiliary_image_IDs`, `_get_auxiliary_image_handle`,
  `_get_auxiliary_type`, `heif_image_handle_get_item_id`, `heif_item_get_item_type` for
  `UHDR_HAS_HEIF_ITEM_API`), and the HEVC/AV1 encoder/decoder plugin builds used for tests.
- Compile flags are spec parameters: `UHDR_ENABLE_HEIF` (HEIF/AVIF setter acceptance and build
  gate), `UHDR_HAS_HEIF_ITEM_API` (routing gate), `UHDR_MAX_DIMENSION` default 8192, §7.5 macro
  defaults. `heif_check_filetype` classification and plugin availability are version/environment
  dependent; error detail strings are not stable; container bytes/pixel equality is a
  pinned-build differential test fact, not a Rattle theorem.
- `src/codeciface.rt` prototype remains pure (descriptor records for HEIF plus pure predicates
  `heif_dims_ok`/`heif_probe_ok`; no `extern` block). Attachment follows 001 §7: add HEIF
  function declarations to the planned `unsafe extern "C"` block, `ffi/codec_shim.c`,
  `cc_deps` on `//:uhdr` and the verified `rattle_binary` axioms list, then inspect
  `*.verdict.axioms`.
