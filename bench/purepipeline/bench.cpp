// C++ libultrahdr v2.0.2 end-to-end baseline for bench/purepipeline.
//
// Same synthetic 512x512 SDR/HDR gradient as the Rattle harness, q90, realtime
// preset, s=8, single-channel gain map, min/max boost 1/1000, gamma 1,
// hdr_white=1000 (HLG).  C++ raw HDR intent does not accept 32bppRGBA8888, so
// the same 8-bit gradient is packed into 32bppRGBA1010102 with HLG transfer
// (10-bit values rounded from the 8-bit samples).  Decode uses the decoder
// default output (64bppRGBAHalfFloat, LINEAR, max display boost FLT_MAX),
// whereas the Rattle driver renders RGBA8888 with output transfer 0/LINEAR
// and weight 1.0.  Directional baseline only, not bit-identical.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ultrahdr_api.h"

namespace {
const int W = 512, H = 512, S = 8;
const size_t PX = (size_t)W * H;
const int Q = 90;
const int ITERS = 5;

void fill_rgba(std::vector<uint8_t>& out, bool bright) {
  out.resize(PX * 4);
  size_t k = 0;
  for (int y = 0; y < H; ++y) {
    for (int x = 0; x < W; ++x) {
      uint32_t r = (uint32_t)(x * 17 + y * 7 + 3) % 256;
      uint32_t g = (uint32_t)(x * 5 + y * 19 + 31) % 256;
      uint32_t b = (uint32_t)(x * 13 + y * 29 + 77) % 256;
      if (bright) {
        r = (r * 3 + 17) / 2 % 256;
        g = (g * 3 + 11) / 2 % 256;
        b = (b * 3 + 7) / 2 % 256;
      }
      out[k++] = (uint8_t)r;
      out[k++] = (uint8_t)g;
      out[k++] = (uint8_t)b;
      out[k++] = 255;
    }
  }
}

void fill_1010102(std::vector<uint32_t>& out, bool bright) {
  out.resize(PX);
  size_t k = 0;
  for (int y = 0; y < H; ++y) {
    for (int x = 0; x < W; ++x) {
      uint32_t r = (uint32_t)(x * 17 + y * 7 + 3) % 256;
      uint32_t g = (uint32_t)(x * 5 + y * 19 + 31) % 256;
      uint32_t b = (uint32_t)(x * 13 + y * 29 + 77) % 256;
      if (bright) {
        r = (r * 3 + 17) / 2 % 256;
        g = (g * 3 + 11) / 2 % 256;
        b = (b * 3 + 7) / 2 % 256;
      }
      uint32_t r10 = (r * 1023u + 127u) / 255u;
      uint32_t g10 = (g * 1023u + 127u) / 255u;
      uint32_t b10 = (b * 1023u + 127u) / 255u;
      out[k++] = r10 | (g10 << 10) | (b10 << 20) | (3u << 30);
    }
  }
}

uint64_t sample_pair(const std::vector<uint8_t>& p) {
  return (uint64_t)p.front() + (uint64_t)p.back();
}

uint64_t sample_rgba(const std::vector<uint8_t>& p) {
  size_t n = p.size();
  return (uint64_t)p[0] + (uint64_t)p[1] + (uint64_t)p[n - 4] + (uint64_t)p[n - 1];
}

uint64_t now_ns() {
  return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// Returns encoded stream bytes, or empty vector on error.
std::vector<uint8_t> encode_once(const std::vector<uint8_t>& sdr,
                                 const std::vector<uint32_t>& hdr,
                                 uhdr_error_info_t* last_err = nullptr) {
  uhdr_codec_private_t* enc = uhdr_create_encoder();
  if (!enc) return {};
  uhdr_raw_image_t sdr_img;
  std::memset(&sdr_img, 0, sizeof(sdr_img));
  sdr_img.fmt = UHDR_IMG_FMT_32bppRGBA8888;
  sdr_img.cg = UHDR_CG_BT_709;
  sdr_img.ct = UHDR_CT_SRGB;
  sdr_img.range = UHDR_CR_FULL_RANGE;
  sdr_img.w = W;
  sdr_img.h = H;
  sdr_img.planes[UHDR_PLANE_PACKED] = const_cast<uint8_t*>(sdr.data());
  sdr_img.stride[UHDR_PLANE_PACKED] = W;

  uhdr_raw_image_t hdr_img;
  std::memset(&hdr_img, 0, sizeof(hdr_img));
  hdr_img.fmt = UHDR_IMG_FMT_32bppRGBA1010102;
  hdr_img.cg = UHDR_CG_BT_709;
  hdr_img.ct = UHDR_CT_HLG;
  hdr_img.range = UHDR_CR_FULL_RANGE;
  hdr_img.w = W;
  hdr_img.h = H;
  hdr_img.planes[UHDR_PLANE_PACKED] = const_cast<uint32_t*>(hdr.data());
  hdr_img.stride[UHDR_PLANE_PACKED] = W;

  uhdr_error_info_t e = uhdr_enc_set_raw_image(enc, &hdr_img, UHDR_HDR_IMG);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_enc_set_raw_image(enc, &sdr_img, UHDR_SDR_IMG);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_enc_set_preset(enc, UHDR_USAGE_REALTIME);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_enc_set_quality(enc, Q, UHDR_BASE_IMG);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_enc_set_quality(enc, Q, UHDR_GAIN_MAP_IMG);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_enc_set_gainmap_scale_factor(enc, S);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_enc_set_using_multi_channel_gainmap(enc, 0);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_enc_set_gainmap_gamma(enc, 1.0f);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_enc_set_min_max_content_boost(enc, 1.0f, 1000.0f);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_enc_set_target_display_peak_brightness(enc, 1000.0f);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_encode(enc);

  std::vector<uint8_t> out;
  if (e.error_code == UHDR_CODEC_OK) {
    uhdr_compressed_image_t* s = uhdr_get_encoded_stream(enc);
    if (s && s->data && s->data_sz >= 4) {
      out.assign((const uint8_t*)s->data, (const uint8_t*)s->data + s->data_sz);
    }
  }
  if (last_err) *last_err = e;
  uhdr_release_encoder(enc);
  return out;
}

bool decode_once(const std::vector<uint8_t>& stream, std::vector<uint8_t>& out,
                 uhdr_error_info_t* last_err = nullptr) {
  uhdr_codec_private_t* dec = uhdr_create_decoder();
  if (!dec) return false;
  uhdr_compressed_image_t img;
  std::memset(&img, 0, sizeof(img));
  img.data = const_cast<uint8_t*>(stream.data());
  img.data_sz = stream.size();
  img.capacity = stream.size();
  img.cg = UHDR_CG_BT_709;
  img.ct = UHDR_CT_SRGB;
  img.range = UHDR_CR_FULL_RANGE;
  uhdr_error_info_t e = uhdr_dec_set_image(dec, &img);
  if (e.error_code == UHDR_CODEC_OK) e = uhdr_decode(dec);
  bool ok = false;
  if (e.error_code == UHDR_CODEC_OK) {
    uhdr_raw_image_t* im = uhdr_get_decoded_image(dec);
    if (im && im->fmt == UHDR_IMG_FMT_64bppRGBAHalfFloat && im->planes[UHDR_PLANE_PACKED]) {
      size_t bytes = (size_t)im->w * im->h * 8;
      const uint8_t* p = (const uint8_t*)im->planes[UHDR_PLANE_PACKED];
      out.assign(p, p + bytes);
      ok = true;
    }
  }
  if (last_err) *last_err = e;
  uhdr_release_decoder(dec);
  return ok;
}

}  // namespace

int main() {
  std::vector<uint8_t> sdr;
  std::vector<uint32_t> hdr;
  fill_rgba(sdr, false);
  fill_1010102(hdr, true);

  uhdr_error_info_t err;
  std::vector<uint8_t> cpp_stream = encode_once(sdr, hdr, &err);
  if (cpp_stream.size() < 4) {
    std::printf("ERR enc_cpp warm code=%d detail=%s\n", (int)err.error_code, err.detail);
    return 1;
  }
  const size_t cpp_bytes = cpp_stream.size();

  uint64_t chk = 0, len_sum = 0;
  int bad = 0;
  uint64_t t0 = now_ns();
  for (int it = 0; it < ITERS; ++it) {
    std::vector<uint8_t> v = encode_once(sdr, hdr, &err);
    if (v.size() < 4) {
      bad++;
    } else {
      chk += sample_pair(v);
      len_sum += v.size();
    }
  }
  uint64_t ns = now_ns() - t0;
  std::printf("E2E enc_cpp px=%zu iters=%d bad=%d len_sum=%llu chk=%llu ns=%llu ns_per_px=%.6f\n",
              PX, ITERS, bad, (unsigned long long)len_sum, (unsigned long long)chk,
              (unsigned long long)ns, (double)ns / ((double)ITERS * (double)PX));

  std::vector<uint8_t> dec;
  if (!decode_once(cpp_stream, dec, &err)) {
    std::printf("ERR dec_cpp warm code=%d detail=%s\n", (int)err.error_code, err.detail);
    return 1;
  }
  if (dec.size() != PX * 8) {
    std::printf("ERR dec_cpp warm len=%zu\n", dec.size());
    return 1;
  }
  chk = 0;
  len_sum = 0;
  bad = 0;
  t0 = now_ns();
  for (int it = 0; it < ITERS; ++it) {
    std::vector<uint8_t> d;
    if (!decode_once(cpp_stream, d, &err)) {
      bad++;
    } else {
      chk += sample_rgba(d);
      len_sum += d.size();
    }
  }
  ns = now_ns() - t0;
  std::printf("E2E dec_cpp px=%zu iters=%d bad=%d len_sum=%llu chk=%llu ns=%llu ns_per_px=%.6f\n",
              PX, ITERS, bad, (unsigned long long)len_sum, (unsigned long long)chk,
              (unsigned long long)ns, (double)ns / ((double)ITERS * (double)PX));
  std::printf("FIXTURE cpp_bytes=%zu px=%zu s=%d q=%d iters=%d C++\n",
              cpp_bytes, PX, S, Q, ITERS);
  return 0;
}
