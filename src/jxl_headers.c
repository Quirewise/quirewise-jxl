/* JPEG XL container and codestream header parsing/writing.
 *
 * Header layouts follow ISO/IEC 18181-1 (codestream) and ISO/IEC 18181-2
 * (container). The reader is a clean port of the in-tree Quirewise decoder
 * (jxl_decoder.c / jxl_parser.c) with explicit status classification and a
 * corrected ColourEncoding parser.
 */
#include "jxl_internal.h"

#include <stdlib.h>
#include <string.h>

/* ---- container --------------------------------------------------------- */

static uint32_t jxl_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t jxl_be64(const uint8_t *p)
{
    return ((uint64_t)jxl_be32(p) << 32) | (uint64_t)jxl_be32(p + 4);
}

static int jxl_fourcc_eq(const uint8_t *p, const char *s)
{
    return p[0] == (uint8_t)s[0] && p[1] == (uint8_t)s[1] &&
           p[2] == (uint8_t)s[2] && p[3] == (uint8_t)s[3];
}

static int jxl_append(uint8_t **buf, size_t *size, size_t *cap,
                      const uint8_t *data, size_t len)
{
    size_t need;
    uint8_t *next;

    if (len == 0u) return 1;
    if (*size > SIZE_MAX - len) return 0;
    need = *size + len;
    if (need > *cap) {
        size_t next_cap = *cap ? *cap : 256u;
        while (next_cap < need) {
            if (next_cap > SIZE_MAX / 2u) {
                next_cap = need;
                break;
            }
            next_cap *= 2u;
        }
        next = (uint8_t *)realloc(*buf, next_cap);
        if (!next) return 0;
        *buf = next;
        *cap = next_cap;
    }
    memcpy(*buf + *size, data, len);
    *size = need;
    return 1;
}

QwJxlStatus qwjxl_unwrap_container(const uint8_t *data, size_t size,
                                   QwJxlContainer *out)
{
    static const uint8_t sig[12] = {
        0x00u, 0x00u, 0x00u, 0x0cu, 'J', 'X', 'L', ' ',
        0x0du, 0x0au, 0x87u, 0x0au
    };
    size_t pos = 0u;
    uint8_t *acc = NULL;
    size_t acc_size = 0u, acc_cap = 0u;
    uint32_t expected_index = 0u;
    int first = 1;
    int seen_ftyp = 0;
    int seen_jxlc = 0, seen_jxlp = 0, jxlp_last = 0;
    int level = 0;
    const uint8_t *cs = NULL;
    size_t cs_size = 0u;
    QwJxlStatus status = QWJXL_ERR_MALFORMED;

    if (!data || !out) return QWJXL_ERR_INVALID_ARGUMENT;
    memset(out, 0, sizeof(*out));
    if (size == 0u) return QWJXL_ERR_MALFORMED;
    if (size >= 2u && data[0] == 0xffu && data[1] == 0x0au) {
        out->is_container = 0;
        out->level = 0;
        out->codestream.data = data;
        out->codestream.size = size;
        out->owned = NULL;
        return QWJXL_OK;
    }
    while (pos < size) {
        uint64_t box_size;
        size_t hdr = 8u;
        const uint8_t *type;
        const uint8_t *payload;
        size_t plen;

        if (size - pos < 8u) goto done;
        box_size = jxl_be32(data + pos);
        type = data + pos + 4u;
        if (box_size == 1u) {
            if (size - pos < 16u) goto done;
            box_size = jxl_be64(data + pos + 8u);
            hdr = 16u;
        } else if (box_size == 0u) {
            box_size = (uint64_t)(size - pos);
        }
        if (box_size < hdr || box_size > (uint64_t)(size - pos)) goto done;
        payload = data + pos + hdr;
        plen = (size_t)box_size - hdr;
        if (first) {
            if (plen != 4u || memcmp(data + pos, sig, sizeof(sig)) != 0)
                goto done;
            first = 0;
        } else if (!seen_ftyp) {
            int found_jxl = 0;
            size_t k;

            if (!jxl_fourcc_eq(type, "ftyp") || plen < 8u ||
                (plen - 8u) % 4u != 0u)
                goto done;
            if (!jxl_fourcc_eq(payload, "jxl ") || jxl_be32(payload + 4u) != 0u)
                goto done;
            for (k = 8u; k + 4u <= plen; k += 4u) {
                if (jxl_fourcc_eq(payload + k, "jxl ")) found_jxl = 1;
            }
            if (!found_jxl) goto done;
            seen_ftyp = 1;
        } else if (jxl_fourcc_eq(type, "jxll")) {
            if (plen != 1u || seen_jxlc || seen_jxlp) goto done;
            if (payload[0] != 5u && payload[0] != 10u) goto done;
            level = (int)payload[0];
        } else if (jxl_fourcc_eq(type, "jxlc")) {
            if (seen_jxlc || seen_jxlp) goto done;
            if (plen < 2u || payload[0] != 0xffu || payload[1] != 0x0au)
                goto done;
            seen_jxlc = 1;
            cs = payload;
            cs_size = plen;
        } else if (jxl_fourcc_eq(type, "jxlp")) {
            uint32_t seq;
            uint32_t index;
            int is_last;

            if (seen_jxlc || jxlp_last || plen < 4u) goto done;
            seq = jxl_be32(payload);
            index = seq & 0x7fffffffu;
            is_last = (seq & 0x80000000u) != 0u;
            if (index != expected_index) goto done;
            if (index == 0u &&
                (plen < 6u || payload[4] != 0xffu || payload[5] != 0x0au))
                goto done;
            if (!jxl_append(&acc, &acc_size, &acc_cap, payload + 4u,
                            plen - 4u))
                goto done;
            seen_jxlp = 1;
            if (expected_index == 0x7fffffffu && !is_last) goto done;
            ++expected_index;
            if (is_last) jxlp_last = 1;
        } else if (jxl_fourcc_eq(type, "JXL ")) {
            goto done;
        } else {
            /* Metadata boxes (Exif, xml, jumb, brob, jxli, jbrd, unknown)
             * do not affect the decoded pixels and are skipped. */
        }
        pos += (size_t)box_size;
    }
    if (pos != size || first || !seen_ftyp) goto done;
    if (seen_jxlc && seen_jxlp) goto done;
    if (seen_jxlc) {
        if (cs_size < 2u) goto done;
        out->codestream.data = cs;
        out->codestream.size = cs_size;
        out->owned = NULL;
    } else if (seen_jxlp) {
        if (!jxlp_last || acc_size < 2u || acc[0] != 0xffu ||
            acc[1] != 0x0au)
            goto done;
        out->codestream.data = acc;
        out->codestream.size = acc_size;
        out->owned = acc;
        acc = NULL;
    } else {
        goto done;
    }
    out->is_container = 1;
    out->level = level;
    status = QWJXL_OK;

done:
    free(acc);
    return status;
}

void qwjxl_container_free(QwJxlContainer *container)
{
    if (!container) return;
    free(container->owned);
    memset(container, 0, sizeof(*container));
}

/* ---- shared header helpers -------------------------------------------- */

static uint32_t jxl_large_size(QwJxlBitReader *br)
{
    static const uint32_t bits[4] = { 9u, 13u, 18u, 30u };
    unsigned sel = qwjxl_read_bits(br, 2u);

    return 1u + (uint32_t)qwjxl_read_bits64(br, bits[sel]);
}

static QwJxlStatus jxl_read_extensions(QwJxlBitReader *br, int *present)
{
    uint64_t mask = qwjxl_read_u64(br);
    int bit;

    *present = 0;
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (mask == 0u) return QWJXL_OK;
    *present = 1;
    for (bit = 0; bit < 64; ++bit) {
        if ((mask & (UINT64_C(1) << bit)) != 0u) {
            uint64_t count = qwjxl_read_u64(br);
            if (br->error) return QWJXL_ERR_MALFORMED;
            if (!qwjxl_skip_bits(br, count)) return QWJXL_ERR_MALFORMED;
        }
    }
    return QWJXL_OK;
}

static QwJxlStatus jxl_read_bit_depth(QwJxlBitReader *br, int *bits,
                                      int *floating, int *exponent)
{
    *floating = (int)qwjxl_read_bits(br, 1u);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (*floating != 0) {
        static const uint32_t fval[4] = { 32u, 16u, 24u, 0u };
        static const int32_t fkind[4] = { 0, 0, 0, 1 };
        static const uint32_t fn[4] = { 0u, 0u, 0u, 6u };
        static const uint32_t foff[4] = { 0u, 0u, 0u, 1u };

        *bits = (int)qwjxl_read_u32_dist(br, fkind, fn, foff, fval);
        *exponent = (int)qwjxl_read_bits(br, 4u) + 1;
    } else {
        static const uint32_t ival[4] = { 8u, 10u, 12u, 0u };
        static const int32_t ikind[4] = { 0, 0, 0, 1 };
        static const uint32_t in[4] = { 0u, 0u, 0u, 6u };
        static const uint32_t ioff[4] = { 0u, 0u, 0u, 1u };

        *bits = (int)qwjxl_read_u32_dist(br, ikind, in, ioff, ival);
        *exponent = 0;
    }
    if (br->error) return QWJXL_ERR_MALFORMED;
    return QWJXL_OK;
}

static QwJxlStatus jxl_skip_name(QwJxlBitReader *br, uint32_t max_len)
{
    static const int32_t kind[4] = { 0, 1, 1, 1 };
    static const uint32_t nbits[4] = { 0u, 4u, 5u, 10u };
    static const uint32_t off[4] = { 0u, 0u, 16u, 48u };
    static const uint32_t val[4] = { 0u, 0u, 0u, 0u };
    uint32_t len;

    len = qwjxl_read_u32_dist(br, kind, nbits, off, val);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (len > max_len) return QWJXL_ERR_MALFORMED;
    if (!qwjxl_skip_bits(br, (uint64_t)len * 8u)) return QWJXL_ERR_MALFORMED;
    return QWJXL_OK;
}

static QwJxlStatus jxl_read_preview_header(QwJxlBitReader *br)
{
    static const uint32_t d8_val[4] = { 16u, 32u, 0u, 0u };
    static const int32_t d8_kind[4] = { 0, 0, 1, 1 };
    static const uint32_t d8_n[4] = { 0u, 0u, 5u, 9u };
    static const uint32_t d8_off[4] = { 0u, 0u, 1u, 33u };
    static const int32_t val_kind[4] = { 1, 1, 1, 1 };
    static const uint32_t val_n[4] = { 6u, 8u, 10u, 12u };
    static const uint32_t val_off[4] = { 1u, 65u, 321u, 1345u };
    static const uint32_t val_z[4] = { 0u, 0u, 0u, 0u };
    static const uint32_t num[7] = { 1u, 12u, 4u, 3u, 16u, 5u, 2u };
    static const uint32_t den[7] = { 1u, 10u, 3u, 2u, 9u, 4u, 1u };
    int div8 = (int)qwjxl_read_bits(br, 1u);
    uint32_t ysize, ratio, xsize;

    if (br->error) return QWJXL_ERR_MALFORMED;
    if (div8 != 0) {
        ysize = qwjxl_read_u32_dist(br, d8_kind, d8_n, d8_off, d8_val);
        ysize *= 8u;
    } else {
        ysize = qwjxl_read_u32_dist(br, val_kind, val_n, val_off, val_z);
    }
    ratio = qwjxl_read_bits(br, 3u);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (ratio != 0u) {
        xsize = (uint32_t)(((uint64_t)ysize * num[ratio - 1u]) / den[ratio - 1u]);
    } else if (div8 != 0) {
        xsize = qwjxl_read_u32_dist(br, d8_kind, d8_n, d8_off, d8_val) * 8u;
    } else {
        xsize = qwjxl_read_u32_dist(br, val_kind, val_n, val_off, val_z);
    }
    (void)xsize;
    if (br->error) return QWJXL_ERR_MALFORMED;
    return QWJXL_OK;
}

static QwJxlStatus jxl_read_animation_header(QwJxlBitReader *br)
{
    static const int32_t nk[4] = { 0, 0, 1, 1 };
    static const uint32_t nn[4] = { 0u, 0u, 10u, 30u };
    static const uint32_t noff[4] = { 0u, 0u, 1u, 1u };
    static const uint32_t nv[4] = { 100u, 1000u, 0u, 0u };
    static const int32_t dk[4] = { 0, 0, 1, 1 };
    static const uint32_t dn[4] = { 0u, 0u, 8u, 10u };
    static const uint32_t doff[4] = { 0u, 0u, 1u, 1u };
    static const uint32_t dv[4] = { 1u, 1001u, 0u, 0u };
    static const int32_t lk[4] = { 0, 1, 1, 1 };
    static const uint32_t ln[4] = { 0u, 3u, 16u, 32u };
    static const uint32_t loff[4] = { 0u, 0u, 0u, 0u };
    static const uint32_t lv[4] = { 0u, 0u, 0u, 0u };

    (void)qwjxl_read_u32_dist(br, nk, nn, noff, nv);
    (void)qwjxl_read_u32_dist(br, dk, dn, doff, dv);
    (void)qwjxl_read_u32_dist(br, lk, ln, loff, lv);
    (void)qwjxl_read_bits(br, 1u);
    return br->error ? QWJXL_ERR_MALFORMED : QWJXL_OK;
}

static QwJxlStatus jxl_read_extra_channel_info(QwJxlBitReader *br,
                                               int *is_alpha)
{
    static const int32_t dim_kind[4] = { 0, 0, 0, 1 };
    static const uint32_t dim_n[4] = { 0u, 0u, 0u, 3u };
    static const uint32_t dim_off[4] = { 0u, 0u, 0u, 1u };
    static const uint32_t dim_val[4] = { 0u, 3u, 4u, 0u };
    static const int32_t cfa_kind[4] = { 0, 1, 1, 1 };
    static const uint32_t cfa_n[4] = { 0u, 2u, 4u, 8u };
    static const uint32_t cfa_off[4] = { 0u, 0u, 3u, 19u };
    static const uint32_t cfa_val[4] = { 1u, 0u, 0u, 0u };
    int all_default = (int)qwjxl_read_bits(br, 1u);
    int type = 0;
    int bits = 8, floating = 0, exponent = 0;
    QwJxlStatus status;

    if (br->error) return QWJXL_ERR_MALFORMED;
    if (all_default != 0) {
        *is_alpha = 1;
        return QWJXL_OK;
    }
    type = qwjxl_enum_u32(br);
    if (br->error) return QWJXL_ERR_MALFORMED;
    status = jxl_read_bit_depth(br, &bits, &floating, &exponent);
    if (status != QWJXL_OK) return status;
    (void)qwjxl_read_u32_dist(br, dim_kind, dim_n, dim_off, dim_val);
    if (br->error) return QWJXL_ERR_MALFORMED;
    status = jxl_skip_name(br, 1071u);
    if (status != QWJXL_OK) return status;
    if (type == 0) {
        (void)qwjxl_read_bits(br, 1u); /* alpha_associated */
        *is_alpha = 1;
    } else if (type == 2) {
        if (!qwjxl_skip_bits(br, 64u)) return QWJXL_ERR_MALFORMED;
    } else if (type == 5) {
        (void)qwjxl_read_u32_dist(br, cfa_kind, cfa_n, cfa_off, cfa_val);
    }
    if (br->error) return QWJXL_ERR_MALFORMED;
    return QWJXL_OK;
}

/* ---- codestream headers ------------------------------------------------ */

QwJxlStatus qwjxl_read_signature(QwJxlBitReader *br)
{
    uint32_t a, b;

    if (!br) return QWJXL_ERR_INVALID_ARGUMENT;
    a = qwjxl_read_bits(br, 8u);
    b = qwjxl_read_bits(br, 8u);
    if (br->error || a != 0xffu || b != 0x0au) return QWJXL_ERR_MALFORMED;
    return QWJXL_OK;
}

QwJxlStatus qwjxl_read_size(QwJxlBitReader *br, QwJxlSize *size)
{
    static const uint32_t num[7] = { 1u, 12u, 4u, 3u, 16u, 5u, 2u };
    static const uint32_t den[7] = { 1u, 10u, 3u, 2u, 9u, 4u, 1u };
    uint32_t ysize, ratio, xsize;

    if (!br || !size) return QWJXL_ERR_INVALID_ARGUMENT;
    memset(size, 0, sizeof(*size));
    size->small = (int)qwjxl_read_bits(br, 1u);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (size->small != 0) {
        ysize = (qwjxl_read_bits(br, 5u) + 1u) * 8u;
    } else {
        ysize = jxl_large_size(br);
    }
    ratio = qwjxl_read_bits(br, 3u);
    if (br->error) return QWJXL_ERR_MALFORMED;
    size->ratio = (int)ratio;
    if (ratio != 0u) {
        xsize = (uint32_t)(((uint64_t)ysize * num[ratio - 1u]) /
                           den[ratio - 1u]);
    } else if (size->small != 0) {
        xsize = (qwjxl_read_bits(br, 5u) + 1u) * 8u;
    } else {
        xsize = jxl_large_size(br);
    }
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (xsize == 0u || ysize == 0u) return QWJXL_ERR_MALFORMED;
    size->xsize = xsize;
    size->ysize = ysize;
    return QWJXL_OK;
}

QwJxlStatus qwjxl_read_image_metadata(QwJxlBitReader *br,
                                      QwJxlImageMetadata *md)
{
    static const int32_t ec_kind[4] = { 0, 0, 1, 1 };
    static const uint32_t ec_n[4] = { 0u, 0u, 4u, 12u };
    static const uint32_t ec_off[4] = { 0u, 0u, 2u, 1u };
    static const uint32_t ec_val[4] = { 0u, 1u, 0u, 0u };
    int all_default;
    int color_space = -1;
    QwJxlStatus status;

    if (!br || !md) return QWJXL_ERR_INVALID_ARGUMENT;
    memset(md, 0, sizeof(*md));
    md->orientation = 1;
    md->tone_mapping_all_default = 1;
    md->color_space = -1;
    all_default = (int)qwjxl_read_bits(br, 1u);
    if (br->error) return QWJXL_ERR_MALFORMED;
    md->all_default = all_default;
    if (all_default != 0) {
        md->bit_depth = 8;
        md->modular_16bit_sufficient = 1;
        md->xyb_encoded = 1;
        md->colour_all_default = 1;
        md->color_space = 0;
        /* The all-default metadata implies XYB-encoded (VarDCT) samples. */
        return QWJXL_ERR_UNSUPPORTED;
    } else {
        md->extra_fields = (int)qwjxl_read_bits(br, 1u);
        if (br->error) return QWJXL_ERR_MALFORMED;
        if (md->extra_fields != 0) {
            md->orientation = (int)qwjxl_read_bits(br, 3u) + 1;
            if (br->error) return QWJXL_ERR_MALFORMED;
            md->have_intrinsic_size = (int)qwjxl_read_bits(br, 1u);
            if (br->error) return QWJXL_ERR_MALFORMED;
            if (md->have_intrinsic_size != 0) {
                QwJxlSize intrinsic;

                status = qwjxl_read_size(br, &intrinsic);
                if (status != QWJXL_OK) return status;
            }
            md->preview = (int)qwjxl_read_bits(br, 1u);
            if (br->error) return QWJXL_ERR_MALFORMED;
            if (md->preview != 0) {
                status = jxl_read_preview_header(br);
                if (status != QWJXL_OK) return status;
            }
            md->animation = (int)qwjxl_read_bits(br, 1u);
            if (br->error) return QWJXL_ERR_MALFORMED;
            if (md->animation != 0) {
                status = jxl_read_animation_header(br);
                if (status != QWJXL_OK) return status;
            }
        }
        status = jxl_read_bit_depth(br, &md->bit_depth,
                                    &md->floating_point,
                                    &md->exponent_bits);
        if (status != QWJXL_OK) return status;
        md->modular_16bit_sufficient = (int)qwjxl_read_bits(br, 1u);
        if (br->error) return QWJXL_ERR_MALFORMED;
        md->extra_channels = qwjxl_read_u32_dist(br, ec_kind, ec_n, ec_off,
                                                 ec_val);
        if (br->error) return QWJXL_ERR_MALFORMED;
        if (md->extra_channels > 256u) return QWJXL_ERR_RESOURCE_LIMIT;
        {
            uint32_t i;

            for (i = 0; i < md->extra_channels; ++i) {
                int is_alpha = 0;

                status = jxl_read_extra_channel_info(br, &is_alpha);
                if (status != QWJXL_OK) return status;
                if (is_alpha != 0) md->has_alpha = 1;
            }
        }
        md->xyb_encoded = (int)qwjxl_read_bits(br, 1u);
        if (br->error) return QWJXL_ERR_MALFORMED;
        if (md->xyb_encoded != 0) {
            /* XYB-encoded samples are lossy/VarDCT; outside the subset. */
            return QWJXL_ERR_UNSUPPORTED;
        }
        md->colour_all_default = (int)qwjxl_read_bits(br, 1u);
        if (br->error) return QWJXL_ERR_MALFORMED;
        if (md->colour_all_default != 0) {
            md->color_space = 0;
            md->want_icc = 0;
        } else {
            md->want_icc = (int)qwjxl_read_bits(br, 1u);
            if (br->error) return QWJXL_ERR_MALFORMED;
            if (md->want_icc != 0) {
                /* An ICC profile follows; its entropy coding is outside the
                 * supported subset. */
                return QWJXL_ERR_UNSUPPORTED;
            }
            color_space = qwjxl_enum_u32(br);
            if (br->error) return QWJXL_ERR_MALFORMED;
            md->color_space = color_space;
            if (color_space == 2 || color_space == 3)
                return QWJXL_ERR_UNSUPPORTED;
            {
                int wp = qwjxl_enum_u32(br);
                if (br->error) return QWJXL_ERR_MALFORMED;
                if (wp == 2) {
                    if (!qwjxl_skip_bits(br, 64u))
                        return QWJXL_ERR_MALFORMED;
                }
                if (color_space == 0) {
                    int prim = qwjxl_enum_u32(br);
                    if (br->error) return QWJXL_ERR_MALFORMED;
                    if (prim == 2) {
                        if (!qwjxl_skip_bits(br, 192u))
                            return QWJXL_ERR_MALFORMED;
                    }
                }
                if (qwjxl_read_bits(br, 1u) != 0u) {
                    if (!qwjxl_skip_bits(br, 24u))
                        return QWJXL_ERR_MALFORMED;
                } else {
                    (void)qwjxl_enum_u32(br);
                    if (br->error) return QWJXL_ERR_MALFORMED;
                }
                (void)qwjxl_enum_u32(br);
                if (br->error) return QWJXL_ERR_MALFORMED;
            }
        }
        if (md->extra_fields != 0) {
            md->tone_mapping_all_default = (int)qwjxl_read_bits(br, 1u);
            if (br->error) return QWJXL_ERR_MALFORMED;
            if (md->tone_mapping_all_default == 0) {
                if (!qwjxl_skip_bits(br, 32u)) return QWJXL_ERR_MALFORMED;
                (void)qwjxl_read_bits(br, 1u);
                if (!qwjxl_skip_bits(br, 16u)) return QWJXL_ERR_MALFORMED;
                if (br->error) return QWJXL_ERR_MALFORMED;
            }
        }
    }
    {
        int ext_present = 0;

        status = jxl_read_extensions(br, &ext_present);
        if (status != QWJXL_OK) return status;
        md->extensions = ext_present;
    }
    {
        int ct_all_default = (int)qwjxl_read_bits(br, 1u);
        if (br->error) return QWJXL_ERR_MALFORMED;
        if (ct_all_default == 0) {
            if (md->xyb_encoded != 0) {
                int opsin_default = (int)qwjxl_read_bits(br, 1u);
                if (br->error) return QWJXL_ERR_MALFORMED;
                if (opsin_default == 0 &&
                    !qwjxl_skip_bits(br, 16u * 16u))
                    return QWJXL_ERR_MALFORMED;
            }
            {
                int mask = (int)qwjxl_read_bits(br, 3u);
                static const int weight_counts[3] = { 15, 55, 210 };
                int b;

                if (br->error) return QWJXL_ERR_MALFORMED;
                for (b = 0; b < 3; ++b) {
                    if ((mask & (1 << b)) != 0) {
                        if (!qwjxl_skip_bits(br,
                                             (uint64_t)weight_counts[b] * 16u))
                            return QWJXL_ERR_MALFORMED;
                    }
                }
            }
        }
    }
    qwjxl_align_byte(br);
    if (br->error) return QWJXL_ERR_MALFORMED;
    return QWJXL_OK;
}

QwJxlStatus qwjxl_read_frame_header(QwJxlBitReader *br,
                                    const QwJxlImageMetadata *md,
                                    QwJxlFrameHeader *fh)
{
    static const int32_t ft_kind[4] = { 0, 0, 0, 0 };
    static const uint32_t ft_n[4] = { 0u, 0u, 0u, 0u };
    static const uint32_t ft_off[4] = { 0u, 0u, 0u, 0u };
    static const uint32_t ft_val[4] = { 0u, 1u, 2u, 3u };
    static const int32_t up_kind[4] = { 0, 0, 0, 0 };
    static const uint32_t up_n[4] = { 0u, 0u, 0u, 0u };
    static const uint32_t up_off[4] = { 0u, 0u, 0u, 0u };
    static const uint32_t up_val[4] = { 1u, 2u, 4u, 8u };
    static const int32_t p_kind[4] = { 0, 0, 0, 1 };
    static const uint32_t p_n[4] = { 0u, 0u, 0u, 3u };
    static const uint32_t p_off[4] = { 0u, 0u, 0u, 4u };
    static const uint32_t p_val[4] = { 1u, 2u, 3u, 0u };
    static const int32_t ds_kind[4] = { 0, 0, 0, 1 };
    static const uint32_t ds_n[4] = { 0u, 0u, 0u, 1u };
    static const uint32_t ds_off[4] = { 0u, 0u, 0u, 3u };
    static const uint32_t ds_val[4] = { 0u, 1u, 2u, 0u };
    static const int32_t lp_kind[4] = { 0, 0, 0, 1 };
    static const uint32_t lp_n[4] = { 0u, 0u, 0u, 3u };
    static const uint32_t lp_off[4] = { 0u, 0u, 0u, 0u };
    static const uint32_t lp_val[4] = { 0u, 1u, 2u, 0u };
    static const uint32_t lf_val[4] = { 1u, 2u, 3u, 4u };
    static const int32_t bm_kind[4] = { 0, 0, 0, 1 };
    static const uint32_t bm_n[4] = { 0u, 0u, 0u, 2u };
    static const uint32_t bm_off[4] = { 0u, 0u, 0u, 3u };
    static const uint32_t bm_val[4] = { 0u, 1u, 2u, 0u };
    static const int32_t cr_kind[4] = { 1, 1, 1, 1 };
    static const uint32_t cr_n[4] = { 8u, 11u, 14u, 30u };
    static const uint32_t cr_off[4] = { 0u, 256u, 2304u, 18688u };
    static const uint32_t cr_val[4] = { 0u, 0u, 0u, 0u };
    static const int32_t dn_kind[4] = { 0, 0, 1, 1 };
    static const uint32_t dn_n[4] = { 0u, 0u, 8u, 32u };
    static const uint32_t dn_off[4] = { 0u, 0u, 0u, 0u };
    static const uint32_t dn_val[4] = { 0u, 1u, 0u, 0u };
    QwJxlStatus status;
    int all_default;

    if (!br || !md || !fh) return QWJXL_ERR_INVALID_ARGUMENT;
    memset(fh, 0, sizeof(*fh));
    fh->upsampling = 1;
    fh->group_size_shift = 1;
    fh->num_passes = 1;
    fh->is_last = 1;
    all_default = (int)qwjxl_read_bits(br, 1u);
    if (br->error) return QWJXL_ERR_MALFORMED;
    fh->all_default = all_default;
    if (all_default != 0) {
        /* Default frame: regular VarDCT, not supported by the decoder. */
        return QWJXL_OK;
    }
    fh->frame_type = (int)qwjxl_read_u32_dist(br, ft_kind, ft_n, ft_off,
                                              ft_val);
    fh->modular = (int)qwjxl_read_bits(br, 1u);
    fh->flags = qwjxl_read_u64(br);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (md->xyb_encoded != 0) {
        fh->do_ycbcr = 0;
    } else {
        fh->do_ycbcr = (int)qwjxl_read_bits(br, 1u);
        if (br->error) return QWJXL_ERR_MALFORMED;
    }
    if (fh->do_ycbcr != 0 && (fh->flags & 0x20u) == 0u) {
        if (!qwjxl_skip_bits(br, 6u)) return QWJXL_ERR_MALFORMED;
    }
    if ((fh->flags & 0x20u) == 0u) {
        fh->upsampling = (int)qwjxl_read_u32_dist(br, up_kind, up_n, up_off,
                                                  up_val);
        if (br->error) return QWJXL_ERR_MALFORMED;
    }
    if (fh->modular != 0) {
        fh->group_size_shift = (int)qwjxl_read_bits(br, 2u);
        if (br->error) return QWJXL_ERR_MALFORMED;
    } else if (md->xyb_encoded != 0) {
        if (!qwjxl_skip_bits(br, 6u)) return QWJXL_ERR_MALFORMED;
    }
    if (fh->frame_type != 2) {
        fh->num_passes = (int)qwjxl_read_u32_dist(br, p_kind, p_n, p_off,
                                                  p_val);
        if (br->error) return QWJXL_ERR_MALFORMED;
        if (fh->num_passes != 1) {
            uint32_t num_ds;
            uint32_t i;

            num_ds = qwjxl_read_u32_dist(br, ds_kind, ds_n, ds_off, ds_val);
            if (br->error || num_ds > 4u) return QWJXL_ERR_MALFORMED;
            if (!qwjxl_skip_bits(br, (uint64_t)(fh->num_passes - 1) * 2u))
                return QWJXL_ERR_MALFORMED;
            for (i = 0; i < num_ds; ++i) {
                (void)qwjxl_read_u32_dist(br, up_kind, up_n, up_off, up_val);
            }
            for (i = 0; i < num_ds; ++i) {
                (void)qwjxl_read_u32_dist(br, lp_kind, lp_n, lp_off, lp_val);
            }
            if (br->error) return QWJXL_ERR_MALFORMED;
        }
    }
    if (fh->frame_type == 1) {
        (void)qwjxl_read_u32_dist(br, up_kind, up_n, up_off, lf_val);
        if (br->error) return QWJXL_ERR_MALFORMED;
        return QWJXL_ERR_UNSUPPORTED;
    }
    fh->have_crop = (int)qwjxl_read_bits(br, 1u);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (fh->have_crop != 0) {
        (void)qwjxl_read_u32_dist(br, cr_kind, cr_n, cr_off, cr_val);
        (void)qwjxl_read_u32_dist(br, cr_kind, cr_n, cr_off, cr_val);
        (void)qwjxl_read_u32_dist(br, cr_kind, cr_n, cr_off, cr_val);
        (void)qwjxl_read_u32_dist(br, cr_kind, cr_n, cr_off, cr_val);
        if (br->error) return QWJXL_ERR_MALFORMED;
        return QWJXL_ERR_UNSUPPORTED;
    }
    if (fh->frame_type == 0 || fh->frame_type == 3) {
        fh->blend_mode = (int)qwjxl_read_u32_dist(br, bm_kind, bm_n, bm_off,
                                                  bm_val);
        if (br->error) return QWJXL_ERR_MALFORMED;
        if (fh->blend_mode != 0 || md->extra_channels != 0u)
            return QWJXL_ERR_UNSUPPORTED;
        if (md->animation != 0) {
            (void)qwjxl_read_u32_dist(br, dn_kind, dn_n, dn_off, dn_val);
            if (br->error) return QWJXL_ERR_MALFORMED;
            return QWJXL_ERR_UNSUPPORTED;
        }
        fh->is_last = (int)qwjxl_read_bits(br, 1u);
        if (br->error) return QWJXL_ERR_MALFORMED;
        if (fh->is_last == 0) return QWJXL_ERR_UNSUPPORTED;
    } else if (fh->frame_type == 2) {
        return QWJXL_ERR_UNSUPPORTED;
    }
    status = jxl_skip_name(br, 1071u);
    if (status != QWJXL_OK) return status;
    {
        int lf_default = (int)qwjxl_read_bits(br, 1u);

        if (br->error) return QWJXL_ERR_MALFORMED;
        if (lf_default == 0) {
            fh->gab = (int)qwjxl_read_bits(br, 1u);
            if (br->error) return QWJXL_ERR_MALFORMED;
            if (fh->gab != 0) {
                int gab_custom = (int)qwjxl_read_bits(br, 1u);
                if (br->error) return QWJXL_ERR_MALFORMED;
                if (gab_custom != 0 && !qwjxl_skip_bits(br, 96u))
                    return QWJXL_ERR_MALFORMED;
            }
            fh->epf_iters = (int)qwjxl_read_bits(br, 2u);
            if (br->error) return QWJXL_ERR_MALFORMED;
            if (fh->epf_iters > 0) {
                if (fh->modular == 0) {
                    int sharp_custom = (int)qwjxl_read_bits(br, 1u);
                    if (br->error) return QWJXL_ERR_MALFORMED;
                    if (sharp_custom != 0 && !qwjxl_skip_bits(br, 128u))
                        return QWJXL_ERR_MALFORMED;
                }
                {
                    int weight_custom = (int)qwjxl_read_bits(br, 1u);
                    if (br->error) return QWJXL_ERR_MALFORMED;
                    if (weight_custom != 0 && !qwjxl_skip_bits(br, 80u))
                        return QWJXL_ERR_MALFORMED;
                }
                {
                    int sigma_custom = (int)qwjxl_read_bits(br, 1u);
                    if (br->error) return QWJXL_ERR_MALFORMED;
                    if (sigma_custom != 0 &&
                        !qwjxl_skip_bits(br, fh->modular != 0 ? 48u : 64u))
                        return QWJXL_ERR_MALFORMED;
                }
                if (fh->modular != 0 && !qwjxl_skip_bits(br, 16u))
                    return QWJXL_ERR_MALFORMED;
            }
            {
                int ext_present = 0;

                status = jxl_read_extensions(br, &ext_present);
                if (status != QWJXL_OK) return status;
            }
        }
    }
    {
        int ext_present = 0;

        status = jxl_read_extensions(br, &ext_present);
        if (status != QWJXL_OK) return status;
        fh->extensions = ext_present;
    }
    if (fh->gab != 0 || fh->epf_iters != 0) fh->needs_filtering = 1;
    return QWJXL_OK;
}

/* ---- header writers (encoder) ----------------------------------------- */

int qwjxl_write_signature(QwJxlBitWriter *bw)
{
    return qwjxl_bw_write(bw, 0xffu, 8u) && qwjxl_bw_write(bw, 0x0au, 8u);
}

int qwjxl_write_size(QwJxlBitWriter *bw, uint32_t width, uint32_t height)
{
    int small = (width % 8u == 0u && height % 8u == 0u &&
                 width <= 256u && height <= 256u);
    static const uint32_t nbits[4] = { 9u, 13u, 18u, 30u };
    static const uint32_t off[4] = { 1u, 1u, 1u, 1u };

    if (!qwjxl_bw_write(bw, small ? 1u : 0u, 1u)) return 0;
    if (small != 0) {
        if (!qwjxl_bw_write(bw, height / 8u - 1u, 5u)) return 0;
    } else if (!qwjxl_bw_u32_dist(bw, height, nbits, off)) {
        return 0;
    }
    if (!qwjxl_bw_write(bw, 0u, 3u)) return 0; /* ratio: explicit xsize */
    if (small != 0) {
        return qwjxl_bw_write(bw, width / 8u - 1u, 5u);
    }
    return qwjxl_bw_u32_dist(bw, width, nbits, off);
}

int qwjxl_write_image_metadata(QwJxlBitWriter *bw, int gray,
                               uint32_t bits_per_sample)
{
    unsigned sel;

    if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* all_default */
    if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* extra_fields */
    if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* floating point */
    if (bits_per_sample == 8u) sel = 0u;
    else if (bits_per_sample == 10u) sel = 1u;
    else if (bits_per_sample == 12u) sel = 2u;
    else if (bits_per_sample == 16u) sel = 3u;
    else return 0;
    if (!qwjxl_bw_write(bw, sel, 2u)) return 0;
    if (sel == 3u && !qwjxl_bw_write(bw, bits_per_sample - 1u, 6u)) return 0;
    if (!qwjxl_bw_write(bw, 1u, 1u)) return 0; /* modular 16-bit sufficient */
    if (!qwjxl_bw_write(bw, 0u, 2u)) return 0; /* num_extra_channels = 0 */
    if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* xyb_encoded = 0 */
    if (gray != 0) {
        if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* colour all_default */
        if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* want_icc */
        if (!qwjxl_bw_enum(bw, 1u)) return 0;      /* colour_space = grey */
        if (!qwjxl_bw_enum(bw, 1u)) return 0;      /* white_point = D65 */
        if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* have_gamma = 0 */
        if (!qwjxl_bw_enum(bw, 1u)) return 0;      /* BT.709 */
        if (!qwjxl_bw_enum(bw, 0u)) return 0;      /* perceptual */
    } else {
        if (!qwjxl_bw_write(bw, 1u, 1u)) return 0; /* colour all_default: sRGB */
    }
    if (!qwjxl_bw_u64(bw, 0u)) return 0; /* extensions */
    if (!qwjxl_bw_write(bw, 1u, 1u)) return 0; /* custom transform all_default */
    return !bw->error;
}

int qwjxl_write_frame_header(QwJxlBitWriter *bw, uint32_t width,
                             uint32_t height)
{
    uint32_t maxdim = width > height ? width : height;
    unsigned shift = 0u;
    uint32_t group_dim = QWJXL_GROUP_BASE_DIM;

    while (group_dim < maxdim && shift < QWJXL_MAX_GROUP_SHIFT) {
        ++shift;
        group_dim <<= 1;
    }
    if (group_dim < maxdim) return 0;
    if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* all_default = 0 */
    if (!qwjxl_bw_write(bw, 0u, 2u)) return 0; /* frame_type = regular */
    if (!qwjxl_bw_write(bw, 1u, 1u)) return 0; /* modular */
    if (!qwjxl_bw_u64(bw, 0u)) return 0;       /* flags = 0 */
    if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* do_YCbCr = 0 */
    if (!qwjxl_bw_write(bw, 0u, 2u)) return 0; /* upsampling = 1 */
    if (!qwjxl_bw_write(bw, shift, 2u)) return 0; /* group_size_shift */
    if (!qwjxl_bw_write(bw, 0u, 2u)) return 0; /* num_passes = 1 */
    if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* have_crop = 0 */
    if (!qwjxl_bw_write(bw, 0u, 2u)) return 0; /* blending = replace */
    if (!qwjxl_bw_write(bw, 1u, 1u)) return 0; /* is_last = 1 */
    if (!qwjxl_bw_write(bw, 0u, 2u)) return 0; /* name length = 0 */
    if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* loop filter not default */
    if (!qwjxl_bw_write(bw, 0u, 1u)) return 0; /* gab = 0 */
    if (!qwjxl_bw_write(bw, 0u, 2u)) return 0; /* epf_iters = 0 */
    if (!qwjxl_bw_u64(bw, 0u)) return 0;       /* loop filter extensions */
    if (!qwjxl_bw_u64(bw, 0u)) return 0;       /* frame extensions */
    return !bw->error;
}
