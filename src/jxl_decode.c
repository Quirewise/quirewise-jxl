/* Public decode entry points and the lossless Modular decode pipeline. */
#include "jxl_internal.h"

#include <stdlib.h>
#include <string.h>

static QwJxlStatus jxl_decode_section(const uint8_t *sec_data, size_t sec_size,
                                      uint32_t width, uint32_t height,
                                      int num_channels, int bit_depth,
                                      QwJxlImage *out)
{
    QwJxlBitReader br;
    QwJxlCode code;
    QwJxlCode gcode;
    QwJxlTree tree;
    QwJxlGroupHeader gh;
    QwJxlAnsDecoder ans;
    int32_t *channels[4] = { NULL, NULL, NULL, NULL };
    uint8_t *pixels = NULL;
    QwJxlStatus status = QWJXL_OK;
    int c;
    int tc;
    int dc_default;
    int has_tree;
    int nctx;
    int i;

    memset(&code, 0, sizeof(code));
    memset(&gcode, 0, sizeof(gcode));
    memset(&tree, 0, sizeof(tree));
    memset(&gh, 0, sizeof(gh));
    qwjxl_reader_init(&br, sec_data, sec_size);
    dc_default = (int)qwjxl_read_bits(&br, 1u);
    if (br.error) return QWJXL_ERR_MALFORMED;
    if (dc_default != 1) return QWJXL_ERR_UNSUPPORTED;
    has_tree = (int)qwjxl_read_bits(&br, 1u);
    if (br.error) return QWJXL_ERR_MALFORMED;
    if (has_tree != 1) return QWJXL_ERR_UNSUPPORTED;

    status = qwjxl_decode_code(&br, 6, &code);
    if (status != QWJXL_OK) goto done;
    status = qwjxl_decode_tree(&br, &code, &tree);
    qwjxl_code_free(&code);
    if (status != QWJXL_OK) goto done;
    status = qwjxl_validate_tree(&tree);
    if (status != QWJXL_OK) goto done;

    nctx = (tree.count + 1) / 2;
    status = qwjxl_decode_code(&br, nctx, &gcode);
    if (status != QWJXL_OK) goto done;
    status = qwjxl_read_group_header(&br, &gh);
    if (status != QWJXL_OK) goto done;

    for (c = 0; c < num_channels; ++c) {
        size_t count = (size_t)width * (size_t)height;

        channels[c] = (int32_t *)calloc(count, sizeof(int32_t));
        if (!channels[c]) {
            status = QWJXL_ERR_OUT_OF_MEMORY;
            goto done;
        }
    }
    memset(&ans, 0, sizeof(ans));
    if (gcode.use_prefix_code == 0) qwjxl_ans_init(&ans, &br);
    for (c = 0; c < num_channels; ++c) {
        if (!qwjxl_decode_channel(&br, &ans, &gcode, &tree, c, (int)width,
                                  (int)height, channels[c])) {
            status = QWJXL_ERR_MALFORMED;
            goto done;
        }
    }
    if (gcode.use_prefix_code == 0 &&
        ans.state != (QWJXL_ANS_SIGNATURE << 16)) {
        status = QWJXL_ERR_MALFORMED;
        goto done;
    }
    for (tc = (int)gh.num_transforms - 1; tc >= 0; --tc) {
        if (!qwjxl_inverse_rct(channels, num_channels, (int)width,
                               (int)height, gh.transforms[tc].rct_type)) {
            status = QWJXL_ERR_MALFORMED;
            goto done;
        }
    }
    {
        size_t sample_bytes = bit_depth == 8 ? 1u : 2u;
        size_t stride = (size_t)width * (size_t)num_channels * sample_bytes;
        size_t total = stride * (size_t)height;
        int32_t max_value = bit_depth >= 16 ? 65535 : ((1 << bit_depth) - 1);

        if ((size_t)height != 0 && total / (size_t)height != stride) {
            status = QWJXL_ERR_RESOURCE_LIMIT;
            goto done;
        }
        if (total > QWJXL_MAX_DECODE_OUTPUT_BYTES) {
            status = QWJXL_ERR_RESOURCE_LIMIT;
            goto done;
        }
        pixels = (uint8_t *)malloc(total ? total : 1u);
        if (!pixels) {
            status = QWJXL_ERR_OUT_OF_MEMORY;
            goto done;
        }
        for (i = 0; i < (int)((size_t)width * (size_t)height); ++i) {
            int k;

            for (k = 0; k < num_channels; ++k) {
                int32_t v = channels[k][i];

                if (v < 0) v = 0;
                if (v > max_value) v = max_value;
                if (bit_depth == 8) {
                    pixels[(size_t)i * (size_t)num_channels + (size_t)k] =
                        (uint8_t)v;
                } else {
                    size_t o = ((size_t)i * (size_t)num_channels + (size_t)k) *
                               2u;
                    pixels[o] = (uint8_t)((uint32_t)v & 0xffu);
                    pixels[o + 1u] = (uint8_t)(((uint32_t)v >> 8) & 0xffu);
                }
            }
        }
        out->data = pixels;
        out->size = total;
        out->width = width;
        out->height = height;
        out->channels = (uint32_t)num_channels;
        out->bits_per_sample = (uint32_t)bit_depth;
        out->stride = stride;
        if (bit_depth == 8) {
            out->format = num_channels == 1 ? QWJXL_PIXEL_GRAY8
                                            : QWJXL_PIXEL_RGB8;
        } else {
            out->format = num_channels == 1 ? QWJXL_PIXEL_GRAY16
                                            : QWJXL_PIXEL_RGB16;
        }
        pixels = NULL;
    }

done:
    free(pixels);
    qwjxl_group_header_free(&gh);
    qwjxl_code_free(&gcode);
    qwjxl_tree_free(&tree);
    for (c = 0; c < 4; ++c) free(channels[c]);
    return status;
}

QwJxlStatus qwjxl_decode(const uint8_t *data, size_t size,
                         QwJxlImage *out_image)
{
    QwJxlContainer container;
    QwJxlBitReader br;
    QwJxlSize image_size;
    QwJxlImageMetadata md;
    QwJxlFrameHeader fh;
    QwJxlStatus status;
    uint32_t group_dim;
    int num_channels;
    const int32_t toc_kind[4] = { 1, 1, 1, 1 };
    const uint32_t toc_nbits[4] = { 10u, 14u, 22u, 30u };
    uint32_t toc_off[4];
    uint32_t entry;
    size_t sec_pos, remaining;

    if (!out_image) return QWJXL_ERR_INVALID_ARGUMENT;
    memset(out_image, 0, sizeof(*out_image));
    if (!data) return QWJXL_ERR_INVALID_ARGUMENT;
    if (size == 0u) return QWJXL_ERR_MALFORMED;
    status = qwjxl_unwrap_container(data, size, &container);
    if (status != QWJXL_OK) return status;
    qwjxl_reader_init(&br, container.codestream.data, container.codestream.size);

    status = qwjxl_read_signature(&br);
    if (status != QWJXL_OK) goto done;
    status = qwjxl_read_size(&br, &image_size);
    if (status != QWJXL_OK) goto done;
    if (image_size.xsize > QWJXL_MAX_DECODE_DIMENSION ||
        image_size.ysize > QWJXL_MAX_DECODE_DIMENSION) {
        status = QWJXL_ERR_RESOURCE_LIMIT;
        goto done;
    }
    status = qwjxl_read_image_metadata(&br, &md);
    if (status != QWJXL_OK) goto done;
    if (md.preview != 0 || md.animation != 0 || md.orientation != 1 ||
        md.floating_point != 0 || md.xyb_encoded != 0 ||
        md.extra_channels != 0u || md.want_icc != 0 ||
        (md.color_space != 0 && md.color_space != 1) ||
        md.bit_depth < 8 || md.bit_depth > 16) {
        status = QWJXL_ERR_UNSUPPORTED;
        goto done;
    }
    status = qwjxl_read_frame_header(&br, &md, &fh);
    if (status != QWJXL_OK) goto done;
    if (fh.all_default != 0 || fh.modular == 0 || fh.frame_type != 0 ||
        fh.upsampling != 1 || fh.flags != 0u || fh.num_passes != 1 ||
        fh.have_crop != 0 || fh.blend_mode != 0 || fh.is_last == 0 ||
        fh.needs_filtering != 0 || fh.extensions != 0 || fh.do_ycbcr != 0) {
        status = QWJXL_ERR_UNSUPPORTED;
        goto done;
    }
    group_dim = QWJXL_GROUP_BASE_DIM << (unsigned)fh.group_size_shift;
    if (image_size.xsize > group_dim || image_size.ysize > group_dim) {
        status = QWJXL_ERR_UNSUPPORTED; /* multi-group frame */
        goto done;
    }
    num_channels = md.color_space == 1 ? 1 : 3;
    {
        uint64_t output_bytes = (uint64_t)image_size.xsize *
                                (uint64_t)image_size.ysize *
                                (uint64_t)num_channels *
                                (md.bit_depth == 8 ? 1u : 2u);

        if (output_bytes > (uint64_t)QWJXL_MAX_DECODE_OUTPUT_BYTES) {
            status = QWJXL_ERR_RESOURCE_LIMIT;
            goto done;
        }
    }

    /* TOC: a single-section frame (one pass, one group) has one entry. */
    {
        int permuted = (int)qwjxl_read_bits(&br, 1u);

        if (br.error) {
            status = QWJXL_ERR_MALFORMED;
            goto done;
        }
        if (permuted != 0) {
            status = QWJXL_ERR_UNSUPPORTED;
            goto done;
        }
        qwjxl_align_byte(&br);
        if (br.error) {
            status = QWJXL_ERR_MALFORMED;
            goto done;
        }
        toc_off[0] = 0u;
        toc_off[1] = 1024u;
        toc_off[2] = 17408u;
        toc_off[3] = 4211712u;
        entry = qwjxl_read_u32_dist(&br, toc_kind, toc_nbits, toc_off,
                                    toc_off);
        if (br.error) {
            status = QWJXL_ERR_MALFORMED;
            goto done;
        }
        qwjxl_align_byte(&br);
        if (br.error) {
            status = QWJXL_ERR_MALFORMED;
            goto done;
        }
    }
    sec_pos = qwjxl_bits_read(&br) / 8u;
    if (sec_pos > container.codestream.size) {
        status = QWJXL_ERR_MALFORMED;
        goto done;
    }
    remaining = container.codestream.size - sec_pos;
    if (entry == 0u || (size_t)entry > remaining) {
        status = QWJXL_ERR_MALFORMED;
        goto done;
    }
    status = jxl_decode_section(container.codestream.data + sec_pos,
                                (size_t)entry, image_size.xsize,
                                image_size.ysize, num_channels, md.bit_depth,
                                out_image);
    if (status != QWJXL_OK) memset(out_image, 0, sizeof(*out_image));

done:
    qwjxl_container_free(&container);
    return status;
}

QwJxlStatus qwjxl_decode_rgb8(const uint8_t *data, size_t size,
                              uint8_t **out_pixels, uint32_t *out_width,
                              uint32_t *out_height)
{
    QwJxlImage image;
    QwJxlStatus status;
    uint8_t *rgb = NULL;
    uint32_t out_w = 0u, out_h = 0u;
    size_t count;
    size_t i;

    if (out_pixels) *out_pixels = NULL;
    if (out_width) *out_width = 0u;
    if (out_height) *out_height = 0u;
    status = qwjxl_decode(data, size, &image);
    if (status != QWJXL_OK) return status;
    count = (size_t)image.width * (size_t)image.height;
    if (count == 0u || count > SIZE_MAX / 3u) {
        qwjxl_image_free(&image);
        return QWJXL_ERR_MALFORMED;
    }
    rgb = (uint8_t *)malloc(count * 3u);
    if (!rgb) {
        qwjxl_image_free(&image);
        return QWJXL_ERR_OUT_OF_MEMORY;
    }
    if (image.format == QWJXL_PIXEL_RGB8) {
        memcpy(rgb, image.data, count * 3u);
    } else if (image.format == QWJXL_PIXEL_GRAY8) {
        for (i = 0; i < count; ++i) {
            rgb[i * 3u] = image.data[i];
            rgb[i * 3u + 1u] = image.data[i];
            rgb[i * 3u + 2u] = image.data[i];
        }
    } else {
        int channels = image.channels == 1 ? 1 : 3;
        uint32_t depth = image.bits_per_sample;
        uint32_t max_value = depth >= 16 ? 65535u : ((1u << depth) - 1u);

        for (i = 0; i < count; ++i) {
            uint32_t k;

            for (k = 0; k < 3u; ++k) {
                uint32_t src = channels == 1 ? 0u : k;
                size_t o = (i * (size_t)channels + (size_t)src) * 2u;
                uint32_t v = (uint32_t)image.data[o] |
                             ((uint32_t)image.data[o + 1u] << 8);
                uint32_t scaled;

                if (v > max_value) v = max_value;
                scaled = (uint32_t)(((uint64_t)v * 255u +
                                     ((1u << (depth - 1u)) - 1u)) /
                                    max_value);
                rgb[i * 3u + k] = (uint8_t)(scaled > 255u ? 255u : scaled);
            }
        }
    }
    out_w = image.width;
    out_h = image.height;
    qwjxl_image_free(&image);
    if (out_pixels) *out_pixels = rgb;
    if (out_width) *out_width = out_w;
    if (out_height) *out_height = out_h;
    return QWJXL_OK;
}

int qwjxl_probe(const uint8_t *data, size_t size)
{
    QwJxlContainer container;

    if (!data || size < 2u) return 0;
    if (data[0] == 0xffu && data[1] == 0x0au) return 1;
    if (qwjxl_unwrap_container(data, size, &container) == QWJXL_OK) {
        qwjxl_container_free(&container);
        return 1;
    }
    return 0;
}

QwJxlStatus qwjxl_inspect(const uint8_t *data, size_t size,
                          QwJxlInfo *out_info)
{
    QwJxlContainer container;
    QwJxlBitReader br;
    QwJxlSize image_size;
    QwJxlImageMetadata md;
    QwJxlFrameHeader fh;
    QwJxlStatus status;
    int decodable = 0;
    uint32_t group_dim;

    if (!out_info) return QWJXL_ERR_INVALID_ARGUMENT;
    memset(out_info, 0, sizeof(*out_info));
    if (!data) return QWJXL_ERR_INVALID_ARGUMENT;
    if (size == 0u) return QWJXL_ERR_MALFORMED;
    status = qwjxl_unwrap_container(data, size, &container);
    if (status != QWJXL_OK) return status;
    out_info->container = container.is_container;
    out_info->jxl_level = container.level;
    qwjxl_reader_init(&br, container.codestream.data, container.codestream.size);
    status = qwjxl_read_signature(&br);
    if (status != QWJXL_OK) goto done;
    status = qwjxl_read_size(&br, &image_size);
    if (status != QWJXL_OK) goto done;
    out_info->width = image_size.xsize;
    out_info->height = image_size.ysize;
    status = qwjxl_read_image_metadata(&br, &md);
    out_info->bits_per_sample = (uint32_t)md.bit_depth;
    out_info->extra_channels = md.extra_channels;
    out_info->has_alpha = md.has_alpha;
    out_info->floating_point = md.floating_point;
    out_info->xyb_encoded = md.xyb_encoded;
    out_info->orientation = (uint32_t)md.orientation;
    out_info->channels = md.color_space == 1
                             ? 1u
                             : ((md.color_space == 0 || md.xyb_encoded != 0)
                                    ? 3u
                                    : 0u);
    if (status == QWJXL_ERR_UNSUPPORTED) {
        out_info->decodable = 0;
        status = QWJXL_OK; /* headers parsed; feature outside the subset */
        goto done;
    }
    if (status != QWJXL_OK) goto done;
    status = qwjxl_read_frame_header(&br, &md, &fh);
    if (status == QWJXL_ERR_UNSUPPORTED) {
        out_info->modular = fh.modular;
        out_info->decodable = 0;
        status = QWJXL_OK;
        goto done;
    }
    if (status != QWJXL_OK) goto done;
    out_info->modular = fh.modular;
    if (fh.all_default == 0 && fh.modular != 0 && fh.frame_type == 0 &&
        fh.upsampling == 1 && fh.flags == 0u && fh.num_passes == 1 &&
        fh.have_crop == 0 && fh.blend_mode == 0 && fh.is_last != 0 &&
        fh.needs_filtering == 0 && fh.extensions == 0 &&
        fh.do_ycbcr == 0 && md.preview == 0 && md.animation == 0 &&
        md.orientation == 1 && md.floating_point == 0 &&
        md.xyb_encoded == 0 && md.extra_channels == 0u &&
        md.want_icc == 0 &&
        (md.color_space == 0 || md.color_space == 1) &&
        md.bit_depth >= 8 && md.bit_depth <= 16) {
        group_dim = QWJXL_GROUP_BASE_DIM << (unsigned)fh.group_size_shift;
        if (image_size.xsize <= group_dim && image_size.ysize <= group_dim &&
            image_size.xsize <= QWJXL_MAX_DECODE_DIMENSION &&
            image_size.ysize <= QWJXL_MAX_DECODE_DIMENSION) {
            int nch = md.color_space == 1 ? 1 : 3;
            uint64_t bytes = (uint64_t)image_size.xsize *
                             (uint64_t)image_size.ysize * (uint64_t)nch *
                             (md.bit_depth == 8 ? 1u : 2u);
            if (bytes <= (uint64_t)QWJXL_MAX_DECODE_OUTPUT_BYTES)
                decodable = 1;
        }
    }
    if (decodable != 0) {
        /* Confirm that the entropy bundle, MA tree, transforms and frame
         * payload are all inside the supported subset. This is a full
         * decode; inspect is intended for probing and acceptance checks, not
         * for the hot path of a decoder application. */
        QwJxlImage probe;

        memset(&probe, 0, sizeof(probe));
        if (qwjxl_decode(data, size, &probe) == QWJXL_OK) {
            qwjxl_image_free(&probe);
            decodable = 1;
        } else {
            decodable = 0;
        }
    }
    out_info->decodable = decodable;

done:
    qwjxl_container_free(&container);
    return status;
}
