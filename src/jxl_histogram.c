/* JPEG XL histogram (ANS distribution) decoding and encoding.
 *
 * The bitstream layout is defined by ISO/IEC 18181-1 Annex C. The logcount
 * prefix table and the code-length-code table are format constants migrated
 * from the in-tree Quirewise JPEG XL decoder (jxl_histogram.c).
 */
#include "jxl_internal.h"

#include <stdlib.h>
#include <string.h>

int qwjxl_varlen_uint8(QwJxlBitReader *br)
{
    if (qwjxl_read_bits(br, 1u) != 0u) {
        int nbits = (int)qwjxl_read_bits(br, 3u);
        if (nbits == 0) return 1;
        return (int)qwjxl_read_bits(br, (unsigned)nbits) + (1 << nbits);
    }
    return 0;
}

int qwjxl_varlen_uint16(QwJxlBitReader *br)
{
    if (qwjxl_read_bits(br, 1u) != 0u) {
        int nbits = (int)qwjxl_read_bits(br, 4u);
        if (nbits == 0) return 1;
        return (int)qwjxl_read_bits(br, (unsigned)nbits) + (1 << nbits);
    }
    return 0;
}

int qwjxl_bw_varlen_uint8(QwJxlBitWriter *bw, uint32_t value)
{
    unsigned nbits;

    if (value == 0u) return qwjxl_bw_write(bw, 0u, 1u);
    if (!qwjxl_bw_write(bw, 1u, 1u)) return 0;
    if (value == 1u) return qwjxl_bw_write(bw, 0u, 3u);
    nbits = 0u;
    {
        uint32_t t = value;
        while (t > 1u) {
            t >>= 1;
            ++nbits;
        }
    }
    if (nbits == 0u || nbits > 7u) {
        bw->error = 1;
        return 0;
    }
    if (!qwjxl_bw_write(bw, nbits, 3u)) return 0;
    return qwjxl_bw_write(bw, value - (1u << nbits), nbits);
}

uint32_t qwjxl_popcount_precision(uint32_t logcount, uint32_t shift)
{
    int32_t r = (int32_t)shift -
                (int32_t)((12 - (int32_t)logcount) >> 1);
    if (r > (int32_t)logcount) r = (int32_t)logcount;
    if (r < 0) return 0u;
    return (uint32_t)r;
}

void qwjxl_flat_histogram(int length, int total_count, QwJxlHistogram *out)
{
    int count, rem, i;

    memset(out, 0, sizeof(*out));
    if (length <= 0 || length > QWJXL_HIST_MAX_ALPHABET) return;
    count = total_count / length;
    rem = total_count % length;
    for (i = 0; i < length; ++i) out->counts[i] = count + (i < rem ? 1 : 0);
    out->length = length;
}

/* Logcount prefix code table: 7-bit peek -> (bit length, logcount + 1). */
static const uint8_t qwjxl_logcount_huff[128][2] = {
    {3, 10}, {7, 12}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {5, 0}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {6, 11}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {5, 0}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {7, 13}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {5, 0}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {6, 11}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {5, 0}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
};

/* Logcount prefix code used by the encoder, indexed by (lc + 1):
 * (bit length, code) for lc in -1..12. */
static const uint8_t qwjxl_logcount_enc[14][2] = {
    {5, 17}, {4, 11}, {4, 15}, {4, 3},  {4, 9},  {4, 7},  {3, 4},
    {3, 2},  {3, 5},  {3, 6},  {3, 0},  {6, 33}, {7, 1},  {7, 65}
};

QwJxlStatus qwjxl_read_histogram(QwJxlBitReader *br, int precision_bits,
                                 QwJxlHistogram *out)
{
    int range = 1 << precision_bits;
    int simple;

    if (!br || !out || precision_bits <= 0 || precision_bits > 15)
        return QWJXL_ERR_INVALID_ARGUMENT;
    memset(out, 0, sizeof(*out));
    simple = (int)qwjxl_read_bits(br, 1u);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (simple != 0) {
        int symbols[2] = { 0, 0 };
        int max_symbol = 0;
        int num_symbols = (int)qwjxl_read_bits(br, 1u) + 1;
        int i;

        for (i = 0; i < num_symbols; ++i) {
            symbols[i] = qwjxl_varlen_uint8(br);
            if (br->error) return QWJXL_ERR_MALFORMED;
            if (symbols[i] > max_symbol) max_symbol = symbols[i];
        }
        if (max_symbol >= QWJXL_HIST_MAX_ALPHABET)
            return QWJXL_ERR_MALFORMED;
        out->length = max_symbol + 1;
        if (num_symbols == 1) {
            out->counts[symbols[0]] = range;
        } else {
            int first;

            if (symbols[0] == symbols[1]) return QWJXL_ERR_MALFORMED;
            first = (int)qwjxl_read_bits(br, (unsigned)precision_bits);
            if (br->error) return QWJXL_ERR_MALFORMED;
            out->counts[symbols[0]] = first;
            out->counts[symbols[1]] = range - first;
        }
        return QWJXL_OK;
    }
    {
        int is_flat = (int)qwjxl_read_bits(br, 1u);
        if (br->error) return QWJXL_ERR_MALFORMED;
        if (is_flat != 0) {
            int alphabet_size = qwjxl_varlen_uint8(br) + 1;
            if (br->error) return QWJXL_ERR_MALFORMED;
            if (alphabet_size > range ||
                alphabet_size > QWJXL_HIST_MAX_ALPHABET)
                return QWJXL_ERR_MALFORMED;
            qwjxl_flat_histogram(alphabet_size, range, out);
            return QWJXL_OK;
        }
    }
    {
        uint32_t shift;
        int log = 0;
        int upper = 13;
        int length;
        int logcounts[QWJXL_HIST_MAX_ALPHABET];
        int same[QWJXL_HIST_MAX_ALPHABET];
        int omit_log = -1, omit_pos = -1;
        int total = 0, prev = 0, numsame = 0;
        int i;

        while (log < upper) {
            if (qwjxl_read_bits(br, 1u) == 0u) break;
            ++log;
        }
        if (br->error) return QWJXL_ERR_MALFORMED;
        shift = (qwjxl_read_bits(br, (unsigned)log) | (1u << log)) - 1u;
        if (br->error || shift > 13u) return QWJXL_ERR_MALFORMED;
        length = qwjxl_varlen_uint8(br) + 3;
        if (br->error) return QWJXL_ERR_MALFORMED;
        if (length > QWJXL_HIST_MAX_ALPHABET) return QWJXL_ERR_MALFORMED;
        out->length = length;
        memset(logcounts, 0, sizeof(logcounts));
        memset(same, 0, sizeof(same));
        for (i = 0; i < length; ++i) {
            int idx = (int)qwjxl_peek_bits(br, 7u);
            int bits = qwjxl_logcount_huff[idx][0];
            int lc;

            (void)qwjxl_read_bits(br, (unsigned)bits);
            if (br->error) return QWJXL_ERR_MALFORMED;
            lc = (int)qwjxl_logcount_huff[idx][1] - 1;
            logcounts[i] = lc;
            if (lc == 12) {
                int rle = qwjxl_varlen_uint8(br);
                if (br->error) return QWJXL_ERR_MALFORMED;
                same[i] = rle + 5;
                i += rle + 3;
                if (i >= length) return QWJXL_ERR_MALFORMED;
                continue;
            }
            if (lc > omit_log) {
                omit_log = lc;
                omit_pos = i;
            }
        }
        if (omit_pos < 0) return QWJXL_ERR_MALFORMED;
        if (omit_pos + 1 < length && logcounts[omit_pos + 1] == 12)
            return QWJXL_ERR_MALFORMED;
        for (i = 0; i < length; ++i) {
            if (same[i] != 0) {
                numsame = same[i] - 1;
                prev = i > 0 ? out->counts[i - 1] : 0;
            }
            if (numsame > 0) {
                out->counts[i] = prev;
                --numsame;
            } else {
                int code = logcounts[i];
                if (i == omit_pos || code < 0) {
                    continue;
                } else if (shift == 0u || code == 0) {
                    out->counts[i] = 1 << code;
                } else {
                    int bitcount = (int)qwjxl_popcount_precision(
                        (uint32_t)code, shift);
                    int extra = (int)qwjxl_read_bits(br, (unsigned)bitcount);

                    if (br->error) return QWJXL_ERR_MALFORMED;
                    out->counts[i] = (1 << code) +
                                     (extra << (code - bitcount));
                }
            }
            total += out->counts[i];
        }
        out->counts[omit_pos] = range - total;
        if (out->counts[omit_pos] <= 0) return QWJXL_ERR_MALFORMED;
    }
    return br->error ? QWJXL_ERR_MALFORMED : QWJXL_OK;
}

static int jxl_is_power_of_two(int32_t v)
{
    return v > 0 && (v & (v - 1)) == 0;
}

static int jxl_log2_pow2(int32_t v)
{
    int l = 0;

    while (v > 1) {
        v >>= 1;
        ++l;
    }
    return l;
}

int qwjxl_write_histogram(QwJxlBitWriter *bw, const int32_t *counts,
                          int length)
{
    int used[QWJXL_HIST_MAX_ALPHABET];
    int nused = 0;
    int i;
    int sum = 0;
    int limit;

    if (!bw || !counts || length <= 0 ||
        length > QWJXL_HIST_MAX_ALPHABET)
        return 0;
    for (i = 0; i < length; ++i) {
        if (counts[i] < 0) return 0;
        sum += counts[i];
        if (counts[i] > 0) used[nused++] = i;
    }
    if (sum != (int)QWJXL_ANS_TAB_SIZE || nused == 0) return 0;
    if (nused == 1) {
        if (!qwjxl_bw_write(bw, 1u, 1u)) return 0;
        if (!qwjxl_bw_write(bw, 0u, 1u)) return 0;
        return qwjxl_bw_varlen_uint8(bw, (uint32_t)used[0]);
    }
    if (nused == 2) {
        int a = used[0], b = used[1];
        int fa = counts[a];

        if (fa <= 0 || fa >= (int)QWJXL_ANS_TAB_SIZE) return 0;
        if (!qwjxl_bw_write(bw, 1u, 1u)) return 0;
        if (!qwjxl_bw_write(bw, 1u, 1u)) return 0;
        if (!qwjxl_bw_varlen_uint8(bw, (uint32_t)a)) return 0;
        if (!qwjxl_bw_varlen_uint8(bw, (uint32_t)b)) return 0;
        return qwjxl_bw_write(bw, (uint64_t)fa, 12u);
    }
    {
        int omit;
        int nonpow = -1;
        int max_sym = -1;
        int max_count = -1;
        int lc[QWJXL_HIST_MAX_ALPHABET];
        int max_other = -1;

        for (i = 0; i < nused; ++i) {
            int sym = used[i];
            if (!jxl_is_power_of_two(counts[sym])) {
                if (nonpow >= 0) return 0;
                nonpow = sym;
            }
            if (counts[sym] > max_count) {
                max_count = counts[sym];
                max_sym = sym;
            }
        }
        omit = nonpow >= 0 ? nonpow : max_sym;
        if (omit < 0) return 0;
        for (i = 0; i < length; ++i) lc[i] = -1;
        for (i = 0; i < nused; ++i) {
            int sym = used[i];
            if (sym == omit) continue;
            if (!jxl_is_power_of_two(counts[sym])) return 0;
            lc[sym] = jxl_log2_pow2(counts[sym]);
            if (lc[sym] < 0 || lc[sym] > 10) return 0;
            if (lc[sym] > max_other) max_other = lc[sym];
        }
        lc[omit] = max_other + 1;
        if (lc[omit] > 11 || lc[omit] <= max_other) return 0;
        limit = length;
        if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* simple */
        if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* flat */
        if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* log = 0, shift = 0 */
        if (!qwjxl_bw_varlen_uint8(bw, (uint32_t)(limit - 3))) return 0;
        for (i = 0; i < limit; ++i) {
            int code = lc[i];
            int index;

            if (code < -1 || code > 13) return 0;
            index = code + 1;
            if (!qwjxl_bw_write(bw, qwjxl_logcount_enc[index][1],
                                qwjxl_logcount_enc[index][0]))
                return 0;
        }
    }
    return !bw->error;
}
