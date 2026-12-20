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
  - `motion`: recognised, deliberately returns error 1 (not implemented; documented stretch).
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
`sdr-merge.jpg` tested; `motion` exits 1; invalid target peak exits 2.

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
- `motion` subcommand is unimplemented (documented stretch).
- `--base-q/--gm-q/--scale` map to the pure codecs; `--scale` supports 1..128
  and must not exceed image dimensions; `--target-peak` enforces same
  `[203, 10000]` nits setter range as libultrahdr.
- Reference binary defaults (built with default features) produce RGB gain map
  and vice versa; size comparisons are not byte-for-byte quality equivalents.
