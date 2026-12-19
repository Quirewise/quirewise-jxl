/* Fuzz smoke tests: mutated/truncated codestreams and containers must never
 * crash, must not return a buffer on failure, and random encoder inputs must
 * round trip exactly. */
#include "quirewise/jxl/jxl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef QUIREWISE_JXL_DATA_DIR
#  define QUIREWISE_JXL_DATA_DIR "tests/data"
#endif

static int failures = 0;
static uint32_t rng_state = 0xc0ffee42u;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg);      \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static unsigned char *read_rel(const char *rel, size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    unsigned char *data;

    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_JXL_DATA_DIR, rel);
    file = fopen(path, "rb");
    if (!file) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    length = ftell(file);
    if (length < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    data = (unsigned char *)malloc((size_t)length + 1u);
    if (!data) {
        fclose(file);
        return NULL;
    }
    if (length > 0 && fread(data, 1, (size_t)length, file) != (size_t)length) {
        free(data);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return data;
}

static void exercise(const unsigned char *data, size_t size, const char *label)
{
    QwJxlInfo info;
    QwJxlImage image;
    unsigned char *rgb = NULL;
    uint32_t w = 0, h = 0;
    QwJxlStatus status;
    int probe = qwjxl_probe(data, size);

    (void)probe;
    (void)qwjxl_inspect(data, size, &info);
    memset(&image, 0, sizeof(image));
    status = qwjxl_decode(data, size, &image);
    if (status == QWJXL_OK) {
        size_t expected;

        CHECK(image.data != NULL && image.width > 0u && image.height > 0u,
              label);
        CHECK(image.channels == 1u || image.channels == 3u, label);
        CHECK(image.bits_per_sample >= 8u && image.bits_per_sample <= 16u,
              label);
        expected = (size_t)image.width * (size_t)image.height *
                   (size_t)image.channels *
                   (image.bits_per_sample == 8u ? 1u : 2u);
        CHECK(image.size == expected && image.stride * image.height == expected,
              label);
        qwjxl_image_free(&image);
    } else {
        CHECK(image.data == NULL && image.size == 0u && image.width == 0u &&
                  image.height == 0u && image.stride == 0u,
              label);
    }
    status = qwjxl_decode_rgb8(data, size, &rgb, &w, &h);
    if (status == QWJXL_OK) {
        CHECK(rgb != NULL && w > 0u && h > 0u, label);
        qwjxl_free(rgb);
    } else {
        CHECK(rgb == NULL && w == 0u && h == 0u, label);
    }
}

static void fuzz_file(const char *path)
{
    size_t size = 0;
    unsigned char *data = read_rel(path, &size);
    unsigned char *mut;
    size_t i;

    CHECK(data != NULL, path);
    if (!data) return;
    /* Truncations. */
    for (i = 0; i <= size; i += 37u) {
        exercise(data, i, "truncated input");
    }
    exercise(data, size - 1u, "one byte short");
    /* Byte mutations. */
    mut = (unsigned char *)malloc(size);
    if (mut) {
        for (i = 0; i < size; i += 7u) {
            memcpy(mut, data, size);
            mut[i] = (unsigned char)(mut[i] ^ 0xffu);
            exercise(mut, size, "byte mutation");
        }
        for (i = 0; i < 64u; ++i) {
            size_t pos = rng_next() % size;
            memcpy(mut, data, size);
            mut[pos] = (unsigned char)rng_next();
            exercise(mut, size, "random mutation");
        }
        free(mut);
    }
    free(data);
}

static void fuzz_roundtrip(void)
{
    int iteration;

    for (iteration = 0; iteration < 40; ++iteration) {
        uint32_t width = 1u + rng_next() % 40u;
        uint32_t height = 1u + rng_next() % 32u;
        int channels = (rng_next() & 1u) != 0u ? 3 : 1;
        int bits16 = (rng_next() & 1u) != 0u;
        size_t bps = bits16 ? 2u : 1u;
        size_t stride = (size_t)width * (size_t)channels * bps;
        size_t total = stride * (size_t)height;
        unsigned char *pixels = (unsigned char *)malloc(total);
        QwJxlImage image;
        QwJxlImage decoded;
        unsigned char *out;
        size_t bound;
        size_t out_size = 0;
        QwJxlStatus status;
        size_t i;

        if (!pixels) continue;
        for (i = 0; i < total; ++i) pixels[i] = (unsigned char)rng_next();
        memset(&image, 0, sizeof(image));
        image.data = pixels;
        image.size = total;
        image.width = width;
        image.height = height;
        image.channels = (uint32_t)channels;
        image.bits_per_sample = bits16 ? 16u : 8u;
        image.stride = stride;
        image.format = bits16
                           ? (channels == 1 ? QWJXL_PIXEL_GRAY16
                                            : QWJXL_PIXEL_RGB16)
                           : (channels == 1 ? QWJXL_PIXEL_GRAY8
                                            : QWJXL_PIXEL_RGB8);
        bound = qwjxl_encode_bound(width, height, (uint32_t)channels,
                                   bits16 ? 16u : 8u);
        out = bound ? (unsigned char *)malloc(bound) : NULL;
        CHECK(out != NULL, "fuzz encode buffer");
        if (!out) {
            free(pixels);
            continue;
        }
        status = qwjxl_encode(&image, out, bound, &out_size);
        CHECK(status == QWJXL_OK, "fuzz encode");
        memset(&decoded, 0, sizeof(decoded));
        status = qwjxl_decode(out, out_size, &decoded);
        CHECK(status == QWJXL_OK, "fuzz decode");
        if (status == QWJXL_OK) {
            CHECK(decoded.format == image.format &&
                      decoded.width == width && decoded.height == height &&
                      decoded.size == total &&
                      decoded.data != NULL &&
                      memcmp(decoded.data, pixels, total) == 0,
                  "fuzz roundtrip exact");
        }
        qwjxl_image_free(&decoded);
        free(out);
        free(pixels);
    }
}

int main(void)
{
    fuzz_file("ci/image/jxl_lossless_32x24.jxl");
    fuzz_file("ci/image/jxl_gray_16x16_random.jxl");
    fuzz_file("container/jxl_lossless_32x24_jxlc.jxl");
    fuzz_file("container/jxl_lossless_32x24_jxlp.jxl");
    fuzz_file("unsupported/vardct_lossy_32x24.jxl");
    fuzz_roundtrip();
    if (failures != 0) {
        fprintf(stderr, "jxl_fuzz_smoke: %d failure(s)\n", failures);
        return 1;
    }
    puts("jxl_fuzz_smoke: ok");
    return 0;
}
