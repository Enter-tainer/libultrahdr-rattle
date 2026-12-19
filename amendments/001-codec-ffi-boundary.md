# Amendment 001 — Codec FFI boundary (JPEG kernel)

## Lock metadata

| field | value |
|---|---|
| amendment | 001 |
| date | 2026-12-19T22:54:19Z |
| base spec | `SPEC.md` v1 (locked), sha256 `8afef01d48a072482accb5532e16730e958c8e0b1319828fe391082f3a9657e` |
| base lock | `SPEC.lock.md` sha256 `99d06523fd31bf7f1b1963a597a3947a55ae77345974737a6d4ade411c9312c2` |
| locked source | google/libultrahdr @ `e9d95e2` |
| locked tree commit | `866adb3bd7f2b89214398020716b07685ebe2621` |
| authored on | branch `amendffi`, base HEAD `8d73e01` |
| base files modified | **none** (`SPEC.md` and `SPEC.lock.md` byte-identical to lock) |
| policy followed | `SPEC.md` §8 and `SPEC.lock.md` Rule: append only `amendments/NNN-*.md`; `SPEC.lock.md` is frozen, so the amendment list/metadata lives in this file |
| status | normative amendment for the `amendffi` line; base SPEC unchanged except the clauses explicitly qualified below |

## 1. Declared changes to SPEC clauses

This amendment **extends/qualifies only**:

- **§0.1 item 10** — replaces the requirement that the baseline JPEG codec itself be implemented
  in pure Rattle with the hybrid boundary of §3 below: libjpeg/libjpeg-turbo is the JPEG kernel
  (header parse, DCT/Huffman encode/decode) behind explicit foreign contracts; pure Rattle keeps
  all codec-adjacent logic listed in §4. This supersedes a strict pure-Rattle baseline JPEG
  implementation unless a later amendment restores it. Do not silently mix the two: an FFI call
  must not stand in for a "pure Rattle JPEG" claim.
- **§2 S1** — totality of public entries that reach the codec is *conditional* on the listed
  `#[total]` foreign axioms; all pure-Rattle entries remain unconditionally total.
- **§2 S5/S7** — bounds/overflow/resource hardening proven in Rattle applies to all Rattle
  validation and arithmetic; the shim's memory-safety/ownership contract is an assumption, and
  Rattle's trace does not bound C heap/thread/syscall use.
- **§3.2 R1/R3** — byte-exact equality remains required for Rattle-produced metadata and container
  bytes. Codec payload bytes/pixels are compared to the **pinned** libjpeg build by differential
  tests, not proven equal by Rattle. JPEG codec roundtrip claims are conditional/test-level; no
  `decode ∘ encode = identity` axiom is introduced for lossy JPEG.
- **§7.2** — parity claim clarified as pinned-build differential-test property for codec payload;
  all existing math refinement bounds remain in force.
- Adds the normative boundary, contract, axiom, trace and version statements below.

`SPEC.md` and `SPEC.lock.md` are **not edited**; their lock hashes above remain valid.

## 2. Boundary shape

- **Pure Rattle (proved, unchanged scope):** API state machine and error mapping; buffer/size
  validation and overflow-free span arithmetic; JPEGR container assembly/reordering; marker/MPF
  scanning; ISO 21496-1/XMP/EXIF/Apple/ICC bytes; all pixel/color/transfer/tone-map/gain-map
  math; sampling/LUTs/application/effects; alpha extraction; structural post-checks over returned
  JPEG bytes; validation of all raw fields returned by the shim.
- **Foreign kernel (trusted, not proved):** pinned libjpeg/libjpeg-turbo behind a small
  memory-only C shim (`ffi/codec_shim.c`, built as `cc_library` `:codec_shim`). The shim owns all
  temporary C allocations in one call and frees them before returning; it never returns a
  malloc'd pointer or a callback; it accepts/returns only Rattle slices, plain `#[repr(C)]`
  `u32` fields, and statuses. It performs no gain-map/color/metadata/state logic.
- The shim keeps libjpeg `jpeg_error_mgr`/`setjmp` inside its own C frame, overrides
  `error_exit` so no error exits the process, and never `longjmp`s or unwinds across a Rattle
  frame. It stores libjpeg structs/row buffers on the C heap (not the small foreign stack).
- `//:uhdr` stays a proved `rattle_library`; activating the boundary adds
  `cc_deps = [":codec_shim"]` and a separate verified `rattle_binary` with
  `axioms = ["uhdr", "uhdr::codeciface::*"]` (or narrower paths) whose verdict prints/writes
  `NAME.verdict.axioms`. `proofs=False`/`proved=False` remains only the bench harness and is not
  evidence. Until the shim is attached, `src/codeciface.rt` contains no `extern` block and the
  build stays pure/unconditional.

## 3. External codec functions (JPEG) — signatures and contracts

Notation: `|s|` = slice length (`length s.old`/`length s.new`); `→` implication;
`SHIM_OK = 0`, `SHIM_CODEC_ERROR = 1`, `SHIM_INVALID_PARAM = 3`, `SHIM_MEM_ERROR = 4`
(these numeric values equal the public `UHDR_CODEC_*` codes for OK/ERROR/INVALID_PARAM/MEM_ERROR;
status is always in `{0,1,3,4}`). Planned declarations are inside
`unsafe extern "C"` and are **TODO-extern**: not present in the current pure prototype. The C
shim's declarations must match `src/codeciface.rt` field order/types exactly (see §6).

```rattle
#[repr(C)]
pub struct JpegHeaderInfo {
    pub width: u32, pub height: u32, pub num_components: u32,
    pub max_h_samp: u32, pub max_v_samp: u32,
    pub h_samp: [u32; 3], pub v_samp: [u32; 3],
    pub plane_width: [u32; 3], pub plane_height: [u32; 3],
    pub color_space: u32, pub out_fmt: u32,
}

#[total] // TODO-extern
safe fn uhdr_jpeg_parse(input: &[u8], info: &mut JpegHeaderInfo) -> u32
    requires { 2 ≤ |input| }
    ensures {  // shape/no-escape clause; header field values are assumed raw outputs
        result ∈ {0,1,3} ∧ |input.new| = |input.old|
        ∧ (result = 0 → header fields of info.new are the libjpeg header values)
    };

#[total] // TODO-extern
safe fn uhdr_jpeg_decode(
    input: &[u8], info: &JpegHeaderInfo, mode: u32, out: &mut [u8],
) -> u32
    requires {
        2 ≤ |input| ∧ mode ∈ {0,1}
        ∧ |out| ≥ jpegDecodedSpan info.now mode
    }
    ensures {
        result ∈ {0,1,3,4} ∧ |input.new| = |input.old| ∧ |out.new| = |out.old|
        ∧ (result = 0 → the first jpegDecodedSpan info.now mode bytes of out.new are
                        the decoded image, and no byte outside out.old was written)
    };

#[total] // TODO-extern
safe fn uhdr_jpeg_encode(
    fmt: u32, width: u32, height: u32, quality: u32,
    y: &[u8], y_stride: u32, u: &[u8], u_stride: u32,
    v: &[u8], v_stride: u32, icc: &[u8],
    out: &mut [u8], needed: &mut u32,
) -> u32
    requires {
        jpegEncodeFmtOk fmt ∧ 1 ≤ width ≤ 8192 ∧ 1 ≤ height ≤ 8192 ∧ quality ≤ 100
        ∧ plane input slices cover stride·plane_rows (pure Rattle predicate; see §6)
    }
    ensures {
        result ∈ {0,1,3,4} ∧ |y.new| = |y.old| ∧ |u.new| = |u.old| ∧ |v.new| = |v.old|
        ∧ |icc.new| = |icc.old| ∧ |out.new| = |out.old| ∧ needed.new ∈ ℕ
        ∧ (result = 0 → 0 < needed.new ≤ |out.old|
                        ∧ the first needed.new bytes are the encoded JPEG)
        ∧ (result = 4 → needed.new is the required capacity > |out.old|)
        ∧ no byte is written outside out.old
    };
```

- `uhdr_jpeg_parse` maps libjpeg header parse: `0` success, `1` libjpeg error, `3` rejected
  call (`|input| < 2` excluded by `requires`). All raw header fields are returned to Rattle,
  which proves the §3 validation (`jpegHeaderOk`: dims 1..8192, components ∈ {1,3}, active
  sampling factors 1..4, sum `h·v ≤ 10`, and for 3 components the source checks
  `pw1 ≤ pw0`, `ph2 ≤ ph0`, `pw1 = pw2`, `ph1 = ph2`) before any decode/allocation.
- Modes: `0` = planar YCbCr/gray (`DECODE_TO_YCBCR_CS`), `1` = packed RGB/RGBA
  (`DECODE_TO_RGB_CS`; `info.out_fmt` records `24bppRGB888` vs `32bppRGBA8888`).
  `DECODE_STREAM` selection (`num_components == 1` → mode 0, else mode 1) and `PARSE_STREAM`
  (`parse`) are Rattle wrapper policy. `jpegDecodedSpan` is a pure, total, overflow-free Rattle
  function over `JpegHeaderInfo`: for mode 0, sum over active components of
  `ALIGN(plane_width[i], max_h_samp)·ALIGN(plane_height[i], max_v_samp)`; for mode 1,
  `(4 if out_fmt = RGBA8888 else 3)·width·height` (dims bounded 8192, so no overflow).
- Encode formats accepted (`jpegEncodeFmtOk` raw `uhdr_img_fmt_t` codes): `1` 420, `2` 400,
  `6` 444, `7` 422, `8` 440, `9` 411, `10` 410, `11` RGB888. `y/u/v` are planar slices for
  YCbCr/gray; for RGB888 `y` holds interleaved RGB scanlines and `u/v` are empty. The shim
  writes ICC as APP2 only when `|icc| > 0` and emits the gain-map COM marker/format behavior per
  libultrahdr's `JpegEncoderHelper` (`gain-map` RGB888 vs base SDR YCbCr/mono). Rattle does ALL
  format/subsampling/stride geometry, input validation, output capacity retry loop, and
  post-check of the returned bytes with pure `jpegEnvelopeOk` (length ≥ 4, starts `FF D8`, ends
  `FF D9`; deeper marker-length/segment checks remain pure Rattle).

## 4. What remains proved by Rattle

- Every existing pure-Rattle theorem/refinement remains intact; no existing spec/proof is
  weakened or bypassed.
- All state-machine, setter/getter gating, error-precedence/error-mapping, metadata/container/
  MPF/EXIF/XMP/ICC parsing/serialization and color/gain/tone/application/effects proofs remain
  unconditional (except existing logic axioms `Prim.Axiom.lem`/`Prim.Axiom.ac`).
- For the codec boundary, Rattle proves: validity of pure predicates (`jpegHeaderOk`,
  `jpegEnvelopeOk`, `jpegDecodeModeOk`, `jpegEncodeFmtOk`); header-field validation of every
  shim-returned raw field; output span/overflow arithmetic and slice-index bounds; status-code
  mapping to public errors; length invariants; structural envelope checks on returned JPEG
  bytes; and totality of public wrappers **conditional on the foreign `#[total]` axioms**.
- Not proved (trusted tests): pixel values and JPEG conformance, roundtrip identity/tolerance,
  libjpeg internal memory safety, exact bytes vs libultrahdr (a pinned-build differential-test
  fact), C heap/time/thread behavior, and any property of the final linked executable.

## 5. Assumptions/axioms introduced

The verified binary verdict lists these foreign axioms (source spelling, `#[total]`, and
`#[repr(C)]` layout reliance) in `*.verdict.axioms`, plus existing logic axioms:

1. **Totality/no-exit:** each `#[total]` import returns for all arguments satisfying `requires`,
   does not exit/unwind/`longjmp` across a Rattle frame, and does not call back into Rattle.
2. **Write-bound/memory safety:** imports read/write only the passed slices/struct fields within
   their declared lengths; on failure, output contents are unspecified but no out-of-slice write
   occurs; C-ed allocations/descriptors are freed before return; no pointer escapes.
3. **Concurrency:** each axiom holds for any number of Rattle threads concurrently (per-call
   mutable state only; no shared mutable globals; no non-reentrant global errors).
4. **ABI layout:** `#[repr(C)]` struct field order/size/alignment matches C (trusted reliance;
   C-side `static_assert`s on `sizeof`/`offsetof` are advisory tests, not proofs). No C `enum`
   with stray bits; use `u32`/`bool` only. Arrays `[u32;3]` match `uint32_t[3]`.
5. **Resource assumptions:** OOM inside C may abort (not provable); `foreign_stack` default
   100 KiB must not hold large frames—shim allocates struct/row data on C heap, or the binary
   rule raises `foreign_stack`.
6. **Trusted base:** C shim, libjpeg/libjpeg-turbo, linker, libc, loader and hosted runtime are
   trusted; verdicts are MIR-only/conditional; no theorem covers the executable or shared objects.
   `Prim.Axiom.lem`, `Prim.Axiom.ac` remain the only logic axioms (unchanged).

## 6. Observability and trace interface

- **Boundary observability only:** argument slice lengths and `before/after` lengths; returned
  status; plain `u32` raw fields of `JpegHeaderInfo` (and HEIF descriptors in amendment 002);
  `needed` count; bytes inside the declared output slice (`out[0..needed)` for success). No
  pointers/handles/callbacks/global state cross the boundary.
- **Proof trace:** a foreign call is an atomic node carrying its contract; the trace models only
  the Rattle tree reachable from proved code. Foreign allocations, threads, syscalls, loaded
  plugin code, and foreign memory writes outside the passed slices are not in the trace. The
  verdict prints each axiom and its relied-upon definitions and writes them to
  `NAME.verdict.axioms`; `logic/foreign` semantics leave a foreign handle's address unconstrained.
- **Runtime observations for tests (not proof claims):** status code; structural checks in pure
  Rattle on returned bytes; differential comparison of decoded pixels/encoded bytes against the
  pinned libjpeg/libultrahdr build. Error `detail` strings are non-normative, build/version
  dependent, and not checked by Rattle; only public error codes/behavior are specified.
- **Clause honesty:** Rattle `ensures` may state length/shape/status contracts and
  `result = 0 → ...` field/byte-span facts above; it may NOT state codec pixel identity as a
  proved clause (`decodeJpegSpec` equality, if ever added, must be marked a trust axiom and kept
  outside "proved by Rattle").

## 7. Version / parity notes

- Pin the libjpeg-turbo/libjpeg version and build flags used by libultrahdr and by `:codec_shim`
  for differential tests; codec byte/pixel equality is a shared-implementation/pinned-build test
  fact, not a theorem.
- Reference behavior details fixed by this amendment: `JDCT_ISLOW`; default fancy upsampling
  enabled; `jpeg_set_quality(q, TRUE)` Annex-K tables; `JCS_ALPHA_EXTENSIONS` presence determines
  RGB (24bpp) vs RGBA (32bpp) decode output and is reported in `info.out_fmt`; `kMaxWidth/Height =
  8192` default (compile-time `UHDR_MAX_DIMENSION` is a spec parameter per §7.5);
  `UHDR_WRITE_XMP`/`UHDR_WRITE_ISO` default flags per §7.5 (XMP off, ISO on); `USE_BIG_ENDIAN_IN_MPF`
  default big-endian (MPF itself stays pure Rattle).
- `src/codeciface.rt` in this prototype is pure model only (descriptor records + total predicate
  functions `jpeg_header_ok`, `jpeg_envelope_ok`, `jpeg_decode_mode_ok`, `jpeg_encode_fmt_ok`,
  `heif_dims_ok`, `heif_probe_ok`); it contains **no `extern` block**. Attachment plan: add
  `ffi/codec_shim.c`, declare the `unsafe extern "C"` block exactly per §3 (TODO-extern), add
  `cc_deps = [":codec_shim"]` to `//:uhdr`, add the verified `rattle_binary` with the axiom list,
  then implement wrappers and inspect `*.verdict.axioms`.
