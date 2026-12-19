/* Multi-context entropy bundle (ANSCode) decoding.
 *
 * Migrated from the in-tree Quirewise JPEG XL decoder (jxl_histograms.c),
 * with two deliberate scope restrictions: prefix-coded (Huffman) bundles and
 * LZ77-coded symbol streams are rejected as unsupported rather than decoded
 * on a best-effort basis.
 */
#include "jxl_internal.h"

#include <stdlib.h>
#include <string.h>

static int jxl_ceil_log2_nonzero(uint32_t v)
{
    int bits = 0;
    uint32_t x = v - 1u;

    while (x != 0u) {
        x >>= 1;
        ++bits;
    }
    return bits;
}

static int jxl_decode_uint_config(QwJxlBitReader *br, int log_alpha_size,
                                  QwJxlHybridUint *cfg)
{
    unsigned split_exponent = qwjxl_read_bits(
        br, (unsigned)jxl_ceil_log2_nonzero((uint32_t)log_alpha_size + 1u));
    unsigned msb = 0u, lsb = 0u;

    if (br->error) return 0;
    if (split_exponent > (unsigned)log_alpha_size) {
        br->error = 1;
        return 0;
    }
    if ((int)split_exponent != log_alpha_size) {
        unsigned nbits = (unsigned)jxl_ceil_log2_nonzero(split_exponent + 1u);
        msb = qwjxl_read_bits(br, nbits);
        if (br->error || msb > split_exponent) return 0;
        nbits = (unsigned)jxl_ceil_log2_nonzero(split_exponent - msb + 1u);
        lsb = qwjxl_read_bits(br, nbits);
        if (br->error) return 0;
    }
    if (msb + lsb > split_exponent) return 0;
    cfg->split_exponent = split_exponent;
    cfg->msb_in_token = msb;
    cfg->lsb_in_token = lsb;
    return 1;
}

static void jxl_inverse_mtf(uint8_t *data, size_t size)
{
    uint8_t mtf[256];
    size_t i;
    int j;

    for (j = 0; j < 256; ++j) mtf[j] = (uint8_t)j;
    for (i = 0; i < size; ++i) {
        int idx = (int)data[i];
        uint8_t v = mtf[idx];
        int k;

        for (k = idx; k > 0; --k) mtf[k] = mtf[k - 1];
        mtf[0] = v;
        data[i] = v;
    }
}

static QwJxlStatus jxl_decode_context_map(QwJxlBitReader *br,
                                          uint8_t *context_map,
                                          int num_contexts,
                                          int *out_histograms)
{
    int is_simple = (int)qwjxl_read_bits(br, 1u);
    int i;

    if (br->error) return QWJXL_ERR_MALFORMED;
    *out_histograms = 1;
    if (is_simple != 0) {
        int bits_per_entry = (int)qwjxl_read_bits(br, 2u);
        int max_symbol = 0;

        if (br->error) return QWJXL_ERR_MALFORMED;
        if (bits_per_entry != 0) {
            for (i = 0; i < num_contexts; ++i) {
                context_map[i] =
                    (uint8_t)qwjxl_read_bits(br, (unsigned)bits_per_entry);
                if (br->error) return QWJXL_ERR_MALFORMED;
                if ((int)context_map[i] > max_symbol)
                    max_symbol = (int)context_map[i];
            }
        } else {
            memset(context_map, 0, (size_t)num_contexts);
        }
        *out_histograms = max_symbol + 1;
    } else {
        int use_mtf = (int)qwjxl_read_bits(br, 1u);
        QwJxlCode code;
        QwJxlAnsDecoder dec;
        int max_symbol = 0;
        QwJxlStatus status;

        if (br->error) return QWJXL_ERR_MALFORMED;
        memset(&code, 0, sizeof(code));
        memset(&dec, 0, sizeof(dec));
        status = qwjxl_decode_code(br, 1, &code);
        if (status != QWJXL_OK) {
            qwjxl_code_free(&code);
            return status;
        }
        if (code.use_prefix_code == 0) qwjxl_ans_init(&dec, br);
        for (i = 0; i < num_contexts; ++i) {
            uint32_t sym = qwjxl_symbol_value(br, &dec, &code, 0);
            if (br->error) {
                qwjxl_code_free(&code);
                return QWJXL_ERR_MALFORMED;
            }
            if (sym > 255u) {
                qwjxl_code_free(&code);
                return QWJXL_ERR_MALFORMED;
            }
            context_map[i] = (uint8_t)sym;
            if ((int)sym > max_symbol) max_symbol = (int)sym;
        }
        qwjxl_code_free(&code);
        if (use_mtf != 0) jxl_inverse_mtf(context_map, (size_t)num_contexts);
        *out_histograms = max_symbol + 1;
    }
    if (*out_histograms < 1) *out_histograms = 1;
    if (*out_histograms > QWJXL_MAX_HISTOGRAMS) return QWJXL_ERR_MALFORMED;
    for (i = 0; i < num_contexts; ++i) {
        if ((int)context_map[i] >= *out_histograms)
            return QWJXL_ERR_MALFORMED;
    }
    return QWJXL_OK;
}

QwJxlStatus qwjxl_decode_code(QwJxlBitReader *br, int num_contexts,
                              QwJxlCode *code)
{
    int num_histograms = 1;
    int c;
    int lz77;
    int prefix;
    QwJxlStatus status = QWJXL_OK;

    if (!br || !code || num_contexts <= 0 ||
        num_contexts > QWJXL_MAX_CONTEXTS)
        return QWJXL_ERR_INVALID_ARGUMENT;
    memset(code, 0, sizeof(*code));
    code->num_contexts = num_contexts;
    code->context_map = (uint8_t *)calloc((size_t)num_contexts, 1u);
    if (!code->context_map) return QWJXL_ERR_OUT_OF_MEMORY;

    lz77 = (int)qwjxl_read_bits(br, 1u);
    if (br->error) {
        status = QWJXL_ERR_MALFORMED;
        goto fail;
    }
    if (lz77 != 0) {
        /* LZ77-coded symbol streams are not implemented. */
        status = QWJXL_ERR_UNSUPPORTED;
        goto fail;
    }
    code->lz77_enabled = 0;

    if (num_contexts > 1) {
        status = jxl_decode_context_map(br, code->context_map, num_contexts,
                                        &num_histograms);
        if (status != QWJXL_OK) goto fail;
    } else {
        code->context_map[0] = 0;
    }
    code->num_histograms = num_histograms;

    prefix = (int)qwjxl_read_bits(br, 1u);
    if (br->error) {
        status = QWJXL_ERR_MALFORMED;
        goto fail;
    }
    code->use_prefix_code = prefix;
    if (prefix != 0) {
        code->log_alpha_size = 8;
    } else {
        code->log_alpha_size = (int)qwjxl_read_bits(br, 2u) + 5;
        if (br->error) {
            status = QWJXL_ERR_MALFORMED;
            goto fail;
        }
        if (code->log_alpha_size < 5 || code->log_alpha_size > 8) {
            status = QWJXL_ERR_MALFORMED;
            goto fail;
        }
    }
    code->histograms = (QwJxlHistEntry *)calloc((size_t)num_histograms,
                                                sizeof(QwJxlHistEntry));
    if (!code->histograms) {
        status = QWJXL_ERR_OUT_OF_MEMORY;
        goto fail;
    }
    for (c = 0; c < num_histograms; ++c) {
        if (!jxl_decode_uint_config(br, code->log_alpha_size,
                                    &code->histograms[c].uint_cfg)) {
            status = QWJXL_ERR_MALFORMED;
            goto fail;
        }
    }
    if (prefix != 0) {
        int alphabet_sizes[QWJXL_MAX_HISTOGRAMS];

        code->huffman = (QwJxlHuffman *)calloc((size_t)num_histograms,
                                               sizeof(QwJxlHuffman));
        if (!code->huffman) {
            status = QWJXL_ERR_OUT_OF_MEMORY;
            goto fail;
        }
        for (c = 0; c < num_histograms; ++c) {
            alphabet_sizes[c] = qwjxl_varlen_uint16(br) + 1;
            if (br->error || alphabet_sizes[c] < 1 ||
                alphabet_sizes[c] > QWJXL_HUFF_MAX_ALPHABET) {
                status = QWJXL_ERR_MALFORMED;
                goto fail;
            }
        }
        for (c = 0; c < num_histograms; ++c) {
            if (alphabet_sizes[c] > 1) {
                if (!qwjxl_huff_read(br, alphabet_sizes[c],
                                     &code->huffman[c])) {
                    status = QWJXL_ERR_MALFORMED;
                    goto fail;
                }
            } else {
                memset(&code->huffman[c], 0, sizeof(code->huffman[c]));
                code->huffman[c].alphabet = 1;
                code->huffman[c].max_bits = 0;
            }
        }
        if (br->error) status = QWJXL_ERR_MALFORMED;
        if (status != QWJXL_OK) goto fail;
        return QWJXL_OK;
    }
    {
        int max_alphabet = 1 << code->log_alpha_size;

        for (c = 0; c < num_histograms; ++c) {
            QwJxlHistEntry *h = &code->histograms[c];
            int s;

            status = qwjxl_read_histogram(br, (int)QWJXL_ANS_LOG_TAB,
                                          &h->hist);
            if (status != QWJXL_OK) goto fail;
            if (h->hist.length > max_alphabet) {
                status = QWJXL_ERR_MALFORMED;
                goto fail;
            }
            while (h->hist.length > 0 &&
                   h->hist.counts[h->hist.length - 1] == 0)
                h->hist.length--;
            h->degenerate_symbol = h->hist.length > 0 ? h->hist.length - 1 : 0;
            for (s = 0; s < h->degenerate_symbol; ++s) {
                if (h->hist.counts[s] != 0) {
                    h->degenerate_symbol = -1;
                    break;
                }
            }
            if (!qwjxl_ans_build(&h->table, h->hist.counts,
                                 h->hist.length > 0 ? h->hist.length : 1,
                                 code->log_alpha_size)) {
                status = QWJXL_ERR_MALFORMED;
                goto fail;
            }
        }
    }
    if (br->error) status = QWJXL_ERR_MALFORMED;
    if (status != QWJXL_OK) goto fail;
    return QWJXL_OK;

fail:
    qwjxl_code_free(code);
    return status;
}

void qwjxl_code_free(QwJxlCode *code)
{
    int i;

    if (!code) return;
    if (code->histograms) {
        for (i = 0; i < code->num_histograms; ++i)
            qwjxl_ans_free(&code->histograms[i].table);
        free(code->histograms);
    }
    free(code->huffman);
    free(code->context_map);
    memset(code, 0, sizeof(*code));
}

uint32_t qwjxl_symbol_value(QwJxlBitReader *br, QwJxlAnsDecoder *dec,
                            const QwJxlCode *code, int context)
{
    int hist_idx;
    const QwJxlHistEntry *h;
    uint32_t token;

    if (!code || context < 0 || context >= code->num_contexts) return 0u;
    hist_idx = code->context_map[context];
    if (hist_idx < 0 || hist_idx >= code->num_histograms) return 0u;
    h = &code->histograms[hist_idx];
    if (code->use_prefix_code != 0)
        token = qwjxl_huff_symbol(br, &code->huffman[hist_idx]);
    else
        token = qwjxl_ans_read(dec, &h->table, br);
    return qwjxl_hybrid_uint(br, token, h->uint_cfg.split_exponent,
                             h->uint_cfg.msb_in_token,
                             h->uint_cfg.lsb_in_token);
}
