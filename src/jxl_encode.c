/* Lossless Modular encoder.
 *
 * Produces a single-group, single-section bare codestream:
 *   - 8-bit or 16-bit integer RGB/gray;
 *   - global MA tree with one leaf (predictor 5, clamped gradient);
 *   - one residual ANS histogram (simple 1/2-symbol or general logcount form);
 *   - no reversible colour transform (channels are coded directly).
 *
 * The layout mirrors the subset accepted by both the Quirewise decoder and
 * the independent libjxl decoder used for offline cross-checks.
 */
#include "jxl_internal.h"

#include <stdlib.h>
#include <string.h>

#define QWJXL_ENCODE_SLACK 16384u
#define QWJXL_ANS_ENCODE_GAIN 1048576u /* ((65536 >> 12) << 16) */
#define QWJXL_PREDICTOR 5

static int jxl_floor_log2_u32(uint32_t v)
{
    int n = 0;

    while (v > 1u) {
        v >>= 1;
        ++n;
    }
    return n;
}

size_t qwjxl_encode_bound(uint32_t width, uint32_t height, uint32_t channels,
                          uint32_t bits_per_sample)
{
    uint64_t samples;

    if (width == 0u || height == 0u ||
        width > QWJXL_MAX_ENCODE_DIMENSION ||
        height > QWJXL_MAX_ENCODE_DIMENSION)
        return 0u;
    if (channels != 1u && channels != 3u) return 0u;
    if (bits_per_sample != 8u && bits_per_sample != 16u) return 0u;
    samples = (uint64_t)width * (uint64_t)height * (uint64_t)channels;
    if (samples > ((uint64_t)SIZE_MAX - QWJXL_ENCODE_SLACK) / 4u)
        return 0u;
    return (size_t)(QWJXL_ENCODE_SLACK + samples * 4u);
}

static int32_t jxl_get_sample(const QwJxlImage *image, uint32_t x, uint32_t y,
                              uint32_t channel)
{
    size_t offset = (size_t)y * image->stride +
                    ((size_t)x * image->channels + (size_t)channel) *
                        (image->bits_per_sample == 8u ? 1u : 2u);

    if (image->bits_per_sample == 8u) return (int32_t)image->data[offset];
    return (int32_t)((uint32_t)image->data[offset] |
                     ((uint32_t)image->data[offset + 1u] << 8));
}

static int jxl_make_counts(const uint32_t freq[256], uint32_t total,
                           int32_t counts[256], int *out_length)
{
    int used[QWJXL_HIST_MAX_ALPHABET];
    int nused = 0;
    int i;
    int max_used = 0;
    int length;

    memset(counts, 0, sizeof(int32_t) * 256u);
    for (i = 0; i < 256; ++i) {
        if (freq[i] > 0u) {
            used[nused++] = i;
            max_used = i;
        }
    }
    if (nused == 0 || total == 0u) return 0;
    length = max_used + 1;
    if (length < 3) length = 3;
    if (length > QWJXL_HIST_MAX_ALPHABET) return 0;
    if (nused == 1) {
        counts[used[0]] = (int32_t)QWJXL_ANS_TAB_SIZE;
        *out_length = length;
        return 1;
    }
    if (nused == 2) {
        int a = used[0], b = used[1];
        uint64_t ideal = (uint64_t)freq[a] * QWJXL_ANS_TAB_SIZE / total;
        int fa;

        if (ideal < 1u) ideal = 1u;
        if (ideal > QWJXL_ANS_TAB_SIZE - 1u) ideal = QWJXL_ANS_TAB_SIZE - 1u;
        fa = (int)ideal;
        counts[a] = fa;
        counts[b] = (int32_t)QWJXL_ANS_TAB_SIZE - fa;
        *out_length = length;
        return 1;
    }
    {
        int omit = used[0];
        uint32_t best = freq[used[0]];
        uint64_t sum = 0u;

        for (i = 1; i < nused; ++i) {
            if (freq[used[i]] > best) {
                best = freq[used[i]];
                omit = used[i];
            }
        }
        for (i = 0; i < nused; ++i) {
            int sym = used[i];
            uint64_t ideal;
            uint64_t p;
            int lg;

            if (sym == omit) continue;
            ideal = (uint64_t)freq[sym] * QWJXL_ANS_TAB_SIZE / total;
            if (ideal < 1u) ideal = 1u;
            lg = jxl_floor_log2_u32((uint32_t)(ideal > 0xffffffffu
                                                   ? 0xffffffffu
                                                   : ideal));
            p = (uint64_t)1u << lg;
            if (p > 1024u) p = 1024u;
            counts[sym] = (int32_t)p;
            sum += p;
        }
        if (sum >= (uint64_t)QWJXL_ANS_TAB_SIZE) return 0;
        counts[omit] = (int32_t)((uint64_t)QWJXL_ANS_TAB_SIZE - sum);
        if (counts[omit] <= 0) return 0;
    }
    *out_length = length;
    return 1;
}

static void jxl_make_base(const int32_t *counts, int alphabet,
                          int32_t base[256])
{
    int i;
    int32_t sum = 0;

    for (i = 0; i < alphabet; ++i) {
        base[i] = sum;
        sum += counts[i];
    }
}

static int jxl_ans_encode_one(uint32_t *state, int token,
                              const int32_t counts[256],
                              const int32_t base[256],
                              const uint16_t slots[QWJXL_ANS_TAB_SIZE],
                              uint16_t *word_out, int *has_word)
{
    uint64_t x = *state;
    uint64_t f = (uint64_t)counts[token];
    uint64_t x_max = (uint64_t)QWJXL_ANS_ENCODE_GAIN * f;
    uint64_t q, rem;
    uint32_t slot;

    *has_word = 0;
    *word_out = 0u;
    if (f == 0u) return 0;
    if (x >= x_max) {
        *word_out = (uint16_t)(x & 0xffffu);
        *has_word = 1;
        x >>= 16;
    }
    q = x / f;
    rem = x % f;
    slot = slots[(size_t)base[token] + (size_t)rem];
    if (slot == UINT16_MAX) return 0;
    x = q * QWJXL_ANS_TAB_SIZE + slot;
    if (x >= UINT64_C(0x100000000)) return 0;
    *state = (uint32_t)x;
    return 1;
}

static int jxl_write_ans_stream(QwJxlBitWriter *bw, const uint32_t *symbols,
                                size_t count, const int32_t counts[256],
                                const int32_t base[256],
                                const uint16_t slots[QWJXL_ANS_TAB_SIZE],
                                uint32_t final_state)
{
    uint32_t state = final_state;
    uint32_t *renorm;
    size_t i;

    if (count == 0u) return 0;
    renorm = (uint32_t *)calloc(count, sizeof(uint32_t));
    if (!renorm) return 0;
    for (i = count; i > 0u; --i) {
        size_t index = i - 1u;
        uint16_t word;
        int has_word;
        int token = (int)(symbols[index] & 0xffu);

        if (!jxl_ans_encode_one(&state, token, counts, base, slots, &word,
                                &has_word)) {
            free(renorm);
            return 0;
        }
        renorm[index] = has_word ? (UINT32_C(0x10000) | word) : 0u;
    }
    if (!qwjxl_bw_write(bw, state, 32u)) {
        free(renorm);
        return 0;
    }
    for (i = 0; i < count; ++i) {
        uint32_t r = renorm[i];
        if ((r & 0x10000u) != 0u && !qwjxl_bw_write(bw, r & 0xffffu, 16u)) {
            free(renorm);
            return 0;
        }
        {
            uint32_t packed = symbols[i];
            unsigned nbits = (packed >> 8) & 0x1fu;
            uint32_t extra = packed >> 13;

            if (nbits > 0u && !qwjxl_bw_write(bw, extra, nbits)) {
                free(renorm);
                return 0;
            }
        }
    }
    free(renorm);
    return 1;
}

static int jxl_write_tree_bundle(QwJxlBitWriter *bw)
{
    int32_t counts[256];
    int32_t base[256];
    uint16_t slots[QWJXL_ANS_TAB_SIZE];
    uint32_t symbols[5];
    int alphabet = 6;
    int i;

    memset(counts, 0, sizeof(counts));
    counts[0] = 3276;
    counts[QWJXL_PREDICTOR] = 820;
    if (!qwjxl_write_histogram(bw, counts, alphabet)) return 0;
    if (!qwjxl_ans_build_inverse(counts, alphabet, 5, slots)) return 0;
    jxl_make_base(counts, alphabet, base);
    symbols[0] = 0u; /* property + 1: 0 marks a leaf */
    symbols[1] = (uint32_t)QWJXL_PREDICTOR;
    symbols[2] = 0u; /* offset */
    symbols[3] = 0u; /* multiplier log */
    symbols[4] = 0u; /* multiplier bits */
    for (i = 0; i < 5; ++i) {
        if (symbols[i] >= 32u) return 0;
    }
    return jxl_write_ans_stream(bw, symbols, 5u, counts, base, slots,
                                QWJXL_ANS_SIGNATURE << 16);
}

static int jxl_encode_tokens(const QwJxlImage *image, uint32_t width,
                             uint32_t height, int num_channels,
                             uint32_t **out_symbols, size_t *out_count,
                             int32_t counts[256], int *out_length)
{
    size_t count = (size_t)width * (size_t)height * (size_t)num_channels;
    uint32_t *symbols;
    uint32_t freq[256];
    uint32_t c;
    uint32_t x, y;
    size_t i = 0u;

    *out_symbols = NULL;
    *out_count = 0u;
    symbols = (uint32_t *)malloc(count * sizeof(uint32_t));
    if (!symbols) return 0;
    memset(freq, 0, sizeof(freq));
    for (c = 0; c < (uint32_t)num_channels; ++c) {
        for (y = 0; y < height; ++y) {
            for (x = 0; x < width; ++x) {
                int32_t sample = jxl_get_sample(image, x, y, c);
                int32_t left, top, topleft, guess, residual;
                uint32_t value, token, nbits, extra;
                uint32_t packed;

                left = x > 0u ? jxl_get_sample(image, x - 1u, y, c)
                              : (y > 0u ? jxl_get_sample(image, x, y - 1u, c)
                                        : 0);
                top = y > 0u ? jxl_get_sample(image, x, y - 1u, c) : left;
                topleft = (x > 0u && y > 0u)
                              ? jxl_get_sample(image, x - 1u, y - 1u, c)
                              : left;
                guess = qwjxl_predict_value(QWJXL_PREDICTOR, left, top, 0,
                                            topleft, 0, 0);
                residual = sample - guess;
                if (residual < 0)
                    value = (uint32_t)(-(int64_t)residual * 2 - 1);
                else
                    value = (uint32_t)residual * 2u;
                if (value < (1u << 7)) {
                    token = value;
                    nbits = 0u;
                    extra = 0u;
                } else {
                    nbits = (uint32_t)jxl_floor_log2_u32(value);
                    token = (1u << 7) + (nbits - 7u);
                    extra = value - (1u << nbits);
                }
                if (token >= 256u || nbits > 16u || extra >= (1u << 16)) {
                    free(symbols);
                    return 0;
                }
                packed = token | (nbits << 8) | (extra << 13);
                symbols[i++] = packed;
                freq[token]++;
            }
        }
    }
    if (!jxl_make_counts(freq, (uint32_t)count, counts, out_length)) {
        free(symbols);
        return 0;
    }
    *out_symbols = symbols;
    *out_count = count;
    return 1;
}

static int jxl_encode_section(const QwJxlImage *image, QwJxlBitWriter *sec,
                              uint32_t width, uint32_t height,
                              int num_channels)
{
    uint32_t *symbols = NULL;
    size_t count = 0u;
    int32_t counts[256];
    int32_t base[256];
    uint16_t slots[QWJXL_ANS_TAB_SIZE];
    int length = 0;
    int ok = 0;

    if (!jxl_encode_tokens(image, width, height, num_channels, &symbols,
                           &count, counts, &length))
        return 0;
    if (!qwjxl_bw_write(sec, 1u, 1u)) goto done; /* LfChannelDequantization */
    if (!qwjxl_bw_write(sec, 1u, 1u)) goto done; /* global tree present */
    /* Tree entropy bundle. */
    if (!qwjxl_bw_write(sec, 0u, 1u)) goto done; /* lz77 */
    if (!qwjxl_bw_write(sec, 1u, 1u)) goto done; /* simple context map */
    if (!qwjxl_bw_write(sec, 0u, 2u)) goto done; /* bits_per_entry = 0 */
    if (!qwjxl_bw_write(sec, 0u, 1u)) goto done; /* ANS */
    if (!qwjxl_bw_write(sec, 0u, 2u)) goto done; /* log_alpha_size = 5 */
    if (!qwjxl_bw_write(sec, 5u, 3u)) goto done; /* split_exponent = 5 */
    if (!jxl_write_tree_bundle(sec)) goto done;
    /* Residual entropy bundle. */
    if (!qwjxl_bw_write(sec, 0u, 1u)) goto done; /* lz77 */
    if (!qwjxl_bw_write(sec, 0u, 1u)) goto done; /* ANS */
    if (!qwjxl_bw_write(sec, 3u, 2u)) goto done; /* log_alpha_size = 8 */
    if (!qwjxl_bw_write(sec, 7u, 4u)) goto done; /* split_exponent = 7 */
    if (!qwjxl_bw_write(sec, 0u, 3u)) goto done; /* msb_in_token = 0 */
    if (!qwjxl_bw_write(sec, 0u, 3u)) goto done; /* lsb_in_token = 0 */
    if (!qwjxl_write_histogram(sec, counts, length)) goto done;
    /* Group header: use global tree, default weighted header, no transforms. */
    if (!qwjxl_bw_write(sec, 1u, 1u)) goto done;
    if (!qwjxl_bw_write(sec, 1u, 1u)) goto done;
    if (!qwjxl_bw_write(sec, 0u, 2u)) goto done;
    if (!qwjxl_ans_build_inverse(counts, length, 8, slots)) goto done;
    jxl_make_base(counts, length, base);
    if (!jxl_write_ans_stream(sec, symbols, count, counts, base, slots,
                              QWJXL_ANS_SIGNATURE << 16))
        goto done;
    if (!qwjxl_bw_align(sec)) goto done;
    ok = 1;

done:
    free(symbols);
    return ok;
}

QwJxlStatus qwjxl_encode(const QwJxlImage *image, uint8_t *out,
                         size_t out_capacity, size_t *out_size)
{
    QwJxlBitWriter sec;
    QwJxlBitWriter head;
    QwJxlImage view;
    uint32_t width, height;
    int num_channels;
    int gray;
    uint32_t bits;
    size_t row_bytes;
    size_t need;
    size_t total;
    size_t sec_bytes;
    QwJxlStatus status = QWJXL_ERR_INTERNAL;
    int ok = 0;

    if (out_size) *out_size = 0u;
    if (!image || !out || !out_size) return QWJXL_ERR_INVALID_ARGUMENT;
    width = image->width;
    height = image->height;
    bits = image->bits_per_sample;
    switch (image->format) {
    case QWJXL_PIXEL_GRAY8:
        num_channels = 1;
        if (bits != 8u || image->channels != 1u) return QWJXL_ERR_INVALID_ARGUMENT;
        break;
    case QWJXL_PIXEL_RGB8:
        num_channels = 3;
        if (bits != 8u || image->channels != 3u) return QWJXL_ERR_INVALID_ARGUMENT;
        break;
    case QWJXL_PIXEL_GRAY16:
        num_channels = 1;
        if (bits != 16u || image->channels != 1u) return QWJXL_ERR_INVALID_ARGUMENT;
        break;
    case QWJXL_PIXEL_RGB16:
        num_channels = 3;
        if (bits != 16u || image->channels != 3u) return QWJXL_ERR_INVALID_ARGUMENT;
        break;
    default:
        return QWJXL_ERR_INVALID_ARGUMENT;
    }
    if (!image->data) return QWJXL_ERR_INVALID_ARGUMENT;
    if (width == 0u || height == 0u) return QWJXL_ERR_INVALID_ARGUMENT;
    if (width > QWJXL_MAX_ENCODE_DIMENSION ||
        height > QWJXL_MAX_ENCODE_DIMENSION)
        return QWJXL_ERR_RESOURCE_LIMIT;
    row_bytes = (size_t)width * (size_t)num_channels * (bits == 8u ? 1u : 2u);
    if (image->stride == 0u) {
        need = row_bytes * (size_t)height;
    } else {
        if (image->stride < row_bytes) return QWJXL_ERR_INVALID_ARGUMENT;
        if (height == 1u) {
            need = row_bytes;
        } else {
            if (image->stride > (SIZE_MAX - row_bytes) / (size_t)(height - 1u))
                return QWJXL_ERR_RESOURCE_LIMIT;
            need = image->stride * (size_t)(height - 1u) + row_bytes;
        }
    }
    if (image->size < need) return QWJXL_ERR_INVALID_ARGUMENT;
    gray = num_channels == 1;
    view = *image;
    if (view.stride == 0u) view.stride = row_bytes;

    qwjxl_bw_init(&sec);
    qwjxl_bw_init(&head);
    if (!jxl_encode_section(&view, &sec, width, height, num_channels)) {
        status = QWJXL_ERR_INTERNAL;
        goto done;
    }
    sec_bytes = qwjxl_bw_bytes(&sec);
    if (!qwjxl_write_signature(&head)) goto done;
    if (!qwjxl_write_size(&head, width, height)) goto done;
    if (!qwjxl_write_image_metadata(&head, gray, bits)) goto done;
    if (!qwjxl_bw_align(&head)) goto done;
    if (!qwjxl_write_frame_header(&head, width, height)) goto done;
    if (!qwjxl_bw_write(&head, 0u, 1u)) goto done; /* TOC not permuted */
    if (!qwjxl_bw_align(&head)) goto done;
    {
        static const uint32_t toc_nbits[4] = { 10u, 14u, 22u, 30u };
        static const uint32_t toc_off[4] = { 0u, 1024u, 17408u, 4211712u };

        if (sec_bytes > 0xffffffffu) goto done;
        if (!qwjxl_bw_u32_dist(&head, (uint32_t)sec_bytes, toc_nbits,
                               toc_off))
            goto done;
    }
    if (!qwjxl_bw_align(&head)) goto done;
    if (head.error || sec.error) goto done;
    {
        size_t head_bytes = qwjxl_bw_bytes(&head);
        size_t head_alloc = qwjxl_bw_bytes(&head);

        if (head_bytes > SIZE_MAX - sec_bytes) goto done;
        total = head_bytes + sec_bytes;
        if (out_capacity < total) {
            status = QWJXL_ERR_BUFFER_TOO_SMALL;
            goto done;
        }
        memcpy(out, head.data, head_alloc);
        memcpy(out + head_bytes, sec.data, sec_bytes);
        *out_size = total;
        ok = 1;
    }

done:
    qwjxl_bw_free(&sec);
    qwjxl_bw_free(&head);
    if (ok) return QWJXL_OK;
    return status;
}
