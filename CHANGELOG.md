# Changelog

All notable changes to this project are documented here. The format follows
Keep a Changelog and the project adheres to Semantic Versioning.

## [Unreleased]

### Added

- Explicit extension backlog X01–X25 in `README.md` and `docs/capabilities.md`
  (priority, standard section, bit-depth/tool impact, unsupported/unverified
  status, no-placeholder and non-commitment statements, multi-page N/A).
- Machine-readable `docs/capability-matrix.json` with the same capability and
  extension-backlog structure (schema-compatible entry fields plus top-level and
  per-entry `extension_backlog`).
- `scripts/make_release.py`: builds, tests and installs static/shared packages,
  writes source/static/shared archives and `SHA256SUMS`, verifies archive
  hashes and screens archive contents (no internal markers or host paths;
  LF/UTF-8 text), with `--verify` and tamper rejection. Archives use fixed
  timestamps, normalized LF text, and `jxltool.exe`/`libquirewise_jxl.dll` are
  linked without PE build timestamps whenever the active linker accepts the
  flag (CMake `CheckLinkerFlag`: applied for GCC MinGW and MSVC, skipped for
  Zig CC), so the same commit and toolchain reproduce the archives
  byte-for-byte.

### Changed

- `.gitattributes` now enforces LF for every text file (`* text=auto eol=lf`)
  so fresh Windows checkouts cannot introduce CRLF files.
- `.gitignore` drops the temporary-directory literal and ignores generated
  `dist/` output; generated release directories are not committed.
- Release documentation (`docs/RELEASING.md`) describes the six release
  classes, source-archive rebuild, archive consumption and checksum/tamper
  verification.

## [0.9.0] - 2026-12-16

First release as a standalone repository; the lossless Modular decoder was
migrated from the in-tree Quirewise JPEG XL modules, and a real lossless
Modular encoder was added.

### Added

- Public C11 API in the `qwjxl_` namespace (`quirewise/jxl/jxl.h`):
  `qwjxl_abi_version`, `qwjxl_version_string`, `qwjxl_probe`, `qwjxl_inspect`,
  `qwjxl_decode`, `qwjxl_decode_rgb8`, `qwjxl_encode_bound`, `qwjxl_encode`,
  `qwjxl_image_free`, `qwjxl_free`, `qwjxl_status_string`.
- ISO/IEC 18181-2 container reading: `JXL ` signature box, `ftyp`, `jxll`,
  single `jxlc`, and `jxlp` partial codestreams (including pieces separated
  by metadata boxes); unknown metadata boxes are skipped.
- Lossless Modular decoder for 8/10/12/16-bit integer RGB and grayscale,
  ANS and prefix-coded entropy bundles, global MA tree, and reversible colour
  transforms 0 and 26.
- Lossless Modular encoder for RGB8, GRAY8, RGB16 and GRAY16 up to 1024 pixels
  per side: single group, clamped-gradient predictor, tuned ANS residual
  histogram, no colour transform.
- CMake package with install rules, exported `Quirewise::Jxl` target,
  static/shared library options, ABI versioning and symbol visibility control.
- `jxltool` command line tool and `jxl_direct_call_example` example.
- Decoder, encoder, fuzz-smoke and CLI tests; static fixtures with provenance.
- GitHub Actions CI for Linux/macOS/Windows and a release workflow with
  SHA-256 checksum generation (`scripts/make_sha256sums.py`).

### Changed and fixed

- ColourEncoding parsing corrected to ISO/IEC 18181-1; non-sRGB colour
  encodings are no longer misread.
- Prefix-coded tree and channel entropy bundles are decoded correctly (ANS
  state/signature handling is conditional on the entropy coding mode).
- Unsupported features are rejected with `QWJXL_ERR_UNSUPPORTED` and malformed
  input with `QWJXL_ERR_MALFORMED`; the old decoder mapped both to `-5`.
- Reversible colour transform decoding is restricted to the verified types 0
  and 26; unverified MA-tree predictors/properties and transforms are rejected
  instead of producing different pixels.

### Known limitations

- VarDCT, lossy, alpha/extra channels, LZ77, weighted predictors, Palette and
  Squeeze transforms, multi-group/multi-pass frames, cropping, blending,
  animation, preview, ICC profiles, loop filters and orientation other than 1
  are not supported.
- The encoder writes bare lossless codestreams only (no container, lossy or
  alpha output), and 10/12-bit encoding is not exposed.
- Local verification so far is Windows x64 with MSYS2 gcc 15.2.0 and Zig CC
  0.17.1 (static and shared); the CI workflow covers Linux, macOS and Windows
  but those jobs are not part of the local verification recorded for this
  release.
