/* Generate 512x512 q90 real-photo decoder fixtures for 4:2:0, 4:4:4, 4:2:2
 * and 4:4:0 from a source JPEG (bilinear resize to 512x512 RGB).
 * Usage: genreal <source.jpg> <420.jpg> <444.jpg> <422.jpg> <440.jpg>
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <jpeglib.h>

#define W 512
#define H 512

static unsigned char *read_jpeg(const char *path, int *w, int *h) {
    struct jpeg_decompress_struct cinfo;
    struct jpeg_error_mgr jerr;
    FILE *fp = fopen(path, "rb");
    if (!fp) { perror(path); exit(2); }
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_decompress(&cinfo);
    jpeg_stdio_src(&cinfo, fp);
    jpeg_read_header(&cinfo, TRUE);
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

static void resize_rgb(const unsigned char *src, int sw, int sh, unsigned char *dst) {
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
            for (int c = 0; c < 3; c++) {
                double v00 = p00[c], v01 = p01[c], v10 = p10[c], v11 = p11[c];
                double top = v00 + (v01 - v00) * wx;
                double bot = v10 + (v11 - v10) * wx;
                double v = top + (bot - top) * wy;
                int iv = (int)(v + 0.5);
                if (iv < 0) iv = 0;
                if (iv > 255) iv = 255;
                dst[((size_t)y * W + x) * 3 + c] = (unsigned char)iv;
            }
        }
    }
}

static void encode(const char *path, const unsigned char *rgb, int ch, int cv) {
    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;
    FILE *fp = fopen(path, "wb");
    if (!fp) { perror(path); exit(2); }
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    jpeg_stdio_dest(&cinfo, fp);
    cinfo.image_width = W;
    cinfo.image_height = H;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, 90, TRUE);
    cinfo.comp_info[0].h_samp_factor = ch;
    cinfo.comp_info[0].v_samp_factor = cv;
    cinfo.comp_info[1].h_samp_factor = 1;
    cinfo.comp_info[1].v_samp_factor = 1;
    cinfo.comp_info[2].h_samp_factor = 1;
    cinfo.comp_info[2].v_samp_factor = 1;
    jpeg_start_compress(&cinfo, TRUE);
    for (int y = 0; y < H; y++) {
        JSAMPROW rp[1] = { (JSAMPROW)(rgb + (size_t)y * W * 3) };
        jpeg_write_scanlines(&cinfo, rp, 1);
    }
    jpeg_finish_compress(&cinfo);
    fclose(fp);
    jpeg_destroy_compress(&cinfo);
}

int main(int argc, char **argv) {
    if (argc < 6) {
        fprintf(stderr, "usage: %s <source.jpg> <420.jpg> <444.jpg> <422.jpg> <440.jpg>\n", argv[0]);
        return 2;
    }
    int sw = 0, sh = 0;
    unsigned char *src = read_jpeg(argv[1], &sw, &sh);
    unsigned char *rgb = (unsigned char *)malloc((size_t)W * H * 3);
    if (!rgb) return 2;
    resize_rgb(src, sw, sh, rgb);
    free(src);
    encode(argv[2], rgb, 2, 2);
    encode(argv[3], rgb, 1, 1);
    encode(argv[4], rgb, 2, 1);
    encode(argv[5], rgb, 1, 2);
    free(rgb);
    return 0;
}
