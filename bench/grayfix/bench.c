/* Control harness for the gray JPEG fixture benchmark: times direct
 * libjpeg-turbo 2.1.5 and the repo shim on the same 512x512 q90 fixtures as
 * bench/grayfix/src/main.rt (fill/gradient/dense internal, optional real raw
 * file argv[1]).  Prints KERNEL enc_gray_libjpeg_<f> and enc_gray_shimc_<f>
 * with full FNV-1a hash of the warmed stream bytes. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <jpeglib.h>

extern int shim_jpeg_encode_gray8(const unsigned char *gray, size_t len,
                                  unsigned width, unsigned height,
                                  unsigned quality,
                                  unsigned char *out, size_t cap, size_t *out_len);

#define W 512
#define H 512
#define PX (W * H)
#define Q 90
#define ITERS 5
#define CAP (2 * 1024 * 1024)

static uint64_t fnv1a(const unsigned char *p, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; ++i) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static uint64_t chk(const unsigned char *p, size_t n) {
    return (uint64_t)p[0] + (uint64_t)p[n - 1];
}

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

static int encode_lj(const unsigned char *g, unsigned char **out, unsigned long *sz) {
    struct jpeg_compress_struct c;
    struct jpeg_error_mgr e;
    *out = NULL; *sz = 0;
    c.err = jpeg_std_error(&e);
    jpeg_create_compress(&c);
    jpeg_mem_dest(&c, out, sz);
    c.image_width = W; c.image_height = H; c.input_components = 1;
    c.in_color_space = JCS_GRAYSCALE;
    jpeg_set_defaults(&c);
    jpeg_set_colorspace(&c, JCS_GRAYSCALE);
    jpeg_set_quality(&c, Q, TRUE);
    c.dct_method = JDCT_ISLOW;
    jpeg_start_compress(&c, TRUE);
    while (c.next_scanline < H) {
        JSAMPROW row = (JSAMPROW)(g + (size_t)c.next_scanline * W);
        jpeg_write_scanlines(&c, &row, 1);
    }
    jpeg_finish_compress(&c);
    jpeg_destroy_compress(&c);
    return 0;
}

static void bench_lj(const char *name, const unsigned char *g) {
    unsigned char *warm = NULL; unsigned long wsz = 0;
    encode_lj(g, &warm, &wsz);
    uint64_t wh = fnv1a(warm, wsz);
    free(warm);
    uint64_t acc = 0; size_t lsum = 0;
    double t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
        unsigned char *out = NULL; unsigned long sz = 0;
        encode_lj(g, &out, &sz);
        lsum += sz; acc += chk(out, sz);
        free(out);
    }
    double dt = now_ns() - t0;
    printf("KERNEL enc_gray_libjpeg_%s px=%d iters=%d warm_len=%lu len_sum=%zu chk=%llu full=%llu ns=%.0f ns_per_px=%.6f\n",
           name, PX, ITERS, wsz, lsum, (unsigned long long)acc, (unsigned long long)wh, dt, dt / (ITERS * (double)PX));
}

static void bench_shim(const char *name, const unsigned char *g) {
    static unsigned char out[CAP];
    size_t wlen = 0;
    int c = shim_jpeg_encode_gray8(g, PX, W, H, Q, out, CAP, &wlen);
    if (c != 0 || wlen < 4) { printf("ERR shim_%s warm code=%d len=%zu\n", name, c, wlen); return; }
    uint64_t wh = fnv1a(out, wlen);
    uint64_t acc = 0; size_t lsum = 0; int bad = 0;
    double t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
        size_t len = 0;
        int code = shim_jpeg_encode_gray8(g, PX, W, H, Q, out, CAP, &len);
        if (code != 0 || len < 4) bad++; else { lsum += len; acc += chk(out, len); }
    }
    double dt = now_ns() - t0;
    printf("KERNEL enc_gray_shimc_%s px=%d iters=%d bad=%d warm_len=%zu len_sum=%zu chk=%llu full=%llu ns=%.0f ns_per_px=%.6f\n",
           name, PX, ITERS, bad, wlen, lsum, (unsigned long long)acc, (unsigned long long)wh, dt, dt / (ITERS * (double)PX));
}

int main(int argc, char **argv) {
    unsigned char *g = malloc(PX);
    if (!g) return 1;
    /* fill */
    for (int i = 0; i < PX; ++i) g[i] = (unsigned char)((i * 37 + 11) % 256);
    bench_lj("fill", g); bench_shim("fill", g);
    /* gradient */
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        int r = (x*17 + y*7 + 3) % 256, gg = (x*5 + y*19 + 31) % 256, b = (x*13 + y*29 + 77) % 256;
        g[y*W + x] = (unsigned char)((77*r + 150*gg + 29*b) >> 8);
    }
    bench_lj("grad", g); bench_shim("grad", g);
    /* dense */
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
        g[y*W + x] = (unsigned char)((x*x/37 + y*y/53 + x*y/97) & 255);
    bench_lj("dense", g); bench_shim("dense", g);
    if (argc > 1) {
        FILE *f = fopen(argv[1], "rb");
        if (!f) { printf("ERR read real fixture %s\n", argv[1]); free(g); return 1; }
        size_t n = fread(g, 1, PX, f);
        fclose(f);
        if (n != PX) { printf("ERR real fixture bytes=%zu expected=%d\n", n, PX); free(g); return 1; }
        printf("FIXTURE real_path=%s bytes=%d full=%llu\n", argv[1], PX, (unsigned long long)fnv1a(g, PX));
        bench_lj("real", g); bench_shim("real", g);
    }
    free(g);
    return 0;
}
