# PROGRESS — libultrahdr in Rattle

Locked spec: `SPEC.md` (sha256 in `SPEC.lock.md`, tag `spec-lock-v1`).
Source of truth for math: `notes/gainmap-math.md`, `notes/formats-metadata.md`, `notes/api-pipeline.md`.

## 420 fill content invariants — final status (2026-12-21, branch `fillblocks`, base 77c79ea)

- All source content ensures for the 4:2:0 fill helpers are present and proved
  with no axioms and no weakened contracts:
  * `ycbcr8_row_fast_only` source content ensures in
    `proofs/JpegFillFastContent.antt`: per-lane Y/Cb/Cr levels against
    `fillRowYLevelAt`/`fillRowBLevelAt`/`fillRowRLevelAt` and per-lane near
    bitmask against `fillRowNearBitAt`, via little-endian `from_le_bytes`
    extraction, wrapped Q20 u32 rows, signed i32 casts, rounded shifts, 127
    clamp and unsigned SIMD `simd_le`.
  * `fill_quadrant_color_420_fix_rows`, `fill_quadrant_color_420_interior` and
    `fill_quadrant_color_420_edge` Y + conditional chroma content ensures
    (`coff % 4 ≡ 0` for chroma; edge conditional on `px0, py0 < 65536`), and
    `fill_band_color_420_interior` Y (left/right) + conditional chroma list
    content ensures (`coff_l ≡ 0 ⊎ coff_l ≡ 32`), proved in
    `proofs/JpegFillLowerContent.antt`/`JpegFillUpperContent.antt`.
  * `proofs/JpegFillAssembly.antt` (new) closes the three top-level source
    content ensures:
    - `fill_blocks_color_420_interior`: assembly of the two band calls into the
      four Y blocks and chroma B/R blocks as `fillYBlockModel` 0/0, 1/0, 0/1,
      1/1 and `fillChromaBModel`/`fillChromaRModel` (`fillInteriorBool` is true
      from the interior requires).
    - `fill_blocks_color_420_edge`: assembly of the four quadrant calls
      (`coff` 0/4/32/36) into the four `fillEdgeYBlockM` blocks and
      `fillEdgeChromaBBlockM`/`fillEdgeChromaRBlockM`, conditional on
      `x0 + 8 < 65536 × y0 + 8 < 65536` (so `wrapping_add` matches `+ 8` and
      every quadrant origin satisfies `px0, py0 < 65536`).
    - top-level `fill_blocks_color_420`: checked-add(16) branch split — the
      interior path matches the interior call ensures directly; the edge path
      converts edge block models to `fillYBlockModel`/`fillChromaBModel`/
      `fillChromaRModel` when `fillInteriorBool ≡ false` (derived from the
      branch conditions); the overflow `None` branches are contradicted under
      `x0 + 8 < 65536 × y0 + 8 < 65536` via `checked_add`'s `SomeIf` ensures.
    The remaining seam in the upper helpers is closed: each of the six outputs
    has exact pointwise content ensures to the block models.
- `bazel run //:uhdr.dev` green; full `bazel build //:uhdr --jobs=1` green.

## Fill420 source-lift partial status (2026-12-21, branch `fill420lift`, base bd740ee)

- Source-level partial lift added (no axioms, no weakened contracts):
  * `specs/JpegColorEnc.antt`: `fastRoundU8F`, `fastRgbChainF` and
    `i32ByteLevel` spec models.
  * `src/jpegcolorenc.rt` ensures:
    `round_u8_fast` -> `fastRoundU8F`, `rgb_to_ycbcr_fast` -> `fastRgbChainF`
    triple, `pixel_ycbcr_at` -> `fastRgbChainF` triple at clamped raw RGBA
    bytes, `store_row8_i32`/`store4_i32` -> `buildZ` of `i32ByteLevel` over
    the stored prefix plus untouched tail, `store_levels8_i32`/
    `store4_levels_i32` -> vector lanes plus untouched tail, and structural
    length preservation (`64`) on all 420 fill helpers plus top-level
    `fill_blocks_color_420`.
  * `proofs/JpegFill420Lift.antt` proves these store/pixel goals
    (`wrap` lane simplification, list equality from lane reads, `get_or`/slice
    bridge; `pixel_ycbcr_at` four-branch clamp proof).
- Exact remaining blocker (superseded by `fillblocks`): upper-helper loop/array content invariants tying
  concrete `Vec`/`[i32; 64]` stores and SIMD lane extraction of the interior
  fast path (and edge helper chroma cell partial writes) through
  `fillYBlockModel`/`fillChromaBModel`/`fillChromaRModel` remain open; the
  existing `proofs/JpegFill420.antt` model-to-scalar equality is closed and
  the leaf `fastRgbChainF`/`i32ByteLevel` models now connect directly to it.
- `bazel run //:uhdr.dev` green; full `bazel build //:uhdr` green (jobs=1).

## Fill420 structural model status (2026-12-21, branch `fill420proof`)

- `proofs/JpegFill420.antt` closes the structural block-fill model equality:
  the fast `fill_blocks_color_420` interior band/quadrant model, edge quadrant
  model, row-pair near guard fallback and chroma cell averaging are proved
  equal to the scalar spec blocks (`colorBlockZF` for the four Y blocks,
  `colorChromaBlockZ420F` for Cb/Cr) for every valid image geometry, even
  `x0,y0 < 65536` MCU origin, using Q20 lane byte equality
  (`q20B/R_byte_eq_all`, `q20Y_non_near_byte`), `q20_chroma_avg_eq` and
  `rgb_fast_chain_eq_bytes`.
- Exact remaining seam: the source `fill_blocks_color_420` function itself
  still lacks an `ensures` contract tying its concrete `Vec`/`[i32;64]` stores
  to the block-list model (source-to-model Vec contract lift); no axioms or
  weakened contracts are used.  `bazel build //:uhdr` green with the module
  compiled and checked in `proofs/Lib.antt`.

## Planar5 status (2026-12-21, base `01831f4`)

- Amendment 008: unified `shim_jpeg_encode`/`jpeg_encode` optional luma
  sampling selector (`h_samp`,`v_samp`; `(0,0)` preserves amendment 006
  defaults; RGB888 fmt 11 all six pairs byte-equal to existing RGB samp entry;
  planar/444 explicit matching selector; invalid/mismatch status 3), and
  padded gray400 decode extended to standard 3-component YCbCr sources via
  full-resolution luma component extraction (`//` probe: libjpeg raw gray on
  3comp writes 3 native planes; luma extraction equals packed gray).
- Axiom count unchanged: 22 shim foreign axioms + 2 logic = 24 lines in
  `codecshim_verify.verdict.axioms`; `SPEC.md`/`SPEC.lock.md` unchanged.
- `verify/planardiff` expands with 576 unified RGB selector checks (+576
  strided), 576 unified planar selector checks, 576 3-component padded gray
  checks, and 3-component unified packed gray decode; driver exits 0 with
  `tolerance_bad=0`.  `//:uhdr`, `codecshim_verify`, `planardiff`,
  `colordiff`, `bench_dev` green.  Details:
  `amendments/008-unified-sampling-selector-gray3.md`,
  `notes/planar-diff-report.md`.

## Planar4 status (2026-12-21, base `4717a8b`)

- Amendments 004–007 cover planar YCbCr raw_data_in/out, padded gray400
  decode, caller-selectable output strides, unified JPEG encode/decode, and
  RGB888 sampling selection (`shim_jpeg_encode_rgb888_samp`; 22 shim axioms +
  2 logic = 24 axiom lines).  `SPEC.md`/`SPEC.lock.md` unchanged.
- Libjpeg raw mode has no RGB<->YCbCr conversion (native JPEG component
  planes only), so no literal RGB888 planar raw API is defined; RGB888 packed
  scanline sampling/stride and decode across 420/422/440/444/411/410 are
  covered in `verify/planardiff` (576 streams; all passing).
- Padded gray400 decode checks exhaustive real pixels and full padded region
  vs edge-clamped input (`pad_maxdiff=36`, bound 64).  `//bench:bench_dev`
  `cc_deps = []` fixed; `//:uhdr`, `codecshim_verify`, `planardiff`,
  `colordiff`, `//bench:bench_dev` green.  Details:
  `amendments/007-rgb888-sampling-raw-semantics.md`,
  `notes/planar-diff-report.md`.

## Current status (2026-12-20, master b131b92)

- **Spec**: `SPEC.md` locked (`SPEC.lock.md`, tag `spec-lock-v1`); later scope only via
  `amendments/001-codec-ffi-boundary.md`, `002-heif-avif-scope.md`, `003-cmath-precision-semantics.md`.
- **Code**: 66 `src/*.rt` (~30.5k lines), 76 `specs/*.antt` (~13.5k), 82 `proofs/*.antt` (~43k).
- **Pure Rattle baseline JPEG codecs (no libjpeg FFI)**: gray/color encoders (4:4:4 + 4:2:0),
  decoders (4:4:4/4:2:2/4:2:0/4:4:0, fancy upsampling, JDCT_ISLOW integer IDCT/FDCT, 8-bit Huffman
  decode LUT, canonical encode LUT, RGBA8888 output); **gray and 4:4:4 q90 encoder bytes are
  byte-identical to libjpeg-turbo 2.1.5 outputs; pure decoders are byte-exact vs libjpeg shim
  on all verify fixtures (420×7, 444×2, 422, 440).
- **End-to-end pure pipeline** (`src/purerun.rt`): `encode_jpegr_full_pure_420` (default 4:2:0
  primary, matching libultrahdr's normal primary), `encode_jpegr_full_pure` (4:4:4 variant),
  `decode_render_full_pure`; verified pure-vs-shim byte-exact on 16×16/17×13 (1024/1024, 884/884).
  `verify/purerun`, `verify/jpegcolordec`, `verify/jpeggraydec`, `verify/jpegcolorenc` all exit 0
  on master b131b92.
- **Performance** (`notes/perf-plan.md` §16, 512×512 s=8 q90, 15 interleaved pinned-core rounds,
  median): `enc_pure` 18.884 ns/px = 4.950 ms/img (1.77× faster than C++ libultrahdr 33.411;
  2.37× slower than libjpeg shim 7.980); `dec_pure` 24.301 ns/px = 6.370 ms/img (2.77× faster than
  C++ 67.311; 1.43× slower than shim 17.043). Pure stream 213046 B ≈ shim 212694 B; C++ 399974 B
  (4:4:4); pure 4:4:4 variant 401157 B (enc 30.760 ns/px, dec 36.982). Caveat: C++ baseline is
  directional (RGBA1010102/HLG pack, HalfFloat/LINEAR/FLT_MAX decode vs RGBA8888/LINEAR/weight 1.0).
- **Optimization proofs** (`proofs/JpegFast.antt` ~7.5k lines): spec-equality proved for fast
  range mask, ISLOW quantizer (incl. reciprocal multiply), chunked bit writer / symbol bits
  composition, encode LUT, sample block/sample row, ZLut tables, `fastRoundU8F ≡ clampRoundU8F`
  for all finite binary32, unconditional u8 RGB→YCbCr chain, render models for 444/440/422/420,
  gray quantizer branch, Huffman decode-table invariants (`canonicalAt` plain walk,
  prefix-free canonical ranges, LUT fill / `dec_first9` / `dec_valptr8` canonical first match),
  and the `FastBits` wider-refill byte-list model (`widthBits_append`, `entropyBits` stuffing/marker
  stream, `fbStep`/`fbFillM` tail preservation and pos/nbits/buf bounds through bulk refill).
  New: refill sufficiency (`fbFillM_3_stuck` / `fbFillM_3_suff` / fixed points),
  `fb_read_bits` / `fb_read_bit` tail extraction (`widthBits n val = take n`, `drop n` remainder,
  `none` on short tails, bit model equals one-bit read), decode-LUT short-entry canonical match
  (`fb_short_lut_entry`), short-arm/long-fallback prefix consumption tail splits
  (`fb_fast_short_consume`, `fb_fast_long_consume`), and length-9 fallback state
  (`fb_fallback_len9_state`).  New in fastproof9: narrow BitReader `brTail` model
  (`br_read_bit_tail` / `br_read_bit_blocked` / `br_read_bit_preserves`),
  `huffDecodeBits` bit-list walk equal to `huffDecodeFrom`, canonical-walk induction
  (`decode_canon_walk` / `decode_canon_bits` / `huff_decode_from_canon` / `decode_from_len8`),
  and the runtime wide-decode loop-control model `fbDecodeLoopM` proven equal to that walk
  (`fb_decode_loop_eq` / `fb_decode_loop_from_eq` / `fb_len8_fallback_canon`).  New in
  fastproof10: top-level short-LUT arm model `fbShortLutM` (`fb_short_lut_arm_eq`,
  `reconstruct_head_mod`, `widthBits_inj`, `decEntry_div`, `decEntry_mod`)
  proving the 8-bit peek, LUT entry lookup, short-length guard and `l`-bit
  consumption equal the canonical bit walk for any canonical short code.
  Gaps left from fastproof10 (initial fill/`fb_fill_up_to` wiring and the
  long-branch join for top-level `huff_decode_fb_fast`, wide
  `huff_decode_fb_wide`, Q20 `ycbcr8_row_simd` per-lane proof /
  `fill_blocks_color_420` block equality, runtime Vec contract lifts) are
  updated in fastproof11: top-level model `fbFastDecodeM` with
  `fb_fast_decode_short_canon` / `fb_fast_decode_long_canon` and BitReader
  join `fb_fast_decode_{short,long}_from_canon` cover the `fbFillM 3` initial
  fill wiring, small-tail loop-from-0 branch, short-LUT arm and length-8 long
  fallback (equality with `huffDecodeBits`/`huffDecodeFrom` for canonical
  short and long codes; helpers `widthBits_code_split`, `fb_long_prefix_split`,
  `canon_long_no_short_range`, `canonHitF_long_false`, `fb_lut_zero_of_long`,
  `fb_short_guard_true`, `fbFillM_nbits_ge`, `scanCanonV_none`).  Q20 lane
  model facts: `q20_wsub_ge`/`q20_wsub_lt` (wrapped 32-bit differences),
  `q20_near_eq` (unsigned near guard equals the closed 524192..524384 range on
  20-bit fractions), `q20_coeff_sums`.
  New in fastproof12: general below-8/empty tail equality
  (`fb_fast_decode_below8_eq`, `fb_fast_decode_small_tail_eq`,
  `fb_fast_decode_empty_none`) covering the truncated/short-input `None` (and
  early-Some) branch with no canonical assumption; Q20 wrapped-term collapse
  (`q20_wmul_mod`, `q20_shl_sub_mod`, `q20_wsum2/3`), exact luma linear row
  `q20_rowY_linear`, rounded-byte identity/range (`q20_y_rounded_byte`,
  `q20_y_rounded_range`), and chroma unrolled wrapped forms
  (`q20_rowB_unrolled`, `q20_rowR_unrolled`); runtime store/loop models
  `storeRgbaM` (guard `satSub3`, `storeRgbaM_guard_eq`, length
  `storeRgbaM_len`, exact elements `storeRgbaM_elems`, untouched-before) and
  `writeRow444M_len` for the row-store loop length contract.  New in
  fastproof13: Q20 signed chroma extraction is closed — `q20BExact`/`q20RExact`
  exact signed sums, `q20_sub_mod`/`q20_wmul_unsigned`/`q20_shl_unsigned`
  modulo-2^32 lifts, `q20_rowB_mod`/`q20_rowR_mod`, `q20BExact_fits`/
  `q20RExact_fits`, `wrapped32_fits` and `q20_rowB_signed`/`q20_rowR_signed`
  prove the two's-complement `signed 32` cast recovers the exact signed rows;
  `q20BLevel`/`q20RLevel` (floor `/2^20`), `q20_level_bounds`, clamp
  `q20_B_clamp_bounds`/`q20_R_clamp_bounds`, byte bounds and
  `q20_B_byte_cast`/`q20_R_byte_cast` prove the final Cb/Cr byte extraction and
  `i32->u32` cast are the natural bytes in 1..255.  Q20 chroma box-average:
  `q20_floor_shift_ge`/`_lt` and `q20_chroma_avg_eq` prove the shifted signed
  `(S+2-512)>>2` average equals the old spec byte average minus 128 for all
  byte sums.  Runtime row-store bounds `row_store_idx_lt`/`_4`/`row_store_guard`
  show every guarded row-loop store offset is inside the output; plus 240
  explicit generated Vec goal answers for `store_rgba` and
  `render_rows_444/440/422/420` (in-bounds, overflow, cast, index/requires).
  New in fastproof14: the last 11 generated Vec goals (`render_rows_440`
  overflow_mul/add-o, overflow_add-o-then-oi-len{,-2,-3},
  in_bounds-value{,-2,-3,-4}; `render_rows_420` overflow_mul/add-o) closed
  explicitly with typed output-length decompositions and `omega` instead of
  `grind`; zero-LUT general decode tail equality
  (`zero_lut_no_hit`, `skip_prefix8_eq`, `fb_fast_decode_zero_lut_eq`) for
  arbitrary >=8-bit tails with a zero 8-bit LUT entry, including
  non-canonical/None and symbol-index-out-of-range tails; Q20 binary32
  per-operation rounding bounds `mul_err`/`add_err` and exact rational values
  of all nine forward coefficients (`val_kYRF` ... `val_kCrBF`).  New in
  fastproof15: arbitrary >=8-bit `huff_decode_fb_fast` tail equality is now
  complete for the canonical decode LUT with both zero and nonzero entries
  (`canon_hit_at_some`, `fb_state_split_tail`, `fb_short_scan_ne_eq`,
  `fb_fast_decode_ge8_lut_eq`, `fb_fast_decode_large_tail_lut_eq`); a nonzero
  canonical `decLutTable` entry is a `decEntry l sym` with `1 <= l <= 8`, so
  its short guard always holds when >=8 bits are pending (the malformed
  nonzero-entry failing-guard path cannot occur for the canonical table).
  The 16-bit wide decode-LUT semantics model is proved in JpegFast
  (`decValid16`, `wBase`/`wCount`, `fillWideRunM`/`fillWideLutM`/
  `wideLutTable`, run get/length lemmas, `fillWideLutM_split`,
  `fillWideLutM_unique_hit`, `wide_lut_table_len`, `wide_block_bounds` and
  `wide_lut_entry` for every prefix in a canonical code's 16-bit block via
  (`canon_range_disjoint16`).  New in wideproof: `refill24M` mirroring the
  three fast append branches/delegate with `refill24_eq_fill24 ≡ fbFillM 3 …
  24`, `refill24_tail` and `refill24_bounds`; wide runtime model
  `fbWideDecodeM`/`fbWideArmM` (8-bit/16-bit lookups, `fbFastDecodeM`
  fallback, `fbWidePfx` bridge, `fbLongWalkM` unroll model) and canonical
  short/long (9..16) equality `fb_wide_decode_short_canon`/
  `fb_wide_decode_long_canon` plus `_from_canon` BitReader joins, using
  `wide_lut_entry` and `fb_lut_zero_of_long`; `fb_long_walk_canon` proves the
  `huff_decode_long_walk` model `fbLongWalkM` equal to the canonical bit walk
  for a canonical long code (`level_hit_canon16`, `no_prefix_canon`,
  `fb_top_len_of_tail`).  New in wideproof2: `fillWideHit_true`,
  `fillWideLutM_nonzero`, `wide_lut_nonzero_code` and
  `wide_lut_entry_nonzero` invert a nonzero canonical wide-table entry to a
  canonical code/block for arbitrary tails; `fb_wide_arm_nonzero_eq` proves
  the wide-arm equality for any nonzero-entry tail (Some symbol outcome);
  `huff_none16` and `fb_long_walk_none_eq` prove the no-hit `fbLongWalkM`
  `None` equivalence and `huffDecodeBits` `None` for wide-miss tails (with
  `wide_entry_zero_no_hits` deriving no-prefix hits from a zero wide entry);
  `fb_wide_decode_large_tail_eq`, `fb_wide_decode_arbitrary_eq` (all tails,
  <8/>=8 split) and `fb_wide_decode_arbitrary_from_eq` (BitReader join) give
  the complete arbitrary-tail `fbWideDecodeM` equality with
  `huffDecodeBits`/`huffDecodeFrom`, covering nonzero-wide-entry Some,
  no-wide-hit None and non-canonical/out-of-range symbol tails.  Malformed
  nonzero table entries outside the canonical table model (length 0 or
  outside 1..8 / 1..16, or symbol >=256) are explicitly out of model; the
  modeled `decLutTable`/`wideLutTable` entries are always canonical
  `decEntry l sym` values under `decValid`/`decValid16` and the byte-symbol
  assumption.  Remaining exact gap: Q20-vs-binary32 byte equality (composed
  row error bound + chroma tie-side lemma, hence `fill_blocks_color_420`
  per-block equality).
  Exhaustive 2^24 testing (not machine-checked) gives worst Q20-vs-
  binary32 value gaps 108/2^20 Y, 130 Cb, 60 Cr, with Q20 Cb/Cr bytes matching
  the scalar chain on all triples and Y's 6803 mismatches all inside the
  near-half guard; Cb/Cr Q20 fractions are at exact half only when r=g and
  otherwise at distance >=1136/2^20 from half, a suggested tie-side proof route
  not yet formalized.
- **Known blockers / deferred**: `fmt_g6` formal ensures blocked by core `rounded_word` None arm
  (`notes/fmtg6-core-blocker.md`); `fraction_to_float` ExpFinite only conditional on
  `MetaRangeBound126`; codec shim is the 6-axiom FFI trust boundary; HEIF/AVIF deferred
  (amendment 002); pure kernel vs libjpeg-turbo SIMD still 1.4–4× slower; color encode/decode
  and core gen/apply further optimization remain.


## Done (all `bazel build //:uhdr` green)

### Specs (`specs/`, AnTT, ~750 lines)
- `Color.antt` — exact rational constants, `Color`, clip/clamp, luminance + RGB↔YUV (709/P3/2100),
  6 RGB gamut matrices + 6 YUV matrices (`Mat3`), total real wrappers `rpow`/`rlog`/`rinv`/`rdiv`
  (classical `trichotomy`, axioms `Prim.Axiom.lem`,`ac` via `rattle_logic` with `reals_classical`).
- `Transfer.antt` — `srgbInvOetf`, `srgbOetf`, `hlgOetf`, `hlgInvOetf`, `hlgOotfApprox`,
  `hlgInverseOotfApprox`, `pqOetf`, `pqInvOetf` + per-channel colors.
- `Gain.antt` — `log2`/`exp2`, `FloorNat`/`RoundNat`, `encodeGain01/Scaled`, `computeGainLog2`,
  `affineMapGainReal` (Val/Mid/Live/Real), `gainFactor`, `applyGainScalar/Channel`, `displayWeight`.
- `ToneMap.antt` — `reinhardMap`, `globalTonemap`, `toneMapFromLinear(Normalized)`.
- `Meta.antt` — ISO 21496-1 fraction metadata over the compiler-generated `types.{ChanFrac,HeadFrac,MetaFrac}`:
  `ChanValid`/`HeadValid`/`MetaValid` (`FitsChan`/`FitsMeta`), fraction→real readings (`maxBoostOf`…),
  layout-A encode `encodeBytes`, layout-A/B decode `decodeBytes` (routed by flags bit 3:
  `decodeBytesA`/`decodeBytesB`), `MetaReal`/`metaRealOf`, float-level helpers `fracDiv32`/`natDiv32`/`u32Cast32`.
- `Lib.antt` — root (`pub mod` list), `clamp_nat`, `put_be32`, `quant_u8_half`, `wireLen`.

### Rattle code (`src/lib.rt` ~400 lines, `src/types.rt`) — all contracts proved
- `clamp`, `quant_u8_from_int_half`, `put_be32`; `u8/u16/u32/i32` readers
  (`byte_at`, `rd16_be`, `rd32_be`, `rdS32_be`, `read_chan`, `read_chan_b`), all proved against spec.
- `chan_den_ok`, `chan_same`, `all_same`, `flags_byte`; metadata encoders
  (`push_u32_be`, `push_s32_be`, `push_chan`, `encode_layout_a`),
  decoders (`decode_layout_a`, `decode_layout_b`, `decode_meta`).
- `src/types.rt` — API enums (`ImgFmt`, `ColorGamut`, `ColorTransfer`, `ColorRange`, `Codec`, `EncPreset`,
  `MirrorDirection`, `CodecErr`).

### Proofs (`proofs/`)
- `RoundTrip.antt` (~534 lines): lengths, concat-extraction lemmas
  (`rd32_cat`/`rd16_cat`/`rd8_cat`/`rdS32_cat`), `big4`/`big2`, `signed_unsigned32`, `unsigned_lt`;
  main theorem `decode_encode : MetaValid m → ¬backward → FitsMeta m → decodeBytes (encodeBytes m) ≡ some m`.
- `Vectors.antt` (~205 lines): 4 layout-A reference vectors encode+decode `refl`
  (Single/Three × Equal/Mixed denominators) and 2 legacy layout-B vectors decode `refl`,
  all from libultrahdr `tests/gainmapmetadata_test.cpp`.
- `Lib.antt`: `ruleset default_tactic = (auto, append-nil, append_assoc)`, lemma exports, goal answers.

## Done (round 3)
- `specs/Xmp.antt` 284 lines (GContainer/hdrgm attribute names/URIs as byte lists, `XmpAttrs`, defaults,
  `xmpStdOk`/`xmpStdMeta`/`xmpStdResult : XmpAttrs → Option MetaReal`, Apple `xmpAppleMeta`, writer
  value mappings `xmpOut*`, primary items `xmpPrimaryItems`).
- `specs/FracValid.antt` + `frac_valid` proved with `fracChecked_valid : fracChecked m ≡ true → MetaValid m × ¬backward`
  (i64 cross-multiply overflow-free, u64 for headroom); fixed spec bug `HeadValid`: capMin ≥ 1 is `base_n ≥ 0`
  not `base_n ≥ base_d` (official vectors now accepted).
- `specs/JpegScan.antt` + `find_marker_payload` (fuel scanner, 5 refl vectors); `specs/Markerext.antt` +
  `find_marker_prefix` (strict `payload_len > prefix_len` startsWith; 8 refl vectors).
- `specs/IsoMeta.antt` + `metadata_from_iso_payload` (`len<28 → none`, else `decodeBytes (drop 28 payload)`;
  7 refl vectors incl. legacy bytes).
- `specs/Icc.antt` + `read_icc_color_gamut` (14-byte ICC_PROFILE chunk, 132-byte header/tag_count bound,
  s15Fixed16 exact-rational tolerance compare vs kSRGB/kDisplayP3/kRec2020, CICP primaries 1/12/9,
  exact gamut code u8 incl. 255=unspecified) + `icc_chunk`; big `refl` vector suite; `icc_scan-size` measure.
- `specs/JpegReord.antt` + `base_segments` (appendGainMap base-JPEG segment reorder: APP0 skip, FF fill,
  0x00/RST skip, SOS offset, APPn-except-APP13 drop; 10 refl vectors; measures).
- `specs/JpegR.antt` + `append_gain_map_core`/`append_gain_map` (full JPEGR container assembler: APP0 copy,
  EXIF/XMP/ICC/ISO segments, kept segments, MPF block with primarySize/secondarySize/secondaryOffset, SOS
  tail, secondary SOI/XMP/ISO + gm[2..]; 111-byte minimal & 269-byte full `refl` vectors; `none` cases).
- `specs/XmpParse.antt` + `find_attr_value` (XML-subset attribute scanner w/ name boundary, whitespace,
  single/double quotes, bounds ensures), `parse_attr_f32` (via core proved `f32::from_str` + `ParsesFloat`
  ↔ `float_of binary32`), `parse_attr_bool` (`True`/`False`), `extract_attrs` (`RawXmpAttrs` Option fields);
  answers `scan_attr_from-returns-in-Some/-in-None`, `parse_attr_f32-returns`, `refl` vector suite.

## Done (round 2)
- `specs/MpfParse.antt` 172 lines + `src/lib.rt` `has_valid_mpf_assoc` (bounds-safe MPF association parser
  mirroring jpegr.cpp:2032-2153; all reads proved in-bounds); `proofs/MpfParse.antt` + `proofs/Invariants.antt`.
- `specs/Container.antt` 126 lines (APP0/1/2/13/SOS/EOI/SOI markers, XMP/ISO/ICC/EXIF namespace byte
  constants, `jpegSeg` segment builder, `primaryImageSize`/`secondaryImageOffset`/`secondaryImageSize`,
  length-field formulas).
- `proofs/Refine.antt` 1194 lines + `proofs/RefineFields.antt` 873 lines: refinement error bounds for the
  f32 metadata pipeline — `fracDiv32_error`/`_real_bound` (`≤ 2^-21·|n/d|`), `natDiv32_*`,
  `exp2_near_bound_spec` (`±2^-23·2^x ∓ 2^-149`), `exp2_frac_div_bound`/`exp2_nat_div_bound`
  (composed `±2^-12·gainExp2 ∓ 2^-149`, with extra hypotheses `|ratio| ≤ 128` + finite output),
  17 per-field theorems + bundled `fraction_to_float_spec_bounded`; `specs/Color.antt` gained
  `rpow_by`/`rinv_by` + `rpow_pos`/`rinv_mul`.
- In flight: `hdr_capacity` etc. hypotheses discharge (refine3 worktree).

## Done (round 1)
- `u32_to_f32` / `i32_to_f32` / `frac_div_f32` proved in `src/lib.rt`; `proofs/FloatCast.antt` 241 lines
  (RattleFloats `Made`/`HasVal`/`val`/`Gives` rounding lemmas; fixed `k65536f = fin false 1 (pos 16)`).
- `fraction_to_float : &MetaFrac → GainMapMetaReal` proved (contract: `Near32 (elemExp2 (fracDiv32 …))` for the 6
  boosts + 2 capacities, `≡ natDiv32`/`fracDiv32` for gamma/offsets, `use_base_cg`); helpers `nat_div_f32`, `exp2_f32`.
- `specs/Pixel.antt` 384 lines (read views incl. P010 index rules, box downsample `samplePixels`, write quantisation
  + pack, raw→YCbCr conv); `specs/Mpf.antt` 125 lines + `mpf_block_be` proved (`result ≡ mpfBlockBe …`, `length ≡ 86`)
  with `proofs/Mpf.antt` (length lemmas + 86-byte concrete `refl` vector check).

- `src/xmpfmt.rt`: C++ `std::stringstream` defaultfloat precision-6 (`%g`-6) `fmt_g6` formatter (exact 6-sig-digit
  rounding via core `Magnitude::rounded_word`, carry/trim/scientific/fixed layout, `inf/nan` + sign); total, g++
  vector-tested; `specs/XmpFmt.antt` formal rules + `proofs/XmpFmt.antt` `refl` vectors (universal refinement
  theorem documented open). `xmp_secondary_packet_g6` exposes the g6 packet variant; legacy proved packet kept.

## In flight / next
- In flight: Apple EXIF headroom fallback parser (`getExifAppleHeadroom`, jpegrutils.cpp:527-657) on branch exifapple.
- RawXmpAttrs (f32) → XmpAttrs (ℝ) bridge + `xmp_parse_standard` closure; XMP writer (core `print_float`).
- Gain map generate/apply scalar pipeline in Rattle (f32-level contracts then RattleFloats refinement) and
  pixel-format read/write code implementing `specs/Pixel.antt`; more free functions implemented directly from
  C++ (`encodeGain`, `computeGainLog2`, `affineMapGain`, `applyGain`, `globalTonemap`, `toneMap`).
- API state machine (encoder/decoder ladders), JPEG codec integration (libjpeg FFI?), HEIF/AVIF paths, error codes.
- Performance stage: SIMD/LUT variants bit-exact vs scalar references; benchmark against libultrahdr.

## 4:2:0 upper fill content lift (partial, branch fillupper)
- `specs/JpegVec.antt` + `proofs/JpegVec.antt`: `fillSpliceAt`, `fillFixY`,
  `fillFixChroma` models; `slice_store_update`/`splice_get`/`get_or_of_get_elem`
  abstraction linking sub-slice store updates to whole `&mut [i32; 64]`/`List ℤ`
  content; quotient/byte-bound lemmas (`div16_*`, `mod8_*`, `pixel_idx_lt`,
  `float_as_unsigned_lt`, `fastRoundU8F_pf_lt256`).
- `fill_quadrant_color_420_fix_rows`: proved Y-block exact pointwise content
  ensures (mask pair selection, fallback Z store, four `cy` pair rows; loop
  invariant `yb` content in `proofs/Invariants.antt`), with row-byte to
  `colorSampleAtF` bridge.  Also proved conditional chroma ensures
  (`coff % 4 ≡ 0`, no added preconditions; callers use 0/4/32/36) for both
  cbb/crb: pointwise `fillFixChroma` content after four cell rows, with
  alignment cell lemmas in `proofs/JpegVec.antt` and chroma-row/fallback
  average scalar bridges; loop invariant in `proofs/Invariants.antt` now
  tracks cbb/crb conditionally.  `maskPair_eq_nearPair` bridges packed near
  bitmask pairs to `fillNearPairFlag`.
- `proofs/JpegFillUpperContent.antt` (new): edge-quadrant inner/outer loop
  content invariants for `fill_quadrant_color_420_edge` are now fully proved
  without axioms: `loop-cx-init`, `loop-cx-preserved` (four `yb` set writes,
  two `cbb`/`crb` entries, nested cy/cx condition step lemmas, wrapping-add
  plain rewrites under `px0,py0 < 65536`) and `loop-cy-init`,
  `loop-cy-preserved` (inner-final-to-outer-next prefix transfer with
  `fillEdgeYCond_four`/`fillEdgeCellCond_four`). Supporting helpers include
  `pixel_edge0/1/2`, `edge_y_written`/`edge_chroma_written`, index div/mod
  split lemmas, `ycond_step_other`, `cellcond_step_other`, `cellcond_step_ci`,
  `cellcond_four`, `ltb_succ_iff`/`ltb_false_succ`.
- Remaining exact seam (closed in `fillblocks`): the upper helper source
  contracts (`fill_blocks_color_420_interior/edge`, top-level
  `fill_blocks_color_420`) now have and prove exact content ensures in
  `proofs/JpegFillAssembly.antt`; the earlier loop/array invariants below were
  the prerequisite.  Original note: upper helper **source contracts**
  (`fill_quadrant_color_420_interior`, `fill_band_color_420_interior`,
  `fill_quadrant_color_420_edge`, `fill_blocks_color_420_interior/edge`,
  `fill_blocks_color_420`) still remain length-only.  Despite the edge loop
  invariant content being proved, its source ensures and the assembly into
  the six block models are still to wire.  Needs: (1) partial-content prefix
  specs + loop invariants for interior/band fast writes, including the 8-wide
  band chroma row splice and `fillChromaAvgLevelCell ≡ fillChromaAvgBAt`
  (wrapped i32 add from Q20 clamp bounds) plus row-level to
  `fillPix*LevelAt` equality; (2) edge source ensures (loop-invariant exit
  case) and `yb[i] = ...` direct-write source-level content wiring; (3)
  assembly of quadrant/band outputs into the six block models and
  checked_add(16) vs `fillInteriorBool` branch lemma (plus `x0,y0 < 65536`
  side condition so wrapping_add matches plain +).  No axioms or weakened
  contracts.

## Notes on tooling
- `bazel run //:uhdr.dev` = fast check; `bazel build //:uhdr` = verdict.
- Parallel work: `git worktree add -b <branch> ../libultrahdr-<name> HEAD` (MODULE.bazel relative path still works).
- Rattle quirks met so far: `copy` needs `Clone`; `let x = elim …` needs type annotation; `as f32` requires
  exact conversion; `u16/u32 from_be_bytes` ensures is a pair (`.0`), `i32 from_be_bytes` single equality;
  clauses see struct fields directly; submodule spec names need `ghost { from … use … };`;
  `take_of_length-le` has implicit `{i}`; `++` is left-assoc; Bool split `elim b [ true ↦ … | false ↦ … ]`;
  `omega` handles ℕ goals incl. `of_big_endian (big_endian k n)`; `grind` handles ℤ/Bool.
