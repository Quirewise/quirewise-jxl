#ifndef QUIREWISE_JXL_INTERNAL_H
#define QUIREWISE_JXL_INTERNAL_H

#include "quirewise/jxl/jxl.h"

#include <stddef.h>
#include <stdint.h>

/* Entropy-coding constants from ISO/IEC 18181-1 Annex C. */
#define QWJXL_ANS_LOG_TAB 12u
#define QWJXL_ANS_TAB_SIZE (1u << QWJXL_ANS_LOG_TAB)
#define QWJXL_ANS_SIGNATURE 0x13u

/* Decoder safety bounds. */
#define QWJXL_MAX_TREE_NODES 4096
#define QWJXL_MAX_HISTOGRAMS 256
#define QWJXL_MAX_CONTEXTS 1024
#define QWJXL_HIST_MAX_ALPHABET 256
#define QWJXL_HUFF_MAX_ALPHABET 256
#define QWJXL_HUFF_MAX_BITS 8
#define QWJXL_MAX_TRANSFORMS 64
#define QWJXL_MAX_GROUP_SHIFT 3
#define QWJXL_GROUP_BASE_DIM 128
#define QWJXL_MAX_TRANSFORM_TYPES 64
#define QWJXL_MAX_RCT_TYPE 42

/*
 * Bit reader. Bits are consumed least-significant-first within each byte,
 * matching the JPEG XL codestream convention.
 */
typedef struct QwJxlBitReader {
    const uint8_t *data;
    size_t size;
    size_t byte_pos;
    uint64_t buf;
    unsigned bits;
    int error;
} QwJxlBitReader;

void qwjxl_reader_init(QwJxlBitReader *br, const uint8_t *data, size_t size);
uint64_t qwjxl_read_bits64(QwJxlBitReader *br, unsigned n);
uint32_t qwjxl_read_bits(QwJxlBitReader *br, unsigned n);
uint32_t qwjxl_peek_bits(QwJxlBitReader *br, unsigned n);
size_t qwjxl_bits_read(const QwJxlBitReader *br);
void qwjxl_align_byte(QwJxlBitReader *br);
int qwjxl_skip_bits(QwJxlBitReader *br, uint64_t count);
uint32_t qwjxl_read_u32_dist(QwJxlBitReader *br, const int32_t kind[4],
                             const uint32_t nbits[4], const uint32_t off[4],
                             const uint32_t value[4]);
uint64_t qwjxl_read_u64(QwJxlBitReader *br);
int qwjxl_enum_u32(QwJxlBitReader *br);

/* Bit writer used by the encoder. */
typedef struct QwJxlBitWriter {
    uint8_t *data;
    size_t capacity;
    size_t nbits;
    int error;
} QwJxlBitWriter;

void qwjxl_bw_init(QwJxlBitWriter *bw);
void qwjxl_bw_free(QwJxlBitWriter *bw);
int qwjxl_bw_write(QwJxlBitWriter *bw, uint64_t value, unsigned nbits);
int qwjxl_bw_align(QwJxlBitWriter *bw);
size_t qwjxl_bw_bytes(const QwJxlBitWriter *bw);
int qwjxl_bw_u32_dist(QwJxlBitWriter *bw, uint32_t value,
                      const uint32_t nbits[4], const uint32_t off[4]);
int qwjxl_bw_u64(QwJxlBitWriter *bw, uint64_t value);
int qwjxl_bw_enum(QwJxlBitWriter *bw, uint32_t value);

/* Header structures. */
typedef struct QwJxlSize {
    uint32_t xsize;
    uint32_t ysize;
    int small;
    int ratio;
} QwJxlSize;

typedef struct QwJxlImageMetadata {
    int all_default;
    int extra_fields;
    int orientation;
    int have_intrinsic_size;
    int preview;
    int animation;
    int bit_depth;
    int floating_point;
    int exponent_bits;
    int modular_16bit_sufficient;
    uint32_t extra_channels;
    int has_alpha;
    int xyb_encoded;
    int color_space; /* 0 RGB, 1 greyscale, 2 XYB, 3 unknown, -1 unparsed */
    int want_icc;
    int colour_all_default;
    int tone_mapping_all_default;
    int extensions;
} QwJxlImageMetadata;

typedef struct QwJxlFrameHeader {
    int all_default;
    int frame_type;
    int modular;
    uint64_t flags;
    int do_ycbcr;
    int upsampling;
    int group_size_shift;
    int num_passes;
    int have_crop;
    int blend_mode;
    int is_last;
    int gab;
    int epf_iters;
    int needs_filtering;
    int extensions;
} QwJxlFrameHeader;

/* Container unwrap result. */
typedef struct QwJxlSpan {
    const uint8_t *data;
    size_t size;
} QwJxlSpan;

typedef struct QwJxlContainer {
    int is_container;
    int level;
    QwJxlSpan codestream;
    uint8_t *owned;
} QwJxlContainer;

QwJxlStatus qwjxl_unwrap_container(const uint8_t *data, size_t size,
                                   QwJxlContainer *out);
void qwjxl_container_free(QwJxlContainer *container);

QwJxlStatus qwjxl_read_signature(QwJxlBitReader *br);
QwJxlStatus qwjxl_read_size(QwJxlBitReader *br, QwJxlSize *size);
QwJxlStatus qwjxl_read_image_metadata(QwJxlBitReader *br,
                                      QwJxlImageMetadata *md);
QwJxlStatus qwjxl_read_frame_header(QwJxlBitReader *br,
                                    const QwJxlImageMetadata *md,
                                    QwJxlFrameHeader *fh);

int qwjxl_write_signature(QwJxlBitWriter *bw);
int qwjxl_write_size(QwJxlBitWriter *bw, uint32_t width, uint32_t height);
int qwjxl_write_image_metadata(QwJxlBitWriter *bw, int gray,
                               uint32_t bits_per_sample);
int qwjxl_write_frame_header(QwJxlBitWriter *bw, uint32_t width,
                             uint32_t height);

/* rANS alias table and decoder. */
typedef struct QwJxlAliasEntry {
    uint8_t cutoff;
    uint8_t right_value;
    uint16_t freq0;
    uint16_t offsets1;
    uint16_t freq1;
} QwJxlAliasEntry;

typedef struct QwJxlAnsTable {
    QwJxlAliasEntry *entries;
    int log_alpha_size;
    int log_entry_size;
    int entry_size;
    int entry_mask;
    int alphabet;
    int built;
} QwJxlAnsTable;

int qwjxl_ans_build(QwJxlAnsTable *table, const int32_t *distribution,
                    int alphabet, int log_alpha_size);
void qwjxl_ans_free(QwJxlAnsTable *table);

/* Builds the inverse slot map used by the encoder (offset-major order). */
int qwjxl_ans_build_inverse(const int32_t *counts, int alphabet,
                            int log_alpha_size,
                            uint16_t slots[QWJXL_ANS_TAB_SIZE]);

typedef struct QwJxlAnsDecoder {
    uint32_t state;
    int ready;
} QwJxlAnsDecoder;

void qwjxl_ans_init(QwJxlAnsDecoder *decoder, QwJxlBitReader *br);
uint32_t qwjxl_ans_read(QwJxlAnsDecoder *decoder, const QwJxlAnsTable *table,
                        QwJxlBitReader *br);
uint32_t qwjxl_hybrid_uint(QwJxlBitReader *br, uint32_t token,
                           unsigned split_exponent, unsigned msb_in_token,
                           unsigned lsb_in_token);

/* Histograms. */
typedef struct QwJxlHistogram {
    int32_t counts[QWJXL_HIST_MAX_ALPHABET];
    int length;
} QwJxlHistogram;

int qwjxl_varlen_uint8(QwJxlBitReader *br);
int qwjxl_varlen_uint16(QwJxlBitReader *br);
int qwjxl_bw_varlen_uint8(QwJxlBitWriter *bw, uint32_t value);
uint32_t qwjxl_popcount_precision(uint32_t logcount, uint32_t shift);
void qwjxl_flat_histogram(int length, int total_count, QwJxlHistogram *out);
QwJxlStatus qwjxl_read_histogram(QwJxlBitReader *br, int precision_bits,
                                 QwJxlHistogram *out);
int qwjxl_write_histogram(QwJxlBitWriter *bw, const int32_t *counts,
                          int length);

/* Multi-context entropy bundle. */
typedef struct QwJxlHuffEntry {
    uint8_t bits;
    uint8_t symbol;
} QwJxlHuffEntry;

typedef struct QwJxlHuffman {
    QwJxlHuffEntry table[1 << QWJXL_HUFF_MAX_BITS];
    int alphabet;
    int max_bits;
} QwJxlHuffman;

int qwjxl_huff_read(QwJxlBitReader *br, int alphabet_size, QwJxlHuffman *h);
uint32_t qwjxl_huff_symbol(QwJxlBitReader *br, const QwJxlHuffman *h);

typedef struct QwJxlHybridUint {
    unsigned split_exponent;
    unsigned msb_in_token;
    unsigned lsb_in_token;
} QwJxlHybridUint;

typedef struct QwJxlHistEntry {
    QwJxlHistogram hist;
    QwJxlAnsTable table;
    QwJxlHybridUint uint_cfg;
    int degenerate_symbol;
} QwJxlHistEntry;

typedef struct QwJxlCode {
    QwJxlHistEntry *histograms;
    QwJxlHuffman *huffman;
    uint8_t *context_map;
    int num_histograms;
    int num_contexts;
    int log_alpha_size;
    int use_prefix_code;
    int lz77_enabled;
    uint32_t lz77_min_symbol;
    uint32_t lz77_min_length;
    QwJxlHybridUint lz77_uint_cfg;
} QwJxlCode;

QwJxlStatus qwjxl_decode_code(QwJxlBitReader *br, int num_contexts,
                              QwJxlCode *code);
void qwjxl_code_free(QwJxlCode *code);
uint32_t qwjxl_symbol_value(QwJxlBitReader *br, QwJxlAnsDecoder *decoder,
                            const QwJxlCode *code, int context);

/* Modular layer. */
typedef struct QwJxlTransform {
    uint32_t id;
    uint32_t begin_c;
    uint32_t rct_type;
} QwJxlTransform;

typedef struct QwJxlGroupHeader {
    int use_global_tree;
    int wp_all_default;
    uint32_t num_transforms;
    QwJxlTransform *transforms;
} QwJxlGroupHeader;

QwJxlStatus qwjxl_read_group_header(QwJxlBitReader *br,
                                    QwJxlGroupHeader *header);
void qwjxl_group_header_free(QwJxlGroupHeader *header);

typedef struct QwJxlTreeNode {
    int property; /* -1 for leaf */
    int64_t splitval;
    int lchild;
    int rchild;
    int predictor;
    int64_t offset;
    uint32_t multiplier;
} QwJxlTreeNode;

typedef struct QwJxlTree {
    QwJxlTreeNode *nodes;
    int count;
    int capacity;
} QwJxlTree;

QwJxlStatus qwjxl_decode_tree(QwJxlBitReader *br, const QwJxlCode *code,
                              QwJxlTree *tree);
QwJxlStatus qwjxl_validate_tree(const QwJxlTree *tree);
void qwjxl_tree_free(QwJxlTree *tree);

int qwjxl_decode_channel(QwJxlBitReader *br, QwJxlAnsDecoder *ans,
                         const QwJxlCode *code, const QwJxlTree *tree,
                         int channel, int width, int height,
                         int32_t *pixels);
int qwjxl_inverse_rct(int32_t *channels[4], int num_channels, int width,
                      int height, unsigned rct_type);

/* Encoder helpers shared between the modular encoder and the public entry. */
int qwjxl_predict_value(int predictor, int32_t left, int32_t top,
                        int32_t toptop, int32_t topleft, int32_t topright,
                        int32_t leftleft);

#endif /* QUIREWISE_JXL_INTERNAL_H */
