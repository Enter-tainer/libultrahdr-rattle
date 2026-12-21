# Pure-Rattle `bake` CLI: report, fixtures, real-input diagnosis, benchmarks

Branch `bakecli` in `/home/mgt/projects/libultrahdr-bakecli` (base master `ce06233`).
Reference studied/built at `/home/mgt/.hermes/cache/scratch/libultrahdr-rs-bake-ref`
(commit cloned from GitHub, submodules initialized, `cargo build -p ultrahdr-bake --release`
succeeded in ~50s; binary `target/release/ultrahdr-bake`, 2,974,544 bytes).

## 1. What was implemented

New unproved (`proved = False`) Rattle packages; no `//:uhdr` sources/specs/proofs changed:

- `bake/` (`rattle_binary` target `//bake:bake_cli`, Rust-dialect `bake/src/main.rt`)
  - `bake` (default subcommand) with reference CLI surface: positional two JPEGs
    auto-detect, `--hdr/--sdr` (`-s`), `-o/--out` (default `<sdr-stem>-merge.jpg`),
    `--base-q` (95), `--gm-q/--gainmap-q` (100), `--scale` (1), `--multichannel[=true|false]`
    (`-m`, `--mc`), `--target-peak` (default source metadata capacity max * 203, else 1600),
    `-h/--help`, `-V`.
  - `check FILE`: probe/parse + full pure decode verification helper (extra).
  - `motion`: originally a stub on `bakecli`; implemented on branch `bakemotion` (see §12).
  - Implementation mapping:
    1. `probe_plan(hdr_bytes)` requires stage 0 (MPF ranges + valid metadata);
       primary/gain-map dimensions via pure `parse_basic_jpeg`.
    2. `render_hdr_linear`: pure `decode_color_jpeg` on primary, pure
       `decode_jpeg_gray_pure` (1 comp) or `decode_color_jpeg`+repack (3 comp) on
       gain map, then GainLUT apply at full weight (`build_gain_lut`, table bits
       use) producing RGBA8888 linear HDR normalized to target peak. Fast paths:
       256x256 precomputed table for same-size scalar maps; RGB tables for same-size
       RGB maps; precomputed x-geometry + 1024-entry factor LUT for scaled scalar maps.
    3. `decode_color_jpeg(sdr_bytes)` -> RGBA8888 sRGB pixels for primary encode,
       and a 256-entry `srgb_inv_oetf` linearized copy for gain-map generation.
    4. `prepare_encode(..., realtime=true one-pass, gamma=1.0, hdr_white_nits=target,
       target_disp_peak=target, write_xmp=true, hdr_is_linear=false,
       use_luminance=true, use_base_cg=true)`.
    5. `encode_color_jpeg_420(sdr gamma pixels, base_q)` primary;
       `encode_jpeg_gray_pure(stage.map_bytes, w/scale, h/scale, gm_q)` gain map;
       `finalize_encode(primary, gainmap, stage)` full XMP+ISO JPEGR.
- `bake/fixture/` (`//bake/fixture:mkfixture`): synthetic 512x512 fixture generator
  plus `from <sdr.jpg> <hdr_out.jpg> <scale>` mode used to derive a valid 30MP pair.
- `bake/bench.py`: interleaved pinned-core benchmark script (`explicit`/`positional` modes).

## 2. Build / verify commands

```bash
systemd-run --user --scope --collect --unit=b-bakecliX -p MemoryMin=10G \
  bash -c 'cd /home/mgt/projects/libultrahdr-bakecli && \
  bazel build //:uhdr //bake:bake_cli //bake/fixture:mkfixture --jobs=1'
# BUILD green (final: //:uhdr up-to-date; 2 bake targets built successfully).

# synthetic fixtures
bazel-bin/bake/fixture/mkfixture /home/mgt/.hermes/cache/scratch/bake_fixtures
bazel-bin/bake/bake_cli --hdr .../bake_fixtures/hdr_src.jpg \
  --sdr .../bake_fixtures/sdr.jpg -o .../bake_fixtures/final_ours_512.jpg
bazel-bin/bake/bake_cli check .../bake_fixtures/final_ours_512.jpg
# reference reads our output:
libultrahdr-rs-bake-ref/target/release/ultrahdr-bake \
  --hdr .../final_ours_512.jpg --sdr .../sdr.jpg -o .../ref_rebake_final512.jpg
# our check reads reference output:
bazel-bin/bake/bake_cli check .../bake_fixtures/ref_out.jpg
```

## 3. Fixtures

Not committed to git (kept in `/home/mgt/.hermes/cache/scratch/`).

### 3.1 Synthetic 512x512 (`bake/fixture` default mode)

Pattern (same as `bench/src/main.rt`): for each pixel `(x,y)`,
SDR `r=(x*17+y*7+3)%256`, `g=(x*5+y*19+31)%256`, `b=(x*13+y*29+77)%256`;
HDR "bright" `r=((r*3+17)/2)%256`, etc. (`sdr.jpg`: pure 4:2:0 JPEG q=95;
`hdr_src.jpg`: pure JPEGR 4:2:0 primary q=95, gray gain map 64x64 q=100,
`scale=8`, realtime one-pass `hdr_white_nits=1000`, XMP+ISO).

| file | dims | bytes | sha256 |
|---|---:|---:|---|
| `sdr.jpg` | 512x512 | 273,036 | `19a644b6b60fd95f8c76d09b62e4db306d19e48683eb1159c842bca6996a60dd` |
| `hdr_src.jpg` | 512x512 (gm 64x64) | 279,628 | `fd4e2dd2363bc9cf8ee6582bfa9a52a9d58eca2f550790de2f439e40bf5221d9` |

### 3.2 Derived 30MP valid pair (real pixels from `img1.jpg`)

Original `img1.jpg` is a 4472x6708 Lightroom SDR JPEG with DRI=559 (restart
interval) and 4:4:4 sampling. To get a valid 30MP pair our pure decoder accepts:
`img1_sdr.jpg`: PIL resave of `img1.jpg` at q=95, `subsampling=2` (4:2:0),
no DRI/restart markers (12,565,220 bytes).
`img1_hdr.uhdr.jpg`: `mkfixture from img1_sdr.jpg ... 4` — pure decode of
`img1_sdr.jpg`, HDR pixels `(r*13/10+4, g*12/10+4, b*11/10+4).min(255)`,
pure `encode_jpegr_full_pure_420(..., scale=4, realtime=true, hdr_white=1000,
q95/gm100)` (14,680,793 bytes; gray gain map 1118x1677).
Hashes: `img1_sdr.jpg` `8a2403bed79abadbb8279e78c2870e4dc7c49e6317e6567d0f0f0b3ed6abd448`;
`img1_hdr.uhdr.jpg` `77a56b2bd667ca61bb5054ea01b7b7f309c7f3ea31a3aff7de06294e4f2ed607`.

## 4. User-provided real inputs (`/home/mgt/.hermes/cache/scratch/bake-inputs/`)

All four files are 4472x6708, 4:4:4 sampling, DRI=559, ICC Display P3:

| file | bytes | inspected structure |
|---|---:|---|
| `img1.jpg` | 9,695,927 | SDR; ICC APP2, XMP APP1, Photoshop APP13 with 256x171 thumbnail (SOI inside APP13 at 248); **no** `hdrgm` gain-map attrs; single main image |
| `img2.jpg` | 9,578,814 | ICC+XMP; XMP declares `hdrgm` namespace and only `hdrgm:Version="1.0"` — zero `GainMapMin/Max/HDRCapacity*` attrs; APP2 ISO 21496 segment = 34-byte primary placeholder with 4 zero payload bytes; MPF 86-byte block claims 2 images: entry0 attr `0x20030000`, size 9,609,635 (> file len by 30,821), offset 0; entry1 attr `0x00050000`, size 5,291,520, offset 9,534,487 relative to TIFF header at 44,327 => absolute 9,578,814 = EOF; **no secondary JPEG bytes exist** (only SOIs at 0 and 248 thumbnail; main EOI at EOF-2) |
| `img3.jpg` | 11,866,411 | SDR; same structure as img1 |
| `img4.jpg` | 11,513,542 | like img2: MPF entry0 size 11,539,527 (> file len by 25,985); entry1 size 6,837,448 offset 11,473,906 relative to TIFF header 39,636 => absolute 11,513,542 = EOF; no gain-map JPEG appended; no hdrgm attrs; ISO placeholder zeros |

Conclusion: `img2.jpg`/`img4.jpg` are malformed/truncated "UltraHDR metadata
shells" (MPF points outside the file/at EOF, gain-map image absent, no hdrgm
gain-map values); they are not decodable UltraHDR inputs. Additionally all four
carry DRI=559, which our pure baseline decoders do not support (non-DRI required).

Observed CLI runs on the original pairs (both modes, both CLIs):

| pair / mode | reference `ultrahdr-bake` | our `bake_cli` |
|---|---|---|
| `--hdr img2 --sdr img1` | prints ICC Display P3 for both; exit 1 `Error: invalid parameter: input uhdr image does not contain gainmap image`; no output | exit 1 `Error: HDR input img2.jpg is not a valid UltraHDR JPEG (probe stage 3, metadata false, ...)`; no output |
| positional `img1 img2` | exit 1 `Error: Could not find ISO 21496 gain map metadata in either input...`; no output | exit 2 `Error: could not find valid UltraHDR gain-map metadata/container in either input...`; no output |
| `--hdr img4 --sdr img3` | exit 1 same "does not contain gainmap image" error; no output | exit 1 same probe-stage-3 error; no output |
| positional `img3 img4` | exit 1 same ISO metadata error; no output | exit 2 same auto-detect error; no output |

So no output validity/size/time can be measured on those four files; the
30MP timings below are on the valid derived pair from real `img1.jpg` pixels.

## 5. Benchmarks (pinned core 5, interleaved rounds, min/median wall ms)

`taskset -c 5 python3 .../bake_bench.py 5 <hdr> <sdr> <rounds> <outdir>`
(warmup 2, alternating order each round; same `--hdr/--sdr` explicit mode).
`bake/bench.py` is the committed equivalent.

### 5.1 Synthetic 512x512 (15 rounds)

| binary | min ms | median ms |
|---|---:|---:|
| our pure Rattle `bake_cli` | 30.93 | 31.30 |
| reference `ultrahdr-bake` release | 55.88 | 56.28 |
| ratio ref/ours | **1.81x** | **1.80x** |

Our internal stage timing (single run, ns): setup 0.5ms, HDR decode/apply
9.8ms (base decode ~4.3, gray 64x64 decode ~0.05, fast bilinear GainLUT apply
~5.4), SDR decode 4.35ms, linearize 0.5ms, `prepare_encode` 7.9ms (512x512
gain-map generation), primary encode 4.5ms, gain-map encode 2.8ms, finalize
0.15ms, write 0.37ms; total ~30.9ms.

### 5.2 Derived 30MP real pixels (5 rounds)

| binary | min ms | median ms |
|---|---:|---:|
| our pure Rattle `bake_cli` | 2839.48 | 2844.62 |
| reference `ultrahdr-bake` release | 5404.48 | 5410.44 |
| ratio ref/ours | **1.90x** | **1.90x** |

Single-run user/sys: ours `real 2.83s, user 2.65s, sys 0.18s`; reference
`real 5.43s, user 5.04s, sys 0.39s` (`/usr/bin/time -p`, positional auto mode).
Positional auto outputs were byte-identical to explicit-mode outputs for both
CLIs (sha256 equal). Our stage breakdown for 30MP explicit (single run, ns):
setup 27ms, HDR decode 876ms, SDR decode 302ms, linearize 57ms, prepare 870ms,
primary encode 363ms, gain-map encode 303ms, finalize 13ms, write 7ms; ~2.82s
(5-round median 2.84s). Reference produced a multichannel RGB gain-map output
(45.9MB) vs our single-channel scalar output (31.3MB), so the reference does
more output work; caveat noted.

## 6. Output sizes / validity

| pair | ours bytes | ref bytes | ours check | reference reads ours |
|---|---:|---:|---|---|
| 512 synthetic | 417,277 | 822,840 | probe_stage=0, 512x512 primary/secondary, decode_ok=true, checksum 110256652 | exit 0 (`ref_rebake_final512.jpg` 832,135B) |
| 30MP derived | 31,322,149 | 45,931,682 | probe_stage=0, 4472x6708 primary/secondary, decode_ok=true, 119,992,704 decoded bytes, checksum 10,953,393,176 | exit 0 (`ref_rebake_ours_big.jpg` 48,619,090B) |

Also `bake_cli check ref_out.jpg` (reference 512 output, 3-component gain map)
succeeded (`decode_ok=true`, checksum 114,913,538), and `bake_cli check ref_big.jpg`
(30MP reference output, 3-component gain map) succeeded (`decode_ok=true`,
119,992,704 bytes, checksum 10,910,326,950).

Output metadata on our 512 output: `max_content_boost=4.926, hdr_capacity_max=4.926`
(target 1000 nits from input metadata); reference 512 output was `max_content_boost
7704.689, cap_max 4.926`. Flag test `--scale 4 --base-q 90 --gm-q 90
--multichannel=false --target-peak 1600` produced 203,802B, gain map 128x128,
metadata `max_boost=7.882, cap_max=7.882`, check decode_ok=true; default out path
`sdr-merge.jpg` tested; `motion` (stub on this branch) exited 1; invalid target peak exits 2.

## 7. Parity caveats / known differences

- Single-channel scalar (luminance) gain map only. Reference defaults to
  RGB multichannel; our `--multichannel=true` accepted but emits single-channel
  with a printed note. Reference output is therefore larger (822KB vs 417KB at
  512; 46MB vs 31MB at 30MP).
- Metadata preset: our `prepare_encode` runs one-pass realtime fixed range
  (`max_content_boost = target_peak/203`), not reference BestQuality two-pass
  observed-extrema scan (pure `prepare_encode` takes precomputed extrema and does
  not scan).
- Raw HDR intent is RGBA8888 linear normalized to target peak (8-bit precision)
  rather than reference's PQ RGBA1010102 raw buffer; conversion uses a 256x256
  gain/base table for same-size maps or precomputed bilinear geometry for scaled
  maps. This loses some highlight precision versus 10-bit PQ.
- No ICC gamut detection or output ICC synthesis: both inputs assumed Display P3
  (`use_base_cg=true`), P3->P3 identity; output has MPF/XMP/ISO from
  `finalize_encode`, but the re-encoded base JPEG does not carry input
  ICC/EXIF/XMP/APP13 (Photoshop) metadata.
- Pure baseline JPEG decoders require baseline SOF0, DRI=0 (no restart
  intervals), 3-component SDR with supported sampling (4:2:0/4:4:4/4:2:2/4:4:0),
  and 1- or 3-component baseline gain maps. Malformed MPF/gain-map-missing
  UltraHDR files are rejected with a diagnostic (matches what the reference also
  rejects on the four provided files).
- `motion` subcommand was a documented stretch on `bakecli`; implemented later in §12.
- `--base-q/--gm-q/--scale` map to the pure codecs; `--scale` supports 1..128
  and must not exceed image dimensions; `--target-peak` enforces same
  `[203, 10000]` nits setter range as libultrahdr.
- Reference binary defaults (built with default features) produce RGB gain map
  and vice versa; size comparisons are not byte-for-byte quality equivalents.

## 8. Pipeline optimization pass (branch `bakeopt`, base `128123d`)

Owned files changed: `bake/src/main.rt`, `bake/bench.py`, this report.  No
`//:uhdr` sources/specs/proofs were touched.  All CLI flags/exit semantics are
preserved and outputs on existing fixtures remain byte-identical.

### 8.1 What was optimized

1. **Eliminated the SDR linearized copy (57ms + 120MB at 30MP).**  The one-pass
   gain-map stage used to build a full RGBA8888 linearized copy via
   `srgb_to_linear_rgba`; now the decoded sRGB bytes are mapped directly through
   a 256-entry f32 table equal to `nlut[srgb_lut[b]]`, so the sampled f32 values
   and accumulation order are identical without allocating the copy.
2. **Bake-local one-pass gain-map stage.**  `prepare_one_pass_fast` reproduces
   `prepare_encode(..., realtime=true, gamma=1, offsets=0, luminance=true,
   hdr_is_linear=false, use_base_cg=true)` binary32-for-binary32:
   `meta_one_pass` + `validate_meta_real` still produce the metadata, so that
   part is unchanged.  Map generation now uses pre-weighted per-channel luma
   LUTs (same products and left-fold sum order), an `s=1` direct loop (the
   default `--scale 1`), and an adaptive exact bit-bucket table for the
   `encodeGain` log2->u8 mapping at ordinary target peaks (built by exact
   `f32::log2` thresholds over ordered positive f32 bit patterns; each bucket
   is sized by `span` so at most one byte boundary lies inside it; lookup is
   base byte plus one bit comparison; `span<=0`/edge targets fall back to the
   direct `log2` expression).  `powf(gn, 1.0)` is skipped for `gamma==1.0`
   (verified bit-identical on all fixture/flag runs).
3. **HDR apply fast path (scaled scalar gain map).**  Normalized gain-map
   samples are precomputed once as `nlut[byte]` instead of four per-pixel
   `/255.0` f32 divisions, and a shared 1024x256 `(gain index, base byte) ->
   output byte` table encodes the exact `out_u8` arithmetic chain for all three
   channels.  Bilinear interpolation expression order and x-geometry tables are
   unchanged; the same-size map table path is unchanged.
4. **Bake-local fast gray JPEG encoder.**  `encode_jpeg_gray_fast` mirrors
   `encode_jpeg_gray_pure` bit-for-bit using the iterative 64-bit accumulator
   bit writer and looped AC scan (same shape as `jpegcolorenc` fast path),
   avoiding the 64-deep recursive AC symbol emission.  FDCT/quantization/header
   helpers come from the existing pure modules.  Gain-map blob and full output
   hashes are identical.
5. **`bake/bench.py`** default `--ours` now resolves relative to the script's
   worktree (`bazel-bin/bake/bake_cli`) instead of an old worktree path.

### 8.2 Byte-identity / validity verification

| case | base `bake_cli` sha256 | optimized `bake_cli` sha256 |
|---|---|---|
| 512 synthetic default | `006997c6c6ad8c54d64628b5029dede780b7b532d82e902e89ee7d2167cbd6e3` | identical |
| 30MP derived default | `78ea38e57d3769b3cd330af4cc79be698f6e807cc204323fcbeac1cdefd77d86` | identical |
| 512 `--scale 4 --base-q 90 --gm-q 90 --multichannel=false --target-peak 1600` (203,802 B) | `c3801090d9895997c5eb24a9621a5fa709075e8810551d8d273d4a5143322f7d` | identical |
| 512 `--target-peak 500` / `--target-peak 3000` | `9792d0...` / `6ed72a...` | identical |

Also verified: positional auto-detect output == explicit output hash; `--target-peak 203`
returns exit 1 with same message and out-of-range exits 2 as before; `bake_cli check`
on both outputs gives `probe_stage=0`, `decode_ok=true` with unchanged checksums
(110256652 at 512, 10953393176 at 30MP); reference `ultrahdr-bake` rebake of
both optimized outputs exits 0 (832,135 B / 48,619,090 B).

### 8.3 Benchmarks (pinned core 5, interleaved rounds, min/median wall ms)

| case | before (report §5) | after `bakeopt` | same-session base | reference | ref/ours |
|---|---:|---:|---:|---:|---:|
| 512 synthetic, 15 rounds | ours 31.30 (min 30.93), ref 56.28 (min 55.88), ratio **1.80x** | **min 22.99 / med 23.31** | min 31.81 / med 32.26 | min 56.86 / med 57.23 | **2.455x med (2.473x min)** |
| 30MP derived, 5 rounds | ours 2844.62 (min 2839.48), ref 5410.44 (min 5404.48), ratio **1.90x** | **min 1907.20 / med 1962.72** | min 2952.12 / med 3138.27 | min 5683.05 / med 6069.50 | **3.092x med (2.979x min)** |

Same-session baseline (`HEAD` build) vs optimized: 512 1.384x (median), 30MP
1.599x (median).  (`taskset -c 5 python3 bake/bench.py ...`; the machine was
carrying concurrent proof-build load, so baseline and reference were measured
interleaved in the same session; the 512 run was clean, the 30MP run repeated
after load settled.  Raw samples in
`/home/mgt/.hermes/cache/scratch/bake_opt_bench.json` and
`bake_opt_bench_big2.json`.)

### 8.4 Stage profile and remaining hotspots

Single-run 30MP stage profile after the apply/gainmap/gray changes (ns):
`parse 14.2ms, HDR decode+apply 612.2ms, SDR decode 326.3ms, prepare 278.5ms,
primary encode 380.2ms, gray encode 306.8ms, finalize 22.4ms` (~1.94s sum;
the final luma-premultiply tweak trims prepare slightly further).  Before:
HDR 876ms, SDR 302ms, linearize 57ms, prepare 870ms, primary 363ms, gray 303ms,
finalize 13ms, setup 27ms (~2.81s).  So prepare+linearize dropped ~927ms to
~279ms (>3x), HDR decode/apply ~876 to ~612ms (the apply loop's per-pixel
divide/table work reduced; HDR primary JPEG decode itself is ~326ms, matching
SDR decode).  Remaining walls are mostly shared core codec stages outside bake:
JPEG color decode twice (~326ms each), primary `encode_color_jpeg_420` (~380ms),
gray entropy encode (~307ms), and ~270ms for bilinear HDR apply in bake; the
parallel `coldec420x` / `colenc420x` tasks own those decoders/encoders.  The
bake-local prep stage is now ~9.3ns/pixel and apply ~9ns/pixel.

## 9. RGB multichannel gain-map addendum (branch `bake3ch`, base `d57aba9`)

### 9.1 Pure-Rattle multichannel core (proved total)

- `specs/ImgGen.antt`: added multi-channel one-pass relations `monoColorF`,
  `GenMultiChannelByteOut`, `GenMultiPixelByteOut`, `GenMultiRowOut`,
  `GenMultiMapOut`, and append forms.  Each RGB channel is expressed through
  the existing scalar `GenerateGainEncodedOut` on a monochrome colour
  (`monoColorF v`, `useLuma = false`), mirroring the C++
  `generateGainMapOnePass` RGB888 branch (`jpegr.cpp:889-901`).
- `src/imggen.rt`: added proved-total `gen_multi_channel`, `gen_multi_pixel`,
  `gen_multi_row`, `gen_multi_rows`, and public
  `gen_gainmap_rgba8888_multi(sdr, hdr, w, h, s, min_boost, max_boost, gamma,
  hdr_sample_nits)`.  It emits interleaved R,G,B row-major map bytes with
  `ensures GenMultiMapOut ... result` and length
  `(w / s) * (h / s) * 3`; no axioms or contract weakening were added.
- `proofs/ImgGen.antt`: proved length lemmas (`GenMultiRowOut_length`,
  `GenMultiMapOut_length`), the row-return, channel-return, caller require
  goals, and the capacity overflow bound; `proofs/Invariants.antt` carries the
  termination measures `imggen-gen_multi_row-size` / `gen_multi_rows-size`
  (`rem`).
- `finalize_encode`/ISO metadata: one-pass metadata (`meta_one_pass`) has
  identical channels, so `real_to_frac`/`frac_valid`/`encode_layout_a` already
  keep ISO flags bit7 clear (`0x40`, use_base_cg), while the gain-map JPEG is
  3-component.  This matches the reference XMP-enabled BestQuality output,
  which merges channels for XMP and also writes flags `0x40`; no
  `finalize_encode` change was required.

### 9.2 Bake CLI wiring and bake-local fast mirror

- `--multichannel=true` is now the working default (same as reference):
  generation uses `prepare_one_pass_fast_multi`, the bake-local bit-identical
  mirror of the proved `gen_gainmap_rgba8888_multi` (per-channel nits/gain,
  shared adaptive exact encodeGain bit-bucket table, no linearized SDR copy).
  The generated 3-byte-per-pixel map is expanded to RGBA8888 and encoded with
  the pure 3-component 4:4:4 `encode_color_jpeg` (matching the reference
  RGB888 gain-map SOF: all components 1x1), then the unchanged
  `finalize_encode`.
- `--multichannel=false` keeps `prepare_one_pass_fast` and
  `encode_jpeg_gray_fast`; all pre-existing scalar hashes are preserved.
- Fast-vs-core exactness was verified by full-output hashes (core path
  exercised directly, then CLI switched to fast mirror): 512 default
  `c05c57ca...`, 512 `--scale 4 --base-q 90 --gm-q 90 --target-peak 1600`
  `481a56c7...`, 512 `--target-peak 3000` `dfb2540d...`, 30MP derived
  `1faea4e0...`, gallery `5ff2fc0b...` — all identical between core and fast.
- Scalar preservation hashes: 512 default
  `006997c6c6ad8c54d64628b5029dede780b7b532d82e902e89ee7d2167cbd6e3`
  (417,277 B); 30MP default
  `78ea38e57d3769b3cd330af4cc79be698f6e807cc204323fcbeac1cdefd77d86`
  (31,322,149 B); 512 flags `--scale 4 --base-q 90 --gm-q 90
  --multichannel=false --target-peak 1600`
  `c3801090d9895997c5eb24a9621a5fa709075e8810551d8d273d4a5143322f7d`
  (203,802 B).  Positional auto-detect multi output hash equals explicit mode
  (`c05c57ca...`).

### 9.3 Validity and output sizes (default multichannel)

| pair | ours bytes | ref bytes | ours/ref | ours check | reference rebake of ours |
|---|---:|---:|---:|---|---|
| 512 synthetic | 884,467 | 822,840 | 1.075x | stage 0, primary/secondary 512x512, decode_ok checksum 110,258,027 | exit 0 (808,324 B) |
| 30MP derived | 89,100,083 | 45,931,682 | 1.940x | stage 0, 4472x6708, decode_ok checksum 10,945,727,619 | exit 0 (50,347,571 B) |
| real gallery | 83,092,557 | 59,442,582 | 1.398x | stage 0, 4472x6708, decode_ok checksum 8,652,835,387 | exit 0 (52,369,658 B) |

Scalar outputs unchanged (512 417,277 B, 30MP 31,322,149 B); `bake_cli check`
on scalar 512 remains checksum 110,256,652.  Reference 512/30MP output sizes
match report §6 (822,840 B; 45,931,682 B).  Output growth vs old scalar is from
3-component 4:4:4 gain-map JPEG and per-channel bytes; growth vs reference on
30MP/gallery is mainly the one-pass fixed log2 range (next gap).

### 9.4 Benchmarks (pinned core 5, interleaved, same session; load ~12-28 due
concurrent proof builds)

| case | ours min / med ms | ref min / med ms | ref/ours med |
|---|---:|---:|---:|
| 512 synthetic, 15 rounds | 65.52 / 67.22 | 112.24 / 113.67 | **1.691x** |
| 30MP derived, 5 rounds | 3068.36 / 3186.40 | 5941.72 / 6053.21 | **1.900x** |
| real gallery, 3 rounds | 3116.24 / 3193.84 | 5877.41 / 7002.45 | **2.192x** |

Single-run direct core (slow recursive path) timings before the fast mirror:
512 0.114 s, 30MP 8.49 s, gallery 9.82 s; fast mirror: 512 ~0.066 s, 30MP
~5.82 s single (3.19 s pinned-interleaved median), gallery ~6.02 s single.
Reference 512 is 113 ms in this loaded session vs 57 ms clean in report §8, so
the 512 ratio understates relative overhead of our 3-component 4:4:4 JPEG
encoder; on 512 the clean reference is likely faster than our ~66 ms, whereas
30MP/gallery still show ~1.9-2.2x same-session margin (the reference does
BestQuality two-pass).  Outputs in `bench*/` were produced by the committed
`bake/bench.py`.

### 9.5 Remaining parity gaps

- Metadata preset is still one-pass realtime fixed range (`min=1`,
  `max=target_peak/203`) rather than BestQuality two-pass observed-extrema
  scan.  This makes the 30MP/gallery RGB map much larger than reference
  (89.1 MB vs 45.9 MB; 83.1 MB vs 59.4 MB) even with matched 4:4:4 JPEG
  structure; XMP hdrgm values also differ.
- Multichannel metadata is identical-channel (ISO bit7 clear, 1 channel
  record) like reference XMP builds; per-channel distinct metadata with XMP off
  is not emitted because `finalize_encode`/XMP requires identical channels.
- 8-bit linear RGBA8888 raw intent vs reference 10-bit PQ RGBA1010102;
  no ICC gamut detection/output ICC; input EXIF/XMP/APP13 not preserved.
- RGB gain-map JPEG omits the reference's APP0 JFIF and COM marker but is a
  valid 3-component 4:4:4 baseline JPEG (both our check and reference accept).
- Fast multi mirror lives in the unproved CLI binary; exactness is empirical
  hash equality to the proved core, not a separate refinement proof (same
  arrangement as the scalar `prepare_one_pass_fast`).

## 10. Output-size/parity pass (branch `bakesize`, base `42c4abb`)

### 10.1 Reference output composition and semantics found

Parsed the reference (`libultrahdr-rs-bake-ref`) outputs and studied its actual
vendored libultrahdr v2.0.2 sources (not the newer `/home/mgt/projects/libultrahdr`
copy). Findings:

- **Gain-map sampling is 4:4:4 on both sides.** Reference secondary JPEGs have
  SOF0 3 components all 1x1 (512: 512x512; 30MP/gallery: 4472x6708), identical
  to our 3-component `encode_color_jpeg`.  4:2:0 was therefore not the cause.
- **Base is the provided SDR compressed JPEG byte stream preserved unchanged**
  (reference API-3 `encodeJPEGR(hdr_raw, sdr_compressed)` + `appendGainMap`):
  segments are reordered and XMP/ISO/MPF appended, original EXIF/ICC/APP13/DRI
  and 4:4:4 sampling survive.  For inputs without ICC, reference synthesizes an
  ~618 B ICC APP2; ours currently does not.  Reference `--base-q` is unused on
  this path.
- **Reference is BestQuality two-pass with old v2.0.2 formulas**:
  `computeGain(sdr_nits,hdr_nits) = log2((hdr_nits+1e-7)/(sdr_nits+1e-7))` with
  `2/255` dark clamp to `2.3`; per-channel observed extrema merged when XMP is
  on; clamped to [-14.3, 15.6]; `FLT_MIN`/`FLT_MAX` recommendation sentinels;
  metadata min/max = `exp2(calibrated log2)`, offsets `1e-7` written into XMP
  (actually `kSdrOffset=kHdrOffset=1e-7f` in the vendored header), gamma 1;
  `affineMapGain` maps the observed log2 value linearly (`*255 + 0.5` trunc,
  0/255 clipping); capacity max = target/203.
- **HDR/SDR gamut aspects drive a hidden BT.709->P3 conversion.**  The reference
  decoder outputs HDR with its primary JPEG ICC gamut, or **BT.709** when the
  input has no ICC (our 512/30MP fixtures); reference sets SDR intent gamut to
  its ICC or **Display P3** default.  With XMP enabled, `use_base_cg` is true
  and `hdrGamutConversionFn` converts HDR linear RGB from HDR gamut (BT.709) to
  SDR gamut (Display P3) and clips negatives before computing gains.  Applying
  that exact matrix + 1e-7 offsets + 10-bit PQ inverse onto reference-decoded
  source pixels reproduces reference metadata exactly (`min=1.28486`,
  `max=12.91148` on 512).  Gallery inputs carry Display P3 ICC on both sides,
  so no conversion there.
- **Integer-scale source gain-map sampling uses Shepard inverse-distance
  weights** (reference v2.0.2 `ShepardsIDW`, per block offset), not bilinear;
  SDR linearization uses the 10-bit `srgbInvOetfLUT` grid.  Matching these
  improved observed extrema parity substantially.

### 10.2 Implemented changes (bake CLI only; no core specs/proofs touched)

All in `bake/src/main.rt` (unproved binary); `//:uhdr` sources/specs/proofs
unchanged, scalar single-channel path untouched:

1. **BestQuality two-pass multichannel generator** `prepare_two_pass_multi_f`:
   pass 1 computes/stores per-channel f32 `computeGain` log2 values over the
   float HDR renderer output, tracks per-channel observed extrema, XMP-merges
   channels, calibrates via proved `calibrate_gain_range` and builds metadata
   with proved `meta_two_pass_from_extremes(true, true, ...)`; pass 2
   `affine_map_gain` gamma 1 to u8 with `+0.5` truncation.  Uses a fast
   1024-segment table log2 (~7e-7 abs error) and stores gains (12 B/map-pixel)
   to avoid a second log2 pass.
2. **Float HDR renderer** `render_hdr_linear_f32` for multichannel: same pure
   decoders + GainLUT apply but outputs interleaved RGB f32 normalized to
   target (no 8-bit linear quantization), with reference integer-scale Shepard
   IDW sampling and 10-bit `srgbInvOetfLUT` grid for 256-entry linear tables.
3. **Reference gamut handling**: `jpeg_icc_gamut` scans primary/SDR ICC APP2
   with proved `read_icc_color_gamut`; HDR gamut = ICC else BT.709, SDR gamut =
   ICC else Display P3; two-pass applies `gamut_convert(hdr_cg -> sdr_cg)` +
   negative clipping per sample.
4. **Preserve provided SDR JPEG bytes as base** on the multichannel path
   (reference `set_compressed_image` semantics; `--base-q` then unused there).
   Existing `finalize_encode` reorder keeps EXIF/ICC/APP13/DRI/sampling and
   drops/replaces old APP1/APP2 MPF placeholders.
5. Scalar `--multichannel=false` keeps original byte renderer + one-pass
   `prepare_one_pass_fast` + re-encode `encode_color_jpeg_420` + gray encoder;
   obsolete original multi one-pass/two-pass helper functions remain in file
   but are no longer called.

### 10.3 Sizes / metadata / validity (final outputs)

| pair | ours bytes | ref bytes | ours/ref | base ours/ref | secondary ours/ref | XMP GainMapMin/Max ours | ref |
|---|---:|---:|---:|---:|---:|---|---|
| 512 synthetic | 806,104 | 822,840 | **0.980x** | 274,119 / 274,737 | 531,985 / 548,103 | 1.1923 / 6.7082 | 1.2849 / 12.9115 |
| 30MP derived | 45,816,093 | 45,931,682 | **0.9975x** | 12,566,305 / 12,566,923 | 33,249,788 / 33,364,759 | -14.3 / 8.8017 | -14.3 / 11.2103 |
| real gallery | 40,249,201 | 59,442,582 | **0.677x** | 9,684,366 / 9,684,366 | 30,564,835 / 49,758,216 | -14.3 / 4.6231 | -14.3 / 4.6490 |

Base delta on 512/30MP = 618 B missing generated ICC APP2.  Gallery base bytes
match exactly (input ICC/EXIF preserved).  `bake_cli check` on all: probe_stage 0,
decode_ok=true:
512 checksum 114,972,702; 30MP 11,297,170,808 (4472x6708); gallery 8,683,765,677;
flags `--scale 4 --base-q 90 --gm-q 90 --target-peak 1600` multichannel final
output 290,851 B (check max_boost 15.799, checksum 96,962,482), decode_ok.
Reference `ultrahdr-bake` rebake of final 512/30MP/gallery outputs exit 0
(886,781 B / 58,774,249 B / 57,053,619 B).  Positional auto == explicit
for the multichannel 512 output (`7f2709a2...`).

Scalar preservation hashes unchanged:
512 default `006997c6...` (417,277 B); 512 flags `c3801090...` (203,802 B);
30MP default `78ea38e5...` (31,322,149 B).  Multichannel final hashes:
512 `7f2709a2b1b2832d576dc8bbca083bc5cfa979874d239288aa8eb7dfc121e992`;
30MP `b138e9ca0dd1546060139d524457929a5e1bc37d89f85c7a0754a74685f8e87a`;
gallery `30d66c0b90b1830f8ae0219ce5759e264052dbed98634f7f54a90d19b8acca16`.

### 10.4 Benchmarks (pinned core 5, interleaved rounds, wall ms)

Final build, `taskset -c 5 python3 bake/bench.py ...` (load average ~20-40 from
concurrent host work; both binaries interleaved under same load):

| case | ours min / med ms | ref min / med ms | ref/ours med (min) |
|---|---:|---:|---:|
| 512 synthetic, 15 rounds | 38.05 / 38.88 | 60.81 / 62.96 | **1.619x** (1.598x) |
| 30MP derived, 5 rounds | 3373.02 / 3436.91 | 5905.33 / 5967.80 | **1.736x** (1.751x) |
| real gallery, 5 rounds | 3132.29 / 3173.86 | 5999.46 / 6026.40 | **1.899x** (1.915x) |

Single-run unloaded-ish direct wall: 512 ~0.052s; 30MP ~3.08s before host load
rose (6.7s during load spike); gallery ~2.8s; reference direct wall gallery
2.14s when unpinned (uses 4 threads), 30MP ~5.4s.  Pinned one-core interleaved
ratios remain 1.62-1.90x.  Significant time is now float renderer + pass1
log2/store + pass2 affine + 3-component 4:4:4 JPEG entropy encode.

### 10.5 Remaining gaps / honest notes

- 512/30MP total size parity is now ~2% / 0.25%; metadata `GainMapMin/Max`
  remain slightly narrower than reference (512 max 6.71 vs 12.91, 30MP 8.80 vs
  11.21) due SDR base path using pure libjpeg-style 8-bit integer RGB instead
  of reference float YCbCr->RGB + 10-bit LUT; dark-pixel extrema are sensitive.
- Gallery is now 32% **smaller** than reference (40.2 MB vs 59.4 MB) though
  metadata range matches closely (max 4.62 vs 4.65).  The same 8-bit integer
  SDR/base decode + pure JpegDecoderHelper/gainmap decode rounding produces a
  smoother gain map than reference float decoders (lower JPEG entropy); size
  direction crossed from +40% to -32%.
- Base lacks generated ICC APP2 when SDR has no ICC (618 B) and our XMP packet
  is 1-2 B shorter; secondary omits JFIF/COM markers (ours no markers).
- Multichannel base preservation makes `--base-q` inert there (reference same);
  scalar path still uses it.
- Fast log2 table is unproved CLI helper; observed extrema/metadata are
  approximate vs libm in last digits (target/size unaffected).
- No core `//:uhdr` spec/proof changes; build `//bake:bake_cli` green; scalar
  hashes preserved.

## 12. Motion subcommand implementation (branch `bakemotion`, base `679e1fc`)

Owned files changed: `bake/src/main.rt`, this report.  No `//:uhdr`
specs/proofs or library sources touched; `//bake:bake_cli` remains unproved
(`proved = False`) and build is green.

### 12.1 Reference `motion` semantics implemented

Studied `ultrahdr-bake/src/{cli.rs,motion.rs,main.rs}` and the vendored
`img_parts 0.4` crate (same version used by the reference):

- CLI surface: `motion [-p|--photo JPEG -v|--video MP4] [FILE FILE]
  [-o|--out FILE] [--timestamp-us US]`, plus `--opt=value` forms and `--`.
  Positional pair auto-detects JPEG vs MP4 by extension (`jpg/jpeg` vs
  `mp4/m4v/mov/qt`), falling back to magic bytes (`FF D8 FF` vs `ftyp` at
  offset 4); reversed order swaps photo/video.  Missing/mismatched flags,
  both-JPEG or both-MP4 inputs reproduce the reference error messages and
  exit 1.  Default output is `<parent>/<photo-stem>-motion.<ext>` (extension
  defaults to `jpg` when absent).
- JPEG container mutation mirrors `img_parts::jpeg::Jpeg::from_bytes` /
  `encoder()`: SOI implicit, pre-SOS marker segments retained in order (FF
  fill bytes before marker codes skipped), SOS segment carries the whole
  remaining file as entropy so EOI and any trailing bytes are preserved
  verbatim, and encoding re-emits `FF marker BE16(2+contents) contents
  entropy`.
- `take_existing_xmp`: removes every APP1 segment starting with
  `http://ns.adobe.com/xap/1.0/\0`, remembering the first body.
  `upsert_xmp`: inserts a new APP1 XMP segment immediately before the first
  segment whose marker is not APP0/APP1 (or at the end when all are).
- Plain JPEG path: builds fresh one-line XMP with `rdf:Description`
  GCamera/Container/Item namespaces, `GCamera:MotionPhoto="1"`,
  `MotionPhotoVersion="1"`, `MotionPhotoPresentationTimestampUs` from
  `--timestamp-us`, and `Container:Directory` items Primary (`image/jpeg`,
  `Item:Length=primary_len`), MotionPhoto (`video/mp4`,
  `Item:Length=video_len`).  Iterates up to 4 rebuilds until primary length
  stabilizes after inserting the XMP, then appends the raw MP4 bytes.
- UltraHDR path (triggered when the photo probes as stage-0 with gain-map
  metadata): parses the MPF APP2 block (`MPF\0`, big/little-endian IFD,
  number-of-images and MPEntry tags) for primary/secondary sizes.  Builds the
  Motion Photo XMP with an extra GainMap `image/jpeg` item and initial
  `Item:Length` from MPF, re-encodes once if XMP changed the measured primary
  length, patches MPF using `mpf_block_be(primary_len, gainmap_len,
  gainmap_offset)` where `gainmap_offset = primary_len - (MPF\0 position +
  4)`, then recomputes `Item:Length` from final bytes.  Existing XMP is merged
  by dropping `Container:Directory` tag subtrees while preserving all
  surrounding text/other events, injecting the new motion `rdf:Description`
  before the closing `rdf:RDF` (falls back to fresh XMP if no `rdf:RDF`).
- Output message matches reference: `Wrote Motion Photo <out> (JPEG <primary
  bytes> bytes[, gain map <n> bytes, ]video <v> bytes, offset <primary
  bytes>)`, where for UltraHDR the JPEG/offset number is the total primary
  bytes including the appended gain-map image.

### 12.2 Fixtures used (scratch, not committed)

`/home/mgt/.hermes/cache/scratch/motion_fx/clip.mp4`: 64x64, 0.2 s H.264 test
clip generated with `ffmpeg` (2,235 bytes).  Photos: `bake_fixtures/sdr.jpg`
(plain 512), `bake_fixtures/final_ours_512.jpg` (UltraHDR 512),
`bake_fixtures/hdr_src.jpg` (UltraHDR synthetic), `bake-inputs/img1.jpg` (10MB
plain with existing XMP), `bake-inputs/img2.jpg`/`img4.jpg` (malformed
metadata-shell plain inputs), `bake_big/img1_sdr.jpg` (12.6MB plain),
`bake_big/img1_hdr.uhdr.jpg` (14.7MB UltraHDR).

### 12.3 Byte-identity verification

Ran reference and pure-Rattle CLI on the same photo+clip and compared outputs
with `cmp`; all were **byte-for-byte identical**:

| case | ref/ours output bytes | result |
|---|---:|---|
| `sdr.jpg` plain 512 | 276,093 (JPEG 273,858 + video 2,235) | identical |
| `final_ours_512.jpg` UltraHDR | 419,933 (JPEG 417,698 incl. gain map 159,169 + video 2,235) | identical |
| `hdr_src.jpg` UltraHDR | 282,284 (JPEG 280,049 incl. gain map 5,511 + video 2,235) | identical |
| `img1.jpg` plain with existing XMP | 9,698,829 (JPEG 9,696,594 + video 2,235) | identical |
| `img2.jpg` / `img4.jpg` shells | 9,579,516 / 11,516,445 | identical |
| `img1_sdr.jpg` 12.6MB plain | 12,568,279 | identical |
| `img1_hdr.uhdr.jpg` 14.7MB UltraHDR | 14,683,451 (JPEG 14,681,216 incl. gm 286,273) | identical |

Also verified: `--timestamp-us 123456` + swapped positional order identical;
default output naming `pic-motion.jpg` identical; error cases (`--photo` alone,
both JPEGs) exit 1 with matching messages; invalid `--timestamp-us -1` exits 2
(our CLI parse convention).  Reparse check: feeding our UltraHDR motion photo
to the reference `motion` succeeds and produces the same bytes as reference
doing the same (`420,248` bytes).  Feeding a *plain* motion photo back to the
reference `motion` fails with `Error: codec error: 329286` on both reference's
own plain output and ours (trailing video confuses its gain-map probe); ours
accepts its own plain output as a JPEG and appends again, a benign extra
tolerance noted as a caveat.

### 12.4 Benchmarks (pinned core 5, 5 interleaved rounds, min/median wall ms)

| case (process wall incl. startup+IO) | ref min/med | ours min/med | ratio |
|---|---:|---:|---:|
| plain 512 | 5.7 / 7.2 | 3.6 / 4.0 | 0.56x |
| UltraHDR 512 | 6.1 / 7.1 | 3.7 / 4.7 | 0.66x |
| plain 10MB (`img1.jpg`) | 63.6 / 65.4 | 52.8 / 54.0 | 0.83x |
| UltraHDR 14.7MB | 102.9 / 108.9 | 79.4 / 85.7 | 0.79x |

Our implementation copies entropy buffers during parse/segment rebuilds, but
still runs faster than the reference binary on all measured cases.

### 12.5 Parity caveats / honest notes

- `motion` helpers live entirely in unproved `bake/src/main.rt`; MPF rebuild
  uses the proved `uhdr::mpf::mpf_block_be` writer, while JPEG segment scanning,
  XML merging and CLI logic are unproved CLI code.  No new specs/proofs.
- JPEG parser reproduces `img_parts` quirks (its `has_length` includes RST
  markers; EOI before SOS is dropped rather than emitted; SOS entropy includes
  trailing bytes); tested fixtures match byte-for-byte, unusual/truncated
  streams could still diverge from reference error text.
- XMP merge is a byte scanner that mirrors quick_xml event writing for
  tags/text/comments/PI/CDATA; all tested existing-XMP inputs merge
  byte-identically (including the preserved whitespace left by dropped
  `Container:Directory` tags).
- `--timestamp-us` uses manual u64 digit parsing with max bound; bad values
  exit 2 like other local flag errors (clap also exits 2 on parse failure).
- No output file is written on malformed input/errors; frames/video bytes are
  appended raw with no MP4 validation (same as reference).
## 11. Reference decode precision + ICC/JFIF/COM parity (branch `bakefloat`, base `679e1fc`)

### 11.1 What the reference actually decodes

Inspected vendored libultrahdr v2.0.2 `jpegdecoderhelper.cpp`, `jpegr.cpp`,
`gainmapmath.cpp`, `icc.cpp`:

- `decodeJPEGR` decodes the HDR primary with `DECODE_TO_YCBCR_CS`
  (`raw_data_out`, JDCT_ISLOW, no chroma upsampling).  `getYuv420Pixel` (and
  `444/422`) uses nearest chroma at `(x/2, y/2)` and normalizes with
  `byte * (1/255.0f)` / `(byte-128)*(1/255.0f)`.
- `applyGainMap` converts with float `p3YuvToRgb`, `srgbInvOetfLUT` (1024-entry
  10-bit grid), `GainLUT` (1024 entries, full weight), then for PQ output
  `rgb_hdr * 203/10000`, `clampPixelFloat`, `pqOetfLUT` (65536-entry grid) and
  `colorToRgba1010102` (10-bit quant).  `ShepardsIDW` uses edge-aware weight
  tables (`mWeightsNR/NB/C`) for integer map scale, float IDW otherwise.
- Encoder API-3 decodes the compressed SDR base with the default
  `DECODE_TO_YCBCR_CS` too (not RGB888).  `generateGainMap` samples the base
  with `sampleYuv420` (block-average `scale x scale` nearest-chroma Y/Cb/Cr at
  map resolution), `p3YuvToRgb` (forced P3/601 path because `sdr_is_601`),
  `srgbInvOetfLUT`, `*203`; HDR samples the decoded RGBA1010102 (average PQ
  gamma over the block), `pqInvOetfLUT` (4096-entry 12-bit grid), `*10000`,
  `hdr_cg -> sdr_cg` gamut matrix and negative clip.  Observed extrema then
  drive `computeGain` (1e-7 offsets, dark clamp 2.3) and BestQuality two-pass.
- Our previous SDR/HDR path decoded to 8-bit integer RGBA with fancy chroma
  upsampling, which shuffled dark gains (hence 512 max log2 6.71 vs 12.91).

### 11.2 Implemented changes

- `src/jpegcolordec.rt`: new proved-total (no ensures, shares validation/entropy
  helpers) `decode_color_jpeg_ycc` + `YccImage`, returning padded Y/Cb/Cr
  planes (`stride_y/stride_c`, `rh/rv`); existing `decode_color_jpeg` untouched.
  `//:uhdr` proof/build green (no new axioms/spec changes).
- `bake/src/main.rt`: multichannel path now uses the reference decode chain:
  YCbCr planes -> P3 float -> 10-bit sRGB grid -> GainLUT -> PQ 16-bit grid ->
  10-bit quant (`render_hdr_pq_gamma_f32`); SDR planes -> `sampleYuv420` ->
  P3 float -> sRGB grid; PQ inverse 12-bit grid -> gamut -> nits in
  `prepare_two_pass_multi_f`; edge-aware ShepardsIDW weights, exact float IDW
  for fractional scale.  Fast s=1 paths use precomputed P3/YUV tables, norm
  byte tables, `pq_from_q` tables and inline GainLUT/gamut factors (all
  optimization steps verified byte-identical to the first parity build).
- ICC synthesis: exact reference `writeIccProfile(SRGB, DisplayP3)` 614-byte
  APP2 payload embedded; inserted after JFIF when the base has no ICC
  (byte-identical to reference ICC segment); existing ICC (gallery) preserved.
- Secondary RGB gainmap: reference 72-byte COM segment
  `Source: google libuhdr v2.0.2, Coder: libjpeg v62, Attrib: GainMap Image`
  inserted after JFIF (byte-identical to reference COM).  JFIF was already
  present on both.
- Removed obsolete unused CLI helpers: `build_srgb_lin_lut`, `gain_byte_from`,
  `gain_byte_channel`, `prepare_one_pass_fast_multi`,
  `prepare_two_pass_fast_multi`, `build_apply_table_f32`, `compute_gain_nits`.

### 11.3 Sizes / metadata / validity (final)

| pair | ours bytes | ref bytes | ours/ref | primary ours/ref | secondary ours/ref | XMP GainMapMin/Max ours | ref |
|---|---:|---:|---:|---:|---:|---|---|
| 512 synthetic | 823,365 | 822,840 | 1.00064x | 274,737 / 274,737 | 548,628 / 548,103 | 1.2848711 / 12.91152 | 1.28487 / 12.9115 |
| 30MP derived | 46,803,066 | 45,931,682 | 1.01897x | 12,566,923 / 12,566,923 | 34,236,143 / 33,364,759 | -14.3 / 11.210349 | -14.3 / 11.2103 |
| real gallery | 60,606,443 | 59,442,582 | 1.01958x | 9,684,366 / 9,684,366 | 50,922,077 / 49,758,216 | -14.3 / 4.64898 | -14.3 / 4.64898 |

Metadata now matches reference to XMP `%g`-6 rounding on all three (gallery
identical).  Primary base bytes are identical to reference except the primary
XMP `Item:Length` digits (secondary length differs); ICC/COM/JFIF payloads are
byte-identical.  Secondary XMP wrapper is 11 bytes longer (proved float
renderer emits extra digits vs C++ `%g`-6).

`bake_cli check` on all outputs: `probe_stage=0`, `decode_ok=true`; checksums:
512 `117,868,215`; 30MP `11,325,748,577`; gallery `8,678,294,406`.
Flags `--scale 4 --base-q 90 --gm-q 90 --target-peak 1600`: multichannel
293,111 B, check `max_boost=28.966, cap_max=7.882`, checksum 93,543,059,
`decode_ok=true`.  Reference rebake of final 512/30MP/gallery exits 0
(920,295 B / 60,880,760 B / 70,667,199 B).  Positional auto-detect multichannel
output hash equals explicit (`702c6fad...`).

Multichannel hashes: 512
`702c6fad852a3d894761ac0064c0824070bd27f641a6326cd038c28ebb6957e8`;
30MP `ba9ba154be74baaedfc3b27d68d3ce585b16fef890b79378c138317e54bcf4a1`;
gallery `f714cde76d33e0b3e22f0053b8a46eede12f1e93bc46ed624c4eda2b7bbb93f3`.
Scalar path hashes unchanged: 512 `006997c6...` (417,277 B), flags
`c3801090...` (203,802 B), 30MP `78ea38e5...` (31,322,149 B).

### 11.4 Benchmarks (pinned core 5, interleaved; load avg 17-18)

| case | ours min / med ms | ref min / med ms | ref/ours med (min) |
|---|---:|---:|---:|
| 512 synthetic, 15 rounds | 97.22 / 98.93 | 115.03 / 116.28 | **1.175x** (1.183x) |
| 30MP derived, 5 rounds | 3729.84 / 4460.86 | 6719.38 / 8269.20 | **1.854x** (1.802x) |
| real gallery, 3 rounds | 4285.07 / 4286.92 | 5547.12 / 5856.76 | **1.366x** (1.295x) |

Still faster than reference on all cases (the higher 512 overhead reflects the
float P3/PQ/LUT decode chain + exact map parity vs the previous simpler map).
Single-run unpinned 30MP ~4.1s under load.

### 11.5 Remaining gaps

- Our pure q100 4:4:4 RGB gain-map JPEG encoder is larger than libjpeg-turbo
  at identical map bytes: encoding our dumped 30MP RGB map with PIL/libjpeg
  q100 s=0 yields 33,363,867 B (vs reference blob 33,364,084 B including COM),
  while our pure encoder yields 34,235,458 B (+2.6%); 512 excess +504 B.  This
  accounts for the ~1.9% total size overshoot on 30MP/gallery (primary equal;
  raw map agrees with reference to metadata/extrema and near-identical
  compressed size under libjpeg).  Likely fast-FDCT/coefficient rounding at
  q100 (q90 4:4:4 parity is the proved/verified case).
- Secondary/primary XMP uses the proved float renderer (more digits than `%g`-6
  => +11 B secondary packet; values agree within `%g`-6 rounding).
- `decode_color_jpeg_ycc` is proved-total with no new ensures/spec; exactness
  is on existing decoder helpers/proofs (no core specs/proofs changed).
- Scalar `--multichannel=false` keeps the old 8-bit integer path (hash parity),
  as required.

### 11.6 Clean-host speed refresh on master `b5fbaea` (branch `bench4`, 2026-12-20)

No bake/CLI source changes; outputs are byte-identical to §11.1-11.3 (512
sha256 `702c6fad...` 823,365 B; 30MP `ba9ba154...` 46,803,066 B; gallery
`f714cde7...` 60,606,443 B; reference 822,840 / 45,931,682 / 59,442,582 B;
`bake_cli check` all `probe_stage=0 decode_ok=true`, checksums 117,868,215 /
11,325,748,577 / 8,678,294,406).  Clean-ish host load ~2-3, pinned core 5
interleaved `bake/bench.py` explicit (`bake_bench4_{512,30mp,gallery}_clean.txt`);
supersedes the loaded §11.4 timings for speed ratios:

| Case | §11.4 ours / ref med ms | §18.6 ours min / med ms | §18.6 ref min / med ms | ref/ours med (min) |
|---|---:|---:|---:|---:|
| 512 synthetic, 15 rounds | 98.93 / 116.28 (1.175x) | 45.19 / 45.47 | 56.06 / 56.50 | **1.243x** (1.240x) |
| 30MP derived, 5 rounds | 4460.86 / 8269.20 (1.854x) | 3639.01 / 3657.71 | 5445.85 / 5483.86 | **1.499x** (1.497x) |
| real gallery, 3 rounds | 4286.92 / 5856.76 (1.366x) | 4223.61 / 4230.34 | 5470.84 / 5471.17 | **1.293x** (1.295x) |

The cleaner host lowers absolute times (512 -54%, reference -51%; 30MP ours
-18%, ref -34%; gallery ours flat, ref -6.6%) and changes the ratios because
the earlier session was load-distorted; all three cases remain faster than
reference.  Details and remaining gaps are in `notes/perf-plan.md` §18.4/§18.5.


## 13. Bake CLI pipeline profile + SIMD/LUT optimization pass (branch `bakeopt2`, base `c1af97f`, 2026-12-20)

Owned file changed: `bake/src/main.rt` only (no `//:uhdr` sources/specs/proofs
touched; `//bake:bake_cli` remains an unproved binary).  All CLI flags, error
messages and outputs on the existing fixtures remain **byte-identical**.

### 13.1 Stage profile before the pass

Single-run instrumented timings (ns), first profiling run before any bakeopt2
edit.  Host load was fluctuating with sibling proof builds, so absolute values
are indicative; same-run stage shares are consistent with the clean §11.6
benchmarks.

| stage (ms) | 512 | 30MP | gallery |
|---|---:|---:|---:|
| read + probe | ~15 | 15.8 | 8.8 |
| sRGB/PQ table builds | 3.3 | 2.4 | 2.2 |
| HDR decode + Shepard apply + PQ | 17.1 (cold) – 35.0 | 1351.1 (primary YCbCr decode 218.1, secondary 7.8, render loop 1125.2) | 1768.0 (primary decode 283.0, secondary 31.1, render loop 1514.2) |
| SDR decode | 3.8–4.0 | 185.4 | 253.0 |
| prepare two-pass (pass1 / affine pass2) | 14.3 / 2.4 | 1408.9 / 213.0 | 1388.0 / 243.1 |
| primary base build/copy | 0.1 | 5.2 | 3.2 |
| RGB gain-map JPEG encode | 7.3 | 497.7 | 555.0 |
| finalize_encode | 0.1–0.25 | 19.9 | 23.4 |

Largest bake-local walls were HDR render loop (`render_hdr_pq_gamma_f32`),
prepare pass1 (`prepare_two_pass_multi_f`), and RGB gain-map encode;
SDR/HDR YCbCr JPEG decodes are shared core code.

### 13.2 What was optimized (all in `bake/src/main.rt`)

1. **No runtime div/mod branches in hot YCbCr/map geometry.**  `ycc_srgb_lin_fast`
   / `ycc_yuv_at` use exact shifts for `rh/rv ∈ {1,2}` (all supported sampling),
   and the scaled HDR map loop uses map-column block geometry so no `/` or `%`
   remains per pixel.
2. **Unchecked indexed reads in validated hot loops.**  `rd_u8/rd_u16/rd_f32/
   rd_u32/wr_f32/wr_u16` use `get_unchecked(_mut)` only after the existing
   dimension/stride/table size guards; removes per-lookup bounds branches.
3. **Row-normalized scalar HDR render + f32x8 tail.**  Map-row neighbour values
   are normalized once per map row, saved as two row arrays; per-pixel Shepard
   IDW weights/neighbours are gathered into arrays and combined with a single
   f32x8 `e1*w0 + e2*w1 + e3*w2 + e4*w3` (same left-assoc binary32 order).  The
   gain-apply / `(a*203)/10000` vector division / clamp / PQ tail runs in 8-lane
   SIMD (`render_hdr_pq_gamma_f32` fast path for `int_scale`, single-channel,
   gamma 1, no gamut conversion; scalar general paths kept unchanged).
4. **Exact 1024×1024 render output table (images ≥ 4M pixels).**  For the scalar
   channel path `srgb ∈ grid[0..1023]` and the gain LUT index is `0..1023`, so
   the entire apply/PQ/final-10-bit chain is a table `output[grid_idx*1024 +
   lut_idx] -> u16`, built vectorized from the same binary32 expression order.
   This replaces the per-pixel apply/divide/clamp/grid_idx/PQ lookups on
   30MP/gallery; small 512 images skip it (avoid fixed build cost) and use the
   f32x8 tail.  Gated only on validated fast-path preconditions.
5. **Prepare pass1 f32x8 SIMD (`s==1`).**  Per 8 pixels: P3 tables → linear,
   BT.709→P3 `hdr_conv_709_p3_8` (same left-assoc order and negative clip),
   nits scaling, `(hdr+1e-7)/(sdr+1e-7)` vector division, exact bitwise
   `log2_fast8` (scalar table gathers only; identical thresholds/fallback),
   dark-clamp mask, vector extrema, interleaved gain store.  Tail pixels use the
   scalar path.  `s>1` (e.g. `--scale 4`) keeps the original loop.
6. **Vectorized identity-gamut gain LUT.**  When HDR and SDR gamuts match (e.g.
   gallery P3/P3), both inputs are 1024-value grids, so the exact
   `compute_gain_fast` result is a 1024×1024 table built vectorized via
   `compute_gain8`; pass1 becomes three table lookups per pixel.  Sensible only
   with the identity gamut; non-identity (512/30MP BT.709→P3) uses item 5.
7. **Vectorized `affine_byte` pass2 (`affine_bytes8`).**  8-lane mapping with
   identical branch-selected clamps, preallocated output and slice copies;
   `mx<=mn` all-zero case unchanged.
8. **Vectorized g-channel grid lookup (`g_idx8`/`g_lin8`).**  Vector
   subtract/clamp/scale + scalar final cast replaces per-pixel clamp branches;
   `P3Tables` also stores exact R/B grid indices (`r_idx/b_idx`) needed by the
   identity/output tables.
9. **Preallocated gain/output/rgba buffers and unchecked stores** replace
   90M-element `push` growth/capacity checks in pass1, affine pass2, HDR output,
   and RGB888→RGBA8888 gain-map expansion.

All scalar general paths (`is_same`, fractional scale, 3-channel input maps,
need SDR/HDR gamut conversion in render, `--multichannel=false` scalar pipeline,
`--scale != 1` prepare) remain in place and produce the same bytes as before.

### 13.3 Byte-identity / validity verification

Compare with original `bake_cli` (saved base binary) on every fixture/flag:

| case | bytes | sha256 | optimized vs base |
|---|---:|---|---|
| 512 synthetic default multi | 823,365 | `702c6fad852a3d894761ac0064c0824070bd27f641a6326cd038c28ebb6957e8` | identical |
| 30MP derived default multi | 46,803,066 | `ba9ba154be74baaedfc3b27d68d3ce585b16fef890b79378c138317e54bcf4a1` | identical |
| real gallery default multi | 60,606,443 | `f714cde76d33e0b3e22f0053b8a46eede12f1e93bc46ed624c4eda2b7bbb93f3` | identical |
| 512 flags `--scale 4 --base-q 90 --gm-q 90 --target-peak 1600` multi | 293,111 | `47c165cb25015b9db36d4044a2642f5ae4bc4466e1c311a73d5c34af18e72a52` | identical |
| 30MP flags same | 13,264,897 | `cmp` identical | identical |
| gallery flags same | 10,663,658 | `cmp` identical | identical |
| 512 scalar `--multichannel=false` | 417,277 | `006997c6c6ad8c54d64628b5029dede780b7b532d82e902e89ee7d2167cbd6e3` | identical |
| 512 scalar flags `--scale 4 --base-q 90 --gm-q 90 --target-peak 1600` | 203,802 | `c3801090d9895997c5eb24a9621a5fa709075e8810551d8d273d4a5143322f7d` | identical |

`bake_cli check` on final 512/30MP/gallery: `probe_stage=0`, `decode_ok=true`,
checksums 117,868,215 / 11,325,748,577 / 8,678,294,406 (unchanged).  Reference
`ultrahdr-bake` rebake of all three exits 0 with 920,295 /
60,880,760 / 70,667,199 bytes (unchanged).  Positional auto-detect 512 output
equals explicit output (`cmp`); `--target-peak 202` still exits 2 without
writing a file.

### 13.4 Stage profile after the pass

Single-run instrumented profiles during the work (final profiling
instrumentation removed from the committed source; last two vectorized table
builds are included in the 30MP HDR number and reduce gallery HDR similarly):

| stage (ms) | 512 | 30MP | gallery |
|---|---:|---:|---:|
| read + probe | 0.3 | 14.7 | 8.5 |
| sRGB/PQ table builds | 3.3 | 2.4 | 2.9 |
| HDR decode + render (primary decode / render loop) | 14.2 (6.7 / 7.4) | 635.5 (202.2 / 426.1) | ~761–811 (280.2 / ~450–500 after table-build vectorization) |
| SDR decode | 3.7 | 179.7 | 252.3 |
| prepare two-pass total (pass1 / affine pass2) | 6.3 (4.9 / 1.5) | 702.8 (~526 / 165.9) | 459.1 (285.3 / 164.8) |
| primary base build/copy | 0.09 | 4.1 | 3.1 |
| RGB gain-map encode (rgba expand / core encode / COM) | 6.0 | 457.1 (52.3 / 446.7 / 6.1) | 515.4 |
| finalize_encode | 0.09 | 20.2 | 22.8 |

So pass1 dropped ~2.3× on 30MP (1196 → ~526ms) and ~4.4× on gallery (1245 →
~285ms); HDR render loop ~1125 → 426ms on 30MP (2.6×) and 1514 → ~450–500ms on
gallery (~3×); affine pass2 ~213→166ms (30MP), 243→165ms (gallery).  The
remaining large blocks are now shared core JPEG decodes (primary/SDR YCbCr,
~180–280ms each), core RGB 4:4:4 gain-map JPEG encode (~447–520ms, dominated by
`encode_color_jpeg`), and the remaining bake-local gather loops (~0.4–0.7s).

### 13.5 Benchmarks (pinned core 5, 3-way interleaved base/optimized/reference)

`taskset -c 5 python3 bench3.py <hdr> <sdr> <rounds> <outdir>` alternating run
order per round, wall ms (warmup included).  Host had concurrent proof-build
load (load average ~25–40); same-session base and reference numbers are close
to but slightly above the clean §11.6 session (base 512 49.82 vs 45.47; ref
63.38 vs 56.50; 30MP base 3892.5 vs 3657.7, ref 5892.1 vs 5483.9; gallery base
4335.5 vs 4230.3, ref 5911.1 vs 5471.2), so ratios are the meaningful result.

| case | before base min / med | after optimized min / med | reference min / med | ours speedup vs base (med) | ref/ours med (min) |
|---|---:|---:|---:|---:|---:|
| 512 synthetic, 15 rounds | 48.26 / 49.82 | **34.15 / 35.43** | 61.28 / 63.38 | **1.406×** | **1.789×** (1.794×) |
| 30MP derived, 5 rounds | 3739.12 / 3892.53 | **2303.32 / 2440.66** | 5706.39 / 5892.07 | **1.595×** | **2.414×** (2.477×) |
| real gallery, 3 rounds | 4310.85 / 4335.46 | **2338.08 / 2381.26** | 5880.45 / 5911.14 | **1.821×** | **2.482×** (2.515×) |

For comparison against clean §11.6: before ratios were 1.243× / 1.499× / 1.293×;
optimized outputs are 1.79× / 2.41× / 2.48× faster than reference in this
interleaved session.  CPU-time ratios (via `wait4` rusage) agree: 512 1.400×,
30MP 1.626×, gallery 1.853× faster than base.

### 13.6 Remaining hotspots / honest notes

- **Core decoders/encoder dominate the rest.**  Primary HDR and SDR JPEG YCbCr
  decode are ~180–280ms each at 30MP/gallery; RGB 4:4:4 gain-map JPEG encoding
  (shared `encode_color_jpeg` + our 120MB RGBA expansion) is ~450–520ms.
  Those live in `src/` owned by sibling tasks; this pass stayed bake-local.
- Prepare pass1 non-identity (512/30MP BT.709→P3) still computes 8-lane
  `compute_gain8`/`log2_fast8` (~526ms at 30MP): 8 scalar table gathers per
  vector for the log2 table plus scalar ycc table gathers; the ~285ms gallery
  identity path is the 1024×1024 lookup-table speedup.  Gather+store without
  gain compute measured ~238ms pass1 at 30MP, leaving ~288ms in ratio/log2.
- The 1024×1024 tables are unproved bake-local CLI helpers (2MB output table,
  4MB identity gain table); exactness is empirical hash equality on all
  fixtures/flags and on the scalar formulas they mirror.  `log2_fast8` uses the
  same scalar fallback for invalid/subnormal lanes as `log2_fast`.
- Vector extrema reductions split values across 8 lane accumulators then fold
  lanes; this preserves numeric min/max (NaN ignored, exact on fixtures),
  though a ±0 tie could in principle pick a different zero sign than a strict
  left-to-right fold; no fixture or flag output changes.
- No core specs/proofs/source changed; `//bake:bake_cli` build green; all
  pre-existing scalar hashes preserved.

## 14. Final reproducible bake refresh on master `ab9b73f` (branch `bench5`, 2026-12-21)

HEAD `ab9b73f` (= `origin/master` at run time; includes bakeopt2 and later
core waves).  No source/spec/proof/CLI changes; this section only records
measurements on the existing `bake_cli` binary (built via repo systemd-run
`bazel build //bake:bake_cli --jobs=1`).  Pinned core 5 interleaved
`bake/bench.py` explicit mode: 512 synthetic
`bake_fixtures/{hdr_src.jpg,sdr.jpg}` 15 rounds; 30MP
`bake_big/{img1_hdr.uhdr.jpg,img1_sdr.jpg}` 5 rounds; gallery
`gallery-20261121-MGT07181-merge.jpg` HDR + `gallery-primary.jpg` SDR 3
rounds; reference
`/home/mgt/.hermes/cache/scratch/libultrahdr-rs-bake-ref/target/release/ultrahdr-bake`.
Host is shared with sibling Bazel proof builds: load ~12 during this run
(decayed from ~32; earlier sessions ranged ~2-58), so absolute ms still move
with load/frequency; interleaved min/median and ref/ours ratios are the
stable comparison.  Raw logs `/home/mgt/.hermes/cache/scratch/bench5/bake_{512,30mp,gallery}.txt`;
outputs `bench5/bake_out_{512,30mp,gallery}/{ours,ref}.jpg`.

| Case | §13.5 ours med ms (loaded) | §18 ours med ms (clean) | §14 ours min / med ms | §14 ref min / med ms | ref/ours med (min) | ours / ref bytes |
|---|---:|---:|---:|---:|---:|---:|
| 512 synthetic (15 rounds) | 35.43 | 45.47 | **25.23 / 25.82** | 56.59 / 57.18 | **2.214x** (2.242x) | 823,365 / 822,840 (1.00064x) |
| 30MP derived (5 rounds) | 2440.66 | 3657.71 | **1850.59 / 1902.59** | 5457.34 / 5519.99 | **2.901x** (2.949x) | 46,803,066 / 45,931,682 (1.01897x) |
| real gallery (3 rounds) | 2381.26 | 4230.34 | **1838.51 / 2025.67** | 5602.91 / 6334.00 | **3.127x** (3.048x) | 60,606,443 / 59,442,582 (1.01958x) |

- Ours: 512 25.82 ms (-27% vs §13.5 loaded, -43% vs §18 clean), 30MP
  1902.6 ms (-22% / -48%), gallery 2025.7 ms (-15% / -52%; 3-round noise).
  Reference also moved with host load (57.18 vs §18 56.50 ms; 5520 vs 5484
  ms; 6334 vs 5471 ms noisy).  Ratios are now 2.21x / 2.90x / 3.13x faster
  than reference vs 1.79x / 2.41x / 2.48x in §13.5 and 1.24x / 1.50x / 1.29x
  in §18; context bakeopt2 baselines (512 34.15 vs ref 61.28; 30MP 2303 vs
  5706; gallery 2381 vs 5911) are older/loaded and superseded.
- **Outputs byte-identical to §11/§13/§18:** ours 512 823,365 B sha256
  `702c6fad852a3d894761ac0064c0824070bd27f641a6326cd038c28ebb6957e8`;
  30MP 46,803,066 B `ba9ba154be74baaedfc3b27d68d3ce585b16fef890b79378c138317e54bcf4a1`;
  gallery 60,606,443 B
  `f714cde76d33e0b3e22f0053b8a46eede12f1e93bc46ed624c4eda2b7bbb93f3`.  Reference
  822,840 / 45,931,682 / 59,442,582 B (`5db6d1f1...`/`5d128c42...`/`7e62274a...`).
  `bake_cli check` all three: `probe_stage=0`, `bytes` match, `decode_ok=true`,
  decoded checksums 117,868,215 / 11,325,748,577 / 8,678,294,406 unchanged;
  meta max_boost 7704.684 / 2369.471 / 25.089, cap_max 4.926/4.926/4.925.
- Caveat: reference is BestQuality two-pass, preserves SDR base and may use
  multiple threads; ours pinned one core; only existing fixtures/settings
  exercised (`--scale 1`, default multichannel, q90/gm-q90 flags as §13).

## 15. Exact gain-map JPEG parity (branch `bakesize2`, base `4717a8b`, 2026-12-21)

### 15.1 Root causes of the 2% size gap (diagnosed, with real byte evidence)

The gap was not fast-FDCT rounding.  Parsing reference vs our 512 gain-map
JPEGs showed identical SOF0/DQT/DHT/SOS/DRI structure (4:4:4, all DQT ones at
q100, standard Annex K DHTs, no DRI) and two independent encoder defects:

1. **RGB->YCbCr conversion was float JFIF, not libjpeg's 16-bit fixed tables.**
   On the 512 map, comparing decoded scan coefficient streams gave
   54,489/786,432 differing coefficients (6.93%, max |diff| 2): luma 1,000,
   Cb 18,621, Cr 34,868, with Cb/Cr strongly biased +1 (Cb +9,712/-8,901;
   Cr +18,235/-16,525).  Our binary32 chain (`0.299f...` + half-up) vs
   libjpeg `jccolor.c` (`SCALEBITS=16`, `FIX` constants 19595/38470/7471,
   -11059/-21709/32768, 32768/-27439/-5329, luma `+32768`, chroma
   `CBCR_OFFSET+ONE_HALF-1 = 8421375`, i.e. round-half-down bias) differs on
   0.05% of luma and 0.20% of chroma inputs (sampled 2M RGB triples), all
   corrections +1 on chroma.  Verified libjpeg-turbo C and SIMD paths
   (`JSIMD_FORCENONE`/`FORCESSE2`/`FORCEAVX2`) produce byte-identical files.
2. **AC encoder emitted non-minimal trailing ZRL symbols.**  With identical
   coefficients on a 16x16 map crop our scan was 307 B vs libjpeg 304 B;
   token decode showed ours `ZRL(0xF0), ZRL(0xF0), EOB` where libjpeg emits a
   single `EOB`.  `ac_run_terms_bits` looped `while tail >= 16 { emit ZRL }`
   after the last nonzero; libjpeg `jchuff.c` never encodes trailing-zero
   runs.  At larger scale this was the dominant ~4% entropy bloat on smooth
   q100 gain maps (full 30MP map: ours 34,191,443 B vs libjpeg 33,363,867 B,
   +2.48%).
   (The legacy 4:2:0/gray encoders share the same trailing-ZRL policy; they
   were left untouched to preserve existing scalar fixture hashes.)

### 15.2 Implemented changes

- `src/jpegcolorenc.rt`: added new proven-total (`no ensures`) 4:4:4 entry
  point `encode_color_jpeg_exact` using exact libjpeg fixed-point conversion:
  scalar `rgb_to_ycbcr_exact`; 8-lane i32 SIMD `ycbcr8_row_exact_levels`
  (`ri*19595 + gi*38470 + bi*7471 + 32768 >> 16`, chroma with
  `+8421375`, all intermediates fit i32, no guard/fallback); edge-clamped
  `pixel_ycbcr_exact_at`; interior/exact block fill; exact MCU/row scans;
  `ac_run_terms_bits_exact` (trailing zeros -> single EOB, no trailing ZRL)
  via `encode_block_blk32_exact`.  Legacy `encode_color_jpeg`,
  `encode_color_jpeg_420`, `ac_run_terms_bits` and all proved contracts are
  unchanged.
- `src/encasm.rt` / `src/encfinalize.rt`: added unproved `assemble_jpegr_g6`
  and `finalize_encode_g6` using the existing `xmp_secondary_packet_g6`
  (`%g`-6) formatter; proved `assemble_jpegr`/`finalize_encode` untouched.
- `bake/src/main.rt`: multichannel gain-map encode uses
  `encode_color_jpeg_exact`; multichannel finalize uses `finalize_encode_g6`;
  scalar `--multichannel=false` path still uses the legacy encoder/finalize.
- `proofs/Invariants.antt`: termination measures for the two new recursive
  scan functions and loop invariants for the new fill/AC helpers (no
  `SPEC.md`/`SPEC.lock.md`/`specs/*.antt` changes).
- `verify/jpegcolorenc`: added `COLORENC_EXACT` golden checks (q100 4:4:4
  against libjpeg-turbo 2.1.5 bytes): 8x8 866 B `b3f202b7038ee9ce`, 17x13
  1688 B `194ae23c2c567601`, 32x32 4520 B `e0c9b8e6007f1fbc`; all pass.

Encoder byte-identity verified directly: `encode_color_jpeg_exact` ==
libjpeg-turbo (ref vendored `libjpeg.a` and system 2.1.5/PIL) on 8x8/16x16/
32x32/64x64/128x128/256x256/512x512/1024x1024 crops and the full 30MP map
(33,363,867 B both, identical SHA256).

### 15.3 Output sizes / metadata / validity (final)

| pair | before bytes | after bytes | ref bytes | after/ref | delta | secondary ours/ref | gain-map scan delta | XMP delta |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 512 synthetic | 823,365 | **822,854** | 822,840 | 1.000017x | +14 | 548,117 / 548,103 | +8 | +6 |
| 30MP derived | 46,803,066 | **45,931,547** | 45,931,682 | 0.999997x | -135 | 33,364,624 / 33,364,759 | -141 | +6 |
| gallery | 60,606,443 | **59,441,805** | 59,442,582 | 0.999987x | -777 | 49,757,439 / 49,758,216 | -783 | +6 |

Residual deltas are fully accounted for: `XMP +6` is the locked-core
newer-libultrahdr offset spelling `0.015625` (kSdrOffset=1/64 in
`src/genmeta.rt`) vs reference vendored v2.0.2 `1e-07` (3 chars x 2 offsets);
all other numeric XMP attributes now match reference `%g`-6 spelling exactly
(`1.28487`, `12.9115`, `2.30045`, `2.29999`).  `scan -141/-783/+8` is only our
gain-map input pixels vs reference pipeline output (decoded map pixels differ
on 40,723/89,994,528 samples on 30MP = 0.045%, max 6; 4,388/786,432 on 512 =
0.56%, max 4) — the encoder itself is bit-identical to libjpeg.

`bake_cli check` all three: `probe_stage=0`, `decode_ok=true`, checksums
117,841,965 / 11,318,533,659 / 8,677,787,852; meta max_boost
7704.684 / 2369.471 / 25.089, cap_max 4.926 / 4.926 / 4.925.  Reference
rebake of our final 512/30MP/gallery outputs exits 0 (920,030 / 60,936,037 /
71,627,453 B).  Positional auto-detect 512 equals explicit (`cmp` identical).
Multichannel `--scale 4 --base-q 90 --gm-q 90 --target-peak 1600`: 512
293,100 B check max_boost 28.966 cap_max 7.882 checksum 93,541,321; 30MP
12,948,056 B checksum 9,850,336,916; gallery 10,412,282 B checksum
8,260,340,614; all decode_ok.  Scalar path hashes unchanged: 512 `006997c6...`
417,277 B; flags scalar `c3801090...` 203,802 B.

Multichannel hashes: 512
`9a44bd98499a2a387725690bed8f673c2e472e1b49ec2fd93433a27b5056a5b6`;
30MP `95bb8cccc770db753e3c2cd4fc9028fea325b3cd50a69c62a39dc87b50b3996a`;
gallery `d28fe4969e22f0355317733c63bcefa50dfc49364f86ae796f89fc2353179ea2`.
Flags multichannel hashes: 512 `ef217870...`, 30MP `b1264ecc...`, gallery
`2b2fa6ac...`.

### 15.4 Build / verification / benchmarks

- `bazel build //:uhdr //bake:bake_cli //verify/jpegcolorenc:jpegcolorenc_verify`
  green (full proof verdict; only `proofs/Invariants.antt` added helpers).
- `verify/jpegcolorenc` exit 0 (all legacy + `COLORENC_EXACT` checks);
  `verify/purerun` exit 0 (pure/shim byte-exact unchanged); `verify/jpeggrayenc`
  build/run unchanged.
- Pinned core 5 interleaved `bake/bench.py` explicit (host shared load):
  | case | ours min / med ms | ref min / med ms | ref/ours med (min) |
  |---|---:|---:|---:|
  | 512 synthetic, 15 rounds | 26.00 / 27.08 | 57.49 / 58.67 | **2.166x** (2.211x) |
  | 30MP derived, 5 rounds | 1864.41 / 1872.54 | 5444.70 / 5465.73 | **2.919x** (2.920x) |
  | real gallery, 3 rounds | 1976.36 / 2004.86 | 5945.30 / 5984.55 | **2.985x** (3.008x) |

  Still ~2.2-3.0x faster than reference; the exact encoder is slightly simpler
  than the Q20 guard/fallback path.
- Remaining gap is effectively closed: total outputs are within +14 B / -135 B
  / -777 B of reference (<=0.0017%), and the remaining difference is locked-core
  offset spelling plus input-map pixel variance, not JPEG encoding.
  **Correction (§17):** the +6 B XMP delta is not a `%g`-6 spelling issue but a
  metadata value difference (`0.015625` vs reference v2.0.2 `1e-7`); §17
  resolves it bake-locally so multichannel XMP now matches reference byte-for-
  byte and total deltas are only the input-map pixel variance (+8/-141/-783 B).
## 16. Final reproducible bake refresh on master `4717a8b` (branch `benchfinal`, 2026-12-21)

HEAD `4717a8b` (= `origin/master` at run time; includes encfast9 #169,
decfast10 #170, applyfa2 #168 and fastproof15; on top of `ab9b73f`).  No
source/spec/proof/CLI/bench-script changes; this section only records
measurements on the existing `bake_cli` binary (built via repo systemd-run
`bazel build //bake:bake_cli //:uhdr --jobs=1`, full theorem+typing verdict
green in 515.9 s, 314 actions).  Pinned core 5 interleaved `bake/bench.py`
explicit mode: 512 synthetic `bake_fixtures/{hdr_src.jpg,sdr.jpg}` 15 rounds;
30MP `bake_big/{img1_hdr.uhdr.jpg,img1_sdr.jpg}` 5 rounds; gallery
`gallery-20261121-MGT07181-merge.jpg` HDR + `gallery-primary.jpg` SDR 3
rounds; reference binary
`/home/mgt/.hermes/cache/scratch/libultrahdr-bake-ref/target/release/ultrahdr-bake`.
Host is shared with sibling work/tests: load ~14-16 during 512 and ~16-22
during 30MP/gallery (decayed from ~16), so absolute ms move with
load/frequency; interleaved min/median and ref/ours ratios are the stable
comparison.  Raw logs `/home/mgt/.hermes/cache/scratch/benchfinal/bake_{512,30mp,gallery}.txt`;
outputs `benchfinal/bake_out_{512,30mp,gallery}/{ours,ref}.jpg`.

| Case | §14 ours med ms | §16 ours min / med ms | §16 ref min / med ms | ref/ours med (min) | ours / ref bytes | change vs §14 ours / ref |
|---|---:|---:|---:|---:|---:|---:|
| 512 synthetic (15 rounds) | 25.82 | **27.66 / 29.04** | 61.55 / 63.28 | **2.179x** (2.225x) | 823,365 / 822,840 (1.00064x) | +12.5% / +10.7% |
| 30MP derived (5 rounds) | 1902.59 | **2075.39 / 2321.14** | 5891.45 / 6468.19 | **2.787x** (2.839x) | 46,803,066 / 45,931,682 (1.01897x) | +22.0% / +17.2% |
| real gallery (3 rounds) | 2025.67 | **1904.73 / 1984.29** | 5798.58 / 5877.64 | **2.962x** (3.044x) | 60,606,443 / 59,442,582 (1.01958x) | -2.0% / -7.2% |

- Ratios are 2.18x / 2.79x / 2.96x (min 2.23x / 2.84x / 3.04x), versus
  2.21x / 2.90x / 3.13x in §14 and 1.24x / 1.50x / 1.29x in §18; absolute
  times for both binaries moved with host load in the same direction, so the
  ratio remains ~2.2-3.0x faster than the reference.
- **Outputs byte-identical to §11/§13/§14:** ours 512 823,365 B sha256
  `702c6fad852a3d894761ac0064c0824070bd27f641a6326cd038c28ebb6957e8`;
  30MP 46,803,066 B
  `ba9ba154be74baaedfc3b27d68d3ce585b16fef890b79378c138317e54bcf4a1`;
  gallery 60,606,443 B
  `f714cde76d33e0b3e22f0053b8a46eede12f1e93bc46ed624c4eda2b7bbb93f3`.  Reference
  822,840 / 45,931,682 / 59,442,582 B (`5db6d1f1...`/`5d128c42...`/`7e62274a...`).
  `bake_cli check` all three: `probe_stage=0`, `bytes` match, `decode_ok=true`,
  decoded checksums 117,868,215 / 11,325,748,577 / 8,678,294,406 unchanged;
  meta max_boost 7704.684 / 2369.471 / 25.089, cap_max 4.926/4.926/4.925.
- Caveat: reference is BestQuality two-pass, preserves SDR base and may use
  multiple threads; ours pinned one core; only existing fixtures/settings
  exercised (`--scale 1`, default multichannel, q90/gm-q90 flags as §13).

## 17. Reference v2.0.2 offset metadata parity (branch `bakexmp`, base `01831f4`, 2026-12-21)

### 17.1 Diagnosis: semantic value difference, not XMP spelling

The +6 B residual in §15 was **not** a `%g`-6 formatting issue: the reference
binary (`libultrahdr-rs` vendored libultrahdr v2.0.2, `lib/include/ultrahdr/
gainmapmath.h`) defines `kSdrOffset = kHdrOffset = 1e-7f`, so its secondary XMP
writes `hdrgm:OffsetSDR="1e-07"` / `OffsetHDR="1e-07"` via `%g`-6 (5 chars
each).  The locked core `src/genmeta.rt` `meta_two_pass_from_extremes` follows
the locked newer libultrahdr e9d95e2 spec (`specs/GenMeta.antt` `gmkSdrOffsetF =
gmkHdrOffsetF = 0.015625 = 1/64`; `notes/api-pipeline.md` §5.1), so it emitted
`0.015625` (8 chars each): +3 chars x 2 offsets = +6 B.  This is a metadata
**value** difference; printing `1e-07` while keeping internal metadata
`0.015625` would make XMP and ISO metadata disagree, so that spoof was rejected.

### 17.2 Bake-local resolution (locked core untouched)

- `bake/src/main.rt`: added `kRefOffsetF: f32 = 1e-7` and `with_ref_offsets`,
  applied only in the default multichannel `prepare_two_pass_multi_f` path
  immediately after `meta_two_pass_from_extremes`.  This mirrors the reference
  v2.0.2 metadata offsets and makes them consistent with the already bake-local
  v2.0.2 `compute_gain_fast` offsets (`1e-7`).  XMP and ISO fractions now
  genuinely serialize `1e-7`; `validate_meta_real`/`real_to_frac`/g6/finalize
  paths unchanged.
- No locked files changed: `SPEC.md`, `SPEC.lock.md`, `specs/*`, `proofs/*`,
  `src/genmeta.rt`, `src/xmpwrite.rt`, `src/encasm.rt`, `src/encfinalize.rt`
  untouched.  The core `meta_two_pass_from_extremes` contract remains 1/64;
  bake is the out-of-scope benchmark CLI (SPEC §0.2) that mirrors v2.0.2.
- Scalar `--multichannel=false` path uses one-pass metadata offsets 0 and is
  unchanged (`006997c6...`, 417,277 B; flags scalar `c3801090...`, 203,802 B).
- Old-vs-new bakesize2 byte audit: only metadata bytes change.  In the primary
  stream only the XMP `Item:Length` digits and MPF secondary-size/offset fields
  differ; in the secondary JPEG only the XMP offset attributes, the ISO APP2
  offset-fraction bytes, and the dependent segment length differ; the secondary
  SOS+entropy tail is byte-identical between old and new (`==` verified for all
  three pairs).

### 17.3 Final sizes / XMP / ISO / validity

| pair | §15 bytes | final bytes | ref bytes | final/ref | delta | secondary ours/ref | gain-map delta | XMP delta |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 512 synthetic | 822,854 | **822,848** | 822,840 | 1.0000097x | +8 | 548,111 / 548,103 | +8 | **0** |
| 30MP derived | 45,931,547 | **45,931,541** | 45,931,682 | 0.9999969x | -141 | 33,364,618 / 33,364,759 | -141 | **0** |
| gallery | 59,441,805 | **59,441,799** | 59,442,582 | 0.9999868x | -783 | 49,757,433 / 49,758,216 | -783 | **0** |

- Secondary gain-map XMP packet is **byte-identical to reference** (`==`
  verified) on all three pairs, including `GainMapMin/Max`, `Gamma`,
  `OffsetSDR="1e-07"`, `OffsetHDR="1e-07"`, `HDRCapacityMin/Max`,
  `Version="1.0"` and `BaseRenditionIsHDR="False"`; all parsed hdrgm attributes
  equal reference.  Primary XMP differs only in `Item:Length` decimal (same
  digit width; follows the gain-map secondary size, which differs by input-map
  pixel variance).  Secondary ISO APP2 metadata now matches reference
  byte-for-byte on 30MP/gallery; on 512 the offset fractions now match
  reference, leaving the pre-existing 8-byte `GainMapMin/Max` rationalization
  difference from underlying boost floats (max_boost 7704.684 vs ref 7704.689).
- `bake_cli check` all three: `probe_stage=0`, `decode_ok=true`, bytes match,
  checksums now 114,913,664 / 10,910,292,907 / 8,662,596,318 (reference outputs
  check: 114,913,538 / 10,910,326,950 / 8,662,596,780; difference is decoded
  gain-map pixel variance), meta max_boost 7704.684 / 2369.471 / 25.089,
  cap_max 4.926 / 4.926 / 4.925.  Reference rebake of our final outputs exits 0
  (832,382 / 54,553,853 / 59,856,626 B).  Positional auto-detect 512 equals
  explicit (`cmp` identical).
- Final multichannel hashes: 512
  `a95610de0f1c20247c5089237524e9454f158049313e3ff80fb1e60d0116e8d2`;
  30MP `d43977c417d41f2fad455d64fbdbaf5c5cb65c251bf4c058f4c6c6c996d3cf2f`;
  gallery `cdfc73b23efd6f73eff0896d175859ee64322b7da7cf2673d2bec337fc4b3d73`.
  Flags multichannel `--scale 4 --base-q 90 --gm-q 90 --target-peak 1600`:
  512 293,094 B `e46d4870...` checksum 92,422,872; 30MP 12,948,050 B
  `d03bab4f...` checksum 9,633,360,344; gallery 10,412,276 B `ffcdb89e...`
  checksum 8,252,002,376; all `decode_ok=true` (each 6 B smaller than §15 from
  the same XMP offset fix).
- Build `bazel build //bake:bake_cli //:uhdr --jobs=1` (systemd-run scope, full
  verdict) green; no proof/spec changes.

## 18. Bake refresh on master `01831f4` with new bakesize2 outputs (branch `benchlast`, 2026-12-21)

HEAD `01831f4` (= `origin/master` at run time; includes `d571973` bakesize2
exact encoder/new bake outputs, `ecef6e8` planar4 and wideproof/Q20 proofs,
on top of `4717a8b`).  No source/spec/proof/CLI/bench-script changes; only
measurements and docs.  Built via the repo systemd-run `b-benchlast`
convention (`//:uhdr`, bench targets, `//bake:bake_cli`,
`//verify/purerun:purerun_verify`; full command in perf-plan §24): green, full
theorem+typing verdict passed with no new axioms; final validation build
177.2 s, 309 action-cache hits + 4 executed.  Pinned core 5 interleaved
`bake/bench.py` explicit mode with the existing fixtures: 512 synthetic
`bake_fixtures/{hdr_src.jpg,sdr.jpg}` 15 rounds; 30MP derived
`bake_big/{img1_hdr.uhdr.jpg,img1_sdr.jpg}` 5 rounds; real gallery
`gallery-20261121-MGT07181-merge.jpg` HDR + `gallery-primary.jpg` SDR 3
rounds; reference binary
`/home/mgt/.hermes/cache/scratch/libultrahdr-rs-bake-ref/target/release/ultrahdr-bake`.
Host is shared with sibling proof builds; observed load fell from ~9.6
during 512 to ~4.6 during 30MP/gallery, so absolute ms fell relative to
§15/§16 and interleaved min/median plus ref/ours ratios are the stable
result.  Raw logs `/home/mgt/.hermes/cache/scratch/benchmaster01831/bake_{512,30mp,gallery}.txt`;
outputs `benchmaster01831/bake_out_{512,30mp,gallery}/{ours,ref}.jpg`.

| Case | §15 ours / ref med ms | §16 ours / ref med ms | §18 ours min / med ms | §18 ref min / med ms | ref/ours med (min) | §18 ours / ref bytes | ours/ref |
|---|---:|---:|---:|---:|---:|---:|---:|
| 512 synthetic (15 rounds) | 27.08 / 58.67 | 29.04 / 63.28 | **24.82 / 25.23** | 55.96 / 56.35 | **2.233x** (2.255x) | 822,854 / 822,840 (+14 B) | 1.000017x |
| 30MP derived (5 rounds) | 1872.54 / 5465.73 | 2321.14 / 6468.19 | **1850.87 / 1852.83** | 5434.86 / 5438.38 | **2.935x** (2.936x) | 45,931,547 / 45,931,682 (-135 B) | 0.999997x |
| real gallery (3 rounds) | 2004.86 / 5984.55 | 1984.29 / 5877.64 | **1759.28 / 1763.50** | 5427.61 / 5429.33 | **3.079x** (3.085x) | 59,441,805 / 59,442,582 (-777 B) | 0.999987x |

- **Outputs match bakesize2 §15.3 exactly (pre-bakexmp offsets; bakexmp §17 later shrinks each by 6 B to 822,848 / 45,931,541 / 59,441,799; timings unchanged):** ours 512 822,854 B sha256
  `9a44bd98499a2a387725690bed8f673c2e472e1b49ec2fd93433a27b5056a5b6`;
  30MP 45,931,547 B
  `95bb8cccc770db753e3c2cd4fc9028fea825b3cd50a69c62a39dc87b50b3996a`;
  gallery 59,441,805 B
  `d28fe4969e22f0355317733c63bcefa50dfc49364f86ae796f89fc2353179ea2`;
  reference 822,840 / 45,931,682 / 59,442,582 B (`5db6d1f1...`/
  `5d128c42...`/`7e62274a...`).  `bake_cli check` on all three new outputs:
  `probe_stage=0`, bytes match, `decode_ok=true`, checksums 117,841,965 /
  11,318,533,659 / 8,677,787,852; meta max_boost 7704.684 / 2369.471 /
  25.089, cap_max 4.926 / 4.926 / 4.925.  (These supersede the old §16
  823,365 / 46,803,066 / 60,606,443 B outputs whose shas changed.)
- **Speed:** 2.23x / 2.94x / 3.08x faster than reference (min 2.26x / 2.94x
  / 3.09x).  Versus §15 bakesize2 measurements (4717a8b): ours med
  27.08 -> 25.23 (-6.8%) / 1872.54 -> 1852.83 (-1.1%) / 2004.86 -> 1763.50
  (-12.0%); ref 58.67 -> 56.35 / 5465.73 -> 5438.38 / 5984.55 -> 5429.33
  (-4.0% / -0.5% / -9.3%); ratios 2.166x / 2.919x / 2.985x -> 2.233x /
  2.935x / 3.079x.  Versus loaded §16: ours med -13.1% / -20.2% / -11.1%,
  ref -11.0% / -15.9% / -7.6%; ratios were 2.179x / 2.787x / 2.962x, so the
  speed advantage remains ~2.2-3.1x while absolute times moved with host
  load.  The exact encoder remains slightly simpler than the Q20
  guard/fallback path; total-output gap to reference is now +14 B / -135 B /
  -777 B (<=0.0017%), unchanged from §15.3.
- Caveat: reference is BestQuality two-pass, preserves SDR base and may use
  multiple threads while ours is pinned one core; only existing
  fixtures/settings exercised (`--scale 1`, default multichannel, q90/gm-q90
  flags as §13).

## 19. ISO 512 metadata fraction parity via exact-extreme log2 (branch `bake512iso`, base `b9491ac`, 2026-12-21)

### 19.1 Diagnosis: `log2_fast` 1-ulp rounding at the tracked extrema, not fraction serialisation

Compared the actual 512 output (`bake_fixtures/_cur512.jpg`, §17 `a95610de...`,
822,848 B) against reference (`bake_fixtures/ref_now_512.jpg` `5db6d1f1...`,
822,840 B).  The secondary ISO APP2 payload is 91 bytes = 28-byte ISO namespace
+ 61-byte layout-A body (5-byte header, 16-byte headroom, 40-byte single
channel record).  The 8 differing bytes are only the channel min/max fraction
pairs (body offsets 21..36):

| field | §17 ours | §17 reference |
|---|---|---|
| `min_n/min_d` | `1347285/1048576` = `0x3fa476a8` = 1.2848711013793945 | `10778281/8388608` = `0x3fa476a9` = 1.284871220588684 |
| `max_n/max_d` | `6769355/524288` = `0x414e9596` = 12.911520004272461 | `13538711/1048576` = `0x414e9597` = 12.911520957946777 |

Each rational equals an exact f32 value (dyadic denominator 2^20 / 2^19/2^23)
and the two values are adjacent f32 ULPs; this is **not** continued-fraction
rounding or denominator choice (`real_to_frac`/`metafrac.rt` already produces
the exact f32 rational for both).  `exp2_f32` and `log2_f32` round-trip those
log2 values identically on both sides, giving baseline metadata
`max_content_boost = 0x45f0c578 = 7704.6836` vs reference
`0x45f0c583 = 7704.6890` (bake_cli check `7704.684` vs `7704.689`), and min
`0x401bf14d = 2.4366028` vs `0x401bf14e = 2.4366031`.

Root cause: the bake-local `compute_gain_fast` uses `log2_fast`, a 1024-segment
linear table whose error reaches ~1 ulp (`9.54e-7`); the reference v2.0.2
`computeGain` calls libm `log2` (`gainmapmath.cpp:774`).  At the extrema pixel
ratios, the table rounded the min and max log2 values one f32 ULP low.  The
metafrac/genmeta/encfinalize serialisation path and the §17 `1e-7` offset fix
were correct; the remaining difference was these input extrema.

### 19.2 Bake-local resolution (locked core/spec untouched)

- `bake/src/main.rt`: in the `prepare_two_pass_multi_f` non-identical-gamut
  `s == 1` branch (the branch used by 512 and 30MP), track the input ratio
  alongside each channel min/max with the same SIMD/scalar select masks
  (`compute_gain_ratio8` / `compute_gain_ratio_fast`; dark-pixel clamp carries
  a `-1.0` sentinel and `exact_extreme_gain` returns `2.3`).  After the scan,
  reevaluate exact libm `ratio.log2()` at only the six per-channel extreme
  ratios to feed `meta_two_pass_from_extremes`; all per-pixel `gains` and the
  calibration `cmin/cmax` used for affine gain-map bytes remain unchanged.
- The identity-gamut lookup branch and the `s > 1` scalar branch keep the
  previous metadata path (`meta_exact` false), preserving their byte hashes.
- No locked files changed: `SPEC.md`, `SPEC.lock.md`, `specs/*`, `proofs/*`,
  `src/genmeta.rt`, `src/metafrac.rt`, `src/encfinalize.rt`, `src/meta*.rt`
  untouched.

### 19.3 Results / verification

| pair | §17 bytes | final bytes | ref bytes | delta | secondary ours/ref | ISO APP2 | XMP delta |
|---|---:|---:|---:|---:|---:|---|---:|
| 512 synthetic | 822,848 | **822,848** | 822,840 | +8 | 548,111 / 548,103 | **byte-identical** | **0** |
| 30MP derived | 45,931,541 | **45,931,541** | 45,931,682 | -141 | 33,364,618 / 33,364,759 | **byte-identical** | **0** |
| gallery | 59,441,799 | **59,441,799** | 59,442,582 | -783 | 49,757,433 / 49,758,216 | **byte-identical** | **0** |

- 512 vs §17: only the 8 ISO APP2 fraction bytes change; all other bytes are
  identical.  512 secondary XMP and ISO APP2 are now byte-identical to
  reference; primary XMP differs only in `Item:Length="548111"` vs
  `"548103"` (same width, 2 chars) because the secondary scan is still 8 B
  larger.  New 512 hash
  `5cffbea6e3c3bc38cf1b689e5e088e2dd8b5876622fbf507390c05bc6b438e80`.
- 30MP and gallery output hashes are **unchanged** from §17:
  `d43977c417d41f2fad455d64fbdbaf5c5cb65c251bf4c058f4c6c6c996d3cf2f`
  / `cdfc73b23efd6f73eff0896d175859ee64322b7da7cf2673d2bec337fc4b3d73`.
  Flags outputs (`--scale 4 --base-q 90 --gm-q 90 --target-peak 1600`) also
  unchanged (`e46d4870...` 293,094 B / `d03bab4f...` 12,948,050 B /
  `ffcdb89e...` 10,412,276 B; all check `decode_ok=true`).
- `bake_cli check` all three: `probe_stage=0`, bytes match, `decode_ok=true`;
  checksums 114,913,664 / 10,910,292,907 / 8,662,596,318 unchanged; 512
  `meta max_boost=7704.689` now matches reference (was 7704.684), cap_max
  4.926; 30MP/gallery 2369.471 / 25.089 unchanged.  Reference rebake of the
  final outputs exits 0 (832,382 / 54,553,853 / 59,856,626 B); positional
  auto-detect 512 equals explicit (`cmp` identical).
- Remaining +8 B total delta on 512 is the pre-existing entropy-coded gain-map
  scan variance (secondary 548,111 vs 548,103; decoded map pixels differ on
  4,388/786,432 samples, max 4) — metadata payload lengths are equal, so the
  fraction fix cannot change it.  An exact-log2-all probe changed the 512
  output to 822,851 B (+3 vs baseline), confirming the scan size is driven by
  pixel-path variance, not the log2 table; closing exact 822,840 would require
  changing gain-map pixels (and would alter the 30MP/gallery outputs), so it
  is left as the documented blocker while ISO/XMP parity is closed.
- Speed: 512 interleaved A/B old §17 binary vs new on core 5: old 24.81/24.99
  ms min/med, new 25.03/25.29 ms (+1.2% med); reference/new 56.19/56.51 vs
  25.10/25.38 = 2.23x med (2.24x min).  30MP/gallery new int. `bake/bench.py`:
  1896.71 vs 5587.96 ms (2.95x) and 1790.37 vs 5460.84 ms (3.05x), same
  ~2.2-3.0x range within host load.
- Build: `bazel build //:uhdr //bake:bake_cli --jobs=1` (systemd-run scope)
  green, 252.5 s, full theorem+typing verdict; no proof/spec changes.

## 20. Exact gain-map pixel parity via binary64 PQ grids and log2 (branch `bake512variance`, base `bd740ee`, 2026-12-21)

### 20.1 Diagnosis: two bake-local float-precision mismatches, not JPEG entropy

Byte-level comparison of the §19 512 output (822,848 B,
`5cffbea6e3c3bc38cf1b689e5e088e2dd8b5876622fbf507390c05bc6b438e80`) against
reference (`5db6d1f134446b0b508323dde960ff416597903ab19fcf9cb7fb7a1fa16d1a93`,
822,840 B) showed the +8 B was gain-map pixel variance, not encoder or metadata:
secondary JPEG 548,111 vs 548,103; entropy 546,733 vs 546,725; coded bits
4,369,356 vs 4,369,106 (+250 bits; byte stuffing accounts for the rest of the
packed byte delta).  DCT coefficient diffs were 1,742 across the 3 components
(all ±1): Y 600, Cb 504, Cr 638.  Decoded RGB map differed on 4,388/786,432
samples (max 4) across 2,126 pixels.

Intermediate comparison against reference libultrahdr v2.0.2 isolated two
float-precision mismatches in the bake-local mirror:

1. **HDR render PQ LUT grids used f32 `powf`, reference uses binary64 `pow`.**
   Our SDR YCbCr planes (Y/Cb/Cr) and HDR-primary YCbCr raw decode are
   bit-identical to reference `JpegDecoderHelper` (`DECODE_TO_YCBCR_CS`,
   JDCT_ISLOW) on `sdr.jpg` and `hdr_src.jpg` primary, and `srgbInvOetfLUT`
   (1,024 entries) is bit-identical.  But `build_pq_oetf_grid` used the locked
   core f32 `pq_oetf` chain, whereas C++ `pqOetf(float)` calls unqualified
   `pow(...)`: its float operands promote to double, so the inner pow, rational
   arithmetic and outer pow all run in binary64 before the cast to float.
   65,016/65,536 table entries differed (max abs 1.36e-5, ~228 ulp), causing
   834/786,432 decoded 10-bit PQ codes in `render_hdr_pq_gamma_f32` to differ
   ±1 (R 238, G 336, B 260).  `pqInvOetfLUT` f32 chain likewise differed on
   4/4,096 entries (indices 16, 2251, 2336, 2892); C++ also computes each pow
   in binary64 and casts back to float.
2. **`computeGain` log2 used the f32 1024-segment table, reference promotes
   to double.**  C++ `log2(float)` promotes to double and casts the result
   back to float; bake used `log2_fast` per pixel (and f32 `r.log2()` at
   extrema).  After fixing both PQ grids, 512 shrank to 822,843 (+3 B, sha
   `aaf90aa17a2df77a0cab575803f7b5fe4fa39a162c9949d9b0e5439a1afd1964`):
   secondary 548,106 vs 548,103; entropy 546,728 vs 546,725; bits 4,369,094 vs
   4,369,106; Y coefficients now identical, with only 32 ±1 diffs (Cb 20,
   Cr 12) in two 8×8 blocks (indices 4041/4073, last row y=504..511, x=72..79
   and x=328..335; decoded map 74 samples/46 pixels).  Those were gain-log2
   ulp differences flipping affine bytes near rounding thresholds.

### 20.2 Bake-local resolution (locked core/spec untouched)

- `bake/src/main.rt`: added `pq_oetf_ref_f64` / `build_pq_oetf_grid_ref`
  (binary64 inner pow → double rational → double outer pow → float) and
  `pq_inv_oetf_ref_f64` / `build_pq_inv_grid_ref` (binary64 pow cast to float
  around the f32 max/sub/mul/div), used for the multichannel grids.
- Added `log2_ref_exact(x) = (x as f64).log2() as f32` and used it in
  `compute_gain_fast`, `compute_gain_ratio_fast`, `compute_gain_ratio8`,
  `compute_gain8` and `exact_extreme_gain`.
- No locked files changed: `SPEC.md`, `SPEC.lock.md`, `specs/*`, `proofs/*`,
  `src/transfer.rt`, `src/genmeta.rt`, `src/encfinalize.rt` untouched; only
  the unproved `//bake:bake_cli` source was modified.  Scalar
  `--multichannel=false` path unchanged.

### 20.3 Results / verification

| pair | §19 bytes | final bytes | ref bytes | delta | final sha256 |
|---|---:|---:|---:|---:|---|
| 512 synthetic | 822,848 | **822,840** | 822,840 | **0** | `5db6d1f1...` |
| 30MP derived | 45,931,541 | **45,931,682** | 45,931,682 | **0** | `5d128c42...` |
| real gallery | 59,441,799 | **59,442,582** | 59,442,582 | **0** | `7e62274a...` |

- All three outputs are **byte-identical** to the reference outputs (`cmp`
  verified; full SHA256 matches `5db6d1f134446b0b508323dde960ff416597903ab19fcf9cb7fb7a1fa16d1a93`,
  `5d128c42cd5bf80f830c0dcf685c389a647738f7fec83c51672f95ce1aded162`,
  `7e62274a6bde835f4ec0553c105c2b5130351ee8e4a52834c45a3f7082a7a5ce`).
  Primary/secondary/XMP/ISO and entropy-coded scans all match reference.
- `bake_cli check` all three: `probe_stage=0`, bytes match, `decode_ok=true`;
  checksums 114,913,538 / 10,910,326,950 / 8,662,596,780 (now exactly the
  reference output checksums from §17); meta max_boost 7704.689 / 2369.471 /
  25.089, cap_max 4.926 / 4.926 / 4.925.
- Flags outputs (`--scale 4 --base-q 90 --gm-q 90 --target-peak 1600`) also
  now match reference byte-for-byte: 512 293,093 B
  `5f6abfdabf410364d42527e9f1f9e2b2637a14bc7ccac3608a09cdac7f4baa81`;
  30MP 12,948,055 B
  `32b54463a158d1c70a7bcfb21e70dbe1ae448aee201101e0d809c48e5e279f23`;
  gallery 10,412,266 B
  `1b7f02c2989d1795ba8fcb79ba65a2540a56fecf370ae246e59b06cf47d87aba`
  (all equal reference sizes/hashes; supersede §19's 293,094 / 12,948,050 /
  10,412,276 B flags outputs).
- Scalar path hashes unchanged: 512 417,277 B
  `006997c6c6ad8c54d64628b5029dede780b7b532d82e902e89ee7d2167cbd6e3`;
  flags scalar 203,802 B
  `c3801090d9895997c5eb24a9621a5fa709075e8810551d8d273d4a5143322f7d`.
- Positional auto-detect 512 equals explicit (`cmp` identical); reference
  rebake of our final outputs exits 0 (832,374 / 54,554,336 / 59,858,115 B).
- Build: `bazel build //:uhdr //bake:bake_cli --jobs=1` (systemd-run scope)
  green, full theorem+typing verdict; no proof/spec changes.
- Speed, pinned core 5 interleaved `bake/bench.py` explicit (host shared with
  sibling proof builds): 512 15 rounds ours min/med **26.16 / 26.68** ms vs
  ref 56.34 / 56.60 ms = **2.121x** med (2.154x min); 30MP 5 rounds
  **1983.27 / 1991.83** vs 5438.51 / 5455.04 = **2.739x** (2.742x); gallery
  3 rounds **1760.26 / 1768.81** vs 5421.41 / 5433.45 = **3.072x** (3.080x).
  Versus §19 ours med 25.29 / 1896.71 / 1790.37 ms: +5.5% / +5.0% / -1.2% from
  exact binary64 log2 per pixel; remains 2.1-3.1x faster than reference.
