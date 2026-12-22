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
passed with `field_diffs=0, missing=0` (`notes/perf-plan.md` §28).

## Size × quality comparison tables

#### Plain JPEG 4:2:0 — our Rattle vs libjpeg-turbo 2.1.5 C++ baseline

| Impl | Size | MP | q | Rounds | Enc med ns/px | Enc MP/s | Dec med ns/px | Dec MP/s | Stream bytes |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rattle | 448x672 | 0.3011 | 50 | 15 | 3.0159 | 331.5755 | 4.0150 | 249.0690 | 90791 |
| rattle | 448x672 | 0.3011 | 75 | 15 | 3.4171 | 292.6442 | 4.6442 | 215.3241 | 122195 |
| rattle | 448x672 | 0.3011 | 90 | 15 | 4.1307 | 242.0870 | 5.9471 | 168.1487 | 186085 |
| rattle | 448x672 | 0.3011 | 95 | 15 | 4.7665 | 209.7960 | 7.1285 | 140.2828 | 249827 |
| rattle | 448x672 | 0.3011 | 100 | 15 | 6.1354 | 162.9889 | 9.6337 | 103.8019 | 433815 |
| cpp | 448x672 | 0.3011 | 50 | 15 | 2.7943 | 357.8659 | 3.3210 | 301.1135 | 71574 |
| cpp | 448x672 | 0.3011 | 75 | 15 | 3.2781 | 305.0558 | 4.1925 | 238.5240 | 108813 |
| cpp | 448x672 | 0.3011 | 90 | 15 | 4.3004 | 232.5368 | 5.7528 | 173.8283 | 180241 |
| cpp | 448x672 | 0.3011 | 95 | 15 | 5.0746 | 197.0585 | 7.0086 | 142.6815 | 247214 |
| cpp | 448x672 | 0.3011 | 100 | 15 | 6.8073 | 146.9004 | 9.3886 | 106.5122 | 433483 |
| rattle | 816x1224 | 0.9988 | 50 | 15 | 3.0463 | 328.2686 | 3.9245 | 254.8124 | 293449 |
| rattle | 816x1224 | 0.9988 | 75 | 15 | 3.4058 | 293.6173 | 4.5362 | 220.4500 | 390398 |
| rattle | 816x1224 | 0.9988 | 90 | 15 | 4.1024 | 243.7590 | 5.7662 | 173.4243 | 590903 |
| rattle | 816x1224 | 0.9988 | 95 | 15 | 4.7145 | 212.1101 | 6.9301 | 144.2980 | 794743 |
| rattle | 816x1224 | 0.9988 | 100 | 15 | 6.1467 | 162.6898 | 9.3850 | 106.5530 | 1380989 |
| cpp | 816x1224 | 0.9988 | 50 | 15 | 2.7415 | 364.7686 | 3.1918 | 313.2996 | 224632 |
| cpp | 816x1224 | 0.9988 | 75 | 15 | 3.2681 | 305.9887 | 4.0057 | 249.6416 | 339861 |
| cpp | 816x1224 | 0.9988 | 90 | 15 | 4.2662 | 234.3992 | 5.4887 | 182.1928 | 565469 |
| cpp | 816x1224 | 0.9988 | 95 | 15 | 5.0210 | 199.1631 | 6.7570 | 147.9951 | 780986 |
| cpp | 816x1224 | 0.9988 | 100 | 15 | 6.9655 | 143.5650 | 9.2452 | 108.1639 | 1377708 |
| rattle | 1152x1728 | 1.9907 | 50 | 15 | 2.9730 | 336.3586 | 3.7544 | 266.3551 | 564325 |
| rattle | 1152x1728 | 1.9907 | 75 | 15 | 3.2990 | 303.1229 | 4.3209 | 231.4359 | 742638 |
| rattle | 1152x1728 | 1.9907 | 90 | 15 | 3.9521 | 253.0314 | 5.4968 | 181.9254 | 1115577 |
| rattle | 1152x1728 | 1.9907 | 95 | 15 | 4.5453 | 220.0091 | 6.6024 | 151.4596 | 1504472 |
| rattle | 1152x1728 | 1.9907 | 100 | 15 | 6.0134 | 166.2945 | 9.0372 | 110.6534 | 2622227 |
| cpp | 1152x1728 | 1.9907 | 50 | 15 | 2.6684 | 374.7622 | 3.0527 | 327.5827 | 421918 |
| cpp | 1152x1728 | 1.9907 | 75 | 15 | 3.1804 | 314.4262 | 3.7945 | 263.5403 | 633762 |
| cpp | 1152x1728 | 1.9907 | 90 | 15 | 4.1361 | 241.7721 | 5.2003 | 192.2975 | 1058628 |
| cpp | 1152x1728 | 1.9907 | 95 | 15 | 4.8731 | 205.2102 | 6.4731 | 154.4846 | 1474506 |
| cpp | 1152x1728 | 1.9907 | 100 | 15 | 6.8956 | 145.0200 | 9.0581 | 110.3985 | 2618518 |
| rattle | 1632x2448 | 3.9951 | 50 | 7 | 2.9324 | 341.0192 | 3.6547 | 273.6230 | 1080270 |
| rattle | 1632x2448 | 3.9951 | 75 | 7 | 3.2292 | 309.6732 | 4.1641 | 240.1451 | 1401276 |
| rattle | 1632x2448 | 3.9951 | 90 | 7 | 3.8526 | 259.5668 | 5.2553 | 190.2825 | 2079033 |
| rattle | 1632x2448 | 3.9951 | 95 | 7 | 4.4320 | 225.6328 | 6.2950 | 158.8552 | 2803055 |
| rattle | 1632x2448 | 3.9951 | 100 | 7 | 5.9822 | 167.1616 | 8.7174 | 114.7125 | 4916517 |
| cpp | 1632x2448 | 3.9951 | 50 | 7 | 2.6573 | 376.3259 | 2.8979 | 345.0757 | 776106 |
| cpp | 1632x2448 | 3.9951 | 75 | 7 | 3.0993 | 322.6543 | 3.5687 | 280.2130 | 1155690 |
| cpp | 1632x2448 | 3.9951 | 90 | 7 | 3.8302 | 261.0842 | 4.8586 | 205.8207 | 1934865 |
| cpp | 1632x2448 | 3.9951 | 95 | 7 | 4.7288 | 211.4711 | 6.0776 | 164.5388 | 2724742 |
| cpp | 1632x2448 | 3.9951 | 100 | 7 | 6.8891 | 145.1575 | 8.8305 | 113.2438 | 4907137 |
| rattle | 2304x3456 | 7.9626 | 50 | 7 | 2.9023 | 344.5517 | 3.5318 | 283.1406 | 2027091 |
| rattle | 2304x3456 | 7.9626 | 75 | 7 | 3.1804 | 314.4291 | 4.0083 | 249.4843 | 2583712 |
| rattle | 2304x3456 | 7.9626 | 90 | 7 | 3.7390 | 267.4528 | 4.9824 | 200.7074 | 3774261 |
| rattle | 2304x3456 | 7.9626 | 95 | 7 | 4.2639 | 234.5265 | 5.9728 | 167.4258 | 5074311 |
| rattle | 2304x3456 | 7.9626 | 100 | 7 | 5.7906 | 172.6930 | 8.2740 | 120.8610 | 8950247 |
| cpp | 2304x3456 | 7.9626 | 50 | 7 | 2.5758 | 388.2283 | 2.7213 | 367.4755 | 1376426 |
| cpp | 2304x3456 | 7.9626 | 75 | 7 | 2.8828 | 346.8887 | 3.2959 | 303.4119 | 2034814 |
| cpp | 2304x3456 | 7.9626 | 90 | 7 | 3.6176 | 276.4240 | 4.4483 | 224.8046 | 3419149 |
| cpp | 2304x3456 | 7.9626 | 95 | 7 | 4.4795 | 223.2373 | 5.6096 | 178.2645 | 4865586 |
| cpp | 2304x3456 | 7.9626 | 100 | 7 | 6.7391 | 148.3874 | 8.4789 | 117.9402 | 8926798 |
| rattle | 3168x4752 | 15.0543 | 50 | 5 | 2.8539 | 350.3997 | 3.3959 | 294.4715 | 3583761 |
| rattle | 3168x4752 | 15.0543 | 75 | 5 | 3.0988 | 322.7103 | 3.8428 | 260.2302 | 4503047 |
| rattle | 3168x4752 | 15.0543 | 90 | 5 | 3.5925 | 278.3615 | 4.7128 | 212.1860 | 6459999 |
| rattle | 3168x4752 | 15.0543 | 95 | 5 | 4.0761 | 245.3309 | 5.5448 | 180.3482 | 8606630 |
| rattle | 3168x4752 | 15.0543 | 100 | 5 | 5.5937 | 178.7737 | 7.7729 | 128.6523 | 15195036 |
| cpp | 3168x4752 | 15.0543 | 50 | 5 | 2.4853 | 402.3688 | 2.5331 | 394.7762 | 2275259 |
| cpp | 3168x4752 | 15.0543 | 75 | 5 | 2.7565 | 362.7727 | 3.0493 | 327.9428 | 3358601 |
| cpp | 3168x4752 | 15.0543 | 90 | 5 | 3.4370 | 290.9506 | 4.0512 | 246.8392 | 5655542 |
| cpp | 3168x4752 | 15.0543 | 95 | 5 | 3.9975 | 250.1575 | 5.0825 | 196.7544 | 8081662 |
| cpp | 3168x4752 | 15.0543 | 100 | 5 | 6.1058 | 163.7775 | 8.0253 | 124.6057 | 15144295 |
| rattle | 4472x6708 | 29.9982 | 50 | 3 | 2.7043 | 369.7830 | 3.3072 | 302.3734 | 6621519 |
| rattle | 4472x6708 | 29.9982 | 75 | 3 | 2.9420 | 339.9082 | 3.8231 | 261.5681 | 8425083 |
| rattle | 4472x6708 | 29.9982 | 90 | 3 | 3.2748 | 305.3585 | 4.3828 | 228.1641 | 11349905 |
| rattle | 4472x6708 | 29.9982 | 95 | 3 | 3.6526 | 273.7781 | 5.1150 | 195.5039 | 14504026 |
| rattle | 4472x6708 | 29.9982 | 100 | 3 | 4.5309 | 220.7089 | 6.5309 | 153.1189 | 22429788 |
| cpp | 4472x6708 | 29.9982 | 50 | 3 | 2.3360 | 428.0877 | 2.3294 | 429.2920 | 3818783 |
| cpp | 4472x6708 | 29.9982 | 75 | 3 | 2.7145 | 368.3962 | 2.8877 | 346.2940 | 5954943 |
| cpp | 4472x6708 | 29.9982 | 90 | 3 | 3.1304 | 319.4503 | 3.5514 | 281.5770 | 9241059 |
| cpp | 4472x6708 | 29.9982 | 95 | 3 | 3.4348 | 291.1339 | 4.2376 | 235.9805 | 12565220 |
| cpp | 4472x6708 | 29.9982 | 100 | 3 | 4.8591 | 205.8000 | 6.5040 | 153.7518 | 22215222 |

#### UltraHDR — our Rattle vs Google libultrahdr (C++)

| Impl | Size | MP | q | Rounds | Enc med ns/px | Enc MP/s | Dec med ns/px | Dec MP/s | Stream bytes |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rattle | 448x672 | 0.3011 | 50 | 15 | 5.4794 | 182.5007 | 6.6346 | 150.7250 | 93323 |
| rattle | 448x672 | 0.3011 | 75 | 15 | 5.8780 | 170.1258 | 7.2822 | 137.3218 | 124747 |
| rattle | 448x672 | 0.3011 | 90 | 15 | 6.7337 | 148.5057 | 8.5419 | 117.0705 | 188664 |
| rattle | 448x672 | 0.3011 | 95 | 15 | 7.3775 | 135.5473 | 9.7040 | 103.0501 | 252430 |
| rattle | 448x672 | 0.3011 | 100 | 15 | 8.7603 | 114.1516 | 12.2475 | 81.6491 | 436487 |
| cpp | 448x672 | 0.3011 | 50 | 15 | 28.0366 | 35.6677 | 60.9416 | 16.4092 | 95347 |
| cpp | 448x672 | 0.3011 | 75 | 15 | 29.0343 | 34.4420 | 62.4191 | 16.0207 | 148545 |
| cpp | 448x672 | 0.3011 | 90 | 15 | 30.5155 | 32.7702 | 64.9960 | 15.3856 | 265721 |
| cpp | 448x672 | 0.3011 | 95 | 15 | 32.3946 | 30.8693 | 66.7392 | 14.9837 | 385137 |
| cpp | 448x672 | 0.3011 | 100 | 15 | 37.0195 | 27.0128 | 73.3131 | 13.6401 | 776360 |
| rattle | 816x1224 | 0.9988 | 50 | 15 | 5.4236 | 184.3798 | 6.5712 | 152.1795 | 297070 |
| rattle | 816x1224 | 0.9988 | 75 | 15 | 5.7662 | 173.4244 | 7.1371 | 140.1128 | 394067 |
| rattle | 816x1224 | 0.9988 | 90 | 15 | 6.4888 | 154.1114 | 8.3818 | 119.3054 | 594647 |
| rattle | 816x1224 | 0.9988 | 95 | 15 | 7.1392 | 140.0709 | 9.5427 | 104.7917 | 798557 |
| rattle | 816x1224 | 0.9988 | 100 | 15 | 8.7297 | 114.5513 | 11.9931 | 83.3812 | 1384993 |
| cpp | 816x1224 | 0.9988 | 50 | 15 | 28.7517 | 34.7806 | 61.4762 | 16.2665 | 296837 |
| cpp | 816x1224 | 0.9988 | 75 | 15 | 29.5378 | 33.8549 | 62.7648 | 15.9325 | 459675 |
| cpp | 816x1224 | 0.9988 | 90 | 15 | 31.1512 | 32.1015 | 65.0948 | 15.3622 | 814060 |
| cpp | 816x1224 | 0.9988 | 95 | 15 | 33.0909 | 30.2198 | 67.2675 | 14.8660 | 1182422 |
| cpp | 816x1224 | 0.9988 | 100 | 15 | 38.0851 | 26.2570 | 73.3099 | 13.6407 | 2422427 |
| rattle | 1152x1728 | 1.9907 | 50 | 15 | 5.3232 | 187.8564 | 6.3727 | 156.9194 | 569335 |
| rattle | 1152x1728 | 1.9907 | 75 | 15 | 5.6380 | 177.3686 | 6.8778 | 145.3963 | 747762 |
| rattle | 1152x1728 | 1.9907 | 90 | 15 | 6.5004 | 153.8358 | 8.0540 | 124.1616 | 1120899 |
| rattle | 1152x1728 | 1.9907 | 95 | 15 | 6.9890 | 143.0822 | 9.1509 | 109.2783 | 1509984 |
| rattle | 1152x1728 | 1.9907 | 100 | 15 | 8.6575 | 115.5070 | 11.6022 | 86.1906 | 2628204 |
| cpp | 1152x1728 | 1.9907 | 50 | 15 | 29.0028 | 34.4794 | 61.3108 | 16.3103 | 557647 |
| cpp | 1152x1728 | 1.9907 | 75 | 15 | 29.7007 | 33.6693 | 62.5979 | 15.9750 | 854787 |
| cpp | 1152x1728 | 1.9907 | 90 | 15 | 31.1294 | 32.1240 | 64.7021 | 15.4554 | 1498200 |
| cpp | 1152x1728 | 1.9907 | 95 | 15 | 32.8693 | 30.4235 | 66.7508 | 14.9811 | 2176736 |
| cpp | 1152x1728 | 1.9907 | 100 | 15 | 38.0643 | 26.2713 | 72.9956 | 13.6995 | 4530409 |
| rattle | 1632x2448 | 3.9951 | 50 | 7 | 5.2749 | 189.5786 | 6.4600 | 154.7977 | 1088537 |
| rattle | 1632x2448 | 3.9951 | 75 | 7 | 5.6095 | 178.2678 | 6.9659 | 143.5563 | 1409813 |
| rattle | 1632x2448 | 3.9951 | 90 | 7 | 6.2746 | 159.3733 | 8.0590 | 124.0843 | 2088027 |
| rattle | 1632x2448 | 3.9951 | 95 | 7 | 6.8812 | 145.3242 | 9.1238 | 109.6037 | 2812486 |
| rattle | 1632x2448 | 3.9951 | 100 | 7 | 8.6610 | 115.4596 | 11.5035 | 86.9304 | 4927021 |
| cpp | 1632x2448 | 3.9951 | 50 | 7 | 29.0547 | 34.4178 | 60.7996 | 16.4475 | 1029746 |
| cpp | 1632x2448 | 3.9951 | 75 | 7 | 29.7190 | 33.6485 | 61.9570 | 16.1402 | 1559545 |
| cpp | 1632x2448 | 3.9951 | 90 | 7 | 31.1035 | 32.1507 | 63.7577 | 15.6844 | 2694885 |
| cpp | 1632x2448 | 3.9951 | 95 | 7 | 32.3409 | 30.9206 | 65.5251 | 15.2613 | 3904450 |
| cpp | 1632x2448 | 3.9951 | 100 | 7 | 37.1791 | 26.8968 | 71.9972 | 13.8894 | 8299198 |
| rattle | 2304x3456 | 7.9626 | 50 | 7 | 5.2153 | 191.7419 | 6.3089 | 158.5067 | 2041316 |
| rattle | 2304x3456 | 7.9626 | 75 | 7 | 5.4894 | 182.1676 | 6.7727 | 147.6513 | 2598564 |
| rattle | 2304x3456 | 7.9626 | 90 | 7 | 6.0872 | 164.2783 | 7.7406 | 129.1896 | 3790114 |
| rattle | 2304x3456 | 7.9626 | 95 | 7 | 6.6471 | 150.4423 | 8.6817 | 115.1842 | 5091175 |
| rattle | 2304x3456 | 7.9626 | 100 | 7 | 8.7246 | 114.6183 | 11.0301 | 90.6611 | 8969659 |
| cpp | 2304x3456 | 7.9626 | 50 | 7 | 28.8430 | 34.6705 | 60.5253 | 16.5220 | 1832233 |
| cpp | 2304x3456 | 7.9626 | 75 | 7 | 29.5901 | 33.7951 | 61.4111 | 16.2837 | 2748551 |
| cpp | 2304x3456 | 7.9626 | 90 | 7 | 30.8459 | 32.4193 | 62.8666 | 15.9067 | 4688828 |
| cpp | 2304x3456 | 7.9626 | 95 | 7 | 31.8570 | 31.3903 | 64.4150 | 15.5243 | 6756512 |
| cpp | 2304x3456 | 7.9626 | 100 | 7 | 36.3939 | 27.4771 | 70.5693 | 14.1705 | 14717961 |
| rattle | 3168x4752 | 15.0543 | 50 | 5 | 5.1720 | 193.3496 | 7.0837 | 141.1696 | 3609617 |
| rattle | 3168x4752 | 15.0543 | 75 | 5 | 5.4293 | 184.1842 | 7.5228 | 132.9287 | 4530255 |
| rattle | 3168x4752 | 15.0543 | 90 | 5 | 5.9628 | 167.7066 | 8.3709 | 119.4615 | 6489475 |
| rattle | 3168x4752 | 15.0543 | 95 | 5 | 6.5861 | 151.8352 | 9.2106 | 108.5702 | 8638277 |
| rattle | 3168x4752 | 15.0543 | 100 | 5 | 8.4708 | 118.0530 | 11.4452 | 87.3726 | 15232058 |
| cpp | 3168x4752 | 15.0543 | 50 | 5 | 28.7233 | 34.8150 | 60.5565 | 16.5135 | 3040654 |
| cpp | 3168x4752 | 15.0543 | 75 | 5 | 29.3962 | 34.0181 | 61.4111 | 16.2837 | 4541345 |
| cpp | 3168x4752 | 15.0543 | 90 | 5 | 30.2482 | 33.0599 | 62.6920 | 15.9510 | 7677339 |
| cpp | 3168x4752 | 15.0543 | 95 | 5 | 31.3474 | 31.9006 | 64.1215 | 15.5954 | 10989184 |
| cpp | 3168x4752 | 15.0543 | 100 | 5 | 35.8026 | 27.9309 | 71.1646 | 14.0519 | 24661462 |
| rattle | 4472x6708 | 29.9982 | 50 | 3 | 4.9490 | 202.0592 | 8.2134 | 121.7527 | 6676392 |
| rattle | 4472x6708 | 29.9982 | 75 | 3 | 5.3492 | 186.9429 | 8.6656 | 115.3989 | 8485420 |
| rattle | 4472x6708 | 29.9982 | 90 | 3 | 5.7584 | 173.6587 | 9.2917 | 107.6231 | 11419405 |
| rattle | 4472x6708 | 29.9982 | 95 | 3 | 6.2395 | 160.2682 | 10.0543 | 99.4602 | 14582334 |
| rattle | 4472x6708 | 29.9982 | 100 | 3 | 7.0657 | 141.5285 | 11.4076 | 87.6612 | 22530457 |
| cpp | 4472x6708 | 29.9982 | 50 | 3 | 28.5642 | 35.0089 | 59.7892 | 16.7254 | 5127190 |
| cpp | 4472x6708 | 29.9982 | 75 | 3 | 29.0415 | 34.4335 | 60.8405 | 16.4364 | 8028203 |
| cpp | 4472x6708 | 29.9982 | 90 | 3 | 29.4948 | 33.9042 | 61.3427 | 16.3018 | 12112448 |
| cpp | 4472x6708 | 29.9982 | 95 | 3 | 29.9122 | 33.4312 | 62.3455 | 16.0396 | 15790245 |
| cpp | 4472x6708 | 29.9982 | 100 | 3 | 32.8684 | 30.4244 | 67.2953 | 14.8599 | 32231656 |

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
| encode | gray | 2.8599 | 2.9180 | 0.7497 | 0.7649 | 147280 |
| encode | 420 | 4.5315 | 4.5470 | 1.1879 | 1.1920 | 208931 |
| encode | 444 | 8.2650 | 8.3023 | 2.1666 | 2.1764 | 397042 |
| decode | gray | 2.8068 | 2.8108 | 0.7358 | 0.7368 | 147280 |
| decode | 420 | 6.5272 | 6.5544 | 1.7111 | 1.7182 | 208931 |
| decode | 444 | 12.0148 | 12.0443 | 3.1496 | 3.1573 | 397042 |
| decode | 422 | 8.5125 | 8.5399 | 2.2315 | 2.2387 | 273470 |
| decode | 440 | 8.2549 | 8.3036 | 2.1640 | 2.1767 | 268160 |

#### grad content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.8339 | 2.8464 | 11.8863 | 11.9387 | 2351432 |
| encode | 420 | 4.2682 | 4.2924 | 17.9023 | 18.0037 | 3333549 |
| encode | 444 | 7.7940 | 7.8522 | 32.6903 | 32.9347 | 6343812 |
| decode | gray | 2.7654 | 2.7701 | 11.5988 | 11.6188 | 2351432 |
| decode | 420 | 6.2490 | 6.2741 | 26.2101 | 26.3156 | 3333549 |
| decode | 444 | 11.8702 | 11.9310 | 49.7871 | 50.0423 | 6343812 |
| decode | 422 | 8.3160 | 8.3478 | 34.8799 | 35.0132 | 4366721 |
| decode | 440 | 8.3482 | 8.3970 | 35.0149 | 35.2197 | 4281392 |

#### grad content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.9072 | 2.9199 | 87.2149 | 87.5985 | 16816615 |
| encode | 420 | 4.0500 | 4.0672 | 121.4989 | 122.0149 | 23863362 |
| encode | 444 | 7.6771 | 7.6931 | 230.3137 | 230.7930 | 45369689 |
| decode | gray | 2.7944 | 2.8026 | 83.8326 | 84.0785 | 16816615 |
| decode | 420 | 7.2098 | 7.2361 | 216.2946 | 217.0819 | 23863362 |
| decode | 444 | 12.6073 | 12.6423 | 378.2182 | 379.2705 | 45369689 |
| decode | 422 | 8.9271 | 8.9534 | 267.8139 | 268.6026 | 31230889 |
| decode | 440 | 9.0355 | 9.0659 | 271.0641 | 271.9782 | 30636278 |

#### dense content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 1.5568 | 1.5844 | 0.4081 | 0.4153 | 80586 |
| encode | 420 | 2.2444 | 2.2991 | 0.5884 | 0.6027 | 105748 |
| encode | 444 | 3.4568 | 3.5306 | 0.9062 | 0.9255 | 206127 |
| decode | gray | 0.9079 | 0.9161 | 0.2380 | 0.2401 | 80586 |
| decode | 420 | 2.1622 | 2.1795 | 0.5668 | 0.5713 | 105748 |
| decode | 444 | 3.4926 | 3.5454 | 0.9156 | 0.9294 | 206127 |
| decode | 422 | 2.5479 | 2.6019 | 0.6679 | 0.6821 | 111217 |
| decode | 440 | 2.4347 | 2.4508 | 0.6382 | 0.6425 | 115250 |

#### dense content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 1.5136 | 1.5188 | 6.3486 | 6.3703 | 1284426 |
| encode | 420 | 2.2877 | 2.3042 | 9.5952 | 9.6647 | 1682548 |
| encode | 444 | 3.5192 | 3.5295 | 14.7605 | 14.8038 | 3288687 |
| decode | gray | 0.8848 | 0.8942 | 3.7112 | 3.7507 | 1284426 |
| decode | 420 | 2.1140 | 2.1453 | 8.8669 | 8.9981 | 1682548 |
| decode | 444 | 3.7579 | 3.7883 | 15.7617 | 15.8893 | 3288687 |
| decode | 422 | 2.6117 | 2.6610 | 10.9544 | 11.1612 | 1770097 |
| decode | 440 | 2.5380 | 2.5579 | 10.6452 | 10.7288 | 1834610 |

#### dense content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.6082 | 3.6227 | 108.2461 | 108.6813 | 22282827 |
| encode | 420 | 3.1465 | 3.1517 | 94.3936 | 94.5509 | 21999379 |
| encode | 444 | 6.2486 | 6.2669 | 187.4582 | 188.0076 | 49653123 |
| decode | gray | 3.5857 | 3.5922 | 107.5703 | 107.7649 | 22282827 |
| decode | 420 | 5.8976 | 5.9155 | 176.9274 | 177.4638 | 21999379 |
| decode | 444 | 10.8822 | 10.9130 | 326.4667 | 327.3899 | 49653123 |
| decode | 422 | 7.5232 | 7.5465 | 225.6959 | 226.3955 | 30470001 |
| decode | 440 | 7.2445 | 7.2665 | 217.3356 | 217.9957 | 29312079 |

#### real content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.4500 | 3.4909 | 0.9044 | 0.9151 | 152180 |
| encode | 420 | 4.3666 | 4.3845 | 1.1447 | 1.1494 | 181658 |
| encode | 444 | 7.0422 | 7.1000 | 1.8461 | 1.8612 | 284850 |
| decode | gray | 4.1182 | 4.1528 | 1.0796 | 1.0886 | 152180 |
| decode | 420 | 6.1955 | 6.2381 | 1.6241 | 1.6353 | 181658 |
| decode | 444 | 10.0133 | 10.0789 | 2.6249 | 2.6421 | 284850 |
| decode | 422 | 7.4052 | 7.5217 | 1.9412 | 1.9718 | 209545 |
| decode | 440 | 7.2601 | 7.3081 | 1.9032 | 1.9158 | 206281 |

#### real content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.8689 | 2.8745 | 12.0331 | 12.0566 | 1808282 |
| encode | 420 | 3.8491 | 3.8623 | 16.1443 | 16.1999 | 2212001 |
| encode | 444 | 5.8486 | 5.8737 | 24.5307 | 24.6360 | 3274134 |
| decode | gray | 3.3607 | 3.3699 | 14.0958 | 14.1343 | 1808282 |
| decode | 420 | 5.2888 | 5.3125 | 22.1829 | 22.2822 | 2212001 |
| decode | 444 | 8.2799 | 8.3478 | 34.7286 | 35.0133 | 3274134 |
| decode | 422 | 6.1479 | 6.1823 | 25.7860 | 25.9305 | 2359259 |
| decode | 440 | 6.0965 | 6.1520 | 25.5707 | 25.8035 | 2334358 |

#### real content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.2846 | 2.2876 | 68.5381 | 68.6279 | 8449016 |
| encode | 420 | 3.2950 | 3.3036 | 98.8510 | 99.1094 | 10834808 |
| encode | 444 | 4.9279 | 4.9361 | 147.8374 | 148.0832 | 16443632 |
| decode | gray | 2.5408 | 2.5461 | 76.2250 | 76.3831 | 8449016 |
| decode | 420 | 5.5232 | 5.5430 | 165.6945 | 166.2895 | 10834808 |
| decode | 444 | 7.9048 | 7.9278 | 237.1433 | 237.8343 | 16443632 |
| decode | 422 | 5.7272 | 5.7491 | 171.8155 | 172.4739 | 9941824 |
| decode | 440 | 5.7073 | 5.7317 | 171.2185 | 171.9517 | 9978935 |

## Data sources and reproduction

- Committed CSV data: `../notes/benchmatrix-perf.csv` (q90 codec matrix),
  `../notes/benchmatrix-jpeg-size-q.csv`, `../notes/benchmatrix-uhdr-size-q.csv`,
  `../notes/benchmatrix-sizes.csv`.
- Reproduce: `bench/matrix/run.sh` (q90 matrix),
  `bench/matrix/run_jpeg_size_q.sh`, `bench/matrix/run_uhdr_size_q.sh`,
  then `python3 bench/matrix/plot_curves.py`.
- Raw logs live under `/home/mgt/.hermes/cache/scratch/benchmatrix_7e087bd/`
  (not committed): `matrix_raw.txt` (1,080 rows), `jpeg_size_q_raw.txt`,
  `uhdr_size_q_raw.txt` (1,340 rows), with summaries in the same directory and
  recorded in `notes/perf-plan.md` §28.
- Build: `bazel build //bench/matrix:matrix_perf //bench/matrix:qperf
  //bench/matrix:uhdr_perf` (Bazel 9.3.1, Rattle compiler at `../rattle/rattle`).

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
- **History:** these measurements refresh the §26 tables on HEAD `7e087bd`
  (2026-12-22, branch `syncbench`) after the real-photo encoder/decoder merges;
  historical detailed records remain in `notes/perf-plan.md` (§1–§27, new §28).
- **Fixture source:** the scratch copy of `gallery-primary.jpg` was no longer
  present, so the refresh regenerated it from the retained 4472×6708 SDR RGBA
  (lossless PNG: all seven size fixtures are bit-identical to §26; q100 4:4:4
  JPEG for the q90 `real` content: pixels differ by ≤4/255, mean 0.10, so
  those stream lengths/checksums differ slightly from §26). Size × q streams
  are bit-identical to §26.
- No `src/`, `specs/` or `proofs/` files were changed by this benchmark/docs
  task.
