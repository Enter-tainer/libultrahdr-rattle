/* C counterpart for the pure-Rattle JPEG codec performance harness.
 *
 * Measures the same 512x512 q90 kernels as bench/purejpeg/src/main.rt, but
 * with the libjpeg side implemented in C:
 *   *_shimc   : calls the real shim/codec.c entry points a Rattle program
 *               reaches over FFI (same setjmp/ctx/memcpy path).
 *   *_libjpeg : direct libjpeg-turbo 2.1.5 API (jpeg_mem_src/jpeg_mem_dest,
 *               JDCT_ISLOW, same colorspaces and defaults as the shim).
 * Inputs use the identical synthetic byte pattern (i*37+11)%256.  Each kernel
 * gets one warmup call and ITERS=5 timed calls; KERNEL lines carry ns for all
 * ITERS and ns_per_px (512*512 each).  Build (see run.sh / README):
 *   gcc -O3 -I third_party/jpeg/include bench/purejpeg/bench.c shim/codec.c \
 *       -L/usr/lib/x86_64-linux-gnu -l:libjpeg.so.8 -lm -o bench_c
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <jpeglib.h>

/* shim/codec.c public entry points (no header file in the repo). */
uint32_t shim_jpeg_encode_rgba8888(const uint8_t *rgba, size_t len,
                                   uint32_t width, uint32_t height,
                                   uint32_t quality, uint8_t *out,
                                   size_t out_cap, size_t *out_len);
uint32_t shim_jpeg_encode_gray8(const uint8_t *gray, size_t len,
                                uint32_t width, uint32_t height,
                                uint32_t quality, uint8_t *out,
                                size_t out_cap, size_t *out_len);
uint32_t shim_jpeg_decode_rgba8888(const uint8_t *data, size_t len,
                                   uint32_t *out_dims, uint8_t *out_buf,
                                   size_t out_cap, uint32_t *out_written);
uint32_t shim_jpeg_decode_gray8(const uint8_t *data, size_t len,
                                uint32_t *out_dims, uint8_t *out_buf,
                                size_t out_cap, uint32_t *out_written);

#define W 512
#define H 512
#define PX ((size_t)W * H)
#define Q 90
#define ITERS 5
#define CAP (2u * 1024u * 1024u)

static void fill(uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; ++i) p[i] = (uint8_t)((i * 37u + 11u) % 256u);
}

static uint64_t sample_gray(const uint8_t *p, size_t n) {
    return (uint64_t)p[0] + (uint64_t)p[n / 2] + (uint64_t)p[n - 1];
}

/* FNV-1a 64-bit over the whole decoded buffer (matches the Rattle harness). */
static uint64_t fnv_gray(const uint8_t *p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ull;
    }
    return h;
}

static uint8_t *read_file_all(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return NULL; }
    *len = got;
    return buf;
}

static uint64_t sample_rgba(const uint8_t *p, size_t n) {
    return (uint64_t)p[0] + (uint64_t)p[1] + (uint64_t)p[n - 4] + (uint64_t)p[n - 1];
}

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* ---- direct libjpeg-turbo helpers ---- */

static unsigned long lj_encode_gray(const uint8_t *gray, unsigned char **outp) {
    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    unsigned char *buf = NULL;
    unsigned long size = 0;
    jpeg_mem_dest(&cinfo, &buf, &size);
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
    unsigned long n = size;
    jpeg_destroy_compress(&cinfo);
    *outp = buf;
    return n;
}

static unsigned long lj_encode_rgba(const uint8_t *rgba, unsigned char **outp) {
    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    unsigned char *buf = NULL;
    unsigned long size = 0;
    jpeg_mem_dest(&cinfo, &buf, &size);
    cinfo.image_width = W;
    cinfo.image_height = H;
    cinfo.input_components = 4;
    cinfo.in_color_space = JCS_EXT_RGBA;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, Q, TRUE);
    cinfo.dct_method = JDCT_ISLOW;
    jpeg_start_compress(&cinfo, TRUE);
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row = (JSAMPROW)(rgba + (size_t)cinfo.next_scanline * W * 4);
        jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);
    unsigned long n = size;
    jpeg_destroy_compress(&cinfo);
    *outp = buf;
    return n;
}

static int lj_decode(const uint8_t *data, size_t len, uint8_t *out,
                     uint32_t *out_dims, uint32_t *written, int rgba) {
    struct jpeg_decompress_struct cinfo;
    struct jpeg_error_mgr jerr;
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, data, (unsigned long)len);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return 1;
    }
    out_dims[0] = (uint32_t)cinfo.image_width;
    out_dims[1] = (uint32_t)cinfo.image_height;
    out_dims[2] = (uint32_t)cinfo.num_components;
    out_dims[3] = rgba ? 3u : 2u;
    cinfo.out_color_space = rgba ? JCS_EXT_RGBA : JCS_GRAYSCALE;
    cinfo.dct_method = JDCT_ISLOW;
    cinfo.do_fancy_upsampling = TRUE;
    jpeg_start_decompress(&cinfo);
    size_t row_bytes = (size_t)cinfo.output_width * (size_t)cinfo.output_components;
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row = out + (size_t)cinfo.output_scanline * row_bytes;
        if (jpeg_read_scanlines(&cinfo, &row, 1) != 1) {
            jpeg_destroy_decompress(&cinfo);
            return 1;
        }
    }
    jpeg_finish_decompress(&cinfo);
    *written = (uint32_t)((size_t)cinfo.output_width * (size_t)cinfo.output_height *
                          (size_t)cinfo.output_components);
    jpeg_destroy_decompress(&cinfo);
    return 0;
}

int main(int argc, char **argv) {
    uint8_t *gray = (uint8_t *)malloc(PX);
    uint8_t *rgba = (uint8_t *)malloc(PX * 4);
    uint8_t *outg = (uint8_t *)malloc(PX);
    uint8_t *outr = (uint8_t *)malloc(PX * 4);
    uint8_t *enc = (uint8_t *)malloc(CAP);
    fill(gray, PX);
    fill(rgba, PX * 4);

    /* Fixtures: same as the Rattle harness (shim-encoded q90). */
    size_t glen = 0, clen = 0;
    if (shim_jpeg_encode_gray8(gray, PX, W, H, Q, enc, CAP, &glen) != 0 || glen < 4) {
        printf("ERR fixture_gray\n");
        return 1;
    }
    uint8_t *gray_fix = (uint8_t *)malloc(glen);
    memcpy(gray_fix, enc, glen);
    if (shim_jpeg_encode_rgba8888(rgba, PX * 4, W, H, Q, enc, CAP, &clen) != 0 || clen < 4) {
        printf("ERR fixture_color\n");
        return 1;
    }
    uint8_t *color_fix = (uint8_t *)malloc(clen);
    memcpy(color_fix, enc, clen);
    printf("FIXTURE gray_bytes=%zu color_bytes=%zu px=%zu q=%d iters=%d C\n",
           glen, clen, PX, Q, ITERS);

    uint64_t chk, ns, t0;
    uint32_t dims[4], written;
    int bad;
    size_t len_sum, warm_len;

    /* ---- dec gray shimc ---- */
    bad = shim_jpeg_decode_gray8(gray_fix, glen, dims, outg, PX, &written);
    if (bad != 0 || written != PX) { printf("ERR dec_gray_shimc warm\n"); return 1; }
    chk = 0; len_sum = 0; bad = 0; t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
        written = 0;
        int code = shim_jpeg_decode_gray8(gray_fix, glen, dims, outg, PX, &written);
        if (code != 0 || written != PX) bad++;
        chk += sample_gray(outg, PX); len_sum += written;
    }
    ns = now_ns() - t0;
    uint64_t full_gray = fnv_gray(outg, PX);
    printf("KERNEL dec_gray_shimc px=%zu iters=%d bad=%d len_sum=%zu chk=%llu full=%llu ns=%llu ns_per_px=%.6f\n",
           PX, ITERS, bad, len_sum, (unsigned long long)chk, (unsigned long long)full_gray,
           (unsigned long long)ns, (double)ns / ((double)ITERS * PX));

    /* ---- dec gray libjpeg ---- */
    if (lj_decode(gray_fix, glen, outg, dims, &written, 0) != 0) { printf("ERR dec_gray_libjpeg warm\n"); return 1; }
    chk = 0; len_sum = 0; bad = 0; t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
        int code = lj_decode(gray_fix, glen, outg, dims, &written, 0);
        if (code != 0 || written != PX) bad++;
        chk += sample_gray(outg, PX); len_sum += written;
    }
    ns = now_ns() - t0;
    full_gray = fnv_gray(outg, PX);
    printf("KERNEL dec_gray_libjpeg px=%zu iters=%d bad=%d len_sum=%zu chk=%llu full=%llu ns=%llu ns_per_px=%.6f\n",
           PX, ITERS, bad, len_sum, (unsigned long long)chk, (unsigned long long)full_gray,
           (unsigned long long)ns, (double)ns / ((double)ITERS * PX));

    /* ---- extra grayscale fixtures from files (same bytes as Rattle) ---- */
    if (argc >= 4) {
        const char *labels[3] = {"grad", "dense", "real"};
        for (int k = 0; k < 3; ++k) {
            size_t flen = 0;
            uint8_t *jf = read_file_all(argv[k + 1], &flen);
            if (!jf) { printf("ERR read gray fixture %s\n", argv[k + 1]); return 1; }
            uint8_t *outx = (uint8_t *)malloc(PX);
            char name[64];

            /* shimc (Rattle shim decode path) */
            bad = shim_jpeg_decode_gray8(jf, flen, dims, outx, PX, &written);
            if (bad != 0 || written != PX) { printf("ERR dec_gray_shimc_%s warm\n", labels[k]); return 1; }
            chk = 0; len_sum = 0; bad = 0; t0 = now_ns();
            for (int it = 0; it < ITERS; ++it) {
                written = 0;
                int code = shim_jpeg_decode_gray8(jf, flen, dims, outx, PX, &written);
                if (code != 0 || written != PX) bad++;
                chk += sample_gray(outx, PX); len_sum += written;
            }
            ns = now_ns() - t0;
            uint64_t xfull = fnv_gray(outx, PX);
            snprintf(name, sizeof(name), "dec_gray_shimc_%s", labels[k]);
            printf("KERNEL %s px=%zu iters=%d bad=%d stream_len=%zu len_sum=%zu chk=%llu full=%llu ns=%llu ns_per_px=%.6f\n",
                   name, PX, ITERS, bad, flen, len_sum, (unsigned long long)chk,
                   (unsigned long long)xfull, (unsigned long long)ns,
                   (double)ns / ((double)ITERS * PX));

            /* direct libjpeg-turbo */
            if (lj_decode(jf, flen, outx, dims, &written, 0) != 0) {
                printf("ERR dec_gray_libjpeg_%s warm\n", labels[k]); return 1;
            }
            chk = 0; len_sum = 0; bad = 0; t0 = now_ns();
            for (int it = 0; it < ITERS; ++it) {
                int code = lj_decode(jf, flen, outx, dims, &written, 0);
                if (code != 0 || written != PX) bad++;
                chk += sample_gray(outx, PX); len_sum += written;
            }
            ns = now_ns() - t0;
            xfull = fnv_gray(outx, PX);
            snprintf(name, sizeof(name), "dec_gray_libjpeg_%s", labels[k]);
            printf("KERNEL %s px=%zu iters=%d bad=%d stream_len=%zu len_sum=%zu chk=%llu full=%llu ns=%llu ns_per_px=%.6f\n",
                   name, PX, ITERS, bad, flen, len_sum, (unsigned long long)chk,
                   (unsigned long long)xfull, (unsigned long long)ns,
                   (double)ns / ((double)ITERS * PX));

            free(outx);
            free(jf);
        }
    }

    /* ---- dec color shimc ---- */
    bad = shim_jpeg_decode_rgba8888(color_fix, clen, dims, outr, PX * 4, &written);
    if (bad != 0 || written != PX * 4) { printf("ERR dec_color_shimc warm\n"); return 1; }
    chk = 0; len_sum = 0; bad = 0; t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
        written = 0;
        int code = shim_jpeg_decode_rgba8888(color_fix, clen, dims, outr, PX * 4, &written);
        if (code != 0 || written != PX * 4) bad++;
        chk += sample_rgba(outr, PX * 4); len_sum += written;
    }
    ns = now_ns() - t0;
    printf("KERNEL dec_color_shimc px=%zu iters=%d bad=%d len_sum=%zu chk=%llu ns=%llu ns_per_px=%.6f\n",
           PX, ITERS, bad, len_sum, (unsigned long long)chk, (unsigned long long)ns,
           (double)ns / ((double)ITERS * PX));

    /* ---- dec color libjpeg ---- */
    if (lj_decode(color_fix, clen, outr, dims, &written, 1) != 0) { printf("ERR dec_color_libjpeg warm\n"); return 1; }
    chk = 0; len_sum = 0; bad = 0; t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
        int code = lj_decode(color_fix, clen, outr, dims, &written, 1);
        if (code != 0 || written != PX * 4) bad++;
        chk += sample_rgba(outr, PX * 4); len_sum += written;
    }
    ns = now_ns() - t0;
    printf("KERNEL dec_color_libjpeg px=%zu iters=%d bad=%d len_sum=%zu chk=%llu ns=%llu ns_per_px=%.6f\n",
           PX, ITERS, bad, len_sum, (unsigned long long)chk, (unsigned long long)ns,
           (double)ns / ((double)ITERS * PX));

    /* ---- enc gray shimc ---- */
    if (shim_jpeg_encode_gray8(gray, PX, W, H, Q, enc, CAP, &glen) != 0 || glen < 4) { printf("ERR enc_gray_shimc warm\n"); return 1; }
    chk = 0; len_sum = 0; bad = 0; t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
        glen = 0;
        int code = shim_jpeg_encode_gray8(gray, PX, W, H, Q, enc, CAP, &glen);
        if (code != 0 || glen < 4) bad++;
        else { chk += (uint64_t)enc[0] + enc[glen - 1]; len_sum += glen; }
    }
    ns = now_ns() - t0;
    printf("KERNEL enc_gray_shimc px=%zu iters=%d bad=%d len_sum=%zu chk=%llu ns=%llu ns_per_px=%.6f\n",
           PX, ITERS, bad, len_sum, (unsigned long long)chk, (unsigned long long)ns,
           (double)ns / ((double)ITERS * PX));

    /* ---- enc gray libjpeg (lj_encode_gray mallocs; free each result) ---- */
    unsigned char *b = NULL;
    warm_len = lj_encode_gray(gray, &b);
    if (warm_len < 4) { printf("ERR enc_gray_libjpeg warm\n"); return 1; }
    free(b);
    chk = 0; len_sum = 0; bad = 0; t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
        unsigned char *o = NULL;
        size_t n = lj_encode_gray(gray, &o);
        if (n < 4) bad++;
        else { chk += (uint64_t)o[0] + o[n - 1]; len_sum += n; }
        free(o);
    }
    ns = now_ns() - t0;
    printf("KERNEL enc_gray_libjpeg px=%zu iters=%d bad=%d len_sum=%zu chk=%llu ns=%llu ns_per_px=%.6f\n",
           PX, ITERS, bad, len_sum, (unsigned long long)chk, (unsigned long long)ns,
           (double)ns / ((double)ITERS * PX));

    /* ---- enc color shimc ---- */
    if (shim_jpeg_encode_rgba8888(rgba, PX * 4, W, H, Q, enc, CAP, &clen) != 0 || clen < 4) { printf("ERR enc_color_shimc warm\n"); return 1; }
    chk = 0; len_sum = 0; bad = 0; t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
        clen = 0;
        int code = shim_jpeg_encode_rgba8888(rgba, PX * 4, W, H, Q, enc, CAP, &clen);
        if (code != 0 || clen < 4) bad++;
        else { chk += (uint64_t)enc[0] + enc[clen - 1]; len_sum += clen; }
    }
    ns = now_ns() - t0;
    printf("KERNEL enc_color_shimc px=%zu iters=%d bad=%d len_sum=%zu chk=%llu ns=%llu ns_per_px=%.6f\n",
           PX, ITERS, bad, len_sum, (unsigned long long)chk, (unsigned long long)ns,
           (double)ns / ((double)ITERS * PX));

    /* ---- enc color libjpeg ---- */
    warm_len = lj_encode_rgba(rgba, &b);
    if (warm_len < 4) { printf("ERR enc_color_libjpeg warm\n"); return 1; }
    free(b);
    chk = 0; len_sum = 0; bad = 0; t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
        unsigned char *o = NULL;
        size_t n = lj_encode_rgba(rgba, &o);
        if (n < 4) bad++;
        else { chk += (uint64_t)o[0] + o[n - 1]; len_sum += n; }
        free(o);
    }
    ns = now_ns() - t0;
    printf("KERNEL enc_color_libjpeg px=%zu iters=%d bad=%d len_sum=%zu chk=%llu ns=%llu ns_per_px=%.6f\n",
           PX, ITERS, bad, len_sum, (unsigned long long)chk, (unsigned long long)ns,
           (double)ns / ((double)ITERS * PX));

    (void)warm_len;
    free(gray); free(rgba); free(outg); free(outr); free(enc);
    free(gray_fix); free(color_fix);
    return 0;
}
