# Benchmark results — encode/decode performance only

All public numbers measure **encode and decode performance only**. No quality
scores are computed or reported. Benchmark
binaries are unproved test helpers; none is proof evidence.

## Public figures

Four committed SVG figures in [`assets/`](assets/), drawn by
`bench/matrix/plot_curves.py` from committed CSV data in `notes/`:

| Figure | Comparison | Data |
|---|---|---|
| [`assets/jpeg-encode-vs-libjpeg-turbo.svg`](assets/jpeg-encode-vs-libjpeg-turbo.svg) | Plain JPEG 4:2:0 encode throughput: our Rattle vs libjpeg-turbo 2.1.5 C++ baseline | `../notes/benchmatrix-jpeg-size-q.csv` |
| [`assets/jpeg-decode-vs-libjpeg-turbo.svg`](assets/jpeg-decode-vs-libjpeg-turbo.svg) | Plain JPEG 4:2:0 decode throughput: our Rattle vs libjpeg-turbo 2.1.5 C++ baseline | `../notes/benchmatrix-jpeg-size-q.csv` |
| [`assets/uhdr-encode-vs-cpp.svg`](assets/uhdr-encode-vs-cpp.svg) | UltraHDR pipeline encode throughput: our Rattle vs Google libultrahdr (C++) | `../notes/benchmatrix-uhdr-size-q.csv` |
| [`assets/uhdr-decode-vs-cpp.svg`](assets/uhdr-decode-vs-cpp.svg) | UltraHDR pipeline decode+render throughput: our Rattle vs Google libultrahdr (C++) | `../notes/benchmatrix-uhdr-size-q.csv` |

Every figure has **x = image size in MP (log scale)** and **y = median
throughput in MP/s** (`1000 / median ns_per_px`, higher is better); series are
**q × implementation** (color = q; solid circle = ours Rattle; dashed hollow
square = C++ baseline). Marker = median over same-session interleaved rounds
pinned to one CPU core; the vertical bar reaches the best round sample
(minimum time). Encode and decode are never mixed in one figure. No quality
metric is plotted.

Rounds by image size (reduced for large images): **15** for ≤2 MP, **7** for
4–8 MP, **5** for 15 MP, **3** for 30 MP. `ITERS` (timed calls after one
discarded warm-up): **5** for ≤2 MP, **3** for 4–8 MP, **2** for 15 MP, **1**
for 30 MP. Exact W×H and MP are recorded in `../notes/benchmatrix-sizes.csv`.

## Shared size × quality data set

One 30 MP gallery source (`gallery-primary.jpg`, 4472×6708, 2:3) is downscaled
by `bench/matrix/gen_sizes.py` to seven 2:3 sizes; all implementations consume
the exact same RGBA bytes at each size and q:

| Size label | W×H | MP |
|---|---:|---:|
| 448x672 | 448×672 | 0.3011 |
| 816x1224 | 816×1224 | 0.9988 |
| 1152x1728 | 1152×1728 | 1.9907 |
| 1632x2448 | 1632×2448 | 3.9951 |
| 2304x3456 | 2304×3456 | 7.9626 |
| 3168x4752 | 3168×4752 | 15.0543 |
| 4472x6708 | 4472×6708 | 29.9982 |

Quality grid: **q = 50, 75, 90, 95, 100**.

- **Plain JPEG 4:2:0:** `qperf` times `encode_color_jpeg_420` and
  `decode_color_jpeg`; `jpeg_baseline.cpp` times the libjpeg-turbo 2.1.5 plain
  JPEG C API path (`JDCT_ISLOW`, default 4:2:0, RGBA8888 in, RGBA8888 out with
  fancy upsampling) on the same bytes/size/q. Directional comparison: internal
  RGB→YCbCr and chroma upsampling differ.
- **UltraHDR JPEGR pipeline:** `uhdr_perf` times
  `encode_jpegr_full_pure_420` and `decode_render_full_pure`; `uhdr_perf.cpp`
  times Google libultrahdr v2.0.2 `uhdr_encode`/`uhdr_decode` on the same
  downscaled gallery SDR/HDR pair, s=8, base and gain-map quality q (4:2:0
  primary), realtime preset, same boost/gain-map settings. HDR input is
  `min(255, (sdr*3 + 17)//2)` per channel applied to the same SDR image.
  Directional whole-pipeline caveat: C++ packs HDR as 10-bit RGBA1010102/HLG
  and uses its default 64bpp half-float linear decode output, while Rattle
  consumes and renders 8-bit RGBA; streams differ beyond same size/q.

All rows gate `bad=0`, `valid=1`, SOI/EOI magic, expected dimensions/pixel
length, output/stream length, length sum, sampled checksum and full FNV-1a
checksum; non-timing fields are checked identical across rounds and encode
output length must equal decode input stream length. In both sweeps every row
passed with `field_diffs=0, missing=0` (`notes/perf-plan.md` §30).

## Size × quality comparison tables

#### Plain JPEG 4:2:0 — our Rattle vs libjpeg-turbo 2.1.5 C++ baseline

| Impl | Size | MP | q | Rounds | Enc med ns/px | Enc MP/s | Dec med ns/px | Dec MP/s | Stream bytes |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rattle | 448x672 | 0.3011 | 50 | 15 | 2.9179 | 342.7103 | 3.9191 | 255.1619 | 90791 |
| rattle | 448x672 | 0.3011 | 75 | 15 | 3.3167 | 301.5039 | 4.5243 | 221.0297 | 122195 |
| rattle | 448x672 | 0.3011 | 90 | 15 | 4.0814 | 245.0130 | 5.8150 | 171.9678 | 186085 |
| rattle | 448x672 | 0.3011 | 95 | 15 | 4.7735 | 209.4892 | 6.9752 | 143.3646 | 249827 |
| rattle | 448x672 | 0.3011 | 100 | 15 | 6.1395 | 162.8805 | 9.3934 | 106.4581 | 433815 |
| cpp | 448x672 | 0.3011 | 50 | 15 | 2.8017 | 356.9283 | 3.3320 | 300.1243 | 71574 |
| cpp | 448x672 | 0.3011 | 75 | 15 | 3.2750 | 305.3416 | 4.2036 | 237.8903 | 108813 |
| cpp | 448x672 | 0.3011 | 90 | 15 | 4.3043 | 232.3279 | 5.7557 | 173.7411 | 180241 |
| cpp | 448x672 | 0.3011 | 95 | 15 | 5.0627 | 197.5213 | 7.0154 | 142.5439 | 247214 |
| cpp | 448x672 | 0.3011 | 100 | 15 | 6.8467 | 146.0548 | 9.3765 | 106.6493 | 433483 |
| rattle | 816x1224 | 0.9988 | 50 | 15 | 2.9471 | 339.3192 | 3.7650 | 265.6030 | 293449 |
| rattle | 816x1224 | 0.9988 | 75 | 15 | 3.3297 | 300.3293 | 4.3541 | 229.6702 | 390398 |
| rattle | 816x1224 | 0.9988 | 90 | 15 | 4.0489 | 246.9829 | 5.5850 | 179.0522 | 590903 |
| rattle | 816x1224 | 0.9988 | 95 | 15 | 4.7066 | 212.4682 | 6.7226 | 148.7525 | 794743 |
| rattle | 816x1224 | 0.9988 | 100 | 15 | 6.1639 | 162.2357 | 9.1157 | 109.7007 | 1380989 |
| cpp | 816x1224 | 0.9988 | 50 | 15 | 2.7251 | 366.9554 | 3.1884 | 313.6372 | 224632 |
| cpp | 816x1224 | 0.9988 | 75 | 15 | 3.2692 | 305.8875 | 4.0027 | 249.8317 | 339861 |
| cpp | 816x1224 | 0.9988 | 90 | 15 | 4.2737 | 233.9868 | 5.4794 | 182.5026 | 565469 |
| cpp | 816x1224 | 0.9988 | 95 | 15 | 5.0134 | 199.4642 | 6.7601 | 147.9275 | 780986 |
| cpp | 816x1224 | 0.9988 | 100 | 15 | 6.9840 | 143.1834 | 9.2387 | 108.2408 | 1377708 |
| rattle | 1152x1728 | 1.9907 | 50 | 15 | 2.8670 | 348.7944 | 3.6534 | 273.7179 | 564325 |
| rattle | 1152x1728 | 1.9907 | 75 | 15 | 3.2018 | 312.3223 | 4.2039 | 237.8734 | 742638 |
| rattle | 1152x1728 | 1.9907 | 90 | 15 | 3.8945 | 256.7752 | 5.3617 | 186.5091 | 1115577 |
| rattle | 1152x1728 | 1.9907 | 95 | 15 | 4.5192 | 221.2780 | 6.4721 | 154.5100 | 1504472 |
| rattle | 1152x1728 | 1.9907 | 100 | 15 | 6.0482 | 165.3387 | 8.8369 | 113.1613 | 2622227 |
| cpp | 1152x1728 | 1.9907 | 50 | 15 | 2.6709 | 374.4117 | 3.0534 | 327.5046 | 421918 |
| cpp | 1152x1728 | 1.9907 | 75 | 15 | 3.1736 | 315.0964 | 3.8019 | 263.0253 | 633762 |
| cpp | 1152x1728 | 1.9907 | 90 | 15 | 4.1438 | 241.3248 | 5.2025 | 192.2161 | 1058628 |
| cpp | 1152x1728 | 1.9907 | 95 | 15 | 4.8798 | 204.9253 | 6.4770 | 154.3925 | 1474506 |
| cpp | 1152x1728 | 1.9907 | 100 | 15 | 6.9134 | 144.6476 | 9.0578 | 110.4021 | 2618518 |
| rattle | 1632x2448 | 3.9951 | 50 | 7 | 2.8311 | 353.2184 | 3.5510 | 281.6098 | 1080270 |
| rattle | 1632x2448 | 3.9951 | 75 | 7 | 3.1504 | 317.4179 | 4.0665 | 245.9096 | 1401276 |
| rattle | 1632x2448 | 3.9951 | 90 | 7 | 3.7779 | 264.7001 | 5.1234 | 195.1819 | 2079033 |
| rattle | 1632x2448 | 3.9951 | 95 | 7 | 4.3881 | 227.8903 | 6.1656 | 162.1896 | 2803055 |
| rattle | 1632x2448 | 3.9951 | 100 | 7 | 5.9944 | 166.8215 | 8.5085 | 117.5294 | 4916517 |
| cpp | 1632x2448 | 3.9951 | 50 | 7 | 2.6314 | 380.0274 | 2.9031 | 344.4619 | 776106 |
| cpp | 1632x2448 | 3.9951 | 75 | 7 | 3.1096 | 321.5834 | 3.5715 | 279.9950 | 1155690 |
| cpp | 1632x2448 | 3.9951 | 90 | 7 | 3.8131 | 262.2545 | 4.8540 | 206.0163 | 1934865 |
| cpp | 1632x2448 | 3.9951 | 95 | 7 | 4.7464 | 210.6844 | 6.0841 | 164.3639 | 2724742 |
| cpp | 1632x2448 | 3.9951 | 100 | 7 | 6.9073 | 144.7743 | 8.8454 | 113.0526 | 4907137 |
| rattle | 2304x3456 | 7.9626 | 50 | 7 | 2.8332 | 352.9624 | 3.4285 | 291.6769 | 2027091 |
| rattle | 2304x3456 | 7.9626 | 75 | 7 | 3.0821 | 324.4530 | 3.8853 | 257.3811 | 2583712 |
| rattle | 2304x3456 | 7.9626 | 90 | 7 | 3.6382 | 274.8644 | 4.8474 | 206.2981 | 3774261 |
| rattle | 2304x3456 | 7.9626 | 95 | 7 | 4.2263 | 236.6118 | 5.7996 | 172.4260 | 5074311 |
| rattle | 2304x3456 | 7.9626 | 100 | 7 | 5.8620 | 170.5905 | 8.0996 | 123.4625 | 8950247 |
| cpp | 2304x3456 | 7.9626 | 50 | 7 | 2.5587 | 390.8210 | 2.7197 | 367.6813 | 1376426 |
| cpp | 2304x3456 | 7.9626 | 75 | 7 | 2.8894 | 346.0896 | 3.2962 | 303.3757 | 2034814 |
| cpp | 2304x3456 | 7.9626 | 90 | 7 | 3.7322 | 267.9366 | 4.4476 | 224.8389 | 3419149 |
| cpp | 2304x3456 | 7.9626 | 95 | 7 | 4.5623 | 219.1858 | 5.6065 | 178.3634 | 4865586 |
| cpp | 2304x3456 | 7.9626 | 100 | 7 | 6.7080 | 149.0765 | 8.4898 | 117.7880 | 8926798 |
| rattle | 3168x4752 | 15.0543 | 50 | 5 | 2.7835 | 359.2575 | 3.2956 | 303.4368 | 3583761 |
| rattle | 3168x4752 | 15.0543 | 75 | 5 | 3.0220 | 330.9060 | 3.7312 | 268.0096 | 4503047 |
| rattle | 3168x4752 | 15.0543 | 90 | 5 | 3.4934 | 286.2530 | 4.5676 | 218.9326 | 6459999 |
| rattle | 3168x4752 | 15.0543 | 95 | 5 | 3.9876 | 250.7750 | 5.4118 | 184.7800 | 8606630 |
| rattle | 3168x4752 | 15.0543 | 100 | 5 | 5.5965 | 178.6845 | 7.6246 | 131.1536 | 15195036 |
| cpp | 3168x4752 | 15.0543 | 50 | 5 | 2.4806 | 403.1283 | 2.5224 | 396.4516 | 2275259 |
| cpp | 3168x4752 | 15.0543 | 75 | 5 | 2.9263 | 341.7262 | 3.0330 | 329.7086 | 3358601 |
| cpp | 3168x4752 | 15.0543 | 90 | 5 | 3.4191 | 292.4757 | 4.0333 | 247.9368 | 5655542 |
| cpp | 3168x4752 | 15.0543 | 95 | 5 | 3.9975 | 250.1577 | 5.0814 | 196.7953 | 8081662 |
| cpp | 3168x4752 | 15.0543 | 100 | 5 | 6.0533 | 165.1983 | 8.0271 | 124.5775 | 15144295 |
| rattle | 4472x6708 | 29.9982 | 50 | 3 | 2.6300 | 380.2285 | 3.1835 | 314.1233 | 6621519 |
| rattle | 4472x6708 | 29.9982 | 75 | 3 | 2.8851 | 346.6045 | 3.6598 | 273.2401 | 8425083 |
| rattle | 4472x6708 | 29.9982 | 90 | 3 | 3.1816 | 314.3042 | 4.2581 | 234.8467 | 11349905 |
| rattle | 4472x6708 | 29.9982 | 95 | 3 | 3.5619 | 280.7500 | 4.9906 | 200.3777 | 14504026 |
| rattle | 4472x6708 | 29.9982 | 100 | 3 | 4.5156 | 221.4543 | 6.3694 | 157.0016 | 22429788 |
| cpp | 4472x6708 | 29.9982 | 50 | 3 | 2.3200 | 431.0261 | 2.3179 | 431.4326 | 3818783 |
| cpp | 4472x6708 | 29.9982 | 75 | 3 | 2.6959 | 370.9365 | 2.8831 | 346.8536 | 5954943 |
| cpp | 4472x6708 | 29.9982 | 90 | 3 | 3.1129 | 321.2488 | 3.5369 | 282.7300 | 9241059 |
| cpp | 4472x6708 | 29.9982 | 95 | 3 | 3.4190 | 292.4821 | 4.2298 | 236.4171 | 12565220 |
| cpp | 4472x6708 | 29.9982 | 100 | 3 | 4.8240 | 207.2949 | 6.4967 | 153.9251 | 22215222 |

#### UltraHDR — our Rattle vs Google libultrahdr (C++)

| Impl | Size | MP | q | Rounds | Enc med ns/px | Enc MP/s | Dec med ns/px | Dec MP/s | Stream bytes |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rattle | 448x672 | 0.3011 | 50 | 15 | 5.4295 | 184.1804 | 6.6036 | 151.4322 | 93323 |
| rattle | 448x672 | 0.3011 | 75 | 15 | 5.7763 | 173.1225 | 7.2125 | 138.6486 | 124747 |
| rattle | 448x672 | 0.3011 | 90 | 15 | 6.7225 | 148.7547 | 8.5377 | 117.1281 | 188664 |
| rattle | 448x672 | 0.3011 | 95 | 15 | 7.3040 | 136.9122 | 9.6526 | 103.5995 | 252430 |
| rattle | 448x672 | 0.3011 | 100 | 15 | 8.6720 | 115.3141 | 12.1209 | 82.5019 | 436487 |
| cpp | 448x672 | 0.3011 | 50 | 15 | 28.2233 | 35.4317 | 61.0731 | 16.3738 | 95347 |
| cpp | 448x672 | 0.3011 | 75 | 15 | 29.0641 | 34.4067 | 62.5287 | 15.9927 | 148545 |
| cpp | 448x672 | 0.3011 | 90 | 15 | 30.6540 | 32.6222 | 65.0567 | 15.3712 | 265721 |
| cpp | 448x672 | 0.3011 | 95 | 15 | 32.5411 | 30.7303 | 66.8963 | 14.9485 | 385137 |
| cpp | 448x672 | 0.3011 | 100 | 15 | 37.2095 | 26.8748 | 73.4228 | 13.6197 | 776360 |
| rattle | 816x1224 | 0.9988 | 50 | 15 | 5.2837 | 189.2611 | 6.5126 | 153.5486 | 297070 |
| rattle | 816x1224 | 0.9988 | 75 | 15 | 5.6783 | 176.1104 | 7.1031 | 140.7841 | 394067 |
| rattle | 816x1224 | 0.9988 | 90 | 15 | 6.4280 | 155.5697 | 8.3439 | 119.8487 | 594647 |
| rattle | 816x1224 | 0.9988 | 95 | 15 | 7.1142 | 140.5634 | 9.4523 | 105.7941 | 798557 |
| rattle | 816x1224 | 0.9988 | 100 | 15 | 8.6971 | 114.9814 | 11.8901 | 84.1036 | 1384993 |
| cpp | 816x1224 | 0.9988 | 50 | 15 | 28.9484 | 34.5443 | 61.7749 | 16.1878 | 296837 |
| cpp | 816x1224 | 0.9988 | 75 | 15 | 29.6571 | 33.7188 | 62.8759 | 15.9044 | 459675 |
| cpp | 816x1224 | 0.9988 | 90 | 15 | 31.2595 | 31.9902 | 65.1862 | 15.3407 | 814060 |
| cpp | 816x1224 | 0.9988 | 95 | 15 | 33.2057 | 30.1153 | 67.3860 | 14.8399 | 1182422 |
| cpp | 816x1224 | 0.9988 | 100 | 15 | 38.1705 | 26.1982 | 73.5074 | 13.6041 | 2422427 |
| rattle | 1152x1728 | 1.9907 | 50 | 15 | 5.2572 | 190.2170 | 6.3243 | 158.1193 | 569335 |
| rattle | 1152x1728 | 1.9907 | 75 | 15 | 5.6024 | 178.4948 | 6.8457 | 146.0768 | 747762 |
| rattle | 1152x1728 | 1.9907 | 90 | 15 | 6.4600 | 154.7989 | 8.0115 | 124.8205 | 1120899 |
| rattle | 1152x1728 | 1.9907 | 95 | 15 | 6.9555 | 143.7708 | 9.1356 | 109.4618 | 1509984 |
| rattle | 1152x1728 | 1.9907 | 100 | 15 | 8.6517 | 115.5843 | 11.5160 | 86.8359 | 2628204 |
| cpp | 1152x1728 | 1.9907 | 50 | 15 | 29.1109 | 34.3514 | 61.4110 | 16.2837 | 557647 |
| cpp | 1152x1728 | 1.9907 | 75 | 15 | 29.7605 | 33.6016 | 62.6764 | 15.9550 | 854787 |
| cpp | 1152x1728 | 1.9907 | 90 | 15 | 31.3821 | 31.8653 | 64.8357 | 15.4236 | 1498200 |
| cpp | 1152x1728 | 1.9907 | 95 | 15 | 33.0215 | 30.2833 | 66.8226 | 14.9650 | 2176736 |
| cpp | 1152x1728 | 1.9907 | 100 | 15 | 38.3545 | 26.0726 | 73.1437 | 13.6717 | 4530409 |
| rattle | 1632x2448 | 3.9951 | 50 | 7 | 5.2705 | 189.7354 | 6.4885 | 154.1189 | 1088537 |
| rattle | 1632x2448 | 3.9951 | 75 | 7 | 5.5503 | 180.1701 | 6.9316 | 144.2675 | 1409813 |
| rattle | 1632x2448 | 3.9951 | 90 | 7 | 6.1802 | 161.8059 | 8.0069 | 124.8930 | 2088027 |
| rattle | 1632x2448 | 3.9951 | 95 | 7 | 6.8031 | 146.9927 | 9.0440 | 110.5705 | 2812486 |
| rattle | 1632x2448 | 3.9951 | 100 | 7 | 8.6605 | 115.4674 | 11.4352 | 87.4493 | 4927021 |
| cpp | 1632x2448 | 3.9951 | 50 | 7 | 29.1421 | 34.3146 | 60.9268 | 16.4131 | 1029746 |
| cpp | 1632x2448 | 3.9951 | 75 | 7 | 29.8036 | 33.5530 | 61.9303 | 16.1472 | 1559545 |
| cpp | 1632x2448 | 3.9951 | 90 | 7 | 31.2522 | 31.9977 | 63.7953 | 15.6751 | 2694885 |
| cpp | 1632x2448 | 3.9951 | 95 | 7 | 32.4969 | 30.7722 | 65.6710 | 15.2274 | 3904450 |
| cpp | 1632x2448 | 3.9951 | 100 | 7 | 37.2846 | 26.8207 | 71.9616 | 13.8963 | 8299198 |
| rattle | 2304x3456 | 7.9626 | 50 | 7 | 5.1172 | 195.4178 | 6.2646 | 159.6268 | 2041316 |
| rattle | 2304x3456 | 7.9626 | 75 | 7 | 5.4319 | 184.0970 | 6.7195 | 148.8199 | 2598564 |
| rattle | 2304x3456 | 7.9626 | 90 | 7 | 6.0192 | 166.1349 | 7.7007 | 129.8587 | 3790114 |
| rattle | 2304x3456 | 7.9626 | 95 | 7 | 6.5936 | 151.6620 | 8.6260 | 115.9289 | 5091175 |
| rattle | 2304x3456 | 7.9626 | 100 | 7 | 8.7096 | 114.8159 | 10.9681 | 91.1733 | 8969659 |
| cpp | 2304x3456 | 7.9626 | 50 | 7 | 28.7931 | 34.7305 | 60.3947 | 16.5577 | 1832233 |
| cpp | 2304x3456 | 7.9626 | 75 | 7 | 29.5196 | 33.8758 | 61.2434 | 16.3283 | 2748551 |
| cpp | 2304x3456 | 7.9626 | 90 | 7 | 30.7845 | 32.4838 | 62.7690 | 15.9314 | 4688828 |
| cpp | 2304x3456 | 7.9626 | 95 | 7 | 31.8379 | 31.4091 | 64.3370 | 15.5432 | 6756512 |
| cpp | 2304x3456 | 7.9626 | 100 | 7 | 36.2822 | 27.5617 | 70.4121 | 14.2021 | 14717961 |
| rattle | 3168x4752 | 15.0543 | 50 | 5 | 5.0928 | 196.3545 | 7.0018 | 142.8210 | 3609617 |
| rattle | 3168x4752 | 15.0543 | 75 | 5 | 5.3490 | 186.9516 | 7.4736 | 133.8042 | 4530255 |
| rattle | 3168x4752 | 15.0543 | 90 | 5 | 5.8894 | 169.7975 | 8.3408 | 119.8925 | 6489475 |
| rattle | 3168x4752 | 15.0543 | 95 | 5 | 6.4794 | 154.3345 | 9.1441 | 109.3596 | 8638277 |
| rattle | 3168x4752 | 15.0543 | 100 | 5 | 8.5212 | 117.3549 | 11.3451 | 88.1440 | 15232058 |
| cpp | 3168x4752 | 15.0543 | 50 | 5 | 28.6589 | 34.8932 | 60.5736 | 16.5088 | 3040654 |
| cpp | 3168x4752 | 15.0543 | 75 | 5 | 29.2783 | 34.1550 | 61.3238 | 16.3069 | 4541345 |
| cpp | 3168x4752 | 15.0543 | 90 | 5 | 30.2054 | 33.1066 | 62.6514 | 15.9613 | 7677339 |
| cpp | 3168x4752 | 15.0543 | 95 | 5 | 31.2830 | 31.9663 | 64.0147 | 15.6214 | 10989184 |
| cpp | 3168x4752 | 15.0543 | 100 | 5 | 35.7255 | 27.9912 | 71.1715 | 14.0506 | 24661462 |
| rattle | 4472x6708 | 29.9982 | 50 | 3 | 4.8879 | 204.5863 | 8.0492 | 124.2362 | 6676392 |
| rattle | 4472x6708 | 29.9982 | 75 | 3 | 5.2642 | 189.9612 | 8.5543 | 116.9008 | 8485420 |
| rattle | 4472x6708 | 29.9982 | 90 | 3 | 5.6774 | 176.1366 | 9.1371 | 109.4434 | 11419405 |
| rattle | 4472x6708 | 29.9982 | 95 | 3 | 6.1128 | 163.5912 | 9.9037 | 100.9727 | 14582334 |
| rattle | 4472x6708 | 29.9982 | 100 | 3 | 6.9978 | 142.9029 | 11.2855 | 88.6095 | 22530457 |
| cpp | 4472x6708 | 29.9982 | 50 | 3 | 28.3543 | 35.2681 | 59.5537 | 16.7916 | 5127190 |
| cpp | 4472x6708 | 29.9982 | 75 | 3 | 28.9081 | 34.5924 | 60.6420 | 16.4902 | 8028203 |
| cpp | 4472x6708 | 29.9982 | 90 | 3 | 29.4986 | 33.9000 | 61.1842 | 16.3441 | 12112448 |
| cpp | 4472x6708 | 29.9982 | 95 | 3 | 29.8066 | 33.5496 | 62.1865 | 16.0807 | 15790245 |
| cpp | 4472x6708 | 29.9982 | 100 | 3 | 32.7763 | 30.5098 | 67.2117 | 14.8784 | 32231656 |

## Pure-Rattle JPEG codec matrix at q90

Standalone pure-Rattle baseline JPEG codec only (no UltraHDR), q90, independent
of the size × q sweeps above: sizes 512×512, 2048×2048, 6000×5000; profiles
gray/4:2:0/4:4:4 encode+decode and 4:2:2/4:4:0 decode-only (the pure encoder
implements gray/4:2:0/4:4:4 only); content gradient, dense fill
(`byte[i]=(i*37+11) mod 256`) and real photo resized bilinearly to each size.
15 interleaved pinned-core rounds; 5/3/2 timed calls after warm-up at
512/2048/6000. All 72 rows: `field_diffs=0, missing=0`, `bad=0`, `valid=1`.
This is our encoder/decoder only; no external codec appears in these rows.

#### grad content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.9731 | 3.0085 | 0.7794 | 0.7886 | 147280 |
| encode | 420 | 4.4674 | 4.5062 | 1.1711 | 1.1813 | 208931 |
| encode | 444 | 8.2371 | 8.2827 | 2.1593 | 2.1713 | 397042 |
| decode | gray | 2.7671 | 2.7718 | 0.7254 | 0.7266 | 147280 |
| decode | 420 | 6.4597 | 6.4893 | 1.6934 | 1.7011 | 208931 |
| decode | 444 | 11.7754 | 11.8174 | 3.0868 | 3.0979 | 397042 |
| decode | 422 | 8.4503 | 8.4919 | 2.2152 | 2.2261 | 273470 |
| decode | 440 | 8.1870 | 8.2182 | 2.1462 | 2.1544 | 268160 |

#### grad content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.9656 | 2.9749 | 12.4386 | 12.4777 | 2351432 |
| encode | 420 | 4.3370 | 4.3522 | 18.1905 | 18.2544 | 3333549 |
| encode | 444 | 7.9981 | 8.0153 | 33.5465 | 33.6187 | 6343812 |
| decode | gray | 2.7335 | 2.7387 | 11.4651 | 11.4870 | 2351432 |
| decode | 420 | 6.1919 | 6.2231 | 25.9705 | 26.1017 | 3333549 |
| decode | 444 | 11.6937 | 11.7597 | 49.0469 | 49.3237 | 6343812 |
| decode | 422 | 8.2414 | 8.3025 | 34.5670 | 34.8233 | 4366721 |
| decode | 440 | 8.2497 | 8.2868 | 34.6017 | 34.7574 | 4281392 |

#### grad content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.0248 | 3.0467 | 90.7452 | 91.4012 | 16816615 |
| encode | 420 | 4.2473 | 4.2620 | 127.4202 | 127.8608 | 23863362 |
| encode | 444 | 7.9668 | 7.9938 | 239.0041 | 239.8125 | 45369689 |
| decode | gray | 2.7664 | 2.7745 | 82.9931 | 83.2364 | 16816615 |
| decode | 420 | 7.1390 | 7.1557 | 214.1687 | 214.6719 | 23863362 |
| decode | 444 | 12.4164 | 12.4476 | 372.4915 | 373.4268 | 45369689 |
| decode | 422 | 8.8549 | 8.8807 | 265.6472 | 266.4197 | 31230889 |
| decode | 440 | 8.9280 | 8.9434 | 267.8409 | 268.3006 | 30636278 |

#### dense content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 1.5749 | 1.6243 | 0.4129 | 0.4258 | 80586 |
| encode | 420 | 2.2020 | 2.2323 | 0.5772 | 0.5852 | 105748 |
| encode | 444 | 3.4395 | 3.4561 | 0.9017 | 0.9060 | 206127 |
| decode | gray | 0.9003 | 0.9094 | 0.2360 | 0.2384 | 80586 |
| decode | 420 | 2.1177 | 2.1387 | 0.5551 | 0.5607 | 105748 |
| decode | 444 | 3.4313 | 3.4497 | 0.8995 | 0.9043 | 206127 |
| decode | 422 | 2.4853 | 2.5425 | 0.6515 | 0.6665 | 111217 |
| decode | 440 | 2.3882 | 2.4225 | 0.6260 | 0.6350 | 115250 |

#### dense content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 1.5381 | 1.5540 | 6.4513 | 6.5178 | 1284426 |
| encode | 420 | 2.2424 | 2.2545 | 9.4052 | 9.4562 | 1682548 |
| encode | 444 | 3.4835 | 3.5034 | 14.6110 | 14.6945 | 3288687 |
| decode | gray | 0.8807 | 0.8828 | 3.6938 | 3.7026 | 1284426 |
| decode | 420 | 2.0845 | 2.0934 | 8.7430 | 8.7803 | 1682548 |
| decode | 444 | 3.6431 | 3.6808 | 15.2803 | 15.4383 | 3288687 |
| decode | 422 | 2.5691 | 2.6195 | 10.7757 | 10.9869 | 1770097 |
| decode | 440 | 2.4922 | 2.5212 | 10.4529 | 10.5747 | 1834610 |

#### dense content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.6366 | 3.6736 | 109.0987 | 110.2072 | 22282827 |
| encode | 420 | 3.2217 | 3.2264 | 96.6521 | 96.7921 | 21999379 |
| encode | 444 | 6.5668 | 6.6061 | 197.0028 | 198.1820 | 49653123 |
| decode | gray | 3.5613 | 3.5673 | 106.8383 | 107.0180 | 22282827 |
| decode | 420 | 5.8374 | 5.8478 | 175.1223 | 175.4342 | 21999379 |
| decode | 444 | 10.7647 | 10.7951 | 322.9405 | 323.8524 | 49653123 |
| decode | 422 | 7.4527 | 7.4762 | 223.5799 | 224.2868 | 30470001 |
| decode | 440 | 7.1479 | 7.1602 | 214.4367 | 214.8057 | 29312079 |

#### real content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.5111 | 3.5443 | 0.9204 | 0.9291 | 152180 |
| encode | 420 | 4.2780 | 4.3163 | 1.1215 | 1.1315 | 181658 |
| encode | 444 | 6.9872 | 7.0115 | 1.8317 | 1.8380 | 284850 |
| decode | gray | 4.0288 | 4.0524 | 1.0561 | 1.0623 | 152180 |
| decode | 420 | 6.1585 | 6.1841 | 1.6144 | 1.6211 | 181658 |
| decode | 444 | 9.7795 | 9.8582 | 2.5636 | 2.5843 | 284850 |
| decode | 422 | 7.3561 | 7.4684 | 1.9284 | 1.9578 | 209545 |
| decode | 440 | 7.1801 | 7.2030 | 1.8822 | 1.8882 | 206281 |

#### real content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.8983 | 2.9056 | 12.1563 | 12.1871 | 1808282 |
| encode | 420 | 3.7666 | 3.7815 | 15.7983 | 15.8608 | 2212001 |
| encode | 444 | 5.7342 | 5.7631 | 24.0511 | 24.1722 | 3274134 |
| decode | gray | 3.2843 | 3.2902 | 13.7755 | 13.8000 | 1808282 |
| decode | 420 | 5.2181 | 5.2627 | 21.8864 | 22.0734 | 2212001 |
| decode | 444 | 8.1081 | 8.1571 | 34.0078 | 34.2133 | 3274134 |
| decode | 422 | 6.0786 | 6.1111 | 25.4956 | 25.6317 | 2359259 |
| decode | 440 | 5.9562 | 5.9996 | 24.9822 | 25.1643 | 2334358 |

#### real content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.3003 | 2.3023 | 69.0082 | 69.0676 | 8449016 |
| encode | 420 | 3.2165 | 3.2251 | 96.4960 | 96.7521 | 10834808 |
| encode | 444 | 4.8499 | 4.8568 | 145.4960 | 145.7025 | 16443632 |
| decode | gray | 2.4619 | 2.4704 | 73.8570 | 74.1117 | 8449016 |
| decode | 420 | 5.4245 | 5.4455 | 162.7363 | 163.3639 | 10834808 |
| decode | 444 | 7.6834 | 7.7019 | 230.5033 | 231.0579 | 16443632 |
| decode | 422 | 5.6241 | 5.6446 | 168.7226 | 169.3383 | 9941824 |
| decode | 440 | 5.5688 | 5.5832 | 167.0642 | 167.4953 | 9978935 |

## Data sources and reproduction

- Committed CSV data: `../notes/benchmatrix-perf.csv` (q90 codec matrix),
  `../notes/benchmatrix-jpeg-size-q.csv`, `../notes/benchmatrix-uhdr-size-q.csv`,
  `../notes/benchmatrix-sizes.csv`.
- Reproduce: `bench/matrix/run.sh` (q90 matrix),
  `bench/matrix/run_jpeg_size_q.sh`, `bench/matrix/run_uhdr_size_q.sh`,
  then `python3 bench/matrix/plot_curves.py`.
- Raw logs live under `/home/mgt/.hermes/cache/scratch/benchmatrix_5db0e14/`
  (not committed): `matrix_raw.txt` (1,080 rows), `jpeg_size_q_raw.txt`,
  `uhdr_size_q_raw.txt` (1,340 rows), with summaries in the same directory and
  recorded in `notes/perf-plan.md` §30.
- Build: `bazel build //bench/matrix:matrix_perf //bench/matrix:qperf
  //bench/matrix:uhdr_perf //bench/matrix:encperf` (Bazel 9.3.1, Rattle
  compiler at `../rattle/rattle`).

## Caveats and chronology

- **Load:** shared 12-vCPU x86-64 host, kernel 6.8.0-155-generic; absolute
  milliseconds/throughput move with load. Same-session interleaved pinned-core
  medians are the evidence; no absolute value is a hardware floor.
- **Round reduction:** big sizes use 3–7 rounds (not 15) as stated; all 15
  rounds are shown in the q90 matrix and for ≤2 MP in the size × q sweeps.
- **Same image:** all size × q points use one gallery photo downscaled; the
  downscale changes effective detail per size, so cross-size values are a
  throughput profile of the same content, not identical pixels.
- **Directional C++ baselines:** Google libultrahdr HDR pixel format/transfer
  and decode defaults differ; libjpeg-turbo conversion/upsampling internals
  differ. Inputs, size, q and profile are matched but streams are not
  bit-identical.
- **Decode-only profiles:** 4:2:2 and 4:4:0 have no pure-Rattle encoder claim.
- **History:** these measurements refresh the §26/§28 tables on HEAD `5db0e14`
  (2026-12-22, branch `syncbench2`) after the realenc3/realdec3 merges
  (#215/#216); historical detailed records remain in `notes/perf-plan.md`
  (§1–§29, new §30).
- **Fixture source:** the §28 scratch source pair was reused for this refresh
  (`benchmatrix_7e087bd/gallery-primary.jpg`, the q100 4:4:4 reconstruction of
  the retained SDR RGBA, and the lossless `gallery-primary.png`). All 14
  `sizes_fix/*.rgba` files and `notes/benchmatrix-sizes.csv` are bit-identical
  to §28 (`sha256sum` unchanged); all q90 matrix streams and all size × q
  stream lengths/checksums are identical to §28. The q90 `real`-content rows
  therefore use the same reconstructed JPEG source as §28 (which differs from
  §26 as noted there); both compared implementations consume the same bytes
  on every row.
- No `src/`, `specs/` or `proofs/` files were changed by this benchmark/docs
  task.
