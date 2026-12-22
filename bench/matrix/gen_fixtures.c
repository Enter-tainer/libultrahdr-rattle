/* Deterministic fixture generator for the pure-Rattle codec benchmark matrix.
 *
 * This tool runs ahead of timing only.  It writes the decode-only 4:2:2 and
 * 4:4:0 JPEG streams for each size/content combination (the pure Rattle
 * encoder supports gray, 4:2:0 and 4:4:4; those three decode fixtures are
 * produced by the pure encoder inside the timed harness).  For `real` content
 * it also writes the resized RGBA input bytes consumed by the harness.
 *
 * Usage:
 *   gen_fixtures W H content out422.jpg out440.jpg out_rgba.raw source.jpg
 * content: grad | dense | real.  out_rgba.raw / source.jpg ignored for
 * synthetic content (pass "-").
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <jpeglib.h>

#define Q 90

static unsigned char *read_jpeg_rgb(const char *path, int *w, int *h) {
    struct jpeg_decompress_struct cinfo;
    struct jpeg_error_mgr jerr;
    FILE *fp = fopen(path, "rb");
    if (!fp) { perror(path); exit(2); }
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_decompress(&cinfo);
    jpeg_stdio_src(&cinfo, fp);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) exit(2);
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);
    *w = (int)cinfo.output_width;
    *h = (int)cinfo.output_height;
    unsigned char *buf = (unsigned char *)malloc((size_t)(*w) * (*h) * 3);
    if (!buf) exit(2);
    while (cinfo.output_scanline < cinfo.output_height) {
        unsigned char *row = buf + (size_t)cinfo.output_scanline * (*w) * 3;
        JSAMPROW rp[1] = { row };
        if (jpeg_read_scanlines(&cinfo, rp, 1) != 1) exit(2);
    }
    jpeg_finish_decompress(&cinfo);
    fclose(fp);
    jpeg_destroy_decompress(&cinfo);
    return buf;
}

static void resize_rgb(const unsigned char *src, int sw, int sh,
                       unsigned char *dst, int w, int h) {
    for (int y = 0; y < h; y++) {
        double fy = (h == 1) ? 0.0 : (double)y * (double)(sh - 1) / (double)(h - 1);
        int y0 = (int)floor(fy);
        int y1 = y0 + 1 < sh ? y0 + 1 : sh - 1;
        double wy = fy - (double)y0;
        for (int x = 0; x < w; x++) {
            double fx = (w == 1) ? 0.0 : (double)x * (double)(sw - 1) / (double)(w - 1);
            int x0 = (int)floor(fx);
            int x1 = x0 + 1 < sw ? x0 + 1 : sw - 1;
            double wx = fx - (double)x0;
            const unsigned char *p00 = src + ((size_t)y0 * sw + x0) * 3;
            const unsigned char *p01 = src + ((size_t)y0 * sw + x1) * 3;
            const unsigned char *p10 = src + ((size_t)y1 * sw + x0) * 3;
            const unsigned char *p11 = src + ((size_t)y1 * sw + x1) * 3;
            for (int c = 0; c < 3; c++) {
                double v00 = p00[c], v01 = p01[c], v10 = p10[c], v11 = p11[c];
                double top = v00 + (v01 - v00) * wx;
                double bot = v10 + (v11 - v10) * wx;
                double v = top + (bot - top) * wy;
                int iv = (int)(v + 0.5);
                if (iv < 0) iv = 0;
                if (iv > 255) iv = 255;
                dst[((size_t)y * w + x) * 3 + c] = (unsigned char)iv;
            }
        }
    }
}

static void encode_ratio(const char *path, const unsigned char *rgb,
                         int w, int h, int hs, int vs) {
    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;
    FILE *fp = fopen(path, "wb");
    if (!fp) { perror(path); exit(2); }
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    jpeg_stdio_dest(&cinfo, fp);
    cinfo.image_width = (JDIMENSION)w;
    cinfo.image_height = (JDIMENSION)h;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, Q, TRUE);
    cinfo.dct_method = JDCT_ISLOW;
    cinfo.comp_info[0].h_samp_factor = hs;
    cinfo.comp_info[0].v_samp_factor = vs;
    cinfo.comp_info[1].h_samp_factor = 1;
    cinfo.comp_info[1].v_samp_factor = 1;
    cinfo.comp_info[2].h_samp_factor = 1;
    cinfo.comp_info[2].v_samp_factor = 1;
    jpeg_start_compress(&cinfo, TRUE);
    for (int y = 0; y < h; y++) {
        JSAMPROW rp[1] = { (JSAMPROW)(rgb + (size_t)y * w * 3) };
        if (jpeg_write_scanlines(&cinfo, rp, 1) != 1) exit(2);
    }
    jpeg_finish_compress(&cinfo);
    fclose(fp);
    jpeg_destroy_compress(&cinfo);
}

int main(int argc, char **argv) {
    if (argc < 8) {
        fprintf(stderr,
                "usage: %s W H content out422 out440 out_rgba.raw source.jpg\n",
                argv[0]);
        return 2;
    }
    int w = atoi(argv[1]);
    int h = atoi(argv[2]);
    const char *content = argv[3];
    const char *p422 = argv[4];
    const char *p440 = argv[5];
    const char *rawp = argv[6];
    const char *srcp = argv[7];
    if (w <= 0 || h <= 0 || w > 65535 || h > 65535) return 2;

    size_t px = (size_t)w * (size_t)h;
    unsigned char *rgb = (unsigned char *)malloc(px * 3);
    if (!rgb) return 2;

    if (strcmp(content, "dense") == 0) {
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                size_t i = ((size_t)y * w + (size_t)x) * 4;
                rgb[((size_t)y * w + x) * 3 + 0] = (unsigned char)((i * 37 + 11) % 256);
                rgb[((size_t)y * w + x) * 3 + 1] = (unsigned char)(((i + 1) * 37 + 11) % 256);
                rgb[((size_t)y * w + x) * 3 + 2] = (unsigned char)(((i + 2) * 37 + 11) % 256);
            }
        }
    } else if (strcmp(content, "real") == 0) {
        if (strcmp(srcp, "-") == 0) {
            fprintf(stderr, "real content needs a source JPEG\n");
            return 2;
        }
        int sw = 0, sh = 0;
        unsigned char *src = read_jpeg_rgb(srcp, &sw, &sh);
        resize_rgb(src, sw, sh, rgb, w, h);
        free(src);
        if (strcmp(rawp, "-") != 0) {
            FILE *fp = fopen(rawp, "wb");
            if (!fp) { perror(rawp); return 2; }
            for (size_t p = 0; p < px; p++) {
                unsigned char rgba[4] = { rgb[p * 3], rgb[p * 3 + 1], rgb[p * 3 + 2], 255 };
                if (fwrite(rgba, 1, 4, fp) != 4) return 2;
            }
            fclose(fp);
        }
    } else if (strcmp(content, "grad") == 0) {
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                size_t o = ((size_t)y * w + x) * 3;
                rgb[o + 0] = (unsigned char)((x * 17 + y * 7 + 3) % 256);
                rgb[o + 1] = (unsigned char)((x * 5 + y * 19 + 31) % 256);
                rgb[o + 2] = (unsigned char)((x * 13 + y * 29 + 77) % 256);
            }
        }
    } else {
        fprintf(stderr, "unknown content %s\n", content);
        return 2;
    }

    encode_ratio(p422, rgb, w, h, 2, 1);
    encode_ratio(p440, rgb, w, h, 1, 2);
    free(rgb);
    return 0;
}
