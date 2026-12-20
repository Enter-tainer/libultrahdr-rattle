// Differential-test reference harness (C++ libultrahdr, local source build).
// Emits one line per case: `TAG ID OUT <tokens...>`.
// Float tokens are the exact IEEE-754 binary32 bit patterns in decimal;
// the Rattle harness verify/diff/src/main.rt emits the identical protocol.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ultrahdr_api.h"
#include "ultrahdr/gainmapmath.h"
#include "ultrahdr/gainmapmetadata.h"

using namespace ultrahdr;

static uint32_t fb(float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  return u;
}
static float bf(uint32_t u) {
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}

struct Rng {
  uint32_t s;
  explicit Rng(uint32_t seed) : s(seed) {}
  uint32_t next() {
    s = s * 1664525u + 1013904223u;
    return s;
  }
};

// Positive finite float with binary32 exponent field in [lo, hi].
static float rpos(Rng& r, int lo, int hi) {
  uint32_t x = r.next();
  uint32_t e = (uint32_t)lo + (x % (uint32_t)(hi - lo + 1));
  uint32_t mant = (x >> 9) & 0x7FFFFFu;
  return bf((e << 23) | mant);
}
// Signed finite float with binary32 exponent field in [lo, hi].
static float rsgn(Rng& r, int lo, int hi) {
  uint32_t x = r.next();
  uint32_t sign = (x & 1u) ? 0x80000000u : 0u;
  uint32_t e = (uint32_t)lo + ((x >> 1) % (uint32_t)(hi - lo + 1));
  uint32_t mant = (x >> 12) & 0x7FFFFFu;
  return bf(sign | (e << 23) | mant);
}

static Color col3(float r, float g, float b) {
  Color c;
  c.r = r;
  c.g = g;
  c.b = b;
  return c;
}
static Color rcolor(Rng& r) {
  float rr = rsgn(r, 122, 128);
  float gg = rsgn(r, 122, 128);
  float bb = rsgn(r, 122, 128);
  return col3(rr, gg, bb);
}
static Color rposcolor(Rng& r) {
  float rr = rpos(r, 124, 127);
  float gg = rpos(r, 124, 127);
  float bb = rpos(r, 124, 127);
  return col3(rr, gg, bb);
}

static void pf(float x) { printf("%u ", fb(x)); }
static void pu(uint32_t x) { printf("%u ", x); }
static void pi(int32_t x) { printf("%d ", (int)x); }
static void pb(bool x) { printf("%d ", x ? 1 : 0); }
static void pcol(Color c) { pf(c.r); pf(c.g); pf(c.b); }
static void start(const char* tag, int id) { printf("%s %d OUT ", tag, id); }

// ---- Float metadata model (mirrors Rattle GainMapMetaReal) ----------------
struct FMeta {
  float maxc[3], minc[3], gamma[3], osdr[3], ohdr[3];
  float capmin, capmax;
  bool usebase;
};

static void copy_chan(FMeta& m, int dst, int src) {
  m.maxc[dst] = m.maxc[src];
  m.minc[dst] = m.minc[src];
  m.gamma[dst] = m.gamma[src];
  m.osdr[dst] = m.osdr[src];
  m.ohdr[dst] = m.ohdr[src];
}

static void gen_fmeta_chan(Rng& r, FMeta& m, int c) {
  m.minc[c] = rpos(r, 124, 126);   // [0.125, 1)
  m.maxc[c] = rpos(r, 128, 131);   // [2, 32)
  m.gamma[c] = rpos(r, 126, 128);  // [0.5, 4)
  if (r.next() % 4 == 0) m.osdr[c] = 0.0f;
  else m.osdr[c] = rpos(r, 120, 126);
  if (r.next() % 4 == 0) m.ohdr[c] = 0.0f;
  else m.ohdr[c] = rpos(r, 120, 126);
}

static FMeta gen_fmeta(Rng& r, bool single) {
  FMeta m;
  gen_fmeta_chan(r, m, 0);
  if (single) {
    copy_chan(m, 1, 0);
    copy_chan(m, 2, 0);
  } else {
    gen_fmeta_chan(r, m, 1);
    gen_fmeta_chan(r, m, 2);
  }
  m.capmin = rpos(r, 127, 127);  // [1, 2)
  m.capmax = rpos(r, 129, 131);  // [4, 32)
  m.usebase = (r.next() % 2 == 0);
  return m;
}

static uhdr_gainmap_metadata_ext_t to_ext(const FMeta& m) {
  uhdr_gainmap_metadata_ext_t e;
  for (int c = 0; c < 3; c++) {
    e.max_content_boost[c] = m.maxc[c];
    e.min_content_boost[c] = m.minc[c];
    e.gamma[c] = m.gamma[c];
    e.offset_sdr[c] = m.osdr[c];
    e.offset_hdr[c] = m.ohdr[c];
  }
  e.hdr_capacity_min = m.capmin;
  e.hdr_capacity_max = m.capmax;
  e.use_base_cg = m.usebase ? 1 : 0;
  return e;
}

static void print_fmeta(const FMeta& m) {
  for (int c = 0; c < 3; c++) pf(m.maxc[c]);
  for (int c = 0; c < 3; c++) pf(m.minc[c]);
  for (int c = 0; c < 3; c++) pf(m.gamma[c]);
  for (int c = 0; c < 3; c++) pf(m.osdr[c]);
  for (int c = 0; c < 3; c++) pf(m.ohdr[c]);
  pf(m.capmax);
  pf(m.capmin);
  pb(m.usebase);
}

static FMeta from_ext(const uhdr_gainmap_metadata_ext_t& e) {
  FMeta m;
  for (int c = 0; c < 3; c++) {
    m.maxc[c] = e.max_content_boost[c];
    m.minc[c] = e.min_content_boost[c];
    m.gamma[c] = e.gamma[c];
    m.osdr[c] = e.offset_sdr[c];
    m.ohdr[c] = e.offset_hdr[c];
  }
  m.capmin = e.hdr_capacity_min;
  m.capmax = e.hdr_capacity_max;
  m.usebase = e.use_base_cg != 0;
  return m;
}

// ---- Fraction metadata helpers -------------------------------------------
static void gen_frac_chan(Rng& r, uhdr_gainmap_metadata_frac& m, int c) {
  m.gainMapMinN[c] = -(int32_t)(r.next() % 51);
  m.gainMapMinD[c] = 1 + r.next() % 1000;
  m.gainMapMaxN[c] = (int32_t)(r.next() % 65);
  m.gainMapMaxD[c] = 1 + r.next() % 1000;
  m.gainMapGammaN[c] = 1 + r.next() % 2000;
  m.gainMapGammaD[c] = 1 + r.next() % 1000;
  m.baseOffsetN[c] = (int32_t)(r.next() % 1001);
  m.baseOffsetD[c] = 1 + r.next() % 1000;
  m.alternateOffsetN[c] = (int32_t)(r.next() % 1001);
  m.alternateOffsetD[c] = 1 + r.next() % 1000;
}
static void copy_frac_chan(uhdr_gainmap_metadata_frac& m, int dst, int src) {
  m.gainMapMinN[dst] = m.gainMapMinN[src];
  m.gainMapMinD[dst] = m.gainMapMinD[src];
  m.gainMapMaxN[dst] = m.gainMapMaxN[src];
  m.gainMapMaxD[dst] = m.gainMapMaxD[src];
  m.gainMapGammaN[dst] = m.gainMapGammaN[src];
  m.gainMapGammaD[dst] = m.gainMapGammaD[src];
  m.baseOffsetN[dst] = m.baseOffsetN[src];
  m.baseOffsetD[dst] = m.baseOffsetD[src];
  m.alternateOffsetN[dst] = m.alternateOffsetN[src];
  m.alternateOffsetD[dst] = m.alternateOffsetD[src];
}
static uhdr_gainmap_metadata_frac gen_frac(Rng& r, bool single, bool backward) {
  uhdr_gainmap_metadata_frac m;
  gen_frac_chan(r, m, 0);
  if (single) {
    copy_frac_chan(m, 1, 0);
    copy_frac_chan(m, 2, 0);
  } else {
    gen_frac_chan(r, m, 1);
    gen_frac_chan(r, m, 2);
  }
  m.baseHdrHeadroomN = r.next() % 51;
  m.baseHdrHeadroomD = 1 + r.next() % 1000;
  m.alternateHdrHeadroomN = m.baseHdrHeadroomN + 1 + r.next() % 51;
  m.alternateHdrHeadroomD = m.baseHdrHeadroomD;
  m.backwardDirection = backward;
  m.useBaseColorSpace = (r.next() % 2 == 0);
  return m;
}

static void print_frac(const uhdr_gainmap_metadata_frac& m) {
  for (int c = 0; c < 3; c++) {
    pi(m.gainMapMinN[c]); pu(m.gainMapMinD[c]);
    pi(m.gainMapMaxN[c]); pu(m.gainMapMaxD[c]);
    pu(m.gainMapGammaN[c]); pu(m.gainMapGammaD[c]);
    pi(m.baseOffsetN[c]); pu(m.baseOffsetD[c]);
    pi(m.alternateOffsetN[c]); pu(m.alternateOffsetD[c]);
  }
  pu(m.baseHdrHeadroomN); pu(m.baseHdrHeadroomD);
  pu(m.alternateHdrHeadroomN); pu(m.alternateHdrHeadroomD);
  pb(m.backwardDirection); pb(m.useBaseColorSpace);
}

static void write_u16be(std::vector<uint8_t>& v, uint16_t x) {
  v.push_back((uint8_t)(x >> 8));
  v.push_back((uint8_t)(x & 0xff));
}
static void write_u32be(std::vector<uint8_t>& v, uint32_t x) {
  v.push_back((uint8_t)((x >> 24) & 0xff));
  v.push_back((uint8_t)((x >> 16) & 0xff));
  v.push_back((uint8_t)((x >> 8) & 0xff));
  v.push_back((uint8_t)(x & 0xff));
}
static void write_s32be(std::vector<uint8_t>& v, int32_t x) {
  write_u32be(v, (uint32_t)x);
}
static void write_chan_a(std::vector<uint8_t>& v, const uhdr_gainmap_metadata_frac& m, int c) {
  write_s32be(v, m.gainMapMinN[c]); write_u32be(v, m.gainMapMinD[c]);
  write_s32be(v, m.gainMapMaxN[c]); write_u32be(v, m.gainMapMaxD[c]);
  write_u32be(v, m.gainMapGammaN[c]); write_u32be(v, m.gainMapGammaD[c]);
  write_s32be(v, m.baseOffsetN[c]); write_u32be(v, m.baseOffsetD[c]);
  write_s32be(v, m.alternateOffsetN[c]); write_u32be(v, m.alternateOffsetD[c]);
}
static std::vector<uint8_t> layout_a_bytes(const uhdr_gainmap_metadata_frac& m) {
  std::vector<uint8_t> v;
  uint8_t flags = 0;
  bool multi = !m.allChannelsIdentical();
  if (multi) flags |= 128;
  if (m.useBaseColorSpace) flags |= 64;
  if (m.backwardDirection) flags |= 4;
  write_u16be(v, 0);
  write_u16be(v, 0);
  v.push_back(flags);
  write_u32be(v, m.baseHdrHeadroomN);
  write_u32be(v, m.baseHdrHeadroomD);
  write_u32be(v, m.alternateHdrHeadroomN);
  write_u32be(v, m.alternateHdrHeadroomD);
  write_chan_a(v, m, 0);
  if (multi) {
    write_chan_a(v, m, 1);
    write_chan_a(v, m, 2);
  }
  return v;
}

static std::vector<uint8_t> gen_layout_b_bytes(Rng& r) {
  bool multi = (r.next() % 2 == 0);
  bool useb = (r.next() % 2 == 0);
  bool back = (r.next() % 4 == 0);
  uint32_t d = 1 + r.next() % 1000;
  uint32_t baseN = r.next() % 2001;
  uint32_t altN = baseN + 1 + r.next() % 2000;
  std::vector<uint8_t> v;
  write_u16be(v, 0);
  write_u16be(v, 0);
  uint8_t flags = 8;
  if (multi) flags |= 128;
  if (useb) flags |= 64;
  if (back) flags |= 4;
  v.push_back(flags);
  write_u32be(v, d);
  write_u32be(v, baseN);
  write_u32be(v, altN);
  int nchan = multi ? 3 : 1;
  for (int c = 0; c < nchan; c++) {
    int32_t minN = -(int32_t)(r.next() % 2001);
    int32_t maxN = (int32_t)(r.next() % 4001);
    uint32_t gammaN = 1 + r.next() % 2000;
    int32_t baseOffN = (int32_t)(r.next() % 1001);
    int32_t altOffN = (int32_t)(r.next() % 1001);
    write_s32be(v, minN);
    write_s32be(v, maxN);
    write_u32be(v, gammaN);
    write_s32be(v, baseOffN);
    write_s32be(v, altOffN);
  }
  return v;
}

// ---- Edge tables ----------------------------------------------------------
static const uint32_t kWordEdges[8] = {
    0x00000000u, 0x00000001u, 0x000000ffu, 0x0000ff00u,
    0x00ff0000u, 0xff000000u, 0xffffffffu, 0x80ff7f00u,
};
static const uint32_t kColorEdges[8][3] = {
    {0x00000000u, 0x00000000u, 0x00000000u},
    {0x3f800000u, 0x3f800000u, 0x3f800000u},
    {0x3f000000u, 0x3e800000u, 0x3f400000u},
    {0xbe800000u, 0x3f000000u, 0x3dcccccdU},
    {0x40000000u, 0xbf800000u, 0x3f000000u},
    {0x00000000u, 0x3f800000u, 0x00000000u},
    {0x3a83126fu, 0x3f7fbe77u, 0x3f000000u},
    {0x42c80000u, 0xc2c80000u, 0x3f800000u},
};
static const uint32_t kTransferEdges[8][3] = {
    {0x00000000u, 0x3a83126fu, 0x40000000u},
    {0x3b000000u, 0x3d170a3du, 0x3d2aaaabu},
    {0x3d555555u, 0x3e000000u, 0x3f000000u},
    {0x3f800000u, 0x3f800000u, 0x3f800000u},
    {0x3eaaaaabu, 0x3f400000u, 0x40000000u},
    {0x3c000000u, 0x3e800000u, 0x3fc00000u},
    {0x3d800000u, 0x3f000000u, 0x3e100000u},
    {0x00000000u, 0x00000000u, 0x00000000u},
};
static const uint32_t kHalfEdges[16] = {
    0x0000u, 0x8000u, 0x0001u, 0x03ffu, 0x0400u, 0x3c00u, 0xbc00u, 0x4000u,
    0x3555u, 0x7bffu, 0x7b80u, 0x7c00u, 0xfc00u, 0x7e00u, 0xfe00u, 0x000fu,
};
static const uint32_t kFloatEdges[16] = {
    0x00000000u, 0x80000000u, 0x3f800000u, 0xbf800000u, 0x3f000000u,
    0xbf000000u, 0x40000000u, 0xc0000000u, 0x00800000u, 0x00000001u,
    0x477fe000u, 0x477ff000u, 0x7f800000u, 0xff800000u, 0x7fc00000u,
    0x3f400000u,
};

int main() {
  // ---------------- 1. RGBA8888 pixel word unpack --------------------------
  {
    Rng r(0xA001u);
    for (int k = 0; k < 160; k++) {
      uint32_t w = (k < 8) ? kWordEdges[k] : r.next();
      uint32_t word = w;
      uhdr_raw_image_t img;
      std::memset(&img, 0, sizeof(img));
      img.fmt = UHDR_IMG_FMT_32bppRGBA8888;
      img.w = 1;
      img.h = 1;
      img.planes[0] = &word;
      img.stride[0] = 1;
      Color c = getRgba8888Pixel(&img, 0, 0);
      start("RGBA8888COL", k);
      pcol(c);
      printf("\n");
    }
  }

  // ---------------- 2. sampleRgba8888 box sampler --------------------------
  {
    struct Cfg { int W, H, s; };
    const Cfg cfgs[5] = {{8, 8, 1}, {16, 16, 2}, {16, 16, 4}, {32, 16, 8}, {15, 9, 3}};
    int id = 0;
    for (int ci = 0; ci < 5; ci++) {
      int W = cfgs[ci].W, H = cfgs[ci].H, S = cfgs[ci].s;
      std::vector<uint8_t> bytes((size_t)W * H * 4);
      for (size_t i = 0; i < bytes.size(); i++)
        bytes[i] = (uint8_t)((i * 37 + 11 + ci * 17) % 256);
      uhdr_raw_image_t img;
      std::memset(&img, 0, sizeof(img));
      img.fmt = UHDR_IMG_FMT_32bppRGBA8888;
      img.w = W; img.h = H;
      img.planes[0] = bytes.data();
      img.stride[0] = W;
      for (int by = 0; by < H / S; by++) {
        for (int bx = 0; bx < W / S; bx++) {
          Color c = sampleRgba8888(&img, S, bx, by);
          start("SAMPLE", id);
          pcol(c);
          printf("\n");
          id++;
        }
      }
    }
    // 512x512, s=8, 32 pseudo-random block coordinates.
    {
      int W = 512, H = 512, S = 8;
      std::vector<uint8_t> bytes((size_t)W * H * 4);
      for (size_t i = 0; i < bytes.size(); i++)
        bytes[i] = (uint8_t)((i * 37 + 11 + 5 * 17) % 256);
      uhdr_raw_image_t img;
      std::memset(&img, 0, sizeof(img));
      img.fmt = UHDR_IMG_FMT_32bppRGBA8888;
      img.w = W; img.h = H;
      img.planes[0] = bytes.data();
      img.stride[0] = W;
      Rng r(0xA003u);
      for (int k = 0; k < 32; k++) {
        int bx = r.next() % (W / S);
        int by = r.next() % (H / S);
        Color c = sampleRgba8888(&img, S, bx, by);
        start("SAMPLE", id);
        pcol(c);
        printf("\n");
        id++;
      }
    }
  }

  // ---------------- 3. Colour luminance / RGB-YUV / gamut matrices ---------
  {
    Rng r(0xA004u);
    for (int k = 0; k < 144; k++) {
      Color e;
      if (k < 8) e = col3(bf(kColorEdges[k][0]), bf(kColorEdges[k][1]), bf(kColorEdges[k][2]));
      else e = rcolor(r);
      start("COLOR", k);
      pf(srgbLuminance(e));
      pf(p3Luminance(e));
      pf(bt2100Luminance(e));
      pcol(srgbRgbToYuv(e));
      pcol(srgbYuvToRgb(e));
      pcol(p3RgbToYuv(e));
      pcol(p3YuvToRgb(e));
      pcol(bt2100RgbToYuv(e));
      pcol(bt2100YuvToRgb(e));
      pcol(bt709ToP3(e));
      pcol(bt709ToBt2100(e));
      pcol(p3ToBt709(e));
      pcol(p3ToBt2100(e));
      pcol(bt2100ToBt709(e));
      pcol(bt2100ToP3(e));
      pcol(yuvColorGamutConversion(e, kYuvBt709ToBt601));
      pcol(yuvColorGamutConversion(e, kYuvBt709ToBt2100));
      pcol(yuvColorGamutConversion(e, kYuvBt601ToBt709));
      pcol(yuvColorGamutConversion(e, kYuvBt601ToBt2100));
      pcol(yuvColorGamutConversion(e, kYuvBt2100ToBt709));
      pcol(yuvColorGamutConversion(e, kYuvBt2100ToBt601));
      printf("\n");
    }
  }

  // ---------------- 4. Transfer functions -----------------------------------
  {
    Rng r(0xA005u);
    for (int k = 0; k < 64; k++) {
      Color e;
      if (k < 8) e = col3(bf(kTransferEdges[k][0]), bf(kTransferEdges[k][1]), bf(kTransferEdges[k][2]));
      else {
        float rr = rpos(r, 122, 128);
        float gg = rpos(r, 122, 128);
        float bb = rpos(r, 122, 128);
        e = col3(rr, gg, bb);
      }
      start("TRANSFER", k);
      pcol(srgbInvOetf(e));
      pcol(srgbOetf(e));
      pcol(hlgOetf(e));
      pcol(hlgInvOetf(e));
      pcol(pqOetf(e));
      pcol(pqInvOetf(e));
      pcol(hlgOotfApprox(e, srgbLuminance));
      pcol(hlgInverseOotfApprox(e));
      printf("\n");
    }
  }

  // ---------------- 5. computeGain ------------------------------------------
  {
    Rng r(0xA006u);
    const float kOff = 1.0f / 64.0f;
    for (int k = 0; k < 140; k++) {
      float sdr, hdr, osdr, ohdr;
      if (k == 0) { sdr = 0.0f; hdr = 0.0f; osdr = kOff; ohdr = kOff; }
      else if (k == 1) { sdr = 0.0f; hdr = 1.0f; osdr = kOff; ohdr = kOff; }
      else if (k == 2) { sdr = 1.0f; hdr = 0.0f; osdr = kOff; ohdr = kOff; }
      else if (k == 3) { sdr = kOff; hdr = 1.0f; osdr = 0.0f; ohdr = 0.0f; }
      else if (k == 4) { sdr = 0.007f; hdr = 0.5f; osdr = kOff; ohdr = kOff; }
      else if (k == 5) { sdr = 0.5f; hdr = 4.0f; osdr = 0.0f; ohdr = 0.0f; }
      else if (k == 6) { sdr = 1.0f; hdr = 1.0f; osdr = kOff; ohdr = kOff; }
      else if (k == 7) { sdr = 0.001f; hdr = 10.0f; osdr = kOff; ohdr = kOff; }
      else {
        sdr = rpos(r, 113, 129);
        hdr = rpos(r, 113, 131);
        osdr = rpos(r, 118, 126);
        ohdr = rpos(r, 118, 126);
      }
      float out = computeGain(sdr, hdr, osdr, ohdr);
      start("COMPUTEGAIN", k);
      pf(out);
      printf("\n");
    }
  }

  // ---------------- 6. affineMapGain ---------------------------------------
  {
    Rng r(0xA007u);
    for (int k = 0; k < 140; k++) {
      int32_t gl, mn, mx, ga;
      if (k == 0) { gl = 0; mn = 0; mx = 0; ga = 1; }
      else if (k == 1) { gl = 1; mn = 1; mx = 2; ga = 1; }
      else if (k == 2) { gl = 0; mn = 1; mx = 2; ga = 1; }
      else if (k == 3) { gl = 2; mn = 1; mx = 2; ga = 1; }
      else if (k == 4) { gl = 1; mn = 0; mx = 4; ga = 2; }
      else if (k == 5) { gl = 700; mn = 512; mx = 900; ga = 3; }
      else if (k == 6) { gl = -100; mn = -200; mx = 200; ga = 1; }
      else if (k == 7) { gl = 50; mn = 0; mx = 100; ga = 1; }
      uint8_t out;
      if (k < 8) {
        float g = (float)gl / 256.0f, minb = (float)mn / 256.0f,
              maxb = (float)mx / 256.0f, gam = (float)ga;
        out = affineMapGain(g, minb, maxb, gam);
      } else {
        float a = rsgn(r, 124, 128);
        float b = rsgn(r, 124, 128);
        float c = rsgn(r, 124, 128);
        float mnf, mxf;
        if (k % 7 == 0) { mnf = b; mxf = c; }
        else if (b < c) { mnf = b; mxf = c; }
        else { mnf = c; mxf = b; }
        float gam = (k % 5 == 0) ? 1.0f : rpos(r, 126, 128);
        out = affineMapGain(a, mnf, mxf, gam);
      }
      start("AFFINE", k);
      pu((uint32_t)out);
      printf("\n");
    }
  }

  // ---------------- 7. encodeGain -------------------------------------------
  {
    Rng r(0xA008u);
    for (int k = 0; k < 140; k++) {
      bool single = (r.next() % 3 == 0);
      FMeta fm = gen_fmeta(r, single);
      uhdr_gainmap_metadata_ext_t ext = to_ext(fm);
      uint32_t idx = r.next() % 3;
      float ys, yh;
      if (r.next() % 10 == 0) ys = 0.0f; else ys = rpos(r, 113, 129);
      if (r.next() % 10 == 0) yh = 0.0f; else yh = rpos(r, 113, 131);
      uint8_t out = encodeGain(ys, yh, &ext, (int)idx);
      start("ENCODEGAIN", k);
      pu((uint32_t)out);
      printf("\n");
    }
  }

  // ---------------- 8. applyGain scalar -------------------------------------
  {
    Rng r(0xA009u);
    for (int k = 0; k < 140; k++) {
      bool single = (r.next() % 3 == 0);
      FMeta fm = gen_fmeta(r, single);
      uhdr_gainmap_metadata_ext_t ext = to_ext(fm);
      Color e;
      float g, weight;
      if (k < 8) {
        static const float ev[8][3] = {
            {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.25f, 0.5f, 0.75f},
            {0.0625f, 0.125f, 0.5f}, {1.5f, 0.25f, 2.0f}, {0.5f, 0.5f, 0.5f},
            {0.75f, 1.0f, 0.125f}, {0.1f, 0.2f, 0.3f}};
        static const float gv[8] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f, 0.5f, 0.25f, 1.0f};
        static const float wv[8] = {1.0f, 0.5f, 0.0f, 0.25f, 1.0f, 1.5f, 0.75f, 1.0f};
        e = col3(ev[k][0], ev[k][1], ev[k][2]);
        g = gv[k];
        weight = wv[k];
      } else {
        e = rcolor(r);
        g = rpos(r, 124, 127);
        weight = (k % 9 == 0) ? 1.0f : rpos(r, 126, 127);
      }
      Color a = applyGain(e, g, &ext);
      Color b = applyGain(e, g, &ext, weight);
      start("APPLYSCALAR", k);
      pcol(a);
      pcol(b);
      printf("\n");
    }
  }

  // ---------------- 9. applyGain per-channel --------------------------------
  {
    Rng r(0xA00Au);
    for (int k = 0; k < 140; k++) {
      bool single = (r.next() % 3 == 0);
      FMeta fm = gen_fmeta(r, single);
      uhdr_gainmap_metadata_ext_t ext = to_ext(fm);
      Color e;
      Color gc;
      float weight;
      if (k < 8) {
        static const float ev[8][3] = {
            {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.25f, 0.5f, 0.75f},
            {0.0625f, 0.125f, 0.5f}, {1.5f, 0.25f, 2.0f}, {0.5f, 0.5f, 0.5f},
            {0.75f, 1.0f, 0.125f}, {0.1f, 0.2f, 0.3f}};
        static const float gv[8][3] = {
            {0.0f, 0.0f, 0.0f}, {1.0f, 0.25f, 0.5f}, {0.25f, 0.75f, 1.0f},
            {0.125f, 0.5f, 0.0625f}, {0.75f, 0.25f, 1.0f}, {0.5f, 0.5f, 0.5f},
            {0.25f, 1.0f, 0.0f}, {0.1f, 0.2f, 0.3f}};
        static const float wv[8] = {1.0f, 0.5f, 0.0f, 0.25f, 1.0f, 1.5f, 0.75f, 1.0f};
        e = col3(ev[k][0], ev[k][1], ev[k][2]);
        gc = col3(gv[k][0], gv[k][1], gv[k][2]);
        weight = wv[k];
      } else {
        e = rcolor(r);
        gc = rposcolor(r);
        weight = (k % 9 == 0) ? 1.0f : rpos(r, 126, 127);
      }
      Color a = applyGain(e, gc, &ext);
      Color b = applyGain(e, gc, &ext, weight);
      start("APPLYCOLOR", k);
      pcol(a);
      pcol(b);
      printf("\n");
    }
  }

  // ---------------- 10. GainLUT tables + lookups + applyGainLUT ------------
  {
    Rng r(0xA00Bu);
    int id = 0;
    for (int c = 0; c < 16; c++) {
      bool single = (c < 8);
      FMeta fm = gen_fmeta(r, single);
      uhdr_gainmap_metadata_ext_t ext = to_ext(fm);
      float weight = (c % 5 == 0) ? 1.0f : rpos(r, 126, 127);
      GainLUT lut(&ext, weight);
      for (int j = 0; j < 32; j++) {
        float g;
        if (j % 11 == 0) g = 1.0f;
        else if (j % 13 == 0) g = 0.0f;
        else g = rpos(r, 123, 128);
        Color e = rcolor(r);
        Color gc = rposcolor(r);
        float f0 = lut.getGainFactor(g, 0);
        float f1 = lut.getGainFactor(g, 1);
        float f2 = lut.getGainFactor(g, 2);
        Color as = applyGainLUT(e, g, lut, &ext);
        Color ac = applyGainLUT(e, gc, lut, &ext);
        start("GAINLUT", id);
        pf(f0); pf(f1); pf(f2);
        pcol(as); pcol(ac);
        printf("\n");
        id++;
      }
    }
  }

  // ---------------- 11. ShepardsIDW weight tables --------------------------
  {
    int id = 0;
    for (int scale = 1; scale <= 4; scale++) {
      ShepardsIDW idw(scale);
      for (int y = 0; y < scale; y++) {
        for (int x = 0; x < scale; x++) {
          size_t idx = ((size_t)y * scale + x) * 4;
          for (int t = 0; t < 4; t++) {
            const float* w = (t == 0) ? idw.mWeights
                            : (t == 1) ? idw.mWeightsNR
                            : (t == 2) ? idw.mWeightsNB
                                       : idw.mWeightsC;
            start("SHEPARD", id);
            for (int q = 0; q < 4; q++) pf(w[idx + q]);
            printf("\n");
            id++;
          }
        }
      }
    }
  }

  // ---------------- 12. sampleMap (float scale) vs Shepard sample ----------
  {
    Rng r(0xA00Du);
    int W = 8, H = 8;
    std::vector<uint8_t> bytes((size_t)W * H);
    for (size_t i = 0; i < bytes.size(); i++) bytes[i] = (uint8_t)((i * 37 + 11) % 256);
    uhdr_raw_image_t img;
    std::memset(&img, 0, sizeof(img));
    img.fmt = UHDR_IMG_FMT_8bppYCbCr400;
    img.w = W; img.h = H;
    img.planes[0] = bytes.data();
    img.stride[0] = W;
    for (int k = 0; k < 64; k++) {
      float scale;
      if (k == 0) scale = 1.0f;
      else if (k == 1) scale = 0.5f;
      else if (k == 2) scale = 2.0f;
      else scale = rpos(r, 125, 127);
      uint32_t x = r.next() % (uint32_t)(W * 4);
      uint32_t y = r.next() % (uint32_t)(H * 4);
      float out = sampleMap(&img, scale, x, y);
      start("SAMPLEMAP", k);
      pf(out);
      printf("\n");
    }
  }

  // ---------------- 13. half conversions -----------------------------------
  {
    Rng r(0xA00Eu);
    for (int k = 0; k < 160; k++) {
      uint16_t h = (k < 16) ? (uint16_t)kHalfEdges[k] : (uint16_t)(r.next() & 0xffffu);
      float out = halfToFloat(h);
      start("HALF_H2F", k);
      pf(out);
      printf("\n");
    }
  }
  {
    Rng r(0xA00Fu);
    for (int k = 0; k < 160; k++) {
      uint32_t bits = (k < 16) ? kFloatEdges[k] : r.next();
      uint16_t out = floatToHalf(bf(bits));
      start("HALF_F2H", k);
      pu((uint32_t)out);
      printf("\n");
    }
  }

  // ---------------- 14. float metadata -> fraction -------------------------
  {
    Rng r(0xA010u);
    for (int k = 0; k < 160; k++) {
      bool single = (r.next() % 3 == 0);
      FMeta fm = gen_fmeta(r, single);
      uhdr_gainmap_metadata_ext_t ext = to_ext(fm);
      uhdr_gainmap_metadata_frac frac;
      uhdr_error_info_t st = uhdr_gainmap_metadata_frac::gainmapMetadataFloatToFraction(&ext, &frac);
      start("F2F", k);
      if (st.error_code == UHDR_CODEC_OK) {
        pu(0);
        print_frac(frac);
      } else {
        pu(1);
      }
      printf("\n");
    }
  }

  // ---------------- 15. fraction metadata -> float -------------------------
  {
    Rng r(0xA011u);
    for (int k = 0; k < 160; k++) {
      bool single = (r.next() % 3 == 0);
      uhdr_gainmap_metadata_frac frac = gen_frac(r, single, false);
      uhdr_gainmap_metadata_ext_t ext;
      uhdr_error_info_t st = uhdr_gainmap_metadata_frac::gainmapMetadataFractionToFloat(&frac, &ext);
      start("FRAC2FLOAT", k);
      if (st.error_code == UHDR_CODEC_OK) {
        pu(0);
        FMeta fm = from_ext(ext);
        print_fmeta(fm);
      } else {
        pu(1);
      }
      printf("\n");
    }
  }

  // ---------------- 16. metadata encode (layout A) -------------------------
  {
    Rng r(0xA012u);
    for (int k = 0; k < 160; k++) {
      bool single = (r.next() % 3 == 0);
      uhdr_gainmap_metadata_frac frac = gen_frac(r, single, false);
      std::vector<uint8_t> bytes;
      uhdr_error_info_t st = uhdr_gainmap_metadata_frac::encodeGainmapMetadata(&frac, bytes);
      start("METAENC", k);
      if (st.error_code == UHDR_CODEC_OK) {
        pu(0);
        pu((uint32_t)bytes.size());
        for (size_t i = 0; i < bytes.size(); i++) pu((uint32_t)bytes[i]);
      } else {
        pu(1);
      }
      printf("\n");
    }
  }

  // ---------------- 17. metadata decode valid A/B --------------------------
  {
    Rng r(0xA013u);
    for (int k = 0; k < 96; k++) {
      std::vector<uint8_t> bytes;
      bool single = (r.next() % 3 == 0);
      if (k % 2 == 0) {
        bool back = (r.next() % 4 == 0);
        uhdr_gainmap_metadata_frac frac = gen_frac(r, single, back);
        bytes = layout_a_bytes(frac);
      } else {
        bytes = gen_layout_b_bytes(r);
      }
      uhdr_gainmap_metadata_frac out;
      uhdr_error_info_t st = uhdr_gainmap_metadata_frac::decodeGainmapMetadata(bytes, &out);
      start("METADEC", k);
      if (st.error_code == UHDR_CODEC_OK) {
        pu(0);
        print_frac(out);
      } else {
        pu(1);
      }
      printf("\n");
    }
  }

  // ---------------- 18. metadata decode malformed --------------------------
  {
    Rng r(0xA014u);
    for (int q = 0; q < 64; q++) {
      std::vector<uint8_t> bytes;
      bool single = (r.next() % 3 == 0);
      if (q % 2 == 0) {
        bool back = (r.next() % 4 == 0);
        uhdr_gainmap_metadata_frac frac = gen_frac(r, single, back);
        bytes = layout_a_bytes(frac);
      } else {
        bytes = gen_layout_b_bytes(r);
      }
      int cat = q % 8;
      bool is_b = (bytes.size() > 4) && ((bytes[4] & 8) != 0);
      if (cat == 0) {
        size_t newlen = (size_t)q % bytes.size();
        bytes.resize(newlen);
      } else if (cat == 1) {
        if (bytes.size() >= 2) { bytes[0] = 1; bytes[1] = 0; }
      } else if (cat == 2) {
        if (bytes.size() >= 5) bytes[4] |= 8;
      } else if (cat == 3) {
        if (bytes.size() >= 29) {
          if (is_b) { bytes[5] = bytes[6] = bytes[7] = bytes[8] = 0; }
          else { bytes[25] = bytes[26] = bytes[27] = bytes[28] = 0; }
        }
      } else if (cat == 4) {
        if (bytes.size() >= 21) {
          if (is_b) { bytes[5] = bytes[6] = bytes[7] = bytes[8] = 0; }
          else { bytes[17] = bytes[18] = bytes[19] = bytes[20] = 0; }
        }
      } else if (cat == 5) {
        size_t len = (size_t)(q * 3) % 200;
        bytes.assign(len, 0);
        for (size_t i = 0; i < len; i++) bytes[i] = (uint8_t)(r.next() & 0xff);
        if (len >= 2) { bytes[0] = 0; bytes[1] = 0; }
      } else if (cat == 6) {
        if (bytes.size() >= 5) bytes[4] ^= 8;
      } else {
        if (bytes.size() >= 5) bytes[4] ^= 128;
      }
      uhdr_gainmap_metadata_frac out;
      uhdr_error_info_t st = uhdr_gainmap_metadata_frac::decodeGainmapMetadata(bytes, &out);
      start("METADEC_BAD", q);
      if (st.error_code == UHDR_CODEC_OK) {
        pu(0);
        print_frac(out);
      } else {
        pu(1);
      }
      printf("\n");
    }
  }

  // ---------------- 19. fraction validity vs C++ conversion status ---------
  {
    Rng r(0xA015u);
    for (int k = 0; k < 192; k++) {
      bool single = (r.next() % 3 == 0);
      bool back = (r.next() % 4 == 0);
      uhdr_gainmap_metadata_frac frac = gen_frac(r, single, back);
      int cat = k % 8;
      if (cat == 1) frac.gainMapGammaN[0] = 0;
      else if (cat == 2) frac.baseOffsetN[0] = -1;
      else if (cat == 3) frac.gainMapMinD[0] = 0;
      else if (cat == 4) frac.alternateHdrHeadroomN = frac.baseHdrHeadroomN;
      else if (cat == 5) frac.backwardDirection = true;
      else if (cat == 6) { frac.gainMapMinN[0] = 1000; frac.gainMapMaxN[0] = 0; }
      else if (cat == 7) frac.gainMapGammaD[1] = 0;
      uhdr_gainmap_metadata_ext_t ext;
      uhdr_error_info_t st = uhdr_gainmap_metadata_frac::gainmapMetadataFractionToFloat(&frac, &ext);
      start("FRACVALID", k);
      pu(st.error_code == UHDR_CODEC_OK ? 0 : 1);
      printf("\n");
    }
  }

  return 0;
}
