/* JPEG XL Modular layer: group header, MA tree, channel prediction and
 * reversible colour transforms.
 *
 * Migrated from the in-tree Quirewise JPEG XL decoder (jxl_modular.c). The
 * inverse predictor helpers gain an explicit supported-feature check so
 * streams outside the verified subset are rejected instead of decoded with
 * a different predictor/rounding convention.
 */
#include "jxl_internal.h"

#include <stdlib.h>
#include <string.h>

/* ---- field helpers ----------------------------------------------------- */

static QwJxlStatus jxl_read_transform(QwJxlBitReader *br, QwJxlTransform *t)
{
    static const int32_t id_kind[4] = { 0, 0, 0, 0 };
    static const uint32_t id_nbits[4] = { 0, 0, 0, 0 };
    static const uint32_t id_off[4] = { 0, 0, 0, 0 };
    static const uint32_t id_val[4] = { 0, 1, 2, 3 };
    static const int32_t begin_kind[4] = { 1, 1, 1, 1 };
    static const uint32_t begin_nbits[4] = { 3, 6, 10, 13 };
    static const uint32_t begin_off[4] = { 0, 8, 72, 1096 };
    static const uint32_t begin_val[4] = { 0, 0, 0, 0 };
    static const int32_t rct_kind[4] = { 0, 1, 1, 1 };
    static const uint32_t rct_nbits[4] = { 0, 2, 4, 6 };
    static const uint32_t rct_off[4] = { 0, 0, 2, 10 };
    static const uint32_t rct_val[4] = { 6, 0, 0, 0 };

    memset(t, 0, sizeof(*t));
    t->id = qwjxl_read_u32_dist(br, id_kind, id_nbits, id_off, id_val);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (t->id == 3u) return QWJXL_ERR_MALFORMED;
    if (t->id != 0u) {
        /* Palette and Squeeze transforms are outside the supported subset. */
        return QWJXL_ERR_UNSUPPORTED;
    }
    t->begin_c = qwjxl_read_u32_dist(br, begin_kind, begin_nbits, begin_off,
                                     begin_val);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (t->begin_c != 0u) return QWJXL_ERR_UNSUPPORTED;
    t->rct_type = qwjxl_read_u32_dist(br, rct_kind, rct_nbits, rct_off,
                                      rct_val);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (t->rct_type >= QWJXL_MAX_RCT_TYPE) return QWJXL_ERR_MALFORMED;
    /* 0 is the identity transform; 26 is the transform used by the known
     * independent fixture and verified against the reference pixels. */
    if (t->rct_type != 0u && t->rct_type != 26u)
        return QWJXL_ERR_UNSUPPORTED;
    return QWJXL_OK;
}

QwJxlStatus qwjxl_read_group_header(QwJxlBitReader *br,
                                    QwJxlGroupHeader *header)
{
    static const int32_t nt_kind[4] = { 0, 0, 1, 1 };
    static const uint32_t nt_nbits[4] = { 0, 0, 4, 8 };
    static const uint32_t nt_off[4] = { 0, 0, 2, 18 };
    static const uint32_t nt_val[4] = { 0, 1, 0, 0 };
    uint32_t i;
    QwJxlStatus status;

    if (!br || !header) return QWJXL_ERR_INVALID_ARGUMENT;
    memset(header, 0, sizeof(*header));
    header->use_global_tree = (int)qwjxl_read_bits(br, 1u);
    header->wp_all_default = (int)qwjxl_read_bits(br, 1u);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (header->use_global_tree != 1) return QWJXL_ERR_UNSUPPORTED;
    if (header->wp_all_default != 1) return QWJXL_ERR_UNSUPPORTED;
    header->num_transforms = qwjxl_read_u32_dist(br, nt_kind, nt_nbits,
                                                 nt_off, nt_val);
    if (br->error) return QWJXL_ERR_MALFORMED;
    if (header->num_transforms > QWJXL_MAX_TRANSFORMS)
        return QWJXL_ERR_MALFORMED;
    header->transforms = (QwJxlTransform *)calloc(
        header->num_transforms ? header->num_transforms : 1u,
        sizeof(QwJxlTransform));
    if (!header->transforms) return QWJXL_ERR_OUT_OF_MEMORY;
    for (i = 0; i < header->num_transforms; ++i) {
        status = jxl_read_transform(br, &header->transforms[i]);
        if (status != QWJXL_OK) {
            qwjxl_group_header_free(header);
            return status;
        }
    }
    return QWJXL_OK;
}

void qwjxl_group_header_free(QwJxlGroupHeader *header)
{
    if (!header) return;
    free(header->transforms);
    memset(header, 0, sizeof(*header));
}

/* ---- MA tree ----------------------------------------------------------- */

static int64_t jxl_unpack_signed(uint32_t value)
{
    return (value & 1u) ? -(int64_t)(value >> 1) - 1 : (int64_t)(value >> 1);
}

static int jxl_tree_push(QwJxlTree *tree, const QwJxlTreeNode *node)
{
    if (tree->count >= tree->capacity) {
        int cap = tree->capacity ? tree->capacity * 2 : 64;
        QwJxlTreeNode *next;

        if (cap > QWJXL_MAX_TREE_NODES) cap = QWJXL_MAX_TREE_NODES;
        if (tree->count >= cap) return 0;
        next = (QwJxlTreeNode *)realloc(
            tree->nodes, (size_t)cap * sizeof(QwJxlTreeNode));
        if (!next) return 0;
        tree->nodes = next;
        tree->capacity = cap;
    }
    tree->nodes[tree->count++] = *node;
    return 1;
}

QwJxlStatus qwjxl_decode_tree(QwJxlBitReader *br, const QwJxlCode *code,
                              QwJxlTree *tree)
{
    QwJxlAnsDecoder dec;
    int to_decode = 1;
    int leaf_id = 0;

    if (!br || !code || !tree) return QWJXL_ERR_INVALID_ARGUMENT;
    memset(tree, 0, sizeof(*tree));
    memset(&dec, 0, sizeof(dec));
    if (code->use_prefix_code == 0) qwjxl_ans_init(&dec, br);
    while (to_decode > 0) {
        QwJxlTreeNode node;
        uint32_t prop1;

        prop1 = qwjxl_symbol_value(br, &dec, code, 1);
        if (br->error) {
            qwjxl_tree_free(tree);
            return QWJXL_ERR_MALFORMED;
        }
        memset(&node, 0, sizeof(node));
        if (prop1 > 256u) {
            qwjxl_tree_free(tree);
            return QWJXL_ERR_UNSUPPORTED;
        }
        --to_decode;
        if (prop1 == 0u) {
            uint32_t predictor = qwjxl_symbol_value(br, &dec, code, 2);
            int64_t offset =
                jxl_unpack_signed(qwjxl_symbol_value(br, &dec, code, 3));
            uint32_t mul_log = qwjxl_symbol_value(br, &dec, code, 4);
            uint32_t mul_bits = qwjxl_symbol_value(br, &dec, code, 5);
            uint32_t multiplier;

            if (br->error) {
                qwjxl_tree_free(tree);
                return QWJXL_ERR_MALFORMED;
            }
            if (predictor >= 14u || mul_log >= 31u) {
                qwjxl_tree_free(tree);
                return QWJXL_ERR_MALFORMED;
            }
            if (mul_bits >= (1u << (31u - mul_log)) - 1u) {
                qwjxl_tree_free(tree);
                return QWJXL_ERR_MALFORMED;
            }
            multiplier = (mul_bits + 1u) << mul_log;
            node.property = -1;
            node.predictor = (int)predictor;
            node.offset = offset;
            node.multiplier = multiplier;
            node.lchild = leaf_id;
            ++leaf_id;
            if (leaf_id > QWJXL_MAX_TREE_NODES ||
                !jxl_tree_push(tree, &node)) {
                qwjxl_tree_free(tree);
                return QWJXL_ERR_OUT_OF_MEMORY;
            }
            continue;
        }
        node.property = (int)prop1 - 1;
        node.splitval =
            jxl_unpack_signed(qwjxl_symbol_value(br, &dec, code, 0));
        if (br->error) {
            qwjxl_tree_free(tree);
            return QWJXL_ERR_MALFORMED;
        }
        node.lchild = tree->count + to_decode + 1;
        node.rchild = tree->count + to_decode + 2;
        node.multiplier = 1u;
        if (tree->count >= QWJXL_MAX_TREE_NODES ||
            !jxl_tree_push(tree, &node)) {
            qwjxl_tree_free(tree);
            return QWJXL_ERR_OUT_OF_MEMORY;
        }
        to_decode += 2;
        if (tree->count > QWJXL_MAX_TREE_NODES) {
            qwjxl_tree_free(tree);
            return QWJXL_ERR_MALFORMED;
        }
    }
    if (code->use_prefix_code == 0 &&
        dec.state != (QWJXL_ANS_SIGNATURE << 16)) {
        qwjxl_tree_free(tree);
        return QWJXL_ERR_MALFORMED;
    }
    return br->error ? QWJXL_ERR_MALFORMED : QWJXL_OK;
}

static int jxl_property_supported(int property)
{
    switch (property) {
    case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7:
    case 9: case 10: case 11: case 12: case 13: case 14:
        return 1;
    default:
        return 0;
    }
}

static int jxl_predictor_supported(int predictor)
{
    switch (predictor) {
    case 0: case 1: case 2: case 4: case 5: case 7: case 8: case 9:
        return 1;
    default:
        return 0;
    }
}

QwJxlStatus qwjxl_validate_tree(const QwJxlTree *tree)
{
    int i;
    int leaves = 0;
    int expected_leaves;

    if (!tree || tree->count <= 0) return QWJXL_ERR_MALFORMED;
    if (tree->count > QWJXL_MAX_TREE_NODES) return QWJXL_ERR_MALFORMED;
    if ((tree->count & 1) == 0) return QWJXL_ERR_MALFORMED;
    expected_leaves = (tree->count + 1) / 2;
    for (i = 0; i < tree->count; ++i) {
        const QwJxlTreeNode *node = &tree->nodes[i];

        if (node->property < 0) {
            if (!jxl_predictor_supported(node->predictor))
                return QWJXL_ERR_UNSUPPORTED;
            if (node->lchild < 0 || node->lchild >= expected_leaves)
                return QWJXL_ERR_MALFORMED;
            ++leaves;
        } else {
            if (!jxl_property_supported(node->property))
                return QWJXL_ERR_UNSUPPORTED;
            if (node->lchild <= i || node->lchild >= tree->count ||
                node->rchild <= i || node->rchild >= tree->count)
                return QWJXL_ERR_MALFORMED;
        }
    }
    if (leaves != expected_leaves) return QWJXL_ERR_MALFORMED;
    return QWJXL_OK;
}

void qwjxl_tree_free(QwJxlTree *tree)
{
    if (!tree) return;
    free(tree->nodes);
    memset(tree, 0, sizeof(*tree));
}

/* ---- pixel prediction -------------------------------------------------- */

static int32_t jxl_clamped_gradient(int32_t n, int32_t w, int32_t l)
{
    int32_t m = n < w ? n : w;
    int32_t big = n > w ? n : w;
    int32_t grad = (int32_t)((uint32_t)n + (uint32_t)w - (uint32_t)l);
    int32_t grad_clamp_m = (l < m) ? big : grad;

    return (l > big) ? m : grad_clamp_m;
}

int qwjxl_predict_value(int predictor, int32_t left, int32_t top,
                        int32_t toptop, int32_t topleft, int32_t topright,
                        int32_t leftleft)
{
    (void)toptop;
    switch (predictor) {
    case 0:
        return 0;
    case 1:
        return left;
    case 2:
        return top;
    case 4: {
        int64_t p = (int64_t)left + top - topleft;
        int64_t pa = p - left;
        int64_t pb = p - top;

        if (pa < 0) pa = -pa;
        if (pb < 0) pb = -pb;
        return pa < pb ? left : top;
    }
    case 5:
        return jxl_clamped_gradient(top, left, topleft);
    case 7:
        return topright;
    case 8:
        return topleft;
    case 9:
        return leftleft;
    default:
        return 0;
    }
}

int qwjxl_decode_channel(QwJxlBitReader *br, QwJxlAnsDecoder *ans,
                         const QwJxlCode *code, const QwJxlTree *tree,
                         int channel, int width, int height, int32_t *pixels)
{
    int32_t props[16];
    int x, y;

    if (!br || !ans || !code || !tree || !pixels || width <= 0 || height <= 0)
        return 0;
    memset(props, 0, sizeof(props));
    props[0] = channel;
    props[1] = 0;
    for (y = 0; y < height; ++y) {
        props[2] = y;
        props[9] = 0;
        for (x = 0; x < width; ++x) {
            int idx = y * width + x;
            int32_t left, top, topleft, topright, leftleft, toptop;
            int node;

            left = x > 0 ? pixels[idx - 1]
                         : (y > 0 ? pixels[idx - width] : 0);
            top = y > 0 ? pixels[idx - width] : left;
            topleft = (x > 0 && y > 0) ? pixels[idx - width - 1] : left;
            topright = (x + 1 < width && y > 0)
                           ? pixels[idx - width + 1]
                           : top;
            leftleft = x > 1 ? pixels[idx - 2] : left;
            toptop = y > 1 ? pixels[idx - 2 * width] : top;
            props[3] = x;
            props[4] = top > 0 ? top : -top;
            props[5] = left > 0 ? left : -left;
            props[6] = top;
            props[7] = left;
            props[8] = 0;
            props[9] = left + top - topleft;
            props[10] = left - topleft;
            props[11] = topleft - top;
            props[12] = top - topright;
            props[13] = top - toptop;
            props[14] = left - leftleft;
            node = 0;
            while (node >= 0 && node < tree->count) {
                const QwJxlTreeNode *n = &tree->nodes[node];
                int property;

                if (n->property < 0) break;
                property = n->property;
                if (property < 0 || property >= (int)(sizeof(props) /
                                                      sizeof(props[0])))
                    return 0;
                node = (props[property] > n->splitval) ? n->lchild
                                                       : n->rchild;
            }
            if (node < 0 || node >= tree->count) return 0;
            {
                const QwJxlTreeNode *leaf = &tree->nodes[node];
                int ctx;
                uint32_t v;
                int64_t val;
                int32_t guess;

                if (leaf->property >= 0) return 0;
                ctx = leaf->lchild;
                v = qwjxl_symbol_value(br, ans, code, ctx);
                if (br->error) return 0;
                val = (v & 1u) ? -(int64_t)(v >> 1) - 1 : (int64_t)(v >> 1);
                guess = qwjxl_predict_value(leaf->predictor, left, top,
                                            toptop, topleft, topright,
                                            leftleft);
                pixels[idx] =
                    (int32_t)(val * (int64_t)leaf->multiplier + leaf->offset +
                              guess);
            }
        }
    }
    return !br->error;
}

int qwjxl_inverse_rct(int32_t *channels[4], int num_channels, int width,
                      int height, unsigned rct_type)
{
    int i, j;
    int permutation, custom, second, third;
    int32_t *out0, *out1, *out2;

    if (num_channels < 3 || !channels[0] || !channels[1] || !channels[2])
        return 0;
    if (rct_type == 0u) return 1;
    permutation = (int)(rct_type / 7u);
    custom = (int)(rct_type % 7u);
    if (permutation >= 6) return 0;
    if (custom == 0) {
        int p0 = permutation % 3;
        int p1 = (permutation + 1 + permutation / 3) % 3;
        int p2 = (permutation + 2 - permutation / 3) % 3;
        int32_t *src[3];

        src[0] = channels[0];
        src[1] = channels[1];
        src[2] = channels[2];
        channels[p0] = src[0];
        channels[p1] = src[1];
        channels[p2] = src[2];
        return 1;
    }
    out0 = channels[permutation % 3];
    out1 = channels[(permutation + 1 + permutation / 3) % 3];
    out2 = channels[(permutation + 2 - permutation / 3) % 3];
    second = custom >> 1;
    third = custom & 1;
    {
        int32_t *in0 = channels[0];
        int32_t *in1 = channels[1];
        int32_t *in2 = channels[2];
        int32_t *tmp = (int32_t *)malloc((size_t)width * sizeof(int32_t));

        if (!tmp) return 0;
        for (j = 0; j < height; ++j) {
            const int32_t *r0 = in0 + (size_t)j * (size_t)width;
            const int32_t *r1 = in1 + (size_t)j * (size_t)width;
            const int32_t *r2 = in2 + (size_t)j * (size_t)width;
            int32_t *o0 = out0 + (size_t)j * (size_t)width;
            int32_t *o1 = out1 + (size_t)j * (size_t)width;
            int32_t *o2 = out2 + (size_t)j * (size_t)width;

            for (i = 0; i < width; ++i) {
                int32_t first = r0[i];
                int32_t sec = r1[i];
                int32_t thir = r2[i];

                if (third != 0) thir += first;
                if (second == 1)
                    sec += first;
                else if (second == 2)
                    sec += (int32_t)(((int64_t)first + thir) >> 1);
                tmp[i] = first;
                o1[i] = sec;
                o2[i] = thir;
            }
            memcpy(o0, tmp, (size_t)width * sizeof(int32_t));
        }
        free(tmp);
    }
    return 1;
}
