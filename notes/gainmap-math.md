# libultrahdr 颜色与 Gain Map 管线数学规格笔记

来源：`~/projects/libultrahdr`（survey 记录为 `e9d95e2`），不修改原仓库。  
目标：把 C++ 实现中的颜色变换、像素量化、gain map 生成/应用、tone mapping、metadata 有理数编码写成可形式化的数学规格；每条公式给出 `file:line`。

约定：

- `Color` 是 union：`r,g,b` 与 `y,u,v` 共用同一组 3 个 `float`（`lib/include/ultrahdr/gainmapmath.h:53-66`）。
- 默认公式按实数解释；实现使用 IEEE-754 binary32 的 C++ `float`，并且有 LUT / NEON 定点近似，见第 6 节。
- `CLIP3(x,min,max) = (x < min ? min : (x > max ? max : x))`（`lib/include/ultrahdr/gainmapmath.h:34`）。
- 所有 `uint8_t` / `uint16_t` / `uint32_t` 转换按 C++ 截断（朝零取整），除显式 `round` / `+0.5` 的地方外不四舍五入。

---

## 1. 常量、标量与公共辅助

### 1.1 显示与量化常量

| 常量 | 值 | 来源 |
|---|---|---|
| `kSdrWhiteNits` | `203.0f` | `lib/include/ultrahdr/gainmapmath.h:44` |
| `kHlgMaxNits` | `1000.0f` | `lib/include/ultrahdr/gainmapmath.h:46` |
| `kPqMaxNits` | `10000.0f` | `lib/include/ultrahdr/gainmapmath.h:48` |
| `kHdrOffset`, `kSdrOffset` | 均为 `1.0f/64.0f` | `lib/include/ultrahdr/gainmapmath.h:563-564` |
| `kMaxPixelFloat` | `1.0f` | `lib/include/ultrahdr/gainmapmath.h:573` |
| `kMaxPixelFloatHdrLinear` | `10000.0f/203.0f` | `lib/include/ultrahdr/gainmapmath.h:584` |
| `kOotfGamma` | `1.2f` | `lib/src/gainmapmath.cpp:298` |
| sRGB inverse-OETF LUT | precision 10，`N=1024` | `lib/include/ultrahdr/gainmapmath.h:286-287` |
| HLG OETF LUT | precision 16，`N=65536` | `lib/include/ultrahdr/gainmapmath.h:317-318` |
| HLG inverse-OETF LUT | precision 12，`N=4096` | `lib/include/ultrahdr/gainmapmath.h:326-327` |
| PQ OETF LUT | precision 16，`N=65536` | `lib/include/ultrahdr/gainmapmath.h:344-345` |
| PQ inverse-OETF LUT | precision 12，`N=4096` | `lib/include/ultrahdr/gainmapmath.h:353-354` |
| gain-factor LUT | precision 10，`N=1024` | `lib/include/ultrahdr/gainmapmath.h:461-462` |

显示峰值的 transfer 选择：`getReferenceDisplayPeakLuminanceInNits`（`lib/src/gainmapmath.cpp:21-35`）：

```
UNSPECIFIED -> -1
LINEAR      -> 10000
HLG         -> 1000
PQ          -> 10000
SRGB        -> 203
```

注意：生成 gain map 时 HDR 采样转 nits 的因子不是上面的 `LINEAR -> 10000`，而是
`hdrSampleToNitsFactor = (ct == LINEAR ? kSdrWhiteNits : hdr_white_nits)`（`lib/src/jpegr.cpp:853-854`、`lib/src/jpegr.cpp:967-968`），即 LINEAR 原始像素以 SDR 白为 1，乘 203；HLG/PQ 归一化到 [0,1]，乘各自峰值 1000/10000。

### 1.2 钳位与 sanitize

- `clipNegatives(x) = x < 0 ? 0 : x`，对 Color 逐通道（`lib/include/ultrahdr/gainmapmath.h:566-570`）。
- `clampPixelFloat(x) = clamp(x, 0, 1)`（`lib/include/ultrahdr/gainmapmath.h:575-581`）。
- `clampPixelFloatLinear(x) = clamp(x, 0, 10000/203)`（`lib/include/ultrahdr/gainmapmath.h:586-592`）。
- `sanitizePixel` 对每通道：有限值用 `clampPixelFloatLinear`；`+inf` 用 `10000/203`；`-inf` 和 `NaN` 用 `0`（`lib/include/ultrahdr/gainmapmath.h:594-607`）。

### 1.3 metadata 结构与合法谓词

`uhdr_gainmap_metadata_ext_t` 继承 `uhdr_gainmap_metadata`，字段：
`max_content_boost[3]`, `min_content_boost[3]`, `gamma[3]`, `offset_sdr[3]`, `offset_hdr[3]`,
`hdr_capacity_min`, `hdr_capacity_max`, `use_base_cg`（`ultrahdr_api.h:266-283`、`lib/include/ultrahdr/ultrahdrcommon.h:227-257`）。

`are_all_channels_identical()` 对三个通道逐项做精确 float `==`：
`max_content_boost`、`min_content_boost`、`gamma`、`offset_sdr`、`offset_hdr` 各自 `[0]==[1]==[2]`（`lib/include/ultrahdr/ultrahdrcommon.h:246-254`）。

`uhdr_validate_gainmap_metadata_descriptor` 的合法条件（`lib/src/ultrahdr_api.cpp:533-605`）：
对所有 `c∈{0,1,2}`：
```
min_content_boost[c], max_content_boost[c], gamma[c],
offset_sdr[c], offset_hdr[c], hdr_capacity_min, hdr_capacity_max 均为有限值
min_content_boost[c] > 0
max_content_boost[c] >= min_content_boost[c]
gamma[c] > 0
offset_sdr[c] >= 0
offset_hdr[c] >= 0
hdr_capacity_max > hdr_capacity_min
hdr_capacity_min >= 1
```
（实现中 `min<=0` 分支直接 return，其他错误只写 status 并继续循环；规格上按上述谓词处理。）

默认参数：`kMapDimensionScaleFactorDefault=1`, `kMapDimensionScaleFactorAndroidDefault=4`,
`kMapDimensionScaleFactorMax=128`, `kGainMapGammaDefault=1.0f`（`lib/include/ultrahdr/ultrahdrcommon.h:452-454,472`）。

---

## 2. 颜色数学

### 2.1 整数/半浮点像素访问

#### 2.1.1 Half <-> Float

- `floatToHalf(float f)` 的位操作实现（`lib/include/ultrahdr/gainmapmath.h:160-173`）：
  `b = bits(f) + 0x00001000`（uint32 加法，带舍入位），`e=(b&0x7F800000)>>23`，`m=b&0x007FFFFF`，返回
  ```
  ((b & 0x80000000) >> 16)
  | (e > 112) * (((e-112)<<10) & 0x7C00 | (m >> 13))
  | ((e < 113) & (e > 101)) * ((((0x007FF000 + m) >> (125 - e)) + 1) >> 1)
  | (e > 143) * 0x7FFF
  ```
  （具体 C++ 优先级按源码；函数带 `UHDR_NO_SANITIZE_UNDEFINED`，注释说明左移存在 UBSAN 问题，见同文件 154-173。）
- `halfToFloat` 非 Android 路径是 Skia/Fabien Giesen 的位算法（`lib/include/ultrahdr/gainmapmath.h:187-216`）：
  - `exp==0`：`o.mUInt = (126<<23) + mantissa; o.mFloat -= (float)(126<<23)`。
  - `exp==0x1f`：指数置 `255<<23`（Inf/NaN）。
  - 否则指数字段置 `(127-15+exp)<<23`，尾数置 `mantissa<<13`，最后或上符号位 `sign<<31`。
  - Android 路径使用 `__fp16` 直接转换（`lib/include/ultrahdr/gainmapmath.h:177-182`）。
- 用途：线性输出格式 `RGBAHalfFloat` 时逐通道 `floatToHalf`，alpha 固定 `floatToHalf(1.0f)`（`lib/src/gainmapmath.cpp:1375-1378`）。

#### 2.1.2 Luma / luminance 与 RGB<->YUV

**sRGB / BT.709**（`lib/src/gainmapmath.cpp:92-118`）：
```
kSrgbR=0.212639, kSrgbG=0.715169, kSrgbB=0.072192
L_srgb(r,g,b) = kSrgbR*r + kSrgbG*g + kSrgbB*b
kSrgbCb = 2*(1-kSrgbB),  kSrgbCr = 2*(1-kSrgbR)
rgbToYuv: Y = L_srgb(r,g,b)
          U = (b - Y) / kSrgbCb
          V = (r - Y) / kSrgbCr
kSrgbGCb = kSrgbB*kSrgbCb/kSrgbG
kSrgbGCr = kSrgbR*kSrgbCr/kSrgbG
yuvToRgb: r = clampPixelFloat(Y + kSrgbCr*V)
          g = clampPixelFloat(Y - kSrgbGCb*U - kSrgbGCr*V)
          b = clampPixelFloat(Y + kSrgbCb*U)
```

**Display P3**（`lib/src/gainmapmath.cpp:166-194`）：
```
kP3R=0.2289746, kP3G=0.6917385, kP3B=0.0792869
p3Luminance = 0.2289746*r + 0.6917385*g + 0.0792869*b
luma 系数（BT.601）：Y = 0.299*r + 0.587*g + 0.114*b
kP3Cb=1.772, kP3Cr=1.402
rgbToYuv: Y = 0.299*r + 0.587*g + 0.114*b
          U = (b - Y)/1.772
          V = (r - Y)/1.402
kP3GCb = 0.114*1.772/0.587
kP3GCr = 0.299*1.402/0.587
yuvToRgb: r = clampPixelFloat(Y + 1.402*V)
          g = clampPixelFloat(Y - kP3GCb*U - kP3GCr*V)
          b = clampPixelFloat(Y + 1.772*U)
```
注意 `p3Luminance` 用 SMPTE EG 432-1 系数，而 `p3RgbToYuv` 的 Y 用 BT.601 luma 系数（代码注释明确二者不同，`lib/src/gainmapmath.cpp:173-177`）。

**BT.2100**（`lib/src/gainmapmath.cpp:197-246`）：
```
kBt2100R=0.2627, kBt2100G=0.677998, kBt2100B=0.059302
bt2100Luminance = 0.2627*r + 0.677998*g + 0.059302*b
kBt2100Cb = 2*(1-kBt2100B), kBt2100Cr = 2*(1-kBt2100R)
rgbToYuv: Y = luminance(r,g,b)
          U = (b - Y)/kBt2100Cb
          V = (r - Y)/kBt2100Cr
kBt2100GCb = kBt2100B*kBt2100Cb/kBt2100G
kBt2100GCr = kBt2100R*kBt2100Cr/kBt2100G
yuvToRgb: r = clampPixelFloat(Y + kBt2100Cr*V)
          g = clampPixelFloat(Y - kBt2100GCb*U - kBt2100GCr*V)
          b = clampPixelFloat(Y + kBt2100Cb*U)
```

选择器（`lib/src/gainmapmath.cpp:1213-1239`）：
- `getLuminanceFn`: BT709→`srgbLuminance`，P3→`p3Luminance`，BT2100→`bt2100Luminance`，UNSPEC→nullptr。
- `getYuvToRgbFn`: BT709→`srgbYuvToRgb`，P3→`p3YuvToRgb`，BT2100→`bt2100YuvToRgb`，UNSPEC→nullptr。

#### 2.1.3 Transfer functions

**sRGB**（`lib/src/gainmapmath.cpp:120-163`）：
```
srgbInvOetf(e) = e/12.92                              if e <= 0.04045
               = ((e+0.055)/1.055)^2.4                otherwise
srgbOetf(e)    = 12.92*e                              if e <= 0.0031308
               = 1.055*e^(1/2.4) - 0.055              otherwise
```
逐通道调用。

**HLG**（`lib/src/gainmapmath.cpp:248-319`）：
```
kHlgA=0.17883277, kHlgB=0.28466892, kHlgC=0.55991073
hlgOetf(e) = sqrt(3*e)                                  if e <= 1/12
           = kHlgA*ln(12*e - kHlgB) + kHlgC             otherwise
hlgInvOetf(e_gamma) = e_gamma^2 / 3                      if e_gamma <= 0.5
                    = (exp((e_gamma-kHlgC)/kHlgA)+kHlgB)/12 otherwise
```
OOTF 家族：
```
Y = luminance(e)（按传入的 luminanceFn）
hlgOotf(e)              = e * Y^(kOotfGamma-1)        （kOotfGamma=1.2）
hlgOotfApprox(e)        = (r^1.2, g^1.2, b^1.2)       （逐通道）
hlgInverseOotf(e)       = e * Y^(1/kOotfGamma - 1)
hlgInverseOotfApprox(e) = (r^(1/1.2), g^(1/1.2), b^(1/1.2))
```
（`lib/src/gainmapmath.cpp:296-319`）。实际选择器对 HLG 使用 **`hlgOotfApprox`** 作为正向 OOTF（`lib/src/gainmapmath.cpp:1269-1283`）；apply gain map 的 HLG 输出使用 **`hlgInverseOotfApprox`**（`lib/src/jpegr.cpp:1968`）。`hlgOotf`/`hlgInverseOotf` 存在但不在这些主路径的选择器里。

**PQ**（`lib/src/gainmapmath.cpp:321-362`）：
```
kPqM1 = 2610/16384
kPqM2 = 2523/4096 * 128
kPqC1 = 3424/4096
kPqC2 = 2413/4096 * 32
kPqC3 = 2392/4096 * 32

pqOetf(e) = 0                                             if e <= 0
          = ((kPqC1 + kPqC2*e^kPqM1)/(1 + kPqC3*e^kPqM1))^kPqM2 otherwise

pqInvOetf(e_gamma):
  val = e_gamma^(1/kPqM2)
  return ((max(val - kPqC1, 0))/(kPqC2 - kPqC3*val))^(1/kPqM1)
```
（`lib/src/gainmapmath.cpp:326-346`）。

#### 2.1.4 LUT 的精确定义

`LookUpTable(numEntries, computeFunc)` 在构造时填表（`lib/include/ultrahdr/gainmapmath.h:357-369`）：
```
L[i] = computeFunc( (float)i / (float)(N-1) )     i=0..N-1
```
所有标量 LUT 查询采用同一索引公式（以 `srgbInvOetfLUT`, `hlgOetfLUT`, `hlgInvOetfLUT`, `pqOetfLUT`, `pqInvOetfLUT` 为例）：
```
idx(v) = CLIP3( int32_t(v * (N-1) + 0.5f), 0, N-1 )
LUT(v) = L[ idx(v) ]
```
（`lib/src/gainmapmath.cpp:133-149,261-269,284-294,333-341,352-362`）。

注意：`srgbInvOetfLUT(Color)` 的静态 LUT 用 `srgbInvOetfLUT(float)` 作为 `computeFunc`（`lib/src/gainmapmath.cpp:141-149`），而 `srgbInvOetfLUT(float)` 自身又查 `srgbInvOetf` 的 LUT；在外层索引 `i/(N-1)` 处，内层索引四舍五入回 `i`，因此数值上等于直接基于 `srgbInvOetf` 的表（浮点索引临界处需按实际 binary32 复核）。
其余 OETF/EOTF 的 Color/LUT 包装直接逐通道调用对应标量函数（`lib/src/gainmapmath.cpp:129-149,259-269,280-294,331-341,348-362`）。

`getInverseOetfFn`（`lib/src/gainmapmath.cpp:1241-1267`，编译期宏 `USE_*_LUT=1` 见 `lib/include/ultrahdr/gainmapmath.h:27-32`）：
```
UNSPECIFIED -> nullptr
LINEAR      -> identityConversion
HLG         -> hlgInvOetfLUT
PQ          -> pqInvOetfLUT
SRGB        -> srgbInvOetfLUT
```
`getOotfFn`（`lib/src/gainmapmath.cpp:1269-1283`）：
```
UNSPECIFIED -> nullptr
LINEAR      -> identityOotf
HLG         -> hlgOotfApprox
PQ          -> identityOotf
SRGB        -> identityOotf
```

### 2.2 Gamut 矩阵与 YUV gamut 变换

RGB gamut 矩阵（row-major `std::array<float,9>`，`lib/src/gainmapmath.cpp:627-639`），`ConvertGamut(e,M)` 定义为
`(M0 r + M1 g + M2 b, M3 r + M4 g + M5 b, M6 r + M7 g + M8 b)`（`lib/src/gainmapmath.cpp:641-651`）：

```
BT709 -> P3:
  [0.822462, 0.177537, 0.000001,
   0.033194, 0.966807,-0.000001,
   0.017083, 0.072398, 0.910520]

BT709 -> BT2100:
  [0.627404, 0.329282, 0.043314,
   0.069097, 0.919541, 0.011362,
   0.016392, 0.088013, 0.895595]

P3 -> BT709:
  [1.224940,-0.224940, 0.000000,
  -0.042057, 1.042057, 0.000000,
  -0.019638,-0.078636, 1.098274]

P3 -> BT2100:
  [0.753833, 0.198597, 0.047570,
   0.045744, 0.941777, 0.012479,
  -0.001210, 0.017601, 0.983608]

BT2100 -> BT709:
  [1.660491,-0.587641,-0.072850,
  -0.124551, 1.132900,-0.008349,
  -0.018151,-0.100579, 1.118730]

BT2100 -> P3:
  [1.343578,-0.282179,-0.061399,
  -0.065298, 1.075788,-0.010490,
   0.002822,-0.019598, 1.016777]
```
`getGamutConversionFn(dst,src)` 返回对应函数；同 gamut 返回 `identityConversion`；`UNSPECIFIED` 返回 `nullptr`（`lib/src/gainmapmath.cpp:1169-1211`）。

YUV 编码之间的转换矩阵（同样 row-major，作用于 `(Y,U,V)`，`lib/src/gainmapmath.cpp:658-708`）：
```
YBt709 -> YBt601:
  [1.0,  0.101579, 0.196076,
   0.0,  0.989854,-0.110653,
   0.0, -0.072453, 0.983398]

YBt709 -> YBt2100:
  [1.0, -0.016969, 0.096312,
   0.0,  0.995306,-0.051192,
   0.0,  0.011507, 1.002637]

YBt601 -> YBt709:
  [1.0, -0.118188,-0.212685,
   0.0,  1.018640, 0.114618,
   0.0,  0.075049, 1.025327]

YBt601 -> YBt2100:
  [1.0, -0.128245,-0.115879,
   0.0,  1.010016, 0.061592,
   0.0,  0.086969, 1.029350]

YBt2100 -> YBt709:
  [1.0,  0.018149,-0.095132,
   0.0,  1.004123, 0.051267,
   0.0, -0.011524, 0.996782]

YBt2100 -> YBt601:
  [1.0,  0.117887, 0.105521,
   0.0,  0.995211,-0.059549,
   0.0, -0.084085, 0.976518]
```
函数 `yuvColorGamutConversion(e,C)`：
```
Y' = C0*Y + C1*U + C2*V
U' = C3*Y + C4*U + C5*V
V' = C6*Y + C7*U + C8*V
```
（`lib/src/gainmapmath.cpp:700-708`）。P3 在 YUV 路径中按 BT.601 处理（代码注释 `lib/src/gainmapmath.cpp:653-656`）。

图像级变换：
- `transformYuv444`：对每像素 `yuv -> yuvColorGamutConversion ->` 写回
  `Y8 = uint8(CLIP3(Y'*255+0.5,0,255))`, `U8 = uint8(CLIP3(U'*255+128+0.5,0,255))`, `V8 = uint8(CLIP3(V'*255+128+0.5,0,255))`（`lib/src/gainmapmath.cpp:752-772`）。
- `transformYuv420`：对每个 2x2 块取 4 个 `getYuv420Pixel`（chroma 最近邻复制，见 2.1.2），分别做 gamut 转换后：
  `new_uv = (yuv1+yuv2+yuv3+yuv4)/4`；
  Y 逐个用 `CLIP3(Y'*255+0.5,0,255)` 写回，U/V 写 `CLIP3(new_uv.u*255+128+0.5,0,255)` / `...v...`（`lib/src/gainmapmath.cpp:710-750`）。

### 2.3 NEON 定点颜色核

`lib/src/dsp/arm/gainmapmath_neon.cpp` 以 `2^14` 缩放系数，注释声明可能相对标量浮点有 off-by-one（`lib/src/dsp/arm/gainmapmath_neon.cpp:24-25`）。

YUV gamut 系数（顺序 `{Y_U,Y_V,U_U,U_V,V_U,V_V,0,0}`，`lib/src/dsp/arm/gainmapmath_neon.cpp:36,43,50,57,64,71`）：
```
709->601 : {1664, 3213, 16218,-1813,-1187,16112,0,0}
709->2100: {-278, 1578, 16307, -839,  189,16427,0,0}
601->709 : {-1936,-3485,16689, 1878, 1230,16799,0,0}
601->2100: {-2101,-1899,16548, 1009, 1425,16865,0,0}
2100->709: { 297,-1559,16452,  840, -189,16331,0,0}
2100->601: {1931, 1729, 16306, -976,-1378,15999,0,0}
```
对每像素，先 `u' = u_byte - 128`, `v' = v_byte - 128`；计算
```
Y_out = y + qrshift14(Y_U*u' + Y_V*v')
U_out = 128 + qrshift14(U_U*u' + U_V*v')
V_out = 128 + qrshift14(V_U*u' + V_V*v')
```
其中 `qrshift14` 对应 intrinsics `vqrshrn_n_s32(acc,14)`（有符号饱和舍入右移窄化），最后 `vqmovun_s16` 饱和到 unsigned 8-bit（`lib/src/dsp/arm/gainmapmath_neon.cpp:73-112,151-160`）。choma 在 `transformYuv420_neon` 中先按 2x2 块取一个 chroma，再复制到 2 行；实现要求 `image->w % 16 == 0`（`lib/src/dsp/arm/gainmapmath_neon.cpp:114-168`）。`transformYuv444_neon` 同理逐像素（`lib/src/dsp/arm/gainmapmath_neon.cpp:171-228`）。

RGB -> YUV NEON 系数（`lib/src/dsp/arm/gainmapmath_neon.cpp:324-339`，注释 `lib/src/dsp/arm/gainmapmath_neon.cpp:320-338`）：
```
BT709  (R,G,B -> Y,U,V): {3484,11717,1183,1877,6315,8192,7441,751}
P3/601                  : {4899, 9617,1868,2765,5427,8192,6860,1332}
BT2100                  : {4304,11108, 972,2288,5904,8192,7533, 659}
```
布局从 `ConvertRgba8888ToYuv444_neon` 可见（`lib/src/dsp/arm/gainmapmath_neon.cpp:343-449`）：
- `c[0],c[1],c[2]` 为 Y 的 R,G,B 系数；
- `c[3]` 为 Cb 的 R 负系数，`c[4]` 为 Cb 的 G 负系数，`c[5]` 为 Cb 的 B 正系数；
- `c[6]` 为 Cr 的 G 负系数，`c[7]` 为 Cr 的 B 负系数；Cr 的 R 系数复用 `c[5]`=0.5。
累加 bias `B = (128 << 14) + 8191`，输出：
```
Y  = low8( vrshrn_u32( c0*R + c1*G + c2*B, 14 ) )   // vrshrn 自带 2^13 舍入
Cb = low8( vshrn_u32 ( B - c3*R - c4*G + c5*B , 14 ) )
Cr = low8( vshrn_u32 ( B + c5*R - c6*G - c7*B , 14 ) )
```
（`lib/src/dsp/arm/gainmapmath_neon.cpp:353-438`；`vrshrn` 对 Y 加 2^13 舍入，`vshrn` 对 chroma 截断，`vmovn` 取低 8 位）。`convertYuv_neon` 的组合映射为：709→P3 用 709→601，709→2100 用 709→2100，P3→709 用 601→709，P3→2100 用 601→2100，2100→709 用 2100→709，2100→P3 用 2100→601；其余返回错误（`lib/src/dsp/arm/gainmapmath_neon.cpp:230-312`）。

---

## 3. 像素读取、box 下采样与写出

### 3.1 读取为归一化 Color

- **8-bit planar YUV**：`getYuv4abPixel(image,x,y,hf,vf)` 使用
  `Y = y_byte/255`, `U = (u_byte-128)/255`, `V = (v_byte-128)/255`；
  chroma 下标 `x/hf + (y/vf)*stride`，即最近邻复制（`lib/src/gainmapmath.cpp:367-388`）。
  `getYuv444Pixel(hf=1,vf=1)`, `getYuv422Pixel(hf=2,vf=1)`, `getYuv420Pixel(hf=2,vf=2)`（`lib/src/gainmapmath.cpp:390-400`）。
- **400**：`Y=y_byte/255`, `U=V=0`（`lib/src/gainmapmath.cpp:402-409`）。
- **10-bit 444**（`getYuv444Pixel10bit`, uint16 每平面，`lib/src/gainmapmath.cpp:411-436`）：
  ```
  if range == FULL:  Y=y/1023, U=u/1023-0.5, V=v/1023-0.5
  else (LIMITED):    Y=(y-64)/876, U=(u-64)/896-0.5, V=(v-64)/896-0.5
  ```
- **P010**（`getP010Pixel`, `lib/src/gainmapmath.cpp:438-472`）：
  data 为 uint16 数组，`Y_raw = luma[...] >> 6`；chroma 存储为 interleaved UV pair，
  `logical_chroma_samples = 2*(w/2 + w%2)`；`available = min(logical_chroma_samples, chroma_stride)`;
  `max_chroma_x = (available>=2) ? ((available-2) & ~1) : 0`;
  `chroma_x = min(x & ~1, max_chroma_x)`;
  `pixel_u_idx=(y>>1)*chroma_stride + chroma_x`, `pixel_v_idx=pixel_u_idx+1`;
  若 `available>=2` 则 `U_raw=chroma[pixel_u_idx]>>6`, `V_raw=chroma[pixel_v_idx]>>6`，否则 `U_raw=V_raw=512`。
  随后与 10-bit 444 同样按 `image->range` 归一化：
  ```
  FULL:    Y=Y_raw/1023, U=U_raw/1023-0.5, V=V_raw/1023-0.5
  LIMITED: Y=(Y_raw-64)/876, U=(U_raw-64)/896-0.5, V=(V_raw-64)/896-0.5
  ```
- **RGB888**：`r,g,b = byte/255`（`lib/src/gainmapmath.cpp:474-483`）。
- **RGBA8888**：按 little-endian uint32，`R = bits[7:0]`, `G = bits[15:8]`, `B = bits[23:16]`，均 `/255`；alpha 不读取（`lib/src/gainmapmath.cpp:485-494`）。
- **RGBA1010102**：uint32，`R = bits[9:0]`, `G = bits[19:10]`, `B = bits[29:20]`，均 `/1023`；alpha 不读取（`lib/src/gainmapmath.cpp:496-505`）。
- **RGBAHalfFloat**：uint64，`R=halfToFloat(bits[15:0])`, `G=halfToFloat(bits[31:16])`, `B=halfToFloat(bits[47:32])`，然后 `sanitizePixel`（`lib/src/gainmapmath.cpp:507-516`）。

### 3.2 box 下采样 `samplePixels`

对 `map_scale_factor = s`：
```
samplePixels(image,s,x,y) = (1/s^2) * sum_{dy=0}^{s-1} sum_{dx=0}^{s-1}
                                   get_pixel(image, x*s+dx, y*s+dy)
```
逐通道求平均（`lib/src/gainmapmath.cpp:518-528`）。包装：
`sampleYuv444`/`sampleYuv422`/`sampleYuv420`/`sampleP010`/`sampleYuv44410bit`/`sampleRgba8888`/`sampleRgba1010102`/`sampleRgbaF16` 均调用该函数（`lib/src/gainmapmath.cpp:530-560`）。

生成 gain map 时 `map_width = image_width / mMapDimensionScaleFactor`（整数除法），`map_height = image_height / s`；若为 0 则自动缩小 s（`lib/src/jpegr.cpp:794-808`）。生成循环对每个 map 像素 `(x,y)` 调用 `sdr_sample_pixel_fn(sdr_intent, s, x, y)` / `hdr_sample_pixel_fn(hdr_intent, s, x, y)`（`lib/src/jpegr.cpp:856-883`、`lib/src/jpegr.cpp:974-1000`）。

### 3.3 写出量化

- `putRgba8888Pixel`: `pixel *= 255; pixel += 0.5; clip[pixel] to [0,255]; r0=int32(pixel.r),...`，存 `r0 | (g0<<8) | (b0<<16) | (255<<24)`（`lib/src/gainmapmath.cpp:562-576`）。
- `putRgb888Pixel`: 同样 `*255 +0.5` 后 clip 到 [0,255] 再 `uint8_t`，按 3 bytes 存（`lib/src/gainmapmath.cpp:578-590`）。
- `putYuv400Pixel`: `pixel*=255; pixel+=0.5; clip y to [0,255]` 存 Y（`lib/src/gainmapmath.cpp:592-601`）。
- `putYuv444Pixel`: `pixel*=255; pixel+=0.5; clip 各通道 [0,255]` 存 Y/U/V（`lib/src/gainmapmath.cpp:603-620`）。调用方需先把 chroma 的 +0.5 偏置加进 `pixel.u/v`（见 toneMap，`lib/src/jpegr.cpp:2518-2519`）。
- `colorToRgba1010102`: 每通道 `CLIP3(c*1023+0.5, 0,1023)` 后 `uint32`，pack `r | (g<<10) | (b<<20) | (0x3<<30)`（`lib/src/gainmapmath.cpp:1368-1373`）。
- `colorToRgbaF16`: 每通道 `floatToHalf`，pack R[15:0], G[31:16], B[47:32], alpha `floatToHalf(1.0)`[63:48]（`lib/src/gainmapmath.cpp:1375-1378`）。

`putPixelFn` 支持格式：YUV444、RGBA8888、YCbCr400、RGB888；其他返回 nullptr（`lib/src/gainmapmath.cpp:1313-1327`）。

### 3.4 RGB raw 输入转 YCbCr（`convert_raw_input_to_ycbcr`）

仅支持 full-range RGB 输入（代码注释，`lib/src/gainmapmath.cpp:1431-1433` 等）。按 `src->cg` 选择 `srgbRgbToYuv`（BT709）、`bt2100RgbToYuv`（BT2100）或 `p3RgbToYuv`（P3）（`lib/src/gainmapmath.cpp:1385-1396`）。

- **RGBA1010102 + 4:2:0 P010**（`lib/src/gainmapmath.cpp:1398-1463`）：
  每 2x2 块（边缘用 clamp 重复）取 4 像素，原始 10-bit 值先 `/1023` 再 `rgbToyuv`；
  对每像素 `Yq = CLIP3(Y*1023+0.5,0,1023)`，写 `uint16(Yq)<<6`；
  `Uavg=(U0+U1+U2+U3)/4`, `Vavg` 同理（注意此处是 u/v 在各自的 `rgbToyuv` 结果上平均），
  `Uq=CLIP3(Uavg*1023+512+0.5,0,1023)`, `Vq=...`，写 `uint16(Uq)<<6` / `uint16(Vq)<<6` 到 UV pair（`lib/src/gainmapmath.cpp:1436-1461`）。
- **RGBA1010102 4:4:4 30bpp**（`lib/src/gainmapmath.cpp:1464-1501`）：
  每像素 `/1023 -> rgbToyuv`；`Yq=CLIP3(Y*1023+0.5,0,1023)` 存 `uint16(Yq)`；
  `Uq=CLIP3(U*1023+512+0.5,0,1023)`，`Vq` 同理，直接按 uint16 存。
- **RGBA8888 / RGB888 + 4:2:0**（`lib/src/gainmapmath.cpp:1502-1549`）：
  每 2x2 块用 `getPixelClamped`（边缘复制）取 4 像素，`rgbToyuv`；
  `Yq=CLIP3(Y*255+0.5,0,255)`；U/V 先平均四个像素的 u/v，再
  `Uq=CLIP3(Uavg*255+128+0.5,0,255)`，V 同理，存 byte。
- **RGBA8888 / RGB888 4:4:4**（`lib/src/gainmapmath.cpp:1550-1577`）：
  每像素 `rgbToyuv`；`Yq=CLIP3(Y*255+0.5,0,255)`；
  `Uq=CLIP3(U*255+128+0.5,0,255)`, `Vq` 同理，存 byte。
- 输入已是 420 或 P010：直接按格式复制（`lib/src/gainmapmath.cpp:1578-1583`）。

---

## 4. Gain Map 元数据、有理数编码与采样

### 4.1 Float metadata 与 ISO 21496-1 分数字段

`uhdr_gainmap_metadata_frac` 字段（`lib/include/ultrahdr/gainmapmetadata.h:25-44`）：
每通道 `gainMapMinN/D`, `gainMapMaxN/D`, `gainMapGammaN/D`, `baseOffsetN/D`, `alternateOffsetN/D`；
全局 `baseHdrHeadroomN/D`, `alternateHdrHeadroomN/D`；
bool `backwardDirection`, `useBaseColorSpace`。

**分数 -> float**（`lib/src/gainmapmetadata.cpp:341-392`）：
先检查各 denominator 非 0，`backwardDirection` 必须 false；并检查每通道
`gainMapMaxN[c]/gainMapMaxD[c] >= gainMapMinN[c]/gainMapMinD[c]`（用 int64 交叉乘，`lib/src/gainmapmetadata.cpp:352-364`）。然后：
```
max_content_boost[c] = exp2(gainMapMaxN[c] / gainMapMaxD[c])
min_content_boost[c] = exp2(gainMapMinN[c] / gainMapMinD[c])
gamma[c]             = gainMapGammaN[c] / gainMapGammaD[c]
offset_sdr[c]        = baseOffsetN[c] / baseOffsetD[c]
offset_hdr[c]        = alternateOffsetN[c] / alternateOffsetD[c]
hdr_capacity_max     = exp2(alternateHdrHeadroomN / alternateHdrHeadroomD)
hdr_capacity_min     = exp2(baseHdrHeadroomN / baseHdrHeadroomD)
use_base_cg          = useBaseColorSpace
```
（`lib/src/gainmapmetadata.cpp:376-389`）。随后调用 metadata 合法性检查。

**float -> 分数**（`lib/src/gainmapmetadata.cpp:394-470`）：
`isSingleChannel = are_all_channels_identical()`，只转换 `i=0`（若单通道再复制到 1,2），否则 3 通道：
```
gainMapMaxN/D    = rational_signed( log2(max_content_boost[i]) )
gainMapMinN/D    = rational_signed( log2(min_content_boost[i]) )
gainMapGammaN/D  = rational_unsigned( gamma[i] )
baseOffsetN/D    = rational_signed( offset_sdr[i] )
alternateOffsetN/D = rational_signed( offset_hdr[i] )
```
全局：
```
baseHdrHeadroomN/D      = rational_unsigned( log2(hdr_capacity_min) )
alternateHdrHeadroomN/D = rational_unsigned( log2(hdr_capacity_max) )
```
（`lib/src/gainmapmetadata.cpp:430-467`）。`backwardDirection` 强制 false，`useBaseColorSpace = from->use_base_cg`（`lib/src/gainmapmetadata.cpp:405-406`）。

**分数化算法 `floatToUnsignedFractionImpl(v, maxNumerator)`**（`lib/src/gainmapmath.cpp:1749-1797`）：
```
if isnan(v) or v<0 or v>maxNumerator: fail
maxD = (v <= 1) ? UINT32_MAX : floor(maxNumerator / v)
denominator = 1; previousD = 0; currentV = v - floor(v); iter=0
while iter < 39:
  numeratorDouble = denominator * v
  if numeratorDouble > maxNumerator: fail
  numerator = round(numeratorDouble)
  if fabs(numeratorDouble - numerator) == 0: return true
  currentV = 1.0 / currentV
  newD = previousD + floor(currentV) * denominator
  if newD > maxD: return true
  previousD = denominator
  if newD > UINT32_MAX: fail
  denominator = (uint32_t)newD
  currentV -= floor(currentV)
  iter++
// reached max iterations:
numerator = round(denominator * v); return true
```
- `floatToUnsignedFraction(v)` 用 `maxNumerator=UINT32_MAX`（`lib/src/gainmapmath.cpp:1811-1813`）。
- `floatToSignedFraction(v)` 对 `fabs(v)` 用 `maxNumerator=INT32_MAX`，若 `v<0` 则分子取负（`lib/src/gainmapmath.cpp:1799-1809`）。

**二进制编码**（`lib/src/gainmapmetadata.cpp:114-193`）：
写 `min_version=0` (u16 BE), `writer_version=0` (u16 BE), `flags` (u8)：
bit7 `0x80` = multi-channel（`kIsMultiChannelMask`），bit6 `0x40` = use base color space（`kUseBaseColorSpaceMask`），其余不置位（common-denominator bit 固定 0，注释 `lib/src/gainmapmetadata.cpp:166-174`；mask 定义 `lib/include/ultrahdr/gainmapmetadata.h:20-21`）。
随后按字段写 u32/s32：`baseHdrHeadroomN/D`, `alternateHdrHeadroomN/D`，然后每通道
`gainMapMinN`(s32), `gainMapMinD`(u32), `gainMapMaxN`(s32), `gainMapMaxD`(u32),
`gainMapGammaN`(u32), `gainMapGammaD`(u32), `baseOffsetN`(s32), `baseOffsetD`(u32),
`alternateOffsetN`(s32), `alternateOffsetD`(u32)（`lib/src/gainmapmetadata.cpp:176-191`）。
解码支持 flags bit3（common denominator）路径：读取一个 common denominator 并覆盖所有 D（`lib/src/gainmapmetadata.cpp:234-264`）；解码后单通道补齐 1/2 通道（`lib/src/gainmapmetadata.cpp:307-319`）。

### 4.2 Gain map 像素采样

#### 4.2.1 当前 applyGainMap 主路径：双线性采样（`GainMapBilinearSampler`）

位于 `lib/src/jpegr.cpp:72-154`，构造时：
`scaleX = map->w / base_width`, `scaleY = map->h / base_height`；
`stride = map->fmt == 8bppYCbCr400 ? stride[Y] : stride[PACKED]`；
`channels = 1`（400）/ `4`（RGBA8888）/ `3`（其他 RGB888）；`read = byte/255.0f`。

对输出像素 `(x,y)`：
```
map_x = clamp( (x+0.5)*scaleX - 0.5, 0, map.w-1 )
x0 = min( (size_t)map_x, map.w-1 )       // 正数截断
x1 = min( x0+1, map.w-1 )
fx = map_x - x0

map_y = clamp( (y+0.5)*scaleY - 0.5, 0, map.h-1 )
y0 = min( (size_t)map_y, map.h-1 )
y1 = min( y0+1, map.h-1 )
fy = map_y - y0

read(pixel,c) = byte[ (channels==1 ? pixel : pixel*channels + c) ] / 255
top    = read(x0,y0,c)*(1-fx) + read(x1,y0,c)*fx
bottom = read(x0,y1,c)*(1-fx) + read(x1,y1,c)*fx
out_c  = top*(1-fy) + bottom*fy
```
若 `channels==1`，返回 `(out_0,out_0,out_0)`；否则返回 `(out_0,out_1,out_2)`（`lib/src/jpegr.cpp:99-123`）。`row(y)` 预计算 y0,y1,fy（`lib/src/jpegr.cpp:132-140`）。
当 gainmap 与 base 同尺寸时走 `direct(x,y)`：直接读 `(x,y)`，单通道复制成 RGB，无插值（`lib/src/jpegr.cpp:87-92`、`lib/src/jpegr.cpp:1869-1872,1931,1940`）。

#### 4.2.2 gainmapmath 中的 Shepard IDW 采样（独立工具/测试路径）

采样前置校验（`lib/src/gainmapmath.cpp:891-902`）：
```
isValidSampleMap(map, plane) =
    map != nullptr && map->w > 0 && map->h > 0 &&
    map->planes[plane] != nullptr && map->stride[plane] >= map->w
hasValidWeightTables(t, scale) =
    t.mWeights != nullptr && t.mWeightsNR != nullptr &&
    t.mWeightsNB != nullptr && t.mWeightsC != nullptr &&
    0 < t.mMapScaleFactor <= kMapDimensionScaleFactorMax &&
    (size_t)t.mMapScaleFactor == scale
pythDistance(dx, dy) = sqrt(dx*dx + dy*dy)                 // lib/src/gainmapmath.cpp:913-915
```
`sampleMap(map, float scale, x, y)`（`lib/src/gainmapmath.cpp:918-968`）：
```
if !valid(map,Y) or !(finite(scale) && scale>0): return 0
x_map=x/scale; y_map=y/scale
max_x=w-1; max_y=h-1
x_lower = clampSampleIndex(x_map,max_x)
x_upper = (x_lower < max_x) ? x_lower+1 : max_x
y_lower = clampSampleIndex(y_map,max_y)
y_upper = (y_lower < max_y) ? y_lower+1 : max_y
clampSampleIndex(c,m) = m if (!finite(c) || double(c)>=double(m)); 0 if c<=0; else floor(c)
e1 = byte[x_lower + y_lower*stride]/255, d1=sqrt((x_map-x_lower)^2+(y_map-y_lower)^2)
... e2=(x_lower,y_upper), e3=(x_upper,y_lower), e4=(x_upper,y_upper)
若任一 d_i==0 直接返回该点值
wi = 1/d_i, W = sum wi
if !finite(W) or W<=0: return e1
result = sum_i e_i * wi/W
```
（`lib/src/gainmapmath.cpp:939-968`；索引顺序 e2/e3 注意源码定义，`lib/src/gainmapmath.cpp:944-957`）。

`sampleMap(map, size_t scale, x, y, ShepardsIDW& tables)`（`lib/src/gainmapmath.cpp:970-1019`）：
- `scale==1`: 直接取 `min(x,w-1), min(y,h-1)` 的 Y/255。
- 表无效回退到 float 版本（`lib/src/gainmapmath.cpp:981-983`）。
- `x_lower=x/scale`, `x_upper=min(x_lower+1,w-1)`, 同理 y；`offset_x=x%scale`, `offset_y=y%scale`。
- 读取四点 e1=(xl,yl), e2=(xl,yu), e3=(xu,yl), e4=(xu,yu)；
  根据边界选择表：都未到边界 `mWeights`；`xl==xu && yl==yu` 用 `mWeightsC`；`xl==xu` 用 `mWeightsNR`；`yl==yu` 用 `mWeightsNB`；然后
  `weights += offset_y*scale*4 + offset_x*4`，结果 `e1*w0 + e2*w1 + e3*w2 + e4*w3`（`lib/src/gainmapmath.cpp:987-1018`）。
- `ShepardsIDW` 的表按 `fillShepardsIDW(weights, incR, incB)` 生成（`lib/src/gainmapmath.cpp:44-87`）：对 `y,x in [0,scale)`，`pos_x=x/scale`, `pos_y=y/scale`，
  `curr_x=floor(pos_x)`, `curr_y=floor(pos_y)`, `next_x=curr_x+incR`, `next_y=curr_y+incB`；
  `d1=|pos-(curr_x,curr_y)|`，`d2=|pos-(curr_x,next_y)|`，`d3=|pos-(next_x,curr_y)|`，`d4=|pos-(next_x,next_y)|`；
  若 `d1==0` 权重 `(1,0,0,0)`，否则 `w_i=(1/d_i)/sum_j(1/d_j)`（`lib/src/gainmapmath.cpp:47-84`）。
  构造表：`mWeights` 用 `(1,1)`, `mWeightsNR` 用 `(0,1)`, `mWeightsNB` 用 `(1,0)`, `mWeightsC` 用 `(0,0)`（`lib/include/ultrahdr/gainmapmath.h:237-240`）。
- `sampleMap3Channel` 对 packed RGB/RGBA 做同样 IDW，`factor = has_alpha ? 4 : 3`（`lib/src/gainmapmath.cpp:1021-1162`）。

**重要**：当前 `UltraHdr::applyGainMap` 的标量/多线程路径使用 4.2.1 的双线性采样器（`lib/src/jpegr.cpp:1872,1911,1931,1940`），而不是 4.2.2 的 IDW 函数；`sampleMap`/`sampleMap3Channel` 仅见测试/工具调用。形式化时不要把两者混为一个函数，除非显式建立 refinement 关系。

---

## 5. Gain Map 生成与应用

### 5.1 核心 gain 公式

#### 5.1.1 `encodeGain`（单遍）

`encodeGain(y_sdr, y_hdr, metadata, log2MinContentBoost, log2MaxContentBoost, index)`（`lib/src/gainmapmath.cpp:782-795`）：
```
gain = (y_sdr > 0) ? y_hdr / y_sdr : 1.0
gain = clamp(gain, metadata->min_content_boost[index], metadata->max_content_boost[index])
gn   = (log2(gain) - log2MinContentBoost) / (log2MaxContentBoost - log2MinContentBoost)
gng  = powf(gn, metadata->gamma[index])
return uint8_t(gng * 255.0f)
```
无显式 clamp/四舍五入再转 `uint8_t`。重载 `encodeGain(y_sdr,y_hdr,metadata,index)` 令
`log2MinContentBoost=log2(metadata->min_content_boost[index])`,
`log2MaxContentBoost=log2(metadata->max_content_boost[index])`（`lib/src/gainmapmath.cpp:777-780`）。

#### 5.1.2 `computeGain`（两遍）

```
computeGain(sdr, hdr, sdr_offset_nits, hdr_offset_nits)
  = log2( (hdr + hdr_offset_nits) / (sdr + sdr_offset_nits) )
if sdr < 2.0f/255.0f:
    gain = min(gain, 2.3f)
```
（`lib/src/gainmapmath.cpp:801-810`）。默认重载 `computeGain(sdr,hdr)` 使用 `kSdrOffset, kHdrOffset` 作为 offset（注意这两个常量本身是 1/64，不是 nits，`lib/src/gainmapmath.cpp:797-799`）；而 `jpegr.cpp` 两遍路径传的是 `sdr_offset_nits = kSdrOffset * kSdrWhiteNits`、`hdr_offset_nits = kHdrOffset * kSdrWhiteNits`（`lib/src/jpegr.cpp:944-945`）。

#### 5.1.3 `affineMapGain`

`affineMapGain(gainlog2, mingainlog2, maxgainlog2, gamma)`（`lib/src/gainmapmath.cpp:812-820`）：
```
if !(maxgainlog2 > mingainlog2) || !(gainlog2 > mingainlog2): return 0
if gainlog2 >= maxgainlog2: return 255
mappedVal = (gainlog2 - mingainlog2) / (maxgainlog2 - mingainlog2)
mappedVal = clamp(mappedVal, 0, 1)
if gamma != 1: mappedVal = pow(mappedVal, gamma)
mappedVal *= 255
return uint8_t( CLIP3(mappedVal + 0.5f, 0, 255) )
```
注意 `gainlog2 == mingainlog2` 返回 0；`gainlog2 >= maxgainlog2` 返回 255。

### 5.2 生成路径（`UltraHdr::generateGainMap`）

公共准备（`lib/src/jpegr.cpp:632-808`）：
- 校验 sdr fmt ∈ {YUV444 8bit, YUV422 8bit, YUV420 8bit, RGBA8888}，hdr fmt ∈ {P010, YUV444 10bit, RGBA1010102, RGBAHalfFloat}（`lib/src/jpegr.cpp:639-664`）。
- `hdrInvOetf = getInverseOetfFn(hdr->ct)`，`hdrLuminanceFn=getLuminanceFn(hdr->cg)`，
  `hdrOotfFn=getOotfFn(hdr->ct)`，`hdr_white_nits=getReferenceDisplayPeakLuminanceInNits(hdr->ct)`；
  任一缺失报错（`lib/src/jpegr.cpp:666-705`）。
- 处理 SDR/HDR gamut 不一致：`use_sdr_cg` 决定 gain ratio 在哪个 gamut 计算：
  ```
  if sdr->cg == hdr->cg:
      use_sdr_cg = true
      两个 gamutConvertFn = identity
  else:
      use_sdr_cg = kWriteXmpMetadata || !(hdr->cg == BT2100 ||
                    (hdr->cg == P3 && sdr->cg != BT2100))
      if use_sdr_cg:
          hdrGamutConversionFn = getGamutConversionFn(sdr->cg, hdr->cg) // dst=sdr,src=hdr
          sdrGamutConversionFn = identity
      else:
          hdrGamutConversionFn = identity
          sdrGamutConversionFn = getGamutConversionFn(hdr->cg, sdr->cg) // dst=hdr,src=sdr
  gainmap_metadata->use_base_cg = use_sdr_cg
  ```
  （`lib/src/jpegr.cpp:707-740`）。即计算时把 HDR 和 SDR 变到同一 gamut；`use_base_cg` 告诉 decoder 结果在 base cg 还是 hdr cg。
- SDR YUV→RGB 用 `getYuvToRgbFn(sdr->cg)`；若 `sdr_is_601` 参数为 true 则强制 `p3YuvToRgb`（其实是 BT.601 逆矩阵）（`lib/src/jpegr.cpp:742-792`）。
- `gainmap_img` 格式：多通道 `24bppRGB888`，单通道 `8bppYCbCr400`；尺寸 `floor(w/s) x floor(h/s)`；其 `cg/ct/range` 初始化自 hdr intent（`lib/src/jpegr.cpp:816-819`）。

像素线性化（两条路径共用，`lib/src/jpegr.cpp:858-887`、`lib/src/jpegr.cpp:975-1004`）：
```
if sdr_fmt is RGB:
    sdr_rgb_gamma = sample_pixel_fn(sdr, s, x, y)
else:
    sdr_rgb_gamma = sdrYuvToRgbFn( sample_pixel_fn(sdr, s, x, y) )
sdr_rgb = sdrGamutConversionFn( srgbInvOetfLUT(sdr_rgb_gamma) )
sdr_rgb = clipNegatives(sdr_rgb)

if hdr_fmt is RGB:
    hdr_rgb_gamma = sample_pixel_fn(hdr, s, x, y)
else:
    hdr_rgb_gamma = hdrYuvToRgbFn( sample_pixel_fn(hdr, s, x, y) )
hdr_rgb = hdrOotfFn( hdrInvOetf(hdr_rgb_gamma), hdrLuminanceFn )
hdr_rgb = hdrGamutConversionFn(hdr_rgb)
hdr_rgb = clipNegatives(hdr_rgb)
```

#### 5.2.1 单遍（`UHDR_USAGE_REALTIME`）——`encodeGain`

metadata 初始化（`lib/src/jpegr.cpp:826-836`）：
```
max_content_boost[c] = hdr_white_nits / kSdrWhiteNits    (c=0,1,2)
min_content_boost[c] = 1.0
gamma[c] = mGamma
offset_sdr[c] = offset_hdr[c] = 0
hdr_capacity_min = 1.0
hdr_capacity_max = (mTargetDispPeakBrightness != -1)
                   ? mTargetDispPeakBrightness / kSdrWhiteNits
                   : max_content_boost[0]
log2MinBoost = log2(min_content_boost[0]) (=0)
log2MaxBoost = log2(max_content_boost[0])
```
每像素：
```
sdr_rgb_nits = sdr_rgb * 203
hdr_rgb_nits = hdr_rgb * hdrSampleToNitsFactor
```
- 多通道：对 `c=0,1,2` 写 `encodeGain(sdr_rgb_nits[c], hdr_rgb_nits[c], metadata, log2MinBoost, log2MaxBoost, c)`（`lib/src/jpegr.cpp:889-901`）。
- 单通道：`use_luminance` 为 true 时
  `sdr_y_nits = luminanceFn(sdr_rgb)*203`, `hdr_y_nits = luminanceFn(hdr_rgb)*factor`；
  否则 `max` 通道：
  `sdr_y_nits = max(sdr_rgb.r,g,b)*203`, `hdr_y_nits = max(hdr_rgb.r,g,b)*factor`；
  写 `encodeGain(sdr_y_nits,hdr_y_nits,metadata,log2MinBoost,log2MaxBoost,0)`（`lib/src/jpegr.cpp:902-917`）。

#### 5.2.2 两遍（`UHDR_USAGE_BEST_QUALITY`）——`computeGain` + `affineMapGain`

1) 对每像素计算 `computeGain(sdr_nits, hdr_nits, sdr_offset_nits, hdr_offset_nits)`（`lib/src/jpegr.cpp:1006-1037`）；阈值判断见 5.1.2。
2) 收集各通道最小值/最大值；初始 `gainmap_min[c]=127`, `gainmap_max[c]=-128`（`lib/src/jpegr.cpp:950-951`）。
   若 `kWriteXmpMetadata`（编译宏 `UHDR_WRITE_XMP`）为 true，则把所有通道合并为全局 min/max，再 `fill_n` 到 3 个通道（`lib/src/jpegr.cpp:1066-1077`）。
3) 对每个 `c`：
```
gainmap_min[c] = clamp(gainmap_min[c], -14.3, 15.6)
gainmap_max[c] = clamp(gainmap_max[c], -14.3, 15.6)
lo = (mMinContentBoost != FLT_MIN) ? log2(mMinContentBoost) : gainmap_min[c]
hi = (mMaxContentBoost != FLT_MAX) ? log2(mMaxContentBoost) : gainmap_max[c]
if max(gainmap_min[c], lo) <= min(gainmap_max[c], hi):
    gainmap_min[c] = max(gainmap_min[c], lo)
    gainmap_max[c] = min(gainmap_max[c], hi)
if fabs(gainmap_max[c] - gainmap_min[c]) < FLT_EPSILON:
    gainmap_max[c] += 0.1
```
（`lib/src/jpegr.cpp:1079-1100`）。即用户 min/max boost 只是建议：只在重叠区间应用，不重叠保持自动范围；范围退化为 0 时 max 加 0.1 避免除零。
4) 量化：对每像素每通道
`out = affineMapGain(gainmap_data[c], gainmap_min[c], gainmap_max[c], mGamma)`
（多通道逐通道、单通道用通道 0；`lib/src/jpegr.cpp:1102-1129`）。
5) 写 metadata（`lib/src/jpegr.cpp:1145-1162`）：
```
if multi_channel:
    max_content_boost[c] = exp2(gainmap_max[c])
    min_content_boost[c] = exp2(gainmap_min[c])
else:
    max_content_boost[0..2] = exp2(gainmap_max[0])
    min_content_boost[0..2] = exp2(gainmap_min[0])
gamma[c] = mGamma
offset_sdr[c] = kSdrOffset = 1/64
offset_hdr[c] = kHdrOffset = 1/64
hdr_capacity_min = 1.0
hdr_capacity_max = (mTargetDispPeakBrightness != -1)
                   ? mTargetDispPeakBrightness / kSdrWhiteNits
                   : hdr_white_nits / kSdrWhiteNits
```

### 5.3 应用路径（`UltraHdr::applyGainMap`）

#### 5.3.1 display boost 与 `GainLUT`

输入校验要求 `max_display_boost` 有限且 `>=1.0`（`lib/src/jpegr.cpp:1763-1770`）。定义（`lib/src/jpegr.cpp:1873-1877`）：
```
display_boost = min(max_display_boost, metadata->hdr_capacity_max)
```
gain map 权重（`lib/src/jpegr.cpp:1875-1884`）：
```
if display_boost != hdr_capacity_max:
    weight = (log2(display_boost) - log2(hdr_capacity_min))
           / (log2(hdr_capacity_max) - log2(hdr_capacity_min))
    weight = clamp(weight, 0, 1)
else:
    weight = 1.0
```
`GainLUT`（`lib/include/ultrahdr/gainmapmath.h:464-501`）：
```
isSingle = metadata->are_all_channels_identical()
for i in 0 .. (isSingle ? 0 : 2):
  gammaInv[i] = 1.0 / gamma[i]
  for idx=0..1023:
    value = idx / 1023.0
    logBoost = log2(min_content_boost[i])*(1-value)
             + log2(max_content_boost[i])*value
    mGainTable[i][idx] = exp2(logBoost * gainmapWeight)
  if isSingle: mGainTable[1]=mGainTable[2]=mGainTable[0]; gammaInv[1]=gammaInv[2]=gammaInv[0]
```
查询：
```
getGainFactor(gain, index):
  if gammaInv[index] != 1.0: gain = pow(gain, gammaInv[index])
  idx = int32(gain * 1023.0 + 0.5)
  idx = clamp(idx, 0, 1023)
  return mGainTable[index][idx]
```

#### 5.3.2 `applyGain` / `applyGainLUT` 公式

标量 gain（单通道 gainmap，全部 RGB 共用）：

`applyGain(e, gain, metadata[, gainmapWeight])`（`lib/src/gainmapmath.cpp:822-836`）：
```
if gamma[0] != 1: gain = pow(gain, 1/gamma[0])
logBoost = log2(min_content_boost[0])*(1-gain) + log2(max_content_boost[0])*gain
gainFactor = exp2(logBoost)        // 若传 gainmapWeight：exp2(logBoost*gainmapWeight)
out_c = (e_c + offset_sdr[0]) * gainFactor - offset_hdr[0]     c∈{r,g,b}
```
`applyGainLUT(e, float gain, GainLUT& L, metadata)`（`lib/src/gainmapmath.cpp:838-841`）：
```
gainFactor = L.getGainFactor(gain, 0)
out_c = (e_c + offset_sdr[0]) * gainFactor - offset_hdr[0]
```
注意标量形式全部使用通道 0 的 offsets（单通道 metadata 通常通道全等；规格需保留此行为）。

多通道 Color gain（`applyGain(e, Color gain, metadata[, weight])`，`lib/src/gainmapmath.cpp:843-877`）：
```
for c in {r,g,b}:
    if gamma[c] != 1: gain_c = pow(gain_c, 1/gamma[c])
    logBoost_c = log2(min_content_boost[c])*(1-gain_c)
               + log2(max_content_boost[c])*gain_c
    gainFactor_c = exp2(logBoost_c)          // 带 weight 时 exp2(logBoost_c*weight)
    out_c = (e_c + offset_sdr[c]) * gainFactor_c - offset_hdr[c]
```
`applyGainLUT(e, Color gain, L, metadata)`（`lib/src/gainmapmath.cpp:879-886`）：
```
out_r = (e_r + offset_sdr[0])*L.getGainFactor(gain.r,0) - offset_hdr[0]
out_g = (e_g + offset_sdr[1])*L.getGainFactor(gain.g,1) - offset_hdr[1]
out_b = (e_b + offset_sdr[2])*L.getGainFactor(gain.b,2) - offset_hdr[2]
```

#### 5.3.3 完整 apply 流程

1. gamut 参数（`lib/src/jpegr.cpp:1834-1848`）：
```
sdr_cg = (sdr->cg == UNSPECIFIED) ? BT709 : sdr->cg
hdr_cg = (gainmap_img->cg == UNSPECIFIED) ? sdr_cg : gainmap_img->cg
if use_base_cg:
    hdrGamutConversionFn = getGamutConversionFn(hdr_cg, sdr_cg)  // dst=hdr,src=sdr
    sdrGamutConversionFn = identity
else:
    hdrGamutConversionFn = identity
    sdrGamutConversionFn = getGamutConversionFn(hdr_cg, sdr_cg)  // dst=hdr,src=sdr
```
注意 `getGamutConversionFn(dst,src)` 的参数顺序（`lib/src/gainmapmath.cpp:1169-1170`）；两个分支都是把值域最终变到 `hdr_cg`，只是 gain 作用前/后不同。

2. 对每像素（`lib/src/jpegr.cpp:1905-1947`）：
```
if base fmt is RGB:
    rgb_gamma_sdr = get_pixel_fn(sdr, x, y)
else:
    rgb_gamma_sdr = p3YuvToRgb( get_pixel_fn(sdr, x, y) )
    // 注意代码对所有 YUV base 硬编码 p3YuvToRgb（BT.601 逆矩阵），
    // 不是 getYuvToRgbFn(sdr_cg)
rgb_sdr = sdrGamutConversionFn( srgbInvOetfLUT(rgb_gamma_sdr) )

if monochrome gainmap:
    gain = same_size ? direct(x,y).r : bilinear_row.sample(x).r
    rgb_hdr = applyGainLUT(rgb_sdr, gain, gainLUT, metadata)   // 单通道标量公式
else:
    gain = same_size ? direct(x,y) : bilinear_row.sample(x)
    rgb_hdr = applyGainLUT(rgb_sdr, gain, gainLUT, metadata)   // Color 公式
```
（同上 1931-1947）。`GainMapBilinearSampler` 见 4.2.1。

3. 输出编码（`lib/src/jpegr.cpp:1951-1989`）：

**`output_ct == LINEAR`**：
```
rgb_hdr = hdrGamutConversionFn(rgb_hdr)
rgb_hdr = clampPixelFloatLinear(rgb_hdr)        // [0, 10000/203]
store colorToRgbaF16(rgb_hdr)                   // RGBAHalfFloat, alpha=1
```

**`output_ct == HLG`**：
```
rgb_hdr = rgb_hdr * (kSdrWhiteNits / kHlgMaxNits)   // 203/1000
rgb_hdr = hdrGamutConversionFn(rgb_hdr)
rgb_hdr = clampPixelFloat(rgb_hdr)                  // [0,1]
rgb_hdr = hlgInverseOotfApprox(rgb_hdr)             // 逐通道 pow(., 1/1.2)
rgb_gamma_hdr = hlgOetfLUT(rgb_hdr)
store colorToRgba1010102(rgb_gamma_hdr)             // RGBA1010102
```

**`output_ct == PQ`**：
```
rgb_hdr = rgb_hdr * (kSdrWhiteNits / kPqMaxNits)    // 203/10000
rgb_hdr = hdrGamutConversionFn(rgb_hdr)
rgb_hdr = clampPixelFloat(rgb_hdr)
rgb_gamma_hdr = pqOetfLUT(rgb_hdr)
store colorToRgba1010102(rgb_gamma_hdr)
```
（`lib/src/jpegr.cpp:1951-1989`）。`applyGainMap` 的校验限制：LINEAR 输出必须是 `64bppRGBAHalfFloat`；HLG/PQ 必须是 `32bppRGBA1010102`（`lib/src/jpegr.cpp:1781-1790`）。

---

## 6. Tone mapping（HDR -> SDR，编码 API-0）

`toneMap` 入口强制 SDR 输出的颜色属性为 `cg = DISPLAY_P3`, `ct = SRGB`, `range = FULL`（`lib/src/jpegr.cpp:2454-2456`），并令 `hdrGamutConversionFn = getGamutConversionFn(sdr->cg=P3, hdr->cg)`（`lib/src/jpegr.cpp:2458`）。

### 6.1 `globalTonemap`

`lib/src/jpegr.cpp:2282-2314`：
```
ReinhardMap(y, headroom) = ((1 + y / headroom^2) / (1 + y)) * y
globalTonemap(rgb_in, headroom, is_normalized):
    rgb_hdr[i] = is_normalized ? rgb_in[i]*headroom : rgb_in[i]
    max_hdr = max_i rgb_hdr[i]
    max_sdr = ReinhardMap(max_hdr, headroom)
    rgb_sdr[i] = (rgb_hdr[i] > 0) ? rgb_hdr[i] * max_sdr / max_hdr : 0
    return {rgb_out=rgb_sdr, y_hdr=max_hdr, y_sdr=max_sdr}
```
（`max_hdr==0` 时所有 `rgb_hdr<=0`，输出全 0；若存在负值但无正值也按逐通道 `>0` 条件归零。）

### 6.2 `toneMap` 像素公式

对每像素（`lib/src/jpegr.cpp:2491-2537`）：
```
if hdr fmt is RGB:
    hdr_rgb_gamma = get_pixel_fn(hdr, x, y)
else:
    hdr_rgb_gamma = hdrYuvToRgbFn( get_pixel_fn(hdr, x, y) )
hdr_rgb = hdrInvOetf(hdr_rgb_gamma)
hdr_rgb = hdrOotfFn(hdr_rgb, hdrLuminanceFn)

headroom = hdr_white_nits / kSdrWhiteNits      // hdr_white_nits 由 ct 决定，见 1.1
is_normalized = (hdr->ct != UHDR_CT_LINEAR)
tm = globalTonemap( (hdr_rgb.r,hdr_rgb.g,hdr_rgb.b), headroom, is_normalized )
sdr_rgb_linear_p3 = hdrGamutConversionFn( tm.rgb_out )   // 转到 P3
sdr_rgb = clampPixelFloat(sdr_rgb_linear_p3)             // [0,1]
sdr_rgb_gamma = srgbOetf(sdr_rgb)
```
注意 `hdrOotfFn` 对 HLG 用 `hlgOotfApprox`，对 LINEAR/PQ/SRGB 是 identity（`lib/src/gainmapmath.cpp:1269-1283`）。

写出：
- 若 SDR 输出格式为 RGB（`isSdrIntentRgb`）：直接 `put_pixel_fn(sdr, x+j, y+i, sdr_rgb_gamma)`（`lib/src/jpegr.cpp:2514-2517`）。
- 否则 `sdr_yuv_gamma = p3RgbToYuv(sdr_rgb_gamma) + (0, 0.5, 0.5)`（`lib/src/jpegr.cpp:2518-2519`）。
  - 非 4:2:0（如 YUV444）：`put_pixel_fn(sdr, x+j, y+i, sdr_yuv_gamma)`；`putYuv444Pixel` 内部再 `*255 +0.5` 并 clip（所以 u/v 实际是 `(u+0.5)*255+0.5`）（`lib/src/jpegr.cpp:2520-2521`、`lib/src/gainmapmath.cpp:603-620`）。
  - 4:2:0（P010 HDR 输入时 `hfactor=2,vfactor=2`）：每 2x2 块对 4 个像素的 `sdr_yuv_gamma.u/v` 算术平均后：
    `luma_byte = ScaleTo8Bit(sdr_yuv_gamma.y)`，`U_byte = ScaleTo8Bit(avg_u)`，`V_byte = ScaleTo8Bit(avg_v)`，其中
    `ScaleTo8Bit(v) = clamp((int)round(v*255),0,255)`（`lib/src/jpegr.cpp:2316-2320`、`lib/src/jpegr.cpp:2523-2536`）。
    chroma 平均值是在 gamma 编码、加 0.5 偏置之后计算，然后直接 `*255` 量化。

（`toneMap` 的 `sdr_intent` 格式兼容性检查见 `lib/src/jpegr.cpp:2322-2374`：P010 要求 SDR YUV420；30bpp YUV444 要求 SDR YUV444；RGBA1010102/64bppF16 要求 SDR RGBA8888。）

---

## 7. AGTM / SMPTE 2094-50（`agtm.cpp`，编译开关 `UHDR_ENABLE_SMPTE2094_50`）

前置：调用外部 `smpte2094_50::PopulateImplicitParameters`；失败返回 `UHDR_CODEC_INVALID_PARAM`（`lib/src/agtm.cpp:42-51`）。曲线插值 `GainCurve::Create` / `Interpolate` 来自外部 `libsmpte2094-50`（`lib/src/agtm.cpp:88-100`，CMake `CMakeLists.txt:287-301`），仓库内不可见其精确公式，形式化时作为外部公理/接口。

### 7.1 `applyMix`

`lib/src/agtm.cpp:25-35`：
```
k_sum = mix.rgb[0]+mix.rgb[1]+mix.rgb[2]+mix.component+mix.max+mix.min
if k_sum == 0: return luma
x = mix.rgb[0]*pixel.r + mix.rgb[1]*pixel.g + mix.rgb[2]*pixel.b
x += mix.component * luma
if mix.max > 0: x += mix.max * max(pixel.r,pixel.g,pixel.b)
if mix.min > 0: x += mix.min * min(pixel.r,pixel.g,pixel.b)
return clamp(x, 0, 1)
```

### 7.2 `generateGainMap`（AGTM 版本）

`lib/src/agtm.cpp:37-201`：
1. `max_headroom_log2 = baseline_hdr_headroom_log2`；对所有 rule 取 `max(..., rule.alternate_hdr_headroom_log2)`（`lib/src/agtm.cpp:53-56`）。
   若传入 `hdr_capacity_max < 0`，设 `hdr_capacity_max = exp2(max_headroom_log2)`（`lib/src/agtm.cpp:58`）。
2. 构造 `Evaluator`：
   - baseline: `H = baseline_hdr_headroom_log2`, `is_baseline=true`, `log2GainLUT` 全 0（`lib/src/agtm.cpp:68-73`）。
   - 每条 rule: `H = rule.alternate_hdr_headroom_log2`, `is_baseline=false`, `mix=rule.mix`；
     对 `i=0..1023`，`xi = i/1023`，`log2GainLUT[i] = GainCurve(rule.curve).Interpolate(xi)`（`lib/src/agtm.cpp:75-102`）。
3. 按 `H` 排序 evaluators（`lib/src/agtm.cpp:104-106`）。
4. `target_H = log2(hdr_capacity_max)`，夹到 `[evaluators.front().H, evaluators.back().H]`（`lib/src/agtm.cpp:108-110`）。
   选择区间 `idx`：若 `size>1`，找第一个 `H[idx] <= target_H <= H[idx+1]`（`lib/src/agtm.cpp:112-120`）。
5. 写 metadata 默认值（`lib/src/agtm.cpp:122-140`）：
```
hdr_capacity_min = 1.0
hdr_capacity_max = hdr_capacity_max
for c=0..2:
  min_content_boost[c]=1.0
  max_content_boost[c]=hdr_capacity_max
  gamma[c]=1.0
  offset_sdr[c]=0.0
  offset_hdr[c]=0.0
log2MinBoost[c]=log2(1)=0
log2MaxBoost[c]=log2(hdr_capacity_max)
if fabs(log2MaxBoost[c]-log2MinBoost[c]) < FLT_EPSILON: log2MaxBoost[c] += 0.0001
```
6. 每像素（`lib/src/agtm.cpp:151-196`）：
```
pixel = sample_pixel_fn(image, 1, x, y)       // 无下采样，scale=1
if !is_rgb && yuv_to_rgb_fn != nullptr: pixel = yuv_to_rgb_fn(pixel)
luma = luminance_fn(pixel)

if evaluators.size() > 1:
    ev0=eval[idx], ev1=eval[idx+1]
    w1 = (ev1.H == ev0.H) ? 0 : (target_H - ev0.H)/(ev1.H - ev0.H)
    w0 = 1 - w1
    gy0 = (ev0.is_baseline ? 0 : LUT0[ clamp(int(x0*1023+0.5),0,1023) ])
          where x0 = applyMix(pixel, ev0.mix, luma)
    gy1 = (ev1.is_baseline ? 0 : LUT1[ clamp(int(x1*1023+0.5),0,1023) ])
          where x1 = applyMix(pixel, ev1.mix, luma)
    logGain = w0*gy0 + w1*gy1
else:
    ev0=eval[0]
    logGain = ev0.is_baseline ? 0 : LUT[clamp(int(applyMix(pixel,ev0.mix,luma)*1023+0.5),0,1023)]

for c=0..2:
    out[c] = affineMapGain(logGain, log2MinBoost[c], log2MaxBoost[c], gamma[c])  // gamma=1
```
（`lib/src/agtm.cpp:153-196`）。gainmap 是 24bpp RGB888，宽高与原图相同（`lib/src/agtm.cpp:142-143`）；三通道输出相同 `logGain`。

---

## 8. GPU / 实现一致性备注

1. **GPU apply shader**（`lib/src/gpu/applygainmap_gl.cpp:128-149`）：
```
applyGainMapSample(channel, gain, idx):
  gain = pow(gain, 1/gamma[idx])
  logBoost = logMinBoost[idx]*(1-gain) + logMaxBoost[idx]*gain
  logBoost = exp2(logBoost * weight)
  return ((channel + offsetSdr[idx])*logBoost - offsetHdr[idx]) / normalize
```
与标量 `applyGain` 公式一致（`normalize` 用于宿主缩放，见 `lib/src/gpu/applygainmap_gl.cpp:137-142`）；HLG/PQ OETF 常量在 shader 中重复定义（`lib/src/gpu/applygainmap_gl.cpp:151-185`），其中 PQ `kPqM1 = (2610/4096)/4 = 2610/16384` 与标量一致。
2. **LUT 精度**：所有 LUT 都是按 `N` 点均匀采样后查表；表项索引 `int(v*(N-1)+0.5)` 再 clip。实现等价性证明需要量化误差界或逐点 bit-equality（考虑 float 舍入）。
3. **NEON 误差**：YUV 系数按 `2^14` 量化，Y/U/V 使用 `vqrshrn_n_s32(...,14)`（有符号饱和舍入）而 RGB->YUV 的 chroma 使用 `vshrn_n_u32(...,14)`（截断）；源码明确说明可能相对标量有 off-by-one（`lib/src/dsp/arm/gainmapmath_neon.cpp:24-25,314-315`）。形式化时需作为固定点实现单独建模，不要直接当作实数公式。
4. **`applyGainMap` YUV base 转换**：所有非 RGB base 在 apply 路径都走 `p3YuvToRgb`（BT.601 逆矩阵，`lib/src/jpegr.cpp:1918-1919`）；而 generate 路径按 `sdr_intent->cg` 的 `getYuvToRgbFn` 解码（`lib/src/jpegr.cpp:742-760`）。两者只有在 base 为 P3 时严格一致；其他 cg 存在潜在不一致，规格应保留实际分支或单独约束。
5. **`sampleMap` vs bilinear**：见 4.2；活跃的 `applyGainMap` 标量路径用双线性（`lib/src/jpegr.cpp:1872`），IDW 函数没有被 apply 调用。
6. **metadata 缺省与单通道**：
   - 单通道/多通道判定严格用浮点字段相等，不是“近似相等”（`lib/include/ultrahdr/ultrahdrcommon.h:246-254`）。
   - 单通道 metadata 编码时通道 1/2 复制通道 0；解码时若 channelCount=1，用通道 0 填充 1/2（`lib/src/gainmapmetadata.cpp:307-319`）。
   - `GainLUT` 对单通道共享表（`lib/include/ultrahdr/gainmapmath.h:477-481`）。
7. **推荐 boost 的行为不同**：one-pass 忽略 `mMinContentBoost/mMaxContentBoost` 建议，直接 `min=1, max=hdr_white/203`（`lib/src/jpegr.cpp:826-830`）；two-pass 只在建议区间与自动范围重叠时裁剪（`lib/src/jpegr.cpp:1089-1100`）。
8. **`computeGain` 阈值量纲**：`sdr < 2/255` 比较的是传入值；`jpegr.cpp` two-pass 传入的是 nits（`lib/src/jpegr.cpp:944-945,1011-1016`），而公共默认重载用 `kSdrOffset,kHdrOffset` 无量纲常量。形式化需按具体调用点区分，不要把它统一读成“归一化 sdr”。
9. **`hdr_capacity_max` 默认**：two-pass 默认 `hdr_white_nits/kSdrWhiteNits`（如 PQ 为 10000/203，HLG 1000/203，LINEAR 10000/203）；one-pass 默认 `hdr_white/203` 同样但 LINEAR 的 `hdr_white=10000` 而采样因子是 203（`lib/src/jpegr.cpp:696,853-854,1158-1162`）。toneMap 的 headroom 也用 `hdr_white_nits/kSdrWhiteNits`（`lib/src/jpegr.cpp:2504-2505`）。
10. **AGTM baseline**：baseline evaluator 的 `log2GainLUT` 全 0 且 `is_baseline=true` 时不查表；`applyMix` 的 `k_sum==0` 和 `mix.max/min>0` 条件必须保留（`lib/src/agtm.cpp:25-35,68-73,166-178`）。外部 `GainCurve::Interpolate` 的数学定义需从 libsmpte2094-50 单独补充。
11. **toneMap 输出固定属性**：`sdr_intent->cg=DISPLAY_P3, ct=SRGB, range=FULL`（`lib/src/jpegr.cpp:2454-2456`）；输出 YUV 时使用 `p3RgbToYuv`（BT.601 系数），因此解码端必须按 P3+BT.601 理解。
12. **`floatToHalf` 的非有限/次正规行为**：按 `lib/include/ultrahdr/gainmapmath.h:160-173` 位算法照抄建模；Android 与非 Android 的 `halfToFloat` 实现不同（`lib/include/ultrahdr/gainmapmath.h:177-216`），若要求跨平台 bit-exact 需分开建模。

---

## 9. 形式化接口建议（AnTT）

建议把实数参考规格拆成以下纯函数（输入均为实数区间 [0,1] 或 nits，量化单独定义 `round_u8`/`trunc_u8`）：

- `srgbInvOetf`, `srgbOetf`, `hlgOetf`, `hlgInvOetf`, `hlgOotfApprox`, `hlgInverseOotfApprox`, `pqOetf`, `pqInvOetf`（第 2.1.3 节）。
- `luminance_{709,p3,2100}`, `rgbToYuv_{709,p3,2100}`, `yuvToRgb_{709,p3,2100}`（第 2.1.2 节）。
- `gamutConvert(M, color)`, `yuvGamutConvert(M, color)`（第 2.2 节）。
- `samplePixels`, `sampleBlock`（第 3 节）；`sampleGainBilinear`（4.2.1）；`sampleGainIDW`（4.2.2，legacy）。
- `encodeGain`, `computeGain`, `affineMapGain`, `gainLutFactor`, `applyGain`（第 5 节）。
- `globalTonemap`, `toneMapPixel`（第 6 节）。
- `applyMix`, `agtmLogGain`, `agtmGenerate`（第 7 节，`GainCurve.Interpolate` 作为参数/公理）。
- 量化函数：`q8_floor(x)=uint8(clamp(x,0,255))` 与 `q_round(x)=clamp(floor(x+0.5),...)` 分开（`encodeGain`/`affineMapGain`/put 函数各自不同，分别见 5.1、3.3）。

实现细化定理的验证点：
- LUT 查询 = 参考函数误差界（或对指定输入逐点相等）。
- NEON 定点 = 标量浮点 ±1（或按源注释接受 off-by-one）。
- 有理数编码 `encodeGainmapMetadata(gainmapMetadataFloatToFraction(m))` 后再解码，在合法 metadata 上误差界由 `floatToUnsignedFractionImpl` 的 continued-fraction 终止条件决定；`max_content_boost` 等字段是有理数 `log2` 值，不是线性值，注意编码/解码层别混淆（`lib/src/gainmapmetadata.cpp:376-389,430-444`）。
