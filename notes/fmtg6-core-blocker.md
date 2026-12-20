# `fmt_g6` formal-ensures blocker: core `Magnitude::rounded_word` `None` arm

Status: **resolved** by the core contract strengthening carried in
`notes/fmtg6-core-patch.diff` (applied to the rattle worktree copy) and the
proofs in `proofs/RefineFmt5.antt`. `src/xmpfmt.rt::fmt_g6` now has
`ensures { result ≡ fmtG6 x }`, and all four generated goals are proved. No
contract weakening. The source and full `//:uhdr` verdict stay build-green.

## Resolution

- Core `Magnitude::rounded_word` gained an `ensures some` clause exposing
  `result ≡ Some (rounded_at self place)` when `IsFirstPlace self p`,
  `2^52 ≤ self`, and `place ≤ p + 16`; `finest_place` and `estimate` are now
  spec-visible (`FloatSteps.antt`) and proved in
  `proofs/Numbers/Floats/Rounded.antt` (`near_place_le`, `near_place_ge`,
  `first_finest`, `rounded_zero`, and the `rounded_word` clause-some theorem).
- `fmt_g6`'s finite-nonzero proof uses that clause to rule out `None` and
  `rounded_at_bounds` / `render_six` for `Some`; the special branches and
  the zero branch are proved directly in `RefineFmt5.antt`.

## What is blocked

Adding the intended `ensures { result ≡ fmtG6 x }` to `src/xmpfmt.rt::fmt_g6`
compiles and generates exactly the four public goals recorded in
`proofs/RefineFmt*.antt` (the `RefineFmt4` lemmas `converted_widen_result`,
`finite_field_bounds`, `widenBits_of`, `magnitude_of_widen` are proved and
registered at `proofs/Lib.antt:45`):

- `xmpfmt-fmt_g6-returns-then-is_nan` (NaN branch)
- `xmpfmt-fmt_g6-returns-then-is_infinite` (infinite branch)
- `xmpfmt-fmt_g6-returns-then-frac-eq0` (zero branch)
- `xmpfmt-fmt_g6-returns` (finite nonzero branch)

The finite-nonzero goal is over the match result:
`result ≡ fmtG6 x` where `result = match-rounded_word.value`.
Its `Some` arm is covered by `render_six` plus `rounded_at_bounds` and the
widen/magnitude bridges (`RefineFmt2/3/4`). Its `None` arm cannot be shown
unreachable from any fact the caller has. In the generated goal context the
only `rounded_word` fact available in the `None` branch is its ensures:

```
rounded_word.ensures.value :
  (digits : ℕ) → result ≡ Some digits → digits ≡ specs.float_places.rounded_at self place
```

and a range fact that only mentions `Some` fields:

```
rounded_word.range-variants :
  Some : (this-field-0 : ℕ) → (rounded_word.result ≡ option-Option-make-Some ℕ this-field-0)
         → this-field-0 < (2 ^ 64)
```

The `in-None` branch contains only `rounded_word.result ≡ option-Option-make-None ℕ`
plus unrelated Vec bytes / `neg` facts. There is no contradiction and the
ensures is vacuously true for `None`, so no proof term can discharge it.
This is a contract-visibility issue, not an arithmetic gap: the documented
binary32 place margin is ≥ 12 (`firstPlaceOf (magOfBits b) + 5` is at most
`finest_place(self.twos) - 12` across finite binary32), but that internal
bound is never exported.

## Exact core source/contract facts (rattle repo, READ ONLY)

All paths below are in `~/projects/rattle/rattle` (`library/core/...`).

`library/core/src/str/print_float/rounded.rt:78-96`:

```rust
    /// Its digits as a number. It may give up on more than 18, or on fewer for a subnormal float.
    pub fn rounded_word(self, place: usize) -> Option<u64>
        ensures { (digits : ℕ) → result ≡ Some digits → digits ≡ specs.float_places.rounded_at self place }
    {
        if self.significand == 0 {
            return Some(0);
        }
        let known = finest_place(self.twos);
        if place > known {
            return None;
        }
        let (halves, is_exact) = scaled(8 * self.significand, self.twos, known);
        if known - place > 19 {
            return Some(0);
        }
        let unit = ten_to((known - place) as u32);
        let kept = halves / unit;
        Some(halved(kept, is_exact & (kept * unit == halves)))
    }
```

`rounded_word` restricts only the `Some` result. The `None` return is at lines
85-87 (`let known = finest_place(self.twos); if place > known { return None; }`),
so unreachability depends on the private `finest_place` value.

`library/core/src/str/print_float/rounded.rt:117-126` (private helper):

```rust
/// The last place at which any significand's halves fit a word.
#[inline]
fn finest_place(twos: u64) -> usize
    requires { twos < 2047 }
    ensures { specs.float_steps.IsNearPlace twos result }
{
    // The table of powers ends at place 634.
    let place = place_of(twos);
    if place < 633 { place + 2 } else { place + 1 }
}
```

`finest_place` is not `pub`; its ensures only gives `specs.float_steps.IsNearPlace
twos result` (`library/core/specs/Numbers/FloatSteps.antt:14-17`:

```antt
pub record IsNearPlace (twos place : ℕ) : Type 0 where
  pub bounds : (twos < 2047) × (place ≤ 634)
  pub below : 4 * scale twos place < 1000 * unit
  pub shift : (2213 ≤ twos + power_scale (place + 33)) × (twos + power_scale (place + 33) ≤ 2223)
```

), which neither connects to `rounded_word`'s result nor gives the `place >
known` precondition for `None`.

`library/core/proofs/Numbers/Floats/Rounded.antt:68-90` has only two proof
obligations for `rounded_word`, both for the return-ensures on `Some` paths
(`...-returns-then-known-gt19` at lines 68-77 and `...-returns` at 79-90):

```antt
pub str-print_float-rounded-impl-Magnitude-rounded_word-returns-then-known-gt19 :
    needs.str-print_float-rounded-impl-Magnitude-rounded_word-returns-then-known-gt19-goal
...
pub str-print_float-rounded-impl-Magnitude-rounded_word-returns :
    needs.str-print_float-rounded-impl-Magnitude-rounded_word-returns-goal
...
```

There is no goal and no exported theorem for the `None` branch (and no
`round-word-is-Some` lemma anywhere in core). The related core lemma
`by_word` (`library/core/proofs/Numbers/Floats/Places.antt:125-136`, under the
`-- ---- Rounding` heading at lines 123-124) likewise only proves
`halved kept (...) ≡ rounded_at ...` under a `place ≤ known` hypothesis; it
says nothing about the existence of `Some` at the call site.

The rounded-at spec itself (`library/core/specs/Numbers/FloatPlaces.antt:27-40`)
is only a numeric definition:

```
-- A tie goes to the even digit.
abbrev pub rounded_at : ℕ
rounded_at = closest worth unit

-- Zero's only digit is at the ones.
abbrev pub IsFirstPlace : Type 0
...
abbrev pub HasRoom : Type 0
HasRoom = magnitude * 10 ^ (place - 309) ≤ 2 ^ 53 * 10 ^ 1074
```

`HasRoom` is not sufficient to imply `Some` either: it constrains magnitude
and place only, while `rounded_word`'s `None` condition depends on the raw
`finest_place(self.twos)` inside its implementation. Core's public
`f32_digits` (`library/core/src/str/print_float.rt:20-32`) has a similar
`Option` return and only `digits_of`/`AreInRange` ensures; it is the
shortest-digits path, not the six-significant-digit `%g` rounding, so it is
not a substitute here.

## What core change would suffice

One of these (in the rattle repo, out of scope here) unblocks the `fmt_g6`
finite-nonzero goal without changing its implementation. The minimal edit is
one extra `ensures` clause at `library/core/src/str/print_float/rounded.rt:79-80`,
backed by a spec-visible place-bound name added to
`library/core/specs/Numbers/FloatSteps.antt` and the corresponding generated
proof obligations in `Rounded.antt`:

1. Export the `None`-exclusion in `Magnitude::rounded_word`'s contract, e.g.
   add an ensures clause tying the result to the place bound, conceptually:

   ```
   ensures some {
     place ≤ last_word_place self → result ≡ Some (specs.float_places.rounded_at self place)
   }
   ```

   where `last_word_place` is a public/spec-visible equivalent of
   `finest_place(twos)` (making private `finest_place` `pub` alone is **not**
   sufficient: callers still need a contract mentioning its value in relation
   to `rounded_word`'s result). With such a clause our side can prove the
   binary32 margin `firstPlaceOf (magOfBits b) + 5 ≤ last_word_place` (tight
   margin is 12 across finite binary32) and then the `None` arm is absurd.
   Alternatively export a public `rounded_word_some` theorem with the same
   hypothesis.

   Another route keeps `rounded_word`'s contract unchanged and adds a
   core-exported lemma proving that when `place + 12 ≤ place_of(twos) + 2`
   (or the `finest_place` bound generally) the result is `Some`; the
   caller-facing statement must still quantify over `self.twos` / the
   magnitude and the place, not only the place (the private `IsNearPlace`
   ensures alone gives no such relation to `rounded_word`'s result).
2. A weaker but sufficient contract for this caller is any ensures of the form
   `(place ≤ ...self bound...) → result ≡ Some (rounded_at self place)` whose
   bound we can discharge for finite binary32 from `refineMagBits_split` /
   `firstPlaceOf_of_core`; it must mention the actual reachability bound
   (or the `twos`/`finest_place` quantity), not just `HasRoom`.

Workaround note (not implemented here): core's `spell_rounded`
(`rounded.rt:99-114`) has no `Option`; it requires only
`specs.float_places.HasRoom self place` and ensures
`drop result buffer.new ≡ decimal.of_natural (rounded_at self place)`.
Using it in `fmt_g6` would require replacing `rounded_word` + `render_six` with
a decimal-buffer path and proving a new digit-buffer-to-word/rendering bridge;
that is a deliberate rewrite outside this task, not a contract-discovering
proof for the existing implementation.
