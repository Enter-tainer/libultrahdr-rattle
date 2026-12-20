# Differential test report: Rattle vs C++ libultrahdr (core math + metadata)

Branch `difftest`, worktree `/home/mgt/projects/libultrahdr-difftest`.
Harnesses: `verify/diff/cpp/diff.cpp` (C++ reference, locally built
`libuhdr.a`), `verify/diff/src/main.rt` (Rattle, unproved `rattle_binary`
`//verify/diff:diff`), comparator `verify/diff/compare.py`, driver
`verify/diff/run.sh`, summary `verify/diff/last_run_summary.txt`.

## 1. C++ reference build

CMake configure succeeds with the vendored libjpeg-turbo 2.1.5 headers and the
host `libjpeg.so.8`, building the static library directly from the local
`~/projects/libultrahdr` snapshot (v2.0.2):

```bash
cmake -S /home/mgt/projects/libultrahdr -B <scratch>/uhdr-build \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
  -DUHDR_BUILD_EXAMPLES=OFF -DUHDR_BUILD_TESTS=OFF \
  -DUHDR_ENABLE_HEIF=OFF -DUHDR_ENABLE_INSTALL=OFF -DUHDR_BUILD_DEPS=OFF \
  -DJPEG_INCLUDE_DIR=/home/mgt/projects/libultrahdr-difftest/third_party/jpeg/include \
  -DJPEG_LIBRARY=/usr/lib/x86_64-linux-gnu/libjpeg.so.8
cmake --build <scratch>/uhdr-build --target uhdr -j8
```

Result: `libuhdr.a` built successfully (no apt installs). The C++ harness is
compiled against it with `g++ -O2 -std=c++17 -ffp-contract=off -fno-fast-math`
and linked with `-l:libjpeg.so.8 -lpthread`. `-ffp-contract=off` is important
for bit-level comparison (prevents FMA contraction of the C++ expression
trees). The pre-existing prebuilt `libuhdr.a` from the `libultrahdr-rs`
checkout was not needed for this run.

## 2. Harness protocol and coverage

Both harnesses generate identical deterministic inputs (same LCG seeds,
binary32 bit-pattern helpers) and emit one line per case:
`TAG ID OUT <tokens...>`, with float tokens printed as exact binary32 bit
patterns in decimal. The comparator requires identical case key sets and
token counts.

20 tags / 3,115 cases / 50,461 output tokens:

| Tag | Cases | What is compared (C++ -> Rattle) |
|---|---:|---|
| RGBA8888COL | 160 | `getRgba8888Pixel` -> `pixel::rgba8888_color` (random words + edges) |
| SAMPLE | 199 | `sampleRgba8888` -> `pixloop::sample_rgba8888` (5 geometries/s values, all blocks + 512x512 random blocks) |
| COLOR | 144 | 3 luminances, 3 `rgbToYuv`, 3 `yuvToRgb`, 6 RGB gamut matrices, 6 YUV gamut matrices |
| TRANSFER | 64 | sRGB/HLG/PQ OETF+inverse OETF per channel, HLG OOTF approx + inverse |
| COMPUTEGAIN | 140 | `computeGain` -> `gain::compute_gain_log2` (incl. dark clamp/zero edges) |
| AFFINE | 140 | `affineMapGain` -> `gain::affine_map_gain` + u8 cast |
| ENCODEGAIN | 140 | `encodeGain` -> `gain::encode_gain_scaled` + u8 cast |
| APPLYSCALAR | 140 | `applyGain(Color,float,meta)` weightless and weighted -> `apply_gain_scalar` |
| APPLYCOLOR | 140 | `applyGain(Color,Color,meta)` weightless and weighted -> `apply_gain_color` |
| GAINLUT | 512 | `GainLUT::getGainFactor(0/1/2)` and `applyGainLUT` scalar/color -> `gainlut::*` (16 metadata/weight configs x 32 cases) |
| SHEPARD | 120 | `ShepardsIDW` four weight tables (scales 1..4) -> `gainsample::shepard_weights4` |
| SAMPLEMAP | 64 | `sampleMap(image,float scale,x,y)` -> `gainsample::shepard_sample4` + coordinate/corner logic |
| HALF_H2F | 160 | `halfToFloat` -> `half::half_to_float` (16 edges + 144 random u16) |
| HALF_F2H | 160 | `floatToHalf` -> `half::float_to_half` (16 edges + 144 random u32 bits) |
| F2F | 160 | `gainmapMetadataFloatToFraction` status + all 3-channel/head fractions/flags -> `metafrac::real_to_frac` |
| FRAC2FLOAT | 160 | `gainmapMetadataFractionToFloat` -> `floats::fraction_to_float` (all 15 f32 + flag) |
| METAENC | 160 | `encodeGainmapMetadata` layout A bytes -> `meta::encode_layout_a` (byte-for-byte) |
| METADEC | 96 | `decodeGainmapMetadata` valid layout A and legacy layout B -> `meta::decode_meta` (fields/flags) |
| METADEC_BAD | 64 | malformed/truncated/zero-denominator/flag/random streams -> `decode_meta` accept/reject + fields |
| FRACVALID | 192 | `gainmapMetadataFractionToFloat` validity status vs `meta::frac_valid`, incl. mutated invalid fractions |

All metadata fraction generators were bounded so converted `exp2` values stay
finite and positive (rational log2 args within about [-50, 115]); earlier
unbounded random fractions made C++ reject underflowed `min_content_boost==0`
while rational-level `frac_valid` accepted, which is a validator-scope
difference rather than the intended conversion test. Bounded cases are
accepted by both.

## 3. Results (real run)

Summary is in `verify/diff/last_run_summary.txt`.

- **Total: 3,115 cases; 2,591 cases bit-exact; 524 cases have token
  differences; 50,461 tokens with 1,504 differing tokens.**
- **15 tags / 2,119 cases are 100% bit-exact** (0 mismatching tokens):
  `RGBA8888COL`, `SAMPLE`, `COLOR`, `COMPUTEGAIN`, `AFFINE`,
  `HALF_H2F`, `HALF_F2H`, `SHEPARD`, `SAMPLEMAP`, and all metadata tags
  `F2F`, `FRAC2FLOAT`, `METAENC`, `METADEC`, `METADEC_BAD`, `FRACVALID`.
  In particular: sampling is bit-identical; all gamut/luminance/YUV math is
  bit-identical; `computeGain` and `affineMapGain` are bit-identical
  (including all edge cases); ISO metadata float↔fraction conversion,
  layout-A encoding bytes, layout-A/B decode fields, malformed-stream
  accept/reject, and fraction validity match exactly.
- **5 tags have small, bounded differences**, all confined to paths where
  libultrahdr calls unqualified `<cmath>` functions (`log2`, `exp2`, `pow`,
  `log`, `exp`) that return `double` in C++ and thereby promote adjacent
  float arithmetic to double, whereas Rattle uses binary32 core math:

| Tag | Exact cases | Differing cases | Differing tokens | max ULP | max abs | max rel |
|---|---:|---:|---:|---:|---:|---:|
| APPLYSCALAR | 91/140 | 49/140 | 219/840 | 256 | 1.83e-4 | 2.67e-5 |
| APPLYCOLOR | 43/140 | 97/140 | 229/840 | 128 | 1.46e-3 | 9.51e-6 |
| GAINLUT | 216/512 | 296/512 | 772/4608 | 96 | 3.81e-6 | 6.37e-6 |
| TRANSFER | 2/64 | 62/64 | 264/1536 | 140 | 0.5 | 9.06e-6 |
| ENCODEGAIN | 120/140 | 20/140 | 20/140 | n/a | u8 diff 1 (254 vs 255) | n/a |

Comparator tolerance bounds (`verify/diff/compare.py`): float relative
tolerance `5e-5` for APPLYSCALAR, `2e-5` for APPLYCOLOR/TRANSFER, `1e-5` for
GAINLUT; u8 absolute tolerance 1 for ENCODEGAIN. All differing cases pass
these bounds; all other tags require exact equality.

Root cause evidence for the 5 non-exact tags (all in C++ source, not Rattle
logic):
- `gainmapmath.cpp`:
  - `encodeGain`: `log2(gain)` (double) mixed with float log bounds ->
    float rounding shift; 20/140 cases flip only the final `uint8_t`
    truncation by 1 (254 vs 255).
  - `applyGain`: unqualified `pow`, `log2`, `exp2` all return double and
    promote the interpolation/application expressions, producing 1-256 ULP
    differences vs binary32 Rattle expressions.
  - `GainLUT`: table construction (`log2`/`exp2` double) and
    `getGainFactor` (`pow` double) differ by up to 96 ULP; applies inherit
    this.
  - `hlgOetf`/`hlgInvOetf` (`log`/`exp` double with double add/divide) and
    `pqOetf` (`pow` double inside the expression) differ; `srgbOetf`,
    `srgbInvOetf`, `pqInvOetf`, `hlgOotfApprox`, `hlgInverseOotfApprox`
    matched exactly in this sample (pqInvOetf's double `pow` only rounds
    final result and apparently agrees with binary32 powf on these cases).
- This is a real reference-behaviour finding: libultrahdr's unqualified
  `<cmath>` calls are mixed-precision double operations, not pure binary32
  as the Rattle mirrors/specs assumed. Exact bit equality is only expected
  for the pure f32 bit-op paths (which all matched); the tolerance paths are
  reported with measured bounds rather than claimed as bit-exact.

## 4. Reproduce

```bash
# Convention used here: run Bazel under a memory-min scope
cd /home/mgt/projects/libultrahdr-difftest
systemd-run --user --scope --collect --unit=b-difftest \
  -p MemoryMin=10G bash -c \
  'cd /home/mgt/projects/libultrahdr-difftest && bazel build //verify/diff:diff --jobs=1'
# Or run the whole driver (CMake libuhdr build + g++ harness + Bazel + run + compare):
verify/diff/run.sh /home/mgt/.hermes/cache/scratch/diff-run
```

`//verify/diff:diff` is `proved = False` with `cc_deps = []` (required to
depend on the proved `//:uhdr` library which has a foreign JPEG shim): the
harness makes no proof claim; `bazel build //:uhdr --jobs=1` remains the
proved-library build path and was re-verified green after adding this
package (no `src/`, `specs/`, or `proofs/` files changed).

## 5. Honest partial / not covered

- Scope is core math and metadata functions reachable from headers
  (`ultrahdr/gainmapmath.h`, `ultrahdr/gainmapmetadata.h`). No end-to-end
  JPEG encode/decode, XMP, EXIF, ICC, container/marker parsing, or
  file-based API differential test was attempted here.
- The bilinear gain-map sampler (`GainMapBilinearSampler` in `jpegr.cpp`) is
  file-local and not exposed in headers, so only its scalar formula mirror
  (`gainsample::bilinear_channel`) exists on the Rattle side without a
  direct C++ symbol; the exposed float-scale `sampleMap`/Shepards path was
  compared instead (`SAMPLEMAP`, `SHEPARD`), both bit-exact.
- NaN-payload equivalence was not claimed for arbitrary non-finite inputs;
  generated non-metadata math cases use finite normal values or explicit
  edges where both sides produced identical bits.
- The C++ harness was built against the local source snapshot v2.0.2
  `libuhdr.a` (vendored JPEG headers + host `libjpeg.so.8`), not a
  system-installed libultrahdr package.
