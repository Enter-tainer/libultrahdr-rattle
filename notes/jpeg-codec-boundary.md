# libjpeg / libheif codec boundary in Rattle

Status date: 2026-12-19, branch `jpegffi`, HEAD `6a58769`.
No `src/`, `specs/`, `proofs/`, or `BUILD.bazel` files were changed for this note.
Source snapshot for citations: `google/libultrahdr` at `e9d95e2`
(`/home/mgt/projects/libultrahdr`). Rattle citations are relative to
`/home/mgt/projects/rattle/rattle`.

The question: libultrahdr's JPEG paths call libjpeg/libjpeg-turbo
(`jpegdecoderhelper.cpp`, `jpegencoderhelper.cpp`); its HEIF/AVIF paths call
libheif (HEVC/AV1 through libheif plugins). How should a Rattle rewrite account
for those external codec kernels without weakening the proof?

**Short answer.** Rattle has real C FFI, but it gives *conditional* proofs: the
foreign function's contract is an axiom, one false axiom voids every guarantee
including memory safety, and no theorem covers the linked executable. There is
no way to get an unconditional end-to-end codec proof through libjpeg/libheif.
Recommended shape: **Option C (hybrid)** — keep all metadata, container,
state-machine, pixel-math, gain-map, color and bound-checking logic in proved
pure Rattle; put only the codec kernels (libjpeg/libheif) behind a small,
memory-only C shim with explicit `unsafe extern "C"` contracts; add a verified
binary target whose verdict lists those foreign axioms; pin the library builds;
validate codec semantics with differential tests. Pure-Rattle JPEG is feasible
only at large cost (and exact libjpeg parity is much harder); pure-Rattle
HEVC/AV1 is not realistic. Because `SPEC.md` is locked and currently mandates
a pure-Rattle baseline JPEG codec (§0.1 item 10) while excluding HEIF/AVIF
(§0.2), adopting this boundary requires amendments as detailed in §8.

---

## 1. Codec surface the rewrite must cover

### 1.1 JPEG encode (libjpeg)

`JpegEncoderHelper` is the whole encode surface
(`lib/include/ultrahdr/jpegencoderhelper.h:57-76`,
`lib/src/jpegencoderhelper.cpp:101-310`). It exposes two `compressImage`
overloads, both ending in `encode(planes[3], strides[3], width, height, format,
qfactor, iccBuffer, iccSize)` (`lib/src/jpegencoderhelper.h:57-76`,
`jpegencoderhelper.cpp:101-129`). Requirements:

- Input raw format table `sample_factors` supports `8bppYCbCr400`,
  `24bppYCbCr444`, `16bppYCbCr440`, `16bppYCbCr422`, `12bppYCbCr420`,
  `12bppYCbCr411`, `10bppYCbCr410`, and `24bppRGB888`
  (`jpegencoderhelper.cpp:26-43`). Unknown format returns `INVALID_PARAM`
  (`139-144`).
- 400 is `JCS_GRAYSCALE` (1 component), YCbCr formats are `JCS_YCbCr`
  (3 components, `raw_data_in = TRUE`), RGB888 is `JCS_RGB` (3 components,
  scanline input) (`160-196`). `jpeg_set_defaults`, `jpeg_set_quality(q, TRUE)`
  (standard luminance/chrominance tables scaled for baseline), `cinfo.dct_method =
  JDCT_ISLOW`, sampling factors written per format (`187-198`).  Note the
  RGB888 entry in `sample_factors` is all 1x1 (4:4:4).  Libjpeg raw mode
  (`raw_data_in`/`raw_data_out`) bypasses RGB<->YCbCr conversion and carries
  native JPEG component planes only; a literal RGB888 planar raw API therefore
  does not exist.  The shim exposes packed RGB888 scanline encode with
  selectable luma sampling via `shim_jpeg_encode_rgb888_samp` (amendment 007),
  with `(1,1)` matching libultrahdr's gain-map path; the unified encoder
  `shim_jpeg_encode`/`jpeg_encode` also takes an optional `(h_samp,v_samp)`
  luma selector for RGB888 and matching planar formats (amendment 008).
- ICC is written as an APP2 marker (`jpeg_write_marker` at `203-204`); gain-map
  JPEGs also get a COM comment `"Source: google libuhdr v%s, Coder: libjpeg
  v%d, Attrib: GainMap Image"` (`206-211`). Format `24bppRGB888` is encoded as
  gain-map RGB; the other formats are base SDR YCbCr (or mono gain map).
- YCbCr input is fed through `compressYCbCr` with `jpeg_write_raw_data` and
  MCU row buffers, handling arbitrary (unaligned) strides by padding rows to
  `ALIGNM(mPlaneWidth, DCTSIZE)` with neutral chroma 128 (`246-309`).
- Errors use a custom `jpeg_error_mgr` with `setjmp`/`longjmp` (`83-90`,
  `147-151`, `171-186`); the helper returns `UHDR_CODEC_ERROR` with the libjpeg
  message. Destination is a growing `std::vector<JOCTET>` (`36-39`,
  `47-78`).
- All call sites in `JpegR` (`lib/src/jpegr.cpp`):
  - `compressGainMap(gainmap, &jpeg_enc_obj_gm)` at `622-630` (quality =
    `mMapCompressQuality`; ICC only when XMP is not written); called from
    API-0/1/2/3 at `319`, `359`, `422`, `483`.
  - base SDR `compressImage(sdr_intent_yuv, quality, icc, icc_len)` at `338`
    (API-0) and `385` (API-1).
  - API-2/3/4 do **not** re-encode the base; they parse/decode or reuse
    compressed input (`400`, `434`, `497`, `502`).

### 1.2 JPEG parse/decode (libjpeg)

`JpegDecoderHelper` (`lib/include/ultrahdr/jpegdecoderhelper.h:37-43`,
`lib/src/jpegdecoderhelper.cpp:180-576`) supports four modes:

- `PARSE_STREAM`: header + marker extraction only, no pixel decode
  (`jpegdecoderhelper.cpp:398-401`; `parseImage` wrapper `h:72-74`).
- `DECODE_STREAM`: 1 component → YCbCr/gray decode, 3 components → RGB decode
  (`403-406`).
- `DECODE_TO_RGB_CS`: RGB or RGBA output (`JCS_EXT_RGBA` when supported, else
  RGB) `407-429`, scanline loop `500-518`.
- `DECODE_TO_YCBCR_CS`: planar raw YCbCr/gray output at the JPEG's own
  subsampling; output format inferred from component sampling factors
  (`getOutputSamplingFormat`, `180-206`; `430-453`; `522-576`).

Details that must be reproduced or deliberately specified:

- Header parse (`245-398`): saves APP0, APP1, APP2, APP13 markers
  (`258-262`), calls `jpeg_read_header(..., TRUE)` (`263`), extracts XMP, EXIF
  (plus source payload offset via `findMarkerPayloadOffset`, `145-178`,
  `280-289`), ICC, ISO 21496-1 metadata from the marker list (`271-291`).
- Validation (`302-397`): width/height >= 1 and <= `kMaxWidth/kMaxHeight`
  (8192 default; `48-65`), components ∈ {1,3}, each h/v sampling factor in
  1..4, sum of `h*v` across components <= 10, chroma planes not larger than luma
  and matching each other. Errors are `UHDR_CODEC_ERROR` with libjpeg or own
  messages.
- Output descriptors follow libjpeg's plane sizes/strides and output color
  space (`319-397`, `469-498`); `dct_method = JDCT_ISLOW` (`450`).
- Calls in `JpegR`: parse base/gain map (`jpegr.cpp:1289`, `497`, `502`,
  `2240`); API-2 dimension check parse (`400`); API-3 decode compressed SDR to
  YCbCr for gain-map computation (`434`); API-4 parse markers; decode API
  decodes base to RGB for `output_ct == SRGB`, otherwise to YCbCr, and decodes
  gain map with `DECODE_STREAM` (`1615-1631`).

### 1.3 HEIF / AVIF (libheif, HEVC/AV1 plugins)

`HeifUltraHdr` and `AvifUltraHdr` are near-identical clones
(`lib/include/ultrahdr/heifultrahdr.h`, `avifultrahdr.h`; notes/api-pipeline
§0). Only the codec selection differs: `heif_compression_AV1` vs
`heif_compression_HEVC` (`lib/src/heifultrahdr.cpp:544-545`). Public encode
supports only API-0 and API-1 with raw intents (`lib/src/ultrahdr_api.cpp:1673-1790`;
notes/api-pipeline §2.5, §4.3).

Encode (`lib/src/heifultrahdr.cpp:381-712`):

- API-0/1 tone-map/gain-map/color-convert/ICC construction is in C++ but its
  math is already the same pure-Rattle math scope; the libheif part starts at
  `encodeHeicUltraHdr(sdr_intent, alpha_source, gainmap, metadata, ...)`
  (`503-712`).
- libheif context/encoder setup (`514-548`), create base YCbCr `heif_image` and
  fill planes (`551-562`), optional straight alpha plane for non-opaque RGBA
  sources (`add_alpha_plane` `127-159`, call `563`), raw ICC profile (`564-568`),
  nclx profile (primaries, transfer, matrix, full range, `save_two_colr_boxes`,
  `save_alpha`, `output_nclx`) (`569-598`), encode base image (`598`), add EXIF
  metadata (`599-601`) (`heif_context_add_exif_metadata`).
- Gain map: multi-channel gain map is converted to YCbCr 4:2:0 and encoded as
  YCbCr chroma 420; single-channel is encoded monochrome (`604-632`); nclx for
  gain map and HDR/tone-map item (`633-672`); ISO 21496-1 metadata bytes are
  encoded and passed to `heif_context_encode_gain_map_image` (`651-676`), which
  creates the derived `tmap` item and relationships; output container is written
  via a custom `MemoryWriter` / `heif_context_write` (`678-687`; writer
  `33-89`). Error mapping uses `HEIF_ERR_CHECK` and returns `UHDR_CODEC_ERROR`
  with libheif's message (`30-39`).
- libheif API functions used by encode are listed exhaustively in
  `heifultrahdr.cpp`: `heif_context_alloc/free`, `heif_context_get_encoder_for_format`,
  `heif_encoder_set_lossy_quality`, `heif_encoder_set_parameter(..., "chroma", ...)`,
  `heif_image_create/add_plane/get_plane/set_raw_color_profile/set_nclx_color_profile/
  set_premultiplied_alpha`, `heif_nclx_color_profile_alloc/set_*/free`,
  `heif_encoding_options_alloc/free`, `heif_context_encode_image`,
  `heif_context_encode_gain_map_image`, `heif_context_add_exif_metadata`,
  `heif_context_write`, `heif_image_handle_release`, `heif_encoder_release`,
  `heif_image_release`, `heif_context_free`.

Decode (`lib/src/heifultrahdr.cpp:715-894`; notes/api-pipeline §6.4):

- Read container from borrowed memory, primary handle, validate `ispe`/`clap`
  declared dimensions (`161-172`, `755`, `get_image_size`), decode primary to
  interleaved RGBA always (`heif_decode_image(..., heif_colorspace_RGB,
  heif_chroma_interleaved_RGBA)`, `756-760`), resolve nclx from handle/image to
  cg/ct/range (`761-774`), copy plane into packed RGBA8888 with stride 64 and
  bounds check (`copy_img_plane` `174-200`, `775-783`).
- Gain map (if requested or needed): gain-map handle (`785`), declared dims
  (`786`), metadata bytes via `heif_image_handle_get_gain_map_metadata_size` +
  `heif_image_handle_get_gain_map_metadata` (`341-359`, `787`), decode
  fractions→float (or read raw bytes and decode in pure Rattle), preferred
  colorspace; monochrome or RGBA interleaved decode with fallback (`801-814`),
  gain-map nclx from handle/image or derived-image nclx override (`821-850`),
  format from chroma (`835-836`), copy plane (`841-849`).
- Then `applyGainMap` (pure math) or SDR copy (`870-875`).

Probe / routing (`lib/src/ultrahdr_api.cpp`):

- `uhdr_dec_probe` HEIF/AVIF branch (`2053-2156`): `heif_check_filetype`
  (`2054`), context read (`2058-2062`), primary handle (`2064-2066`), declared
  dims validated (`2067-2075`), gain-mark handle via
  `heif_image_handle_get_gain_map_image_handle` (`2077-2079`), monochrome/multi
  via preferred colorspace (`2082-2091`), metadata size/bytes and
  fraction→float validation (`2093-2134`), release and return (`2148-2150`).
  This is structural parse only; no pixel decode, no base/gainmap compressed
  blocks populated.
- Strict routing `inspect_gainmap_image` (`816-827` → `inspect_heif_gainmap`
  `746-813`; helpers `658-743`): `heif_check_filetype`, primary handle,
  `heif_image_handle_is_primary_image`, gainmap handle, metadata <= 64 KiB,
  `is_supported_heif_layout` (item type `av01`/`hvc1`/`hev1`, chroma/layout),
  `heif_have_decoder_for_format`, alpha dependency inspection via
  `heif_image_handle_get_list_of_auxiliary_image_IDs`,
  `heif_image_handle_get_auxiliary_image_handle`,
  `heif_image_handle_get_auxiliary_type`, `heif_image_handle_get_item_id`,
  `heif_item_get_item_type`; requires `UHDR_HAS_HEIF_ITEM_API` (`822-826`).
  It is a routing hint, not a decode guarantee.

These HEIF/AVIF operations depend on libheif version and **runtime plugin
availability** (HEVC/AV1 encoder/decoder plugins). libultrahdr surfaces absence
as `UHDR_CODEC_ERROR` with a libheif detail message; tests skip when plugins are
missing (notes/api-pipeline §5.8, §9.4).

### 1.4 Already in pure Rattle (and should stay there)

Our crate already proves container/header/metadata logic that must not be
moved behind FFI: marker scanners (`src/scan.rt`), MPF writer/parser,
JPEG marker extraction/insertion (`src/extract.rt`, `src/jpeginsert.rt`),
`appendGainMap` assembly (`src/jpegr.rt`, `src/encasm.rt`), ISO 21496-1 bytes
(`src/meta*.rt`), XMP/EXIF/Apple/ICC parsing (`src/xmp*.rt`, `src/exif.rt`,
`src/icc.rt`), state machine (`src/state.rt`, `apienc.rt`, `decodedrv.rt`,
`decplan.rt`), and the full pixel/gain-map math (`color.rt`, `pixel.rt`,
`gain*.rt`, `imapply*.rt`, `tone.rt`, `transfer.rt`, ...). A codec boundary
should only replace the kernel: baseline JPEG header validation/DCT/Huffman
encode/decode and libheif/HEVC/AV1 container encode/decode.

---

## 2. What Rattle natively supports for foreign code

### 2.1 C FFI syntax and type limits

`compiler/backend/abi/ffi/README.md:7-27`:

- Declared in `unsafe extern "C" { ... }`; `fn` is `unsafe` unless marked
  `safe`; `#[link_name = "..."]` aliases a symbol.
- Accepted argument/result types: numbers, `bool`, `char`; raw pointers,
  references, `NonNull`, `extern "C" fn`, and `Option` of the last three;
  `#[repr(C)]` structs with no `align`, and enums with an integer `repr`,
  whose fields are any of these, arrays or slices; only as a field,
  `#[repr(transparent)]` around one of these.
- A slice parameter is two C params: **address and length**. A slice in a
  struct is passed as a struct of those two words (C must declare both).
- `bool` from foreign is masked, but an enum is not; stray high bits make the
  result invalid and the axiom false. Use `bool` or `repr(u32)` on both sides.
- Exports: `extern "C" fn` / `#[unsafe(no_mangle)]`; `#[unsafe(export_name)]`.
- No `extern "system"`, `#[link]`, statics in extern blocks, etc.
  (`docs/REFERENCE.md:520`).

Contrast with **`extern "Rattle"`** (later-defined crate items,
`compiler/backend/abi/ffi/README.md:152-160`): provisional, block must be
`unsafe`, body via `#[unsafe(defines(path))]`, type is empty/abstract; only a
verdict discharges the hypothesis. This is for internal crate-boundary staging,
not a way to make libjpeg proofs.

### 2.2 Building and Bazel plumbing

- `rattle_library(name, deps, cc_deps, rust_deps, ...)` accepts `cc_deps` or
  `rust_deps` for `extern` blocks (`bazel/rules.bzl:450-461`); `cc_deps = []`
  covers libc. It builds a Rust "shims" crate for the foreign symbols and links
  C objects. A **proved library** can call foreign code: its theorem takes the
  imports' clauses as hypotheses; there is no foreign-axiom list on
  `rattle_library`. `axioms` on a library rule is only for logic axioms
  (`bazel/proofs.bzl:294`, `REFERENCE.md:385-395`).
- A `rattle_binary` with `cc_deps`/`rust_deps` is **conditional**: it requires
  either foreign `axioms` (paths without `.`, e.g. `["app::ffi::*", "zlib"]`, or
  the crate name) or `proved = False`; otherwise the rule fails
  (`bazel/rules.bzl:463-503`, `FFI README:73-103`). `_check_axioms`
  (`rules.bzl:277-285`) requires an axiom path naming **every** crate in the
  image that adds foreign code, even one with no imports (a constructor may run
  without an import). The binary's own crate is always included automatically.
- `rattle_binary` default creates a foreign "image" (`rattle imports` object +
  Rust link with the C libraries + libc), then runs a verdict with `--image` and
  `--axiom` paths and produces `NAME.verdict.axioms`. `rattle_exports` +
  `rattle_join` allows C to call a Rattle library, but `rattle_join` **always**
  builds `proved = False` and checks no proof (THREAT_MODEL_DETAILS:38).
- `rattle build --unproved` skips all proofs; safe code can corrupt memory;
  use only for iteration/timing, never correctness. A proved crate cannot
  depend on a `proved=False` crate (`REFERENCE.md:48`; `GUIDE.md:33`).
- The binary truth path for an FFI-using crate is a `rattle_binary` (or a
  `--image` verdict by hand) with `axioms`, not `rattle_library` alone.

### 2.3 What a foreign verdict actually promises

Quotes (docs):

- `docs/THREAT_MODEL.md:45`: "Each foreign function's contract becomes an
  axiom, and one false axiom voids every guarantee, including memory safety.
  Verifying a program prints these axioms and writes them to
  `NAME.verdict.axioms`, which is where to look after an up-to-date rebuild.
  ... These programs are only verified down to MIR, so we also trust the
  backend's handling of them, the linker, libc and everything else in the
  executable."
- `docs/THREAT_MODEL_DETAILS.md:67-79` ("With foreign code"):
  - "It holds only if every axiom does. A false one voids all of it, memory
    safety included." A safe function with no clause is assumed safe at any
    args, returns valid type values, doesn't exit; an import taking a raw
    pointer with no starred clause is assumed to touch nothing there
    (`:71`).
  - "Each axiom has to hold on any threads at once, and after proved code has
    closed a descriptor that foreign code holds." (`:72`)
  - An axiom prints its source spelling plus the definitions it relies on; aliases
    can make it assume more than it reads (`:73-74`).
  - "Nothing checks that a type's layout is the one that foreign code expects.
    The verdict refuses some types with no `repr`, but doesn't look behind a raw
    pointer or a `NonNull`, where such a struct's fields may be in another
    order." (`:75`)
  - "It is about MIR alone. The proved backend compiles it, with all its checks,
    and that code is then linked again with the hosted runtime. ... So we also
    trust that its stages stay right beside real foreign code. And we trust the
    adapters and shims, the hosted runtime, the second link, the steps that
    write the image's table and join the program to it, the system's linker,
    libc and all other code in the image. An image is usually dynamic, which
    adds the loader and each shared object that it finds." (`:77`)
  - `logic/foreign/README.md:5-11`: foreign functions have no MIR; contracts are
    a hypothesis about any tree; a handle's address is unconstrained to proofs;
    only what the tree does is in the trace, not foreign memory/threads/syscalls.
- `compiler/backend/abi/ffi/README.md:162-176` ("What is proved"):
  - "A foreign function has a contract like any other, and its crate's theorem
    takes that as a hypothesis. Only an `unsafe` block can have clauses,
    `#[total]` or `#[never_panics]`, and the crate's own marks don't apply.
    Without a `requires`, a safe function is assumed to be safe at any
    arguments, and proved code can't call an `unsafe` one. A function is also
    assumed not to exit the process, unless it is `#[unconfined]`."
  - "A verdict with axioms is about the program's MIR. It refuses an
    `extern "C" fn`, any use of a pointer to one, and an `asm fn`. It also
    refuses an import that ... has a function pointer, a `dyn` or a type with
    ghost parameters ... whose header can reach an invariant, a `Model`, an
    `Owns`, ... or an `UnsafeCell` ... or a tuple, a type outside core with no
    `repr`, or an enum of core's with none..." (`:172`)
  - "It also refuses a clause with an escaped name, a constant's name in a
    pattern, or a name that only looks like a parameter's." (`:174`)
- `compiler/backend/abi/ffi/README.md:87-89`: libc starts the process, each
  Rattle thread is a pthread, foreign code runs on the caller's stack with
  `--foreign-stack` bytes (default 100 KiB, min 4,112 bytes); a frame larger
  than the stack's guard could skip it and corrupt memory
  (THREAT_MODEL_DETAILS:258). Foreign code mustn't unwind, `longjmp` past a
  Rattle frame, or return twice (`FFI README:44-46`). Imports with `io`/lock
  clauses are refused by a verdict (`:172`).
- Logic axioms (`Prim.Axiom.lem`, `Prim.Axiom.ac`) are different: they are
  assumed mathematics, listed per crate/rule, printed by verdicts
  (`REFERENCE.md:385-395`; `THREAT_MODEL.md:47-49`). Our crate already uses
  them (`BUILD.bazel:4-8`, `:10-15`) for classical reals; they are not a
  substitute for codec axioms.

### 2.4 Compile checks actually run

All checks were run in `/home/mgt/projects/rattle/rattle` on this machine
(bazel 9.3.1, `--jobs=1`, memory-limited scope). No source in the Rattle repo
was changed; the temporary package was removed afterward.

1. `bazel build //tests/ffi/probes:probes --jobs=1` — succeeded in 7.5 s.
   `tests/ffi/probes/BUILD.bazel:8-13` is a `rattle_library` with `cc_deps =
   [":probes_c"]` calling `probes.c`; `probes` is marked `proved = False` in
   that test file, so this only checks the compile/link plumbing, not proof.
2. `bazel build //tests/programs/assuming:assuming --jobs=1` — succeeded
   (265 s first build; cached 0.6 s). This is the reference proved-foreign
   example: `tests/programs/assuming/numbers/src/lib.rt:5-25` declares `#[total]
   pub safe fn quotient/exchange/last` in `unsafe extern "C"`, with contracts;
   `tests/programs/assuming/numbers/BUILD.bazel:9-14` is a proved
   `rattle_library` with `cc_deps = [":numbers_c"]`; `tests/programs/assuming/BUILD.bazel:8-26`
   builds a `rattle_binary` with `axioms = ["assuming::swap_bytes",
   "assuming::text::*", "numbers"]`, `cc_deps = []`. Its binary exits 42 (the
   proved `main` `ensures result ≡ 42`). Its build output and
   `bazel-bin/tests/programs/assuming/assuming.verdict.axioms` begin:
   ```
   note: this verdict is conditional: the program's MIR keeps `main`'s contract if these axioms hold
   axiom numbers::quotient, of the symbol `quotient`
       // Its type is `fn(u32, u32) -> u32`.
       // A clause can assume more than it reads. See "With foreign code" in docs/THREAT_MODEL.md.
       #[total]
       pub safe fn quotient(x: u32, y: u32) -> u32
           requires { 0 < y }
           ensures { result ≡ x / y };
   ...
   Each also says that what it gives is valid at its type, and that it doesn't exit unless it is unconfined.
   No theorem covers the executable. It also trusts the backend, the link, libc and all other code in the image.
   ```
3. Temporary JPEG-style shim probe (written under `tmp_jpeg_ffi/`, built and
   run, then deleted; `git status` clean):
   - `shim.c` exports `uint32_t probe(const uint8_t*, size_t, struct JpegInfo*)`
     and `size_t copy(const uint8_t*, size_t, uint8_t*, size_t)`.
   - `src/main.rt`:
     ```rattle
     #[derive(Clone, Copy)]
     #[repr(C)]
     pub struct JpegInfo { pub w: u32, pub h: u32, pub fmt: u32 }

     unsafe extern "C" {
         #[total]
         safe fn probe(input: &[u8], info: &mut JpegInfo) -> u32
             requires { 2 ≤ length input.now }
             ensures { result ≡ 0 };

         #[total]
         safe fn copy(input: &[u8], out: &mut [u8]) -> usize
             requires { length input.now ≤ length out.old }
             ensures { result ≡ length input.now };
     }
     ```
     with `proofs/Lib.antt` default tactic, and a `main` that calls both, reads
     `info.w, info.h, info.fmt, n, out[2]`, and returns 0.
   - `bazel build //tmp_jpeg_ffi:jpegshim --jobs=1` succeeded (4.4 s with warm
     cache); the executable exited 0; verdict output was:
     ```
     note: this verdict is conditional: the program's MIR keeps `main`'s contract if these axioms hold

     axiom jpegshim::probe, of the symbol `probe`
         // Its type is `fn(core::slice::RefSlice<'0, u8>, &'1 mut jpegshim::JpegInfo) -> u32`.
         // It relies on `#[repr(C)] struct jpegshim::JpegInfo { w: u32, h: u32, fmt: u32 }`.
         // A clause can assume more than it reads. See "With foreign code" in docs/THREAT_MODEL.md.
         #[total]
         safe fn probe(input: &[u8], info: &mut JpegInfo) -> u32
             requires { 2 ≤ length input.now }
             ensures { result ≡ 0 };

     axiom jpegshim::copy, of the symbol `copy`
         // Its type is `fn(core::slice::RefSlice<'0, u8>, core::slice::MutSlice<'1, u8>) -> usize`.
         ...
     ```
     Lessons from the successful build: `&[u8]`/`&mut [u8]` and `#[repr(C)]`
     structs are accepted and printed as `RefSlice`/`MutSlice`; `#[total]`
     inside the unsafe block is printed; returning `i32` status and writing
     `result ≡ 0` in a clause failed at proof typing because signed `i32` is
     `ℤ` (a numeral needs `pos 0` or `ℤ` operators), so status codes should be
     `u32` (or clauses must use `pos`). `#[repr(C)]` struct fields become an
     explicit printed reliance, not a layout proof.
4. Existing repo state: `BUILD.bazel:4-8` and `:10-15` list only logic axioms
   `Prim.Axiom.lem`/`Prim.Axiom.ac`; no `extern` blocks exist in `src/`;
   `bench/BUILD.bazel` sets `proved = False` only for the timing harness
   (`notes/perf-plan.md` §1). So any FFI addition should keep `//:uhdr` a
   proved library and add a separate verified `rattle_binary` (with
   `axioms = ["uhdr"]` or a narrower module path, `cc_deps = [":codec_shim"]`)
   whose verdict prints/writes `*.verdict.axioms`.

---

## 3. Option A — trusted FFI contract boundary

### 3.1 What it can actually assert

At the boundary, honest contracts can assert only things that are observable
from the shim's arguments/results or enforced by a small C shim:

- **Shape/memory bounds**: an imported function takes `&[u8]`/`&mut [u8]` and
  returns a status; on success it writes at most `length out.old` bytes and
  reports the written count (`result ≤ length out.old`); on failure it writes
  no result bytes that the caller may use; `out`/`info` lengths unchanged.
  Our temp check proved clauses of the form `result ≡ length input.now`,
  `result ≤ length out.old`, and `result ≡ 0`; the verified verdict prints them
  as axioms.
- **Totality / no exit** (`#[total]`): says the shim returns for all inputs that
  satisfy `requires`; an assumption, not a proof. This is what makes a Rattle
  public function total if it calls the shim (`docs/REFERENCE.md:134`:
  "A system call may block, so total code does no IO, except through a foreign
  function whose axiom says that it returns.").
- **Header fields/ranges**: if the shim returns raw header fields, Rattle can
  *prove* validation rules (width in [1,8192], comps ∈ {1,3}, sampling
  1..4/product ≤ 10, chunk constraints) in pure Rattle, rather than trusting
  C's validation. Better still: return raw integers/enums (no invariants in
  structs — verdict refuses invariants/Models/Owns) and validate/convert in
  Rattle; the axiom only needs to say "deterministic return of those fields"
  and no writes past the slice.
- **Structural post-checks in Rattle**: after encode, a pure Rattle checker can
  verify the returned prefix/suffix/marker layout (e.g., starts `FF D8`, ends
  `FF D9`, length == reported bytes, marker segment lengths well formed) on the
  returned bytes. This gives a *proved* property of the returned buffer even
  though the pixel/DCT content came from C (provided the C shim's contract
  ensures it writes exactly `n` bytes and not past `out`).
- **Error classification**: the shim returns a code; Rattle maps codes to
  `UHDR_CODEC_ERROR`/`INVALID_PARAM`/`MEM_ERROR` and proves the mapping. Exact
  libjpeg error detail strings are not preserved/checked by Rattle; if
  required, they are libjpeg-version-dependent test claims.

What **cannot** be asserted honestly:

- **Pixel-exact codec correctness / JPEG spec conformance**: to assert
  `decode(encode(x)) = x` or even within a tolerance you must define a
  mathematical JPEG codec spec in AnTT and state `ensures` equality to it.
  That clause would be an axiom about libjpeg (unverified); it is only a
  re-assumption of what you wanted to prove. Worse, exact identity is false for
  lossy JPEG across arbitrary quality/subsampling; tolerance depends on
  quantization and input, and libjpeg's fancy upsampling/IDCT is not an
  "ideal" formula; roundtrip tolerance is a test property, not something to
  place in an axiom.
- **Exact byte equality with libultrahdr** unless both use the identical pinned
  libjpeg build: libjpeg/libjpeg-turbo versions, DCT/IDCT mode (`JDCT_ISLOW`),
  subsampling filters, Huffman/quant tables could differ, and even SIMD vs C
  could matter. With the same library and same calls, equality holds by shared
  implementation (a test/vendor fact), not by Rattle proof. For pure-Rattle
  JPEG, SPEC §3.2 R1 says byte streams require exact equality (`SPEC.md:92`);
  through FFI the reference *is* libjpeg, so the meaningful check is a
  differential test pinned to that build.
- **Memory safety inside libjpeg/libheif/shim**: the axiom says the function is
  safe for its arguments; if it has a bug (or longjmp leaves a C frame wrong,
  or the shim leaks/overflows), the guarantee is void. C code is trusted, not
  verified; the verdict only checks MIR of Rattle callers.
- **No theorem over the executable** (`REFERENCE.md:523`,
  `THREAT_MODEL.md:45`, `THREAT_MODEL_DETAILS.md:77`): even a successful
  conditional verdict does not prove the final ELF, foreign code, adapters,
  loader, libc, or plugin code.
- **Thread/concurrency behavior**: each axiom must hold on any threads at once
  (`THREAT_MODEL_DETAILS.md:72`); libjpeg per-call state is local (good), but
  libheif plugin initialization/global state and concurrent shim calls need
  care; a contract that relies on non-reentrant globals is false under Rattle's
  thread model.
- **Threads/IO/memory use**: foreign code's own memory/threads/syscalls are not
  in the trace (`logic/foreign/README.md:9-11`); Rattle's `spec` limits do not
  constrain C allocations or blocking; OOM inside C can abort the process.

### 3.2 Main hazards specific to libjpeg/libheif

- **setjmp/longjmp**: libultrahdr's helpers install a `jpeg_error_mgr` and use
  `setjmp`/`longjmp` (`jpegencoderhelper.cpp:83-90,147-151`;
  `jpegdecoderhelper.cpp:73,109-111,252-255`). FFI README:44-46 forbids an import
  returning twice (`setjmp`/`vfork`) and foreign code unwinding/jumping past a
  Rattle frame. A C shim must keep the `jmp_buf` and error manager entirely in
  its own stack frame, catch every libjpeg error there, and return a status
  code; it must never `longjmp` past the shim's return into Rattle. It also
  must override `error_exit` (libjpeg's default handler calls `exit`) so an
  error never exits the process under a `#[total]` axiom.
- **Stack**: default foreign stack allowance is 100 KiB (`FFI README:89`);
  `jpeg_compress_struct`/`jpeg_decompress_struct` plus row buffers may exceed
  that. Allocate structs/tables on the C heap (free before return), keep shim
  stack small, and raise `foreign_stack` in the binary rule if needed; a frame
  larger than the guard could skip it and corrupt memory
  (`THREAT_MODEL_DETAILS.md:258`).
- **Raw pointer/layout**: avoid raw pointers where possible; use slices and
  plain `#[repr(C)]` integer structs. Nothing checks struct layout against C
  (`THREAT_MODEL_DETAILS.md:75`); C and Rattle declarations must be kept in
  lockstep (compile check with a static assert in C on `sizeof`/offsets is a
  good defensive measure, but still not a proof).
- **Enum masking**: use `u32`/`bool`, never a C enum with stray high bits
  (`FFI README:25`).
- **Callbacks**: a verdict refuses imports whose header has a function pointer
  (`FFI README:172`), so no allocator/realloc callback can be passed to C.
  Design for caller-provided buffers and status codes only.
- **Threads/plugins**: libheif can load HEVC/AV1 plugins dynamically; plugin
  availability and output depend on the machine's installed codecs. Pin
  versions or treat absence/success as environmental conditions; error detail
  strings are not stable.

### 3.3 Axiom list for Option A (minimal)

If the shim is designed as below, the foreign verdict would list roughly:

```
uhdr::codecffi::jpeg_parse        // &[u8], &mut JpegHeaderInfo -> u32
uhdr::codecffi::jpeg_decode       // &[u8], &JpegHeaderInfo, u32, &mut [u8] -> u32
uhdr::codecffi::jpeg_encode       // ... planes/slices ..., &mut [u8], &mut u32 -> u32
uhdr::codecffi::heif_check        // &[u8] -> u32
uhdr::codecffi::heif_probe        // &[u8], &mut HeifProbeInfo, &mut [u8] -> u32
uhdr::codecffi::heif_route        // &[u8], &mut HeifRouteInfo -> u32
uhdr::codecffi::heif_decode       // &[u8], &HeifDecodeInfo, &mut [u8], ... -> u32
uhdr::codecffi::heif_encode       // descriptors + &mut [u8], &mut u32 -> u32
```

Every one is printed with its exact clause text and `#[total]` in
`*.verdict.axioms`; plus the existing logic axioms `Prim.Axiom.lem` and
`Prim.Axiom.ac`. Under Option A, "codec correctness" is *not* an axiom in this
list; only shape/contract/no-oob/totality are. Pixel semantics rest on trusted
libjpeg/libheif code + pinned-build differential tests.

---

## 4. Option B — pure-Rattle JPEG (DCT/Huffman) feasibility

### 4.1 Scope if taken literally

SPEC §0.1 item 10 (`SPEC.md:30-33`) asks for a Rattle-internal baseline JPEG
codec:

- encode: baseline, subsampling 4:4:4/4:2:2/4:2:0/4:0:0, quality→quantization
  tables, Huffman tables;
- decode: baseline + progressive, DRI/restart intervals, all subsamplings,
  EXIF/APPn marker parse/pass-through.

Matching libultrahdr's JPEG bytes/pixels requires reproducing libjpeg-turbo's
specific behavior, not just "a JPEG codec":

- `jpeg_set_defaults` baseline quant-table scaling (Annex K luminance/chrominance
  tables upscaled by quality, `jpeg_set_quality(..., TRUE)`), default standard
  Huffman tables, gain-map COM marker, and the `sample_factors` table;
- integer DCT (`JDCT_ISLOW`) forward and inverse, level shift, rounding/clamp,
  quantization arithmetic;
- libjpeg's chroma downsampling (box average) and fancy upsampling filter
  choices (`do_fancy_upsampling` default TRUE) for 4:2:2/4:2:0;
- planar raw-data YCbCr input row alignment/neutral padding (128) and arbitrary
  strides, output plane stride/ALIGN rules (`jpegencoderhelper.cpp:246-309`,
  `jpegdecoderhelper.cpp:319-397,522-576`);
- progressive scan script parsing, successive approximation, restart marker
  handling, corrupted-stream warning/error behavior (`setjmp` paths in
  libjpeg), output color-space conversion to RGB/RGBA or planar YCbCr;
- marker extraction semantics and offsets (`findMarkerPayloadOffset`, APP0/
  APP1/APP2/APP13), error classification into `UHDR_CODEC_ERROR`/`INVALID_PARAM`
  (notes/api-pipeline §6.3, §9.4 tests `jpegencoderhelper_test`,
  `jpegdecoderhelper_test`).

### 4.2 What specs/proofs would look like

- `specs/` would need pure functions over byte lists and pixel matrices for:
  - markers/SOF/SOS/quant/Huffman tables and progressive scans;
  - forward/inverse integer DCT blocks with exact rounding and clamps;
  - sampling/downsample/upsample filters (exact box/fancy rules);
  - Huffman encode/decode with bit-stream reader/writer (bounds and exhaustion);
  - output byte layout and plane strides;
  - error outcome mapping and malformed-stream behavior.
- Proofs would need:
  - decidable byte-level encoder function equals spec and produces valid
    markers/lengths; every read/write in bounds (especially progressive scans
    and restart intervals on untrusted files);
  - decoder total on arbitrary bytes (no panic, returns error on malformed),
    non-OOB; output equals libjpeg's output bit-exact if SPEC R1 applies;
  - roundtrip properties only within quantization-declared error for
    well-formed encodes (SPEC §3.2 R3 `SPEC.md:105`).
- Estimated effort (rough, not measured): baseline encoder ~1-2k lines Rattle +
  spec/proofs comparable or larger; baseline+progressive decoder ~2-4k lines +
  proofs; exact libjpeg parity work (fancy upsample, integer DCT rounding,
  error quirks) substantial; verifying bit operations and large loops in AnTT
  may hit proof time/memory limits. This is months of work rather than a small
  module, and must be re-derived for every libjpeg quirk.

### 4.3 Verdict on B

- Baseline pure-Rattle JPEG encode/decode is **possible in principle** and
  appealing for eliminating the largest codec axiom. But it is large, and
  progressive + exact parity is much larger than "implement a JPEG codec".
- Full HEIF/AVIF in pure Rattle (HEVC + AV1 **encoder and decoder** with
  transforms/prediction/entropy coding/rate control + ISOBMFF item graph) is
  **not realistic** for this project; those codecs are industrial-scale C/C++
  libraries. A "prove all functionality" goal that includes HEIF/AVIF write
  support cannot avoid FFI or a very large unproven scope.
- If the locked SPEC item 10 must stay literal, the project should budget P3
  as a large standalone workstream; if the final goal is total coverage with a
  defensible boundary, amend item 10 (see §8). Do not weaken proofs by pretending
  an FFI call is a proof of the encoder/decoder.

---

## 5. Option C — hybrid (recommended)

### 5.1 Shape

- **Pure Rattle (proved, unchanged scope):** API state machine and error
  mapping; buffer/size validation; marker/segment scanning and MPF strict/legacy
  checks; EXIF/XMP/ISO/ICC/Apple metadata; JPEGR container assembly/reordering;
  all pixel/color/transfer math; tone mapping; gain-map generation (one-pass/
  two-pass), sampling, LUTs, gain application; effects; raw RGB→YCbCr and YUV
  gamut conversion; alpha extraction; nclx/ICC byte construction; HEIF metadata
  fraction decode/validation; ISO metadata byte generation; structural probes
  over returned JPEG bytes; all bounds arithmetic.
- **C shim + FFI (trusted kernels only):** `ffi/codec_shim.c` (one small file,
  reviewed) wrapping libjpeg and libheif. It performs **only** header
  parse/decode/encode and container encode/decode; no gain-map math, no
  metadata parsing, no JPEGR assembly, no pixel loops. It owns all temporary C
  allocations inside one call and frees them before returning; it never returns
  a malloc'd pointer; it accepts and returns only slices/`#[repr(C)]` integer
  descriptors; it catches libjpeg errors with its own `setjmp` and returns
  codes (no exit/longjmp across Rattle).
- **Verified binary target:** produce at least one `rattle_binary` (e.g., a
  small proof driver or the eventual CLI follows the `bench` pattern) with
  `cc_deps = [":codec_shim"]`, `axioms = ["uhdr", "uhdr::codecffi::*"]` (or
  narrower paths), and record its `.verdict.axioms`. Keep `//:uhdr` a
  `rattle_library` with `cc_deps = [":codec_shim"]`; its theorem carries the
  foreign contracts as hypotheses; the binary verdict is where axioms are
  printed and checked against the allowed list. Do not mark `//:uhdr`
  `proved=False`; never depend on `bench`.

### 5.2 Consequences for proofs

- Unconditional (no foreign assumption): all pure-Rattle math/metadata/state
  proofs, all array/slice bounds in Rattle, all error-code branches, all
  post-conditions stated in terms of returned bytes shape/metadata/container
  invariants.
- Conditional on the typical shim axioms: totality of public functions (if
  foreign `#[total]`), safety of calling C with caller slices (if axiom says
  writes stay inside slice), header-info values used downstream (if Rattle
  validates them anyway, weaker), successful encode returns ≤ cap bytes,
  status/error mapping.
- Assumed, not proved: libjpeg/libheif implement JPEG/HEVC/AV1 as intended;
  no memory-safety bugs/OOB in C or libraries; no leaks that matter (Rattle
  proof doesn't bound C memory/time; OOM may abort); plugin availability;
  exact pixel/byte parity to libultrahdr (if same pinned libs + differential
  tests); ABI layout of `#[repr(C)]` structs and adapters/linker/libc/loader;
  thread-safety of shim/libs on all Rattle threads; no exit/unwind/float-mode
  change/stack overrun.
- Existing logic axioms (`Prim.Axiom.lem`, `Prim.Axiom.ac`) remain as today;
  the threat model notes Rattle doesn't prove consistency of classical axioms
  (`THREAT_MODEL_DETAILS.md:85-86`), but that is orthogonal.

### 5.3 Alternative if pure JPEG is mandated

Keep the same design but swap the JPEG kernel behind a trait-like pure Rattle
module later: first implement and prove baseline JPEG encode/decode in Rattle
(if budget allows), leave progressive/HEIF/AVIF behind FFI with an explicit
stage plan and amendments. This still needs an amendment for HEIF/AVIF (or
keeps them out of scope per §0.2), and does not avoid FFI for HEIF/AVIF. Do not
mix the two in a way that lets an FFI call silently stand in for a "pure
Rattle" claim without an amendment.

---

## 6. Recommended interface contracts

### 6.1 Design rules for the shim

1. **Memory-only signature**: every buffer is a Rattle slice (`&[u8]`,
   `&mut [u8]`); no raw-pointer ownership escapes; no malloc'd pointer return;
   no callbacks/function pointers in headers (verdict refuses them).
2. **Caller-sized output**: encoder takes `out: &mut [u8]` and `needed: &mut
   u32`; returns `0` on success with `needed.new = bytes written ≤
   length out.old`; returns nonzero error code on failure (including capacity
   `MEM_ERROR` with `needed` = required bytes and no partial output used).
   Rattle allocates/retries `Vec<u8>` in pure code and checks the returned
   bytes again with pure Rattle structural checks. `needed` is a plain `u32`
   (no ghost fields, no invariants).
3. **Raw header info out-params**: `#[repr(C)]` structs of plain `u32` fields;
   no enums/ghost fields/invariants in FFI structs (`FFI README:172` refuses
   them). C shim returns raw values; Rattle proves validation.
4. **All temporary allocation inside one call**: C shim mallocs/frees its
   libjpeg/libheif contexts/rows before returning; on error frees before
   returning; no static mutable state/global errors; safe under any threads.
5. **No exit/unwind**: setjmp/longjmp contained in shim frame, custom error
   manager, never crosses Rattle frame; shim stack small; raise `foreign_stack`
   if required.
6. **Version pinning and differential tests**: pin libjpeg-turbo/libheif builds
   and plugin availability; differential tests compare against libultrahdr for
   fixtures (sequences, random images, malformed truncations, sampling/quality
   grid). Document that equality is a pinned-build test property, not a
   theorem.

### 6.2 JPEG Rattle API and FFI sketch

Rattle-side (pure code above FFI, desired public shape):

```rattle
pub enum JpegDecodeMode { YCbCrPlanar, RgbOrRgba }

#[derive(Clone, Copy)]
pub struct RawImage {
    // existing descriptor shape: w, h, fmt, cg, ct, range, planes/strides
    ...
}

pub fn decode_jpeg(bytes: &[u8], mode: JpegDecodeMode) -> Option<DecodedImage>
    // total; None on invalid/parse/decode error; Some only after pure-Rattle
    // header validation and exact-size output allocation
    ensures { ... }
{
    // 1. FFI header parse into JpegHeaderInfo.
    // 2. Pure Rattle validate_header(info) -> []bounds, components, sampling
    //    (mirroring jpegdecoderhelper.cpp:298-397); reject on failure.
    // 3. Compute exact output byte span in pure Rattle (overflow-free).
    // 4. Allocate Vec<u8> of that span; call FFI decode with slice.
    // 5. Map FFI status to error; pure Rattle checks returned span/shape.
}

pub fn encode_jpeg(
    img: &RawImage,
    quality: u32,
    icc: &[u8],
) -> Option<Vec<u8>>
    // total; None on invalid format/geometry/quality or shim error;
    // Some(bytes) only if shim wrote within capacity and pure Rattle
    // structural check sees a well-formed JPEG envelope (SOI...EOI, markers
    // length-consistent) and output len = reported count.
{
    // Pure Rattle: validate fmt/subsampling/geometry/strides; compute row
    // spans; convert RGB→YCbCr etc as libultrahdr pipeline requires.
    // Call FFI encode with planes/strides/quality/icc/out/needed.
    // Retry/grow out on ENOSPC; return owned Vec.
}
```

FFI declarations (status `u32`, 0 = `UHDR_CODEC_OK`; codes for invalid param,
mem error, generic error; exact numeric mapping defined in `specs/`):

```rattle
unsafe extern "C" {
    #[total]
    pub safe fn uhdr_jpeg_parse(
        input: &[u8],
        info: &mut JpegHeaderInfo,
    ) -> u32
        requires { 2 ≤ length input.now }
        ensures { result ≡ 0 → (length input.now = length input.old) }; // shape only
        // info fields are raw u32 outputs; Rattle validates them afterward.

    #[total]
    pub safe fn uhdr_jpeg_decode(
        input: &[u8],
        info: &JpegHeaderInfo,
        mode: u32,              // 0 = YCbCr planar, 1 = RGB/RGBA
        out: &mut [u8],
    ) -> u32
        requires { 2 ≤ length input.now × mode ≤ 1 ×
                   length out.old ≥ jpeg_span info.now mode }
        ensures { result ≡ 0 → (length out.new ≡ length out.old) }; // writes only within slice
        // success: exactly jpeg_span bytes meaningful; caller checks shape.

    #[total]
    pub safe fn uhdr_jpeg_encode(
        fmt: u32, width: u32, height: u32, quality: u32,
        y: &[u8], y_stride: u32,
        u: &[u8], u_stride: u32,
        v: &[u8], v_stride: u32,
        icc: &[u8],
        out: &mut [u8],
        needed: &mut u32,
    ) -> u32
        requires {
            0 ≤ quality × quality ≤ 100 ×
            3 ≤ width × 3 ≤ height × width ≤ 8192 × height ≤ 8192 ×
            jpeg_valid_fmt fmt ×
            plane_span_ok y.now y_stride format_plane_width ... × ...
        }
        ensures {
            (result ≡ 0) →
                (needed.new ≤ length out.old × 0 < needed.new)
            // bytes actually written are the first needed.new bytes; shape
            // checked by pure Rattle; on failure no guarantee on out contents
        };
}
```

`JpegHeaderInfo` (`#[repr(C)]`, all `u32` fields; C must match field order):

```rust
struct JpegHeaderInfo {
    width: u32, height: u32, num_components: u32,
    max_h_samp: u32, max_v_samp: u32,
    h_samp: [u32; 3], v_samp: [u32; 3],
    plane_width: [u32; 3], plane_height: [u32; 3],
    color_space: u32, out_fmt: u32,
}
```

For encode, note `raw_data_in` style YCbCr planes can be passed as three slice
parameters with explicit strides (slices already carry lengths; C shim uses
row limits/copies to handle stride > image width and pad; the `requires` says
slice length covers `stride * plane_rows` and pure Rattle proves that at call
site). If RGB888 is passed as a single slice with `stride`, either add a
separate `rgb: &[u8]`/`rgb_stride: u32` overload or define format-specific
fields; keep formatting in one shim entry point with format code.

What the FFI `ensures` can honestly say for `uhdr_jpeg_decode` about bytes: at
most “on success the shim wrote only within the slice and reports success/error
code”; it **cannot** say the pixel values are correct without a JPEG spec
function/axiom. Rattle can check dimensions/format consistency and output
length (`out.new` length unchanged, index bounds) via pure code. If a formal
pixel claim is desired later, define `decodeJpegSpec` in `specs/` and state an
axiom `ensures { out.new ≡ decodeJpegSpec input.now ... }`, knowing it is a
trust assumption about libjpeg; do not present it as a proven codec theorem.

### 6.3 HEIF/AVIF Rattle API and FFI sketch

A coarse memory-only libheif wrapper (because libheif container/item graph is
large; keep color math/alpha extraction/nclx mapping pure Rattle where feasible):

```rust
#[repr(C)]
pub struct HeifProbeInfo {
    pub width: u32, pub height: u32,
    pub gainmap_width: u32, pub gainmap_height: u32,
    pub gainmap_components: u32,   // 1 or 3
    pub metadata_size: u32,
    pub primary_ok: u32,
}

#[repr(C)]
pub struct HeifRouteInfo {
    pub supported: u32,            // 0/1 routing predicate result
    pub reason_code: u32,          // optional bucket for diagnostics
    pub primary_format: u32, pub gainmap_format: u32,
    // raw flags for layout/alpha/direct-coded checks
}

#[repr(C)]
pub struct HeifColorInfo {
    pub primaries: u32, pub transfer: u32, pub matrix: u32, pub full_range: u32,
}

#[repr(C)]
pub struct HeifImageDesc<'a> { // or separate slice params; C layout must match
    pub y: &'a [u8], pub cb: &'a [u8], pub cr: &'a [u8],
    pub width: u32, pub height: u32,
    pub chroma: u32, pub alpha: &'a [u8], pub has_alpha: u32,
}
```

```rattle
unsafe extern "C" {
    #[total]
    pub safe fn uhdr_heif_check_filetype(input: &[u8]) -> u32; // 0 no, 1 maybe, 2 yes

    #[total]
    pub safe fn uhdr_heif_probe(
        input: &[u8],
        info: &mut HeifProbeInfo,
        meta_out: &mut [u8],
    ) -> u32
        requires { 2 ≤ length input.now }
        ensures { result ≡ 0 → (length meta_out.new ≡ length meta_out.old) };
        // metadata bytes copied into meta_out when metadata_size ≤ len;
        // otherwise error code; pure Rattle decodes fractions/validates.

    #[total]
    pub safe fn uhdr_heif_route(
        input: &[u8],
        info: &mut HeifRouteInfo,
    ) -> u32;

    #[total]
    pub safe fn uhdr_heif_decode(
        input: &[u8],
        info: &HeifDecodeInfo,
        out_base: &mut [u8],       // interleaved RGBA8888 or planar output
        out_gain: &mut [u8],       // optional mono/RGBA gain map
        want_gainmap: u32,
        out_base_color: &mut HeifColorInfo,
        out_gain_color: &mut HeifColorInfo,
    ) -> u32
        requires { length out_base.old ≥ base_span info.now × ... }
        ensures { result ≡ 0 → (length out_base.new ≡ length out_base.old) };

    #[total]
    pub safe fn uhdr_heif_encode(
        codec: u32,                // 0 HEVC/HEIF, 1 AV1/AVIF
        base: &HeifImageDesc,      // Y/Cb/Cr planes, dims, chroma, alpha slice
        gainmap: &HeifImageDesc,   // mono or YCbCr420 planes
        iso_metadata: &[u8],       // Rattle-encoded ISO 21496-1 bytes
        exif: &[u8],
        base_icc: &[u8],
        base_nclx: &HeifColorInfo,
        gain_nclx: &HeifColorInfo,
        hdr_nclx: &HeifColorInfo,
        base_quality: u32, gain_quality: u32,
        out: &mut [u8], needed: &mut u32,
    ) -> u32
        requires { valid dims/formats × quality ≤ 100 × ... }
        ensures { result ≡ 0 → (needed.new ≤ length out.old) };
}
```

The Rattle public wrappers would mirror libultrahdr:

```rattle
pub fn probe_heif(bytes: &[u8]) -> Option<HeifProbeResult>
pub fn decode_heif(bytes: &[u8], out_cfg: ...) -> Option<DecodedHeif>
pub fn encode_heif(img: &RawImage, meta: &GainMapMetaReal, quality: &Quality, codec: HeifCodec) -> Option<Vec<u8>>
```

As with JPEG: pure Rattle does header/metadata validation, color/aspect
mapping, alpha extraction, raw RGB→YCbCr gain-map conversion if chosen, ISO
metadata serialization, and post-decode gain-map application; the shim does
libheif context/encode/decode/container writing. The wide libheif API (see §1.3
list) means the shim is larger than the JPEG one, but still contains no
libultrahdr math/state. Plugin absence returns error codes mapped by Rattle;
behavior under plugin presence is environmental.

---

## 7. What remains provable vs assumed (summary)

| Area | Status under Option C | Depends on |
|---|---|---|
| State machine, argument validation, error precedence/codes | proved pure Rattle | none (existing) |
| Metadata ISO/EXIF/XMP/Apple/ICC parsing & serialization | proved pure Rattle | existing math axioms `lem/ac` |
| JPEGR container assembly, marker reorder, MPF writer/parser | proved pure Rattle | none beyond inputs |
| Pixel/color/gain-map/tone-map/effects math and bounds | proved pure Rattle | existing math axioms |
| Public function totality/no panic | proved *conditional* on `#[total]` shim axioms | foreign axioms |
| FFI call writes only inside slice / returns status | assumed by shim `ensures`; verdict prints it | foreign axiom |
| Header dims/comps/sampling validation downstream | proved Rattle validation of returned raw fields; shim must return them | foreign shape axiom + Rattle proof |
| Encoded output structural envelope (SOI/EOI/marker lengths) | proved Rattle post-check on returned bytes | foreign write-bound axiom |
| Codec pixel values / JPEG/HEVC/AV1 correctness / roundtrip | **not proved**; trusted lib code + differential tests pinned to build | trust + tests |
| FFI layout/ABI, adapters, linker, libc/loader, plugins | **trusted** | Rattle threat model with foreign code |
| No OOB/UB in C shim/libjpeg/libheif; no exit/unwind/stack overrun | **assumed** by axioms/trust; fuzz/C review/tests mitigate | not a proof |
| Determinism, threading, no leakage, OOM behavior inside C | **not proved**; contract must hold on all threads; Rattle model doesn't see foreign allocations | tests + design |

The existing `notes/api-pipeline.md` §2-§8 lists the exact pure-Rattle behavior
and tests to preserve; codec differences are confined to the kernel results
above. `notes/perf-plan.md` notes the `ping`/bench split: bench is
`proved=False` only for performance and must not be treated as evidence; the
real proof target stays `//:uhdr` plus a new verified `rattle_binary` for the
FFI axioms.

---

## 8. Impact on the locked SPEC

`SPEC.lock.md` v1 fixes `SPEC.md` sha256
`8afef01d48a072482accb5532e16730e958c8e0b1319828fe391b082f3a9657e` and says
"SPEC.md is frozen. Any change requires a new file under `amendments/NNN-*.md`;
do not edit SPEC.md or this file." `SPEC.lock.md` rule (lines 13-14). No
amendments exist yet. This note makes **no** edits to `SPEC.md`,
`SPEC.lock.md`, `src/`, `specs/`, `proofs/`, or `BUILD.bazel`.

If Option C is adopted, amendments are required:

1. **`amendments/001-codec-ffi-boundary.md`** — changes §0.1 item 10 and §3.2:
   - Replace/augment "baseline JPEG codec in Rattle" with the explicit hybrid
     boundary: pure-Rattle codec-adjacent logic + C shim/libjpeg kernels behind
     the listed `extern "C"` contracts. Record that this supersedes a strict
     pure-Rattle baseline JPEG implementation unless a later amendment restores
     it; if the owners insist on pure Rattle for JPEG, do **not** make this
     amendment and drop libjpeg FFI for JPEG (see Option B cost) while HEIF/AVIF
     remains separate.
   - Adjust §3.2 R1/R3 (`SPEC.md:92`, `:105`) wording: exact byte/equality claims
     apply to Rattle-produced metadata/container bytes; codec payload bytes are
     compared to the pinned libjpeg/libheif build and covered by differential
     tests, not proven equal in Rattle. Roundtrip claims are conditional /
     test-level; no false axiom `decode∘encode = identity` for lossy JPEG.
   - Add a new codec-boundary section/table listing every foreign contract
     signature, its `requires`/`ensures`, `#[total]` assumption, every axiom
     path to list in the binary rule (`axioms = ["uhdr", ...]`), the fact that
     verdicts are conditional/MIR-only, and the trusted set (shim, libjpeg/
     libheif, plugins, linker, libc). Update S1 (totality) to state "total
     provided the listed foreign totality axioms hold"; note S5/S7 bounds for
     untrusted inputs include the shim's memory-safety assumption.
   - Add build rules: `//:uhdr` (proved `rattle_library`) gains `cc_deps =
     [":codec_shim"]`; a verified `rattle_binary` with the foreign axioms is
     required to produce the final guarantee; `proved=False` remains only bench.
2. **`amendments/002-heif-avif-scope.md`** — changes §0.2 item 1 and §7 item 4
   (`SPEC.md:36-37`, `:148`):
   - Bring HEIF/AVIF into scope if "cover ALL functionality incl codec paths"
     is the final goal: API-0/API-1 encode, probe/decode, strict routing
     (`inspect_gainmap_image`) via libheif behind the §6.3 boundary; API-2/3/4
     remain `UNSUPPORTED_FEATURE` as in libultrahdr.
   - Specify libheif/HEVC/AV1 plugin availability as build/runtime conditions;
     error mapping and metadata (ISO 21496-1) / nclx / alpha behavior per
     notes/api-pipeline §5.8, §6.4, §8.4; no pure-Rattle HEVC/AV1 claim.
   - If owners do not want HEIF/AVIF in scope, keep §0.2 exclusion and record
     the resulting permanent coverage gap in the final report instead of
     silently claiming all functionality.
3. **Version/parity appendix** (could be in amendment 001 or its own
   `amendments/003-codec-versions.md`):
   - Pin libjpeg-turbo/libheif versions and plugin environment used for
     differential tests; state error `detail` strings are not spec-stable
     (codes/behavior are), and `UHDR_MAX_DIMENSION`/compile flags are spec
     parameters (`SPEC.md` §7.5).
   - Record that `#[repr(C)]` layouts are trusted to match C (Rattle prints
     reliance, does not verify), and `foreign_stack` sizing requirement for
     the shim/binary rule.

Until amendments are accepted, the locked SPEC still says pure-Rattle baseline
JPEG and HEIF out of scope; implementing FFI without amendments would silently
contradict a locked requirement (proof weakening / scope drift). State clearly
in the final delivery which path is chosen.

---

## 9. Practical next steps (if Option C approved)

1. Write the amendments above and get them acknowledged (do not edit locked
   files).
2. Add `ffi/codec_shim.c` as a small C library and `src/codecffi.rt` with the
   exact `unsafe extern "C"` block; extend `BUILD.bazel` with a `cc_library`
   and `cc_deps` on `//:uhdr`; add a verified `rattle_binary` target with
   `axioms` so the axioms are printed/written; keep `bench` unproved.
3. Implement the Rattle wrappers (`decode_jpeg`, `encode_jpeg`, `probe_heif`,
   `decode_heif`, `encode_heif`) with pure validation, allocation and structural
   checks; prove their contracts conditional on the shim axioms; keep all
   existing pure proofs intact.
4. Differential-test against pinned libultrahdr/libjpeg-turbo/libheif fixtures
   (notes §9.4) plus malformed/truncated inputs, multithreaded calls, and
   plugin-missing cases; record results as tests (not proof claims).
5. Re-run `bazel build //:uhdr` under the repo convention and the verified
   binary target; inspect `*.verdict.axioms` for exact printed clauses and
   ensure no `extern "C" fn` exports/pointers are used in proved code.
