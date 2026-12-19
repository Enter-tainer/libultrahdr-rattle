// C++ baseline for ultrahdr::sampleRgba8888 (lib/src/gainmapmath.cpp:518-552).
// Same synthetic 512x512 RGBA8888 input, s=8, 10 iterations as bench/src/main.rt.
//
// Compile (see notes/perf-plan.md), e.g. against a built libultrahdr:
//   g++ -O3 -std=c++17 -I<SRC> -I<SRC>/lib/include <extra jpeg include dirs> \
//       bench/cpp/sample_bench.cpp <libuhdr.a> <libjpeg.a> -lpthread -o sample_cpp
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ultrahdr_api.h"
#include "ultrahdr/gainmapmath.h"

using namespace ultrahdr;

int main() {
  const int W = 512, H = 512, S = 8;
  const size_t NBYTES = (size_t)W * H * 4;
  std::vector<uint8_t> bytes(NBYTES);
  for (size_t i = 0; i < NBYTES; ++i) {
    bytes[i] = static_cast<uint8_t>((i * 37 + 11) % 256);
  }

  uhdr_raw_image_t img;
  std::memset(&img, 0, sizeof(img));
  img.fmt = UHDR_IMG_FMT_32bppRGBA8888;
  img.w = W;
  img.h = H;
  img.cg = UHDR_CG_BT_709;
  img.ct = UHDR_CT_SRGB;
  img.range = UHDR_CR_FULL_RANGE;
  img.planes[UHDR_PLANE_PACKED] = bytes.data();
  img.stride[UHDR_PLANE_PACKED] = W;

  auto start = std::chrono::steady_clock::now();
  double acc = 0.0;
  for (int it = 0; it < 10; ++it) {
    float sum = 0.0f;
    for (size_t by = 0; by < (size_t)H / S; ++by) {
      for (size_t bx = 0; bx < (size_t)W / S; ++bx) {
        Color c = sampleRgba8888(&img, S, bx, by);
        sum += c.r + c.g + c.b;
      }
    }
    acc += sum;
  }
  auto end = std::chrono::steady_clock::now();
  double ns = std::chrono::duration<double, std::nano>(end - start).count();
  std::printf("it=10 blocks=4096 px_per_iter=262144 sum=%.13g ns=%.0f ns_per_px=%.6g\n",
              acc, ns, ns / (10.0 * 262144.0));
  return 0;
}
