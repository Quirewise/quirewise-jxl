# Capability matrix

Version 0.9.0 · functional verification 2026-12-16, governance/release rework
verified 2026-12-17 on Windows x64 (MSYS2 gcc 15.2.0 and Zig CC 0.17.1, CMake
3.29.2, Ninja 1.12.0). All CTest results below were produced by
`ctest --test-dir build --output-on-failure` with exit code 0 (4/4 tests).
Fixture paths are relative to `tests/data/`.

A machine-readable form of this matrix (including the same extension-backlog
IDs X01–X25) is in [capability-matrix.json](capability-matrix.json). The
backlog is also summarized in the [README](../README.md); unsupported items
are not counted as supported and the list is not a release-date commitment.

Status vocabulary (the five required states):

| Label | Meaning |
|---|---|
| implemented+tested | 已实现并实测 |
| implemented+untested | 已实现未实测 |
| probe only | 仅探测 |
| unsupported | 不支持 |
| placeholder | 占位 (none in this repository; never counted as supported) |

## Fixtures and reference values

| Fixture | SHA-256 | Bytes | Origin / purpose |
|---|---|---|---|
| `ci/image/jxl_lossless_32x24.jxl` | `b1bf2e31ad57be4316e6a29a9efe9339c4ad84441821a6444a38e11f994696a7` | 805 | Known independent libjxl lossless Modular codestream (CC0-1.0 synthetic 32x24 gradient; corpus `jxl-lossless-01`) |
| `ci/image/jxl_lossless_32x24.rgb24` | `982b3a3cb4afa438e46d71a9153909fe51f426ae23864a0d12601b3825c5809d` | 2304 | Expected RGB24 decoded by ffmpeg (libjxl), independent of this decoder |
| `ci/image/jxl_gray_16x16_random.jxl` | `1658ecffc1b046d796b1bd28f22727292252249cb0886d932f470b43392fc672` | 316 | Known libjxl 8-bit grayscale prefix-coded stream (deterministic 16x16 pattern) |
| `ci/image/jxl_gray_16x16_random.rgb24` | `684df88926d4fc455f0d5ba78389d300d64a5037657ccd4b3c8278c003b59475` | 768 | Expected RGB24 (ffmpeg/libjxl; grayscale replicated) |
| `container/jxl_lossless_32x24_jxlc.jxl` | `29bb1e3470094a75ba894c84eea9ce60291768f50eb9023a8af4be5ba8dfdd77` | 854 | Signature + ftyp + jxll(5) + single `jxlc` box wrapping the codestream above |
| `container/jxl_lossless_32x24_jxlp.jxl` | `29c9ea617b91d5f9e222cfdbb5c640548878b1643a6cbf930fdc951d24a633bb` | 900 | Three `jxlp` partial boxes (last flag on index 2) with an `xml ` metadata box between pieces |
| `unsupported/vardct_lossy_32x24.jxl` | `68237c3baa5614161ae7f10f1d9bc4f8a1b4ed63f4af20ba648b0ab07241da88` | 167 | Valid VarDCT lossy stream (libjxl); rejected by this library |
| `unsupported/alpha_rgba_16x16.jxl` | `abd253e4e29721b44fcfbb37eb444f6ad1d1677c972fd3c8d7a686e570ddf922` | 152 | Valid RGBA stream with an alpha extra channel; rejected |
| `unsupported/palette_checker_16x16.jxl` | `df845f551403b62a619e05c46c96f17ad53be8ed737c54accbe038cc04e86404` | 65 | Valid Modular stream using the Palette transform; rejected |
| `unsupported/property15_grad_32x24.jxl` | `5243658da8cae8c9bc484717dab152bf24837d9fade55cb79f7e39569f54ad8e` | 153 | Valid Modular stream using MA-tree property 15 and predictor 6; rejected |
| `unsupported/weighted_solid_8x8.jxl` | `a9e205c856880ae5aec389d49dfbc4bc112013d63c3d8f4c27ea4d088af7c3e9` | 36 | Valid Modular stream using predictor 6 (weighted); rejected |

All fixtures are static. `tests/data/PROVENANCE.md` records the deterministic
generation commands and licensing.

## Container and codestream parsing

| Capability | Status | Evidence |
|---|---|---|
| Bare codestream signature probe (`FF 0A`) | implemented+tested | `quirewise_jxl_decode_test` (known fixture), `quirewise_jxl_tool`; exit 0 |
| Container probe: signature box, `ftyp` brand, `jxlc`, `jxlp`, `jxll`, metadata boxes skipped | implemented+tested | `quirewise_jxl_decode_test` (jxlc + jxlp); `quirewise_jxl_tool`; exit 0 |
| Header inspection: dimensions, channels, depth, alpha, XYB, Modular, container, level, orientation | implemented+tested | `quirewise_jxl_decode_test`; `quirewise_jxl_tool info`; exit 0 |
| `decodable` flag (verified by decode) | implemented+tested | `quirewise_jxl_decode_test` (positive and unsupported streams); exit 0 |
| Malformed container: bad signature box, bad brand, truncated boxes, jxlc payload not starting `FF 0A`, jxlp sequence gap, jxlp missing last flag, mixed jxlc+jxlp | implemented+tested (rejected) | `quirewise_jxl_decode_test` (`test_malformed_containers`); exit 0 |
| `jxlp` pieces interleaved with metadata boxes | implemented+tested | `container/jxl_lossless_32x24_jxlp.jxl` decodes to the reference; ffmpeg/libjxl also accepts the fixture |
| `brob`-compressed metadata boxes | probe only (payloads are skipped, never interpreted) | inspected by code path; no fixture |

## Decoder

| Capability | Status | Evidence |
|---|---|---|
| Lossless Modular, RGB8, bare codestream | implemented+tested | `ci/image/jxl_lossless_32x24.jxl` (SHA `b1bf…96a7`) → 2304/2304 bytes equal to `…rgb24` (`982b…809d`) in `quirewise_jxl_decode_test`; exit 0 |
| Lossless Modular, RGB8, `jxlc` container | implemented+tested | `container/…_jxlc.jxl` → reference bytes in `quirewise_jxl_decode_test`; exit 0 |
| Lossless Modular, RGB8, `jxlp` container | implemented+tested | `container/…_jxlp.jxl` → reference bytes in `quirewise_jxl_decode_test`; exit 0 |
| Lossless Modular, GRAY8 (prefix-coded entropy) | implemented+tested | `ci/image/jxl_gray_16x16_random.jxl` (`1658…c672`) → 768 bytes equal to `…rgb24` (`684d…9475`); `qwjxl_decode` returns `GRAY8`; exit 0 |
| Lossless Modular, RGB16 / GRAY16 | implemented+tested | `quirewise_jxl_encode_test` round trips native 16-bit samples; offline libjxl cross-check decoded encoder output to identical raw `rgb48le`/`gray16le` (see below) |
| Lossless Modular, 10/12-bit integer | implemented+untested | Decoder accepts 10/12-bit depths and stores them in 16-bit output; no committed 10/12-bit fixture |
| ANS entropy bundles, global MA tree, single group/pass | implemented+tested | `jxl_lossless_32x24.jxl`; exit 0 |
| Prefix-coded (Huffman) entropy bundles | implemented+tested | `jxl_gray_16x16_random.jxl`; also the nested context map of the known fixture; exit 0 |
| MA tree properties 0-7, 9-14 and predictors 0,1,2,4,5,7,8,9 | implemented+tested for the covered subset | Known fixture uses properties {0,9,10,11,12}, predictor 5; encoder uses a single leaf with predictor 5 |
| Reversible colour transform 0 (identity) | implemented+tested | Encoder emits zero transforms; round trips in `quirewise_jxl_encode_test` |
| Reversible colour transform 26 | implemented+tested | Known fixture (`rct_type=26`) matches the reference pixels; exit 0 |
| Other reversible colour transforms (1-25, 27-41) | unsupported (explicitly rejected) | `jxl_read_transform`; no fixture is silently decoded with another transform |
| VarDCT / XYB lossy frames | unsupported (explicitly rejected) | `unsupported/vardct_lossy_32x24.jxl` → `QWJXL_ERR_UNSUPPORTED` in `quirewise_jxl_decode_test`; ffmpeg/libjxl decodes the same fixture successfully, confirming it is valid JXL |
| Alpha / extra channels | unsupported (explicitly rejected) | `unsupported/alpha_rgba_16x16.jxl` → `QWJXL_ERR_UNSUPPORTED`; inspect reports `extra_channels=1`, `alpha=1`, `decodable=0` |
| Weighted/self-correcting predictor (6), predictors 10-13 | unsupported (explicitly rejected) | `unsupported/weighted_solid_8x8.jxl` → `QWJXL_ERR_UNSUPPORTED` |
| MA tree property 8 or 15+ | unsupported (explicitly rejected) | `unsupported/property15_grad_32x24.jxl` → `QWJXL_ERR_UNSUPPORTED` |
| Palette transform | unsupported (explicitly rejected) | `unsupported/palette_checker_16x16.jxl` → `QWJXL_ERR_UNSUPPORTED` |
| Squeeze transform | unsupported (explicitly rejected) | valid stream rejected by `jxl_read_transform`; no fixture |
| LZ77-coded symbol streams | unsupported (explicitly rejected) | `jxl_decode_code`; all fixtures have LZ77 disabled |
| Multi-group / multi-pass frames | unsupported (explicitly rejected) | Dimension/group checks in `qwjxl_decode`; no fixture |
| Cropping, blending, animation, preview, orientation != 1 | unsupported (explicitly rejected) | Frame-header checks in `qwjxl_read_frame_header` / `qwjxl_decode`; no fixture |
| Loop filters (gab / EPF) | unsupported (explicitly rejected) | `needs_filtering` check in `qwjxl_decode`; no fixture |
| ICC colour profile | unsupported (explicitly rejected) | `want_icc` check in metadata reader; no fixture |
| Damaged/truncated input: 17 truncation offsets, 804-byte-prefix stream, mutations of fixtures/containers | implemented+tested (rejected) | `quirewise_jxl_decode_test` (`test_truncations`), `quirewise_jxl_fuzz_smoke`; exit 0 |
| Resource limits (dimensions > 4096, output > 128 MiB) | implemented+tested for dimensions | `quirewise_jxl_decode_test` (`test_resource_limit`); output-size limit is checked before allocation |
| Animation frames / multi-page | unsupported (N/A) | Metadata `animation` flag rejected; JPEG XL animation is not implemented |
| Concurrency / thread safety | not claimed (no shared mutable state; each call owns its buffers) | not tested |

## Encoder

| Capability | Status | Evidence |
|---|---|---|
| Lossless Modular RGB8 | implemented+tested | `quirewise_jxl_encode_test` exact round trips: gradient 32x24, random 37x29, solid 1x1/8x8, gradient 257x129, random 1024x8; padded stride; deterministic output |
| Lossless Modular GRAY8 | implemented+tested | `quirewise_jxl_encode_test`: gradient 100x70, random 37x29 |
| Lossless Modular RGB16 | implemented+tested | `quirewise_jxl_encode_test`: gradient 32x24, random 17x13; native 16-bit exact |
| Lossless Modular GRAY16 | implemented+tested | `quirewise_jxl_encode_test`: gradient 100x70, random 17x13 |
| Maximum dimension 1024, single group | implemented+tested | 1024x8 case; dimensions > 1024 rejected with `QWJXL_ERR_RESOURCE_LIMIT` |
| 1x1 image (non-small SizeHeader) and 8x8 (small SizeHeader) | implemented+tested | `quirewise_jxl_encode_test`; exit 0 |
| Independent decode of encoder output by libjxl | implemented+tested (offline cross-check) | For RGB8, GRAY8, RGB16 and GRAY16 (9 cases plus a container-wrapped stream), `ffmpeg -i out.jxl -f rawvideo -pix_fmt <pix>` decoded to bytes identical to the input; exit 0. Not part of CTest; see evidence log. |
| Container-wrapped encoder output accepted by libjxl | implemented+tested (offline cross-check) | Own `jxlc` wrapper of encoder output decoded by ffmpeg/libjxl to identical RGB24 |
| 10/12-bit encode | unsupported (not exposed) | Public pixel formats are 8-bit and 16-bit |
| VarDCT / lossy encode | unsupported | Encoder always writes lossless Modular |
| Alpha encode | unsupported | No RGBA pixel format |
| Multi-group encode | unsupported | Encoder is single-group (max 1024 per side) |
| Animation / container writing | unsupported | Bare codestream output only |
| Compression ratio (indicative) | measured | 32x24 RGB gradient 2304 B → 469 B; 100x70 gray gradient 7000 B → 964 B; 32x24 RGB16 gradient 4608 B → 1563 B; random data expands modestly (17x13 RGB16 1326 B → 1519 B) |

## Negative and error-contract evidence

| Case | Expected | Evidence |
|---|---|---|
| Empty input, 1-3 byte inputs, NULL data | `MALFORMED` / `INVALID_ARGUMENT`; output zeroed | `quirewise_jxl_decode_test` (`test_invalid_arguments`, `test_truncations`); exit 0 |
| Non-JXL garbage | probe 0, inspect/decode `MALFORMED` | `quirewise_jxl_decode_test`; exit 0 |
| Unsupported valid streams | decode `UNSUPPORTED`; `decode_rgb8` returns no buffer; inspect `decodable=0` | `test_unsupported`; exit 0 |
| Encode buffer smaller than output | `BUFFER_TOO_SMALL`, `out_size=0` | `quirewise_jxl_encode_test`; exit 0 |
| Invalid encoder input (NULL, wrong channels/depth/format, short buffer, bad stride, zero/oversized dimensions) | `INVALID_ARGUMENT` / `RESOURCE_LIMIT` | `quirewise_jxl_encode_test`; exit 0 |
| Mutated fixtures/containers | no crash; failure returns no buffer | `quirewise_jxl_fuzz_smoke`; exit 0 |

## External verification commands (offline; not required by build/tests)

Environment: ffmpeg 7.1.1 (libjxl), ImageMagick 7.1.2 (libjxl 0.11.2);
Windows x64, 2026-12-16.

```sh
# Decode the committed known fixture independently and compare with the
# committed expected RGB24:
ffmpeg -hide_banner -loglevel error -y -i tests/data/ci/image/jxl_lossless_32x24.jxl \
  -f rawvideo -pix_fmt rgb24 out.rgb
# -> exit 0; out.rgb equals tests/data/ci/image/jxl_lossless_32x24.rgb24
# (SHA-256 982b3a3cb4afa438e46d71a9153909fe51f426ae23864a0d12601b3825c5809d).

# Decode a stream produced by jxltool with libjxl:
jxltool encode rgb 32 24 input.rgb probe.jxl
ffmpeg -hide_banner -loglevel error -y -i probe.jxl -f rawvideo -pix_fmt rgb24 probe.rgb
# -> exit 0; probe.rgb equals input.rgb.
```

The full cross-check transcript (9 encoder cases, container wrapping, and the
five valid-but-unsupported libjxl streams) is kept with the release
verification records.

## 后续扩展清单（扩展计划 / Extension backlog / Extension list）

以下为 **JPEG XL（ISO/IEC 18181-1/-2/-3）中当前不支持、未实现或未验证**的
全部已知标准特性，按标准章节、位深/工具影响面与优先级列出，作为后续扩展
计划持续保留。**它们均不属于 0.9.0 已支持能力，状态为“不支持”或“未验”，
不计入已支持，不存在占位成功路径，也不构成发布日期承诺。** 只有实现、
测试并取得独立证据后，相应条目才从扩展清单移出，同时更新能力矩阵、
`docs/capability-matrix.json`、README、`CHANGELOG.md` 与发布记录。

优先级：**P1** = 核心标准覆盖或常见集成缺口；**P2** = 标准覆盖、编解码
能力与工具增强；**P3** = 平台、验证、性能、治理与发行。

| ID | 优先级 | 标准/章节/范围 | 位深/工具/影响面 | 扩展项（未支持/未验） | 当前状态 | 说明与依赖 |
|---|---|---|---|---|---|---|
| X01 | P1 | ISO/IEC 18181-1 Annex I/J/K（VarDCT、XYB、DCT、量化、LF/DC 组） | 8/10/12 位解码；核心编解码 | VarDCT 有损解码：XYB、DCT、量化/自适应量化、去块/CDEF/loop restoration、LF 帧/DC 组、色度子采样 | 不支持 | 当前仅无损 Modular；VarDCT 流明确 `UNSUPPORTED` |
| X02 | P1 | ISO/IEC 18181-1 Annex I/J/K（VarDCT 编码、XYB） | 有损编码；编码器 | VarDCT 有损编码与质量/距离/速度控制（XYB、量化、码率控制、渐进/多 pass） | 不支持 | 编码器仅无损 Modular；无占位或伪有损路径 |
| X03 | P1 | ISO/IEC 18181-1 LoopFilter/EPF（Modular 与 VarDCT） | 解码/编码；滤波阶段 | Loop filter：gab、EPF、sharpness/weights/sigma/custom、modular EPF sigma | 不支持 | `gab≠0` 或 `epf_iters>0` 明确 `UNSUPPORTED`；无损编码写 gab=0/epf=0 |
| X04 | P1 | ISO/IEC 18181-1 ExtraChannelInfo | 8/16 位 Alpha 与额外通道；解码/编码 | Alpha/额外通道：ExtraChannelInfo、associated/unassociated alpha、dim_shift、多额外通道、spot/CFA/depth/thermal | 不支持 | `extra_channels>0` 明确 `UNSUPPORTED`；`inspect` 报告 alpha/extra；无 RGBA 编码 |
| X05 | P1 | ISO/IEC 18181-1 动画/预览；18181-2 `jxli` | 多帧；解码/编码 + 容器 | 动画与预览：animation header、duration/timecode、帧混合/参考帧、预览帧、`jxli` 帧索引；动画编码 | 不支持 | `animation`/`preview` 标志明确 `UNSUPPORTED`；多页 N/A（见下） |
| X06 | P1 | ISO/IEC 18181-1 分组/passes/LF 帧/TOC 置换 | 大图；解码/编码 | 多组/多 pass/渐进/LF 帧：任意 `group_size_shift` 分组、DC/LF 组、多 pass、TOC 置换、多 section 帧 | 不支持 | 仅单组单 section；超出组尺寸明确 `UNSUPPORTED`；编码 ≤1024/边 |
| X07 | P1 | ISO/IEC 18181-1 FrameHeader（裁剪、混合、参考帧） | 帧几何；解码/编码 | 帧裁剪/混合/参考帧：`have_crop`、`blending_info`/ec blending、`save_as_reference`、`save_before_ct`、多帧参考 | 不支持 | `have_crop`/`blend_mode≠0`/`is_last=0` 等明确 `UNSUPPORTED`；编码仅整图 replace 帧 |
| X08 | P1 | ISO/IEC 18181-1 ImageMetadata（orientation、intrinsic size） | 显示元数据；解码/编码 | 方向 2–8（旋转/翻转/转置）与内在尺寸应用/写出 | 不支持 | `orientation≠1` 明确 `UNSUPPORTED`；intrinsic size 仅解析不应用；编码写 orientation=1 |
| X09 | P1 | ISO/IEC 18181-1 Modular MA 树（H.4）与预测子（H.3） | 上下文建模；解码/编码 | MA 树与预测子完整覆盖：predictor 3/6/10–13、MA 属性 8/15+、weighted predictor 参数、任意树与上下文映射 | 不支持 | 当前白名单：属性 0–7/9–14，predictor 0,1,2,4,5,7,8,9；其余明确 `UNSUPPORTED`；编码仅单叶 predictor 5 |
| X10 | P1 | ISO/IEC 18181-1 Modular 变换（Palette、Squeeze、RCT） | 颜色去相关；解码/编码 | Palette、Squeeze 与 RCT 1–25/27–41（含排列/自定义变换） | 不支持 | 仅 RCT 0（恒等）与 26（独立样本实测）；其余明确 `UNSUPPORTED`；编码无 RCT |
| X11 | P1 | ISO/IEC 18181-1 ColourEncoding/ICC/tone mapping | 色彩管理；解码/编码 | ICC（`want_icc`）、非 sRGB primaries/white point/transfer、XYB colour space、tone mapping 应用与写出 | 不支持 | `want_icc` 或 XYB colour space 明确 `UNSUPPORTED`；仅 sRGB RGB 与灰度编码；tone mapping 仅跳过 |
| X12 | P2 | ISO/IEC 18181-1 有损 JPEG 重压缩；18181-2 `jbrd` | JPEG 重建；容器 | 有损 JPEG 重压缩/重建（`jbrd` JPEG bitstream reconstruction data） | 不支持 | `jbrd` 盒仅跳过；不重建原 JPEG 字节流 |
| X13 | P2 | ISO/IEC 18181-1 Modular 编码/熵编码 | 压缩效率；编码器 | 编码器压缩效率与上下文建模：MA 树学习、上下文聚类、RCT、Squeeze/Palette、LZ77、分组、多 predictor、直方图/打包优化 | 不支持 | 当前编码器为单叶 predictor 5 + 单残差直方图；random 数据略膨胀；确定性优先 |
| X14 | P2 | ISO/IEC 18181-1 熵束 LZ77 | 熵编码；解码/编码 | LZ77 符号流（使能与拷贝解码/编码） | 不支持 | `lz77_enabled=1` 明确 `UNSUPPORTED`；自产流与已知夹具均为 0 |
| X15 | P2 | ISO/IEC 18181-1 BitDepth | 1–31 位整数、16/24/32 位浮点；解码/编码 | 位深完整覆盖：10/12 位编码与实测、1–7/17–31 位整数、16/24/32 位浮点（exponent bits） | 不支持/未验 | 解码接受 8–16 位整数（10/12 位路径未实测）；编码仅 8/16 位；浮点/其它位深明确 `UNSUPPORTED` |
| X16 | P2 | ISO/IEC 18181-2 容器盒与级别 | 元数据/容器；解码/编码 | 容器/元数据完整语义：Exif/xml/jumb/brob/jxli/jbrd 解析与写出、`jxll` level 5/10 约束、uuid、未知盒策略、元数据保留 | 不支持 | 当前仅校验结构并跳过元数据盒；不解释/不解压 `brob`；只写裸码流；`jxll` 仅记录 |
| X17 | P2 | ISO/IEC 18181-2 `jxlc`/`jxlp`/`jxll`/`ftyp` 写出 | 容器输出；编码器 | 编码侧容器输出：`jxlc`/`jxlp`/`jxll`/`ftyp` 写出、元数据写出、多帧容器 | 不支持 | `qwjxl_encode` 仅输出裸码流；调用方可按规范包装（测试夹具即如此），库不提供 API |
| X18 | P2 | ISO/IEC 18181-1 输出色彩/通道模式 | YCbCr/CMYK/XYB、子采样、额外通道、高位深；解码 | 直接色彩/通道/高位深输出：YCbCr、CMYK、XYB 直接输出、色度子采样、浮点/16 位额外通道、原生 10/12 位封装 API | 不支持 | 当前输出 GRAY8/RGB8/GRAY16/RGB16；10/12 位存入 16 位样本；无 YCbCr/CMYK/XYB 输出 |
| X19 | P2 | API/ABI | 流式/随机访问/资源 API | 流式/增量解码与编码、帧随机访问/seek、调用方分配器/内存预算/取消、多帧/动画对象 | 不支持 | 当前整缓冲输入/输出 + malloc 所有权 + 固定资源上限；破坏性变更需 ABI 2 |
| X20 | P2 | 库工具（jxltool）与编码器选项 | 工具/CLI | 编码器与工具选项：有损/质量/effort、Alpha、容器、10/12 位、分组；jxltool 原生 16 位/灰度输出、info JSON、批量、容器写出 | 不支持 | jxltool 提供 `--version/probe/info/decode(RGB24)/encode(8/16 位 RGB/GRAY)`；无编码质量选项 |
| X21 | P3 | 平台矩阵/构建 | Linux/macOS/MSVC/ARM；CI | 平台实机验证：Linux GCC/Clang、macOS AppleClang、Windows MSVC、ARM/32-bit | 未验 | 本地仅 Windows x64 gcc 15.2.0 与 Zig CC 0.17.1；CI 工作流已配置但未在远端运行 |
| X22 | P3 | 验证 | sanitizer/fuzz/性能 | 内存/模糊/性能验证：ASan/LSan/UBSan、持续 fuzz、吞吐与峰值内存基准、极限尺寸/资源压力 | 未验 | 已有确定性截断/变异 smoke 与边界测试；未运行 sanitizer 或性能基准 |
| X23 | P3 | Conformance/语料 | 独立样本 | Conformance/语料扩展：更多独立 libjxl 16 位/10/12 位/Alpha/动画/容器样本与运行器映射；共享 conformance 语料条目扩展 | 未验 | 当前共享 conformance 语料 1 条 + 自产 libjxl 灰度样本 + 5 个 unsupported 夹具；16 位独立输入未取得 |
| X24 | P3 | API/ABI | 错误/分配器/ABI | API/ABI 增强：结构化错误详情、分配器钩子、取消/预算、ABI 2、可选语言绑定 | 不支持 | 当前简单状态码 + malloc 所有权；ABI 1 保持 |
| X25 | P3 | 治理/构建/发布工具链 | clang-18/quirewise-check/可复现发行 | 治理/构建/发布工具链：真实 clang-18 cleanliness、quirewise-check 接入、跨平台 CI 实跑、可复现构建与签名发行 | 未验 | 本地等效治理检查已执行；真实 clang-18 cleanliness/qw-check 未跑；发布归档已固定时间戳；PE 时间戳省略经 CMake 链接器能力探测（GCC MinGW --no-insert-timestamp / MSVC /Brepro 生效；Zig CC 自动省略）；同工具链重建可逐字节复现 |

### 不列入扩展清单（N/A 与已支持项）

* **多页（multi-page）**：**N/A（不列入扩展清单）**。JPEG XL 没有多页文档
  模型；其帧用于动画、图层或参考帧，不是分页。动画帧未支持，单列于 X05；
  不存在 `page_count`/页索引语义，也不会以占位方式计入支持。
* **多帧/帧索引（frame index）**：未支持，归入 X05/X19（动画/多帧 API），
  不单独作为多页项。
* **占位（placeholder）**：无。旧 Image 的 JXL 编码占位（恒 `-5`）已由真实
  无损编码器替换；所有不支持项均返回明确错误，不提供占位成功路径。
* **已支持子集**：无损 Modular 单组解码（8/16 位 RGB/GRAY；ANS/prefix 熵束；
  属性 0–7/9–14；predictor 0,1,2,4,5,7,8,9；RCT 0/26；`jxlc`/`jxlp` 容器）
  与真实无损编码（RGB8/GRAY8/RGB16/GRAY16，≤1024/边）已实现并实测，不列入
  扩展清单；其证据见上文矩阵。

### 跟踪规则（Tracking rule）

本扩展清单、[README](../README.md) 中的摘要、[capability-matrix.json](capability-matrix.json)、
`CHANGELOG.md`、发布记录以及下游消费者的能力表
必须保持一致。未支持项在发布收尾后仍保留在本清单中；只有实现、测试并取得
证据后，才将其状态改为“已实现并实测”并从清单移出，同时更新 JSON 与
`CHANGELOG.md`。禁止把占位、恒失败或未实测的功能计为已支持。
