# Amendment 003 — `<cmath>` mixed-precision semantics (binary32 normative)

Status: accepted 2026-12-20. Base SPEC.md and SPEC.lock.md are unchanged; this
file only adds a resolution for an observed divergence.

## Observation (verify/diff, 3,115 cases)

2,591 cases are bit-exact against the C++ reference. 524 cases differ by at
most ±1 u8 code at truncation boundaries, on tags `APPLYSCALAR`,
`APPLYCOLOR`, `GAINLUT`, `TRANSFER`, `ENCODEGAIN`. Cause: libultrahdr calls
unqualified `<cmath>` overloads (`log2`, `exp2`, `pow`, `log`, `exp`) which
return C++ `double` (= binary64, then implicitly narrowed to binary32) and
promote the adjacent float expression tree to binary64 before narrowing.
Rattle paths compute the same formula at binary32 throughout.

## Resolution

1. The normative semantics for our rewrite and its specs remains **binary32
   at every operation** (deterministic RattleIeee ops + `Near32` witnesses for
   elementary functions, as already specified in the locked SPEC v1 and its
   Float-level spec files).
2. Where the C++ reference interposes a binary64 `<cmath>` call, the C++
   result differs from the normative binary32 result only within the
   documented tolerance (±1 u8 at final truncation for these tags, and
   corresponding ≤1 ulp class deviations for scalar reals). Differential
   tests treat this set as tolerance-match, not failure.
3. No weakening of any proof or contract is implied: the binary32 specs and
   `ensures` stay exact for the binary32 operation tree. A future
   binary64-promoted emulation is out of scope for v1.
