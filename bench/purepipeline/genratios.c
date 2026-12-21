/* Generate the 512x512 q90 4:2:2 and 4:4:0 gradient and dense-fill JPEG
 * fixtures used by the purepipeline decoder comparison (gradient = make_rgba
 * formula in bench/purepipeline/src/main.rt, dense fill = (i*37+11)%256 as in
 * purejpeg).  Usage: genratios <grad422> <fill422> <grad440> <fill440>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jpeglib.h>

#define W 512
#define H 512

static void encode(const char *path, int fill, int ratio) {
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
    if (ratio == 422) {
        /* 4:2:2: luma 2x1, chroma 1x1 */
        cinfo.comp_info[0].h_samp_factor = 2;
        cinfo.comp_info[0].v_samp_factor = 1;
    } else {
        /* 4:4:0: luma 1x2, chroma 1x1 */
        cinfo.comp_info[0].h_samp_factor = 1;
        cinfo.comp_info[0].v_samp_factor = 2;
    }
    cinfo.comp_info[1].h_samp_factor = 1;
    cinfo.comp_info[1].v_samp_factor = 1;
    cinfo.comp_info[2].h_samp_factor = 1;
    cinfo.comp_info[2].v_samp_factor = 1;
    jpeg_start_compress(&cinfo, TRUE);
    unsigned char row[W * 3];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            if (fill) {
                size_t i = ((size_t)y * W + (size_t)x) * 4;
                row[3 * x + 0] = (unsigned char)((i * 37 + 11) % 256);
                row[3 * x + 1] = (unsigned char)(((i + 1) * 37 + 11) % 256);
                row[3 * x + 2] = (unsigned char)(((i + 2) * 37 + 11) % 256);
            } else {
                row[3 * x + 0] = (unsigned char)((x * 17 + y * 7 + 3) % 256);
                row[3 * x + 1] = (unsigned char)((x * 5 + y * 19 + 31) % 256);
                row[3 * x + 2] = (unsigned char)((x * 13 + y * 29 + 77) % 256);
            }
        }
        JSAMPROW rp[1] = { row };
        jpeg_write_scanlines(&cinfo, rp, 1);
    }
    jpeg_finish_compress(&cinfo);
    fclose(fp);
    jpeg_destroy_compress(&cinfo);
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s <grad422.jpg> <fill422.jpg> <grad440.jpg> <fill440.jpg>\n", argv[0]);
        return 2;
    }
    encode(argv[1], 0, 422);
    encode(argv[2], 1, 422);
    encode(argv[3], 0, 440);
    encode(argv[4], 1, 440);
    return 0;
}
