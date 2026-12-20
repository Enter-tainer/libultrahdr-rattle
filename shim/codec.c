/* Minimal codec FFI shim prototype (amendment 001).
 *
 * libjpeg development headers and the unversioned libjpeg.so are not present
 * on this machine, so this prototype implements the bounded JPEG header probe
 * in pure C: it walks JPEG marker segments and reads the first SOF header
 * (width, height, component count, sampling factors, derived plane sizes).
 * libjpeg wiring (jpeg_CreateDecompress / read_header / encode) is pending.
 *
 * Contract shape (see amendments/001-codec-ffi-boundary.md §3):
 *   - memory-only, caller-provided buffers, no pointers escape;
 *   - statuses are SHIM_OK=0, SHIM_CODEC_ERROR=1, SHIM_INVALID_PARAM=3;
 *   - no global mutable state, no allocation, no exit/longjmp;
 *   - struct layout must stay in lockstep with Rattle JpegHeaderInfo.
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum {
    SHIM_OK = 0,
    SHIM_CODEC_ERROR = 1,
    SHIM_INVALID_PARAM = 3,
};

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
