/*
 * Direct-call example for quirewise-jxl.
 *
 * Uses only the public header <quirewise/jxl/jxl.h>:
 *   - without arguments: encodes a small synthetic RGB image, decodes it and
 *     verifies the round trip;
 *   - with <input.jxl>: probes, inspects and decodes the file, then encodes
 *     the decoded image again (optionally writing the new codestream).
 *
 * Build via the CMake target jxl_direct_call_example, or against an installed
 * package:
 *   find_package(QuirewiseJxl 0.9 CONFIG REQUIRED)
 *   target_link_libraries(app PRIVATE Quirewise::Jxl)
 */
#include "quirewise/jxl/jxl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *read_all(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    unsigned char *data;
    long length;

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
    *size = (size_t)length;
    return data;
}

static int roundtrip_demo(void)
{
    enum { W = 23, H = 17 };
    uint8_t pixels[W * H * 3];
    QwJxlImage image;
    QwJxlImage decoded;
    size_t bound;
    uint8_t *encoded;
    size_t encoded_size = 0;
    QwJxlStatus status;
    int x, y;

    for (y = 0; y < H; ++y) {
        for (x = 0; x < W; ++x) {
            size_t o = ((size_t)y * W + (size_t)x) * 3u;
            pixels[o] = (uint8_t)((x * 255) / (W - 1));
            pixels[o + 1u] = (uint8_t)((y * 255) / (H - 1));
            pixels[o + 2u] = (uint8_t)(((x + y) * 255) / (W + H - 2));
        }
    }
    memset(&image, 0, sizeof(image));
    image.data = pixels;
    image.size = sizeof(pixels);
    image.width = W;
    image.height = H;
    image.channels = 3;
    image.bits_per_sample = 8;
    image.stride = W * 3;
    image.format = QWJXL_PIXEL_RGB8;

    bound = qwjxl_encode_bound(image.width, image.height, image.channels,
                               image.bits_per_sample);
    if (bound == 0) return 1;
    encoded = (uint8_t *)malloc(bound);
    if (!encoded) return 1;
    status = qwjxl_encode(&image, encoded, bound, &encoded_size);
    if (status != QWJXL_OK) {
        fprintf(stderr, "encode failed: %s\n", qwjxl_status_string(status));
        free(encoded);
        return 1;
    }
    memset(&decoded, 0, sizeof(decoded));
    status = qwjxl_decode(encoded, encoded_size, &decoded);
    if (status != QWJXL_OK) {
        fprintf(stderr, "decode failed: %s\n", qwjxl_status_string(status));
        free(encoded);
        return 1;
    }
    if (decoded.width != W || decoded.height != H ||
        decoded.format != QWJXL_PIXEL_RGB8 ||
        decoded.size != sizeof(pixels) ||
        memcmp(decoded.data, pixels, sizeof(pixels)) != 0) {
        fprintf(stderr, "round trip mismatch\n");
        qwjxl_image_free(&decoded);
        free(encoded);
        return 1;
    }
    printf("roundtrip ok: %ux%u rgb8 -> %zu bytes -> %ux%u rgb8\n",
           (unsigned)W, (unsigned)H, encoded_size, decoded.width,
           decoded.height);
    qwjxl_image_free(&decoded);
    free(encoded);
    return 0;
}

static int decode_file(const char *input, const char *output)
{
    size_t size = 0;
    unsigned char *data = read_all(input, &size);
    QwJxlInfo info;
    QwJxlImage image;
    QwJxlStatus status;
    size_t bound;
    uint8_t *encoded;
    size_t encoded_size = 0;

    if (!data) {
        fprintf(stderr, "cannot read %s\n", input);
        return 1;
    }
    printf("probe: %d\n", qwjxl_probe(data, size));
    status = qwjxl_inspect(data, size, &info);
    if (status != QWJXL_OK) {
        fprintf(stderr, "inspect failed: %s\n", qwjxl_status_string(status));
        free(data);
        return 1;
    }
    printf("image: %ux%u %u-bit %u channel(s), container=%d, modular=%d, "
           "decodable=%d\n",
           info.width, info.height, info.bits_per_sample, info.channels,
           info.container, info.modular, info.decodable);
    memset(&image, 0, sizeof(image));
    status = qwjxl_decode(data, size, &image);
    if (status != QWJXL_OK) {
        fprintf(stderr, "decode failed: %s\n", qwjxl_status_string(status));
        free(data);
        return 1;
    }
    printf("decoded: %ux%u format=%d stride=%zu size=%zu\n", image.width,
           image.height, (int)image.format, image.stride, image.size);
    bound = qwjxl_encode_bound(image.width, image.height, image.channels,
                               image.bits_per_sample);
    encoded = bound ? (uint8_t *)malloc(bound) : NULL;
    if (!encoded) {
        qwjxl_image_free(&image);
        free(data);
        return 1;
    }
    status = qwjxl_encode(&image, encoded, bound, &encoded_size);
    if (status != QWJXL_OK) {
        fprintf(stderr, "re-encode failed: %s\n", qwjxl_status_string(status));
        free(encoded);
        qwjxl_image_free(&image);
        free(data);
        return 1;
    }
    printf("re-encoded: %zu bytes\n", encoded_size);
    if (output) {
        FILE *file = fopen(output, "wb");

        if (!file || fwrite(encoded, 1, encoded_size, file) != encoded_size) {
            fprintf(stderr, "cannot write %s\n", output);
            if (file) fclose(file);
            free(encoded);
            qwjxl_image_free(&image);
            free(data);
            return 1;
        }
        fclose(file);
    }
    free(encoded);
    qwjxl_image_free(&image);
    free(data);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
        printf("quirewise-jxl %s (abi %u)\n", qwjxl_version_string(),
               (unsigned)qwjxl_abi_version());
        return 0;
    }
    if (argc >= 2) return decode_file(argv[1], argc >= 3 ? argv[2] : NULL);
    return roundtrip_demo();
}
