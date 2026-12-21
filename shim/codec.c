/* Codec FFI shim (amendment 001).
 *
 * Contains a pure-C bounded JPEG SOI/SOF header probe plus the real
 * libjpeg-turbo 2.1.5 (JPEG_LIB_VERSION 80, libjpeg.so.8) decode/encode
 * kernel.  Development headers are vendored under third_party/jpeg (extracted
 * from Ubuntu noble libjpeg-turbo8-dev 2.1.5-2ubuntu2) and the host runtime
 * soname is linked with -l:libjpeg.so.8; no system apt install is needed.
 *
 * Contract shape (amendments/001-codec-ffi-boundary.md §3):
 *   - memory-only, caller-provided buffers, no pointers escape;
 *   - statuses are SHIM_OK=0, SHIM_CODEC_ERROR=1, SHIM_INVALID_PARAM=3,
 *     SHIM_MEM_ERROR=4 (4 = output capacity too small, needed in out_len/
 *     out_written);
 *   - per-call libjpeg error handler/setjmp stays inside the C frame, overrides
 *     error_exit (no exit) and silences stderr output; no longjmp across Rattle;
 *   - libjpeg structs/row/destination buffers live on the C heap and are freed
 *     before return; no global mutable state;
 *   - struct layouts stay in lockstep with Rattle JpegHeaderInfo and
 *     JpegDecodeDims via C _Static_asserts (advisory, not proof).
 */

#include <limits.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <jpeglib.h>
#include <jerror.h>

enum {
    SHIM_OK = 0,
    SHIM_CODEC_ERROR = 1,
    SHIM_INVALID_PARAM = 3,
    SHIM_MEM_ERROR = 4,
};

#define SHIM_MAX_DIM 8192u
#define SHIM_OUT_FMT_RGBA8888 3u /* uhdr_img_fmt_t 32bppRGBA8888 */
#define SHIM_OUT_FMT_GRAY8 2u    /* uhdr_img_fmt_t 8bppYCbCr400 */
#define SHIM_OUT_FMT_YCBCR444 6u /* uhdr_img_fmt_t 24bppYCbCr444 */
#define SHIM_OUT_FMT_YCBCR420 1u /* uhdr_img_fmt_t 12bppYCbCr420 */
#define SHIM_OUT_FMT_YCBCR422 7u /* uhdr_img_fmt_t 16bppYCbCr422 */
#define SHIM_OUT_FMT_YCBCR440 8u /* uhdr_img_fmt_t 16bppYCbCr440 */
#define SHIM_OUT_FMT_YCBCR411 9u /* uhdr_img_fmt_t 12bppYCbCr411 */
#define SHIM_OUT_FMT_YCBCR410 10u /* uhdr_img_fmt_t 10bppYCbCr410 */
#define SHIM_OUT_FMT_RGB888 11u /* uhdr_img_fmt_t 24bppRGB888 */

typedef struct ShimJpegHeaderInfo {
    uint32_t width;
    uint32_t height;
    uint32_t num_components;
    uint32_t max_h_samp;
    uint32_t max_v_samp;
    uint32_t h_samp[3];
    uint32_t v_samp[3];
    uint32_t plane_width[3];
    uint32_t plane_height[3];
    uint32_t color_space;
    uint32_t out_fmt;
} ShimJpegHeaderInfo;

/* Advisory layout checks (trusted reliance, not a proof). */
_Static_assert(sizeof(ShimJpegHeaderInfo) == 76, "JpegHeaderInfo size mismatch");
_Static_assert(offsetof(ShimJpegHeaderInfo, num_components) == 8, "field offset");
_Static_assert(offsetof(ShimJpegHeaderInfo, max_h_samp) == 12, "field offset");
_Static_assert(offsetof(ShimJpegHeaderInfo, max_v_samp) == 16, "field offset");
_Static_assert(offsetof(ShimJpegHeaderInfo, h_samp) == 20, "field offset");
_Static_assert(offsetof(ShimJpegHeaderInfo, v_samp) == 32, "field offset");
_Static_assert(offsetof(ShimJpegHeaderInfo, plane_width) == 44, "field offset");
_Static_assert(offsetof(ShimJpegHeaderInfo, plane_height) == 56, "field offset");
_Static_assert(offsetof(ShimJpegHeaderInfo, color_space) == 68, "field offset");
_Static_assert(offsetof(ShimJpegHeaderInfo, out_fmt) == 72, "field offset");

/* 1 iff the slice starts with JPEG SOI (FF D8); 0 otherwise. */
uint32_t shim_jpeg_soi_ok(const uint8_t *input, size_t len) {
    if (input == NULL || len < 2) {
        return 0;
    }
    return (input[0] == 0xFF && input[1] == 0xD8) ? 1 : 0;
}

/* Parse the first SOF marker of a JPEG stream.
 *
 * Returns 0 on success (raw header fields written to info), 1 on malformed/
 * unsupported marker structure, or 3 for a rejected call (null info or
 * len < 2).  Never reads outside input[0..len) and never writes outside
 * *info.  out_fmt is left 0: libjpeg decode format selection is not wired.
 */
uint32_t shim_jpeg_parse(const uint8_t *input, size_t len,
                         ShimJpegHeaderInfo *info) {
    if (info == NULL) {
        return SHIM_INVALID_PARAM;
    }
    memset(info, 0, sizeof(*info));
    if (input == NULL || len < 2) {
        return SHIM_INVALID_PARAM;
    }
    if (input[0] != 0xFF || input[1] != 0xD8) {
        return SHIM_CODEC_ERROR;
    }

    size_t pos = 2;
    while (pos < len) {
        if (input[pos] != 0xFF) {
            return SHIM_CODEC_ERROR;
        }
        while (pos < len && input[pos] == 0xFF) {
            pos++;
        }
        if (pos >= len) {
            return SHIM_CODEC_ERROR;
        }
        uint8_t marker = input[pos++];
        if (marker == 0xD9 || marker == 0xDA) {
            /* EOI or SOS before any SOF. */
            return SHIM_CODEC_ERROR;
        }
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) {
            /* Standalone markers (TEM, RSTn, SOI). */
            continue;
        }
        if (pos + 2 > len) {
            return SHIM_CODEC_ERROR;
        }
        uint32_t seg_len = ((uint32_t)input[pos] << 8) | input[pos + 1];
        if (seg_len < 2) {
            return SHIM_CODEC_ERROR;
        }
        size_t seg_end = pos + seg_len;
        if (seg_end > len) {
            return SHIM_CODEC_ERROR;
        }

        /* SOF markers: C0..CF except DHT (C4), JPG (C8), DAC (CC). */
        if (marker >= 0xC0 && marker <= 0xCF
            && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            const uint8_t *payload = input + pos + 2;
            size_t payload_len = seg_len - 2;
            if (payload_len < 6) {
                return SHIM_CODEC_ERROR;
            }
            uint32_t width = ((uint32_t)payload[3] << 8) | payload[4];
            uint32_t height = ((uint32_t)payload[1] << 8) | payload[2];
            uint32_t nc = payload[5];
            if (width == 0 || height == 0 || nc < 1 || nc > 3) {
                return SHIM_CODEC_ERROR;
            }
            if (payload_len < 6 + 3 * nc) {
                return SHIM_CODEC_ERROR;
            }

            uint32_t hs[3] = {0, 0, 0};
            uint32_t vs[3] = {0, 0, 0};
            uint32_t max_h = 0, max_v = 0;
            for (uint32_t i = 0; i < nc; i++) {
                uint8_t hv = payload[6 + 3 * i + 1];
                hs[i] = (uint32_t)(hv >> 4);
                vs[i] = (uint32_t)(hv & 0x0F);
                if (hs[i] == 0 || vs[i] == 0) {
                    return SHIM_CODEC_ERROR;
                }
                if (hs[i] > max_h) max_h = hs[i];
                if (vs[i] > max_v) max_v = vs[i];
            }

            info->width = width;
            info->height = height;
            info->num_components = nc;
            info->max_h_samp = max_h;
            info->max_v_samp = max_v;
            for (uint32_t i = 0; i < nc; i++) {
                info->h_samp[i] = hs[i];
                info->v_samp[i] = vs[i];
                /* Ceiling scaling mirroring libjpeg's downsampled plane size. */
                info->plane_width[i] =
                    (width * hs[i] + max_h - 1) / max_h;
                info->plane_height[i] =
                    (height * vs[i] + max_v - 1) / max_v;
            }
            /* JCS_GRAYSCALE=1, JCS_YCbCr=3 for 3 components. */
            info->color_space = (nc == 1) ? 1 : 3;
            info->out_fmt = 0;
            return SHIM_OK;
        }
        pos = seg_end;
    }
    return SHIM_CODEC_ERROR;
}

/* ---- Real libjpeg-turbo 8 decode/encode kernel (amendment 001 §3) -------- */

/* Rattle-visible dims record: width, height, num_components, out_fmt.
 * Passed as a 4-word uint32_t pointer; layout asserted against the struct the
 * Rattle side declares as `#[repr(C)] pub struct JpegDecodeDims`. */
typedef struct ShimJpegDecodeDims {
    uint32_t width;
    uint32_t height;
    uint32_t num_components;
    uint32_t out_fmt;
} ShimJpegDecodeDims;

_Static_assert(sizeof(ShimJpegDecodeDims) == 16, "decode dims size mismatch");
_Static_assert(offsetof(ShimJpegDecodeDims, height) == 4, "dim field offset");
_Static_assert(offsetof(ShimJpegDecodeDims, num_components) == 8, "dim field offset");
_Static_assert(offsetof(ShimJpegDecodeDims, out_fmt) == 12, "dim field offset");

/* Rattle-visible planar decode geometry record (40 bytes -> extended with
 * per-plane byte counts = 52 bytes).  Matches
 * `#[repr(C)] JpegPlanarDims` on the Rattle side. */
typedef struct ShimJpegPlanarDims {
    uint32_t width;
    uint32_t height;
    uint32_t num_components;
    uint32_t out_fmt;
    uint32_t y_stride;
    uint32_t y_rows;
    uint32_t u_stride;
    uint32_t u_rows;
    uint32_t v_stride;
    uint32_t v_rows;
    uint32_t y_bytes;
    uint32_t u_bytes;
    uint32_t v_bytes;
} ShimJpegPlanarDims;

_Static_assert(sizeof(ShimJpegPlanarDims) == 52, "planar dims size mismatch");
_Static_assert(offsetof(ShimJpegPlanarDims, out_fmt) == 12, "planar field offset");
_Static_assert(offsetof(ShimJpegPlanarDims, y_stride) == 16, "planar field offset");
_Static_assert(offsetof(ShimJpegPlanarDims, y_bytes) == 40, "planar field offset");
_Static_assert(offsetof(ShimJpegPlanarDims, v_bytes) == 48, "planar field offset");

/* Per-call libjpeg error manager.  The jump buffer lives inside the same
 * heap-allocated per-call context and is only ever longjmp'd within this C
 * frame; error_exit never calls exit and no jump crosses a Rattle frame. */
typedef struct ShimErrMgr {
    struct jpeg_error_mgr pub; /* must stay first: cast from cinfo->err */
    jmp_buf jump;
} ShimErrMgr;

static void shim_error_exit(j_common_ptr cinfo) {
    ShimErrMgr *err = (ShimErrMgr *)cinfo->err;
    longjmp(err->jump, 1);
}

static void shim_output_message(j_common_ptr cinfo) {
    (void)cinfo; /* silence libjpeg's stderr message printing */
}

static void shim_emit_message(j_common_ptr cinfo, int level) {
    (void)cinfo;
    (void)level; /* silence libjpeg warnings; status code reports failure */
}

typedef struct ShimDecodeCtx {
    struct jpeg_decompress_struct cinfo;
    ShimErrMgr err;
    int created;
    unsigned char *rowbuf;
    JOCTET *icc_buf;
    unsigned char *scratch[2];
    JSAMPROW rawrows[3][32];
    JSAMPARRAY rawimg[3];
} ShimDecodeCtx;

static void shim_decode_cleanup(ShimDecodeCtx *ctx) {
    if (ctx->created) {
        jpeg_destroy_decompress(&ctx->cinfo);
        ctx->created = 0;
    }
    free(ctx->rowbuf);
    ctx->rowbuf = NULL;
    free(ctx->icc_buf);
    ctx->icc_buf = NULL;
    free(ctx->scratch[0]);
    ctx->scratch[0] = NULL;
    free(ctx->scratch[1]);
    ctx->scratch[1] = NULL;
    free(ctx);
}

/* Probe a complete JPEG stream with libjpeg's own header parser and fill the
 * Rattle-visible JpegHeaderInfo.  This is a libjpeg-backed alternative to the
 * pure-C marker walker `shim_jpeg_parse`; both are kept because the tiny
 * header-only fixture lacks SOS and is only accepted by the marker walker.
 * Returns 0 on success, 1 on libjpeg/malformed-header errors or C heap
 * failure, 3 on rejected calls (null info, null data or len < 2).  Width and
 * height are restricted to 1..8192 and components to {1,3} like the decoders.
 * Raw fields written on success: width, height, num_components (libjpeg
 * source component count), max/component sampling factors, ceiling-scaled
 * plane dimensions, color_space = libjpeg JCS enum value (1 gray, 3 YCbCr,
 * 2 RGB, ...), and out_fmt = 0. */
uint32_t shim_jpeg_probe_libjpeg(const uint8_t *data, size_t len,
                                 ShimJpegHeaderInfo *info) {
    if (info == NULL) {
        return SHIM_INVALID_PARAM;
    }
    memset(info, 0, sizeof(*info));
    if (data == NULL || len < 2) {
        return SHIM_INVALID_PARAM;
    }
    if (len > (size_t)ULONG_MAX) {
        return SHIM_INVALID_PARAM;
    }

    ShimDecodeCtx *ctx = (ShimDecodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_decompress(&ctx->cinfo);
    ctx->created = 1;
    jpeg_mem_src(&ctx->cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&ctx->cinfo, TRUE) != JPEG_HEADER_OK) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t w = (uint32_t)ctx->cinfo.image_width;
    uint32_t h = (uint32_t)ctx->cinfo.image_height;
    uint32_t nc = (uint32_t)ctx->cinfo.num_components;
    if (w < 1 || w > SHIM_MAX_DIM || h < 1 || h > SHIM_MAX_DIM
        || (nc != 1 && nc != 3) || ctx->cinfo.comp_info == NULL) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t hs[3] = {0, 0, 0};
    uint32_t vs[3] = {0, 0, 0};
    uint32_t max_h = 0, max_v = 0;
    for (uint32_t i = 0; i < nc; i++) {
        hs[i] = (uint32_t)ctx->cinfo.comp_info[i].h_samp_factor;
        vs[i] = (uint32_t)ctx->cinfo.comp_info[i].v_samp_factor;
        if (hs[i] < 1 || hs[i] > 4 || vs[i] < 1 || vs[i] > 4) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
        if (hs[i] > max_h) max_h = hs[i];
        if (vs[i] > max_v) max_v = vs[i];
    }

    info->width = w;
    info->height = h;
    info->num_components = nc;
    info->max_h_samp = max_h;
    info->max_v_samp = max_v;
    for (uint32_t i = 0; i < nc; i++) {
        info->h_samp[i] = hs[i];
        info->v_samp[i] = vs[i];
        info->plane_width[i] = (w * hs[i] + max_h - 1) / max_h;
        info->plane_height[i] = (h * vs[i] + max_v - 1) / max_v;
    }
    info->color_space = (uint32_t)ctx->cinfo.jpeg_color_space;
    info->out_fmt = 0;

    shim_decode_cleanup(ctx);
    return SHIM_OK;
}

/* Decode any baseline/extended JPEG into packed RGBA8888 (libjpeg-turbo
 * JCS_EXT_RGBA): grayscale sources are expanded to RGB with alpha 255,
 * 3-component sources are converted YCbCr->RGB with alpha 255.  out_dims is
 * zeroed on entry and filled with {width, height, num_components, out_fmt=3}.
 * Returns SHIM_OK=0 with *out_written = 4*width*height <= out_cap, or
 * SHIM_MEM_ERROR=4 with *out_written = required bytes > out_cap and dims
 * filled; 1 on libjpeg/malformed-header errors or C heap failure; 3 on null /
 * short inputs.  No write goes past out_buf[0..out_cap).  All C allocations
 * are freed before return. */
uint32_t shim_jpeg_decode_rgba8888(const uint8_t *data, size_t len,
                                   uint32_t *out_dims,
                                   uint8_t *out_buf, size_t out_cap,
                                   uint32_t *out_written) {
    if (out_dims == NULL || out_written == NULL) {
        return SHIM_INVALID_PARAM;
    }
    memset(out_dims, 0, sizeof(ShimJpegDecodeDims));
    *out_written = 0;
    if (data == NULL || len < 2 || out_buf == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (len > (size_t)ULONG_MAX) {
        return SHIM_INVALID_PARAM;
    }

    ShimDecodeCtx *ctx = (ShimDecodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_decompress(&ctx->cinfo);
    ctx->created = 1;
    jpeg_mem_src(&ctx->cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&ctx->cinfo, TRUE) != JPEG_HEADER_OK) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t w = (uint32_t)ctx->cinfo.image_width;
    uint32_t h = (uint32_t)ctx->cinfo.image_height;
    uint32_t nc = (uint32_t)ctx->cinfo.num_components;
    if (w < 1 || w > SHIM_MAX_DIM || h < 1 || h > SHIM_MAX_DIM
        || (nc != 1 && nc != 3)) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint64_t need64 = (uint64_t)4 * (uint64_t)w * (uint64_t)h;
    uint32_t need = (uint32_t)need64;
    out_dims[0] = w;
    out_dims[1] = h;
    out_dims[2] = nc;
    out_dims[3] = SHIM_OUT_FMT_RGBA8888;
    if ((uint64_t)out_cap < need64) {
        *out_written = need;
        shim_decode_cleanup(ctx);
        return SHIM_MEM_ERROR;
    }

    ctx->cinfo.out_color_space = JCS_EXT_RGBA;
    ctx->cinfo.dct_method = JDCT_ISLOW;
    ctx->cinfo.do_fancy_upsampling = TRUE;
    jpeg_start_decompress(&ctx->cinfo);
    if ((uint32_t)ctx->cinfo.output_width != w
        || (uint32_t)ctx->cinfo.output_height != h
        || ctx->cinfo.output_components != 4) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    size_t row_bytes = (size_t)w * 4;
    while (ctx->cinfo.output_scanline < ctx->cinfo.output_height) {
        JSAMPROW row = out_buf + (size_t)ctx->cinfo.output_scanline * row_bytes;
        if (jpeg_read_scanlines(&ctx->cinfo, &row, 1) != 1) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
    }
    jpeg_finish_decompress(&ctx->cinfo);
    shim_decode_cleanup(ctx);
    *out_written = need;
    return SHIM_OK;
}

/* Decode any baseline/extended JPEG into packed 24bpp RGB888 (libjpeg-turbo
 * JCS_RGB): grayscale sources are expanded to RGB, 3-component sources are
 * converted YCbCr->RGB.  out_dims is zeroed on entry and filled with
 * {width, height, source num_components, out_fmt=11 (24bppRGB888)}.  Returns
 * SHIM_OK=0 with *out_written = 3*width*height <= out_cap, or
 * SHIM_MEM_ERROR=4 with *out_written = required bytes > out_cap and dims
 * filled; 1 on libjpeg/malformed-header errors or C heap failure; 3 on null /
 * short inputs.  No write goes past out_buf[0..out_cap).  All C allocations
 * are freed before return. */
uint32_t shim_jpeg_decode_rgb888(const uint8_t *data, size_t len,
                                 uint32_t *out_dims,
                                 uint8_t *out_buf, size_t out_cap,
                                 uint32_t *out_written) {
    if (out_dims == NULL || out_written == NULL) {
        return SHIM_INVALID_PARAM;
    }
    memset(out_dims, 0, sizeof(ShimJpegDecodeDims));
    *out_written = 0;
    if (data == NULL || len < 2 || out_buf == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (len > (size_t)ULONG_MAX) {
        return SHIM_INVALID_PARAM;
    }

    ShimDecodeCtx *ctx = (ShimDecodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_decompress(&ctx->cinfo);
    ctx->created = 1;
    jpeg_mem_src(&ctx->cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&ctx->cinfo, TRUE) != JPEG_HEADER_OK) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t w = (uint32_t)ctx->cinfo.image_width;
    uint32_t h = (uint32_t)ctx->cinfo.image_height;
    uint32_t nc = (uint32_t)ctx->cinfo.num_components;
    if (w < 1 || w > SHIM_MAX_DIM || h < 1 || h > SHIM_MAX_DIM
        || (nc != 1 && nc != 3)) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint64_t need64 = (uint64_t)3 * (uint64_t)w * (uint64_t)h;
    uint32_t need = (uint32_t)need64;
    out_dims[0] = w;
    out_dims[1] = h;
    out_dims[2] = nc;
    out_dims[3] = SHIM_OUT_FMT_RGB888;
    if ((uint64_t)out_cap < need64) {
        *out_written = need;
        shim_decode_cleanup(ctx);
        return SHIM_MEM_ERROR;
    }

    ctx->cinfo.out_color_space = JCS_RGB;
    ctx->cinfo.dct_method = JDCT_ISLOW;
    ctx->cinfo.do_fancy_upsampling = TRUE;
    jpeg_start_decompress(&ctx->cinfo);
    if ((uint32_t)ctx->cinfo.output_width != w
        || (uint32_t)ctx->cinfo.output_height != h
        || ctx->cinfo.output_components != 3) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    size_t row_bytes = (size_t)w * 3;
    while (ctx->cinfo.output_scanline < ctx->cinfo.output_height) {
        JSAMPROW row = out_buf + (size_t)ctx->cinfo.output_scanline * row_bytes;
        if (jpeg_read_scanlines(&ctx->cinfo, &row, 1) != 1) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
    }
    jpeg_finish_decompress(&ctx->cinfo);
    shim_decode_cleanup(ctx);
    *out_written = need;
    return SHIM_OK;
}

/* Decode any baseline/extended JPEG into packed 1-channel grayscale
 * (libjpeg-turbo JCS_GRAYSCALE): grayscale sources stay 1 byte/pixel, 3-channel
 * sources are converted to gray by libjpeg (YCbCr luminance).  out_dims is
 * zeroed on entry and filled with {width, height, num_components, out_fmt=2}
 * where num_components is the SOURCE component count and out_fmt=2 is
 * 8bppYCbCr400.  Returns SHIM_OK=0 with *out_written = width*height <= out_cap,
 * or SHIM_MEM_ERROR=4 with *out_written = required bytes > out_cap and dims
 * filled; 1 on libjpeg/malformed-header errors or C heap failure; 3 on null /
 * short inputs.  No write goes past out_buf[0..out_cap).  All C allocations
 * are freed before return. */
uint32_t shim_jpeg_decode_gray8(const uint8_t *data, size_t len,
                                uint32_t *out_dims,
                                uint8_t *out_buf, size_t out_cap,
                                uint32_t *out_written) {
    if (out_dims == NULL || out_written == NULL) {
        return SHIM_INVALID_PARAM;
    }
    memset(out_dims, 0, sizeof(ShimJpegDecodeDims));
    *out_written = 0;
    if (data == NULL || len < 2 || out_buf == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (len > (size_t)ULONG_MAX) {
        return SHIM_INVALID_PARAM;
    }

    ShimDecodeCtx *ctx = (ShimDecodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_decode_cleanup(ctx);
        *out_written = 0;
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_decompress(&ctx->cinfo);
    ctx->created = 1;
    jpeg_mem_src(&ctx->cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&ctx->cinfo, TRUE) != JPEG_HEADER_OK) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t w = (uint32_t)ctx->cinfo.image_width;
    uint32_t h = (uint32_t)ctx->cinfo.image_height;
    uint32_t nc = (uint32_t)ctx->cinfo.num_components;
    if (w < 1 || w > SHIM_MAX_DIM || h < 1 || h > SHIM_MAX_DIM
        || (nc != 1 && nc != 3)) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint64_t need64 = (uint64_t)w * (uint64_t)h;
    uint32_t need = (uint32_t)need64;
    out_dims[0] = w;
    out_dims[1] = h;
    out_dims[2] = nc;
    out_dims[3] = SHIM_OUT_FMT_GRAY8;
    if ((uint64_t)out_cap < need64) {
        *out_written = need;
        shim_decode_cleanup(ctx);
        return SHIM_MEM_ERROR;
    }

    ctx->cinfo.out_color_space = JCS_GRAYSCALE;
    ctx->cinfo.dct_method = JDCT_ISLOW;
    ctx->cinfo.do_fancy_upsampling = TRUE;
    jpeg_start_decompress(&ctx->cinfo);
    if ((uint32_t)ctx->cinfo.output_width != w
        || (uint32_t)ctx->cinfo.output_height != h
        || ctx->cinfo.output_components != 1) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    size_t row_bytes = (size_t)w;
    while (ctx->cinfo.output_scanline < ctx->cinfo.output_height) {
        JSAMPROW row = out_buf + (size_t)ctx->cinfo.output_scanline * row_bytes;
        if (jpeg_read_scanlines(&ctx->cinfo, &row, 1) != 1) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
    }
    jpeg_finish_decompress(&ctx->cinfo);
    shim_decode_cleanup(ctx);
    *out_written = need;
    return SHIM_OK;
}

/* Decode a 3-component JPEG into three full-resolution planar YCbCr buffers
 * (JCS_YCbCr output, 8-bit samples).  For a 4:4:4 source libjpeg performs no
 * chroma upsampling; for 4:2:2/4:2:0/4:4:0 sources chroma is upsampled to full
 * resolution by libjpeg before deinterleaving.  `out_dims` is zeroed on entry
 * and filled with {width, height, source num_components (=3), out_fmt=6}
 * where 6 is `uhdr_img_fmt_t 24bppYCbCr444`.  Required bytes per plane are
 * `width*height` (same for y, u and v).  If any plane capacity is smaller than
 * that, returns SHIM_MEM_ERROR=4 with *out_written = required bytes and no
 * plane is written.  Returns SHIM_OK=0 with all three planes filled and
 * *out_written = width*height; SHIM_CODEC_ERROR=1 on libjpeg/malformed-header
 * errors, non-3-component sources or C heap failure; SHIM_INVALID_PARAM=3 on
 * null/short inputs.  All C allocations are freed before return. */
uint32_t shim_jpeg_decode_ycbcr444(const uint8_t *data, size_t len,
                                   uint32_t *out_dims,
                                   uint8_t *y_out, size_t y_cap,
                                   uint8_t *u_out, size_t u_cap,
                                   uint8_t *v_out, size_t v_cap,
                                   uint32_t *out_written) {
    if (out_dims == NULL || out_written == NULL) {
        return SHIM_INVALID_PARAM;
    }
    memset(out_dims, 0, sizeof(ShimJpegDecodeDims));
    *out_written = 0;
    if (data == NULL || len < 2 || y_out == NULL || u_out == NULL
        || v_out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (len > (size_t)ULONG_MAX) {
        return SHIM_INVALID_PARAM;
    }

    ShimDecodeCtx *ctx = (ShimDecodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_decode_cleanup(ctx);
        *out_written = 0;
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_decompress(&ctx->cinfo);
    ctx->created = 1;
    jpeg_mem_src(&ctx->cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&ctx->cinfo, TRUE) != JPEG_HEADER_OK) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t w = (uint32_t)ctx->cinfo.image_width;
    uint32_t h = (uint32_t)ctx->cinfo.image_height;
    uint32_t nc = (uint32_t)ctx->cinfo.num_components;
    if (w < 1 || w > SHIM_MAX_DIM || h < 1 || h > SHIM_MAX_DIM || nc != 3) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint64_t need64 = (uint64_t)w * (uint64_t)h;
    uint32_t need = (uint32_t)need64;
    out_dims[0] = w;
    out_dims[1] = h;
    out_dims[2] = nc;
    out_dims[3] = SHIM_OUT_FMT_YCBCR444;
    if ((uint64_t)y_cap < need64 || (uint64_t)u_cap < need64
        || (uint64_t)v_cap < need64) {
        *out_written = need;
        shim_decode_cleanup(ctx);
        return SHIM_MEM_ERROR;
    }

    ctx->cinfo.out_color_space = JCS_YCbCr;
    ctx->cinfo.dct_method = JDCT_ISLOW;
    ctx->cinfo.do_fancy_upsampling = TRUE;
    jpeg_start_decompress(&ctx->cinfo);
    if ((uint32_t)ctx->cinfo.output_width != w
        || (uint32_t)ctx->cinfo.output_height != h
        || ctx->cinfo.output_components != 3) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    size_t row_bytes = (size_t)w * 3;
    ctx->rowbuf = (unsigned char *)malloc(row_bytes);
    if (ctx->rowbuf == NULL) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }
    while (ctx->cinfo.output_scanline < ctx->cinfo.output_height) {
        uint32_t line = (uint32_t)ctx->cinfo.output_scanline;
        JSAMPROW row = (JSAMPROW)ctx->rowbuf;
        if (jpeg_read_scanlines(&ctx->cinfo, &row, 1) != 1) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
        const unsigned char *src = ctx->rowbuf;
        size_t base = (size_t)line * (size_t)w;
        for (uint32_t x = 0; x < w; x++) {
            y_out[base + x] = src[3 * x];
            u_out[base + x] = src[3 * x + 1];
            v_out[base + x] = src[3 * x + 2];
        }
    }
    jpeg_finish_decompress(&ctx->cinfo);
    shim_decode_cleanup(ctx);
    *out_written = need;
    return SHIM_OK;
}

/* Shared raw_data_out planar YCbCr decode kernel.  req_out_fmt == 0 accepts
 * the source's native sampling format; nonzero requires the source sampling
 * to map to that exact format code (else status 3 before any write).
 * req_y/u/v_stride == 0 selects the tight DCT-block padded stride
 * (width_in_blocks*8); a nonzero requested stride must be at least that tight
 * row width.  Output rows are height_in_blocks*8 and `*_bytes = chosen_stride
 * * rows`; rows are written at the requested stride leaving inter-row padding
 * bytes untouched. */
static uint32_t shim_decode_ycbcr_planar_core(
    const uint8_t *data, size_t len,
    uint32_t req_out_fmt,
    uint32_t req_y_stride, uint32_t req_u_stride, uint32_t req_v_stride,
    ShimJpegPlanarDims *dims,
    uint8_t *y_out, size_t y_cap,
    uint8_t *u_out, size_t u_cap,
    uint8_t *v_out, size_t v_cap) {
    if (data == NULL || len < 2 || y_out == NULL || u_out == NULL
        || v_out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (len > (size_t)ULONG_MAX) {
        return SHIM_INVALID_PARAM;
    }

    ShimDecodeCtx *ctx = (ShimDecodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_decompress(&ctx->cinfo);
    ctx->created = 1;
    jpeg_mem_src(&ctx->cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&ctx->cinfo, TRUE) != JPEG_HEADER_OK) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t w = (uint32_t)ctx->cinfo.image_width;
    uint32_t h = (uint32_t)ctx->cinfo.image_height;
    uint32_t nc = (uint32_t)ctx->cinfo.num_components;
    if (w < 1 || w > SHIM_MAX_DIM || h < 1 || h > SHIM_MAX_DIM || nc != 3
        || ctx->cinfo.comp_info == NULL) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }
    uint32_t max_h = (uint32_t)ctx->cinfo.max_h_samp_factor;
    uint32_t max_v = (uint32_t)ctx->cinfo.max_v_samp_factor;
    if ((uint32_t)ctx->cinfo.comp_info[0].h_samp_factor != max_h
        || (uint32_t)ctx->cinfo.comp_info[0].v_samp_factor != max_v
        || ctx->cinfo.comp_info[1].h_samp_factor != 1
        || ctx->cinfo.comp_info[1].v_samp_factor != 1
        || ctx->cinfo.comp_info[2].h_samp_factor != 1
        || ctx->cinfo.comp_info[2].v_samp_factor != 1) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }
    uint32_t out_fmt = 0;
    if (max_h == 2 && max_v == 2) {
        out_fmt = SHIM_OUT_FMT_YCBCR420;
    } else if (max_h == 2 && max_v == 1) {
        out_fmt = SHIM_OUT_FMT_YCBCR422;
    } else if (max_h == 1 && max_v == 2) {
        out_fmt = SHIM_OUT_FMT_YCBCR440;
    } else if (max_h == 1 && max_v == 1) {
        out_fmt = SHIM_OUT_FMT_YCBCR444;
    } else if (max_h == 4 && max_v == 1) {
        out_fmt = SHIM_OUT_FMT_YCBCR411;
    } else if (max_h == 4 && max_v == 2) {
        out_fmt = SHIM_OUT_FMT_YCBCR410;
    } else {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }
    if (req_out_fmt != 0 && req_out_fmt != out_fmt) {
        shim_decode_cleanup(ctx);
        return SHIM_INVALID_PARAM;
    }

    ctx->cinfo.out_color_space = JCS_YCbCr;
    ctx->cinfo.dct_method = JDCT_ISLOW;
    ctx->cinfo.do_fancy_upsampling = FALSE;
    ctx->cinfo.raw_data_out = TRUE;
    jpeg_start_decompress(&ctx->cinfo);
    if ((uint32_t)ctx->cinfo.output_width != w
        || (uint32_t)ctx->cinfo.output_height != h
        || ctx->cinfo.output_components != 3
        || ctx->cinfo.comp_info == NULL) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t tight[3] = {0, 0, 0};
    uint32_t rows[3] = {0, 0, 0};
    uint32_t strides[3] = {0, 0, 0};
    uint64_t bytes64[3] = {0, 0, 0};
    uint32_t reqs[3] = {req_y_stride, req_u_stride, req_v_stride};
    for (uint32_t i = 0; i < 3; i++) {
        tight[i] = (uint32_t)ctx->cinfo.comp_info[i].width_in_blocks * 8u;
        rows[i] = (uint32_t)ctx->cinfo.comp_info[i].height_in_blocks * 8u;
        if (tight[i] == 0 || rows[i] == 0
            || ctx->cinfo.comp_info[i].v_samp_factor < 1
            || ctx->cinfo.comp_info[i].v_samp_factor > 4
            || ctx->cinfo.comp_info[i].v_samp_factor * 8u > 32u) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
        if (reqs[i] == 0) {
            strides[i] = tight[i];
        } else if (reqs[i] < tight[i]) {
            shim_decode_cleanup(ctx);
            return SHIM_INVALID_PARAM;
        } else {
            strides[i] = reqs[i];
        }
        bytes64[i] = (uint64_t)strides[i] * (uint64_t)rows[i];
        if (bytes64[i] > (uint64_t)UINT32_MAX) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
    }

    dims->width = w;
    dims->height = h;
    dims->num_components = 3;
    dims->out_fmt = out_fmt;
    dims->y_stride = strides[0];
    dims->y_rows = rows[0];
    dims->u_stride = strides[1];
    dims->u_rows = rows[1];
    dims->v_stride = strides[2];
    dims->v_rows = rows[2];
    dims->y_bytes = (uint32_t)bytes64[0];
    dims->u_bytes = (uint32_t)bytes64[1];
    dims->v_bytes = (uint32_t)bytes64[2];
    if ((uint64_t)y_cap < bytes64[0] || (uint64_t)u_cap < bytes64[1]
        || (uint64_t)v_cap < bytes64[2]) {
        shim_decode_cleanup(ctx);
        return SHIM_MEM_ERROR;
    }

    uint32_t max_v_rows = max_v * 8u;
    uint32_t nmy = (h + max_v_rows - 1u) / max_v_rows;
    uint8_t *planes[3] = {y_out, u_out, v_out};
    for (uint32_t im = 0; im < nmy; im++) {
        for (uint32_t ci = 0; ci < 3; ci++) {
            uint32_t vrows = (uint32_t)ctx->cinfo.comp_info[ci].v_samp_factor * 8u;
            for (uint32_t r = 0; r < vrows; r++) {
                uint32_t ridx = im * vrows + r;
                if (ridx >= rows[ci]) {
                    ridx = rows[ci] - 1u; /* dummy block row ignored by libjpeg */
                }
                ctx->rawrows[ci][r] =
                    (JSAMPROW)(planes[ci] + (size_t)ridx * (size_t)strides[ci]);
            }
            ctx->rawimg[ci] = ctx->rawrows[ci];
        }
        JDIMENSION got = jpeg_read_raw_data(&ctx->cinfo, ctx->rawimg,
                                           (JDIMENSION)max_v_rows);
        if (got == 0) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
    }
    jpeg_finish_decompress(&ctx->cinfo);
    shim_decode_cleanup(ctx);
    return SHIM_OK;
}

/* Decode a 3-component JPEG into its native padded planar YCbCr layout using
 * libjpeg's raw_data_out mode (no chroma upsampling, no RGB conversion).
 * Supported source sampling: 4:2:0 (out_fmt=1), 4:2:2 (out_fmt=7), 4:4:4
 * (out_fmt=6), 4:4:0 (out_fmt=8), 4:1:1 (out_fmt=9), 4:1:0 (out_fmt=10),
 * with component 0 at max sampling and components 1/2 at 1x1.
 * `dims->y_stride`, `dims->u_stride`, `dims->v_stride` are read on entry as
 * caller-requested output row strides: 0 selects the tightly packed
 * DCT-block stride `width_in_blocks*8`, a nonzero value must be at least that
 * tight width and lets callers pad rows.  Rows stay `height_in_blocks*8` and
 * `*_bytes = chosen_stride*rows`.  Remaining dims fields are zeroed and then
 * filled before the capacity check.  Status 4 if any plane cap is smaller
 * than its required bytes (no plane write); status 0 writes each tight row
 * inside its chosen strided span leaving padding bytes untouched; status 1 on
 * malformed/unsupported/libjpeg error; status 3 on null/short args or a
 * requested stride below the tight block width. */
uint32_t shim_jpeg_decode_ycbcr_planar(const uint8_t *data, size_t len,
                                       ShimJpegPlanarDims *dims,
                                       uint8_t *y_out, size_t y_cap,
                                       uint8_t *u_out, size_t u_cap,
                                       uint8_t *v_out, size_t v_cap) {
    if (dims == NULL) {
        return SHIM_INVALID_PARAM;
    }
    uint32_t req_y = dims->y_stride;
    uint32_t req_u = dims->u_stride;
    uint32_t req_v = dims->v_stride;
    memset(dims, 0, sizeof(*dims));
    return shim_decode_ycbcr_planar_core(data, len, 0, req_y, req_u, req_v,
                                         dims, y_out, y_cap, u_out, u_cap,
                                         v_out, v_cap);
}

/* Decode a padded raw_data_out gray400 plane (out_fmt=2, num_components=1,
 * 1x1 padded gray layout).  Two source classes are accepted:
 *   - 1-component grayscale JPEGs: native JCS_GRAYSCALE raw_data_out plane.
 *   - 3-component YCbCr JPEGs: libjpeg raw_data_out performs no color
 *     conversion and writes the three native component planes even when
 *     out_color_space is JCS_GRAYSCALE; component 0 is the full-resolution
 *     luma plane, which equals libjpeg's JCS_GRAYSCALE scanline conversion
 *     for YCbCr sources (luma passthrough).  The luma plane is delivered as
 *     the padded gray plane while chroma planes decode into internal scratch
 *     buffers and are discarded.  Only standard sampling geometries with
 *     full-resolution component 0 (h/v == max_h/max_v) and 1x1 chroma are
 *     accepted; RGB-color-space, unusual sampling or malformed sources
 *     return status 1.
 * `dims->y_stride` is read on entry as a caller-requested output row stride:
 * 0 selects the tight DCT-block stride `width_in_blocks*8` (align8(width)),
 * nonzero must be at least that tight width.  Rows are
 * `height_in_blocks*8` (align8(height)), `y_bytes = chosen_stride*rows`;
 * u/v fields are zeroed.  Status 4 if y cap is smaller than y_bytes (no
 * write); status 0 writes tight rows leaving stride padding untouched;
 * status 1 on malformed/unsupported/libjpeg error; status 3 on null/short
 * args or requested stride below the tight width. */
uint32_t shim_jpeg_decode_gray_planar(const uint8_t *data, size_t len,
                                      ShimJpegPlanarDims *dims,
                                      uint8_t *y_out, size_t y_cap) {
    if (dims == NULL) {
        return SHIM_INVALID_PARAM;
    }
    uint32_t req_y = dims->y_stride;
    memset(dims, 0, sizeof(*dims));
    if (data == NULL || len < 2 || y_out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (len > (size_t)ULONG_MAX) {
        return SHIM_INVALID_PARAM;
    }

    ShimDecodeCtx *ctx = (ShimDecodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_decompress(&ctx->cinfo);
    ctx->created = 1;
    jpeg_mem_src(&ctx->cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&ctx->cinfo, TRUE) != JPEG_HEADER_OK) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t w = (uint32_t)ctx->cinfo.image_width;
    uint32_t h = (uint32_t)ctx->cinfo.image_height;
    uint32_t nc = (uint32_t)ctx->cinfo.num_components;
    if (w < 1 || w > SHIM_MAX_DIM || h < 1 || h > SHIM_MAX_DIM
        || (nc != 1 && nc != 3) || ctx->cinfo.comp_info == NULL) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t max_h = 1, max_v = 1;
    if (nc == 1) {
        if ((uint32_t)ctx->cinfo.comp_info[0].h_samp_factor != 1
            || (uint32_t)ctx->cinfo.comp_info[0].v_samp_factor != 1) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
    } else {
        if (ctx->cinfo.jpeg_color_space != JCS_YCbCr) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
        max_h = (uint32_t)ctx->cinfo.max_h_samp_factor;
        max_v = (uint32_t)ctx->cinfo.max_v_samp_factor;
        if (max_h < 1 || max_h > 4 || max_v < 1 || max_v > 4
            || (uint32_t)ctx->cinfo.comp_info[0].h_samp_factor != max_h
            || (uint32_t)ctx->cinfo.comp_info[0].v_samp_factor != max_v
            || (uint32_t)ctx->cinfo.comp_info[1].h_samp_factor != 1
            || (uint32_t)ctx->cinfo.comp_info[1].v_samp_factor != 1
            || (uint32_t)ctx->cinfo.comp_info[2].h_samp_factor != 1
            || (uint32_t)ctx->cinfo.comp_info[2].v_samp_factor != 1) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
        int geom_ok = (max_h == 2 && max_v == 2) || (max_h == 2 && max_v == 1)
            || (max_h == 1 && max_v == 2) || (max_h == 1 && max_v == 1)
            || (max_h == 4 && max_v == 1) || (max_h == 4 && max_v == 2);
        if (!geom_ok) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
    }

    ctx->cinfo.out_color_space = (nc == 1) ? JCS_GRAYSCALE : JCS_YCbCr;
    ctx->cinfo.dct_method = JDCT_ISLOW;
    ctx->cinfo.do_fancy_upsampling = FALSE;
    ctx->cinfo.raw_data_out = TRUE;
    jpeg_start_decompress(&ctx->cinfo);
    if ((uint32_t)ctx->cinfo.output_width != w
        || (uint32_t)ctx->cinfo.output_height != h
        || ctx->cinfo.output_components != ((nc == 1) ? 1 : 3)
        || ctx->cinfo.comp_info == NULL) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t tight = (uint32_t)ctx->cinfo.comp_info[0].width_in_blocks * 8u;
    uint32_t rows = (uint32_t)ctx->cinfo.comp_info[0].height_in_blocks * 8u;
    if (tight == 0 || rows == 0) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }
    if (nc == 3) {
        uint32_t aw = ((w + 7u) / 8u) * 8u;
        uint32_t ah = ((h + 7u) / 8u) * 8u;
        if (tight != aw || rows != ah) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
    }
    uint32_t stride = 0;
    if (req_y == 0) {
        stride = tight;
    } else if (req_y < tight) {
        shim_decode_cleanup(ctx);
        return SHIM_INVALID_PARAM;
    } else {
        stride = req_y;
    }
    uint64_t bytes64 = (uint64_t)stride * (uint64_t)rows;
    if (bytes64 > (uint64_t)UINT32_MAX) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    dims->width = w;
    dims->height = h;
    dims->num_components = 1;
    dims->out_fmt = SHIM_OUT_FMT_GRAY8;
    dims->y_stride = stride;
    dims->y_rows = rows;
    dims->y_bytes = (uint32_t)bytes64;
    if ((uint64_t)y_cap < bytes64) {
        shim_decode_cleanup(ctx);
        return SHIM_MEM_ERROR;
    }

    uint32_t chroma_stride[2] = {0, 0};
    uint32_t chroma_rows[2] = {0, 0};
    if (nc == 3) {
        for (uint32_t ci = 1; ci < 3u; ci++) {
            chroma_stride[ci - 1] =
                (uint32_t)ctx->cinfo.comp_info[ci].width_in_blocks * 8u;
            chroma_rows[ci - 1] =
                (uint32_t)ctx->cinfo.comp_info[ci].height_in_blocks * 8u;
            if (chroma_stride[ci - 1] == 0 || chroma_rows[ci - 1] == 0) {
                shim_decode_cleanup(ctx);
                return SHIM_CODEC_ERROR;
            }
            size_t cbytes = (size_t)chroma_stride[ci - 1]
                            * (size_t)chroma_rows[ci - 1];
            ctx->scratch[ci - 1] = (unsigned char *)malloc(cbytes);
            if (ctx->scratch[ci - 1] == NULL) {
                shim_decode_cleanup(ctx);
                return SHIM_CODEC_ERROR;
            }
        }
    }

    uint32_t mcu_rows = (nc == 3) ? max_v * 8u : 8u;
    uint32_t nmy = (h + mcu_rows - 1u) / mcu_rows;
    for (uint32_t im = 0; im < nmy; im++) {
        if (nc == 1) {
            for (uint32_t r = 0; r < 8u; r++) {
                uint32_t ridx = im * 8u + r;
                if (ridx >= rows) {
                    ridx = rows - 1u;
                }
                ctx->rawrows[0][r] =
                    (JSAMPROW)(y_out + (size_t)ridx * (size_t)stride);
            }
            ctx->rawimg[0] = ctx->rawrows[0];
            JDIMENSION got = jpeg_read_raw_data(&ctx->cinfo, ctx->rawimg, 8u);
            if (got == 0) {
                shim_decode_cleanup(ctx);
                return SHIM_CODEC_ERROR;
            }
        } else {
            for (uint32_t ci = 0; ci < 3u; ci++) {
                uint32_t vrows = (uint32_t)ctx->cinfo.comp_info[ci].v_samp_factor
                                 * 8u;
                uint32_t rows_avail =
                    (uint32_t)ctx->cinfo.comp_info[ci].height_in_blocks * 8u;
                unsigned char *base = (ci == 0) ? y_out : ctx->scratch[ci - 1];
                uint32_t plane_stride = (ci == 0) ? stride : chroma_stride[ci - 1];
                for (uint32_t r = 0; r < vrows; r++) {
                    uint32_t ridx = im * vrows + r;
                    if (ridx >= rows_avail) {
                        ridx = rows_avail - 1u;
                    }
                    ctx->rawrows[ci][r] =
                        (JSAMPROW)(base + (size_t)ridx * (size_t)plane_stride);
                }
                ctx->rawimg[ci] = ctx->rawrows[ci];
            }
            JDIMENSION got = jpeg_read_raw_data(&ctx->cinfo, ctx->rawimg,
                                               (JDIMENSION)mcu_rows);
            if (got == 0) {
                shim_decode_cleanup(ctx);
                return SHIM_CODEC_ERROR;
            }
        }
    }
    jpeg_finish_decompress(&ctx->cinfo);
    shim_decode_cleanup(ctx);
    return SHIM_OK;
}

typedef struct ShimDestMgr {
    struct jpeg_destination_mgr pub; /* must stay first */
    unsigned char *buf;
    size_t cap;
    size_t written;
} ShimDestMgr;

static void shim_dest_init(j_compress_ptr cinfo) {
    ShimDestMgr *d = (ShimDestMgr *)cinfo->dest;
    if (d->buf == NULL) {
        d->buf = (unsigned char *)malloc(8192);
        if (d->buf == NULL) {
            ERREXIT(cinfo, JERR_OUT_OF_MEMORY);
        }
        d->cap = 8192;
    }
    d->pub.next_output_byte = d->buf;
    d->pub.free_in_buffer = d->cap;
}

static boolean shim_dest_empty(j_compress_ptr cinfo) {
    ShimDestMgr *d = (ShimDestMgr *)cinfo->dest;
    size_t old = d->cap;
    if (old == 0 || old > SIZE_MAX / 2) {
        ERREXIT(cinfo, JERR_OUT_OF_MEMORY);
    }
    size_t next = old * 2;
    unsigned char *nb = (unsigned char *)realloc(d->buf, next);
    if (nb == NULL) {
        ERREXIT(cinfo, JERR_OUT_OF_MEMORY);
    }
    d->buf = nb;
    d->cap = next;
    d->pub.next_output_byte = nb + old;
    d->pub.free_in_buffer = next - old;
    return TRUE;
}

static void shim_dest_term(j_compress_ptr cinfo) {
    ShimDestMgr *d = (ShimDestMgr *)cinfo->dest;
    d->written = d->cap - d->pub.free_in_buffer;
}

typedef struct ShimEncodeCtx {
    struct jpeg_compress_struct cinfo;
    ShimErrMgr err;
    ShimDestMgr dest;
    int created;
    unsigned char *rowbuf;
    JSAMPROW rawrows[3][16];
    JSAMPARRAY rawimg[3];
} ShimEncodeCtx;

static void shim_encode_cleanup(ShimEncodeCtx *ctx) {
    if (ctx->created) {
        jpeg_destroy_compress(&ctx->cinfo);
        ctx->created = 0;
    }
    free(ctx->dest.buf);
    ctx->dest.buf = NULL;
    free(ctx->rowbuf);
    ctx->rowbuf = NULL;
    free(ctx);
}

/* ---- Encoder kernel shared by RGBA / gray8 / YCbCr444 ------------------- */

typedef enum ShimEncodeKind {
    SHIM_ENC_RGBA = 0,
    SHIM_ENC_GRAY = 1,
    SHIM_ENC_YUV444 = 2,
    SHIM_ENC_YUV420 = 3,
    SHIM_ENC_YUVSAMP = 4,
    SHIM_ENC_GRAYRAW = 5,
    SHIM_ENC_RGB = 6,
} ShimEncodeKind;

/* Caller-validated encoder core.  Allocates the libjpeg context, destination
 * manager and (for YUV444) an interleaved row buffer on the C heap; longjmp
 * errors are caught inside this frame and every allocation freed on exit.
 * Optional ICC profile (APP2 ICC_PROFILE, split into markers by libjpeg when
 * larger than one marker) and a single COM marker (com_len <= 65533) are
 * written after jpeg_start_compress and before scanlines. */
static uint32_t shim_encode_kernel(ShimEncodeKind kind,
                                   const uint8_t *p0,
                                   const uint8_t *p1,
                                   const uint8_t *p2,
                                   uint32_t width, uint32_t height,
                                   uint32_t quality,
                                   uint32_t raw_h_samp, uint32_t raw_v_samp,
                                   size_t y_stride, size_t u_stride,
                                   size_t v_stride,
                                   const uint8_t *icc, size_t icc_len,
                                   const uint8_t *com, size_t com_len,
                                   uint8_t *out, size_t out_cap,
                                   size_t *out_len) {
    if ((icc_len > 0 && icc == NULL) || (com_len > 0 && com == NULL)) {
        return SHIM_INVALID_PARAM;
    }
    if (icc_len > (size_t)UINT_MAX || com_len > 65533u) {
        return SHIM_INVALID_PARAM;
    }

    ShimEncodeCtx *ctx = (ShimEncodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_encode_cleanup(ctx);
        *out_len = 0;
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_compress(&ctx->cinfo);
    ctx->created = 1;
    ctx->cinfo.dest = &ctx->dest.pub;
    ctx->dest.pub.init_destination = shim_dest_init;
    ctx->dest.pub.empty_output_buffer = shim_dest_empty;
    ctx->dest.pub.term_destination = shim_dest_term;
    ctx->cinfo.image_width = (JDIMENSION)width;
    ctx->cinfo.image_height = (JDIMENSION)height;

    if (kind == SHIM_ENC_RGBA) {
        ctx->cinfo.input_components = 4;
        ctx->cinfo.in_color_space = JCS_EXT_RGBA;
        jpeg_set_defaults(&ctx->cinfo);
    } else if (kind == SHIM_ENC_RGB) {
        ctx->cinfo.input_components = 3;
        ctx->cinfo.in_color_space = JCS_RGB;
        jpeg_set_defaults(&ctx->cinfo);
        if (raw_h_samp != 0 || raw_v_samp != 0) {
            /* Caller-selected packed-RGB scanline sampling: libjpeg still
             * performs RGB->YCbCr conversion and chroma downsampling. */
            if (ctx->cinfo.comp_info == NULL) {
                shim_encode_cleanup(ctx);
                *out_len = 0;
                return SHIM_CODEC_ERROR;
            }
            ctx->cinfo.comp_info[0].h_samp_factor = (int)raw_h_samp;
            ctx->cinfo.comp_info[0].v_samp_factor = (int)raw_v_samp;
            ctx->cinfo.comp_info[1].h_samp_factor = 1;
            ctx->cinfo.comp_info[1].v_samp_factor = 1;
            ctx->cinfo.comp_info[2].h_samp_factor = 1;
            ctx->cinfo.comp_info[2].v_samp_factor = 1;
        }
    } else if (kind == SHIM_ENC_GRAY || kind == SHIM_ENC_GRAYRAW) {
        ctx->cinfo.input_components = 1;
        ctx->cinfo.in_color_space = JCS_GRAYSCALE;
        jpeg_set_defaults(&ctx->cinfo);
        jpeg_set_colorspace(&ctx->cinfo, JCS_GRAYSCALE);
        if (kind == SHIM_ENC_GRAYRAW) {
            ctx->cinfo.raw_data_in = TRUE;
        }
    } else {
        ctx->cinfo.input_components = 3;
        ctx->cinfo.in_color_space = JCS_YCbCr;
        jpeg_set_defaults(&ctx->cinfo);
        jpeg_set_colorspace(&ctx->cinfo, JCS_YCbCr);
        if (ctx->cinfo.comp_info == NULL) {
            shim_encode_cleanup(ctx);
            *out_len = 0;
            return SHIM_CODEC_ERROR;
        }
        if (kind == SHIM_ENC_YUV420) {
            /* 4:2:0: luma 2x2, chroma 1x1 sampling; supply raw padded planes. */
            ctx->cinfo.comp_info[0].h_samp_factor = 2;
            ctx->cinfo.comp_info[0].v_samp_factor = 2;
            ctx->cinfo.comp_info[1].h_samp_factor = 1;
            ctx->cinfo.comp_info[1].v_samp_factor = 1;
            ctx->cinfo.comp_info[2].h_samp_factor = 1;
            ctx->cinfo.comp_info[2].v_samp_factor = 1;
            ctx->cinfo.raw_data_in = TRUE;
        } else if (kind == SHIM_ENC_YUVSAMP) {
            /* Caller-selected luma h/v sampling with chroma 1x1. */
            ctx->cinfo.comp_info[0].h_samp_factor = (int)raw_h_samp;
            ctx->cinfo.comp_info[0].v_samp_factor = (int)raw_v_samp;
            ctx->cinfo.comp_info[1].h_samp_factor = 1;
            ctx->cinfo.comp_info[1].v_samp_factor = 1;
            ctx->cinfo.comp_info[2].h_samp_factor = 1;
            ctx->cinfo.comp_info[2].v_samp_factor = 1;
            ctx->cinfo.raw_data_in = TRUE;
        } else {
            /* Force 4:4:4: every component takes one sample per pixel. */
            for (int i = 0; i < 3; i++) {
                ctx->cinfo.comp_info[i].h_samp_factor = 1;
                ctx->cinfo.comp_info[i].v_samp_factor = 1;
            }
        }
    }
    jpeg_set_quality(&ctx->cinfo, (int)quality, TRUE);
    ctx->cinfo.dct_method = JDCT_ISLOW;

    jpeg_start_compress(&ctx->cinfo, TRUE);
    if (icc_len > 0) {
        jpeg_write_icc_profile(&ctx->cinfo, (const JOCTET *)icc,
                               (unsigned int)icc_len);
    }
    if (com_len > 0) {
        jpeg_write_marker(&ctx->cinfo, JPEG_COM, (const JOCTET *)com,
                          (unsigned int)com_len);
    }

    if (kind == SHIM_ENC_YUV420 || kind == SHIM_ENC_YUVSAMP) {
        /* Padded MCU-layout planes: component 0 h/v sampling (raw_h/v_samp),
         * chroma 1x1.  Padded width/rows are nmx*h_samp*8 / nmy*v_samp*8 for
         * Y and nmx*8 / nmy*8 for chroma (matching pure decoder planes and
         * libjpeg raw_data_in per-iMCU row pointers).  Callers validated slice
         * coverage in shim_jpeg_encode_ycbcr420 / shim_jpeg_encode_ycbcr_samp;
         * row strides may exceed the padded width. */
        uint32_t hs = (kind == SHIM_ENC_YUV420) ? 2u : raw_h_samp;
        (void)hs;
        uint32_t vs = (kind == SHIM_ENC_YUV420) ? 2u : raw_v_samp;
        uint32_t mcu_h = vs * 8u;
        uint32_t nmy = (height + mcu_h - 1u) / mcu_h;
        uint32_t yrm = vs * 8u;
        uint32_t y_pad_h = nmy * yrm;
        uint32_t c_pad_h = nmy * 8u;
        for (uint32_t im = 0; im < nmy; im++) {
            for (uint32_t r = 0; r < yrm; r++) {
                uint32_t ridx = im * yrm + r;
                if (ridx >= y_pad_h) { ridx = y_pad_h - 1u; }
                ctx->rawrows[0][r] =
                    (JSAMPROW)(p0 + (size_t)ridx * y_stride);
            }
            for (uint32_t r = 0; r < 8u; r++) {
                uint32_t ridx = im * 8u + r;
                if (ridx >= c_pad_h) { ridx = c_pad_h - 1u; }
                ctx->rawrows[1][r] =
                    (JSAMPROW)(p1 + (size_t)ridx * u_stride);
                ctx->rawrows[2][r] =
                    (JSAMPROW)(p2 + (size_t)ridx * v_stride);
            }
            ctx->rawimg[0] = ctx->rawrows[0];
            ctx->rawimg[1] = ctx->rawrows[1];
            ctx->rawimg[2] = ctx->rawrows[2];
            if (jpeg_write_raw_data(&ctx->cinfo, ctx->rawimg, (JDIMENSION)yrm)
                != yrm) {
                shim_encode_cleanup(ctx);
                *out_len = 0;
                return SHIM_CODEC_ERROR;
            }
        }
    } else if (kind == SHIM_ENC_GRAYRAW) {
        /* Padded single-component plane: stride align8(w) (or wider when the
         * caller passes a custom stride), rows align8(h); 1x1 sampling. */
        uint32_t nmx = (width + 7u) / 8u;
        uint32_t nmy = (height + 7u) / 8u;
        uint32_t pad_h = nmy * 8u;
        (void)nmx;
        for (uint32_t im = 0; im < nmy; im++) {
            for (uint32_t r = 0; r < 8u; r++) {
                uint32_t ridx = im * 8u + r;
                if (ridx >= pad_h) { ridx = pad_h - 1u; }
                ctx->rawrows[0][r] =
                    (JSAMPROW)(p0 + (size_t)ridx * y_stride);
            }
            ctx->rawimg[0] = ctx->rawrows[0];
            if (jpeg_write_raw_data(&ctx->cinfo, ctx->rawimg, 8u) != 8u) {
                shim_encode_cleanup(ctx);
                *out_len = 0;
                return SHIM_CODEC_ERROR;
            }
        }
    } else if (kind == SHIM_ENC_YUV444) {
        size_t row_bytes = (size_t)width * 3;
        size_t ys = y_stride ? y_stride : (size_t)width;
        size_t us = u_stride ? u_stride : (size_t)width;
        size_t vs = v_stride ? v_stride : (size_t)width;
        if (ys < (size_t)width || us < (size_t)width || vs < (size_t)width) {
            shim_encode_cleanup(ctx);
            *out_len = 0;
            return SHIM_INVALID_PARAM;
        }
        ctx->rowbuf = (unsigned char *)malloc(row_bytes);
        if (ctx->rowbuf == NULL) {
            shim_encode_cleanup(ctx);
            *out_len = 0;
            return SHIM_CODEC_ERROR;
        }
        while (ctx->cinfo.next_scanline < ctx->cinfo.image_height) {
            size_t line = (size_t)ctx->cinfo.next_scanline;
            size_t base0 = line * ys;
            size_t base1 = line * us;
            size_t base2 = line * vs;
            unsigned char *row = ctx->rowbuf;
            for (uint32_t x = 0; x < width; x++) {
                row[3 * x] = p0[base0 + x];
                row[3 * x + 1] = p1[base1 + x];
                row[3 * x + 2] = p2[base2 + x];
            }
            JSAMPROW rp = (JSAMPROW)row;
            if (jpeg_write_scanlines(&ctx->cinfo, &rp, 1) != 1) {
                shim_encode_cleanup(ctx);
                return SHIM_CODEC_ERROR;
            }
        }
    } else {
        size_t channels = kind == SHIM_ENC_RGBA ? 4
            : (kind == SHIM_ENC_RGB ? 3 : 1);
        size_t tight = (size_t)width * channels;
        size_t rs = y_stride ? y_stride : tight;
        if (rs < tight) {
            shim_encode_cleanup(ctx);
            *out_len = 0;
            return SHIM_INVALID_PARAM;
        }
        while (ctx->cinfo.next_scanline < ctx->cinfo.image_height) {
            JSAMPROW row = (JSAMPROW)(p0 + (size_t)ctx->cinfo.next_scanline
                                          * rs);
            if (jpeg_write_scanlines(&ctx->cinfo, &row, 1) != 1) {
                shim_encode_cleanup(ctx);
                return SHIM_CODEC_ERROR;
            }
        }
    }
    jpeg_finish_compress(&ctx->cinfo);

    size_t sz = ctx->dest.written;
    if (sz < 4) {
        shim_encode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }
    if (out_cap < sz) {
        *out_len = sz;
        shim_encode_cleanup(ctx);
        return SHIM_MEM_ERROR;
    }
    *out_len = sz;
    memcpy(out, ctx->dest.buf, sz);
    shim_encode_cleanup(ctx);
    return SHIM_OK;
}

/* Encode packed RGBA8888 (alpha ignored, RGB used) to a baseline JPEG with
 * libjpeg defaults (YCbCr 4:2:0, JDCT_ISLOW, standard tables via
 * jpeg_set_quality(quality, TRUE)).  out_len is zeroed on entry.  Returns
 * SHIM_OK=0 with 4 <= *out_len <= out_cap and the first *out_len bytes of out
 * written; SHIM_MEM_ERROR=4 with *out_len = required capacity > out_cap and no
 * output bytes used; 1 on libjpeg/internal errors; 3 on invalid params.
 * Never writes outside out[0..out_cap); no exit/longjmp across the caller;
 * heap destination buffer is freed before return. */
uint32_t shim_jpeg_encode_rgba8888(const uint8_t *rgba, size_t len,
                                   uint32_t width, uint32_t height,
                                   uint32_t quality,
                                   uint8_t *out, size_t out_cap,
                                   size_t *out_len) {
    if (out_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *out_len = 0;
    if (rgba == NULL || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (width < 1 || width > SHIM_MAX_DIM || height < 1 || height > SHIM_MAX_DIM
        || quality > 100) {
        return SHIM_INVALID_PARAM;
    }
    uint64_t need_in64 = (uint64_t)4 * (uint64_t)width * (uint64_t)height;
    if (need_in64 > (uint64_t)SIZE_MAX || len < (size_t)need_in64) {
        return SHIM_INVALID_PARAM;
    }

    return shim_encode_kernel(SHIM_ENC_RGBA, rgba, NULL, NULL, width, height,
                              quality, 0, 0, 0, 0, 0, NULL, 0, NULL, 0,
                              out, out_cap, out_len);
}

/* Encode packed RGB888 (3 bytes/pixel, JCS_RGB) to a baseline JPEG with
 * libjpeg defaults (YCbCr 4:2:0, JDCT_ISLOW, standard tables via
 * jpeg_set_quality(quality, TRUE)).  Same status/capacity semantics as the
 * RGBA encoder; rejects dims outside 1..8192, quality > 100 or an input
 * shorter than 3*width*height with status 3. */ 
uint32_t shim_jpeg_encode_rgb888(const uint8_t *rgb, size_t len,
                                 uint32_t width, uint32_t height,
                                 uint32_t quality,
                                 uint8_t *out, size_t out_cap,
                                 size_t *out_len) {
    if (out_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *out_len = 0;
    if (rgb == NULL || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (width < 1 || width > SHIM_MAX_DIM || height < 1 || height > SHIM_MAX_DIM
        || quality > 100) {
        return SHIM_INVALID_PARAM;
    }
    uint64_t need_in64 = (uint64_t)3 * (uint64_t)width * (uint64_t)height;
    if (need_in64 > (uint64_t)SIZE_MAX || len < (size_t)need_in64) {
        return SHIM_INVALID_PARAM;
    }
    return shim_encode_kernel(SHIM_ENC_RGB, rgb, NULL, NULL, width, height,
                              quality, 0, 0, 0, 0, 0, NULL, 0, NULL, 0,
                              out, out_cap, out_len);
}

/* Encode packed RGB888 (3 bytes/pixel, JCS_RGB scanline path) with an
 * explicit luma sampling pair and caller row stride.  libjpeg performs the
 * RGB->YCbCr conversion and chroma downsampling; raw_data_in is NOT used
 * (raw_data_in bypasses color conversion and only carries native JPEG
 * component planes).  Sampling pair (h_samp,v_samp) is one of
 * (1,1)/(2,2)/(2,1)/(1,2)/(4,1)/(4,2) with chroma 1x1.  `stride` is the RGB
 * row stride in BYTES: 0 selects tight 3*width, otherwise it must be at least
 * 3*width; the input slice must cover height*stride bytes.  Status semantics
 * match shim_jpeg_encode_rgb888; status 3 on invalid dims/quality/sampling/
 * stride or short input. */
uint32_t shim_jpeg_encode_rgb888_samp(const uint8_t *rgb, size_t len,
                                      uint32_t width, uint32_t height,
                                      uint32_t quality,
                                      uint32_t h_samp, uint32_t v_samp,
                                      uint32_t stride,
                                      uint8_t *out, size_t out_cap,
                                      size_t *out_len) {
    if (out_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *out_len = 0;
    if (rgb == NULL || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (width < 1 || width > SHIM_MAX_DIM || height < 1 || height > SHIM_MAX_DIM
        || quality > 100) {
        return SHIM_INVALID_PARAM;
    }
    int samp_ok = (h_samp == 1 && v_samp == 1)
        || (h_samp == 2 && v_samp == 2) || (h_samp == 2 && v_samp == 1)
        || (h_samp == 1 && v_samp == 2) || (h_samp == 4 && v_samp == 1)
        || (h_samp == 4 && v_samp == 2);
    if (!samp_ok) {
        return SHIM_INVALID_PARAM;
    }
    uint64_t tight = (uint64_t)3 * (uint64_t)width;
    uint64_t rs64 = stride ? (uint64_t)stride : tight;
    if (rs64 < tight || (uint64_t)height * rs64 > (uint64_t)SIZE_MAX) {
        return SHIM_INVALID_PARAM;
    }
    if (len < (size_t)((uint64_t)height * rs64)) {
        return SHIM_INVALID_PARAM;
    }
    return shim_encode_kernel(SHIM_ENC_RGB, rgb, NULL, NULL, width, height,
                              quality, h_samp, v_samp, (size_t)rs64, 0, 0,
                              NULL, 0, NULL, 0, out, out_cap, out_len);
}

/* Encode packed 1-channel grayscale (1 byte/pixel) to a baseline grayscale
 * JPEG (JCS_GRAYSCALE, 1 component) with libjpeg defaults (JDCT_ISLOW,
 * standard tables via jpeg_set_quality(quality, TRUE)).  out_len is zeroed on
 * entry.  Returns SHIM_OK=0 with 4 <= *out_len <= out_cap and the first
 * *out_len bytes of out written; SHIM_MEM_ERROR=4 with *out_len = required
 * capacity > out_cap and no output bytes used; 1 on libjpeg/internal errors;
 * 3 on invalid params.  Never writes outside out[0..out_cap); no exit/longjmp
 * across the caller; heap destination buffer is freed before return. */
uint32_t shim_jpeg_encode_gray8(const uint8_t *gray, size_t len,
                                uint32_t width, uint32_t height,
                                uint32_t quality,
                                uint8_t *out, size_t out_cap,
                                size_t *out_len) {
    if (out_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *out_len = 0;
    if (gray == NULL || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (width < 1 || width > SHIM_MAX_DIM || height < 1 || height > SHIM_MAX_DIM
        || quality > 100) {
        return SHIM_INVALID_PARAM;
    }
    uint64_t need_in64 = (uint64_t)width * (uint64_t)height;
    if (need_in64 > (uint64_t)SIZE_MAX || len < (size_t)need_in64) {
        return SHIM_INVALID_PARAM;
    }

    return shim_encode_kernel(SHIM_ENC_GRAY, gray, NULL, NULL, width, height,
                              quality, 0, 0, 0, 0, 0, NULL, 0, NULL, 0,
                              out, out_cap, out_len);
}

/* Encode a padded 1-component planar grayscale plane (JCS_GRAYSCALE,
 * raw_data_in, 1x1 sampling; stride align8(width) or larger, rows
 * align8(height)) to a baseline grayscale JPEG.  Status semantics match the
 * other encoders; status 3 on invalid dims/quality/stride or short plane. */
uint32_t shim_jpeg_encode_gray_planar(const uint8_t *gray, size_t len,
                                      uint32_t width, uint32_t height,
                                      uint32_t quality, uint32_t stride,
                                      uint8_t *out, size_t out_cap,
                                      size_t *out_len) {
    if (out_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *out_len = 0;
    if (gray == NULL || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (width < 1 || width > SHIM_MAX_DIM || height < 1 || height > SHIM_MAX_DIM
        || quality > 100) {
        return SHIM_INVALID_PARAM;
    }
    uint64_t nmx = ((uint64_t)width + 7u) / 8u;
    uint64_t nmy = ((uint64_t)height + 7u) / 8u;
    uint64_t pad_w = nmx * 8u;
    uint64_t pad_h = nmy * 8u;
    if ((uint64_t)stride < pad_w || pad_h * (uint64_t)stride > (uint64_t)SIZE_MAX) {
        return SHIM_INVALID_PARAM;
    }
    if (len < (size_t)(pad_h * (uint64_t)stride)) {
        return SHIM_INVALID_PARAM;
    }
    return shim_encode_kernel(SHIM_ENC_GRAYRAW, gray, NULL, NULL, width,
                              height, quality, 1, 1, (size_t)stride, 0, 0,
                              NULL, 0, NULL, 0, out, out_cap, out_len);
}

/* Encode three full-resolution planar YCbCr planes (4:4:4, one sample/pixel
 * per plane; each input slice must cover width*height bytes) to a baseline
 * JPEG with JCS_YCbCr components and 1x1 sampling on all three components.
 * Rows are interleaved into a C-heap scanline buffer before
 * jpeg_write_scanlines; the buffer is freed before return.  out_len is zeroed
 * on entry.  Statuses and capacity semantics match the RGBA encoder:
 * SHIM_OK=0 with 4 <= *out_len <= out_cap; SHIM_MEM_ERROR=4 with *out_len =
 * required capacity > out_cap; 1 on libjpeg/internal errors; 3 on invalid
 * params (dims out of 1..8192, quality > 100, any plane shorter than
 * width*height, null args). */
uint32_t shim_jpeg_encode_ycbcr444(const uint8_t *y, size_t y_len,
                                   const uint8_t *u, size_t u_len,
                                   const uint8_t *v, size_t v_len,
                                   uint32_t width, uint32_t height,
                                   uint32_t quality,
                                   uint8_t *out, size_t out_cap,
                                   size_t *out_len) {
    if (out_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *out_len = 0;
    if (y == NULL || u == NULL || v == NULL || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (width < 1 || width > SHIM_MAX_DIM || height < 1 || height > SHIM_MAX_DIM
        || quality > 100) {
        return SHIM_INVALID_PARAM;
    }
    uint64_t need_in64 = (uint64_t)width * (uint64_t)height;
    if (need_in64 > (uint64_t)SIZE_MAX) {
        return SHIM_INVALID_PARAM;
    }
    if (y_len < (size_t)need_in64 || u_len < (size_t)need_in64
        || v_len < (size_t)need_in64) {
        return SHIM_INVALID_PARAM;
    }
    return shim_encode_kernel(SHIM_ENC_YUV444, y, u, v, width, height,
                              quality, 0, 0, 0, 0, 0, NULL, 0, NULL, 0,
                              out, out_cap, out_len);
}

/* Encode three planar YCbCr 4:2:0 planes in the padded MCU block layout
 * (Y: stride align16(width), rows align16(height); Cb/Cr: stride
 * align8(ceil(width/2)), rows align8(ceil(height/2))) using libjpeg
 * JCS_YCbCr raw_data_in with luma 2x2 / chroma 1x1 sampling.  Each slice
 * must cover its padded plane bytes.  Statuses/capacity semantics match the
 * other encoders: 0 with 4 <= *out_len <= out_cap; 4 with *out_len required
 * > out_cap; 1 on libjpeg/internal error; 3 on invalid params or short
 * planes.  out_len zeroed on entry; no write outside out[0..out_cap). */
uint32_t shim_jpeg_encode_ycbcr420(const uint8_t *y, size_t y_len,
                                   const uint8_t *u, size_t u_len,
                                   const uint8_t *v, size_t v_len,
                                   uint32_t width, uint32_t height,
                                   uint32_t quality,
                                   uint8_t *out, size_t out_cap,
                                   size_t *out_len) {
    if (out_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *out_len = 0;
    if (y == NULL || u == NULL || v == NULL || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (width < 1 || width > SHIM_MAX_DIM || height < 1 || height > SHIM_MAX_DIM
        || quality > 100) {
        return SHIM_INVALID_PARAM;
    }
    uint64_t nmx = ((uint64_t)width + 15u) / 16u;
    uint64_t nmy = ((uint64_t)height + 15u) / 16u;
    uint64_t y_need = nmx * 16u * nmy * 16u;
    uint64_t c_need = nmx * 8u * nmy * 8u;
    if (y_need > (uint64_t)SIZE_MAX || c_need > (uint64_t)SIZE_MAX) {
        return SHIM_INVALID_PARAM;
    }
    if (y_len < (size_t)y_need || u_len < (size_t)c_need
        || v_len < (size_t)c_need) {
        return SHIM_INVALID_PARAM;
    }
    return shim_encode_kernel(SHIM_ENC_YUV420, y, u, v, width, height,
                              quality, 2, 2, (size_t)(nmx * 16u),
                              (size_t)(nmx * 8u), (size_t)(nmx * 8u),
                              NULL, 0, NULL, 0, out, out_cap, out_len);
}

/* Encode three padded planar YCbCr planes with caller-chosen luma sampling
 * (h_samp,v_samp in {(2,2),(2,1),(1,2),(4,1),(4,2)}; chroma components are
 * always 1x1) using libjpeg JCS_YCbCr raw_data_in.  Padded plane geometry matches
 * the pure decoder: nmx=ceil(width/(h_samp*8)), nmy=ceil(height/(v_samp*8));
 * Y stride >= nmx*h_samp*8, rows nmx... nmy*v_samp*8; Cb/Cr stride >= nmx*8,
 * rows nmy*8.  Each slice must cover rows*stride bytes.  Status semantics match
 * shim_jpeg_encode_ycbcr420; status 3 on invalid dims/quality/sampling/stride
 * or short planes.  Custom strides larger than the padded width are allowed. */
uint32_t shim_jpeg_encode_ycbcr_samp(const uint8_t *y, size_t y_len,
                                     const uint8_t *u, size_t u_len,
                                     const uint8_t *v, size_t v_len,
                                     uint32_t width, uint32_t height,
                                     uint32_t quality, uint32_t h_samp,
                                     uint32_t v_samp, uint32_t y_stride,
                                     uint32_t u_stride, uint32_t v_stride,
                                     uint8_t *out, size_t out_cap,
                                     size_t *out_len) {
    if (out_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *out_len = 0;
    if (y == NULL || u == NULL || v == NULL || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (width < 1 || width > SHIM_MAX_DIM || height < 1 || height > SHIM_MAX_DIM
        || quality > 100) {
        return SHIM_INVALID_PARAM;
    }
    int samp_ok = (h_samp == 2 && v_samp == 2) || (h_samp == 2 && v_samp == 1)
        || (h_samp == 1 && v_samp == 2) || (h_samp == 4 && v_samp == 1)
        || (h_samp == 4 && v_samp == 2);
    if (!samp_ok) {
        return SHIM_INVALID_PARAM;
    }
    uint64_t nmx = ((uint64_t)width + (uint64_t)h_samp * 8u - 1u)
        / ((uint64_t)h_samp * 8u);
    uint64_t nmy = ((uint64_t)height + (uint64_t)v_samp * 8u - 1u)
        / ((uint64_t)v_samp * 8u);
    uint64_t y_pad_w = nmx * (uint64_t)h_samp * 8u;
    uint64_t c_pad_w = nmx * 8u;
    uint64_t y_pad_h = nmy * (uint64_t)v_samp * 8u;
    uint64_t c_pad_h = nmy * 8u;
    if ((uint64_t)y_stride < y_pad_w || (uint64_t)u_stride < c_pad_w
        || (uint64_t)v_stride < c_pad_w) {
        return SHIM_INVALID_PARAM;
    }
    if (y_pad_h * (uint64_t)y_stride > (uint64_t)SIZE_MAX
        || c_pad_h * (uint64_t)u_stride > (uint64_t)SIZE_MAX
        || c_pad_h * (uint64_t)v_stride > (uint64_t)SIZE_MAX) {
        return SHIM_INVALID_PARAM;
    }
    if (y_len < (size_t)(y_pad_h * (uint64_t)y_stride)
        || u_len < (size_t)(c_pad_h * (uint64_t)u_stride)
        || v_len < (size_t)(c_pad_h * (uint64_t)v_stride)) {
        return SHIM_INVALID_PARAM;
    }
    return shim_encode_kernel(SHIM_ENC_YUVSAMP, y, u, v, width, height,
                              quality, h_samp, v_samp, (size_t)y_stride,
                              (size_t)u_stride, (size_t)v_stride,
                              NULL, 0, NULL, 0, out, out_cap, out_len);
}

/* Encode packed RGBA8888 to a baseline JPEG while attaching optional
 * metadata markers: a non-empty ICC profile is written as APP2 ICC_PROFILE
 * through libjpeg's `jpeg_write_icc_profile` (split across multiple markers
 * when needed) and a non-empty COM payload (at most 65533 bytes) is written
 * as a single JPEG_COM marker.  Pass icc_len=0/com_len=0 to omit either.
 * Statuses: 3 when args/dims/quality/input length are invalid or
 * icc_len > UINT_MAX or com_len > 65533; 1 on libjpeg/internal errors; 4 when
 * out_cap is too small with *out_len = required capacity; 0 otherwise with
 * 4 <= *out_len <= out_cap.  Writes never leave out[0..out_cap). */
uint32_t shim_jpeg_encode_rgba8888_meta(const uint8_t *rgba, size_t len,
                                        uint32_t width, uint32_t height,
                                        uint32_t quality,
                                        const uint8_t *icc, size_t icc_len,
                                        const uint8_t *com, size_t com_len,
                                        uint8_t *out, size_t out_cap,
                                        size_t *out_len) {
    if (out_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *out_len = 0;
    if (rgba == NULL || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (width < 1 || width > SHIM_MAX_DIM || height < 1 || height > SHIM_MAX_DIM
        || quality > 100) {
        return SHIM_INVALID_PARAM;
    }
    uint64_t need_in64 = (uint64_t)4 * (uint64_t)width * (uint64_t)height;
    if (need_in64 > (uint64_t)SIZE_MAX || len < (size_t)need_in64) {
        return SHIM_INVALID_PARAM;
    }
    return shim_encode_kernel(SHIM_ENC_RGBA, rgba, NULL, NULL, width, height,
                              quality, 0, 0, 0, 0, 0, icc, icc_len, com,
                              com_len, out, out_cap, out_len);
}

/* ---- Marker readback (ICC APP2 ICC_PROFILE / COM) ----------------------- */

/* Extract the embedded ICC profile using libjpeg's jpeg_read_icc_profile.
 * APP2 markers must be saved during header parsing; jpeg_read_icc_profile
 * assembles them into a malloc'd buffer (tracked in the per-call context and
 * freed before return).  `icc_len` is zeroed on entry.  Returns SHIM_OK=0
 * with 1 <= *icc_len <= icc_cap (or 0 if a stored zero-length profile, not
 * producible by jpeg_write_icc_profile) and the profile copied to icc_out;
 * SHIM_MEM_ERROR=4 with *icc_len = required size > icc_cap and no output
 * write; SHIM_CODEC_ERROR=1 when the stream is malformed, has no ICC profile,
 * or libjpeg/C heap fails; SHIM_INVALID_PARAM=3 on null/short args. */
uint32_t shim_jpeg_read_icc(const uint8_t *data, size_t len,
                            uint8_t *icc_out, size_t icc_cap,
                            uint32_t *icc_len) {
    if (icc_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *icc_len = 0;
    if (data == NULL || len < 2 || icc_out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (len > (size_t)ULONG_MAX) {
        return SHIM_INVALID_PARAM;
    }

    ShimDecodeCtx *ctx = (ShimDecodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_decode_cleanup(ctx);
        *icc_len = 0;
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_decompress(&ctx->cinfo);
    ctx->created = 1;
    jpeg_save_markers(&ctx->cinfo, JPEG_APP0 + 2, 0xFFFF);
    jpeg_mem_src(&ctx->cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&ctx->cinfo, TRUE) != JPEG_HEADER_OK) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    unsigned int icc_size = 0;
    JOCTET *icc_buf = NULL;
    if (!jpeg_read_icc_profile(&ctx->cinfo, &icc_buf, &icc_size)
        || icc_buf == NULL) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }
    ctx->icc_buf = icc_buf;
    if (icc_cap < (size_t)icc_size) {
        *icc_len = (uint32_t)icc_size;
        shim_decode_cleanup(ctx);
        return SHIM_MEM_ERROR;
    }
    memcpy(icc_out, icc_buf, (size_t)icc_size);
    *icc_len = (uint32_t)icc_size;
    shim_decode_cleanup(ctx);
    return SHIM_OK;
}

/* Extract the last COM marker payload in file order from libjpeg's saved
 * marker list.  `com_len` is zeroed on entry.  Returns SHIM_OK=0 with
 * *com_len <= com_cap and payload copied; SHIM_MEM_ERROR=4 with *com_len =
 * marker payload size > com_cap and no output write; SHIM_CODEC_ERROR=1 when
 * stream is malformed or has no COM marker; SHIM_INVALID_PARAM=3 on null/short
 * args.  libjpeg's marker list is ordered oldest-first (file order), so this
 * walks to the final JPEG_COM marker. */
uint32_t shim_jpeg_read_com(const uint8_t *data, size_t len,
                            uint8_t *com_out, size_t com_cap,
                            uint32_t *com_len) {
    if (com_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *com_len = 0;
    if (data == NULL || len < 2 || com_out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (len > (size_t)ULONG_MAX) {
        return SHIM_INVALID_PARAM;
    }

    ShimDecodeCtx *ctx = (ShimDecodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_decode_cleanup(ctx);
        *com_len = 0;
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_decompress(&ctx->cinfo);
    ctx->created = 1;
    jpeg_save_markers(&ctx->cinfo, JPEG_COM, 0xFFFF);
    jpeg_mem_src(&ctx->cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&ctx->cinfo, TRUE) != JPEG_HEADER_OK) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    jpeg_saved_marker_ptr m = ctx->cinfo.marker_list;
    jpeg_saved_marker_ptr last = NULL;
    while (m != NULL) {
        if (m->marker == JPEG_COM) {
            last = m;
        }
        m = m->next;
    }
    if (last == NULL) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }
    m = last;
    if (com_cap < (size_t)m->data_length) {
        *com_len = (uint32_t)m->data_length;
        shim_decode_cleanup(ctx);
        return SHIM_MEM_ERROR;
    }
    if (m->data_length > 0 && m->data != NULL) {
        memcpy(com_out, m->data, (size_t)m->data_length);
    }
    *com_len = (uint32_t)m->data_length;
    shim_decode_cleanup(ctx);
    return SHIM_OK;
}

/* ---- Unified JPEG encode entry (amendment 006) --------------------------- */

/* Single dispatch entry preserving all per-format shim functions.
 * `fmt` uses uhdr_img_fmt_t raw codes:
 *   3  = 32bppRGBA8888 packed rows in y (stride >= 4*width)
 *   11 = 24bppRGB888 packed rows in y (stride >= 3*width)
 *   2  = 8bppYCbCr400 grayscale rows in y (stride >= width; padded gray
 *        planes with stride >= align8(width) also accepted, only real rows read)
 *   6  = 24bppYCbCr444 full-resolution planes y/u/v (stride >= width)
 *   1/7/8/9/10 = planar YCbCr raw_data_in with luma sampling 2x2/2x1/1x2/4x1/4x2
 *        (chroma 1x1), padded plane geometry as shim_jpeg_encode_ycbcr_samp.
 * `h_samp`/`v_samp` are an optional luma sampling selector: (0,0) preserves
 * the per-format default above (RGB888/RGBA 4:2:0, gray/444 1x1, planar
 * fmt-implied geometry).  A valid nonzero pair is one of
 * (1,1)/(2,2)/(2,1)/(1,2)/(4,1)/(4,2); one-zero or other pairs are status 3.
 * RGB888 (11) accepts every valid pair as luma sampling with chroma 1x1
 * (identical to shim_jpeg_encode_rgb888_samp); YCbCr444 (6) accepts only (1,1);
 * planar raw 1/7/8/9/10 accept the pair matching the format's sampling (mismatch
 * status 3); RGBA8888 (3) and gray8 (2) require (0,0).
 * A stride value of 0 selects the tight row stride for that format.  u/v are
 * ignored for packed formats.  Optional ICC (APP2) and COM markers are
 * attached when non-empty.  Status 0 success with 4 <= *out_len <= out_cap,
 * 4 capacity short with *out_len = required capacity, 1 libjpeg/internal
 * error, 3 invalid fmt/dims/quality/selector/stride/slice coverage/null args. */
uint32_t shim_jpeg_encode(uint32_t fmt,
                          uint32_t width, uint32_t height, uint32_t quality,
                          uint32_t h_samp, uint32_t v_samp,
                          const uint8_t *y, size_t y_len,
                          const uint8_t *u, size_t u_len,
                          const uint8_t *v, size_t v_len,
                          const uint8_t *icc, size_t icc_len,
                          const uint8_t *com, size_t com_len,
                          uint32_t y_stride, uint32_t u_stride,
                          uint32_t v_stride,
                          uint8_t *out, size_t out_cap, size_t *out_len) {
    if (out_len == NULL) {
        return SHIM_INVALID_PARAM;
    }
    *out_len = 0;
    if (y == NULL || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (width < 1 || width > SHIM_MAX_DIM || height < 1 || height > SHIM_MAX_DIM
        || quality > 100) {
        return SHIM_INVALID_PARAM;
    }
    if (icc_len > (size_t)UINT_MAX || com_len > 65533u
        || (icc_len > 0 && icc == NULL) || (com_len > 0 && com == NULL)) {
        return SHIM_INVALID_PARAM;
    }
    int has_sel = (h_samp != 0 || v_samp != 0);
    int sel_ok = (h_samp == 1 && v_samp == 1)
        || (h_samp == 2 && v_samp == 2) || (h_samp == 2 && v_samp == 1)
        || (h_samp == 1 && v_samp == 2) || (h_samp == 4 && v_samp == 1)
        || (h_samp == 4 && v_samp == 2);
    if (has_sel && !sel_ok) {
        return SHIM_INVALID_PARAM;
    }

    if (fmt == SHIM_OUT_FMT_RGBA8888 || fmt == SHIM_OUT_FMT_RGB888) {
        if (fmt == SHIM_OUT_FMT_RGBA8888 && has_sel) {
            return SHIM_INVALID_PARAM;
        }
        uint32_t channels = (fmt == SHIM_OUT_FMT_RGBA8888) ? 4u : 3u;
        uint64_t tight = (uint64_t)channels * (uint64_t)width;
        uint64_t rs64 = y_stride ? (uint64_t)y_stride : tight;
        if (rs64 < tight || (uint64_t)height * rs64 > (uint64_t)SIZE_MAX) {
            return SHIM_INVALID_PARAM;
        }
        if (y_len < (size_t)((uint64_t)height * rs64)) {
            return SHIM_INVALID_PARAM;
        }
        uint32_t sh = (fmt == SHIM_OUT_FMT_RGB888 && has_sel) ? h_samp : 0u;
        uint32_t sv = (fmt == SHIM_OUT_FMT_RGB888 && has_sel) ? v_samp : 0u;
        return shim_encode_kernel(
            fmt == SHIM_OUT_FMT_RGBA8888 ? SHIM_ENC_RGBA : SHIM_ENC_RGB,
            y, NULL, NULL, width, height, quality, sh, sv,
            (size_t)rs64, 0, 0, icc, icc_len, com, com_len,
            out, out_cap, out_len);
    }

    if (fmt == SHIM_OUT_FMT_GRAY8) {
        if (has_sel) {
            return SHIM_INVALID_PARAM;
        }
        uint64_t tight = (uint64_t)width;
        uint64_t rs64 = y_stride ? (uint64_t)y_stride : tight;
        if (rs64 < tight || (uint64_t)height * rs64 > (uint64_t)SIZE_MAX
            || y_len < (size_t)((uint64_t)height * rs64)) {
            return SHIM_INVALID_PARAM;
        }
        return shim_encode_kernel(SHIM_ENC_GRAY, y, NULL, NULL, width, height,
                                  quality, 0, 0, (size_t)rs64, 0, 0,
                                  icc, icc_len, com, com_len,
                                  out, out_cap, out_len);
    }

    if (fmt == SHIM_OUT_FMT_YCBCR444) {
        if (has_sel && !(h_samp == 1 && v_samp == 1)) {
            return SHIM_INVALID_PARAM;
        }
        if (u == NULL || v == NULL) {
            return SHIM_INVALID_PARAM;
        }
        uint64_t tight = (uint64_t)width;
        uint64_t ys = y_stride ? (uint64_t)y_stride : tight;
        uint64_t us = u_stride ? (uint64_t)u_stride : tight;
        uint64_t vs = v_stride ? (uint64_t)v_stride : tight;
        if (ys < tight || us < tight || vs < tight
            || (uint64_t)height * ys > (uint64_t)SIZE_MAX
            || (uint64_t)height * us > (uint64_t)SIZE_MAX
            || (uint64_t)height * vs > (uint64_t)SIZE_MAX) {
            return SHIM_INVALID_PARAM;
        }
        if (y_len < (size_t)((uint64_t)height * ys)
            || u_len < (size_t)((uint64_t)height * us)
            || v_len < (size_t)((uint64_t)height * vs)) {
            return SHIM_INVALID_PARAM;
        }
        return shim_encode_kernel(SHIM_ENC_YUV444, y, u, v, width, height,
                                  quality, 0, 0, (size_t)ys, (size_t)us,
                                  (size_t)vs, icc, icc_len, com, com_len,
                                  out, out_cap, out_len);
    }

    uint32_t hs = 0, vs = 0;
    if (fmt == SHIM_OUT_FMT_YCBCR420) {
        hs = 2u; vs = 2u;
    } else if (fmt == SHIM_OUT_FMT_YCBCR422) {
        hs = 2u; vs = 1u;
    } else if (fmt == SHIM_OUT_FMT_YCBCR440) {
        hs = 1u; vs = 2u;
    } else if (fmt == SHIM_OUT_FMT_YCBCR411) {
        hs = 4u; vs = 1u;
    } else if (fmt == SHIM_OUT_FMT_YCBCR410) {
        hs = 4u; vs = 2u;
    } else {
        return SHIM_INVALID_PARAM;
    }
    if (has_sel && (h_samp != hs || v_samp != vs)) {
        return SHIM_INVALID_PARAM;
    }
    if (u == NULL || v == NULL) {
        return SHIM_INVALID_PARAM;
    }
    uint64_t nmx = ((uint64_t)width + (uint64_t)hs * 8u - 1u)
        / ((uint64_t)hs * 8u);
    uint64_t nmy = ((uint64_t)height + (uint64_t)vs * 8u - 1u)
        / ((uint64_t)vs * 8u);
    uint64_t y_pad_w = nmx * (uint64_t)hs * 8u;
    uint64_t c_pad_w = nmx * 8u;
    uint64_t y_pad_h = nmy * (uint64_t)vs * 8u;
    uint64_t c_pad_h = nmy * 8u;
    uint64_t ys = y_stride ? (uint64_t)y_stride : y_pad_w;
    uint64_t us = u_stride ? (uint64_t)u_stride : c_pad_w;
    uint64_t vs2 = v_stride ? (uint64_t)v_stride : c_pad_w;
    if (ys < y_pad_w || us < c_pad_w || vs2 < c_pad_w
        || y_pad_h * ys > (uint64_t)SIZE_MAX
        || c_pad_h * us > (uint64_t)SIZE_MAX
        || c_pad_h * vs2 > (uint64_t)SIZE_MAX) {
        return SHIM_INVALID_PARAM;
    }
    if (y_len < (size_t)(y_pad_h * ys)
        || u_len < (size_t)(c_pad_h * us)
        || v_len < (size_t)(c_pad_h * vs2)) {
        return SHIM_INVALID_PARAM;
    }
    return shim_encode_kernel(SHIM_ENC_YUVSAMP, y, u, v, width, height, quality,
                              hs, vs, (size_t)ys, (size_t)us, (size_t)vs2,
                              icc, icc_len, com, com_len,
                              out, out_cap, out_len);
}

/* ---- Unified JPEG decode entry (amendment 006) --------------------------- */

/* Packed scanline decode with optional caller row stride.  `req_stride == 0`
 * selects tight `channels*width`; otherwise the requested row stride must be
 * at least tight.  Writes tight rows into strided caller spans, leaving
 * inter-row padding untouched; dims*y_bytes = stride*height. */
static uint32_t shim_decode_packed_strided(
    const uint8_t *data, size_t len,
    int color_space, uint32_t channels, uint32_t out_fmt,
    uint32_t req_stride,
    ShimJpegPlanarDims *dims,
    uint8_t *out, size_t out_cap) {
    if (data == NULL || len < 2 || out == NULL) {
        return SHIM_INVALID_PARAM;
    }
    if (len > (size_t)ULONG_MAX) {
        return SHIM_INVALID_PARAM;
    }

    ShimDecodeCtx *ctx = (ShimDecodeCtx *)calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return SHIM_CODEC_ERROR;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->err.pub);
    ctx->err.pub.error_exit = shim_error_exit;
    ctx->err.pub.output_message = shim_output_message;
    ctx->err.pub.emit_message = shim_emit_message;

    if (setjmp(ctx->err.jump)) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    jpeg_create_decompress(&ctx->cinfo);
    ctx->created = 1;
    jpeg_mem_src(&ctx->cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&ctx->cinfo, TRUE) != JPEG_HEADER_OK) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint32_t w = (uint32_t)ctx->cinfo.image_width;
    uint32_t h = (uint32_t)ctx->cinfo.image_height;
    uint32_t nc = (uint32_t)ctx->cinfo.num_components;
    if (w < 1 || w > SHIM_MAX_DIM || h < 1 || h > SHIM_MAX_DIM
        || (nc != 1 && nc != 3)) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    uint64_t tight = (uint64_t)channels * (uint64_t)w;
    uint64_t stride = req_stride ? (uint64_t)req_stride : tight;
    if (stride < tight) {
        shim_decode_cleanup(ctx);
        return SHIM_INVALID_PARAM;
    }
    uint64_t bytes64 = stride * (uint64_t)h;
    if (bytes64 > (uint64_t)UINT32_MAX) {
        shim_decode_cleanup(ctx);
        return SHIM_INVALID_PARAM;
    }

    dims->width = w;
    dims->height = h;
    dims->num_components = nc;
    dims->out_fmt = out_fmt;
    dims->y_stride = (uint32_t)stride;
    dims->y_rows = h;
    dims->y_bytes = (uint32_t)bytes64;
    dims->u_stride = 0;
    dims->u_rows = 0;
    dims->u_bytes = 0;
    dims->v_stride = 0;
    dims->v_rows = 0;
    dims->v_bytes = 0;
    if ((uint64_t)out_cap < bytes64) {
        shim_decode_cleanup(ctx);
        return SHIM_MEM_ERROR;
    }

    ctx->cinfo.out_color_space = color_space;
    ctx->cinfo.dct_method = JDCT_ISLOW;
    ctx->cinfo.do_fancy_upsampling = TRUE;
    jpeg_start_decompress(&ctx->cinfo);
    if ((uint32_t)ctx->cinfo.output_width != w
        || (uint32_t)ctx->cinfo.output_height != h
        || (uint32_t)ctx->cinfo.output_components != channels) {
        shim_decode_cleanup(ctx);
        return SHIM_CODEC_ERROR;
    }

    while (ctx->cinfo.output_scanline < ctx->cinfo.output_height) {
        JSAMPROW row = out + (size_t)ctx->cinfo.output_scanline
                           * (size_t)stride;
        if (jpeg_read_scanlines(&ctx->cinfo, &row, 1) != 1) {
            shim_decode_cleanup(ctx);
            return SHIM_CODEC_ERROR;
        }
    }
    jpeg_finish_decompress(&ctx->cinfo);
    shim_decode_cleanup(ctx);
    return SHIM_OK;
}

/* Unified decode entry dispatching packed RGBA8888 (out_fmt=3), RGB888
 * (out_fmt=11), gray8 (out_fmt=2), or raw planar YCbCr (out_fmt ∈
 * {1,6,7,8,9,10}, requiring source sampling to match that code).  `dims` is
 * zeroed except that y_stride/u_stride/v_stride are read on entry as optional
 * caller-requested output row strides (0 = tight; planar requires >= libjpeg's
 * tight DCT-block row width, packed requires >= row bytes).  On status 0
 * dims reports geometry/out_fmt and y/u/v *_bytes <= the passed slice lengths;
 * packed formats fill only y fields/plane (u/v stay 0), planar fills all three.
 * Status 4 on capacity short with dims still filled and required bytes in
 * *_bytes; status 3 on invalid out_fmt/stride/args or planar target/source
 * sampling mismatch; status 1 on codec errors. */
uint32_t shim_jpeg_decode(const uint8_t *data, size_t len,
                          uint32_t out_fmt,
                          ShimJpegPlanarDims *dims,
                          uint8_t *y_out, size_t y_cap,
                          uint8_t *u_out, size_t u_cap,
                          uint8_t *v_out, size_t v_cap) {
    if (dims == NULL) {
        return SHIM_INVALID_PARAM;
    }
    uint32_t req_y = dims->y_stride;
    uint32_t req_u = dims->u_stride;
    uint32_t req_v = dims->v_stride;
    memset(dims, 0, sizeof(*dims));
    if (data == NULL || len < 2) {
        return SHIM_INVALID_PARAM;
    }
    if (out_fmt == SHIM_OUT_FMT_RGBA8888) {
        if (y_out == NULL) {
            return SHIM_INVALID_PARAM;
        }
        return shim_decode_packed_strided(data, len, JCS_EXT_RGBA, 4u, out_fmt,
                                          req_y, dims, y_out, y_cap);
    }
    if (out_fmt == SHIM_OUT_FMT_RGB888) {
        if (y_out == NULL) {
            return SHIM_INVALID_PARAM;
        }
        return shim_decode_packed_strided(data, len, JCS_RGB, 3u, out_fmt,
                                          req_y, dims, y_out, y_cap);
    }
    if (out_fmt == SHIM_OUT_FMT_GRAY8) {
        if (y_out == NULL) {
            return SHIM_INVALID_PARAM;
        }
        return shim_decode_packed_strided(data, len, JCS_GRAYSCALE, 1u, out_fmt,
                                          req_y, dims, y_out, y_cap);
    }
    if (out_fmt == SHIM_OUT_FMT_YCBCR420 || out_fmt == SHIM_OUT_FMT_YCBCR444
        || out_fmt == SHIM_OUT_FMT_YCBCR422 || out_fmt == SHIM_OUT_FMT_YCBCR440
        || out_fmt == SHIM_OUT_FMT_YCBCR411 || out_fmt == SHIM_OUT_FMT_YCBCR410) {
        return shim_decode_ycbcr_planar_core(data, len, out_fmt, req_y, req_u,
                                             req_v, dims, y_out, y_cap,
                                             u_out, u_cap, v_out, v_cap);
    }
    return SHIM_INVALID_PARAM;
}
