/* Generate 512x512 q90 grayscale JPEG fixtures for the purejpeg gray decode
 * fixture sweep: gradient, dense high-frequency pattern, and real-photo
 * grayscale (bilinear down/up resize of a source JPEG when provided).
 * Usage: gen_gray <grad.jpg> <dense.jpg> <real.jpg> [source.jpg]
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <jpeglib.h>

#define W 512
#define H 512
#define Q 90

static void encode_gray(const char *path, const unsigned char *gray) {
    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;
    FILE *fp = fopen(path, "wb");
    if (!fp) { perror(path); exit(2); }
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    jpeg_stdio_dest(&cinfo, fp);
    cinfo.image_width = W;
    cinfo.image_height = H;
    cinfo.input_components = 1;
    cinfo.in_color_space = JCS_GRAYSCALE;
    jpeg_set_defaults(&cinfo);
    jpeg_set_colorspace(&cinfo, JCS_GRAYSCALE);
    jpeg_set_quality(&cinfo, Q, TRUE);
    cinfo.dct_method = JDCT_ISLOW;
    jpeg_start_compress(&cinfo, TRUE);
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row = (JSAMPROW)(gray + (size_t)cinfo.next_scanline * W);
        jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);
    fclose(fp);
    jpeg_destroy_compress(&cinfo);
}

static unsigned char *read_rgb(const char *path, int *w, int *h) {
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
    *w = cinfo.output_width;
    *h = cinfo.output_height;
    unsigned char *buf = (unsigned char *)malloc((size_t)(*w) * (*h) * 3);
    if (!buf) exit(2);
    while (cinfo.output_scanline < cinfo.output_height) {
        unsigned char *row = buf + (size_t)cinfo.output_scanline * (*w) * 3;
        JSAMPROW rp[1] = { row };
        jpeg_read_scanlines(&cinfo, rp, 1);
    }
    jpeg_finish_decompress(&cinfo);
    fclose(fp);
    jpeg_destroy_decompress(&cinfo);
    return buf;
}

static void resize_gray(const unsigned char *src, int sw, int sh, unsigned char *dst) {
    for (int y = 0; y < H; y++) {
        double fy = (double)y * (double)(sh - 1) / (double)(H - 1);
        int y0 = (int)floor(fy);
        int y1 = y0 + 1 < sh ? y0 + 1 : sh - 1;
        double wy = fy - (double)y0;
        for (int x = 0; x < W; x++) {
            double fx = (double)x * (double)(sw - 1) / (double)(W - 1);
            int x0 = (int)floor(fx);
            int x1 = x0 + 1 < sw ? x0 + 1 : sw - 1;
            double wx = fx - (double)x0;
            const unsigned char *p00 = src + ((size_t)y0 * sw + x0) * 3;
            const unsigned char *p01 = src + ((size_t)y0 * sw + x1) * 3;
            const unsigned char *p10 = src + ((size_t)y1 * sw + x0) * 3;
            const unsigned char *p11 = src + ((size_t)y1 * sw + x1) * 3;
            double v = 0.0;
            for (int c = 0; c < 3; c++) {
                double v00 = p00[c], v01 = p01[c], v10 = p10[c], v11 = p11[c];
                double top = v00 + (v01 - v00) * wx;
                double bot = v10 + (v11 - v10) * wx;
                double vc = top + (bot - top) * wy;
                double wt = (c == 0) ? 0.299 : ((c == 1) ? 0.587 : 0.114);
                v += wt * vc;
            }
            int iv = (int)(v + 0.5);
            if (iv < 0) iv = 0;
            if (iv > 255) iv = 255;
            dst[(size_t)y * W + x] = (unsigned char)iv;
        }
    }
}

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: gen_gray grad dense real [source]\n"); return 2; }
    unsigned char *g = (unsigned char *)malloc(W * H);
    if (!g) return 2;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        g[(size_t)y * W + x] = (unsigned char)((x * 17 + y * 7 + 3) % 256);
    }
    encode_gray(argv[1], g);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        g[(size_t)y * W + x] = (unsigned char)((x * 37 + y * 91 + x * y * 5) % 256);
    }
    encode_gray(argv[2], g);
    if (argc >= 5) {
        int sw = 0, sh = 0;
        unsigned char *rgb = read_rgb(argv[4], &sw, &sh);
        resize_gray(rgb, sw, sh, g);
        free(rgb);
        encode_gray(argv[3], g);
    } else {
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            g[(size_t)y * W + x] = (unsigned char)((x * 11 + y * 23 + x * y) % 256);
        }
        encode_gray(argv[3], g);
    }
    free(g);
    return 0;
}
