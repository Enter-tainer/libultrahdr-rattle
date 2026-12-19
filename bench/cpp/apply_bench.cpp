// C++ baseline for the image gain-map apply path:
// UltraHdr::applyGainMap (lib/src/jpegr.cpp:1714-2023) on a 512x512
// RGBA8888 base and a 256x256 8bpp monochrome gain map, LINEAR output.
//
// NOTE: this is an approximate baseline, not bit-for-bit equivalent to
// uhdr::imapply::apply_gainmap_rgba8888:
//   - C++ output_ct=LINEAR requires 64bppRGBAHalfFloat (Rattle writes RGBA8888);
//   - C++ uses sRGB/apply-gain LUTs and up to 4 worker threads (Rattle is scalar,
//     single-threaded).  Both use the same synthetic byte pattern:
//     byte[i] = (i * 37 + 11) mod 256, and metadata max=4/min=1/gamma=1.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ultrahdr_api.h"
#include "ultrahdr/ultrahdrcommon.h"

using namespace ultrahdr;

int main() {
  const int W = 512, H = 512, GM_W = 256, GM_H = 256;
  std::vector<uint8_t> base((size_t)W * H * 4);
  for (size_t i = 0; i < base.size(); ++i) base[i] = static_cast<uint8_t>((i * 37 + 11) % 256);
  std::vector<uint8_t> gm((size_t)GM_W * GM_H);
  for (size_t i = 0; i < gm.size(); ++i) gm[i] = static_cast<uint8_t>((i * 37 + 11) % 256);
  std::vector<uint8_t> out((size_t)W * H * 8);

  uhdr_raw_image_t sdr;
  std::memset(&sdr, 0, sizeof(sdr));
  sdr.fmt = UHDR_IMG_FMT_32bppRGBA8888;
  sdr.cg = UHDR_CG_BT_709;
  sdr.ct = UHDR_CT_SRGB;
  sdr.range = UHDR_CR_FULL_RANGE;
  sdr.w = W;
  sdr.h = H;
  sdr.planes[UHDR_PLANE_PACKED] = base.data();
  sdr.stride[UHDR_PLANE_PACKED] = W;

  uhdr_raw_image_t gainmap;
  std::memset(&gainmap, 0, sizeof(gainmap));
  gainmap.fmt = UHDR_IMG_FMT_8bppYCbCr400;
  gainmap.cg = UHDR_CG_BT_709;
  gainmap.ct = UHDR_CT_LINEAR;
  gainmap.range = UHDR_CR_FULL_RANGE;
  gainmap.w = GM_W;
  gainmap.h = GM_H;
  gainmap.planes[UHDR_PLANE_Y] = gm.data();
  gainmap.stride[UHDR_PLANE_Y] = GM_W;

  uhdr_raw_image_t dest;
  std::memset(&dest, 0, sizeof(dest));
  dest.fmt = UHDR_IMG_FMT_64bppRGBAHalfFloat;
  dest.cg = UHDR_CG_BT_709;
  dest.ct = UHDR_CT_LINEAR;
  dest.range = UHDR_CR_FULL_RANGE;
  dest.w = W;
  dest.h = H;
  dest.planes[UHDR_PLANE_PACKED] = out.data();
  dest.stride[UHDR_PLANE_PACKED] = W;

  uhdr_gainmap_metadata_ext_t meta(kJpegrVersion);
  for (int i = 0; i < 3; ++i) {
    meta.max_content_boost[i] = 4.0f;
    meta.min_content_boost[i] = 1.0f;
    meta.gamma[i] = 1.0f;
    meta.offset_sdr[i] = 0.0f;
    meta.offset_hdr[i] = 0.0f;
  }
  meta.hdr_capacity_max = 4.0f;
  meta.hdr_capacity_min = 1.0f;
  meta.use_base_cg = 1;

  UltraHdr codec;
  auto err = codec.applyGainMap(&sdr, &gainmap, &meta, UHDR_CT_LINEAR,
                                UHDR_IMG_FMT_64bppRGBAHalfFloat, 4.0f, &dest);
  if (err.error_code != UHDR_CODEC_OK) {
    std::printf("warmup error %d: %s\n", (int)err.error_code, err.detail);
    return 1;
  }

  const int iters = 5;
  auto start = std::chrono::steady_clock::now();
  for (int it = 0; it < iters; ++it) {
    auto e = codec.applyGainMap(&sdr, &gainmap, &meta, UHDR_CT_LINEAR,
                                UHDR_IMG_FMT_64bppRGBAHalfFloat, 4.0f, &dest);
    if (e.error_code != UHDR_CODEC_OK) {
      std::printf("error %d: %s\n", (int)e.error_code, e.detail);
      return 1;
    }
  }
  auto end = std::chrono::steady_clock::now();
  double ns = std::chrono::duration<double, std::nano>(end - start).count();
  std::printf("applyGainMap(linear->RGBAHalfFloat, 4 threads, LUTs) it=%d px_per_iter=%d first=0x%02x last=0x%02x ns=%.0f ns_per_px=%.4f\n",
              iters, W * H, out[0], out[out.size() - 1], ns, ns / (iters * (double)(W * H)));
  return 0;
}
