#include "deep.h"

#include <stdlib.h>
#include <string.h>

#include "bit_writer.h"
#include "lz_position.h"
#include "lz_search.h"

enum
{
    DEEP_INITIAL_INDEX = 0x3FC4,
    DEEP_WINDOW_SIZE = 16384,
    DEEP_WINDOW_MASK = 0x3FFF,
    DEEP_MIN_MATCH = 3,
    DEEP_MAX_MATCH = 60,
    DEEP_LENGTH_COUNT = DEEP_MAX_MATCH - DEEP_MIN_MATCH + 1,
    DEEP_HASH_SIZE = 65536,
    DEEP_MAX_CHAIN = 128,
    DEEP_THRESHOLD = 2,
    DEEP_R = ADF2DMS_DEEP_T - 1,
    DEEP_MAX_FREQ = 0x8000
};

static uint32_t* deep_position_code_table;
static const Adf2dmsLzSearchConfig deep_search_config
    = {DEEP_WINDOW_SIZE, DEEP_WINDOW_MASK, DEEP_MIN_MATCH,
       DEEP_MAX_MATCH,   DEEP_HASH_SIZE,   DEEP_MAX_CHAIN};

static bool deep_init_position_code_table(void) {
    if (deep_position_code_table != NULL) {
        return true;
    }

    return adf2dms_build_deep_position_code_table(&deep_position_code_table);
}

void adf2dms_deep_cleanup(void) {
    if (deep_position_code_table != NULL) {
        free(deep_position_code_table);
    }
    deep_position_code_table = NULL;
}

static void deep_tree_init(Adf2dmsDeepState* state) {
    uint16_t i;
    uint16_t j;

    for (i = 0u; i < ADF2DMS_DEEP_N_CHAR; ++i) {
        state->freq[i] = 1u;
        state->son[i] = (uint16_t)(i + ADF2DMS_DEEP_T);
        state->prnt[i + ADF2DMS_DEEP_T] = i;
    }

    i = 0u;
    j = ADF2DMS_DEEP_N_CHAR;
    while (j <= DEEP_R) {
        state->freq[j] = (uint16_t)(state->freq[i] + state->freq[i + 1u]);
        state->son[j] = i;
        state->prnt[i] = j;
        state->prnt[i + 1u] = j;
        i = (uint16_t)(i + 2u);
        j = (uint16_t)(j + 1u);
    }

    state->freq[ADF2DMS_DEEP_T] = 0xFFFFu;
    state->prnt[DEEP_R] = 0u;
}

static void deep_reconst(Adf2dmsDeepState* state) {
    uint16_t i;
    uint16_t j;
    uint16_t k;
    uint16_t f;
    uint16_t l;

    j = 0u;
    for (i = 0u; i < ADF2DMS_DEEP_T; ++i) {
        if (state->son[i] >= ADF2DMS_DEEP_T) {
            state->freq[j] = (uint16_t)((state->freq[i] + 1u) / 2u);
            state->son[j] = state->son[i];
            j = (uint16_t)(j + 1u);
        }
    }

    for (i = 0u, j = ADF2DMS_DEEP_N_CHAR; j < ADF2DMS_DEEP_T;
         i = (uint16_t)(i + 2u), j = (uint16_t)(j + 1u)) {
        k = (uint16_t)(i + 1u);
        f = state->freq[j] = (uint16_t)(state->freq[i] + state->freq[k]);
        for (k = (uint16_t)(j - 1u); f < state->freq[k]; --k) {
        }
        k = (uint16_t)(k + 1u);
        l = (uint16_t)((j - k) * 2u);
        memmove(&state->freq[k + 1u], &state->freq[k], (size_t)l);
        state->freq[k] = f;
        memmove(&state->son[k + 1u], &state->son[k], (size_t)l);
        state->son[k] = i;
    }

    for (i = 0u; i < ADF2DMS_DEEP_T; ++i) {
        k = state->son[i];
        if (k >= ADF2DMS_DEEP_T) {
            state->prnt[k] = i;
        } else {
            state->prnt[k] = i;
            state->prnt[k + 1u] = i;
        }
    }
}

static void deep_update(Adf2dmsDeepState* state, uint16_t symbol) {
    uint16_t c;

    if (state->freq[DEEP_R] == DEEP_MAX_FREQ) {
        deep_reconst(state);
    }

    c = state->prnt[symbol + ADF2DMS_DEEP_T];
    do {
        uint16_t k;
        uint16_t l;

        k = (uint16_t)(++state->freq[c]);
        l = (uint16_t)(c + 1u);
        if (k > state->freq[l]) {
            uint16_t i;
            uint16_t j;

            while (k > state->freq[++l]) {
            }
            l = (uint16_t)(l - 1u);
            state->freq[c] = state->freq[l];
            state->freq[l] = k;

            i = state->son[c];
            state->prnt[i] = l;
            if (i < ADF2DMS_DEEP_T) {
                state->prnt[i + 1u] = l;
            }

            j = state->son[l];
            state->son[l] = i;

            state->prnt[j] = c;
            if (j < ADF2DMS_DEEP_T) {
                state->prnt[j + 1u] = c;
            }
            state->son[c] = j;

            c = l;
        }

        c = state->prnt[c];
    } while (c != 0u);
}

static bool deep_find_symbol_path(const Adf2dmsDeepState* state,
                                  uint16_t branch_base,
                                  uint16_t target_leaf,
                                  uint8_t* path_bits,
                                  uint8_t depth,
                                  uint8_t* path_length) {
    uint8_t bit;

    for (bit = 0u; bit < 2u; ++bit) {
        uint16_t child;

        child = state->son[branch_base + bit];
        path_bits[depth] = bit;
        if (child >= ADF2DMS_DEEP_T) {
            if (child == target_leaf) {
                *path_length = (uint8_t)(depth + 1u);
                return true;
            }
            continue;
        }

        if (deep_find_symbol_path(state, child, target_leaf, path_bits,
                                  (uint8_t)(depth + 1u), path_length)) {
            return true;
        }
    }

    return false;
}

static bool deep_write_symbol(Adf2dmsBitWriter* writer,
                              Adf2dmsDeepState* state,
                              uint16_t symbol) {
    uint8_t path_bits[ADF2DMS_DEEP_T];
    uint8_t bit_count;

    if (!deep_find_symbol_path(state, state->son[DEEP_R],
                               (uint16_t)(symbol + ADF2DMS_DEEP_T), path_bits,
                               0u, &bit_count)) {
        return false;
    }

    for (uint8_t index = 0u; index < bit_count; ++index) {
        if (!adf2dms_bit_writer_append_bits(writer, path_bits[index], 1u)) {
            return false;
        }
    }

    deep_update(state, symbol);
    return true;
}

void adf2dms_deep_state_init(Adf2dmsDeepState* state) {
    memset(state->window, 0, sizeof(state->window));
    state->window_index = DEEP_INITIAL_INDEX;
    deep_tree_init(state);
}

bool adf2dms_deep_compress_with_state(const uint8_t* input,
                                      size_t input_length,
                                      const Adf2dmsDeepState* initial_state,
                                      ByteBuffer* output,
                                      Adf2dmsDeepState* final_state) {
    Adf2dmsDeepState state;
    Adf2dmsBitWriter writer;
    Adf2dmsLzHistory history;
    int32_t* head;
    int32_t* prev;
    size_t offset;
    size_t current_absolute_position;
    size_t next_insert_position;

    if (!deep_init_position_code_table()) {
        return false;
    }

    head = (int32_t*)malloc(sizeof(int32_t) * DEEP_HASH_SIZE);
    prev = (int32_t*)malloc(sizeof(int32_t) * DEEP_WINDOW_SIZE);
    if (head == NULL || prev == NULL) {
        free(head);
        free(prev);
        return false;
    }

    memset(head, 0xFF, sizeof(int32_t) * DEEP_HASH_SIZE);
    memset(prev, 0xFF, sizeof(int32_t) * DEEP_WINDOW_SIZE);

    state = *initial_state;
    history.window = initial_state->window;
    history.window_index = initial_state->window_index;
    adf2dms_bit_writer_init(&writer, output);
    offset = 0u;
    current_absolute_position = DEEP_WINDOW_SIZE;
    next_insert_position = 0u;

    while (next_insert_position + 2u < current_absolute_position) {
        adf2dms_lz_insert_position(input, DEEP_WINDOW_SIZE, &history,
                                   next_insert_position, &deep_search_config,
                                   head, prev);
        next_insert_position += 1u;
    }

    while (offset < input_length) {
        size_t best_length;
        uint16_t best_distance_code;

        while (next_insert_position + 2u < current_absolute_position) {
            adf2dms_lz_insert_position(input, DEEP_WINDOW_SIZE, &history,
                                       next_insert_position,
                                       &deep_search_config, head, prev);
            next_insert_position += 1u;
        }

        adf2dms_lz_find_best_match(input, input_length, &history, offset,
                                   &deep_search_config, head, prev,
                                   &best_length, &best_distance_code);
        if (best_length >= DEEP_MIN_MATCH) {
            uint16_t symbol;
            uint32_t position_code;
            uint8_t position_bits;

            symbol = (uint16_t)(best_length + 253u);
            position_code = deep_position_code_table[best_distance_code];
            position_bits = (uint8_t)(position_code >> 24u);
            if (position_bits == 0u
                || !deep_write_symbol(&writer, &state, symbol)
                || !adf2dms_bit_writer_append_bits(
                    &writer, position_code & 0x00FFFFFFu, position_bits)) {
                free(head);
                free(prev);
                return false;
            }

            for (size_t index = 0u; index < best_length; ++index) {
                state.window[(initial_state->window_index
                              + current_absolute_position)
                             & DEEP_WINDOW_MASK] = input[offset + index];
                current_absolute_position += 1u;
            }

            offset += best_length;
            continue;
        }

        if (!deep_write_symbol(&writer, &state, input[offset])) {
            free(head);
            free(prev);
            return false;
        }

        state.window[(initial_state->window_index + current_absolute_position)
                     & DEEP_WINDOW_MASK] = input[offset];
        current_absolute_position += 1u;
        offset += 1u;
    }

    if (!adf2dms_bit_writer_finish(&writer, true)) {
        free(head);
        free(prev);
        return false;
    }

    state.window_index
        = (uint16_t)((initial_state->window_index + current_absolute_position
                      + DEEP_MAX_MATCH)
                     & DEEP_WINDOW_MASK);
    *final_state = state;

    free(head);
    free(prev);
    return true;
}

bool adf2dms_deep_compress(const uint8_t* input,
                           size_t input_length,
                           ByteBuffer* output) {
    Adf2dmsDeepState initial_state;
    Adf2dmsDeepState final_state;

    adf2dms_deep_state_init(&initial_state);
    return adf2dms_deep_compress_with_state(input, input_length, &initial_state,
                                            output, &final_state);
}