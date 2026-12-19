/* Bit reader/writer and the basic field encodings of ISO/IEC 18181-1. */
#include "jxl_internal.h"

#include <stdlib.h>
#include <string.h>

void qwjxl_reader_init(QwJxlBitReader *br, const uint8_t *data, size_t size)
{
    memset(br, 0, sizeof(*br));
    br->data = data;
    br->size = data ? size : 0u;
}

static void jxl_refill(QwJxlBitReader *br)
{
    while (br->bits <= 56u && br->byte_pos < br->size) {
        br->buf |= (uint64_t)br->data[br->byte_pos++] << br->bits;
        br->bits += 8u;
    }
}

uint64_t qwjxl_read_bits64(QwJxlBitReader *br, unsigned n)
{
    uint64_t mask;
    uint64_t value;

    if (n == 0u) return 0u;
    if (n > 64u) {
        br->error = 1;
        return 0u;
    }
    if (br->bits < n) jxl_refill(br);
    if (br->bits < n) {
        br->error = 1;
        n = br->bits;
    }
    mask = (n == 64u) ? UINT64_MAX : ((UINT64_C(1) << n) - 1u);
    value = br->buf & mask;
    br->buf >>= n;
    br->bits -= n;
    return value;
}

uint32_t qwjxl_read_bits(QwJxlBitReader *br, unsigned n)
{
    return (uint32_t)qwjxl_read_bits64(br, n);
}

uint32_t qwjxl_peek_bits(QwJxlBitReader *br, unsigned n)
{
    if (n == 0u) return 0u;
    if (n > 32u) n = 32u;
    if (br->bits < n) jxl_refill(br);
    if (br->bits < n) br->error = 1;
    return (uint32_t)(br->buf & ((UINT64_C(1) << n) - 1u));
}

size_t qwjxl_bits_read(const QwJxlBitReader *br)
{
    return br->byte_pos * 8u - (size_t)br->bits;
}

void qwjxl_align_byte(QwJxlBitReader *br)
{
    unsigned rem;

    if (!br) return;
    rem = (unsigned)(qwjxl_bits_read(br) & 7u);
    if (rem != 0u) (void)qwjxl_read_bits(br, 8u - rem);
}

int qwjxl_skip_bits(QwJxlBitReader *br, uint64_t count)
{
    uint64_t remaining;

    if (!br) return 0;
    if (count == 0u) return 1;
    remaining = (uint64_t)(br->size - br->byte_pos) * 8u + br->bits;
    if (count > remaining) {
        br->error = 1;
        return 0;
    }
    while (count >= 32u) {
        (void)qwjxl_read_bits64(br, 32u);
        count -= 32u;
    }
    if (count > 0u) (void)qwjxl_read_bits64(br, (unsigned)count);
    return !br->error;
}

uint32_t qwjxl_read_u32_dist(QwJxlBitReader *br, const int32_t kind[4],
                             const uint32_t nbits[4], const uint32_t off[4],
                             const uint32_t value[4])
{
    unsigned sel = qwjxl_read_bits(br, 2);

    if (kind[sel] == 0) return value[sel];
    return qwjxl_read_bits(br, nbits[sel]) + off[sel];
}

uint64_t qwjxl_read_u64(QwJxlBitReader *br)
{
    unsigned sel = qwjxl_read_bits(br, 2);
    uint64_t result;
    unsigned shift;

    if (sel == 0u) return 0u;
    if (sel == 1u) return 1u + qwjxl_read_bits(br, 4u);
    if (sel == 2u) return 17u + qwjxl_read_bits(br, 8u);
    result = qwjxl_read_bits(br, 12u);
    shift = 12u;
    while (qwjxl_read_bits(br, 1u) != 0u) {
        if (shift >= 60u) {
            result |= (uint64_t)qwjxl_read_bits(br, 4u) << shift;
            break;
        }
        result |= (uint64_t)qwjxl_read_bits(br, 8u) << shift;
        shift += 8u;
    }
    return result;
}

int qwjxl_enum_u32(QwJxlBitReader *br)
{
    unsigned sel = qwjxl_read_bits(br, 2);

    switch (sel) {
    case 0u: return 0;
    case 1u: return 1;
    case 2u: return 2 + (int)qwjxl_read_bits(br, 4u);
    default: return 18 + (int)qwjxl_read_bits(br, 6u);
    }
}

/* ---- bit writer -------------------------------------------------------- */

void qwjxl_bw_init(QwJxlBitWriter *bw)
{
    memset(bw, 0, sizeof(*bw));
}

void qwjxl_bw_free(QwJxlBitWriter *bw)
{
    if (!bw) return;
    free(bw->data);
    memset(bw, 0, sizeof(*bw));
}

static int jxl_bw_reserve(QwJxlBitWriter *bw, size_t bytes)
{
    size_t cap;
    uint8_t *next;

    if (bytes <= bw->capacity) return 1;
    cap = bw->capacity ? bw->capacity : 64u;
    while (cap < bytes) {
        if (cap > SIZE_MAX / 2u) {
            cap = bytes;
            break;
        }
        cap *= 2u;
    }
    next = (uint8_t *)realloc(bw->data, cap);
    if (!next) {
        bw->error = 1;
        return 0;
    }
    bw->data = next;
    bw->capacity = cap;
    return 1;
}

int qwjxl_bw_write(QwJxlBitWriter *bw, uint64_t value, unsigned nbits)
{
    unsigned i;

    if (!bw || bw->error) return 0;
    if (nbits > 64u) {
        bw->error = 1;
        return 0;
    }
    for (i = 0; i < nbits; ++i) {
        size_t byte_index = bw->nbits >> 3;
        unsigned bit_index = (unsigned)(bw->nbits & 7u);
        if (bit_index == 0u) {
            if (!jxl_bw_reserve(bw, byte_index + 1u)) return 0;
            bw->data[byte_index] = 0u;
        }
        if (((value >> i) & 1u) != 0u)
            bw->data[byte_index] |= (uint8_t)(1u << bit_index);
        bw->nbits++;
    }
    return 1;
}

int qwjxl_bw_align(QwJxlBitWriter *bw)
{
    unsigned rem;

    if (!bw || bw->error) return 0;
    rem = (unsigned)(bw->nbits & 7u);
    if (rem != 0u && !qwjxl_bw_write(bw, 0u, 8u - rem)) return 0;
    return 1;
}

size_t qwjxl_bw_bytes(const QwJxlBitWriter *bw)
{
    return (bw->nbits + 7u) / 8u;
}

int qwjxl_bw_u32_dist(QwJxlBitWriter *bw, uint32_t value,
                      const uint32_t nbits[4], const uint32_t off[4])
{
    unsigned sel;

    for (sel = 0u; sel < 4u; ++sel) {
        uint64_t span = (nbits[sel] >= 32u) ? (UINT64_C(1) << 32)
                                            : (UINT64_C(1) << nbits[sel]);
        if ((uint64_t)value >= (uint64_t)off[sel] &&
            (uint64_t)value - (uint64_t)off[sel] < span) {
            if (!qwjxl_bw_write(bw, sel, 2u)) return 0;
            return qwjxl_bw_write(bw, (uint64_t)(value - off[sel]), nbits[sel]);
        }
    }
    bw->error = 1;
    return 0;
}

int qwjxl_bw_u64(QwJxlBitWriter *bw, uint64_t value)
{
    if (value == 0u) return qwjxl_bw_write(bw, 0u, 2u);
    if (value <= 16u)
        return qwjxl_bw_write(bw, 1u, 2u) &&
               qwjxl_bw_write(bw, value - 1u, 4u);
    if (value <= 272u)
        return qwjxl_bw_write(bw, 2u, 2u) &&
               qwjxl_bw_write(bw, value - 17u, 8u);
    if (!qwjxl_bw_write(bw, 3u, 2u) || !qwjxl_bw_write(bw, value & 0xfffu, 12u))
        return 0;
    {
        uint64_t rest = value >> 12;
        unsigned shift = 12u;
        while (rest != 0u) {
            if (shift >= 60u) {
                if (!qwjxl_bw_write(bw, 1u, 1u) ||
                    !qwjxl_bw_write(bw, rest & 0xfu, 4u))
                    return 0;
                return 1;
            }
            if (!qwjxl_bw_write(bw, 1u, 1u) ||
                !qwjxl_bw_write(bw, rest & 0xffu, 8u))
                return 0;
            rest >>= 8;
            shift += 8u;
        }
    }
    return qwjxl_bw_write(bw, 0u, 1u);
}

int qwjxl_bw_enum(QwJxlBitWriter *bw, uint32_t value)
{
    if (value == 0u) return qwjxl_bw_write(bw, 0u, 2u);
    if (value == 1u) return qwjxl_bw_write(bw, 1u, 2u);
    if (value >= 2u && value <= 17u)
        return qwjxl_bw_write(bw, 2u, 2u) &&
               qwjxl_bw_write(bw, value - 2u, 4u);
    if (value >= 18u && value <= 81u)
        return qwjxl_bw_write(bw, 3u, 2u) &&
               qwjxl_bw_write(bw, value - 18u, 6u);
    bw->error = 1;
    return 0;
}
