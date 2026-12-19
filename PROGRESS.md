# PROGRESS — libultrahdr in Rattle

Locked spec: `SPEC.md` (sha256 in `SPEC.lock.md`, tag `spec-lock-v1`).
Source of truth for math: `notes/gainmap-math.md`, `notes/formats-metadata.md`, `notes/api-pipeline.md`.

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

## Notes on tooling
- `bazel run //:uhdr.dev` = fast check; `bazel build //:uhdr` = verdict.
- Parallel work: `git worktree add -b <branch> ../libultrahdr-<name> HEAD` (MODULE.bazel relative path still works).
- Rattle quirks met so far: `copy` needs `Clone`; `let x = elim …` needs type annotation; `as f32` requires
  exact conversion; `u16/u32 from_be_bytes` ensures is a pair (`.0`), `i32 from_be_bytes` single equality;
  clauses see struct fields directly; submodule spec names need `ghost { from … use … };`;
  `take_of_length-le` has implicit `{i}`; `++` is left-assoc; Bool split `elim b [ true ↦ … | false ↦ … ]`;
  `omega` handles ℕ goals incl. `of_big_endian (big_endian k n)`; `grind` handles ℤ/Bool.
