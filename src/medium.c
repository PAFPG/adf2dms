#include "medium.h"

#include <stdlib.h>
#include <string.h>

#include "bit_writer.h"
#include "lz_position.h"
#include "lz_search.h"

enum
{
    MEDIUM_INITIAL_INDEX = 0x3FBE,
    MEDIUM_WINDOW_SIZE = 16384,
    MEDIUM_WINDOW_MASK = 0x3FFF,
    MEDIUM_MIN_MATCH = 3,
    MEDIUM_MAX_MATCH = 66,
    MEDIUM_LENGTH_COUNT = MEDIUM_MAX_MATCH - MEDIUM_MIN_MATCH + 1,
    MEDIUM_HASH_SIZE = 65536,
    MEDIUM_MAX_CHAIN = 128
};

static uint32_t* medium_code_table;
static const Adf2dmsLzSearchConfig medium_search_config
    = {MEDIUM_WINDOW_SIZE, MEDIUM_WINDOW_MASK, MEDIUM_MIN_MATCH,
       MEDIUM_MAX_MATCH,   MEDIUM_HASH_SIZE,   MEDIUM_MAX_CHAIN};

static size_t medium_code_index(size_t match_length, uint16_t distance_code) {
    return (match_length - MEDIUM_MIN_MATCH) * MEDIUM_WINDOW_SIZE
           + (size_t)distance_code;
}

static bool medium_init_code_table(void) {
    size_t entry_count;
    uint16_t c0;

    if (medium_code_table != NULL) {
        return true;
    }

    entry_count = (size_t)MEDIUM_LENGTH_COUNT * MEDIUM_WINDOW_SIZE;
    (void)entry_count;
    return adf2dms_build_position_code_table(
        &medium_code_table, MEDIUM_MIN_MATCH, MEDIUM_MAX_MATCH);
}

void adf2dms_medium_state_init(Adf2dmsMediumState* state) {
    memset(state->window, 0, sizeof(state->window));
    state->window_index = MEDIUM_INITIAL_INDEX;
}

void adf2dms_medium_cleanup(void) {
    if (medium_code_table != NULL) {
        free(medium_code_table);
    }
    medium_code_table = NULL;
}

bool adf2dms_medium_compress_with_state(const uint8_t* input,
                                        size_t input_length,
                                        const Adf2dmsMediumState* initial_state,
                                        ByteBuffer* output,
                                        Adf2dmsMediumState* final_state) {
    Adf2dmsBitWriter writer;
    Adf2dmsMediumState state;
    bool ended_on_byte_boundary;
    int32_t* head;
    int32_t* prev;
    Adf2dmsLzHistory history;
    size_t next_insert_position;
    size_t offset;
    size_t current_absolute_position;

    if (!medium_init_code_table()) {
        return false;
    }

    head = (int32_t*)malloc(sizeof(int32_t) * MEDIUM_HASH_SIZE);
    prev = (int32_t*)malloc(sizeof(int32_t) * MEDIUM_WINDOW_SIZE);
    if (head == NULL || prev == NULL) {
        free(head);
        free(prev);
        return false;
    }

    memset(head, 0xFF, sizeof(int32_t) * MEDIUM_HASH_SIZE);
    memset(prev, 0xFF, sizeof(int32_t) * MEDIUM_WINDOW_SIZE);

    adf2dms_bit_writer_init(&writer, output);
    state = *initial_state;
    history.window = initial_state->window;
    history.window_index = initial_state->window_index;
    offset = 0u;
    current_absolute_position = MEDIUM_WINDOW_SIZE;
    next_insert_position = 0u;

    while (next_insert_position + 2u < current_absolute_position) {
        adf2dms_lz_insert_position(input, MEDIUM_WINDOW_SIZE, &history,
                                   next_insert_position, &medium_search_config,
                                   head, prev);
        next_insert_position += 1u;
    }

    while (offset < input_length) {
        size_t best_length;
        uint16_t best_distance_code;

        while (next_insert_position + 2u < current_absolute_position) {
            adf2dms_lz_insert_position(input, MEDIUM_WINDOW_SIZE, &history,
                                       next_insert_position,
                                       &medium_search_config, head, prev);
            next_insert_position += 1u;
        }

        adf2dms_lz_find_best_match(input, input_length, &history, offset,
                                   &medium_search_config, head, prev,
                                   &best_length, &best_distance_code);
        if (best_length >= MEDIUM_MIN_MATCH) {
            uint32_t encoded_match;
            uint8_t match_bit_count;

            encoded_match = medium_code_table[medium_code_index(
                best_length, best_distance_code)];
            match_bit_count = (uint8_t)(encoded_match >> 24u);
            if (match_bit_count == 0u
                || !adf2dms_bit_writer_append_bits(&writer, 0u, 1u)
                || !adf2dms_bit_writer_append_bits(
                    &writer, encoded_match & 0x00FFFFFFu, match_bit_count)) {
                free(head);
                free(prev);
                return false;
            }

            for (size_t index = 0u; index < best_length; ++index) {
                state.window[(initial_state->window_index
                              + current_absolute_position)
                             & MEDIUM_WINDOW_MASK] = input[offset + index];
                current_absolute_position += 1u;
            }

            offset += best_length;
            continue;
        }

        if (!adf2dms_bit_writer_append_bits(&writer, 1u, 1u)
            || !adf2dms_bit_writer_append_bits(&writer, input[offset], 8u)) {
            free(head);
            free(prev);
            return false;
        }

        state.window[(initial_state->window_index + current_absolute_position)
                     & MEDIUM_WINDOW_MASK] = input[offset];
        current_absolute_position += 1u;
        offset += 1u;
    }

    if (!adf2dms_bit_writer_finish(&writer, true)) {
        free(head);
        free(prev);
        return false;
    }

    state.window_index = (uint16_t)((initial_state->window_index
                                     + current_absolute_position + 66u)
                                    & MEDIUM_WINDOW_MASK);
    *final_state = state;

    free(head);
    free(prev);
    return true;
}

bool adf2dms_medium_compress(const uint8_t* input,
                             size_t input_length,
                             ByteBuffer* output) {
    Adf2dmsMediumState initial_state;
    Adf2dmsMediumState final_state;

    adf2dms_medium_state_init(&initial_state);
    return adf2dms_medium_compress_with_state(
        input, input_length, &initial_state, output, &final_state);
}