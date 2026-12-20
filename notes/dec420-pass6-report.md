# dec420 pass 6 report (branch decfast6)

Base `c1af97f` (pass 5 on `decfast5`). Pure-Rattle 4:2:0 colour decoder
`dec_color_pure` optimised while preserving byte-exact outputs, exact ensures,
and proof-green `//:uhdr` with no new axioms.

## Changes

- 64-bit pending-bit fast path (`Bits64`, `refill64`, `huff_decode_fb_wide64`,
  `huff_decode_dc64`, `huff_decode_dec_slow64`, `read_ext64`, `read_ext64_nz`,
  `take_low32`). `refill64` loads four unstuffed bytes in one shift/OR to keep
  at least 32 pending bits, so AC symbols refill every few coefficients instead
  of every symbol, and falls back to byte-at-a-time stuffing/marker handling
  with the same semantics as `fb_fill_up_to`. The exact canonical decoder over
  the 64-bit state handles long/malformed codes and marker/end boundaries; the
  DC/AC magnitude readers use the same branchless sign extension and only fall
  back to refill when fewer than `size` bits are pending. `decode_mcus_fast`,
  `decode_comp_blocks_fast`, `decode_block_fast` and `fill_ac_fast` now thread
  `Bits64` through the fast path; restart markers pass a valid zero-bit dummy
  `FastBits` cursor to `fb_restart` so marker checking is unchanged.
- Local zigzag constant hoisted out of the per-coefficient AC loop in
  `fill_ac_fast`: avoids materialising the 64-byte zigzag table per decoded
  coefficient.
- 16-bit wide decode LUT one-pass build: `fill_wide_lut_k` now fills all code
  lengths 1..=16 (including short codes) directly into the 65536-entry table,
  removing `overlay_short_wide` and its second 256-prefix pass. Short prefixes
  are no longer overlaid separately; a single 16-bit lookup resolves every
  valid code length.
- Proof updates: new loop invariants for `refill64` (`loop-n`, measure
  `32 - n`) and `huff_decode_dec_slow64` (`loop-fuel_l`) and 64-bit bounds
  (`nbits ≤ 64`) in `fill_ac_fast`, `decode_comp_blocks_fast` and
  `decode_mcus_fast`; new answers in `proofs/JpegColorDec.antt` for the 64-bit
  magnitude-read bounded-cast and sign-extension obligations
  (`read_ext64_nz` take_low32/value bounds), using existing power/division
  lemmas; no axioms or weakened contracts.

## Measurements

O3 whole-program, `taskset -c 2`, 15 interleaved rounds (fixed alternating
order) of base `c1af97f` binary and final binary on the standard
`bench/purejpeg` 512x512 q90 4:2:0 fixture. Host load was high (~20-30) during
the run, so absolute ns/px are inflated for both binaries; the interleaved
ratio is the meaningful figure.

| kernel | base min / med (ns/px) | final min / med (ns/px) | change (med) |
|---|---:|---:|---:|
| `dec_color_pure` (420 fixture) | 6.734 / 6.899 | **5.352 / 5.456** | **-20.9%** (min -20.5%) |
| `dec_gray_pure` control | 9.334 / 9.606 | 9.517 / 9.721 | ~+1.2% (host noise) |

Repeated randomized-order runs at the same load confirmed the colour delta
(~20% on both min and median) while the gray control moved within noise.
Under lower host load in the 30-iteration development harness the colour delta
was a smaller 4-5% (2.46 -> 2.36 ns/px); no gray change beyond noise. Thus the
64-bit refill and hoisted zigzag table substantially reduce entropy/magnitude
work, with the exact gain varying with cache/host contention.

## Verification

- `bazel run //:uhdr.dev --jobs=1`: `uhdr passes its trial.`
- `bazel build //:uhdr --jobs=1`: full proof verdict green (no new axioms).
- `verify/jpegcolordec`: all 420 (incl. x1/x2/x3/x5), 444, 422, 440 and all
  five DRI restart fixtures `exact=true`, `diff_pixels=0`, `diff_bytes=0`,
  `max_diff=0`; bad/truncated/unsupported inputs rejected.
- `verify/colordiff`: 96 deterministic cases, `A420 exact=96`, `A444 exact=96`,
  `C puredec exact=96`, zero nonzero diff fields.

## Remaining breakdown

After this pass the last measured stage shares are approximately: render
~0.61 ns/px (fused h2v2 upsample + i16 fixed-point RGB pack), IDCT/dequant
~0.33 ns/px, plane placement ~0.11 ns/px, setup/parse + DHT/LUT build +
plane/pixel allocation/zero ~0.31 ns/px (wide-LUT overlay pass removed, now one
16-bit fill pass per unique AC table), with entropy decode + MCU dispatch
remaining as the largest block but reduced by the 64-bit four-byte refill and
per-coefficient zigzag hoist. Next candidates are 4:2:0-specific MCU dispatch
to remove repeated geometry checks, further render fixed-point packing, and
avoiding plane/pixel zero-initialisation cost.
