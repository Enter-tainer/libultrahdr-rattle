// Google libultrahdr C++ end-to-end baseline for the size × quality matrix.
//
// Same synthetic SDR/HDR gradient content and sampled parameters as the Rattle
// driver: realtime preset, s=8, single-channel gain map, min/max boost 1/1000,
// gamma 1, hdr_white=1000 (HLG), base and gain-map quality = q.  C++ raw HDR
// intent does not accept 32bppRGBA8888, so the same 8-bit gradient is packed
// into 32bppRGBA1010102 with HLG transfer (10-bit values rounded from 8-bit);
// decode uses the decoder default output (64bppRGBAHalfFloat, LINEAR, FLT_MAX
// max boost).  Directional whole-pipeline baseline, not bit-identical.
//
// Usage: uhdr_cpp W H q iters round  -> prints UROW lines.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "ultrahdr_api.h"

namespace {
const int S = 8;

uint64_t sample_pair(const std::vector<uint8_t>& p) {
  return (uint64_t)p.front() + (uint64_t)p.back();
}

uint64_t sample_rgba(const std::vector<uint8_t>& p) {
  size_t n = p.size();
  return (uint64_t)p[0] + (uint64_t)p[1] + (uint64_t)p[n - 4] + (uint64_t)p[n - 1];
}

uint64_t fnv(const std::vector<uint8_t>& p) {
  uint64_t h = 1469598103934665603ull;
  for (uint8_t b : p) {
    h ^= (uint64_t)b;
    h *= 1099511628211ull;
  }
  return h;
}

uint64_t now_ns() {
  return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

std::vector<uint8_t> encode_once(const std::vector<uint8_t>& sdr,
                                 const std::vector<uint32_t>& hdr,
                                 int W, int H, int Q,
                                 uhdr_error_info_t* last_err = nullptr) {
  uhdr_codec_private_t* enc = uhdr_create_encoder();
  if (!enc) return {};
  uhdr_raw_image_t sdr_img;
  std::memset(&sdr_img, 0, sizeof(sdr_img));
  sdr_img.fmt = UHDR_IMG_FMT_32bppRGBA8888;
  sdr_img.cg = UHDR_CG_BT_709;
  sdr_img.ct = UHDR_CT_SRGB;
  sdr_img.range = UHDR_CR_FULL_RANGE;
  sdr_img.w = (uint32_t)W;
  sdr_img.h = (uint32_t)H;
  sdr_img.planes[UHDR_PLANE_PACKED] = const_cast<uint8_t*>(sdr.data());
  sdr_img.stride[UHDR_PLANE_PACKED] = (uint32_t)W;

  uhdr_raw_image_t hdr_img;
  std::memset(&hdr_img, 0, sizeof(hdr_img));
  hdr_img.fmt = UHDR_IMG_FMT_32bppRGBA1010102;
  hdr_img.cg = UHDR_CG_BT_709;
  hdr_img.ct = UHDR_CT_HLG;
  hdr_img.range = UHDR_CR_FULL_RANGE;
  hdr_img.w = (uint32_t)W;
  hdr_img.h = (uint32_t)H;
  hdr_img.planes[UHDR_PLANE_PACKED] = const_cast<uint32_t*>(hdr.data());
  hdr_img.stride[UHDR_PLANE_PACKED] = (uint32_t)W;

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

int main(int argc, char** argv) {
  if (argc < 8) {
    std::printf("ERR usage: uhdr_cpp W H q iters round sdr_rgba hdr_rgba\n");
    return 1;
  }
  int W = std::atoi(argv[1]);
  int H = std::atoi(argv[2]);
  int Q = std::atoi(argv[3]);
  int ITERS = std::atoi(argv[4]);
  int round = std::atoi(argv[5]);
  if (W <= 0 || H <= 0 || Q <= 0 || Q > 100 || ITERS <= 0 || round <= 0) {
    std::printf("ERR args W=%d H=%d q=%d iters=%d round=%d\n", W, H, Q, ITERS, round);
    return 1;
  }
  size_t PX = (size_t)W * (size_t)H;
  std::vector<uint8_t> sdr(PX * 4);
  std::vector<uint8_t> hdr8(PX * 4);
  {
    FILE* f = std::fopen(argv[6], "rb");
    if (!f || std::fread(sdr.data(), 1, sdr.size(), f) != sdr.size()) {
      std::printf("ERR read sdr %s\n", argv[6]);
      if (f) std::fclose(f);
      return 1;
    }
    std::fclose(f);
    f = std::fopen(argv[7], "rb");
    if (!f || std::fread(hdr8.data(), 1, hdr8.size(), f) != hdr8.size()) {
      std::printf("ERR read hdr %s\n", argv[7]);
      if (f) std::fclose(f);
      return 1;
    }
    std::fclose(f);
  }
  std::vector<uint32_t> hdr(PX);
  for (size_t i = 0; i < PX; ++i) {
    uint32_t r = hdr8[i * 4 + 0];
    uint32_t g = hdr8[i * 4 + 1];
    uint32_t b = hdr8[i * 4 + 2];
    uint32_t r10 = (r * 1023u + 127u) / 255u;
    uint32_t g10 = (g * 1023u + 127u) / 255u;
    uint32_t b10 = (b * 1023u + 127u) / 255u;
    hdr[i] = r10 | (g10 << 10) | (b10 << 20) | (3u << 30);
  }

  uhdr_error_info_t err;
  std::vector<uint8_t> warm_stream = encode_once(sdr, hdr, W, H, Q, &err);
  if (warm_stream.size() < 4 || warm_stream[0] != 0xFF || warm_stream[1] != 0xD8) {
    std::printf("ERR enc_cpp warm code=%d detail=%s len=%zu\n",
                (int)err.error_code, err.detail, warm_stream.size());
    return 1;
  }
  const size_t stream_bytes = warm_stream.size();
  const uint64_t stream_full = fnv(warm_stream);

  uint64_t chk = 0, len_sum = 0;
  int bad = 0;
  uint64_t t0 = now_ns();
  for (int it = 0; it < ITERS; ++it) {
    std::vector<uint8_t> v = encode_once(sdr, hdr, W, H, Q, &err);
    if (v.size() < 4) bad++;
    else { chk += sample_pair(v); len_sum += v.size(); }
  }
  uint64_t ens = now_ns() - t0;

  std::vector<uint8_t> warm_out;
  if (!decode_once(warm_stream, warm_out, &err) || warm_out.size() != PX * 8) {
    std::printf("ERR dec_cpp warm code=%d detail=%s len=%zu\n",
                (int)err.error_code, err.detail, warm_out.size());
    return 1;
  }
  const uint64_t out_full = fnv(warm_out);
  int enc_valid = (bad == 0 && len_sum == stream_bytes * ITERS) ? 1 : 0;
  std::printf(
      "UROW impl=cpp op=encode profile=uhdr420 size=%dx%d content=photo q=%d px=%zu iters=%d bad=%d len=%zu len_sum=%llu chk=%llu full=%llu valid=%d ns=%llu ns_per_px=%.6f\n",
      W, H, Q, PX, ITERS, bad, stream_bytes, (unsigned long long)len_sum,
      (unsigned long long)chk, (unsigned long long)stream_full, enc_valid,
      (unsigned long long)ens, (double)ens / ((double)ITERS * (double)PX));

  chk = 0; len_sum = 0; bad = 0;
  t0 = now_ns();
  for (int it = 0; it < ITERS; ++it) {
    std::vector<uint8_t> d;
    if (!decode_once(warm_stream, d, &err)) bad++;
    else { chk += sample_rgba(d); len_sum += d.size(); }
  }
  uint64_t dns = now_ns() - t0;
  int dec_valid = (bad == 0 && len_sum == PX * 8 * ITERS) ? 1 : 0;
  std::printf(
      "UROW impl=cpp op=decode profile=uhdr420 size=%dx%d content=photo q=%d px=%zu iters=%d bad=%d stream_len=%zu len_sum=%llu chk=%llu full=%llu valid=%d ns=%llu ns_per_px=%.6f\n",
      W, H, Q, PX, ITERS, bad, stream_bytes, (unsigned long long)len_sum,
      (unsigned long long)chk, (unsigned long long)out_full, dec_valid,
      (unsigned long long)dns, (double)dns / ((double)ITERS * (double)PX));
  if (!enc_valid || !dec_valid) return 1;
  return 0;
}
