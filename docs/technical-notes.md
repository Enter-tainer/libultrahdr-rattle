# Technical notes (for proof engineers)

State at HEAD `e95ebbf` (2026-12-22): `SPEC.md` remains byte-identical to its
locked SHA-256 `8afef01d…` recorded in `SPEC.lock.md`; all scope changes are
append-only `amendments/001`–`008`. The full `bazel build //:uhdr` theorem+typing
verdict is green at this commit (confirmed by the 420-fill proof series;
`verify/purerun` exit 0: 420 lengths 2942/2983, 444 3123/3117,
the comparison reports `total=0`, `exact=1024/884`, `guards_ok=true`;
`verify/planardiff` exits 0 with `tolerance_bad=0`; the 96-case colour
differential and 3,115-case C++ numeric differential are recorded in
`verify/*/last_run_summary.txt`).

- `//:uhdr` is a proved library, not `proved = False`; `proved = False` occurs
  only in benchmark, bake and verification observer binaries. The verified
  driver for the optional libjpeg-turbo reference comparison exits 0 and its
  generated assumption file lists 24 lines — 22 external JPEG-helper contracts
  plus the 2 classical logic assumptions `Prim.Axiom.lem` and
  `Prim.Axiom.ac` — with no other axioms. The repository also keeps that
  optional C helper for the libjpeg-turbo reference comparison; it is not part
  of the proved Rattle implementation.
- **Proved fast paths:** `proofs/JpegFast.antt` (range mask, ISLOW quantizer
  including reciprocal multiply, bit-writer/accumulator, canonical Huffman
  LUT); `proofs/JpegQ20.antt` (Q20-vs-binary32 byte equality for every RGB
  triple, including chroma tie cases and Y near-guard fallback);
  wide-Huffman arbitrary-tail equality (`fbWideDecodeM` and joins in
  `JpegFast.antt`); vectorized FDCT loop proofs (`JpegIfdct.antt`,
  `Invariants.antt`); 4:2:0 fill block-model equality and source-content
  ensures (`JpegFill420.antt`, `JpegFillFastContent.antt`,
  `JpegFillLowerContent.antt`, `JpegFillUpperContent.antt`,
  `JpegFillAssembly.antt`). Malformed non-canonical Huffman table entries
  outside the canonical `decLutTable`/`wideLutTable` model are explicitly out
  of model.
- **`fmt_g6`:** `src/xmpfmt.rt` now has `ensures { result ≡ fmtG6 x }`, proved
  in `proofs/RefineFmt5.antt`; this relies on the `rounded_word` contract
  strengthening carried in `notes/fmtg6-core-patch.diff` (applied in the local
  Rattle compiler checkout). `fmt_g6` is total and vector-tested as before.
- **Refinement caveat:** `fraction_to_float`'s exponential-finiteness
  (`ExpFinite`) is conditional on the stronger range hypothesis
  `MetaRangeBound126` (`proofs/RefineFin.antt`); the binary32 error bounds and
  metadata round-trip (`RoundTrip.antt`) are proved.
- **Scope limits:** HEIF/AVIF are placed in scope by amendment 002 via a future
  libheif boundary but are deferred (TODO-extern; no libheif path implemented).
  GPU, platform NEON, Java/JNI, Android.bp, fuzzers and benchmark tools remain
  excluded per SPEC §0.2 (platform SIMD must be bit-identical to scalar
  reference, not to libultrahdr NEON). `//bench:bench_dev` has `cc_deps = []`
  fixed. `notes/perf-plan.md` §24 and `notes/bake-cli-report.md` §20 are the
  source records for all quoted numbers; benchmark harnesses and outputs were
  not modified for this documentation.
