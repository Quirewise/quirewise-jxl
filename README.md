# Quirewise JPEG XL

A standalone **JPEG XL (ISO/IEC 18181) codec** in ISO C11, with a lossless
Modular decoder and a matching lossless Modular encoder.

Zero external dependencies: the library links only the C standard library.
There is no libjxl, no external table and no third-party code in the build.
The encoder output is a standard codestream: it was decoded byte-for-byte by
libjxl in the offline cross-checks documented in
[docs/capabilities.md](docs/capabilities.md), and the decoder is verified
against a known libjxl-encoded fixture, a libjxl grayscale fixture, and its
own codestreams.

This is the JPEG XL member of the independent Quirewise codec repositories.
It does not include, link against, or depend on `quirewise-image`, the PDF
SDK, or any CLI application.

## Status at a glance

| Area | Status |
|---|---|
| Bare codestream probe / header inspection | implemented and tested |
| JXL container (`jxlc`, `jxlp`, `jxll`, `ftyp`, metadata boxes skipped) | implemented and tested |
| Lossless Modular decode: RGB8, GRAY8 | implemented and tested (known libjxl fixture + repository streams + libjxl grayscale fixture) |
| Lossless Modular decode: RGB16, GRAY16 | implemented and tested (encoder streams cross-decoded by libjxl) |
| Lossless Modular decode: 10/12-bit integer | implemented, not exercised by committed fixtures |
| Lossless Modular encode: RGB8, GRAY8, RGB16, GRAY16 | implemented and tested; independently cross-decoded by libjxl |
| ANS and prefix-coded entropy bundles | implemented and tested |
| MA tree: global tree, properties 0-7 and 9-14, predictors 0,1,2,4,5,7,8,9 | implemented and tested for the covered subset |
| Reversible colour transforms 0 (identity) and 26 | implemented and tested (26 on the known fixture) |
| VarDCT / lossy XYB | **not supported**; rejected with `QWJXL_ERR_UNSUPPORTED` |
| Alpha / extra channels | **not supported**; rejected with `QWJXL_ERR_UNSUPPORTED` |
| Animation, preview, multi-group, multi-pass, cropping, blending | **not supported**; rejected |
| Weighted predictor (6), predictors 10-13, property 8 or 15+, Palette, Squeeze, other RCTs, LZ77, loop filters, ICC | **not supported**; rejected |
| Encoder output: container wrapper, lossy, alpha, multi-group | **not implemented** (bare lossless codestream only) |

The full per-capability matrix, with test names, sample SHA-256 values,
commands, dates and exit codes, is in [docs/capabilities.md](docs/capabilities.md).
The same matrix is available as machine-readable
[docs/capability-matrix.json](docs/capability-matrix.json). Every unsupported
standard feature is retained in the extension backlog (X01–X25) below; none is
counted as supported.

## API

One public header, `quirewise/jxl/jxl.h`, and one CMake target,
`Quirewise::Jxl`. The ABI is versioned with `QWJXL_ABI_VERSION` /
`qwjxl_abi_version()`; the package version is `0.9.0`.

```c
#include "quirewise/jxl/jxl.h"

QwJxlImage image;
QwJxlStatus status = qwjxl_decode(data, size, &image);
if (status == QWJXL_OK) {
    /* image.data is malloc-owned; image.format is RGB8 by default here. */
    qwjxl_image_free(&image);
}
```

Core entry points:

| Function | Purpose |
|---|---|
| `qwjxl_probe` | signature/container detection without decoding |
| `qwjxl_inspect` | container and header description; `decodable` is verified by decode |
| `qwjxl_decode` | native decode to `GRAY8`/`RGB8`/`GRAY16`/`RGB16` |
| `qwjxl_decode_rgb8` | convenience RGB24 decode (gray replicated, >8-bit scaled) |
| `qwjxl_encode_bound` | safe upper bound for encoder output |
| `qwjxl_encode` | lossless Modular encode (bare codestream) |
| `qwjxl_image_free`, `qwjxl_free` | release decoded buffers |

Error contract: `0` is success. Failures distinguish `INVALID_ARGUMENT`,
`OUT_OF_MEMORY`, `BUFFER_TOO_SMALL`, `MALFORMED` (not JXL, truncated, corrupt),
`UNSUPPORTED` (well-formed JXL outside the subset), `RESOURCE_LIMIT` and
`INTERNAL`. A failed decode zeroes the output image and retains no allocation.
The library never renders a best-effort guess for an unsupported feature.

Limits: decode accepts at most 4096 pixels per side and 128 MiB of output;
encode accepts at most 1024 pixels per side (single Modular group), 8-bit or
16-bit samples, RGB or grayscale.

## Build

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Options:

- `QUIREWISE_JXL_BUILD_SHARED=ON` builds `libquirewise_jxl` as a shared library
  (DLL on Windows); the default is a static library.
- `QUIREWISE_JXL_BUILD_TOOL=ON` builds `jxltool`.
- `QUIREWISE_JXL_BUILD_EXAMPLES=ON` builds `jxl_direct_call_example`.

There are no dependency source directories or `find_package` dependencies.

## Install and consume

```sh
cmake --install build --prefix /path/to/prefix
```

The install tree contains the public header, the static or shared library,
the CMake package (`QuirewiseJxlConfig.cmake`, exported target
`Quirewise::Jxl`), `jxltool`, and the documentation files. A consumer only
needs the installed package:

```cmake
cmake_minimum_required(VERSION 3.21)
project(consumer C)
find_package(QuirewiseJxl 0.9 CONFIG REQUIRED)
add_executable(consumer main.c)
target_link_libraries(consumer PRIVATE Quirewise::Jxl)
```

```c
#include "quirewise/jxl/jxl.h"   /* only the public header */
```

A ready example is in `examples/direct_call.c`; it compiles against both
installed static and shared packages.

Release packaging and `SHA256SUMS` generation/verification are described in
[docs/RELEASING.md](docs/RELEASING.md). The release script
`scripts/make_release.py` builds and tests the static and shared packages and
writes `quirewise-jxl-<version>-src.tar.gz`,
`quirewise-jxl-<version>-<platform>-{static,shared}.{tar.gz,zip}` and
`SHA256SUMS`; `--verify` checks every archive hash and rejects tampered or
internally marked archives.

## Command line tool

```sh
jxltool --version
jxltool probe input.jxl
jxltool info input.jxl
jxltool decode input.jxl output.rgb24
jxltool encode rgb 32 24 input.rgb output.jxl
jxltool encode gray 100 70 input.gray output.jxl
jxltool encode rgb16 32 24 input.rgb48 output.jxl
jxltool encode gray16 16 16 input.gray16 output.jxl
```

Exit codes: `0` ok, `2` usage/invalid arguments, `4` malformed or unsupported
input, `5` I/O error, `6` resource/limit error.

## Tests

| Suite | What it proves |
|---|---|
| `quirewise_jxl_decode_test` | known libjxl fixture decodes bit-exact; `jxlc` and `jxlp` containers; grayscale prefix-coded fixture; unsupported streams rejected; malformed containers and truncations rejected; limits and argument checks |
| `quirewise_jxl_encode_test` | RGB8/GRAY8/RGB16/GRAY16 round trips across sizes 1x1 to 1024x8, padded stride, determinism, bound and capacity contracts, invalid arguments |
| `quirewise_jxl_fuzz_smoke` | truncations and byte mutations of fixtures/containers never crash or return a buffer on failure; random encode/decode round trips |
| `quirewise_jxl_tool` | CLI probe/info/decode/encode behaviour against the fixtures |

External reference programs (ffmpeg with libjxl, ImageMagick) are used only in
offline authoring and cross-checks; no test or build step requires them. The
committed fixtures are static; their provenance and SHA-256 values are listed
in [tests/data/PROVENANCE.md](tests/data/PROVENANCE.md).

## 后续扩展清单（扩展计划 / Extension backlog / Extension list）

This is the retained backlog of unsupported or unverified JPEG XL standard
features and planned extensions. **None of these items is implemented or
counted as supported in 0.9.0, no placeholder exists, and the list is not a
release-date commitment.** Only implementation, tests and evidence move an
item out of this list and into the matrix. The full table with standard
sections, bit-depth/tool impact and notes is in
[docs/capabilities.md](docs/capabilities.md);
the same IDs are in [docs/capability-matrix.json](docs/capability-matrix.json).

| Priority | IDs | Unsupported / unverified areas |
|---|---|---|
| P1 | X01–X11 | VarDCT/lossy decode (X01) and encode (X02); loop filters gab/EPF (X03); alpha/extra channels (X04); animation and preview frames (X05); multi-group/multi-pass/LF frames (X06); cropping, blending and reference frames (X07); orientation 2–8 and intrinsic size (X08); weighted predictor (6), predictors 10–13, MA properties 8/15+ and general MA trees (X09); Palette/Squeeze and RCT other than 0/26 (X10); ICC, non-sRGB colour encodings, XYB colour and tone mapping (X11) |
| P2 | X12–X20 | lossless JPEG recompression/`jbrd` (X12); encoder compression efficiency and context modelling (X13); LZ77 symbol streams (X14); 10/12-bit encode, 1–7/17–31-bit integer and float depths, 10/12-bit decode verification (X15); full container/metadata semantics incl. `brob`/`jbrd`/`jxli`/level enforcement (X16); encoder-side container writing (X17); direct YCbCr/CMYK/XYB and high-depth extra-channel output (X18); streaming/random-access/resource APIs (X19); encoder and `jxltool` options (X20) |
| P3 | X21–X25 | Linux/macOS/MSVC/ARM platform runs (X21); ASan/LSan/UBSan, fuzz and performance campaigns (X22); conformance/corpus expansion incl. independent 16-bit and 10/12-bit samples (X23); API/ABI enhancements (X24); real clang-18 cleanliness / `quirewise-check` / reproducible-release tooling (X25) |

Multi-page is **N/A** for JPEG XL: the format has no paged-document model;
its frames are animation/layer/reference frames, not pages. Animation is
unsupported and listed as X05. There are no placeholder success paths: the
old Image JXL encode stub (constant `-5`) was replaced by a real lossless
encoder, and everything outside the supported subset returns
`QWJXL_ERR_UNSUPPORTED` (or `QWJXL_ERR_MALFORMED` for corrupt input).

## Scope and limits

The decoder implements the lossless Modular subset needed for the Quirewise
image pipeline:

- single-group, single-section frames with a global MA tree;
- ANS or Huffman entropy bundles (no LZ77 symbol streams);
- 8/10/12/16-bit integer samples, RGB or grayscale, no extra channels;
- reversible colour transform 0 (identity) or 26 (verified against the known
  fixture), no Palette/Squeeze;
- MA tree properties 0-7 and 9-14; predictors 0, 1, 2, 4, 5, 7, 8, 9;
- no loop filtering (`gab`/EPF), cropping, blending, animation, preview,
  orientation other than 1, or ICC profiles.

The encoder produces single-group lossless Modular codestreams for RGB8,
GRAY8, RGB16 and GRAY16 with one leaf predictor (clamped gradient), one
residual ANS histogram, and no colour transform. 16-bit and 8-bit samples are
reproduced exactly. It does not produce containers, VarDCT, lossy or alpha
output.

## Licence and provenance

Apache-2.0. See [LICENSE](LICENSE), [SECURITY.md](SECURITY.md) and
[DEPENDENCIES.md](DEPENDENCIES.md).

The decoder is a first-party migration of the in-tree Quirewise JPEG XL
modules (`jxl_ans`, `jxl_decoder`, `jxl_histogram`, `jxl_histograms`,
`jxl_huffman`, `jxl_modular`, `jxl_parser`) with the fixes and scope
restrictions documented in [CHANGELOG.md](CHANGELOG.md) and
[docs/migration.md](docs/migration.md). Fixtures encoded by libjxl are
CC0-1.0 deterministic synthetic patterns; see `tests/data/PROVENANCE.md`.
