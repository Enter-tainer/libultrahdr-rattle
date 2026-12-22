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
passed with `field_diffs=0, missing=0` (`notes/perf-plan.md` §32).

## Size × quality comparison tables

#### Plain JPEG 4:2:0 — our Rattle vs libjpeg-turbo 2.1.5 C++ baseline

| Impl | Size | MP | q | Rounds | Enc med ns/px | Enc MP/s | Dec med ns/px | Dec MP/s | Stream bytes |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rattle | 448x672 | 0.3011 | 50 | 15 | 2.8996 | 344.8805 | 3.7905 | 263.8203 | 90791 |
| rattle | 448x672 | 0.3011 | 75 | 15 | 3.2044 | 312.0683 | 4.4083 | 226.8473 | 122195 |
| rattle | 448x672 | 0.3011 | 90 | 15 | 3.8556 | 259.3657 | 5.6754 | 176.1999 | 186085 |
| rattle | 448x672 | 0.3011 | 95 | 15 | 4.4655 | 223.9413 | 6.8201 | 146.6244 | 249827 |
| rattle | 448x672 | 0.3011 | 100 | 15 | 5.5593 | 179.8804 | 9.2968 | 107.5636 | 433815 |
| cpp | 448x672 | 0.3011 | 50 | 15 | 2.7956 | 357.7001 | 3.3089 | 302.2111 | 71574 |
| cpp | 448x672 | 0.3011 | 75 | 15 | 3.2956 | 303.4376 | 4.1839 | 239.0111 | 108813 |
| cpp | 448x672 | 0.3011 | 90 | 15 | 4.3022 | 232.4392 | 5.7486 | 173.9543 | 180241 |
| cpp | 448x672 | 0.3011 | 95 | 15 | 5.0529 | 197.9048 | 7.0404 | 142.0365 | 247214 |
| cpp | 448x672 | 0.3011 | 100 | 15 | 6.8919 | 145.0980 | 9.3959 | 106.4299 | 433483 |
| rattle | 816x1224 | 0.9988 | 50 | 15 | 2.9406 | 340.0645 | 3.6434 | 274.4691 | 293449 |
| rattle | 816x1224 | 0.9988 | 75 | 15 | 3.2442 | 308.2461 | 4.2258 | 236.6438 | 390398 |
| rattle | 816x1224 | 0.9988 | 90 | 15 | 3.8615 | 258.9669 | 5.4480 | 183.5536 | 590903 |
| rattle | 816x1224 | 0.9988 | 95 | 15 | 4.4626 | 224.0864 | 6.5972 | 151.5805 | 794743 |
| rattle | 816x1224 | 0.9988 | 100 | 15 | 5.6718 | 176.3113 | 9.0256 | 110.7957 | 1380989 |
| cpp | 816x1224 | 0.9988 | 50 | 15 | 2.7602 | 362.2931 | 3.1854 | 313.9346 | 224632 |
| cpp | 816x1224 | 0.9988 | 75 | 15 | 3.2588 | 306.8592 | 4.0022 | 249.8606 | 339861 |
| cpp | 816x1224 | 0.9988 | 90 | 15 | 4.2656 | 234.4312 | 5.4864 | 182.2688 | 565469 |
| cpp | 816x1224 | 0.9988 | 95 | 15 | 5.0187 | 199.2553 | 6.7617 | 147.8911 | 780986 |
| cpp | 816x1224 | 0.9988 | 100 | 15 | 6.9658 | 143.5590 | 9.2488 | 108.1217 | 1377708 |
| rattle | 1152x1728 | 1.9907 | 50 | 15 | 2.8373 | 352.4441 | 3.5307 | 283.2274 | 564325 |
| rattle | 1152x1728 | 1.9907 | 75 | 15 | 3.1291 | 319.5808 | 4.0825 | 244.9506 | 742638 |
| rattle | 1152x1728 | 1.9907 | 90 | 15 | 3.7286 | 268.1994 | 5.2337 | 191.0691 | 1115577 |
| rattle | 1152x1728 | 1.9907 | 95 | 15 | 4.3043 | 232.3276 | 6.3349 | 157.8549 | 1504472 |
| rattle | 1152x1728 | 1.9907 | 100 | 15 | 5.5468 | 180.2826 | 8.7101 | 114.8093 | 2622227 |
| cpp | 1152x1728 | 1.9907 | 50 | 15 | 2.6963 | 370.8771 | 3.0529 | 327.5613 | 421918 |
| cpp | 1152x1728 | 1.9907 | 75 | 15 | 3.1726 | 315.1982 | 3.8028 | 262.9663 | 633762 |
| cpp | 1152x1728 | 1.9907 | 90 | 15 | 4.1559 | 240.6207 | 5.1990 | 192.3456 | 1058628 |
| cpp | 1152x1728 | 1.9907 | 95 | 15 | 4.8724 | 205.2357 | 6.4720 | 154.5124 | 1474506 |
| cpp | 1152x1728 | 1.9907 | 100 | 15 | 6.8680 | 145.6024 | 9.0512 | 110.4821 | 2618518 |
| rattle | 1632x2448 | 3.9951 | 50 | 7 | 2.8350 | 352.7398 | 3.4193 | 292.4602 | 1080270 |
| rattle | 1632x2448 | 3.9951 | 75 | 7 | 3.1049 | 322.0673 | 3.9307 | 254.4102 | 1401276 |
| rattle | 1632x2448 | 3.9951 | 90 | 7 | 3.6476 | 274.1526 | 5.0067 | 199.7334 | 2079033 |
| rattle | 1632x2448 | 3.9951 | 95 | 7 | 4.1771 | 239.3988 | 6.0326 | 165.7650 | 2803055 |
| rattle | 1632x2448 | 3.9951 | 100 | 7 | 5.5244 | 181.0150 | 8.3793 | 119.3411 | 4916517 |
| cpp | 1632x2448 | 3.9951 | 50 | 7 | 2.6442 | 378.1834 | 2.9052 | 344.2128 | 776106 |
| cpp | 1632x2448 | 3.9951 | 75 | 7 | 3.0863 | 324.0137 | 3.5532 | 281.4326 | 1155690 |
| cpp | 1632x2448 | 3.9951 | 90 | 7 | 3.8244 | 261.4757 | 4.8567 | 205.9003 | 1934865 |
| cpp | 1632x2448 | 3.9951 | 95 | 7 | 4.7138 | 212.1411 | 6.0837 | 164.3742 | 2724742 |
| cpp | 1632x2448 | 3.9951 | 100 | 7 | 7.0125 | 142.6029 | 8.8542 | 112.9402 | 4907137 |
| rattle | 2304x3456 | 7.9626 | 50 | 7 | 2.8188 | 354.7576 | 3.3205 | 301.1593 | 2027091 |
| rattle | 2304x3456 | 7.9626 | 75 | 7 | 3.0835 | 324.3078 | 3.7694 | 265.2920 | 2583712 |
| rattle | 2304x3456 | 7.9626 | 90 | 7 | 3.5374 | 282.6953 | 4.7365 | 211.1256 | 3774261 |
| rattle | 2304x3456 | 7.9626 | 95 | 7 | 4.0372 | 247.6940 | 5.6665 | 176.4749 | 5074311 |
| rattle | 2304x3456 | 7.9626 | 100 | 7 | 5.4466 | 183.6004 | 7.9632 | 125.5773 | 8950247 |
| cpp | 2304x3456 | 7.9626 | 50 | 7 | 2.5472 | 392.5884 | 2.7121 | 368.7173 | 1376426 |
| cpp | 2304x3456 | 7.9626 | 75 | 7 | 2.8778 | 347.4883 | 3.2879 | 304.1492 | 2034814 |
| cpp | 2304x3456 | 7.9626 | 90 | 7 | 3.5995 | 277.8158 | 4.4426 | 225.0955 | 3419149 |
| cpp | 2304x3456 | 7.9626 | 95 | 7 | 4.4565 | 224.3916 | 5.5938 | 178.7692 | 4865586 |
| cpp | 2304x3456 | 7.9626 | 100 | 7 | 6.7027 | 149.1938 | 8.4814 | 117.9049 | 8926798 |
| rattle | 3168x4752 | 15.0543 | 50 | 5 | 2.7791 | 359.8347 | 3.1815 | 314.3152 | 3583761 |
| rattle | 3168x4752 | 15.0543 | 75 | 5 | 3.0112 | 332.0954 | 3.6323 | 275.3102 | 4503047 |
| rattle | 3168x4752 | 15.0543 | 90 | 5 | 3.4271 | 291.7904 | 4.4395 | 225.2508 | 6459999 |
| rattle | 3168x4752 | 15.0543 | 95 | 5 | 3.8832 | 257.5207 | 5.2945 | 188.8737 | 8606630 |
| rattle | 3168x4752 | 15.0543 | 100 | 5 | 5.2785 | 189.4476 | 7.4988 | 133.3554 | 15195036 |
| cpp | 3168x4752 | 15.0543 | 50 | 5 | 2.4799 | 403.2494 | 2.5244 | 396.1402 | 2275259 |
| cpp | 3168x4752 | 15.0543 | 75 | 5 | 2.7624 | 362.0035 | 3.0369 | 329.2839 | 3358601 |
| cpp | 3168x4752 | 15.0543 | 90 | 5 | 3.4142 | 292.8930 | 4.0389 | 247.5934 | 5655542 |
| cpp | 3168x4752 | 15.0543 | 95 | 5 | 4.1822 | 239.1057 | 5.0839 | 196.6975 | 8081662 |
| cpp | 3168x4752 | 15.0543 | 100 | 5 | 6.0596 | 165.0276 | 8.0367 | 124.4291 | 15144295 |
| rattle | 4472x6708 | 29.9982 | 50 | 3 | 2.6360 | 379.3644 | 3.0745 | 325.2601 | 6621519 |
| rattle | 4472x6708 | 29.9982 | 75 | 3 | 2.8696 | 348.4793 | 3.5430 | 282.2502 | 8425083 |
| rattle | 4472x6708 | 29.9982 | 90 | 3 | 3.1443 | 318.0400 | 4.1371 | 241.7173 | 11349905 |
| rattle | 4472x6708 | 29.9982 | 95 | 3 | 3.5197 | 284.1126 | 4.8423 | 206.5136 | 14504026 |
| rattle | 4472x6708 | 29.9982 | 100 | 3 | 4.3323 | 230.8246 | 6.2072 | 161.1037 | 22429788 |
| cpp | 4472x6708 | 29.9982 | 50 | 3 | 2.4591 | 406.6454 | 2.3316 | 428.8821 | 3818783 |
| cpp | 4472x6708 | 29.9982 | 75 | 3 | 2.6925 | 371.4040 | 2.8862 | 346.4791 | 5954943 |
| cpp | 4472x6708 | 29.9982 | 90 | 3 | 3.1043 | 322.1307 | 3.5403 | 282.4628 | 9241059 |
| cpp | 4472x6708 | 29.9982 | 95 | 3 | 3.4208 | 292.3331 | 4.2351 | 236.1211 | 12565220 |
| cpp | 4472x6708 | 29.9982 | 100 | 3 | 4.8440 | 206.4430 | 6.5041 | 153.7490 | 22215222 |

#### UltraHDR — our Rattle vs Google libultrahdr (C++)

| Impl | Size | MP | q | Rounds | Enc med ns/px | Enc MP/s | Dec med ns/px | Dec MP/s | Stream bytes |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rattle | 448x672 | 0.3011 | 50 | 15 | 5.3897 | 185.5392 | 6.6157 | 151.1562 | 93323 |
| rattle | 448x672 | 0.3011 | 75 | 15 | 5.7020 | 175.3769 | 7.2396 | 138.1293 | 124747 |
| rattle | 448x672 | 0.3011 | 90 | 15 | 6.4614 | 154.7641 | 8.5474 | 116.9940 | 188664 |
| rattle | 448x672 | 0.3011 | 95 | 15 | 7.1218 | 140.4134 | 9.7132 | 102.9526 | 252430 |
| rattle | 448x672 | 0.3011 | 100 | 15 | 8.1355 | 122.9188 | 12.3035 | 81.2778 | 436487 |
| cpp | 448x672 | 0.3011 | 50 | 15 | 28.1149 | 35.5683 | 60.9934 | 16.3952 | 95347 |
| cpp | 448x672 | 0.3011 | 75 | 15 | 28.9223 | 34.5754 | 62.4314 | 16.0176 | 148545 |
| cpp | 448x672 | 0.3011 | 90 | 15 | 30.5681 | 32.7138 | 64.8653 | 15.4166 | 265721 |
| cpp | 448x672 | 0.3011 | 95 | 15 | 32.5566 | 30.7157 | 66.9158 | 14.9442 | 385137 |
| cpp | 448x672 | 0.3011 | 100 | 15 | 36.9730 | 27.0468 | 73.3711 | 13.6293 | 776360 |
| rattle | 816x1224 | 0.9988 | 50 | 15 | 5.3421 | 187.1919 | 6.5348 | 153.0271 | 297070 |
| rattle | 816x1224 | 0.9988 | 75 | 15 | 5.6088 | 178.2917 | 7.1283 | 140.2864 | 394067 |
| rattle | 816x1224 | 0.9988 | 90 | 15 | 6.3524 | 157.4214 | 8.3815 | 119.3107 | 594647 |
| rattle | 816x1224 | 0.9988 | 95 | 15 | 6.8939 | 145.0547 | 9.5350 | 104.8770 | 798557 |
| rattle | 816x1224 | 0.9988 | 100 | 15 | 8.1968 | 121.9984 | 12.0368 | 83.0785 | 1384993 |
| cpp | 816x1224 | 0.9988 | 50 | 15 | 28.7845 | 34.7409 | 61.5076 | 16.2582 | 296837 |
| cpp | 816x1224 | 0.9988 | 75 | 15 | 29.4793 | 33.9221 | 62.7257 | 15.9424 | 459675 |
| cpp | 816x1224 | 0.9988 | 90 | 15 | 31.2033 | 32.0479 | 65.0933 | 15.3626 | 814060 |
| cpp | 816x1224 | 0.9988 | 95 | 15 | 33.0575 | 30.2503 | 67.3096 | 14.8567 | 1182422 |
| cpp | 816x1224 | 0.9988 | 100 | 15 | 38.1222 | 26.2314 | 73.4034 | 13.6233 | 2422427 |
| rattle | 1152x1728 | 1.9907 | 50 | 15 | 5.3042 | 188.5308 | 6.3169 | 158.3054 | 569335 |
| rattle | 1152x1728 | 1.9907 | 75 | 15 | 5.5016 | 181.7656 | 6.8578 | 145.8194 | 747762 |
| rattle | 1152x1728 | 1.9907 | 90 | 15 | 6.3393 | 157.7458 | 8.0388 | 124.3959 | 1120899 |
| rattle | 1152x1728 | 1.9907 | 95 | 15 | 6.7237 | 148.7286 | 9.1458 | 109.3398 | 1509984 |
| rattle | 1152x1728 | 1.9907 | 100 | 15 | 8.2899 | 120.6280 | 11.6454 | 85.8707 | 2628204 |
| cpp | 1152x1728 | 1.9907 | 50 | 15 | 28.9386 | 34.5559 | 61.3743 | 16.2935 | 557647 |
| cpp | 1152x1728 | 1.9907 | 75 | 15 | 29.6599 | 33.7155 | 62.6228 | 15.9686 | 854787 |
| cpp | 1152x1728 | 1.9907 | 90 | 15 | 31.1653 | 32.0870 | 64.7056 | 15.4546 | 1498200 |
| cpp | 1152x1728 | 1.9907 | 95 | 15 | 32.9065 | 30.3891 | 66.7519 | 14.9808 | 2176736 |
| cpp | 1152x1728 | 1.9907 | 100 | 15 | 38.1756 | 26.1948 | 73.0391 | 13.6913 | 4530409 |
| rattle | 1632x2448 | 3.9951 | 50 | 7 | 5.2177 | 191.6564 | 6.4422 | 155.2253 | 1088537 |
| rattle | 1632x2448 | 3.9951 | 75 | 7 | 5.5199 | 181.1628 | 6.9314 | 144.2710 | 1409813 |
| rattle | 1632x2448 | 3.9951 | 90 | 7 | 6.1245 | 163.2789 | 8.0168 | 124.7374 | 2088027 |
| rattle | 1632x2448 | 3.9951 | 95 | 7 | 6.6045 | 151.4109 | 9.0720 | 110.2291 | 2812486 |
| rattle | 1632x2448 | 3.9951 | 100 | 7 | 8.2458 | 121.2738 | 11.5152 | 86.8417 | 4927021 |
| cpp | 1632x2448 | 3.9951 | 50 | 7 | 29.0599 | 34.4117 | 60.7929 | 16.4493 | 1029746 |
| cpp | 1632x2448 | 3.9951 | 75 | 7 | 29.6922 | 33.6789 | 61.8740 | 16.1619 | 1559545 |
| cpp | 1632x2448 | 3.9951 | 90 | 7 | 31.1160 | 32.1378 | 63.6445 | 15.7123 | 2694885 |
| cpp | 1632x2448 | 3.9951 | 95 | 7 | 32.3171 | 30.9433 | 65.5531 | 15.2548 | 3904450 |
| cpp | 1632x2448 | 3.9951 | 100 | 7 | 37.1022 | 26.9526 | 71.9041 | 13.9074 | 8299198 |
| rattle | 2304x3456 | 7.9626 | 50 | 7 | 5.1375 | 194.6484 | 6.2849 | 159.1124 | 2041316 |
| rattle | 2304x3456 | 7.9626 | 75 | 7 | 5.3691 | 186.2493 | 6.7299 | 148.5916 | 2598564 |
| rattle | 2304x3456 | 7.9626 | 90 | 7 | 5.9140 | 169.0913 | 7.7092 | 129.7150 | 3790114 |
| rattle | 2304x3456 | 7.9626 | 95 | 7 | 6.4312 | 155.4930 | 8.6659 | 115.3955 | 5091175 |
| rattle | 2304x3456 | 7.9626 | 100 | 7 | 8.3393 | 119.9141 | 11.0519 | 90.4825 | 8969659 |
| cpp | 2304x3456 | 7.9626 | 50 | 7 | 28.8679 | 34.6406 | 60.4877 | 16.5323 | 1832233 |
| cpp | 2304x3456 | 7.9626 | 75 | 7 | 29.5222 | 33.8728 | 61.3509 | 16.2997 | 2748551 |
| cpp | 2304x3456 | 7.9626 | 90 | 7 | 30.7787 | 32.4900 | 62.8222 | 15.9179 | 4688828 |
| cpp | 2304x3456 | 7.9626 | 95 | 7 | 31.7948 | 31.4517 | 64.3642 | 15.5366 | 6756512 |
| cpp | 2304x3456 | 7.9626 | 100 | 7 | 36.3250 | 27.5293 | 70.5416 | 14.1760 | 14717961 |
| rattle | 3168x4752 | 15.0543 | 50 | 5 | 5.0938 | 196.3154 | 7.0532 | 141.7787 | 3609617 |
| rattle | 3168x4752 | 15.0543 | 75 | 5 | 5.5635 | 179.7430 | 7.5495 | 132.4594 | 4530255 |
| rattle | 3168x4752 | 15.0543 | 90 | 5 | 5.8408 | 171.2089 | 8.3712 | 119.4567 | 6489475 |
| rattle | 3168x4752 | 15.0543 | 95 | 5 | 6.3852 | 156.6129 | 9.1573 | 109.2019 | 8638277 |
| rattle | 3168x4752 | 15.0543 | 100 | 5 | 8.1305 | 122.9930 | 11.4163 | 87.5938 | 15232058 |
| cpp | 3168x4752 | 15.0543 | 50 | 5 | 28.7345 | 34.8014 | 60.4965 | 16.5299 | 3040654 |
| cpp | 3168x4752 | 15.0543 | 75 | 5 | 29.2894 | 34.1421 | 61.3080 | 16.3111 | 4541345 |
| cpp | 3168x4752 | 15.0543 | 90 | 5 | 30.1817 | 33.1326 | 62.6155 | 15.9705 | 7677339 |
| cpp | 3168x4752 | 15.0543 | 95 | 5 | 31.2367 | 32.0136 | 64.0122 | 15.6220 | 10989184 |
| cpp | 3168x4752 | 15.0543 | 100 | 5 | 35.7872 | 27.9430 | 70.3144 | 14.2218 | 24661462 |
| rattle | 4472x6708 | 29.9982 | 50 | 3 | 4.9020 | 203.9987 | 8.0956 | 123.5240 | 6676392 |
| rattle | 4472x6708 | 29.9982 | 75 | 3 | 5.2627 | 190.0181 | 8.6352 | 115.8047 | 8485420 |
| rattle | 4472x6708 | 29.9982 | 90 | 3 | 5.6487 | 177.0304 | 9.2384 | 108.2442 | 11419405 |
| rattle | 4472x6708 | 29.9982 | 95 | 3 | 6.3998 | 156.2547 | 9.9971 | 100.0286 | 14582334 |
| rattle | 4472x6708 | 29.9982 | 100 | 3 | 6.7976 | 147.1115 | 11.4074 | 87.6626 | 22530457 |
| cpp | 4472x6708 | 29.9982 | 50 | 3 | 28.4076 | 35.2019 | 59.6534 | 16.7635 | 5127190 |
| cpp | 4472x6708 | 29.9982 | 75 | 3 | 28.9751 | 34.5124 | 60.7598 | 16.4582 | 8028203 |
| cpp | 4472x6708 | 29.9982 | 90 | 3 | 29.4624 | 33.9416 | 61.3120 | 16.3100 | 12112448 |
| cpp | 4472x6708 | 29.9982 | 95 | 3 | 29.8609 | 33.4886 | 62.2578 | 16.0622 | 15790245 |
| cpp | 4472x6708 | 29.9982 | 100 | 3 | 32.8607 | 30.4315 | 66.8622 | 14.9561 | 32231656 |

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
| encode | gray | 3.0446 | 3.0905 | 0.7981 | 0.8102 | 147280 |
| encode | 420 | 4.1639 | 4.1933 | 1.0915 | 1.0992 | 208931 |
| encode | 444 | 7.6887 | 7.7499 | 2.0155 | 2.0316 | 397042 |
| decode | gray | 2.7702 | 2.7740 | 0.7262 | 0.7272 | 147280 |
| decode | 420 | 6.4640 | 6.4815 | 1.6945 | 1.6991 | 208931 |
| decode | 444 | 11.7745 | 11.8276 | 3.0866 | 3.1005 | 397042 |
| decode | 422 | 8.4407 | 8.4789 | 2.2127 | 2.2227 | 273470 |
| decode | 440 | 8.1952 | 8.2157 | 2.1483 | 2.1537 | 268160 |

#### grad content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.0197 | 3.0351 | 12.6656 | 12.7302 | 2351432 |
| encode | 420 | 4.0277 | 4.0432 | 16.8934 | 16.9583 | 3333549 |
| encode | 444 | 7.3956 | 7.4173 | 31.0196 | 31.1103 | 6343812 |
| decode | gray | 2.7359 | 2.7405 | 11.4751 | 11.4946 | 2351432 |
| decode | 420 | 6.1998 | 6.2181 | 26.0041 | 26.0806 | 3333549 |
| decode | 444 | 11.7112 | 11.7603 | 49.1202 | 49.3263 | 6343812 |
| decode | 422 | 8.2568 | 8.2829 | 34.6316 | 34.7410 | 4366721 |
| decode | 440 | 8.2551 | 8.2977 | 34.6243 | 34.8029 | 4281392 |

#### grad content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.0906 | 3.1036 | 92.7167 | 93.1084 | 16816615 |
| encode | 420 | 3.9299 | 3.9372 | 117.8979 | 118.1158 | 23863362 |
| encode | 444 | 7.3941 | 7.4093 | 221.8227 | 222.2799 | 45369689 |
| decode | gray | 2.7674 | 2.7746 | 83.0213 | 83.2391 | 16816615 |
| decode | 420 | 7.1598 | 7.1782 | 214.7938 | 215.3456 | 23863362 |
| decode | 444 | 12.4433 | 12.4656 | 373.2990 | 373.9693 | 45369689 |
| decode | 422 | 8.8699 | 8.8881 | 266.0980 | 266.6437 | 31230889 |
| decode | 440 | 8.9375 | 8.9590 | 268.1265 | 268.7708 | 30636278 |

#### dense content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 1.5794 | 1.6150 | 0.4140 | 0.4234 | 80586 |
| encode | 420 | 2.1977 | 2.2125 | 0.5761 | 0.5800 | 105748 |
| encode | 444 | 3.4109 | 3.4477 | 0.8941 | 0.9038 | 206127 |
| decode | gray | 0.9000 | 0.9047 | 0.2359 | 0.2372 | 80586 |
| decode | 420 | 2.1307 | 2.1429 | 0.5585 | 0.5617 | 105748 |
| decode | 444 | 3.4320 | 3.4505 | 0.8997 | 0.9045 | 206127 |
| decode | 422 | 2.4828 | 2.5571 | 0.6509 | 0.6703 | 111217 |
| decode | 440 | 2.3948 | 2.4280 | 0.6278 | 0.6365 | 115250 |

#### dense content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 1.5273 | 1.5459 | 6.4060 | 6.4841 | 1284426 |
| encode | 420 | 2.2244 | 2.2458 | 9.3299 | 9.4197 | 1682548 |
| encode | 444 | 3.4601 | 3.4816 | 14.5129 | 14.6027 | 3288687 |
| decode | gray | 0.8799 | 0.8819 | 3.6907 | 3.6989 | 1284426 |
| decode | 420 | 2.0863 | 2.0992 | 8.7505 | 8.8047 | 1682548 |
| decode | 444 | 3.6569 | 3.6880 | 15.3381 | 15.4687 | 3288687 |
| decode | 422 | 2.5592 | 2.6164 | 10.7342 | 10.9741 | 1770097 |
| decode | 440 | 2.4904 | 2.5283 | 10.4455 | 10.6046 | 1834610 |

#### dense content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.7006 | 3.7492 | 111.0174 | 112.4754 | 22282827 |
| encode | 420 | 3.1687 | 3.1716 | 95.0596 | 95.1465 | 21999379 |
| encode | 444 | 6.4285 | 6.4588 | 192.8543 | 193.7625 | 49653123 |
| decode | gray | 3.5591 | 3.5649 | 106.7739 | 106.9459 | 22282827 |
| decode | 420 | 5.8516 | 5.8871 | 175.5475 | 176.6142 | 21999379 |
| decode | 444 | 10.7904 | 10.8321 | 323.7134 | 324.9634 | 49653123 |
| decode | 422 | 7.4667 | 7.5060 | 223.9998 | 225.1796 | 30470001 |
| decode | 440 | 7.1436 | 7.1824 | 214.3088 | 215.4714 | 29312079 |

#### real content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.5647 | 3.5978 | 0.9345 | 0.9432 | 152180 |
| encode | 420 | 4.0554 | 4.1398 | 1.0631 | 1.0852 | 181658 |
| encode | 444 | 6.6174 | 6.6704 | 1.7347 | 1.7486 | 284850 |
| decode | gray | 4.0279 | 4.0464 | 1.0559 | 1.0607 | 152180 |
| decode | 420 | 6.1672 | 6.1926 | 1.6167 | 1.6234 | 181658 |
| decode | 444 | 9.8053 | 9.8675 | 2.5704 | 2.5867 | 284850 |
| decode | 422 | 7.3560 | 7.4714 | 1.9283 | 1.9586 | 209545 |
| decode | 440 | 7.1793 | 7.2021 | 1.8820 | 1.8880 | 206281 |

#### real content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.9335 | 2.9477 | 12.3039 | 12.3637 | 1808282 |
| encode | 420 | 3.6305 | 3.6505 | 15.2275 | 15.3111 | 2212001 |
| encode | 444 | 5.5879 | 5.6105 | 23.4375 | 23.5321 | 3274134 |
| decode | gray | 3.2817 | 3.2907 | 13.7643 | 13.8023 | 1808282 |
| decode | 420 | 5.2471 | 5.2666 | 22.0080 | 22.0898 | 2212001 |
| decode | 444 | 8.1414 | 8.1756 | 34.1473 | 34.2910 | 3274134 |
| decode | 422 | 6.0899 | 6.1276 | 25.5427 | 25.7011 | 2359259 |
| decode | 440 | 5.9545 | 6.0347 | 24.9748 | 25.3114 | 2334358 |

#### real content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.3251 | 2.3339 | 69.7530 | 70.0168 | 8449016 |
| encode | 420 | 3.1916 | 3.2001 | 95.7474 | 96.0038 | 10834808 |
| encode | 444 | 4.8307 | 4.8409 | 144.9200 | 145.2271 | 16443632 |
| decode | gray | 2.4658 | 2.4704 | 73.9739 | 74.1127 | 8449016 |
| decode | 420 | 5.4687 | 5.5121 | 164.0611 | 165.3643 | 10834808 |
| decode | 444 | 7.7000 | 7.7550 | 231.0006 | 232.6495 | 16443632 |
| decode | 422 | 5.6610 | 5.7083 | 169.8295 | 171.2487 | 9941824 |
| decode | 440 | 5.5938 | 5.6337 | 167.8154 | 169.0102 | 9978935 |

## Data sources and reproduction

- Committed CSV data: `../notes/benchmatrix-perf.csv` (q90 codec matrix),
  `../notes/benchmatrix-jpeg-size-q.csv`, `../notes/benchmatrix-uhdr-size-q.csv`,
  `../notes/benchmatrix-sizes.csv`.
- Reproduce: `bench/matrix/run.sh` (q90 matrix),
  `bench/matrix/run_jpeg_size_q.sh`, `bench/matrix/run_uhdr_size_q.sh`,
  then `python3 bench/matrix/plot_curves.py`.
- Raw logs live under `/home/mgt/.hermes/cache/scratch/benchmatrix_b37636b/`
  (not committed): `matrix_raw.txt` (1,080 rows), `jpeg_size_q_raw.txt`,
  `uhdr_size_q_raw.txt` (1,340 rows), with summaries in the same directory and
  recorded in `notes/perf-plan.md` §32.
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
- **History:** these measurements refresh the §26/§28/§30 tables on HEAD
  `b37636b` (2026-12-22, branch `syncbench3`) after the #218/#219
  jpegcolordec/jpegcolorenc merges; historical detailed records remain in
  `notes/perf-plan.md` (§1–§31, new §32).
- **Fixture source:** the §28 scratch source pair was reused for this refresh
  (`benchmatrix_5db0e14/gallery-primary.png`, the lossless 4472×6708 SDR
  image, for the size × q sweeps, and `gallery-primary.jpg`, the q100 4:4:4
  reconstruction of that RGBA, for the q90 `real` rows). All 14
  `sizes_fix/*.rgba` files and `notes/benchmatrix-sizes.csv` are bit-identical
  to §28/§30 (`sha256sum` unchanged); all q90 matrix streams and all size × q
  stream lengths/checksums are identical to §30. The q90 `real`-content rows
  therefore use the same reconstructed JPEG source as §28/§30 (which differs
  from §26 as noted there); both compared implementations consume the same
  bytes on every row.
- No `src/`, `specs/` or `proofs/` files were changed by this benchmark/docs
  task.
