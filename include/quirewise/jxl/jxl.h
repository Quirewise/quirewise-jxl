#ifndef QUIREWISE_JXL_H
#define QUIREWISE_JXL_H

/*
 * Quirewise JPEG XL (ISO/IEC 18181) codec, first-party implementation.
 *
 * Zero dependencies: the translation units under src/ use only the C standard
 * library. There is no libjxl, no external table and no third-party code in
 * the build.
 *
 * Decoder coverage (lossless Modular subset):
 *
 *   - bare codestreams (FF 0A) and ISO/IEC 18181-2 containers with a single
 *     `jxlc` box or a sequence of `jxlp` partial-codestream boxes;
 *   - integer bit depths 8, 10, 12 and 16 (8 and 16 are exercised by the
 *     repository tests; 10/12-bit samples are stored in 16-bit output);
 *   - RGB (3 channels) and grayscale (1 channel) colour encodings;
 *   - lossless Modular frames carried in a single group (GlobalModular),
 *     with ANS or prefix-coded (Huffman) entropy bundles, a global MA tree,
 *     and reversible colour transforms 0 (identity) and 26 (the transform
 *     used by the reference fixture);
 *   - MA tree properties 0-7 and 9-14, and predictors 0, 1, 2, 4, 5, 7, 8, 9.
 *
 * Decoder rejects with QWJXL_ERR_UNSUPPORTED (never renders a best-effort
 * guess): VarDCT/lossy XYB frames, extra channels such as alpha, ICC colour
 * descriptions, LZ77-coded symbols, weighted/self-correcting predictors
 * (6, 10-13), MA-tree property 8 or 15+, Palette or Squeeze transforms, RCT
 * types other than 0 and 26, multi-group/multi-pass frames, cropped or
 * blended frames, animation/preview frames, orientation other than 1, and
 * loop filters. Malformed or truncated input returns QWJXL_ERR_MALFORMED.
 *
 * Encoder coverage: lossless Modular frames in a single group (up to
 * QWJXL_MAX_ENCODE_DIMENSION pixels per side) for GRAY8, RGB8, GRAY16 and
 * RGB16 input. The output is a bare codestream (not wrapped in a container).
 * Every supported input decodes back to identical samples.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define QUIREWISE_JXL_VERSION_MAJOR 0u
#define QUIREWISE_JXL_VERSION_MINOR 9u
#define QUIREWISE_JXL_VERSION_PATCH 0u
#define QUIREWISE_JXL_VERSION_STRING "0.9.0"

/* Bumped only for ABI-incompatible changes to the declarations below. */
#define QWJXL_ABI_VERSION 1u

/*
 * Symbol visibility/import-export decoration. Static builds leave this
 * empty. Shared builds on Windows use dllexport/dllimport; GCC/Clang builds
 * export only the functions marked QWJXL_API.
 */
#if defined(_WIN32) && defined(QUIREWISE_JXL_SHARED)
#  if defined(QUIREWISE_JXL_BUILDING)
#    define QWJXL_API __declspec(dllexport)
#  else
#    define QWJXL_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) && defined(QUIREWISE_JXL_BUILDING)
#  define QWJXL_API __attribute__((visibility("default")))
#else
#  define QWJXL_API
#endif

/* Hard limits enforced by the public entry points. */
#define QWJXL_MAX_ENCODE_DIMENSION 1024u
#define QWJXL_MAX_DECODE_DIMENSION 4096u
#define QWJXL_MAX_DECODE_OUTPUT_BYTES ((size_t)128u * 1024u * 1024u)

/* ABI version of the linked library. */
QWJXL_API uint32_t qwjxl_abi_version(void);

/* "MAJOR.MINOR.PATCH" of the linked library. */
QWJXL_API const char *qwjxl_version_string(void);

/*
 * Status codes. 0 is success; negatives classify the failure. Error
 * categories are stable and callers may branch on them.
 */
typedef enum QwJxlStatus {
    QWJXL_OK = 0,
    QWJXL_ERR_INVALID_ARGUMENT = -1,
    QWJXL_ERR_OUT_OF_MEMORY = -2,
    QWJXL_ERR_BUFFER_TOO_SMALL = -3,
    QWJXL_ERR_MALFORMED = -4,     /* not JXL, truncated, or corrupt */
    QWJXL_ERR_UNSUPPORTED = -5,   /* valid JXL outside the supported subset */
    QWJXL_ERR_RESOURCE_LIMIT = -11,
    QWJXL_ERR_INTERNAL = -14
} QwJxlStatus;

/* Human-readable name for a status code (never NULL). */
QWJXL_API const char *qwjxl_status_string(QwJxlStatus status);

/*
 * Pixel layouts accepted by qwjxl_encode and produced by qwjxl_decode:
 *
 *   QWJXL_PIXEL_GRAY8   one 8-bit sample per pixel
 *   QWJXL_PIXEL_RGB8    three 8-bit samples per pixel (R, G, B)
 *   QWJXL_PIXEL_GRAY16  one 16-bit sample per pixel, little-endian bytes
 *   QWJXL_PIXEL_RGB16   three 16-bit samples per pixel, little-endian bytes
 *
 * Rows are stored top to bottom with no padding inside a row; `stride` is
 * the byte distance between row starts.
 */
typedef enum QwJxlPixelFormat {
    QWJXL_PIXEL_GRAY8 = 1,
    QWJXL_PIXEL_RGB8 = 2,
    QWJXL_PIXEL_GRAY16 = 3,
    QWJXL_PIXEL_RGB16 = 4
} QwJxlPixelFormat;

/*
 * Decoded image or encoder input. `data` is owned by the struct when it
 * comes from qwjxl_decode and must be released with qwjxl_image_free().
 */
typedef struct QwJxlImage {
    uint8_t *data;             /* owned pixel bytes; NULL for an empty image */
    size_t size;               /* bytes in `data` */
    uint32_t width;
    uint32_t height;
    uint32_t channels;         /* 1 (gray) or 3 (RGB) */
    uint32_t bits_per_sample;  /* native sample depth: 8, 10, 12 or 16 */
    size_t stride;             /* bytes between row starts */
    QwJxlPixelFormat format;
} QwJxlImage;

/*
 * Header-level description produced by qwjxl_inspect.
 *
 * `decodable` is 1 when qwjxl_decode() succeeds for this input and 0
 * otherwise. inspect verifies this by attempting the decode (a full decode
 * of supported images), so callers that need both inspection and pixels
 * should decode first and inspect only metadata when performance matters.
 */
typedef struct QwJxlInfo {
    uint32_t width;
    uint32_t height;
    uint32_t channels;         /* colour channels: 1 or 3; 0 when unknown */
    uint32_t bits_per_sample;
    uint32_t extra_channels;
    uint32_t orientation;      /* Exif-style 1..8; 1 when absent */
    int floating_point;        /* 1 when samples are floating point */
    int xyb_encoded;           /* 1 when the codestream is XYB/VarDCT */
    int modular;               /* 1 when the first frame is Modular */
    int container;             /* 1 when the input was a JXL container */
    int jxl_level;             /* 0 when undeclared, else 5 or 10 */
    int has_alpha;             /* 1 when an alpha extra channel is declared */
    int decodable;             /* 1 when qwjxl_decode succeeds on this input */
} QwJxlInfo;

/*
 * Returns 1 when `data` starts with a JXL codestream signature or is a
 * structurally valid JXL container holding a codestream; 0 otherwise.
 * Does not validate the entropy-coded frame payload.
 */
QWJXL_API int qwjxl_probe(const uint8_t *data, size_t size);

/*
 * Parses container and codestream headers without decoding pixels.
 * Returns QWJXL_OK and fills *out_info for well-formed headers, including
 * streams whose frame payload is outside the supported subset.
 * Returns QWJXL_ERR_MALFORMED when the headers cannot be parsed.
 */
QWJXL_API QwJxlStatus qwjxl_inspect(const uint8_t *data, size_t size,
                                    QwJxlInfo *out_info);

/*
 * Decodes a supported lossless Modular JXL image.
 *
 * On success *out_image describes a malloc-owned pixel buffer (release with
 * qwjxl_image_free) in the native format: 8-bit samples for 8-bit streams,
 * native 16-bit little-endian samples for 10/12/16-bit streams. `format`
 * reports the storage layout (GRAY8/RGB8 or GRAY16/RGB16) and
 * `bits_per_sample` reports the source depth.
 * On failure *out_image is zeroed and no allocation is retained.
 */
QWJXL_API QwJxlStatus qwjxl_decode(const uint8_t *data, size_t size,
                                   QwJxlImage *out_image);

/*
 * Convenience wrapper matching the legacy Quirewise image pipeline: decodes
 * any supported image into a newly allocated RGB24 buffer (row-major, no
 * padding), replicating grayscale and scaling >8-bit samples down with
 * round-to-nearest. The buffer is released with qwjxl_free().
 *
 * Any output pointer may be NULL. On failure no allocation is retained.
 */
QWJXL_API QwJxlStatus qwjxl_decode_rgb8(const uint8_t *data, size_t size,
                                        uint8_t **out_pixels,
                                        uint32_t *out_width,
                                        uint32_t *out_height);

/*
 * Upper bound on the byte length of qwjxl_encode output for the given
 * geometry. Returns 0 when arguments are outside the encoder limits.
 */
QWJXL_API size_t qwjxl_encode_bound(uint32_t width, uint32_t height,
                                    uint32_t channels,
                                    uint32_t bits_per_sample);

/*
 * Encodes an image as a lossless Modular JXL codestream (bare codestream,
 * lossless, 4:4:4 / full resolution).
 *
 * `image` must be GRAY8, RGB8, GRAY16 or RGB16. `width` and `height` must be
 * in 1..QWJXL_MAX_ENCODE_DIMENSION. `stride` may be 0 (packed) or at least
 * row_bytes; `size` must cover the addressed rows.
 *
 * On success writes the codestream into `out`, stores its length through
 * `out_size` and returns QWJXL_OK. Returns QWJXL_ERR_BUFFER_TOO_SMALL when
 * `out_capacity` is insufficient (call qwjxl_encode_bound first) and
 * QWJXL_ERR_RESOURCE_LIMIT for dimensions above the encoder limit.
 */
QWJXL_API QwJxlStatus qwjxl_encode(const QwJxlImage *image, uint8_t *out,
                                   size_t out_capacity, size_t *out_size);

/* Releases the pixel buffer of a decoded image and zeroes the struct. */
QWJXL_API void qwjxl_image_free(QwJxlImage *image);

/* Releases a buffer returned by qwjxl_decode_rgb8. NULL is accepted. */
QWJXL_API void qwjxl_free(void *pointer);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_JXL_H */
