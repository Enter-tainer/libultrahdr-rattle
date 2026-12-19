# libultrahdr in Rattle

Rewriting Google's [libultrahdr](https://github.com/google/libultrahdr) (Ultra HDR / gain map JPEG)
in the Rattle language, with machine-checked proofs:

1. **Spec first, locked**: `SPEC.md` + `SPEC.lock.md` (sha256, tag `spec-lock-v1`); formal spec
   modules in `specs/*.antt` (AnTT, exact reals + ℕ byte models).
2. **Rewrite + prove**: contracts tie every Rattle function to the spec; refinement lemmas
   (`proofs/Refine*.antt`) bound the f32 implementation against the exact-real formulas.
3. **Faster**: once the scalar reference is proved, bit-exact SIMD/LUT variants are proved equivalent
   and benchmarked against the C++ original.
4. **Full coverage**: every feature of libultrahdr (container, metadata, gain map, tone map, ICC/XMP/
   EXIF, decoders/encoders).

Repo layout:

- `SPEC.md`, `SPEC.lock.md`, `SURVEY.md`, `PROGRESS.md` — spec lock, pipeline survey, progress log.
- `specs/` — AnTT spec modules (`Color`, `Transfer`, `Gain`, `ToneMap`, `Meta`, `Pixel`, `Mpf`,
  `MpfParse`, `Container`, `JpegScan`, `Markerext`, `IsoMeta`, `Icc`, `JpegReord`, `JpegR`, `Xmp`,
  `XmpParse`, `ExifApple`, `FracValid`, …).
- `src/` — Rattle code (`lib.rt`, `types.rt`, `color.rt`, `pixel.rt`, …).
- `proofs/` — AnTT proofs (`Lib.antt` default tactic, `RoundTrip`, `Vectors`, `FloatCast`,
  `Refine`/`RefineFields`, `Invariants`, per-module proof files).
- `notes/` — source-anchored math/format/API notes extracted from libultrahdr.

Build / check (Bazel; depends on the Rattle compiler module next to this checkout):

```
bazel run //:uhdr.dev --jobs=2     # fast typing/proof loop
bazel build //:uhdr --jobs=2       # full verdict, proofs included
```

Workflow: work happens on topic branches (git worktrees) and lands through pull requests
(`gh pr create`, merged with `--rebase`). See `PROGRESS.md` for the current state.
