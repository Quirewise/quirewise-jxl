# Migration from the in-tree Quirewise JPEG XL modules

The decoder was migrated from the JPEG XL implementation that lived in
`quirewise-image` under `src/v03/image/src/formats/image/` (7 C files, 6
headers, Apache-2.0, Quirewise contributors). No external project source, library,
port or generated table was introduced. The encoder and the container
reader/writer support are new first-party code in this repository.

## File mapping

| Old file (`quirewise-image`) | New file (`quirewise-jxl`) | Notes |
|---|---|---|
| `jxl_decoder.h`, `jxl_decoder.c` | `src/jxl_internal.h`, `src/jxl_bits.c`, `src/jxl_headers.c` | Bit reader and SizeHeader / ImageMetadata / FrameHeader parsing; ColourEncoding parsing corrected to the standard layout; statuses classified as malformed vs unsupported |
| `jxl_ans.h`, `jxl_ans.c` | `src/jxl_ans.c` | Alias table and rANS decoder migrated; added standard rANS alias-table inverse (`qwjxl_ans_build_inverse`) and encoder-side state transitions |
| `jxl_histogram.h`, `jxl_histogram.c` | `src/jxl_histogram.c` | Histogram reader migrated with the logcount prefix table; added matching histogram writer |
| `jxl_histograms.h`, `jxl_histograms.c` | `src/jxl_entropy.c` | Multi-context bundle and context map migrated; LZ77 is rejected instead of partially decoded; prefix-code path implemented end to end |
| `jxl_huffman.h`, `jxl_huffman.c` | `src/jxl_huffman.c` | Prefix-code tables/decoder migrated; use fixed for tree/group entropy bundles (no 32-bit ANS state is consumed when prefix coded) |
| `jxl_modular.h`, `jxl_modular.c` | `src/jxl_modular.c` | Group header, MA tree, channel decoding, inverse RCT migrated; added tree validation; predictors restricted to the verified set; unsupported transforms rejected |
| `jxl_parser.c` | container logic in `src/jxl_headers.c`; decode pipeline in `src/jxl_decode.c`; encoder in `src/jxl_encode.c`; public helpers in `src/jxl_public.c` | Box parsing from `qwimage_jxl_probe` extended to full container unwrapping (`jxlc`, `jxlp`, `jxll`, metadata skipping); probe/decode split from the public API |
| Image-side stub `qwimage_jxl_encode_page` (`optional_codec_stubs.c`) | `src/jxl_encode.c` | The `-5` placeholder is replaced by a real lossless Modular encoder |

## Function mapping

| Old symbol | New symbol |
|---|---|
| `qwimage_jxl_probe` | `qwjxl_probe` |
| `qwimage_jxl_decode_page` | `qwjxl_decode` (native) / `qwjxl_decode_rgb8` (legacy-compatible RGB24) |
| `qwimage_jxl_encode_page` (placeholder `-5`) | `qwjxl_encode` (real lossless Modular encoder) |
| `qwjxl_reader_init`, `qwjxl_read_bits*`, `qwjxl_align_byte` | same names in `jxl_bits.c` |
| `qwjxl_read_signature`, `qwjxl_read_size`, `qwjxl_read_image_metadata`, `qwjxl_read_frame_header` | same names in `jxl_headers.c` |
| `qwjxl_ans_build`, `qwjxl_ans_init`, `qwjxl_ans_read`, `qwjxl_hybrid_uint` | same names in `jxl_ans.c` |
| `qwjxl_read_histogram`, `qwjxl_flat_histogram`, `qwjxl_varlen_uint8/16` | same names in `jxl_histogram.c` |
| `qwjxl_decode_histograms` | `qwjxl_decode_code` in `jxl_entropy.c` |
| `qwjxl_symbol_value` | same name in `jxl_entropy.c` |
| `qwjxl_huff_read`, `qwjxl_huff_symbol` | same names in `jxl_huffman.c` |
| `qwjxl_read_group_header`, `qwjxl_decode_tree`, `qwjxl_decode_channel`, `qwjxl_inverse_rct` | same names in `jxl_modular.c`; added `qwjxl_validate_tree` and `qwjxl_predict_value` |
| `QwPageImage` RGB24 result | `QwJxlImage` (native depth and channel layout); `qwjxl_decode_rgb8` reproduces the old RGB24 result |

## Behavioural changes and fixes

- `QwImageStatus`/`QW_STATUS_*` and the Image allocator are replaced by
  `QwJxlStatus`, `qwjxl_image_free` and `qwjxl_free`. The library has no
  dependency on `quirewise-types`, `quirewise-core` or `quirewise-image`.
- ColourEncoding is parsed per ISO/IEC 18181-1 (all-default, want_icc, colour
  space enum, white point, primaries, transfer, intent). The old parser
  treated the all-default bit as `want_icc` and could not read non-sRGB
  encodings.
- The old decoder unconditionally checked the ANS signature after tree
  decoding and unconditionally read a 32-bit ANS state for tree and channel
  streams. Prefix-coded bundles were therefore mis-decoded. The new decoder
  conditions both on the entropy coding mode, which enables the known
  grayscale prefix fixture and the nested prefix context map of the known
  RGB fixture.
- Unsupported features are rejected explicitly (`QWJXL_ERR_UNSUPPORTED`) rather
  than approximated: VarDCT/XYB, extra channels, ICC, LZ77, weighted/self-
  correcting predictors and predictors 10-13, MA-tree property 8 and 15+,
  Palette/Squeeze transforms, RCTs other than 0 and 26, multi-group/multi-pass
  frames, cropping, blending, animation/preview, orientation != 1 and loop
  filters. The old `inverse_rct` and predictor code for unverified variants is
  retained only where verified; unsupported variants are rejected before use.
- Container support is new: the old probe validated boxes but decoding started
  at byte 0, so containers could not be decoded. `jxlc`, `jxlp` (including
  pieces separated by metadata boxes), `jxll` and `ftyp` are now unwrapped and
  validated; unknown metadata boxes are skipped.
- Bit depths 8 and 16 are decoded natively (10/12 bit go through the same
  decoder path into 16-bit output, without committed fixtures). The old
  decoder down-scaled everything to RGB24.
- The encoder is real: single-group lossless Modular, predictor 5, tuned ANS
  histograms (simple one/two-symbol or general logcount form), no colour
  transform. It is independently cross-decoded by libjxl for RGB8, GRAY8,
  RGB16 and GRAY16.

## What was intentionally not migrated

- The Image format registration, provider plumbing, `QwPageImage` conversion
  and the encode stub remain outside this repository; the Image adapter is
  owned by the Image integration layer.
- No generated tables or third-party constants were added. The logcount table
  and the code-length-code table are ISO/IEC 18181-1 format constants that
  were already present in the in-tree Quirewise decoder source.
- `tests/data/PROVENANCE.md` records the external fixture origin; the
  libjxl-generated fixtures are data, not code, and are not used as a build or
  test dependency.
