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
passed with `field_diffs=0, missing=0` (`notes/perf-plan.md` §26).

## Size × quality comparison tables

#### Plain JPEG 4:2:0 — our Rattle vs libjpeg-turbo 2.1.5 C++ baseline

| Impl | Size | MP | q | Rounds | Enc med ns/px | Enc MP/s | Dec med ns/px | Dec MP/s | Stream bytes |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rattle | 448x672 | 0.3011 | 50 | 15 | 3.2325 | 309.3534 | 4.1987 | 238.1678 | 90791 |
| rattle | 448x672 | 0.3011 | 75 | 15 | 3.6738 | 272.1950 | 4.8362 | 206.7738 | 122195 |
| rattle | 448x672 | 0.3011 | 90 | 15 | 4.5072 | 221.8650 | 6.1754 | 161.9330 | 186085 |
| rattle | 448x672 | 0.3011 | 95 | 15 | 5.2094 | 191.9613 | 7.3802 | 135.4981 | 249827 |
| rattle | 448x672 | 0.3011 | 100 | 15 | 6.8631 | 145.7066 | 10.1312 | 98.7054 | 433815 |
| cpp | 448x672 | 0.3011 | 50 | 15 | 2.7870 | 358.8057 | 3.3150 | 301.6628 | 71574 |
| cpp | 448x672 | 0.3011 | 75 | 15 | 3.2785 | 305.0189 | 4.1922 | 238.5370 | 108813 |
| cpp | 448x672 | 0.3011 | 90 | 15 | 4.2980 | 232.6677 | 5.7688 | 173.3469 | 180241 |
| cpp | 448x672 | 0.3011 | 95 | 15 | 5.0811 | 196.8085 | 7.0174 | 142.5023 | 247214 |
| cpp | 448x672 | 0.3011 | 100 | 15 | 6.8318 | 146.3749 | 9.3857 | 106.5449 | 433483 |
| rattle | 816x1224 | 0.9988 | 50 | 15 | 3.2478 | 307.9030 | 4.1606 | 240.3481 | 293449 |
| rattle | 816x1224 | 0.9988 | 75 | 15 | 3.6842 | 271.4262 | 4.7592 | 210.1202 | 390398 |
| rattle | 816x1224 | 0.9988 | 90 | 15 | 4.4653 | 223.9485 | 6.0477 | 165.3523 | 590903 |
| rattle | 816x1224 | 0.9988 | 95 | 15 | 5.1949 | 192.4981 | 7.2385 | 138.1508 | 794743 |
| rattle | 816x1224 | 0.9988 | 100 | 15 | 6.8655 | 145.6559 | 9.9423 | 100.5802 | 1380989 |
| cpp | 816x1224 | 0.9988 | 50 | 15 | 2.7465 | 364.1023 | 3.1833 | 314.1418 | 224632 |
| cpp | 816x1224 | 0.9988 | 75 | 15 | 3.2789 | 304.9830 | 3.9931 | 250.4326 | 339861 |
| cpp | 816x1224 | 0.9988 | 90 | 15 | 4.2672 | 234.3483 | 5.4745 | 182.6637 | 565469 |
| cpp | 816x1224 | 0.9988 | 95 | 15 | 5.0110 | 199.5600 | 6.7537 | 148.0674 | 780986 |
| cpp | 816x1224 | 0.9988 | 100 | 15 | 6.9563 | 143.7537 | 9.2206 | 108.4532 | 1377708 |
| rattle | 1152x1728 | 1.9907 | 50 | 15 | 3.1663 | 315.8285 | 4.0143 | 249.1094 | 564325 |
| rattle | 1152x1728 | 1.9907 | 75 | 15 | 3.5538 | 281.3924 | 4.5612 | 219.2392 | 742638 |
| rattle | 1152x1728 | 1.9907 | 90 | 15 | 4.2775 | 233.7813 | 5.7799 | 173.0129 | 1115577 |
| rattle | 1152x1728 | 1.9907 | 95 | 15 | 4.9989 | 200.0446 | 6.9336 | 144.2252 | 1504472 |
| rattle | 1152x1728 | 1.9907 | 100 | 15 | 6.6961 | 149.3396 | 9.5809 | 104.3739 | 2622227 |
| cpp | 1152x1728 | 1.9907 | 50 | 15 | 2.6655 | 375.1596 | 3.0493 | 327.9462 | 421918 |
| cpp | 1152x1728 | 1.9907 | 75 | 15 | 3.1608 | 316.3738 | 3.7937 | 263.5955 | 633762 |
| cpp | 1152x1728 | 1.9907 | 90 | 15 | 4.1303 | 242.1153 | 5.2034 | 192.1810 | 1058628 |
| cpp | 1152x1728 | 1.9907 | 95 | 15 | 4.8734 | 205.1972 | 6.4756 | 154.4248 | 1474506 |
| cpp | 1152x1728 | 1.9907 | 100 | 15 | 6.9184 | 144.5412 | 9.0508 | 110.4871 | 2618518 |
| rattle | 1632x2448 | 3.9951 | 50 | 7 | 3.1394 | 318.5355 | 3.9333 | 254.2420 | 1080270 |
| rattle | 1632x2448 | 3.9951 | 75 | 7 | 3.4762 | 287.6671 | 4.4553 | 224.4496 | 1401276 |
| rattle | 1632x2448 | 3.9951 | 90 | 7 | 4.1550 | 240.6717 | 5.6035 | 178.4610 | 2079033 |
| rattle | 1632x2448 | 3.9951 | 95 | 7 | 4.8455 | 206.3790 | 6.6752 | 149.8086 | 2803055 |
| rattle | 1632x2448 | 3.9951 | 100 | 7 | 6.5691 | 152.2280 | 9.2780 | 107.7815 | 4916517 |
| cpp | 1632x2448 | 3.9951 | 50 | 7 | 2.6365 | 379.2891 | 2.9087 | 343.7958 | 776106 |
| cpp | 1632x2448 | 3.9951 | 75 | 7 | 3.0894 | 323.6854 | 3.5537 | 281.3949 | 1155690 |
| cpp | 1632x2448 | 3.9951 | 90 | 7 | 3.8156 | 262.0841 | 4.8341 | 206.8642 | 1934865 |
| cpp | 1632x2448 | 3.9951 | 95 | 7 | 4.7034 | 212.6101 | 6.0782 | 164.5217 | 2724742 |
| cpp | 1632x2448 | 3.9951 | 100 | 7 | 6.8535 | 145.9100 | 8.8376 | 113.1528 | 4907137 |
| rattle | 2304x3456 | 7.9626 | 50 | 7 | 3.0582 | 326.9899 | 3.8257 | 261.3914 | 2027091 |
| rattle | 2304x3456 | 7.9626 | 75 | 7 | 3.4176 | 292.5998 | 4.3375 | 230.5464 | 2583712 |
| rattle | 2304x3456 | 7.9626 | 90 | 7 | 3.9970 | 250.1858 | 5.3369 | 187.3737 | 3774261 |
| rattle | 2304x3456 | 7.9626 | 95 | 7 | 4.6356 | 215.7233 | 6.3162 | 158.3234 | 5074311 |
| rattle | 2304x3456 | 7.9626 | 100 | 7 | 6.4069 | 156.0824 | 8.8792 | 112.6225 | 8950247 |
| cpp | 2304x3456 | 7.9626 | 50 | 7 | 2.5622 | 390.2945 | 2.7166 | 368.1019 | 1376426 |
| cpp | 2304x3456 | 7.9626 | 75 | 7 | 2.9268 | 341.6757 | 3.3011 | 302.9302 | 2034814 |
| cpp | 2304x3456 | 7.9626 | 90 | 7 | 3.6297 | 275.5018 | 4.4423 | 225.1092 | 3419149 |
| cpp | 2304x3456 | 7.9626 | 95 | 7 | 4.4735 | 223.5396 | 5.6074 | 178.3358 | 4865586 |
| cpp | 2304x3456 | 7.9626 | 100 | 7 | 6.7119 | 148.9899 | 8.4898 | 117.7887 | 8926798 |
| rattle | 3168x4752 | 15.0543 | 50 | 5 | 3.0790 | 324.7757 | 3.7266 | 268.3444 | 3583761 |
| rattle | 3168x4752 | 15.0543 | 75 | 5 | 3.3128 | 301.8550 | 4.1998 | 238.1046 | 4503047 |
| rattle | 3168x4752 | 15.0543 | 90 | 5 | 3.8592 | 259.1185 | 5.0926 | 196.3620 | 6459999 |
| rattle | 3168x4752 | 15.0543 | 95 | 5 | 4.3632 | 229.1904 | 5.9669 | 167.5899 | 8606630 |
| rattle | 3168x4752 | 15.0543 | 100 | 5 | 6.1651 | 162.2026 | 8.3646 | 119.5516 | 15195036 |
| cpp | 3168x4752 | 15.0543 | 50 | 5 | 2.4721 | 404.5186 | 2.5346 | 394.5337 | 2275259 |
| cpp | 3168x4752 | 15.0543 | 75 | 5 | 2.7521 | 363.3626 | 3.0447 | 328.4368 | 3358601 |
| cpp | 3168x4752 | 15.0543 | 90 | 5 | 3.4173 | 292.6247 | 4.0398 | 247.5373 | 5655542 |
| cpp | 3168x4752 | 15.0543 | 95 | 5 | 3.9981 | 250.1194 | 5.0826 | 196.7479 | 8081662 |
| cpp | 3168x4752 | 15.0543 | 100 | 5 | 6.0433 | 165.4722 | 8.0392 | 124.3899 | 15144295 |
| rattle | 4472x6708 | 29.9982 | 50 | 3 | 2.8027 | 356.7929 | 4.8416 | 206.5414 | 6621519 |
| rattle | 4472x6708 | 29.9982 | 75 | 3 | 3.0845 | 324.2034 | 5.3716 | 186.1639 | 8425083 |
| rattle | 4472x6708 | 29.9982 | 90 | 3 | 3.4315 | 291.4164 | 6.0796 | 164.4847 | 11349905 |
| rattle | 4472x6708 | 29.9982 | 95 | 3 | 3.8183 | 261.8948 | 6.8182 | 146.6665 | 14504026 |
| rattle | 4472x6708 | 29.9982 | 100 | 3 | 4.8263 | 207.1962 | 8.3088 | 120.3545 | 22429788 |
| cpp | 4472x6708 | 29.9982 | 50 | 3 | 2.3317 | 428.8749 | 2.3270 | 429.7443 | 3818783 |
| cpp | 4472x6708 | 29.9982 | 75 | 3 | 2.7009 | 370.2512 | 2.8837 | 346.7786 | 5954943 |
| cpp | 4472x6708 | 29.9982 | 90 | 3 | 3.1226 | 320.2443 | 3.5476 | 281.8794 | 9241059 |
| cpp | 4472x6708 | 29.9982 | 95 | 3 | 3.5750 | 279.7226 | 4.2429 | 235.6899 | 12565220 |
| cpp | 4472x6708 | 29.9982 | 100 | 3 | 4.8391 | 206.6494 | 6.5094 | 153.6234 | 22215222 |

#### UltraHDR — our Rattle vs Google libultrahdr (C++)

| Impl | Size | MP | q | Rounds | Enc med ns/px | Enc MP/s | Dec med ns/px | Dec MP/s | Stream bytes |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rattle | 448x672 | 0.3011 | 50 | 15 | 5.6422 | 177.2355 | 6.9288 | 144.3252 | 93323 |
| rattle | 448x672 | 0.3011 | 75 | 15 | 6.1454 | 162.7231 | 7.5673 | 132.1481 | 124747 |
| rattle | 448x672 | 0.3011 | 90 | 15 | 7.0305 | 142.2367 | 8.8719 | 112.7149 | 188664 |
| rattle | 448x672 | 0.3011 | 95 | 15 | 7.7623 | 128.8274 | 10.0828 | 99.1787 | 252430 |
| rattle | 448x672 | 0.3011 | 100 | 15 | 9.2905 | 107.6374 | 12.8626 | 77.7450 | 436487 |
| cpp | 448x672 | 0.3011 | 50 | 15 | 28.0523 | 35.6477 | 60.9062 | 16.4187 | 95347 |
| cpp | 448x672 | 0.3011 | 75 | 15 | 29.0554 | 34.4170 | 62.4309 | 16.0177 | 148545 |
| cpp | 448x672 | 0.3011 | 90 | 15 | 30.6005 | 32.6792 | 65.0072 | 15.3829 | 265721 |
| cpp | 448x672 | 0.3011 | 95 | 15 | 32.4082 | 30.8564 | 66.8975 | 14.9483 | 385137 |
| cpp | 448x672 | 0.3011 | 100 | 15 | 37.0895 | 26.9618 | 73.1561 | 13.6694 | 776360 |
| rattle | 816x1224 | 0.9988 | 50 | 15 | 5.5644 | 179.7140 | 6.8238 | 146.5461 | 297070 |
| rattle | 816x1224 | 0.9988 | 75 | 15 | 5.9760 | 167.3369 | 7.4129 | 134.8994 | 394067 |
| rattle | 816x1224 | 0.9988 | 90 | 15 | 6.8066 | 146.9168 | 8.7185 | 114.6983 | 594647 |
| rattle | 816x1224 | 0.9988 | 95 | 15 | 7.4976 | 133.3759 | 9.8832 | 101.1821 | 798557 |
| rattle | 816x1224 | 0.9988 | 100 | 15 | 9.3392 | 107.0759 | 12.6276 | 79.1916 | 1384993 |
| cpp | 816x1224 | 0.9988 | 50 | 15 | 28.6900 | 34.8554 | 61.4435 | 16.2751 | 296837 |
| cpp | 816x1224 | 0.9988 | 75 | 15 | 29.5230 | 33.8718 | 62.7252 | 15.9425 | 459675 |
| cpp | 816x1224 | 0.9988 | 90 | 15 | 31.0805 | 32.1745 | 65.0681 | 15.3685 | 814060 |
| cpp | 816x1224 | 0.9988 | 95 | 15 | 33.0165 | 30.2878 | 67.2138 | 14.8779 | 1182422 |
| cpp | 816x1224 | 0.9988 | 100 | 15 | 38.0048 | 26.3125 | 73.2914 | 13.6442 | 2422427 |
| rattle | 1152x1728 | 1.9907 | 50 | 15 | 5.4725 | 182.7304 | 6.6154 | 151.1632 | 569335 |
| rattle | 1152x1728 | 1.9907 | 75 | 15 | 5.8784 | 170.1148 | 7.1542 | 139.7789 | 747762 |
| rattle | 1152x1728 | 1.9907 | 90 | 15 | 6.7709 | 147.6912 | 8.3929 | 119.1477 | 1120899 |
| rattle | 1152x1728 | 1.9907 | 95 | 15 | 7.3424 | 136.1950 | 9.5485 | 104.7289 | 1509984 |
| rattle | 1152x1728 | 1.9907 | 100 | 15 | 9.2328 | 108.3091 | 12.2204 | 81.8301 | 2628204 |
| cpp | 1152x1728 | 1.9907 | 50 | 15 | 28.9342 | 34.5612 | 61.2839 | 16.3175 | 557647 |
| cpp | 1152x1728 | 1.9907 | 75 | 15 | 29.6536 | 33.7228 | 62.6503 | 15.9616 | 854787 |
| cpp | 1152x1728 | 1.9907 | 90 | 15 | 31.1273 | 32.1262 | 64.7164 | 15.4520 | 1498200 |
| cpp | 1152x1728 | 1.9907 | 95 | 15 | 32.8213 | 30.4681 | 66.7521 | 14.9808 | 2176736 |
| cpp | 1152x1728 | 1.9907 | 100 | 15 | 38.1096 | 26.2401 | 72.9472 | 13.7085 | 4530409 |
| rattle | 1632x2448 | 3.9951 | 50 | 7 | 5.4346 | 184.0077 | 6.7699 | 147.7125 | 1088537 |
| rattle | 1632x2448 | 3.9951 | 75 | 7 | 5.7907 | 172.6895 | 7.2491 | 137.9481 | 1409813 |
| rattle | 1632x2448 | 3.9951 | 90 | 7 | 6.5430 | 152.8357 | 8.3740 | 119.4177 | 2088027 |
| rattle | 1632x2448 | 3.9951 | 95 | 7 | 7.1925 | 139.0332 | 9.4525 | 105.7916 | 2812486 |
| rattle | 1632x2448 | 3.9951 | 100 | 7 | 9.1739 | 109.0054 | 12.0957 | 82.6740 | 4927021 |
| cpp | 1632x2448 | 3.9951 | 50 | 7 | 28.9968 | 34.4866 | 60.8210 | 16.4417 | 1029746 |
| cpp | 1632x2448 | 3.9951 | 75 | 7 | 29.7348 | 33.6306 | 61.8875 | 16.1584 | 1559545 |
| cpp | 1632x2448 | 3.9951 | 90 | 7 | 31.0808 | 32.1742 | 63.7277 | 15.6918 | 2694885 |
| cpp | 1632x2448 | 3.9951 | 95 | 7 | 32.4330 | 30.8327 | 65.5524 | 15.2550 | 3904450 |
| cpp | 1632x2448 | 3.9951 | 100 | 7 | 37.1177 | 26.9413 | 71.8805 | 13.9120 | 8299198 |
| rattle | 2304x3456 | 7.9626 | 50 | 7 | 5.3294 | 187.6387 | 6.5646 | 152.3332 | 2041316 |
| rattle | 2304x3456 | 7.9626 | 75 | 7 | 5.6653 | 176.5125 | 7.0187 | 142.4756 | 2598564 |
| rattle | 2304x3456 | 7.9626 | 90 | 7 | 6.3310 | 157.9521 | 8.0641 | 124.0071 | 3790114 |
| rattle | 2304x3456 | 7.9626 | 95 | 7 | 6.9394 | 144.1051 | 9.0509 | 110.4860 | 5091175 |
| rattle | 2304x3456 | 7.9626 | 100 | 7 | 9.3954 | 106.4348 | 11.6040 | 86.1774 | 8969659 |
| cpp | 2304x3456 | 7.9626 | 50 | 7 | 28.8032 | 34.7184 | 60.4615 | 16.5394 | 1832233 |
| cpp | 2304x3456 | 7.9626 | 75 | 7 | 29.5702 | 33.8179 | 61.3646 | 16.2960 | 2748551 |
| cpp | 2304x3456 | 7.9626 | 90 | 7 | 30.7990 | 32.4685 | 62.8135 | 15.9201 | 4688828 |
| cpp | 2304x3456 | 7.9626 | 95 | 7 | 31.7795 | 31.4668 | 64.4077 | 15.5261 | 6756512 |
| cpp | 2304x3456 | 7.9626 | 100 | 7 | 36.2417 | 27.5925 | 70.5072 | 14.1829 | 14717961 |
| rattle | 3168x4752 | 15.0543 | 50 | 5 | 5.2930 | 188.9304 | 7.3624 | 135.8244 | 3609617 |
| rattle | 3168x4752 | 15.0543 | 75 | 5 | 5.5835 | 179.0993 | 7.7858 | 128.4395 | 4530255 |
| rattle | 3168x4752 | 15.0543 | 90 | 5 | 6.1774 | 161.8810 | 8.6561 | 115.5255 | 6489475 |
| rattle | 3168x4752 | 15.0543 | 95 | 5 | 6.8336 | 146.3357 | 9.5230 | 105.0092 | 8638277 |
| rattle | 3168x4752 | 15.0543 | 100 | 5 | 8.9292 | 111.9920 | 11.9297 | 83.8242 | 15232058 |
| cpp | 3168x4752 | 15.0543 | 50 | 5 | 28.7269 | 34.8106 | 60.4952 | 16.5302 | 3040654 |
| cpp | 3168x4752 | 15.0543 | 75 | 5 | 29.2467 | 34.1919 | 61.3029 | 16.3124 | 4541345 |
| cpp | 3168x4752 | 15.0543 | 90 | 5 | 30.2342 | 33.0752 | 62.5962 | 15.9754 | 7677339 |
| cpp | 3168x4752 | 15.0543 | 95 | 5 | 31.2774 | 31.9720 | 64.0586 | 15.6107 | 10989184 |
| cpp | 3168x4752 | 15.0543 | 100 | 5 | 35.6944 | 28.0156 | 71.0515 | 14.0743 | 24661462 |
| rattle | 4472x6708 | 29.9982 | 50 | 3 | 5.0273 | 198.9142 | 8.4115 | 118.8846 | 6676392 |
| rattle | 4472x6708 | 29.9982 | 75 | 3 | 5.7468 | 174.0098 | 8.9762 | 111.4054 | 8485420 |
| rattle | 4472x6708 | 29.9982 | 90 | 3 | 5.8949 | 169.6368 | 9.6643 | 103.4736 | 11419405 |
| rattle | 4472x6708 | 29.9982 | 95 | 3 | 6.3772 | 156.8089 | 10.3865 | 96.2792 | 14582334 |
| rattle | 4472x6708 | 29.9982 | 100 | 3 | 7.2796 | 137.3693 | 11.9078 | 83.9787 | 22530457 |
| cpp | 4472x6708 | 29.9982 | 50 | 3 | 28.4904 | 35.0996 | 59.6786 | 16.7564 | 5127190 |
| cpp | 4472x6708 | 29.9982 | 75 | 3 | 29.1700 | 34.2818 | 60.7960 | 16.4484 | 8028203 |
| cpp | 4472x6708 | 29.9982 | 90 | 3 | 29.5019 | 33.8961 | 61.4011 | 16.2863 | 12112448 |
| cpp | 4472x6708 | 29.9982 | 95 | 3 | 29.8597 | 33.4899 | 62.2942 | 16.0529 | 15790245 |
| cpp | 4472x6708 | 29.9982 | 100 | 3 | 32.9531 | 30.3461 | 67.2548 | 14.8688 | 32231656 |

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
| encode | gray | 2.9499 | 2.9805 | 0.7733 | 0.7813 | 147280 |
| encode | 420 | 4.9916 | 5.0582 | 1.3085 | 1.3260 | 208931 |
| encode | 444 | 9.1195 | 9.1621 | 2.3906 | 2.4018 | 397042 |
| decode | gray | 2.9844 | 3.0051 | 0.7824 | 0.7878 | 147280 |
| decode | 420 | 6.9330 | 6.9687 | 1.8174 | 1.8268 | 208931 |
| decode | 444 | 12.9674 | 13.0146 | 3.3993 | 3.4117 | 397042 |
| decode | 422 | 8.8919 | 8.9297 | 2.3310 | 2.3409 | 273470 |
| decode | 440 | 8.5988 | 8.6267 | 2.2541 | 2.2614 | 268160 |

#### grad content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.8904 | 2.9149 | 12.1231 | 12.2258 | 2351432 |
| encode | 420 | 4.8118 | 4.8334 | 20.1821 | 20.2726 | 3333549 |
| encode | 444 | 8.7661 | 8.8029 | 36.7678 | 36.9222 | 6343812 |
| decode | gray | 2.9217 | 2.9291 | 12.2546 | 12.2857 | 2351432 |
| decode | 420 | 6.5426 | 6.5692 | 27.4417 | 27.5533 | 3333549 |
| decode | 444 | 12.6673 | 12.6943 | 53.1305 | 53.2440 | 6343812 |
| decode | 422 | 8.6933 | 8.7248 | 36.4625 | 36.5943 | 4366721 |
| decode | 440 | 8.6585 | 8.7008 | 36.3165 | 36.4939 | 4281392 |

#### grad content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.9613 | 2.9936 | 88.8381 | 89.8094 | 16816615 |
| encode | 420 | 4.6561 | 4.6768 | 139.6824 | 140.3031 | 23863362 |
| encode | 444 | 8.6556 | 8.7189 | 259.6689 | 261.5674 | 45369689 |
| decode | gray | 2.9483 | 2.9594 | 88.4478 | 88.7833 | 16816615 |
| decode | 420 | 7.4678 | 7.4877 | 224.0337 | 224.6303 | 23863362 |
| decode | 444 | 13.1003 | 13.1153 | 393.0083 | 393.4598 | 45369689 |
| decode | 422 | 9.2753 | 9.3005 | 278.2603 | 279.0156 | 31230889 |
| decode | 440 | 9.1805 | 9.3810 | 275.4154 | 281.4296 | 30636278 |

#### dense content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 1.5385 | 1.5555 | 0.4033 | 0.4078 | 80586 |
| encode | 420 | 1.5651 | 1.6020 | 0.4103 | 0.4199 | 105748 |
| encode | 444 | 2.0743 | 2.1052 | 0.5438 | 0.5519 | 206127 |
| decode | gray | 0.9033 | 0.9073 | 0.2368 | 0.2378 | 80586 |
| decode | 420 | 2.1427 | 2.1573 | 0.5617 | 0.5655 | 105748 |
| decode | 444 | 3.4432 | 3.4630 | 0.9026 | 0.9078 | 206127 |
| decode | 422 | 2.4601 | 2.5290 | 0.6449 | 0.6630 | 111217 |
| decode | 440 | 2.3869 | 2.4034 | 0.6257 | 0.6300 | 115250 |

#### dense content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 1.4939 | 1.5024 | 6.2661 | 6.3016 | 1284426 |
| encode | 420 | 1.5760 | 1.6073 | 6.6101 | 6.7413 | 1682548 |
| encode | 444 | 2.1149 | 2.1279 | 8.8704 | 8.9250 | 3288687 |
| decode | gray | 0.8913 | 0.8926 | 3.7385 | 3.7437 | 1284426 |
| decode | 420 | 2.0951 | 2.1195 | 8.7875 | 8.8899 | 1682548 |
| decode | 444 | 3.6832 | 3.7337 | 15.4485 | 15.6602 | 3288687 |
| decode | 422 | 2.5679 | 2.6083 | 10.7705 | 10.9401 | 1770097 |
| decode | 440 | 2.4994 | 2.5271 | 10.4832 | 10.5993 | 1834610 |

#### dense content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.6381 | 3.6486 | 109.1416 | 109.4584 | 22282827 |
| encode | 420 | 3.4687 | 3.4808 | 104.0621 | 104.4247 | 21999379 |
| encode | 444 | 6.9943 | 7.0135 | 209.8278 | 210.4060 | 49653123 |
| decode | gray | 3.7793 | 3.7916 | 113.3785 | 113.7488 | 22282827 |
| decode | 420 | 6.1686 | 6.1924 | 185.0585 | 185.7710 | 21999379 |
| decode | 444 | 11.4848 | 11.5042 | 344.5454 | 345.1269 | 49653123 |
| decode | 422 | 7.7961 | 7.8285 | 233.8844 | 234.8555 | 30470001 |
| decode | 440 | 7.5294 | 7.5531 | 225.8826 | 226.5937 | 29312079 |

#### real content — 512x512, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 3.4400 | 3.4561 | 0.9018 | 0.9060 | 152159 |
| encode | 420 | 4.7712 | 4.8227 | 1.2507 | 1.2642 | 181661 |
| encode | 444 | 7.5987 | 7.6277 | 1.9920 | 1.9996 | 284828 |
| decode | gray | 4.3789 | 4.3913 | 1.1479 | 1.1512 | 152159 |
| decode | 420 | 6.5671 | 6.6000 | 1.7215 | 1.7302 | 181661 |
| decode | 444 | 10.5863 | 10.6462 | 2.7751 | 2.7908 | 284828 |
| decode | 422 | 7.6565 | 7.7403 | 2.0071 | 2.0291 | 209480 |
| decode | 440 | 7.4411 | 7.4844 | 1.9506 | 1.9620 | 206252 |

#### real content — 2048x2048, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.8602 | 2.8787 | 11.9966 | 12.0741 | 1807780 |
| encode | 420 | 4.1643 | 4.1915 | 17.4665 | 17.5805 | 2211460 |
| encode | 444 | 6.2656 | 6.2926 | 26.2798 | 26.3933 | 3272322 |
| decode | gray | 3.5891 | 3.5943 | 15.0539 | 15.0756 | 1807780 |
| decode | 420 | 5.6163 | 5.6431 | 23.5566 | 23.6689 | 2211460 |
| decode | 444 | 8.8634 | 8.9178 | 37.1757 | 37.4041 | 3272322 |
| decode | 422 | 6.3603 | 6.3942 | 26.6769 | 26.8191 | 2358059 |
| decode | 440 | 6.2891 | 6.3377 | 26.3785 | 26.5824 | 2333211 |

#### real content — 6000x5000, q90

| Operation | Profile | min ns/px | med ns/px | min ms/img | med ms/img | stream bytes |
|---|---|---:|---:|---:|---:|---:|
| encode | gray | 2.3008 | 2.3075 | 69.0236 | 69.2258 | 8443839 |
| encode | 420 | 3.5043 | 3.5143 | 105.1304 | 105.4296 | 10828154 |
| encode | 444 | 5.1816 | 5.1973 | 155.4493 | 155.9183 | 16431538 |
| decode | gray | 2.7520 | 2.7579 | 82.5591 | 82.7374 | 8443839 |
| decode | 420 | 5.8447 | 5.8775 | 175.3406 | 176.3262 | 10828154 |
| decode | 444 | 8.3509 | 8.3972 | 250.5272 | 251.9153 | 16431538 |
| decode | 422 | 5.9301 | 5.9490 | 177.9041 | 178.4701 | 9930732 |
| decode | 440 | 5.8938 | 5.9175 | 176.8154 | 177.5239 | 9968269 |

## Data sources and reproduction

- Committed CSV data: `../notes/benchmatrix-perf.csv` (q90 codec matrix),
  `../notes/benchmatrix-jpeg-size-q.csv`, `../notes/benchmatrix-uhdr-size-q.csv`,
  `../notes/benchmatrix-sizes.csv`.
- Reproduce: `bench/matrix/run.sh` (q90 matrix),
  `bench/matrix/run_jpeg_size_q.sh`, `bench/matrix/run_uhdr_size_q.sh`,
  then `python3 bench/matrix/plot_curves.py`.
- Raw logs live under `/home/mgt/.hermes/cache/scratch/benchmatrix_b3626a0/`
  (not committed): `matrix_raw.txt` (1,080 rows), `jpeg_size_q_raw.txt`,
  `uhdr_size_q_raw.txt` (1,340 rows), with summaries in the same directory and
  recorded in `notes/perf-plan.md` §26.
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
- **History:** these measurements replace the old public external-comparison
  tables at HEAD `b3626a0` (2026-12-22, branch `benchmatrix`); historical
  detailed records remain in `notes/perf-plan.md` (§1–§25, new §26).
- No `src/`, `specs/` or `proofs/` files were changed by this benchmark/docs
  task.
