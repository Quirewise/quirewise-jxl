/* jxltool: small command line front end for quirewise-jxl.
 *
 * Usage:
 *   jxltool --version
 *   jxltool probe <input.jxl>
 *   jxltool info <input.jxl>
 *   jxltool decode <input.jxl> <output.rgb24>
 *   jxltool encode <gray|rgb|gray16|rgb16> <width> <height> <input.raw> <output.jxl>
 */
#include "quirewise/jxl/jxl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int exit_for_status(QwJxlStatus status)
{
    switch (status) {
    case QWJXL_OK: return 0;
    case QWJXL_ERR_INVALID_ARGUMENT: return 2;
    case QWJXL_ERR_MALFORMED:
    case QWJXL_ERR_UNSUPPORTED: return 4;
    case QWJXL_ERR_BUFFER_TOO_SMALL:
    case QWJXL_ERR_RESOURCE_LIMIT:
    case QWJXL_ERR_OUT_OF_MEMORY: return 6;
    default: return 1;
    }
}

static unsigned char *read_file(const char *path, size_t *out_size)
{
    FILE *file = fopen(path, "rb");
    unsigned char *buffer;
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
    buffer = (unsigned char *)malloc(length > 0 ? (size_t)length : 1u);
    if (!buffer) {
        fclose(file);
        return NULL;
    }
    if (length > 0 && fread(buffer, 1, (size_t)length, file) !=
                          (size_t)length) {
        free(buffer);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return buffer;
}

static int write_file(const char *path, const void *data, size_t size)
{
    FILE *file = fopen(path, "wb");

    if (!file) return 0;
    if (size > 0 && fwrite(data, 1, size, file) != size) {
        fclose(file);
        return 0;
    }
    return fclose(file) == 0;
}

static int cmd_probe(const char *path)
{
    size_t size = 0;
    unsigned char *data = read_file(path, &size);
    int result;

    if (!data) {
        fprintf(stderr, "jxltool: cannot read %s\n", path);
        return 5;
    }
    result = qwjxl_probe(data, size);
    printf("probe: %d\n", result);
    free(data);
    return result ? 0 : 4;
}

static int cmd_info(const char *path)
{
    size_t size = 0;
    unsigned char *data = read_file(path, &size);
    QwJxlInfo info;
    QwJxlStatus status;

    if (!data) {
        fprintf(stderr, "jxltool: cannot read %s\n", path);
        return 5;
    }
    status = qwjxl_inspect(data, size, &info);
    if (status != QWJXL_OK) {
        fprintf(stderr, "jxltool: inspect failed: %s (%d)\n",
                qwjxl_status_string(status), (int)status);
        free(data);
        return exit_for_status(status);
    }
    printf("format: jxl\n");
    printf("container: %d\n", info.container);
    printf("level: %d\n", info.jxl_level);
    printf("size: %ux%u\n", info.width, info.height);
    printf("channels: %u\n", info.channels);
    printf("bits_per_sample: %u\n", info.bits_per_sample);
    printf("extra_channels: %u\n", info.extra_channels);
    printf("alpha: %d\n", info.has_alpha);
    printf("floating_point: %d\n", info.floating_point);
    printf("xyb_encoded: %d\n", info.xyb_encoded);
    printf("modular: %d\n", info.modular);
    printf("orientation: %u\n", info.orientation);
    printf("decodable: %d\n", info.decodable);
    free(data);
    return 0;
}

static int cmd_decode(const char *in_path, const char *out_path)
{
    size_t size = 0;
    unsigned char *data = read_file(in_path, &size);
    unsigned char *pixels = NULL;
    uint32_t width = 0, height = 0;
    QwJxlStatus status;

    if (!data) {
        fprintf(stderr, "jxltool: cannot read %s\n", in_path);
        return 5;
    }
    status = qwjxl_decode_rgb8(data, size, &pixels, &width, &height);
    free(data);
    if (status != QWJXL_OK) {
        fprintf(stderr, "jxltool: decode failed: %s (%d)\n",
                qwjxl_status_string(status), (int)status);
        return exit_for_status(status);
    }
    if (!write_file(out_path, pixels, (size_t)width * (size_t)height * 3u)) {
        fprintf(stderr, "jxltool: cannot write %s\n", out_path);
        qwjxl_free(pixels);
        return 5;
    }
    printf("decoded: %ux%u rgb24\n", width, height);
    qwjxl_free(pixels);
    return 0;
}

static int cmd_encode(const char *format, unsigned long width,
                      unsigned long height, const char *in_path,
                      const char *out_path)
{
    size_t size = 0;
    unsigned char *data = read_file(in_path, &size);
    QwJxlImage image;
    QwJxlPixelFormat pixel_format;
    size_t bound;
    unsigned char *out;
    size_t out_size = 0;
    QwJxlStatus status;

    if (!data) {
        fprintf(stderr, "jxltool: cannot read %s\n", in_path);
        return 5;
    }
    if (strcmp(format, "rgb") == 0) pixel_format = QWJXL_PIXEL_RGB8;
    else if (strcmp(format, "gray") == 0) pixel_format = QWJXL_PIXEL_GRAY8;
    else if (strcmp(format, "rgb16") == 0) pixel_format = QWJXL_PIXEL_RGB16;
    else if (strcmp(format, "gray16") == 0) pixel_format = QWJXL_PIXEL_GRAY16;
    else {
        fprintf(stderr, "jxltool: unknown format %s\n", format);
        free(data);
        return 2;
    }
    memset(&image, 0, sizeof(image));
    image.data = data;
    image.width = (uint32_t)width;
    image.height = (uint32_t)height;
    image.format = pixel_format;
    image.channels = (pixel_format == QWJXL_PIXEL_GRAY8 ||
                      pixel_format == QWJXL_PIXEL_GRAY16) ? 1u : 3u;
    image.bits_per_sample = (pixel_format == QWJXL_PIXEL_RGB8 ||
                             pixel_format == QWJXL_PIXEL_GRAY8) ? 8u : 16u;
    image.stride = (size_t)image.width * (size_t)image.channels *
                   (image.bits_per_sample == 8u ? 1u : 2u);
    image.size = size;
    bound = qwjxl_encode_bound(image.width, image.height, image.channels,
                               image.bits_per_sample);
    if (bound == 0u) {
        fprintf(stderr, "jxltool: invalid image geometry\n");
        free(data);
        return 2;
    }
    out = (unsigned char *)malloc(bound);
    if (!out) {
        free(data);
        return 6;
    }
    status = qwjxl_encode(&image, out, bound, &out_size);
    free(data);
    if (status != QWJXL_OK) {
        fprintf(stderr, "jxltool: encode failed: %s (%d)\n",
                qwjxl_status_string(status), (int)status);
        free(out);
        return exit_for_status(status);
    }
    if (!write_file(out_path, out, out_size)) {
        fprintf(stderr, "jxltool: cannot write %s\n", out_path);
        free(out);
        return 5;
    }
    printf("encoded: %ux%u %s -> %zu bytes\n", (unsigned)width,
           (unsigned)height, format, out_size);
    free(out);
    return 0;
}

static void print_usage(void)
{
    fprintf(stderr,
            "usage:\n"
            "  jxltool --version\n"
            "  jxltool probe <input.jxl>\n"
            "  jxltool info <input.jxl>\n"
            "  jxltool decode <input.jxl> <output.rgb24>\n"
            "  jxltool encode <gray|rgb|gray16|rgb16> <width> <height> "
            "<input.raw> <output.jxl>\n");
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        print_usage();
        return 2;
    }
    if (strcmp(argv[1], "--version") == 0) {
        printf("jxltool %s (abi %u)\n", qwjxl_version_string(),
               (unsigned)qwjxl_abi_version());
        return 0;
    }
    if (strcmp(argv[1], "probe") == 0 && argc == 3)
        return cmd_probe(argv[2]);
    if (strcmp(argv[1], "info") == 0 && argc == 3)
        return cmd_info(argv[2]);
    if (strcmp(argv[1], "decode") == 0 && argc == 4)
        return cmd_decode(argv[2], argv[3]);
    if (strcmp(argv[1], "encode") == 0 && argc == 7) {
        char *end_w = NULL, *end_h = NULL;
        unsigned long width = strtoul(argv[3], &end_w, 10);
        unsigned long height = strtoul(argv[4], &end_h, 10);
        if (!end_w || *end_w != '\0' || !end_h || *end_h != '\0') {
            fprintf(stderr, "jxltool: invalid dimensions\n");
            return 2;
        }
        return cmd_encode(argv[2], width, height, argv[5], argv[6]);
    }
    print_usage();
    return 2;
}
