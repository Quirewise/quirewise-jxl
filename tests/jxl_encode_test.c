/* Encoder tests: lossless round trips for RGB8/GRAY8/RGB16/GRAY16, padded
 * strides, deterministic output, capacity/bound contracts and invalid input. */
#include "quirewise/jxl/jxl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg);      \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static uint32_t rng_state = 0x12345678u;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static unsigned char *make_gradient(uint32_t w, uint32_t h, int channels,
                                    int bits16)
{
    size_t bps = bits16 ? 2u : 1u;
    size_t row = (size_t)w * (size_t)channels * bps;
    unsigned char *pixels = (unsigned char *)malloc(row * (size_t)h);
    uint32_t x, y;
    int c;

    if (!pixels) return NULL;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            for (c = 0; c < channels; ++c) {
                uint32_t v;
                size_t o = ((size_t)y * w + x) * (size_t)channels * bps +
                           (size_t)c * bps;

                if (channels == 1)
                    v = (x * 251u + y * 239u) / (w + h ? (w + h) : 1u);
                else if (c == 0)
                    v = w > 1u ? (x * 255u) / (w - 1u) : 0u;
                else if (c == 1)
                    v = h > 1u ? (y * 255u) / (h - 1u) : 0u;
                else
                    v = (x + y) * 255u / (w + h > 0u ? (w + h - 2u) : 1u);
                if (bits16) {
                    v = (v * 65535u) / 255u;
                    pixels[o] = (unsigned char)(v & 0xffu);
                    pixels[o + 1u] = (unsigned char)((v >> 8) & 0xffu);
                } else {
                    pixels[o] = (unsigned char)(v & 0xffu);
                }
            }
        }
    }
    return pixels;
}

static unsigned char *make_random(uint32_t w, uint32_t h, int channels,
                                  int bits16)
{
    size_t bps = bits16 ? 2u : 1u;
    size_t row = (size_t)w * (size_t)channels * bps;
    unsigned char *pixels = (unsigned char *)malloc(row * (size_t)h);
    size_t i;

    if (!pixels) return NULL;
    for (i = 0; i < row * (size_t)h; ++i) {
        uint32_t v = rng_next();
        if (bits16)
            pixels[i] = (unsigned char)(v & 0xffu);
        else
            pixels[i] = (unsigned char)(v & 0xffu);
    }
    return pixels;
}

static unsigned char *make_solid(uint32_t w, uint32_t h, int channels,
                                 int bits16)
{
    size_t bps = bits16 ? 2u : 1u;
    size_t row = (size_t)w * (size_t)channels * bps;
    unsigned char *pixels = (unsigned char *)malloc(row * (size_t)h);
    size_t pixel, i;
    static const unsigned char rgb[3] = { 17u, 200u, 99u };

    if (!pixels) return NULL;
    for (pixel = 0; pixel < (size_t)w * h; ++pixel) {
        for (i = 0; i < (size_t)channels; ++i) {
            size_t o = (pixel * (size_t)channels + i) * bps;
            unsigned v = bits16 ? (unsigned)rgb[i] * 257u : rgb[i];

            if (bits16) {
                pixels[o] = (unsigned char)(v & 0xffu);
                pixels[o + 1u] = (unsigned char)((v >> 8) & 0xffu);
            } else {
                pixels[o] = (unsigned char)v;
            }
        }
    }
    return pixels;
}

static QwJxlPixelFormat format_for(int channels, int bits16)
{
    if (bits16) return channels == 1 ? QWJXL_PIXEL_GRAY16 : QWJXL_PIXEL_RGB16;
    return channels == 1 ? QWJXL_PIXEL_GRAY8 : QWJXL_PIXEL_RGB8;
}

static unsigned char *expected_rgb8(const unsigned char *native, uint32_t w,
                                    uint32_t h, int channels, int bits16)
{
    size_t count = (size_t)w * h;
    unsigned char *rgb = (unsigned char *)malloc(count * 3u);
    size_t i;

    if (!rgb) return NULL;
    for (i = 0; i < count; ++i) {
        int k;

        for (k = 0; k < 3; ++k) {
            int src = channels == 1 ? 0 : k;

            if (bits16) {
                size_t o = (i * (size_t)channels + (size_t)src) * 2u;
                uint32_t v = (uint32_t)native[o] |
                             ((uint32_t)native[o + 1u] << 8);
                uint32_t scaled = (uint32_t)(((uint64_t)v * 255u + 32767u) /
                                             65535u);

                rgb[i * 3u + (size_t)k] =
                    (unsigned char)(scaled > 255u ? 255u : scaled);
            } else {
                rgb[i * 3u + (size_t)k] =
                    native[i * (size_t)channels + (size_t)src];
            }
        }
    }
    return rgb;
}

static void roundtrip_case(const char *label, uint32_t w, uint32_t h,
                           int channels, int bits16,
                           unsigned char *owned_pixels)
{
    size_t bps = bits16 ? 2u : 1u;
    size_t stride = (size_t)w * (size_t)channels * bps;
    size_t total = stride * (size_t)h;
    QwJxlImage image;
    QwJxlImage decoded;
    QwJxlInfo info;
    QwJxlPixelFormat format = format_for(channels, bits16);
    size_t bound;
    unsigned char *out;
    size_t out_size = 0;
    unsigned char *rgb = NULL;
    unsigned char *exp_rgb = NULL;
    unsigned char *packed = NULL;
    uint32_t dw = 0, dh = 0;
    QwJxlStatus status;

    if (!owned_pixels) {
        CHECK(0, label);
        return;
    }
    bound = qwjxl_encode_bound(w, h, (uint32_t)channels, bits16 ? 16u : 8u);
    CHECK(bound > total, "bound exceeds raw sample bytes");
    out = (unsigned char *)malloc(bound);
    if (!out) {
        free(owned_pixels);
        CHECK(0, label);
        return;
    }
    memset(&image, 0, sizeof(image));
    image.data = owned_pixels;
    image.size = total;
    image.width = w;
    image.height = h;
    image.channels = (uint32_t)channels;
    image.bits_per_sample = bits16 ? 16u : 8u;
    image.stride = stride;
    image.format = format;
    status = qwjxl_encode(&image, out, bound, &out_size);
    CHECK(status == QWJXL_OK, label);
    CHECK(out_size > 0u && out_size <= bound, "encoded size within bound");
    CHECK(out_size >= 2u && out[0] == 0xffu && out[1] == 0x0au,
          "encoded codestream signature");
    CHECK(qwjxl_probe(out, out_size) == 1, "probe own codestream");
    memset(&info, 0, sizeof(info));
    CHECK(qwjxl_inspect(out, out_size, &info) == QWJXL_OK,
          "inspect own codestream");
    CHECK(info.width == w && info.height == h, "inspect dimensions");
    CHECK(info.channels == (uint32_t)channels &&
              info.bits_per_sample == (bits16 ? 16u : 8u),
          "inspect colour model");
    CHECK(info.modular == 1 && info.xyb_encoded == 0 && info.container == 0,
          "inspect Modular bare codestream");
    CHECK(info.decodable == 1, "inspect own stream decodable");

    memset(&decoded, 0, sizeof(decoded));
    status = qwjxl_decode(out, out_size, &decoded);
    CHECK(status == QWJXL_OK, "decode own codestream");
    if (status == QWJXL_OK) {
        CHECK(decoded.format == format, "roundtrip pixel format");
        CHECK(decoded.width == w && decoded.height == h,
              "roundtrip dimensions");
        CHECK(decoded.channels == (uint32_t)channels &&
                  decoded.bits_per_sample == (bits16 ? 16u : 8u),
              "roundtrip colour model");
        CHECK(decoded.stride == stride && decoded.size == total,
              "roundtrip stride/size");
        if (decoded.data && decoded.size == total)
            CHECK(memcmp(decoded.data, owned_pixels, total) == 0,
                  "roundtrip exact samples");
    }
    status = qwjxl_decode_rgb8(out, out_size, &rgb, &dw, &dh);
    CHECK(status == QWJXL_OK && dw == w && dh == h, "roundtrip rgb8 dims");
    exp_rgb = expected_rgb8(owned_pixels, w, h, channels, bits16);
    if (rgb && exp_rgb)
        CHECK(memcmp(rgb, exp_rgb, (size_t)w * h * 3u) == 0,
              "roundtrip rgb8 scaling");
    qwjxl_free(rgb);
    free(exp_rgb);
    qwjxl_image_free(&decoded);
    free(out);
    free(owned_pixels);
    (void)packed;
}

static void test_roundtrips(void)
{
    roundtrip_case("rgb8 gradient 32x24", 32u, 24u, 3, 0,
                   make_gradient(32u, 24u, 3, 0));
    roundtrip_case("rgb8 random 37x29", 37u, 29u, 3, 0,
                   make_random(37u, 29u, 3, 0));
    roundtrip_case("rgb8 solid 8x8", 8u, 8u, 3, 0,
                   make_solid(8u, 8u, 3, 0));
    roundtrip_case("rgb8 solid 1x1", 1u, 1u, 3, 0,
                   make_solid(1u, 1u, 3, 0));
    roundtrip_case("gray8 gradient 100x70", 100u, 70u, 1, 0,
                   make_gradient(100u, 70u, 1, 0));
    roundtrip_case("gray8 random 37x29", 37u, 29u, 1, 0,
                   make_random(37u, 29u, 1, 0));
    roundtrip_case("rgb8 gradient 257x129", 257u, 129u, 3, 0,
                   make_gradient(257u, 129u, 3, 0));
    roundtrip_case("rgb8 random 1024x8", 1024u, 8u, 3, 0,
                   make_random(1024u, 8u, 3, 0));
    roundtrip_case("rgb16 gradient 32x24", 32u, 24u, 3, 1,
                   make_gradient(32u, 24u, 3, 1));
    roundtrip_case("rgb16 random 17x13", 17u, 13u, 3, 1,
                   make_random(17u, 13u, 3, 1));
    roundtrip_case("gray16 random 17x13", 17u, 13u, 1, 1,
                   make_random(17u, 13u, 1, 1));
    roundtrip_case("gray16 gradient 100x70", 100u, 70u, 1, 1,
                   make_gradient(100u, 70u, 1, 1));
}

static void test_padded_stride(void)
{
    enum { W = 23, H = 17, CH = 3 };
    const size_t row = W * CH;
    const size_t stride = row + 7u;
    unsigned char *pixels = (unsigned char *)malloc(stride * H);
    unsigned char *packed = (unsigned char *)malloc(row * H);
    QwJxlImage image;
    QwJxlImage decoded;
    size_t bound;
    unsigned char *out;
    size_t out_size = 0;
    uint32_t y;
    QwJxlStatus status;

    CHECK(pixels != NULL && packed != NULL, "padded buffers");
    if (!pixels || !packed) {
        free(pixels);
        free(packed);
        return;
    }
    memset(pixels, 0xee, stride * H);
    for (y = 0; y < H; ++y) {
        uint32_t x;
        for (x = 0; x < W; ++x) {
            unsigned char *dst = pixels + (size_t)y * stride + (size_t)x * CH;
            dst[0] = (unsigned char)(x * 11u);
            dst[1] = (unsigned char)(y * 13u);
            dst[2] = (unsigned char)(x + y);
            memcpy(packed + (size_t)y * row + (size_t)x * CH, dst, CH);
        }
    }
    memset(&image, 0, sizeof(image));
    image.data = pixels;
    image.size = stride * H;
    image.width = W;
    image.height = H;
    image.channels = CH;
    image.bits_per_sample = 8u;
    image.stride = stride;
    image.format = QWJXL_PIXEL_RGB8;
    bound = qwjxl_encode_bound(W, H, CH, 8u);
    out = bound ? (unsigned char *)malloc(bound) : NULL;
    CHECK(out != NULL, "padded encode buffer");
    if (!out) {
        free(pixels);
        free(packed);
        return;
    }
    status = qwjxl_encode(&image, out, bound, &out_size);
    CHECK(status == QWJXL_OK, "encode padded stride");
    memset(&decoded, 0, sizeof(decoded));
    status = qwjxl_decode(out, out_size, &decoded);
    CHECK(status == QWJXL_OK, "decode padded stride stream");
    if (status == QWJXL_OK && decoded.data)
        CHECK(decoded.size == row * H &&
                  memcmp(decoded.data, packed, row * H) == 0,
              "padded rows encoded without padding bytes");
    qwjxl_image_free(&decoded);
    free(out);
    free(pixels);
    free(packed);
}

static void test_determinism_and_limits(void)
{
    enum { W = 16, H = 16 };
    unsigned char *pixels = make_random(W, H, 3, 0);
    QwJxlImage image;
    unsigned char *a, *b;
    size_t bound, asize = 0, bsize = 0;
    QwJxlStatus status;

    CHECK(pixels != NULL, "determinism pixels");
    if (!pixels) return;
    memset(&image, 0, sizeof(image));
    image.data = pixels;
    image.size = (size_t)W * H * 3u;
    image.width = W;
    image.height = H;
    image.channels = 3u;
    image.bits_per_sample = 8u;
    image.stride = W * 3u;
    image.format = QWJXL_PIXEL_RGB8;
    bound = qwjxl_encode_bound(W, H, 3u, 8u);
    a = (unsigned char *)malloc(bound);
    b = (unsigned char *)malloc(bound);
    CHECK(a != NULL && b != NULL, "determinism buffers");
    if (a && b) {
        status = qwjxl_encode(&image, a, bound, &asize);
        CHECK(status == QWJXL_OK, "determinism encode 1");
        status = qwjxl_encode(&image, b, bound, &bsize);
        CHECK(status == QWJXL_OK, "determinism encode 2");
        CHECK(asize == bsize && memcmp(a, b, asize) == 0,
              "encoder output is deterministic");
        /* Capacity too small. */
        bsize = 123u;
        status = qwjxl_encode(&image, b, 1u, &bsize);
        CHECK(status == QWJXL_ERR_BUFFER_TOO_SMALL,
              "small capacity returns BUFFER_TOO_SMALL");
        CHECK(bsize == 0u, "small capacity clears out_size");
    }
    free(a);
    free(b);
    free(pixels);

    /* Bound contract. */
    CHECK(qwjxl_encode_bound(0u, 1u, 3u, 8u) == 0u, "bound rejects width 0");
    CHECK(qwjxl_encode_bound(1025u, 1u, 3u, 8u) == 0u,
          "bound rejects oversized width");
    CHECK(qwjxl_encode_bound(1u, 1025u, 3u, 8u) == 0u,
          "bound rejects oversized height");
    CHECK(qwjxl_encode_bound(1u, 1u, 2u, 8u) == 0u,
          "bound rejects channel count");
    CHECK(qwjxl_encode_bound(1u, 1u, 3u, 10u) == 0u,
          "bound rejects unsupported depth");
    CHECK(qwjxl_encode_bound(32u, 24u, 3u, 8u) > 0u, "bound accepts rgb8");
    CHECK(qwjxl_encode_bound(32u, 24u, 3u, 16u) > 0u, "bound accepts rgb16");
}

static void test_invalid_arguments(void)
{
    enum { W = 8, H = 8 };
    unsigned char pixels[W * H * 3];
    unsigned char out[4096];
    size_t out_size = 99u;
    QwJxlImage image;
    QwJxlImage decoded;
    QwJxlStatus status;

    memset(pixels, 0x33, sizeof(pixels));
    memset(&image, 0, sizeof(image));
    image.data = pixels;
    image.size = sizeof(pixels);
    image.width = W;
    image.height = H;
    image.channels = 3u;
    image.bits_per_sample = 8u;
    image.stride = W * 3u;
    image.format = QWJXL_PIXEL_RGB8;

    CHECK(qwjxl_encode(NULL, out, sizeof(out), &out_size) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "encode NULL image");
    out_size = 99u;
    CHECK(qwjxl_encode(&image, NULL, sizeof(out), &out_size) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "encode NULL output");
    out_size = 99u;
    CHECK(qwjxl_encode(&image, out, sizeof(out), NULL) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "encode NULL out_size");

    image.width = 0u;
    out_size = 99u;
    CHECK(qwjxl_encode(&image, out, sizeof(out), &out_size) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "encode zero width");
    image.width = 1025u;
    CHECK(qwjxl_encode(&image, out, sizeof(out), &out_size) ==
              QWJXL_ERR_RESOURCE_LIMIT,
          "encode oversized dimensions");
    CHECK(out_size == 0u, "oversized encode clears out_size");
    image.width = W;

    image.channels = 1u;
    CHECK(qwjxl_encode(&image, out, sizeof(out), &out_size) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "encode RGB8 format with wrong channel count");
    image.channels = 3u;

    image.bits_per_sample = 16u;
    CHECK(qwjxl_encode(&image, out, sizeof(out), &out_size) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "encode RGB8 format with wrong bit depth");
    image.bits_per_sample = 8u;

    image.format = (QwJxlPixelFormat)99;
    CHECK(qwjxl_encode(&image, out, sizeof(out), &out_size) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "encode unknown pixel format");
    image.format = QWJXL_PIXEL_RGB8;

    image.stride = W * 3u - 1u;
    CHECK(qwjxl_encode(&image, out, sizeof(out), &out_size) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "encode stride smaller than row");
    image.stride = W * 3u;

    image.size = sizeof(pixels) - 1u;
    CHECK(qwjxl_encode(&image, out, sizeof(out), &out_size) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "encode short input buffer");
    image.size = sizeof(pixels);

    image.data = NULL;
    CHECK(qwjxl_encode(&image, out, sizeof(out), &out_size) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "encode NULL pixel data");
    image.data = pixels;

    /* Zero stride means tightly packed. */
    image.stride = 0u;
    out_size = 0u;
    status = qwjxl_encode(&image, out, sizeof(out), &out_size);
    CHECK(status == QWJXL_OK && out_size > 0u, "zero stride is packed");
    memset(&decoded, 0, sizeof(decoded));
    status = qwjxl_decode(out, out_size, &decoded);
    CHECK(status == QWJXL_OK && decoded.data != NULL &&
              decoded.size == sizeof(pixels) &&
              memcmp(decoded.data, pixels, sizeof(pixels)) == 0,
          "zero stride round trip");
    qwjxl_image_free(&decoded);
}

int main(void)
{
    test_roundtrips();
    test_padded_stride();
    test_determinism_and_limits();
    test_invalid_arguments();
    if (failures != 0) {
        fprintf(stderr, "jxl_encode_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("jxl_encode_test: ok");
    return 0;
}
