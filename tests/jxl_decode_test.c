/* Decoder tests: independent known inputs, containers, unsupported paths and
 * malformed-input negative cases. Uses only the public header. */
#include "quirewise/jxl/jxl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef QUIREWISE_JXL_DATA_DIR
#  define QUIREWISE_JXL_DATA_DIR "tests/data"
#endif

static int failures = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg);      \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static unsigned char *read_rel(const char *rel, size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    unsigned char *data;

    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_JXL_DATA_DIR, rel);
    file = fopen(path, "rb");
    if (!file) {
        fprintf(stderr, "cannot open %s\n", path);
        return NULL;
    }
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

static int image_is_zeroed(const QwJxlImage *image)
{
    return image->data == NULL && image->size == 0u && image->width == 0u &&
           image->height == 0u && image->stride == 0u;
}

static void expect_reject(const unsigned char *data, size_t size,
                          QwJxlStatus expected, const char *label)
{
    QwJxlImage image;
    QwJxlStatus status;
    unsigned char *pixels = (unsigned char *)&image;
    uint32_t w = 7u, h = 7u;

    memset(&image, 0, sizeof(image));
    status = qwjxl_decode(data, size, &image);
    CHECK(status == expected, label);
    CHECK(image_is_zeroed(&image), "failed decode leaves output zeroed");
    status = qwjxl_decode_rgb8(data, size, &pixels, &w, &h);
    CHECK(status == expected, label);
    CHECK(pixels == NULL && w == 0u && h == 0u,
          "failed decode_rgb8 clears outputs");
}

static void test_known_rgb8(void)
{
    size_t size = 0, ref_size = 0;
    unsigned char *data = read_rel("ci/image/jxl_lossless_32x24.jxl", &size);
    unsigned char *ref =
        read_rel("ci/image/jxl_lossless_32x24.rgb24", &ref_size);
    QwJxlInfo info;
    QwJxlImage image;
    unsigned char *rgb = NULL;
    uint32_t w = 0, h = 0;
    QwJxlStatus status;

    CHECK(data != NULL && ref != NULL, "known fixtures readable");
    if (!data || !ref) {
        free(data);
        free(ref);
        return;
    }
    CHECK(size == 805u && ref_size == 2304u, "fixture sizes");
    CHECK(qwjxl_probe(data, size) == 1, "probe known codestream");
    memset(&info, 0, sizeof(info));
    status = qwjxl_inspect(data, size, &info);
    CHECK(status == QWJXL_OK, "inspect known codestream");
    CHECK(info.width == 32u && info.height == 24u, "known dimensions");
    CHECK(info.channels == 3u && info.bits_per_sample == 8u,
          "known colour model");
    CHECK(info.extra_channels == 0u && info.has_alpha == 0,
          "known has no alpha");
    CHECK(info.floating_point == 0 && info.xyb_encoded == 0,
          "known is integer, non-XYB");
    CHECK(info.modular == 1 && info.container == 0 && info.jxl_level == 0,
          "known is bare Modular codestream");
    CHECK(info.orientation == 1u, "known orientation");
    CHECK(info.decodable == 1, "known is decodable");
    memset(&image, 0, sizeof(image));
    status = qwjxl_decode(data, size, &image);
    CHECK(status == QWJXL_OK, "decode known codestream");
    CHECK(image.width == 32u && image.height == 24u, "decoded dimensions");
    CHECK(image.channels == 3u && image.bits_per_sample == 8u,
          "decoded sample layout");
    CHECK(image.format == QWJXL_PIXEL_RGB8, "decoded format RGB8");
    CHECK(image.stride == 96u && image.size == 2304u, "decoded stride/size");
    if (image.data && ref_size == 2304u)
        CHECK(memcmp(image.data, ref, 2304u) == 0,
              "decoded pixels match independent reference");
    qwjxl_image_free(&image);
    CHECK(image_is_zeroed(&image), "image_free zeroes struct");
    status = qwjxl_decode_rgb8(data, size, &rgb, &w, &h);
    CHECK(status == QWJXL_OK && w == 32u && h == 24u, "decode_rgb8 dims");
    if (rgb && ref_size == 2304u)
        CHECK(memcmp(rgb, ref, 2304u) == 0, "decode_rgb8 matches reference");
    qwjxl_free(rgb);
    free(data);
    free(ref);
}

static void test_containers(void)
{
    static const char *files[2] = {
        "container/jxl_lossless_32x24_jxlc.jxl",
        "container/jxl_lossless_32x24_jxlp.jxl"
    };
    size_t ref_size = 0;
    unsigned char *ref =
        read_rel("ci/image/jxl_lossless_32x24.rgb24", &ref_size);
    int i;

    CHECK(ref != NULL && ref_size == 2304u, "container reference readable");
    for (i = 0; i < 2; ++i) {
        size_t size = 0;
        unsigned char *data = read_rel(files[i], &size);
        QwJxlInfo info;
        QwJxlImage image;
        unsigned char *rgb = NULL;
        uint32_t w = 0, h = 0;
        QwJxlStatus status;

        CHECK(data != NULL, files[i]);
        if (!data) continue;
        CHECK(qwjxl_probe(data, size) == 1, "probe container");
        memset(&info, 0, sizeof(info));
        status = qwjxl_inspect(data, size, &info);
        CHECK(status == QWJXL_OK, "inspect container");
        CHECK(info.container == 1 && info.jxl_level == 5,
              "container flag and level");
        CHECK(info.width == 32u && info.height == 24u && info.channels == 3u,
              "container dimensions");
        CHECK(info.modular == 1 && info.decodable == 1,
              "container is decodable Modular");
        memset(&image, 0, sizeof(image));
        status = qwjxl_decode(data, size, &image);
        CHECK(status == QWJXL_OK, "decode container");
        if (status == QWJXL_OK && image.data && ref)
            CHECK(image.size == 2304u && memcmp(image.data, ref, 2304u) == 0,
                  "container pixels match reference");
        qwjxl_image_free(&image);
        status = qwjxl_decode_rgb8(data, size, &rgb, &w, &h);
        CHECK(status == QWJXL_OK && w == 32u && h == 24u, "container rgb8");
        if (rgb && ref)
            CHECK(memcmp(rgb, ref, 2304u) == 0, "container rgb8 reference");
        qwjxl_free(rgb);
        free(data);
    }
    free(ref);
}

static void test_known_gray8(void)
{
    size_t size = 0, ref_size = 0;
    unsigned char *data = read_rel("ci/image/jxl_gray_16x16_random.jxl", &size);
    unsigned char *ref =
        read_rel("ci/image/jxl_gray_16x16_random.rgb24", &ref_size);
    QwJxlInfo info;
    QwJxlImage image;
    unsigned char *rgb = NULL;
    uint32_t w = 0, h = 0;
    QwJxlStatus status;
    size_t i;

    CHECK(data != NULL && ref != NULL, "gray fixtures readable");
    if (!data || !ref) {
        free(data);
        free(ref);
        return;
    }
    CHECK(qwjxl_probe(data, size) == 1, "probe gray stream");
    memset(&info, 0, sizeof(info));
    status = qwjxl_inspect(data, size, &info);
    CHECK(status == QWJXL_OK, "inspect gray stream");
    CHECK(info.width == 16u && info.height == 16u, "gray dimensions");
    CHECK(info.channels == 1u && info.bits_per_sample == 8u,
          "gray colour model");
    CHECK(info.modular == 1 && info.xyb_encoded == 0, "gray is Modular");
    CHECK(info.decodable == 1, "gray is decodable");
    memset(&image, 0, sizeof(image));
    status = qwjxl_decode(data, size, &image);
    CHECK(status == QWJXL_OK, "decode gray stream");
    CHECK(image.format == QWJXL_PIXEL_GRAY8 && image.channels == 1u,
          "gray native format");
    CHECK(image.stride == 16u && image.size == 256u, "gray stride/size");
    status = qwjxl_decode_rgb8(data, size, &rgb, &w, &h);
    CHECK(status == QWJXL_OK && w == 16u && h == 16u, "gray decode_rgb8");
    if (rgb && ref && ref_size == 768u)
        CHECK(memcmp(rgb, ref, 768u) == 0, "gray rgb8 matches reference");
    if (rgb && ref) {
        int replicated = 1;

        for (i = 0; i < 256u; ++i) {
            if (rgb[i * 3u] != ref[i * 3u] ||
                rgb[i * 3u + 1u] != ref[i * 3u + 1u] ||
                rgb[i * 3u + 2u] != ref[i * 3u + 2u])
                replicated = 0;
        }
        CHECK(replicated, "gray samples replicated across RGB");
    }
    qwjxl_free(rgb);
    qwjxl_image_free(&image);
    free(data);
    free(ref);
}

static void test_unsupported(void)
{
    struct Case {
        const char *path;
        QwJxlStatus decode_status;
        int check_info;
        uint32_t width, height;
        int has_alpha, xyb, modular;
    } cases[] = {
        { "unsupported/vardct_lossy_32x24.jxl", QWJXL_ERR_UNSUPPORTED, 1, 32u,
          24u, 0, 1, 0 },
        { "unsupported/alpha_rgba_16x16.jxl", QWJXL_ERR_UNSUPPORTED, 1, 16u,
          16u, 1, 0, 1 },
        { "unsupported/palette_checker_16x16.jxl", QWJXL_ERR_UNSUPPORTED, 1,
          16u, 16u, 0, 0, 1 },
        { "unsupported/property15_grad_32x24.jxl", QWJXL_ERR_UNSUPPORTED, 1,
          32u, 24u, 0, 0, 1 },
        { "unsupported/weighted_solid_8x8.jxl", QWJXL_ERR_UNSUPPORTED, 1, 8u,
          8u, 0, 0, 1 }
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        size_t size = 0;
        unsigned char *data = read_rel(cases[i].path, &size);
        QwJxlInfo info;

        CHECK(data != NULL, cases[i].path);
        if (!data) continue;
        CHECK(qwjxl_probe(data, size) == 1, "probe unsupported stream");
        memset(&info, 0, sizeof(info));
        CHECK(qwjxl_inspect(data, size, &info) == QWJXL_OK,
              "inspect unsupported stream");
        if (cases[i].check_info) {
            CHECK(info.width == cases[i].width &&
                      info.height == cases[i].height,
                  "unsupported dimensions reported");
            CHECK(info.has_alpha == cases[i].has_alpha,
                  "unsupported alpha flag reported");
            CHECK(info.xyb_encoded == cases[i].xyb,
                  "unsupported XYB flag reported");
            CHECK(info.modular == cases[i].modular,
                  "unsupported modular flag reported");
            CHECK(info.decodable == 0, "unsupported is not decodable");
        }
        expect_reject(data, size, cases[i].decode_status,
                      "unsupported decode rejected");
        free(data);
    }
}

static void test_malformed_containers(void)
{
    size_t size = 0, psize = 0;
    unsigned char *jxlc = read_rel("container/jxl_lossless_32x24_jxlc.jxl",
                                   &size);
    unsigned char *jxlp = read_rel("container/jxl_lossless_32x24_jxlp.jxl",
                                   &psize);
    unsigned char *mut;
    size_t pos, i;
    int jxlp_count;

    CHECK(jxlc != NULL && jxlp != NULL, "container fixtures readable");
    if (!jxlc || !jxlp) {
        free(jxlc);
        free(jxlp);
        return;
    }
    /* Corrupt the signature box size byte. */
    mut = (unsigned char *)malloc(size);
    memcpy(mut, jxlc, size);
    mut[0] = 0x01u;
    CHECK(qwjxl_probe(mut, size) == 0, "bad signature box rejected by probe");
    expect_reject(mut, size, QWJXL_ERR_MALFORMED, "bad container signature");
    free(mut);
    /* Corrupt the ftyp major brand ("jxl " at offset 20). */
    mut = (unsigned char *)malloc(size);
    memcpy(mut, jxlc, size);
    mut[20] = 'x';
    CHECK(qwjxl_probe(mut, size) == 0, "bad ftyp brand rejected by probe");
    expect_reject(mut, size, QWJXL_ERR_MALFORMED, "bad ftyp brand");
    free(mut);
    /* Truncate a valid container. */
    mut = (unsigned char *)malloc(size);
    memcpy(mut, jxlc, size);
    CHECK(qwjxl_probe(mut, size / 2u) == 0, "truncated container probe");
    expect_reject(mut, size / 2u, QWJXL_ERR_MALFORMED,
                  "truncated container rejected");
    free(mut);
    /* Corrupt the jxlc payload start byte. */
    {
        size_t type_pos = SIZE_MAX;

        for (i = 0; i + 4u <= size; ++i) {
            if (memcmp(jxlc + i, "jxlc", 4u) == 0) {
                type_pos = i;
                break;
            }
        }
        CHECK(type_pos != SIZE_MAX, "jxlc box located");
        if (type_pos != SIZE_MAX) {
            mut = (unsigned char *)malloc(size);
            memcpy(mut, jxlc, size);
            mut[type_pos + 4u] = 0x00u;
            CHECK(qwjxl_probe(mut, size) == 0, "bad jxlc start probe");
            expect_reject(mut, size, QWJXL_ERR_MALFORMED,
                          "bad jxlc codestream start");
            free(mut);
        }
    }
    /* jxlp sequence gap: second partial piece renumbered. */
    {
        pos = SIZE_MAX;
        jxlp_count = 0;
        for (i = 0; i + 8u <= psize; ++i) {
            if (memcmp(jxlp + i, "jxlp", 4u) == 0) {
                ++jxlp_count;
                if (jxlp_count == 2) pos = i;
            }
        }
        CHECK(pos != SIZE_MAX, "second jxlp box located");
        if (pos != SIZE_MAX) {
            mut = (unsigned char *)malloc(psize);
            memcpy(mut, jxlp, psize);
            mut[pos + 4u] = 5u; /* sequence index 5 instead of 1 */
            CHECK(qwjxl_probe(mut, psize) == 0, "jxlp gap rejected by probe");
            expect_reject(mut, psize, QWJXL_ERR_MALFORMED, "jxlp sequence gap");
            free(mut);
        }
    }
    /* jxlp without the last-piece flag. */
    {
        pos = SIZE_MAX;
        for (i = 0; i + 8u <= psize; ++i) {
            if (memcmp(jxlp + i, "jxlp", 4u) == 0) pos = i;
        }
        CHECK(pos != SIZE_MAX, "last jxlp box located");
        if (pos != SIZE_MAX) {
            mut = (unsigned char *)malloc(psize);
            memcpy(mut, jxlp, psize);
            mut[pos + 4u] &= 0x7fu;
            CHECK(qwjxl_probe(mut, psize) == 0, "jxlp no-last rejected");
            expect_reject(mut, psize, QWJXL_ERR_MALFORMED,
                          "jxlp missing last flag");
            free(mut);
        }
    }
    /* Mixing jxlc and jxlp must fail. */
    {
        unsigned char extra[16];

        mut = (unsigned char *)malloc(size + sizeof(extra));
        memcpy(mut, jxlc, size);
        memset(extra, 0, sizeof(extra));
        extra[3] = 12u; /* box size 12 */
        memcpy(extra + 4, "jxlp", 4u);
        memcpy(mut + size, extra, sizeof(extra));
        CHECK(qwjxl_probe(mut, size + sizeof(extra)) == 0,
              "mixed jxlc/jxlp rejected by probe");
        expect_reject(mut, size + sizeof(extra), QWJXL_ERR_MALFORMED,
                      "mixed jxlc/jxlp rejected");
        free(mut);
    }
    free(jxlc);
    free(jxlp);
}

static void test_truncations(void)
{
    size_t size = 0;
    unsigned char *data = read_rel("ci/image/jxl_lossless_32x24.jxl", &size);
    size_t cuts[] = { 1u, 2u, 3u, 5u, 8u, 10u, 11u, 12u, 20u, 40u, 100u,
                      200u, 400u, 600u, 700u, 800u, 804u };
    size_t i;

    CHECK(data != NULL && size == 805u, "truncation fixture");
    if (!data) return;
    for (i = 0; i < sizeof(cuts) / sizeof(cuts[0]); ++i) {
        expect_reject(data, cuts[i], QWJXL_ERR_MALFORMED,
                      "truncated codestream rejected");
    }
    free(data);
}

static void test_invalid_arguments(void)
{
    size_t size = 0;
    unsigned char *data = read_rel("ci/image/jxl_lossless_32x24.jxl", &size);
    QwJxlImage image;
    QwJxlInfo info;
    unsigned char *pixels = NULL;
    uint32_t w = 0, h = 0;
    unsigned char garbage[32];

    memset(garbage, 0x5a, sizeof(garbage));
    CHECK(data != NULL, "argument fixture readable");
    if (data) {
        CHECK(qwjxl_decode(data, size, NULL) == QWJXL_ERR_INVALID_ARGUMENT,
              "decode NULL out");
        CHECK(qwjxl_inspect(data, size, NULL) == QWJXL_ERR_INVALID_ARGUMENT,
              "inspect NULL out");
    }
    memset(&image, 0, sizeof(image));
    CHECK(qwjxl_decode(NULL, 10u, &image) == QWJXL_ERR_INVALID_ARGUMENT,
          "decode NULL data");
    CHECK(qwjxl_decode(data, 0u, &image) == QWJXL_ERR_MALFORMED,
          "decode empty input");
    CHECK(qwjxl_probe(NULL, 0u) == 0, "probe NULL");
    CHECK(qwjxl_inspect(NULL, 10u, &info) == QWJXL_ERR_INVALID_ARGUMENT,
          "inspect NULL data");
    CHECK(qwjxl_probe(garbage, sizeof(garbage)) == 0, "probe garbage");
    CHECK(qwjxl_inspect(garbage, sizeof(garbage), &info) ==
              QWJXL_ERR_MALFORMED,
          "inspect garbage");
    CHECK(qwjxl_decode(garbage, sizeof(garbage), &image) == QWJXL_ERR_MALFORMED,
          "decode garbage");
    CHECK(qwjxl_decode_rgb8(NULL, 0u, &pixels, &w, &h) ==
              QWJXL_ERR_INVALID_ARGUMENT,
          "decode_rgb8 NULL data");
    CHECK(pixels == NULL && w == 0u && h == 0u,
          "decode_rgb8 failure clears outputs");
    CHECK(qwjxl_status_string(QWJXL_OK) != NULL, "status string ok");
    CHECK(qwjxl_status_string(QWJXL_ERR_UNSUPPORTED) != NULL,
          "status string unsupported");
    CHECK(qwjxl_status_string((QwJxlStatus)-99) != NULL,
          "status string unknown");
    CHECK(qwjxl_abi_version() == QWJXL_ABI_VERSION, "ABI version");
    CHECK(strcmp(qwjxl_version_string(), QUIREWISE_JXL_VERSION_STRING) == 0,
          "version string");
    free(data);
}

static void test_resource_limit(void)
{
    /* Signature plus a SizeHeader declaring 5000x5000 (non-small sizes). */
    unsigned char buf[16];
    size_t bit = 0;
    int i;
    QwJxlImage image;
    QwJxlStatus status;

    memset(buf, 0, sizeof(buf));
    {
        unsigned char bits[128];
        size_t n = 0;
        unsigned char v;

        memset(bits, 0, sizeof(bits));
        for (i = 0; i < 8; ++i) bits[n++] = 0x00u; /* placeholder */
        /* signature FF 0A */
        bits[0] = 0xffu;
        bits[1] = 0x0au;
        n = 16u;
        /* small = 0 */
        bits[n >> 3] |= 0u;
        n++;
        /* ysize: selector 1 (bits: 1,0), then 13 bits value 4999 */
        bits[n >> 3] |= (1u << (n & 7u));
        n++;
        n++;
        for (i = 0; i < 13; ++i) {
            if ((4999u >> i) & 1u) bits[n >> 3] |= (1u << (n & 7u));
            n++;
        }
        /* ratio = 0 (3 bits) */
        n += 3u;
        /* xsize: selector 1, 13 bits 4999 */
        bits[n >> 3] |= (1u << (n & 7u));
        n++;
        n++;
        for (i = 0; i < 13; ++i) {
            if ((4999u >> i) & 1u) bits[n >> 3] |= (1u << (n & 7u));
            n++;
        }
        for (bit = 0; bit < (n + 7u) / 8u && bit < sizeof(buf); ++bit)
            buf[bit] = bits[bit];
        v = (unsigned char)((n + 7u) / 8u);
        CHECK(v > 4u && v <= sizeof(buf), "crafted size header length");
        memset(&image, 0, sizeof(image));
        CHECK(qwjxl_probe(buf, v) == 1, "crafted header probes as JXL");
        status = qwjxl_decode(buf, v, &image);
        CHECK(status == QWJXL_ERR_RESOURCE_LIMIT,
              "oversized dimensions hit decode resource limit");
        CHECK(image_is_zeroed(&image), "resource failure leaves output zeroed");
    }
}

int main(void)
{
    test_known_rgb8();
    test_containers();
    test_known_gray8();
    test_unsupported();
    test_malformed_containers();
    test_truncations();
    test_invalid_arguments();
    test_resource_limit();
    if (failures != 0) {
        fprintf(stderr, "jxl_decode_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("jxl_decode_test: ok");
    return 0;
}
