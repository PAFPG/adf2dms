#ifndef ADF2DMS_HEAVY_BATCH_H
#define ADF2DMS_HEAVY_BATCH_H

#include <stdbool.h>
#include <stddef.h>

#include "buffer.h"

/* Maximum cylinders that can be collected into one batch (full disk = 80). */
#define HEAVY_BATCH_MAX 80u

/* Fixed batch size matching the original DMS threshold for non-RLE content:
 * 5 × 11264 = 56320 = 0xDC00.  Per-cylinder token counts from our LZ
 * tokenizer differ from the original DMS, so a simple token-count threshold
 * does not reproduce the original's batch boundaries.  A fixed count of 5
 * gives near-optimal results for most disk types (verified empirically). */
#define HEAVY_BATCH_SIZE 5u

typedef struct Adf2dmsHeavyState
{
    uint8_t window[8192];
    uint16_t window_index;
    uint16_t last_distance_code;
    uint8_t c_lengths[510];
    uint8_t p_lengths[15];
    uint32_t c_codes[510];
    uint32_t p_codes[15];
    uint16_t c_single_symbol;
    uint8_t p_single_symbol;
    uint8_t c_is_single_symbol;
    uint8_t p_is_single_symbol;
    uint8_t p_symbol_count;
    uint8_t tree_valid;
} Adf2dmsHeavyState;

void adf2dms_heavy_state_init(Adf2dmsHeavyState* state);

bool adf2dms_heavy1_compress_with_state(const uint8_t* input,
                                        size_t input_length,
                                        const Adf2dmsHeavyState* initial_state,
                                        bool include_tree,
                                        ByteBuffer* output,
                                        Adf2dmsHeavyState* final_state);

bool adf2dms_heavy1_compress(const uint8_t* input,
                             size_t input_length,
                             ByteBuffer* output);

bool adf2dms_heavy2_compress_with_state(const uint8_t* input,
                                        size_t input_length,
                                        const Adf2dmsHeavyState* initial_state,
                                        bool include_tree,
                                        ByteBuffer* output,
                                        Adf2dmsHeavyState* final_state);

bool adf2dms_heavy2_compress(const uint8_t* input,
                             size_t input_length,
                             ByteBuffer* output);

/* Batch-compress up to item_count cylinders with one shared Huffman tree.
 *
 * Phase 1: tokenise cylinders (accumulating combined c-frequencies) until the
 *          running character-token count reaches HEAVY_BATCH_THRESHOLD — the
 *          same criterion used by the original DMS encoder.  The number of
 *          cylinders actually processed is written to *actual_item_count_out.
 * Phase 2: build ONE Huffman tree from the combined frequencies.
 * Phase 3: encode every processed cylinder.
 *   - output_buffers[0]                 : tree header + encoded tokens
 *   - output_buffers[1..actual-1]       : encoded tokens only (reuse tree)
 *
 * Caller must pre-allocate output_buffers[item_count],
 * control_flags_out[item_count] and runtime_packed_lengths_out[item_count].
 * Each ByteBuffer is initialised by this function; on success the first
 * *actual_item_count_out entries are valid, on failure all are freed/zeroed.
 *
 * use_rle[i]  - set when inputs[i] is already RLE-compressed (sets flag bit 2).
 * runtime_packed_lengths_out[i] - set to input_lengths[i] (= the HEAVY
 * decoder's output size before any further RLE expansion the caller may
 * perform).
 */
bool adf2dms_heavy1_compress_batch(const uint8_t* const* inputs,
                                   const size_t* input_lengths,
                                   const bool* use_rle,
                                   size_t item_count,
                                   const Adf2dmsHeavyState* initial_state,
                                   ByteBuffer* output_buffers,
                                   uint8_t* control_flags_out,
                                   uint16_t* runtime_packed_lengths_out,
                                   Adf2dmsHeavyState* final_state,
                                   size_t* actual_item_count_out);

bool adf2dms_heavy2_compress_batch(const uint8_t* const* inputs,
                                   const size_t* input_lengths,
                                   const bool* use_rle,
                                   size_t item_count,
                                   const Adf2dmsHeavyState* initial_state,
                                   ByteBuffer* output_buffers,
                                   uint8_t* control_flags_out,
                                   uint16_t* runtime_packed_lengths_out,
                                   Adf2dmsHeavyState* final_state,
                                   size_t* actual_item_count_out);

#endif
