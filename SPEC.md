# SPEC — libultrahdr in Rattle (DRAFT, 未锁定)

目标：用 Rattle 重写 google/libultrahdr（参考版本：commit e9d95e2，`ultrahdr_api.h` 的 C API），
并对其正确的性质给出机器检查的证明。本文件是锁定前的草案；锁定后不可修改（sha256 记录在 `SPEC.lock.md`）。
如需变更只能追加 amendments 文件，不得改本文件。

## 0. 范围

### 0.1 覆盖（in scope）
1. 公共 C API 的语义层：`uhdr_create_encoder/decoder`、全部 `uhdr_enc_set_*`、
   `uhdr_encode`、`uhdr_get_encoded_stream`、`uhdr_dec_probe/decode`、全部 `uhdr_dec_set_*`、
   `uhdr_dec_get_*`、`uhdr_release_*`，错误码与状态机（编码场景 API-0..4，解码探测/解码）。
2. 增益图数学与色彩科学：sRGB / Display-P3 / BT.2100 的 luminance、RGB↔YUV、
   OETF/invOETF（sRGB、PQ、HLG，含 OOTF 与近似）、gamut 变换矩阵、pixel 读取/写出量化
   （YUV 8/10-bit、P010、RGBA8888/RGBA1010102/RGBAHalfFloat、RGB888）、
   box 下采样、gain map 双线性采样、Shepard IDW（legacy 解码路径）。
3. gain map 生成：单遍 `encodeGain`（realtime preset）与两遍 `computeGain` + `affineMapGain`
   （best quality），单通道/多通道，luminance vs max-channel，gamma、offset_sdr/offset_hdr、
   min/max content boost、hdr_capacity_min/max、`use_base_cg` 的语义与 metadata 推导。
4. gain map 应用（tone mapping 到 display）：`applyGain`/`applyGainLUT`、display max boost、
   capacity 缩放、输出到 SDR(PQ/HLG/linear 等) 与各种像素格式。
5. 编码 API-0 的 HDR→SDR tone mapping：`globalTonemap` / `toneMap`。
6. 元数据格式：ISO/IEC 21496-1 分数字节的两种布局（independent-pair 写、common-denominator 读）、
   fraction↔float、合法性验证；GContainer XMP 的两个包（主图目录 + gainmap hdrgm 属性）；
   Apple EXIF headroom 回退；SMPTE 2094-50（`agtm.cpp`）的生成/应用公式。
7. 容器（JPEG 路径）：段顺序、MPF 86-byte 块、主图+gain map 双图流、EXIF/ICC/XMP 的嵌入与提取、
   probe 的 strict / legacy 判定。
8. ICC profile：生成（709/P3/2100、PQ/HLG、CICP）与解析（读 gamut）。
9. Editor effects：rotate（90/180/270）、mirror（H/V）、crop、resize 在各种 raw 格式上的语义与组合顺序。
10. baseline JPEG 编解码器（Rattle 内实现）：libultrahdr 编码时用到的 baseline 编码（subsampling 4:4:4/4:2:2/4:2:0/4:0:0、
    quality→量化表、Huffman 表）和解码所需支持（baseline + progressive 解码、DRI/restart、
    各种 subsampling、EXIF/APPn 透传所需 marker 解析）。
11. Alpha 处理。

### 0.2 不覆盖（out of scope，明确排除）
- HEIF / AVIF 容器与 HEVC/AV1 编码（`heifultrahdr.cpp`、`avifultrahdr.cpp`）：阶段 2 再考虑；
  spec 中只定义其 API 入口必须返回 `UNSUPPORTED_FEATURE`（或按构建开关的等价错误）。
- GPU（OpenCL/GL）加速路径（`lib/src/gpu/*`）。
- 平台特定手写汇编/NEON intrinsics：只要求 Rattle 的 SIMD 实现与标量参考**逐 bit 一致**，
  不要求与 libultrahdr 的 NEON 结果一致（已知其有 ±1 off-by-one）。
- Java/JNI wrapper、Android.bp 构建系统、fuzzer harness、benchmark 工具。
- 时限/恒时间/侧信道性质；恶意 inputs 的 DoS 抗性（超出"返回错误、不崩溃、不越界"的部分）。

## 1. 语义域与记号

- 规范层（spec）是**实数数学**：像素值映射为 ℝ 或 [0,1]、nits 等；传递函数、gain 公式、
  gamut 矩阵均为 ℝ 上的初等函数。规范中的取整/量化显式写成 ℝ→ℕ 的函数（floor/round/clamp 后再截断），
  不隐式依赖浮点。
- 实现层（impl）用 Rattle 的 `f32`/`f64`（IEEE-754）与整数完成。
- `‖impl − spec‖` 的误差界按函数逐个声明（见 §3.2），单位是输出 ulp 或绝对误差；
  整数路径（量化后的 u8、wire 字节、元数据分数）要求**完全相等**。
- 参考语义基准：libultrahdr 在 x86_64 上的 C++ 行为（commit e9d95e2）。当源码行为与
  ISO 21496-1 文字/公共头文件注释冲突时，以本 spec §7 的裁定为准，并在差分测试中标注。

## 2. 安全与稳定性性质（Rattle 契约，对实现证明）

S1. **终止与不崩溃**：每个公开入口都是 total：对所有合法句柄状态与任意输入字节/尺寸/内容，
    函数返回（`Ok` 或对应错误码），不 panic、不 UB、不越界读写、不无限循环。
S2. **状态机**（对 `uhdr_codec_private_t` 的抽象状态）：
    - `sailed`/`probed` 一旦置位不可回退，直到 release；重复 `uhdr_encode`/`uhdr_decode` 返回缓存的同一结果
      且不再有副作用；各 setter 在 sailed 后返回 `INVALID_OPERATION`（按源码校验顺序）。
    - 非法调用的"无效性"：返回错误且状态不变（除源码明确要求置 `sailed` 的失败 encode/decode 路径）。
    - getter 门控：在对应结果不存在时返回空/NULL/错误，绝不返回悬空或越界数据。
S3. **输入校验**：对所有公共 setter 的参数谓词（枚举取值、尺寸上限、格式/色彩空间/range 组合、
    metadata 合法谓词 §4、scale factor ∈ [1,128]、quality ∈ [0,100]、gamma>0、boost 关系）与源码一致。
S4. **缓冲区安全**：读/写严格限制在声明的 `(width,height,stride,fmt)` 或 `capacity` 内；
    输出容量不足返回 `MEM_ERROR` 且不越界写；所有 `w*h*bytes_per_pixel` 与 stride 计算无整数溢出。
S5. **容器解析安全**：对任意不可信输入文件，probe/decode 不越界（长度字段、段边界、MPF 偏移、
    XMP/EXIF/ICC 长度、JPEG marker/SOF 尺寸、重启标记），错误时返回明确错误码。
S6. **确定性**：相同输入与配置下，输出字节完全一致；无全局可变状态、无未初始化内存读出。
S7. **资源上界**：内存分配为 O(输入尺寸)，不随不可信元数据字段（如谎报尺寸）放大到超过实际输入大小允许量。

## 3. 功能规格

### 3.1 色彩与像素数学（规范 = 实数公式）
定义每个量（均带 clamp 区间，与笔记 `notes/gainmap-math.md` 一一对应）：
- `srgbInvOetf`, `srgbOetf`, `pqInvOetf`, `pqOetf`, `hlgInvOetf`, `hlgOetf`,
  `hlgOotfApprox`, `hlgInverseOotfApprox`（`kOotfGamma = 1.2`），常量 `kSdrWhiteNits=203`,
  `kHlgMaxNits=1000`, `kPqMaxNits=10000`。
- `luminance_{709,p3,2100}`、`rgbToYuv_{...}`、`yuvToRgb_{...}`。
- `gamutConvert(M, color)`、`yuvGamutConvert(M, color)`（系数见笔记 §2.2）。
- 像素读取/写出：每个 `uhdr_img_fmt` 的归一化函数（8/10-bit limited/full range、P010、半浮点、
  1010102 等）与写出量化（floor/round/clamp 规则逐函数写明）。
- 下采样 `samplePixels`/box 平均；gain map 采样：bilinear（主路径）与 Shepard IDW（legacy）。
- 参考函数一律以 ℝ 定义；spec 中所有未定义域（如 0/0、负数开方）的值必须显式定义为源码行为或错误。

### 3.2 对实现的细化（refinement）
R1. 每个纯函数 f 的 Rattle 实现满足：`|impl_f(x) − spec_f(x)| ≤ ε_f` 对定义域内一切输入
    （ε_f ∈ {0, 1 ulp, 若干 ulp, 绝对上界}，按函数声明在 `specs/` 的附带表中，锁定后不可改）。
    - 量化到 u8 的函数：在源输入不落在舍入边界邻域时相等；边界邻域用 ε 表声明；
      若要求完全 bit-exact，则以 IEEE-754 语义为 spec 的中间层（见下）。
    - 整数/字节输出（metadata wire、MPF、XMP 文本、JPEG 字节流）要求完全相等。
R2. **优化等价（bit-exact）**：对同一输入，标量参考实现与任何优化实现（LUT、定点、SIMD/AVX2/NEON 风格、
    fusion、多线程分块）产生**逐 bit 相同**的输出。优化实现必须给出单独的 refinement 证明；
    不允许"容忍 ±1"（除非在 §7 中明确列出并锁定）。
R3. **管线定理**：
    - tone mapping 应用的单调性/界：display_boost ∈ [hdr_capacity_min, hdr_capacity_max] 时输出在
      [base, max_boost 上限] 内；boost = 1 时输出 = base（gain 因子为 0）；capacity 饱和后不再增长。
    - gain map 生成/应用互逆性（量化误差界内）：对满足 metadata 合法谓词的 (hdr, sdr)，
      `apply(compute(hdr,sdr))` 与 hdr 的误差 ≤ 由 u8 量化 + gain 量化推出的上界（单/多通道分别声明）。
    - metadata 往返：`parse(serialize(m))` = m（在 fraction 可表示误差内；非法 m 被拒），
      XMP `build(parse(x))` 语义保持；MPF offset 指向正确 SOI。
    - editor effects：rotate/mirror/crop/resize 的语义矩阵（含尺寸变化、边界像素规则）、组合顺序、
      与格式/色彩字段的交互。
    - JPEG 编解码：encode 输出的流被 decode 解出与输入（按 subsampling/量化）一致的定义；
      marker 顺序与差分测试对 libultrahdr 一致。

### 3.3 API 层规格
每个公共入口的契约写在对应 Rattle 签名的 `requires`/`ensures` 中：
输入前置条件对应 §2/S3，后置条件对应 §2/S2 与功能规格（输出参数、metadata 输出、stream 字节、
probe 字段），错误码分类按 `ultrahdr_api.h` 与笔记 §10.2 的裁定。

## 4. 元数据与容器的字节级规格
- ISO/IEC 21496-1 fraction stream：布局 A（写）与布局 B（读）；flags、字段顺序、
  总长 61/141 与 37/77；common denominator；零分母行为（按笔记 formats-metadata §2）。
- GContainer XMP（`Item:Semantic` 目录、`hdrgm:` 属性集合、默认值、必需字段）解析与生成；
- Apple EXIF maker-note headroom 回退（legacy 读取）；`agtm` 路径（SMPTE 2094-50）。
- MPF 86-byte 块与 `hasValidMpfAssociation` 校验。
- ICC：132-byte header + tag table + tag payload（`desc/cprt`、`XYZ `、`curv/para`、`cicp`、`mAB /mBA `），
  APP2 分块嵌入；读 gamut 的推导。
- JPEGR 流结构：SOI、APP0(JFIF)、APP1(EXIF/XMP)、APP2(ICC/MPF/ISO)、SOF0、DHT、DQT、SOS、
  gain map 作为第二幅图，长度/偏移算术；decoder 的提取顺序与优先级。

## 5. 差分验证（证明之外的独立检查）
- 用 libultrahdr 原版编译出参考二进制，在我们的实现上跑同一批输入（`tests/data` 的 fixture、
  合成随机图、边界用例），比对：像素输出（按 R1 容差；优化路径 bit-exact）、字节流格式、
  错误码、metadata 字段。任何差异都是 spec 的 bug 或需记录的裁定（写入 §7）。
- 基准：性能与原版对比（优化阶段），必须 ≥ 原版（目标：显著更快，具体倍数锁定后定）。

## 6. 工作分解（长线）
- P0：环境（Rattle 编译器、antt）与 spec 草案评审 → 锁定（§8）。← 当前
- P1：`specs/`（AnTT 实数公式 + 数据模型 + API 状态机）+ 可用 `antt check` 检查；
  写 libultrahdr 行为提取的测试向量表。
- P2：纯数学 Rattle 实现 + refinement 证明（逐函数）。
- P3：JPEG 编解码器（Rattle）+ metadata/MPF/XMP/ICC 编解码 + 容器组装/解析。
- P4：encoder/decoder 管线（API-0..4 全场景）；与 libultrahdr 差分测试。
- P5：优化（LUT/定点/SIMD/AVX2/多线程）每个都附 bit-exact 证明；性能基准。
- P6：整合、最终 verdict、文档。

## 7. 裁定与已知分歧（锁定前必须拍板）
1. libultrahdr 源码中的明显 bug/歧义（笔记 §10.2 的 12 条）如何处理：逐条选定
   (a) 复刻源码行为 还是 (b) 按 ISO 21496-1/数学公式纠正。
   - 初步建议：以 ISO/IEC 21496-1 数学公式为准；与源码的差异逐条列在本文档附录并标注"行为差异"，
     除非该场景是公测行为（如 `use_base_cg`、Apple 兼容路径）则复刻源码。
2. 对 libultrahdr 的位精确对标范围：仅要求字节容器/metadata 与 libultrahdr 完全一致；
   gainmap 像素值因浮点实现顺序差异，允许 ε 表内的差（优化路径内部 bit-exact）。
3. 性能基准的硬件与评测方法（本机 12 核 / RTX 5060 Ti；libjpeg-turbo vs 自研 JPEG 的基线）。
4. HEIF/AVIF 是否在阶段 2 纳入（默认：暂不）。
5. `UHDR_WRITE_XMP` 等编译宏组合作为 spec 参数（默认：XMP 写开、ISO metadata 写开、
   其余按 libultrahdr 默认 CMake 选项）。

## 8. 锁定
锁定动作：→ 在本目录 `git init`，commit `SPEC.md` + `SPEC.lock.md`（含各文件 sha256、日期、commit hash）。
锁定后任何修改只通过追加 `amendments/NNN-*.md` 进行，并在 `SPEC.lock.md` 中列出。

## 附录：状态
- 当前状态：DRAFT，等待用户确认 §0/§3.2/§7。
- 本草案基于 `notes/gainmap-math.md`、`notes/formats-metadata.md`、`notes/api-pipeline.md`。
