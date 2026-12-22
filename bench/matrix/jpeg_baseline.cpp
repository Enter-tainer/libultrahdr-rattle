// Standard C++/libjpeg-turbo plain JPEG baseline for the size × q matrix.
//
// Mirrors the repository's existing reference path: direct libjpeg-turbo
// 2.1.5 C API with JDCT_ISLOW, default 4:2:0 sampling, RGBA8888 input, q
// applied to the image, encode via jpeg_mem_dest, decode to RGBA8888 with
// fancy upsampling into a reused buffer.  Same image bytes / size / q as the
// pure-Rattle encoder and decoder.  Directional baseline; timetable only.
//
// Usage: jpeg_baseline W H content q iters round real_rgba_or_dash
// Prints QROW lines with impl=cpp.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {
#include <jpeglib.h>
}

namespace {
uint64_t now_ns() {
  return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

uint64_t sample_pair(const uint8_t* p, size_t n) {
  return (uint64_t)p[0] + (uint64_t)p[n - 1];
}

uint64_t sample_rgba(const uint8_t* p, size_t n) {
  return (uint64_t)p[0] + (uint64_t)p[1] + (uint64_t)p[n - 4] + (uint64_t)p[n - 1];
}

uint64_t fnv(const uint8_t* p, size_t n) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < n; ++i) {
    h ^= (uint64_t)p[i];
    h *= 1099511628211ull;
  }
  return h;
}

// Returns malloc'd JPEG bytes (caller free) and length, or nullptr on error.
unsigned char* encode_rgba(const uint8_t* rgba, int W, int H, int Q, size_t* outlen) {
  struct jpeg_compress_struct cinfo;
  struct jpeg_error_mgr jerr;
  cinfo.err = jpeg_std_error(&jerr);
  jpeg_create_compress(&cinfo);
  unsigned char* buf = nullptr;
  unsigned long size = 0;
  jpeg_mem_dest(&cinfo, &buf, &size);
  cinfo.image_width = (JDIMENSION)W;
  cinfo.image_height = (JDIMENSION)H;
  cinfo.input_components = 4;
  cinfo.in_color_space = JCS_EXT_RGBA;
  jpeg_set_defaults(&cinfo);
  jpeg_set_quality(&cinfo, Q, TRUE);
  cinfo.dct_method = JDCT_ISLOW;
  jpeg_start_compress(&cinfo, TRUE);
  while (cinfo.next_scanline < cinfo.image_height) {
    JSAMPROW row = (JSAMPROW)(rgba + (size_t)cinfo.next_scanline * (size_t)W * 4);
    if (jpeg_write_scanlines(&cinfo, &row, 1) != 1) {
      jpeg_destroy_compress(&cinfo);
      free(buf);
      return nullptr;
    }
  }
  jpeg_finish_compress(&cinfo);
  size_t n = (size_t)size;
  jpeg_destroy_compress(&cinfo);
  *outlen = n;
  return buf;
}

bool decode_rgba(const uint8_t* data, size_t len, int W, int H, uint8_t* out, size_t* written) {
  struct jpeg_decompress_struct cinfo;
  struct jpeg_error_mgr jerr;
  cinfo.err = jpeg_std_error(&jerr);
  jpeg_create_decompress(&cinfo);
  jpeg_mem_src(&cinfo, data, (unsigned long)len);
  if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
    jpeg_destroy_decompress(&cinfo);
    return false;
  }
  cinfo.out_color_space = JCS_EXT_RGBA;
  cinfo.dct_method = JDCT_ISLOW;
  cinfo.do_fancy_upsampling = TRUE;
  jpeg_start_decompress(&cinfo);
  size_t row_bytes = (size_t)cinfo.output_width * (size_t)cinfo.output_components;
  if ((int)cinfo.output_width != W || (int)cinfo.output_height != H ||
      cinfo.output_components != 4) {
    jpeg_destroy_decompress(&cinfo);
    return false;
  }
  while (cinfo.output_scanline < cinfo.output_height) {
    JSAMPROW row = out + (size_t)cinfo.output_scanline * row_bytes;
    if (jpeg_read_scanlines(&cinfo, &row, 1) != 1) {
      jpeg_destroy_decompress(&cinfo);
      return false;
    }
  }
  jpeg_finish_decompress(&cinfo);
  *written = (size_t)W * (size_t)H * 4;
  jpeg_destroy_decompress(&cinfo);
  return true;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 7) {
    std::printf("ERR usage: jpeg_baseline W H content q iters round real_rgba_or_dash\n");
    return 1;
  }
  int W = std::atoi(argv[1]);
  int H = std::atoi(argv[2]);
  const char* content = argv[3];
  int Q = std::atoi(argv[4]);
  int ITERS = std::atoi(argv[5]);
  int round = std::atoi(argv[6]);
  if (W <= 0 || H <= 0 || Q <= 0 || Q > 100 || ITERS <= 0 || round <= 0) {
    std::printf("ERR args\n");
    return 1;
  }
  size_t PX = (size_t)W * (size_t)H;
  std::vector<uint8_t> rgba(PX * 4);
  if (std::strcmp(content, "real") == 0) {
    FILE* f = std::fopen(argv[7], "rb");
    if (!f) { std::printf("ERR open %s\n", argv[7]); return 1; }
    if (std::fread(rgba.data(), 1, rgba.size(), f) != rgba.size()) {
      std::fclose(f);
      std::printf("ERR read %s\n", argv[7]);
      return 1;
    }
    std::fclose(f);
  } else if (std::strcmp(content, "dense") == 0) {
    for (size_t i = 0; i < rgba.size(); ++i) rgba[i] = (uint8_t)((i * 37 + 11) % 256);
  } else {
    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        size_t o = ((size_t)y * W + (size_t)x) * 4;
        rgba[o + 0] = (uint8_t)((x * 17 + y * 7 + 3) % 256);
        rgba[o + 1] = (uint8_t)((x * 5 + y * 19 + 31) % 256);
        rgba[o + 2] = (uint8_t)((x * 13 + y * 29 + 77) % 256);
        rgba[o + 3] = 255;
      }
    }
  }

  size_t stream_bytes = 0;
  unsigned char* warm = nullptr;
  bool shared_stream = argc >= 9;
  std::vector<unsigned char> shared_buf;
  if (shared_stream) {
    FILE* sf = std::fopen(argv[8], "rb");
    if (!sf) { std::printf("ERR open stream %s\n", argv[8]); return 1; }
    std::fseek(sf, 0, SEEK_END);
    long sl = std::ftell(sf);
    std::fseek(sf, 0, SEEK_SET);
    if (sl < 4) { std::fclose(sf); std::printf("ERR stream short\n"); return 1; }
    shared_buf.resize((size_t)sl);
    if (std::fread(shared_buf.data(), 1, shared_buf.size(), sf) != shared_buf.size()) {
      std::fclose(sf); std::printf("ERR read stream\n"); return 1;
    }
    std::fclose(sf);
    stream_bytes = shared_buf.size();
    warm = shared_buf.data();
  } else {
    warm = encode_rgba(rgba.data(), W, H, Q, &stream_bytes);
    if (!warm || stream_bytes < 4) {
      std::printf("ERR enc_cpp warm\n");
      free(warm);
      return 1;
    }
  }
  const uint64_t stream_full = fnv(warm, stream_bytes);
  int enc_valid = (warm[0] == 0xFF && warm[1] == 0xD8) ? 1 : 0;
  uint64_t chk = 0, len_sum = 0;
  int bad = 0;
  uint64_t ens = 0;
  if (!shared_stream) {
    uint64_t t0 = now_ns();
    for (int it = 0; it < ITERS; ++it) {
      size_t n = 0;
      unsigned char* buf = encode_rgba(rgba.data(), W, H, Q, &n);
      if (!buf || n < 4) bad++;
      else { chk += sample_pair(buf, n); len_sum += n; }
      free(buf);
    }
    ens = now_ns() - t0;
  }

  std::vector<uint8_t> warm_out(PX * 4);
  size_t written = 0;
  if (!decode_rgba(warm, stream_bytes, W, H, warm_out.data(), &written) ||
      written != PX * 4) {
    std::printf("ERR dec_cpp warm\n");
    free(warm);
    return 1;
  }
  const uint64_t out_full = fnv(warm_out.data(), warm_out.size());
  if (!shared_stream) {
    if (bad != 0 || len_sum != stream_bytes * (size_t)ITERS) enc_valid = 0;
    std::printf(
        "QROW impl=cpp op=encode profile=420 size=%dx%d content=%s q=%d px=%zu iters=%d bad=%d len=%zu len_sum=%llu chk=%llu full=%llu valid=%d ns=%llu ns_per_px=%.6f\n",
        W, H, content, Q, PX, ITERS, bad, stream_bytes, (unsigned long long)len_sum,
        (unsigned long long)chk, (unsigned long long)stream_full, enc_valid,
        (unsigned long long)ens, (double)ens / ((double)ITERS * (double)PX));
  }

  std::vector<uint8_t> outbuf(PX * 4);
  chk = 0; len_sum = 0; bad = 0;
  uint64_t t0 = now_ns();
  for (int it = 0; it < ITERS; ++it) {
    size_t w2 = 0;
    if (!decode_rgba(warm, stream_bytes, W, H, outbuf.data(), &w2) || w2 != PX * 4) {
      bad++;
    } else {
      chk += sample_rgba(outbuf.data(), outbuf.size());
      len_sum += w2;
    }
  }
  uint64_t dns = now_ns() - t0;
  int dec_valid = (bad == 0 && len_sum == PX * 4 * (size_t)ITERS) ? 1 : 0;
  std::printf(
      "QROW impl=cpp op=decode profile=420 size=%dx%d content=%s q=%d px=%zu iters=%d bad=%d stream_len=%zu len_sum=%llu chk=%llu full=%llu valid=%d ns=%llu ns_per_px=%.6f\n",
      W, H, content, Q, PX, ITERS, bad, stream_bytes, (unsigned long long)len_sum,
      (unsigned long long)chk, (unsigned long long)out_full, dec_valid,
      (unsigned long long)dns, (double)dns / ((double)ITERS * (double)PX));
  if (!shared_stream) free(warm);
  if (!shared_stream && !enc_valid) return 1;
  if (!dec_valid) return 1;
  return 0;
}