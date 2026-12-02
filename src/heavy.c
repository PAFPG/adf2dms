#include "heavy.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "bit_writer.h"
#include "lz_search.h"

enum
{
    HEAVY1_WINDOW_SIZE = 4096,
    HEAVY1_WINDOW_MASK = 0x0FFF,
    HEAVY2_WINDOW_SIZE = 8192,
    HEAVY2_WINDOW_MASK = 0x1FFF,
    HEAVY_MIN_MATCH = 3,
    HEAVY_MAX_MATCH = 256,
    HEAVY_HASH_SIZE = 65536,
    HEAVY_MAX_CHAIN = 32,
    HEAVY_C_SYMBOLS = 510,
    HEAVY1_P_SYMBOLS = 14,
    HEAVY2_P_SYMBOLS = 15,
    HEAVY_MAX_P_SYMBOLS = HEAVY2_P_SYMBOLS,
    HEAVY_C_LENGTH_BITS = 5,
    HEAVY_P_LENGTH_BITS = 4,
    HEAVY_C_COUNT_BITS = 9,
    HEAVY_P_COUNT_BITS = 5,
    HEAVY_MATCH_OFFSET = 253,
    HEAVY_TREE_MAX_LENGTH = 31,
    HEAVY_POSITION_MAX_LENGTH = 15,
    HEAVY_MATCH_CANDIDATES = 4,
    HEAVY_ESTIMATED_LITERAL_BITS = 8,
    HEAVY_ESTIMATED_MATCH_C_BITS = 9,
    HEAVY_ESTIMATED_MATCH_P_BITS = 4,
    HEAVY_MATCH_MIN_GAIN_BITS = 2
};

typedef struct HeavyToken
{
    uint16_t symbol;
    uint16_t distance_code;
    uint8_t position_symbol;
    uint8_t has_position;
} HeavyToken;

typedef struct HeavyNode
{
    uint32_t frequency;
    int16_t parent;
    int16_t left;
    int16_t right;
} HeavyNode;

typedef struct HeavyTables
{
    uint8_t c_lengths[HEAVY_C_SYMBOLS];
    uint8_t p_lengths[HEAVY_MAX_P_SYMBOLS];
    uint32_t c_codes[HEAVY_C_SYMBOLS];
    uint32_t p_codes[HEAVY_MAX_P_SYMBOLS];
    uint16_t c_single_symbol;
    uint8_t p_single_symbol;
    uint8_t c_is_single_symbol;
    uint8_t p_is_single_symbol;
} HeavyTables;

static const Adf2dmsLzSearchConfig heavy1_search_config
    = {HEAVY1_WINDOW_SIZE, HEAVY1_WINDOW_MASK, HEAVY_MIN_MATCH,
       HEAVY_MAX_MATCH,    HEAVY_HASH_SIZE,    HEAVY_MAX_CHAIN};

static const Adf2dmsLzSearchConfig heavy2_search_config
    = {HEAVY2_WINDOW_SIZE, HEAVY2_WINDOW_MASK, HEAVY_MIN_MATCH,
       HEAVY_MAX_MATCH,    HEAVY_HASH_SIZE,    HEAVY_MAX_CHAIN};

static uint8_t heavy_position_symbol(uint16_t distance_code) {
    uint8_t bits;

    if (distance_code == 0u) {
        return 0u;
    }

    bits = 0u;
    while (distance_code > 0u) {
        distance_code >>= 1u;
        bits += 1u;
    }

    return bits;
}

static bool heavy_match_position_symbol(const Adf2dmsHeavyState* state,
                                        size_t p_symbol_count,
                                        uint16_t distance_code,
                                        uint8_t* position_symbol,
                                        size_t* extra_bits) {
    if (p_symbol_count == 0u) {
        return false;
    }

    if (state != NULL && distance_code != 0u
        && distance_code == state->last_distance_code) {
        *position_symbol = (uint8_t)(p_symbol_count - 1u);
        *extra_bits = 0u;
        return true;
    }

    *position_symbol = heavy_position_symbol(distance_code);
    if ((size_t)*position_symbol >= p_symbol_count - 1u) {
        return false;
    }

    *extra_bits = *position_symbol > 0u ? (size_t)*position_symbol - 1u : 0u;
    return true;
}

static bool heavy_match_bits_from_state(const Adf2dmsHeavyState* state,
                                        size_t p_symbol_count,
                                        size_t match_length,
                                        uint16_t distance_code,
                                        size_t* bit_count) {
    size_t c_bits;
    size_t p_bits;
    uint8_t position_symbol;
    size_t extra_bits;
    uint16_t symbol;

    if (state == NULL || state->tree_valid == 0u
        || state->p_symbol_count != (uint8_t)p_symbol_count
        || match_length > HEAVY_MAX_MATCH) {
        return false;
    }

    symbol = (uint16_t)(match_length + HEAVY_MATCH_OFFSET);
    if (symbol >= HEAVY_C_SYMBOLS
        || !heavy_match_position_symbol(state, p_symbol_count, distance_code,
                                        &position_symbol, &extra_bits)) {
        return false;
    }

    if (state->c_is_single_symbol != 0u) {
        if (symbol != state->c_single_symbol) {
            return false;
        }
        c_bits = 0u;
    } else {
        if (state->c_lengths[symbol] == 0u) {
            return false;
        }
        c_bits = (size_t)state->c_lengths[symbol];
    }

    if (state->p_is_single_symbol != 0u) {
        if (position_symbol != state->p_single_symbol) {
            return false;
        }
        p_bits = 0u;
    } else {
        if (state->p_lengths[position_symbol] == 0u) {
            return false;
        }
        p_bits = (size_t)state->p_lengths[position_symbol];
    }
    *bit_count = c_bits + p_bits + extra_bits;
    return true;
}

static bool heavy_literal_bits_from_state(const Adf2dmsHeavyState* state,
                                          uint8_t value,
                                          size_t* bit_count) {
    if (state == NULL || state->tree_valid == 0u) {
        return false;
    }

    if (state->c_is_single_symbol != 0u) {
        if (value != state->c_single_symbol) {
            return false;
        }
        *bit_count = 0u;
        return true;
    }

    if (state->c_lengths[value] == 0u) {
        return false;
    }

    *bit_count = (size_t)state->c_lengths[value];
    return true;
}

static bool heavy_estimate_literal_bits(const Adf2dmsHeavyState* state,
                                        uint8_t value,
                                        size_t* bit_count) {
    if (heavy_literal_bits_from_state(state, value, bit_count)) {
        return true;
    }

    *bit_count = HEAVY_ESTIMATED_LITERAL_BITS;
    return true;
}

static bool heavy_estimate_literal_run_bits(const Adf2dmsHeavyState* state,
                                            const uint8_t* input,
                                            size_t offset,
                                            size_t length,
                                            size_t* bit_count) {
    size_t total_bits;
    size_t index;

    total_bits = 0u;
    for (index = 0u; index < length; ++index) {
        size_t literal_bits;

        if (!heavy_estimate_literal_bits(state, input[offset + index],
                                         &literal_bits)) {
            return false;
        }
        total_bits += literal_bits;
    }

    *bit_count = total_bits;
    return true;
}

static size_t heavy_estimated_match_p_bits(size_t p_symbol_count,
                                           uint8_t position_symbol) {
    if (p_symbol_count <= 1u) {
        return 0u;
    }

    if ((size_t)position_symbol == p_symbol_count - 1u) {
        return HEAVY_ESTIMATED_MATCH_P_BITS;
    }

    return 2u + (((size_t)position_symbol + 2u) >> 1u);
}

static size_t heavy_estimated_match_c_bits(size_t match_length) {
    if (match_length <= HEAVY_MIN_MATCH + 1u) {
        return HEAVY_ESTIMATED_MATCH_C_BITS + 1u;
    }

    return HEAVY_ESTIMATED_MATCH_C_BITS;
}

static bool heavy_estimate_match_bits(const Adf2dmsHeavyState* state,
                                      size_t p_symbol_count,
                                      size_t match_length,
                                      uint16_t distance_code,
                                      size_t* bit_count) {
    uint8_t position_symbol;
    size_t extra_bits;

    if (heavy_match_bits_from_state(state, p_symbol_count, match_length,
                                    distance_code, bit_count)) {
        return true;
    }

    if (match_length > HEAVY_MAX_MATCH
        || !heavy_match_position_symbol(state, p_symbol_count, distance_code,
                                        &position_symbol, &extra_bits)) {
        return false;
    }

    *bit_count = heavy_estimated_match_c_bits(match_length)
                 + heavy_estimated_match_p_bits(p_symbol_count, position_symbol)
                 + extra_bits;
    return true;
}

static bool heavy_select_best_candidate(
    const Adf2dmsLzMatchCandidate* candidates,
    size_t candidate_count,
    const Adf2dmsHeavyState* state,
    const uint8_t* input,
    size_t offset,
    size_t p_symbol_count,
    size_t* best_length,
    uint16_t* best_distance_code,
    long long* best_score) {
    long long selected_score;
    size_t selected_length;
    uint16_t selected_distance;
    size_t index;

    selected_score = LLONG_MIN;
    selected_length = 0u;
    selected_distance = 0u;

    for (index = 0u; index < candidate_count; ++index) {
        size_t literal_bits;
        size_t match_bits;
        long long score;

        if (!heavy_estimate_literal_run_bits(
                state, input, offset, candidates[index].length, &literal_bits)
            || !heavy_estimate_match_bits(
                state, p_symbol_count, candidates[index].length,
                candidates[index].distance_code, &match_bits)) {
            continue;
        }

        score = (long long)literal_bits - (long long)match_bits;
        if (score < (long long)HEAVY_MATCH_MIN_GAIN_BITS) {
            continue;
        }

        if (score > selected_score
            || (score == selected_score
                && (candidates[index].length > selected_length
                    || (candidates[index].length == selected_length
                        && candidates[index].distance_code
                               < selected_distance)))) {
            selected_score = score;
            selected_length = candidates[index].length;
            selected_distance = candidates[index].distance_code;
        }
    }

    if (selected_score == LLONG_MIN) {
        return false;
    }

    *best_length = selected_length;
    *best_distance_code = selected_distance;
    *best_score = selected_score;
    return true;
}

static void heavy_append_repeat_distance_candidate(
    const uint8_t* input,
    size_t input_length,
    const Adf2dmsLzHistory* history,
    size_t offset,
    const Adf2dmsLzSearchConfig* search_config,
    const Adf2dmsHeavyState* state,
    Adf2dmsLzMatchCandidate* candidates,
    size_t candidate_capacity,
    size_t* candidate_count) {
    size_t current_absolute_position;
    size_t candidate_absolute_position;
    size_t candidate_length;
    size_t index;

    if (state == NULL || candidate_count == NULL
        || state->last_distance_code == 0u
        || *candidate_count >= candidate_capacity) {
        return;
    }

    current_absolute_position = search_config->window_size + offset;
    if ((size_t)state->last_distance_code + 1u > current_absolute_position
        || (size_t)state->last_distance_code >= search_config->window_size) {
        return;
    }

    for (index = 0u; index < *candidate_count; ++index) {
        if (candidates[index].distance_code == state->last_distance_code) {
            return;
        }
    }

    candidate_absolute_position
        = current_absolute_position - (size_t)state->last_distance_code - 1u;
    candidate_length = adf2dms_lz_simulated_match_length(
        input, input_length, history, offset, candidate_absolute_position,
        search_config);
    if (candidate_length < search_config->min_match) {
        return;
    }

    candidates[*candidate_count].length = candidate_length;
    candidates[*candidate_count].distance_code = state->last_distance_code;
    *candidate_count += 1u;
}

void adf2dms_heavy_state_init(Adf2dmsHeavyState* state) {
    memset(state->window, 0, sizeof(state->window));
    memset(state->c_lengths, 0, sizeof(state->c_lengths));
    memset(state->p_lengths, 0, sizeof(state->p_lengths));
    memset(state->c_codes, 0, sizeof(state->c_codes));
    memset(state->p_codes, 0, sizeof(state->p_codes));
    state->window_index = 0u;
    state->last_distance_code = 0u;
    state->c_single_symbol = 0u;
    state->p_single_symbol = 0u;
    state->c_is_single_symbol = 0u;
    state->p_is_single_symbol = 0u;
    state->p_symbol_count = 0u;
    state->tree_valid = 0u;
}

static bool heavy_build_code_lengths(const uint32_t* frequency,
                                     size_t symbol_count,
                                     uint8_t* lengths,
                                     uint8_t max_length) {
    HeavyNode* nodes;
    size_t active_nodes;
    size_t next_node;
    size_t index;

    memset(lengths, 0, symbol_count);

    active_nodes = 0u;
    for (index = 0u; index < symbol_count; ++index) {
        if (frequency[index] > 0u) {
            active_nodes += 1u;
        }
    }

    if (active_nodes == 0u) {
        return false;
    }

    if (active_nodes == 1u) {
        for (index = 0u; index < symbol_count; ++index) {
            if (frequency[index] > 0u) {
                lengths[index] = 1u;
                return true;
            }
        }
    }

    nodes = (HeavyNode*)malloc(sizeof(HeavyNode) * (symbol_count * 2u - 1u));
    if (nodes == NULL) {
        return false;
    }

    for (index = 0u; index < symbol_count * 2u - 1u; ++index) {
        nodes[index].frequency = 0u;
        nodes[index].parent = -1;
        nodes[index].left = -1;
        nodes[index].right = -1;
    }

    for (index = 0u; index < symbol_count; ++index) {
        nodes[index].frequency = frequency[index];
    }

    next_node = symbol_count;
    while (1) {
        int16_t first;
        int16_t second;

        first = -1;
        second = -1;
        for (index = 0u; index < next_node; ++index) {
            if (nodes[index].parent != -1 || nodes[index].frequency == 0u) {
                continue;
            }

            if (first == -1
                || nodes[index].frequency < nodes[(size_t)first].frequency
                || (nodes[index].frequency == nodes[(size_t)first].frequency
                    && index < (size_t)first)) {
                second = first;
                first = (int16_t)index;
            } else if (second == -1
                       || nodes[index].frequency
                              < nodes[(size_t)second].frequency
                       || (nodes[index].frequency
                               == nodes[(size_t)second].frequency
                           && index < (size_t)second)) {
                second = (int16_t)index;
            }
        }

        if (second == -1) {
            break;
        }

        nodes[next_node].frequency
            = nodes[(size_t)first].frequency + nodes[(size_t)second].frequency;
        nodes[next_node].left = first;
        nodes[next_node].right = second;
        nodes[(size_t)first].parent = (int16_t)next_node;
        nodes[(size_t)second].parent = (int16_t)next_node;
        next_node += 1u;
    }

    for (index = 0u; index < symbol_count; ++index) {
        uint8_t depth;
        int16_t parent;

        if (nodes[index].frequency == 0u) {
            continue;
        }

        depth = 0u;
        parent = nodes[index].parent;
        while (parent != -1) {
            depth += 1u;
            parent = nodes[(size_t)parent].parent;
        }

        if (depth == 0u || depth > max_length) {
            free(nodes);
            return false;
        }

        lengths[index] = depth;
    }

    free(nodes);
    return true;
}

static bool heavy_build_canonical_codes(const uint8_t* lengths,
                                        size_t symbol_count,
                                        uint32_t* codes,
                                        uint8_t* max_bits) {
    uint16_t length_count[HEAVY_TREE_MAX_LENGTH + 1u];
    uint32_t next_code[HEAVY_TREE_MAX_LENGTH + 1u];
    uint8_t max_length;
    uint8_t length;
    size_t index;

    memset(length_count, 0, sizeof(length_count));
    memset(next_code, 0, sizeof(next_code));

    max_length = 0u;
    for (index = 0u; index < symbol_count; ++index) {
        if (lengths[index] > HEAVY_TREE_MAX_LENGTH) {
            return false;
        }

        if (lengths[index] > 0u) {
            length_count[lengths[index]] += 1u;
            if (lengths[index] > max_length) {
                max_length = lengths[index];
            }
        }
    }

    for (length = 1u; length <= max_length; ++length) {
        next_code[length] = (next_code[length - 1u] + length_count[length - 1u])
                            << 1u;
    }

    for (index = 0u; index < symbol_count; ++index) {
        if (lengths[index] == 0u) {
            codes[index] = 0u;
            continue;
        }

        codes[index] = next_code[lengths[index]];
        next_code[lengths[index]] += 1u;
    }

    *max_bits = max_length;
    return true;
}

static bool heavy_write_tree(Adf2dmsBitWriter* writer,
                             const uint8_t* lengths,
                             size_t symbol_count,
                             uint8_t count_bits,
                             uint8_t length_bits) {
    size_t nonzero_count;
    size_t last_nonzero;
    size_t index;

    nonzero_count = 0u;
    last_nonzero = 0u;
    for (index = 0u; index < symbol_count; ++index) {
        if (lengths[index] != 0u) {
            nonzero_count += 1u;
            last_nonzero = index;
        }
    }

    if (nonzero_count == 0u) {
        return false;
    }

    if (nonzero_count == 1u) {
        for (index = 0u; index < symbol_count; ++index) {
            if (lengths[index] != 0u) {
                return adf2dms_bit_writer_append_bits(writer, 0u, count_bits)
                       && adf2dms_bit_writer_append_bits(
                           writer, (uint32_t)index, count_bits);
            }
        }
    }

    if (!adf2dms_bit_writer_append_bits(writer, (uint32_t)(last_nonzero + 1u),
                                        count_bits)) {
        return false;
    }

    for (index = 0u; index <= last_nonzero; ++index) {
        if (!adf2dms_bit_writer_append_bits(writer, lengths[index],
                                            length_bits)) {
            return false;
        }
    }

    return true;
}

static bool heavy_find_single_symbol(const uint8_t* lengths,
                                     size_t symbol_count,
                                     size_t* single_symbol) {
    size_t index;
    bool found;

    found = false;
    for (index = 0u; index < symbol_count; ++index) {
        if (lengths[index] == 0u) {
            continue;
        }

        if (found) {
            return false;
        }

        *single_symbol = index;
        found = true;
    }

    return found;
}

static bool heavy_build_tables(const uint32_t* c_frequency,
                               const uint32_t* p_frequency,
                               size_t p_symbol_count,
                               HeavyTables* tables) {
    uint8_t c_max_bits;
    uint8_t p_max_bits;
    size_t index;
    size_t single_symbol;
    bool has_position_symbol;

    tables->c_single_symbol = 0u;
    tables->p_single_symbol = 0u;
    tables->c_is_single_symbol = 0u;
    tables->p_is_single_symbol = 0u;

    has_position_symbol = false;
    for (index = 0u; index < p_symbol_count; ++index) {
        if (p_frequency[index] > 0u) {
            has_position_symbol = true;
            break;
        }
    }

    if (!heavy_build_code_lengths(c_frequency, HEAVY_C_SYMBOLS,
                                  tables->c_lengths, HEAVY_TREE_MAX_LENGTH)
        || !heavy_build_canonical_codes(tables->c_lengths, HEAVY_C_SYMBOLS,
                                        tables->c_codes, &c_max_bits)
        || (has_position_symbol != 0u
            && (!heavy_build_code_lengths(p_frequency, p_symbol_count,
                                          tables->p_lengths,
                                          HEAVY_POSITION_MAX_LENGTH)
                || !heavy_build_canonical_codes(tables->p_lengths,
                                                p_symbol_count, tables->p_codes,
                                                &p_max_bits)))) {
        return false;
    }

    if (!has_position_symbol) {
        memset(tables->p_lengths, 0, sizeof(tables->p_lengths));
        memset(tables->p_codes, 0, sizeof(tables->p_codes));
        tables->p_lengths[0] = 1u;
        tables->p_codes[0] = 0u;
    }

    if (heavy_find_single_symbol(tables->c_lengths, HEAVY_C_SYMBOLS,
                                 &single_symbol)) {
        tables->c_single_symbol = (uint16_t)single_symbol;
        tables->c_is_single_symbol = 1u;
    }

    if (heavy_find_single_symbol(tables->p_lengths, p_symbol_count,
                                 &single_symbol)) {
        tables->p_single_symbol = (uint8_t)single_symbol;
        tables->p_is_single_symbol = 1u;
    }

    return true;
}

static void heavy_copy_tables_to_state(Adf2dmsHeavyState* state,
                                       const HeavyTables* tables,
                                       size_t p_symbol_count) {
    size_t p_lengths_size;
    size_t p_codes_size;

    memset(state->c_lengths, 0, sizeof(state->c_lengths));
    memset(state->p_lengths, 0, sizeof(state->p_lengths));
    memset(state->c_codes, 0, sizeof(state->c_codes));
    memset(state->p_codes, 0, sizeof(state->p_codes));

    if (tables->c_is_single_symbol == 0u) {
        memcpy(state->c_lengths, tables->c_lengths, sizeof(state->c_lengths));
        memcpy(state->c_codes, tables->c_codes, sizeof(state->c_codes));
    }

    p_lengths_size = sizeof(uint8_t) * p_symbol_count;
    p_codes_size = sizeof(uint32_t) * p_symbol_count;
    if (tables->p_is_single_symbol == 0u) {
        memcpy(state->p_lengths, tables->p_lengths, p_lengths_size);
        memcpy(state->p_codes, tables->p_codes, p_codes_size);
    }

    state->c_single_symbol = tables->c_single_symbol;
    state->p_single_symbol = tables->p_single_symbol;
    state->c_is_single_symbol = tables->c_is_single_symbol;
    state->p_is_single_symbol = tables->p_is_single_symbol;
    state->p_symbol_count = (uint8_t)p_symbol_count;
    state->tree_valid = 1u;
}

static void heavy_copy_tables_from_state(HeavyTables* tables,
                                         const Adf2dmsHeavyState* state) {
    memset(tables, 0, sizeof(*tables));

    if (state->c_is_single_symbol == 0u) {
        memcpy(tables->c_lengths, state->c_lengths, sizeof(tables->c_lengths));
        memcpy(tables->c_codes, state->c_codes, sizeof(tables->c_codes));
    }
    if (state->p_is_single_symbol == 0u) {
        memcpy(tables->p_lengths, state->p_lengths, sizeof(tables->p_lengths));
        memcpy(tables->p_codes, state->p_codes, sizeof(tables->p_codes));
    }

    tables->c_single_symbol = state->c_single_symbol;
    tables->p_single_symbol = state->p_single_symbol;
    tables->c_is_single_symbol = state->c_is_single_symbol;
    tables->p_is_single_symbol = state->p_is_single_symbol;
}

static void heavy_append_literal(HeavyToken* tokens,
                                 size_t* token_count,
                                 uint32_t* c_frequency,
                                 Adf2dmsHeavyState* state,
                                 const Adf2dmsHeavyState* initial_state,
                                 uint16_t window_mask,
                                 size_t* current_absolute_position,
                                 uint8_t value) {
    tokens[*token_count].symbol = value;
    tokens[*token_count].distance_code = 0u;
    tokens[*token_count].position_symbol = 0u;
    tokens[*token_count].has_position = 0u;
    *token_count += 1u;
    c_frequency[value] += 1u;
    state->window[(initial_state->window_index + *current_absolute_position)
                  & window_mask] = value;
    *current_absolute_position += 1u;
}

static bool heavy_append_match(HeavyToken* tokens,
                               size_t* token_count,
                               uint32_t* c_frequency,
                               uint32_t* p_frequency,
                               Adf2dmsHeavyState* state,
                               const Adf2dmsHeavyState* initial_state,
                               const uint8_t* input,
                               size_t offset,
                               size_t best_length,
                               uint16_t best_distance_code,
                               size_t p_symbol_count,
                               uint16_t window_mask,
                               size_t* current_absolute_position) {
    uint8_t position_symbol;
    size_t extra_bits;
    size_t index;

    if (best_length > HEAVY_MAX_MATCH) {
        best_length = HEAVY_MAX_MATCH;
    }

    tokens[*token_count].symbol = (uint16_t)(best_length + HEAVY_MATCH_OFFSET);
    tokens[*token_count].distance_code = best_distance_code;
    if (!heavy_match_position_symbol(state, p_symbol_count, best_distance_code,
                                     &position_symbol, &extra_bits)) {
        return false;
    }
    (void)extra_bits;
    tokens[*token_count].position_symbol = position_symbol;
    tokens[*token_count].has_position = 1u;
    *token_count += 1u;

    c_frequency[best_length + HEAVY_MATCH_OFFSET] += 1u;
    p_frequency[position_symbol] += 1u;
    if ((size_t)position_symbol != p_symbol_count - 1u) {
        state->last_distance_code = best_distance_code;
    }

    for (index = 0u; index < best_length; ++index) {
        state->window[(initial_state->window_index + *current_absolute_position)
                      & window_mask] = input[offset + index];
        *current_absolute_position += 1u;
    }

    return true;
}

static bool heavy_write_tokens(Adf2dmsBitWriter* writer,
                               const HeavyToken* tokens,
                               size_t token_count,
                               const HeavyTables* tables,
                               size_t p_symbol_count) {
    size_t index;

    for (index = 0u; index < token_count; ++index) {
        uint16_t symbol;

        symbol = tokens[index].symbol;
        if (tables->c_is_single_symbol != 0u) {
            if (symbol != tables->c_single_symbol) {
                return false;
            }
        } else if (tables->c_lengths[symbol] == 0u
                   || !adf2dms_bit_writer_append_bits(
                       writer, tables->c_codes[symbol],
                       tables->c_lengths[symbol])) {
            return false;
        }

        if (tokens[index].has_position != 0u) {
            uint8_t position_symbol;
            uint16_t extra_value;

            position_symbol = tokens[index].position_symbol;
            if ((size_t)position_symbol >= p_symbol_count) {
                return false;
            }

            if (tables->p_is_single_symbol != 0u) {
                if (position_symbol != tables->p_single_symbol) {
                    return false;
                }
            } else if (tables->p_lengths[position_symbol] == 0u
                       || !adf2dms_bit_writer_append_bits(
                           writer, tables->p_codes[position_symbol],
                           tables->p_lengths[position_symbol])) {
                return false;
            }

            if (position_symbol > 0u
                && (size_t)position_symbol != p_symbol_count - 1u) {
                extra_value = (uint16_t)(tokens[index].distance_code
                                         - (1u << (position_symbol - 1u)));
                if (!adf2dms_bit_writer_append_bits(
                        writer, extra_value, (uint8_t)(position_symbol - 1u))) {
                    return false;
                }
            }
        }
    }

    return adf2dms_bit_writer_finish(writer, true);
}

/* ---------------------------------------------------------------------------
 * Phase 1 (shared by per-cylinder and batch paths): tokenise one cylinder.
 *
 * Runs the full LZ + lazy-match pass on [input, input+input_length).
 * Appends token frequencies to c_frequency[] and p_frequency[] (caller must
 * zero or pre-initialise them; the function ADDS to the existing values so
 * multiple cylinders can be accumulated).
 * Returns a heap-allocated token array via *tokens_out (caller must free).
 * Updates *state_out with the new window content and window_index.
 * ---------------------------------------------------------------------------
 */
static bool heavy_tokenize_only_internal(
    const uint8_t* input,
    size_t input_length,
    const Adf2dmsHeavyState* initial_state,
    HeavyToken** tokens_out,
    size_t* token_count_out,
    uint32_t* c_frequency,
    uint32_t* p_frequency,
    Adf2dmsHeavyState* state_out,
    const Adf2dmsLzSearchConfig* search_config,
    size_t window_size,
    uint16_t window_mask,
    size_t p_symbol_count) {
    Adf2dmsLzHistory history;
    Adf2dmsHeavyState state;
    HeavyToken* tokens;
    int32_t* head;
    int32_t* prev;
    size_t current_absolute_position;
    size_t next_insert_position;
    size_t token_count;
    size_t offset;

    /* +1 so a zero-length input still gets a valid (empty) allocation */
    tokens = (HeavyToken*)malloc(sizeof(HeavyToken) * (input_length + 1u));
    head = (int32_t*)malloc(sizeof(int32_t) * HEAVY_HASH_SIZE);
    prev = (int32_t*)malloc(sizeof(int32_t) * window_size);
    if (tokens == NULL || head == NULL || prev == NULL) {
        free(tokens);
        free(head);
        free(prev);
        return false;
    }

    state = *initial_state;
    memset(head, 0xFF, sizeof(int32_t) * HEAVY_HASH_SIZE);
    memset(prev, 0xFF, sizeof(int32_t) * window_size);

    history.window = initial_state->window;
    history.window_index = initial_state->window_index;
    current_absolute_position = window_size;
    next_insert_position = 0u;
    token_count = 0u;
    offset = 0u;

    while (next_insert_position + 2u < current_absolute_position) {
        adf2dms_lz_insert_position(input, window_size, &history,
                                   next_insert_position, search_config, head,
                                   prev);
        next_insert_position += 1u;
    }

    while (offset < input_length) {
        Adf2dmsLzMatchCandidate candidates[HEAVY_MATCH_CANDIDATES + 1u];
        size_t best_length;
        uint16_t best_distance_code;
        size_t candidate_count;
        bool emit_literal;
        long long best_score;

        while (next_insert_position + 2u < current_absolute_position) {
            adf2dms_lz_insert_position(input, window_size, &history,
                                       next_insert_position, search_config,
                                       head, prev);
            next_insert_position += 1u;
        }

        adf2dms_lz_find_match_candidates(
            input, input_length, &history, offset, search_config, head, prev,
            candidates, HEAVY_MATCH_CANDIDATES, &candidate_count);
        heavy_append_repeat_distance_candidate(
            input, input_length, &history, offset, search_config, &state,
            candidates, sizeof(candidates) / sizeof(candidates[0]),
            &candidate_count);
        best_length = 0u;
        best_distance_code = 0u;
        best_score = LLONG_MIN;
        emit_literal = true;
        if (candidate_count > 0u
            && heavy_select_best_candidate(
                candidates, candidate_count, &state, input, offset,
                p_symbol_count, &best_length, &best_distance_code, &best_score)
            && best_length >= HEAVY_MIN_MATCH) {
            emit_literal = false;

            if (offset + 1u < input_length
                && offset + HEAVY_MIN_MATCH < input_length) {
                Adf2dmsLzMatchCandidate
                    next_candidates[HEAVY_MATCH_CANDIDATES + 1u];
                size_t next_best_length;
                uint16_t next_best_distance_code;
                size_t next_candidate_count;
                long long next_best_score;

                adf2dms_lz_insert_position(input, window_size, &history,
                                           current_absolute_position,
                                           search_config, head, prev);
                next_insert_position = current_absolute_position + 1u;

                adf2dms_lz_find_match_candidates(
                    input, input_length, &history, offset + 1u, search_config,
                    head, prev, next_candidates, HEAVY_MATCH_CANDIDATES,
                    &next_candidate_count);
                heavy_append_repeat_distance_candidate(
                    input, input_length, &history, offset + 1u, search_config,
                    &state, next_candidates,
                    sizeof(next_candidates) / sizeof(next_candidates[0]),
                    &next_candidate_count);
                next_best_length = 0u;
                next_best_distance_code = 0u;
                next_best_score = LLONG_MIN;

                if (next_candidate_count > 0u
                    && heavy_select_best_candidate(
                        next_candidates, next_candidate_count, &state, input,
                        offset + 1u, p_symbol_count, &next_best_length,
                        &next_best_distance_code, &next_best_score)
                    && next_best_length >= HEAVY_MIN_MATCH
                    && (next_best_score > best_score
                        || (next_best_score == best_score
                            && (next_best_length > best_length
                                || (next_best_length == best_length
                                    && next_best_distance_code
                                           < best_distance_code))))) {
                    emit_literal = true;
                } else if (offset + 2u < input_length
                           && offset + 1u + HEAVY_MIN_MATCH < input_length) {
                    /* 2-step lazy: offset+1 didn't beat offset; also check
                     * offset+2 */
                    Adf2dmsLzMatchCandidate
                        next2_candidates[HEAVY_MATCH_CANDIDATES + 1u];
                    size_t next2_best_length;
                    uint16_t next2_best_distance_code;
                    size_t next2_candidate_count;
                    long long next2_best_score;

                    adf2dms_lz_insert_position(input, window_size, &history,
                                               current_absolute_position + 1u,
                                               search_config, head, prev);
                    next_insert_position = current_absolute_position + 2u;

                    adf2dms_lz_find_match_candidates(
                        input, input_length, &history, offset + 2u,
                        search_config, head, prev, next2_candidates,
                        HEAVY_MATCH_CANDIDATES, &next2_candidate_count);
                    heavy_append_repeat_distance_candidate(
                        input, input_length, &history, offset + 2u,
                        search_config, &state, next2_candidates,
                        sizeof(next2_candidates) / sizeof(next2_candidates[0]),
                        &next2_candidate_count);
                    next2_best_length = 0u;
                    next2_best_distance_code = 0u;
                    next2_best_score = LLONG_MIN;

                    if (next2_candidate_count > 0u
                        && heavy_select_best_candidate(
                            next2_candidates, next2_candidate_count, &state,
                            input, offset + 2u, p_symbol_count,
                            &next2_best_length, &next2_best_distance_code,
                            &next2_best_score)
                        && next2_best_length >= HEAVY_MIN_MATCH
                        && (next2_best_score > best_score
                            || (next2_best_score == best_score
                                && (next2_best_length > best_length
                                    || (next2_best_length == best_length
                                        && next2_best_distance_code
                                               < best_distance_code))))) {
                        emit_literal = true;
                    }
                }
            }

            if (!emit_literal) {
                if (!heavy_append_match(
                        tokens, &token_count, c_frequency, p_frequency, &state,
                        initial_state, input, offset, best_length,
                        best_distance_code, p_symbol_count, window_mask,
                        &current_absolute_position)) {
                    free(tokens);
                    free(head);
                    free(prev);
                    return false;
                }

                offset += best_length;
                continue;
            }
        }

        heavy_append_literal(tokens, &token_count, c_frequency, &state,
                             initial_state, window_mask,
                             &current_absolute_position, input[offset]);
        offset += 1u;
    }

    state.window_index = (uint16_t)((initial_state->window_index + input_length)
                                    & window_mask);

    free(head);
    free(prev);

    *tokens_out = tokens;
    *token_count_out = token_count;
    *state_out = state;
    return true;
}

/* ---------------------------------------------------------------------------
 * Per-cylinder path (unchanged behaviour): tokenise then encode.
 * ---------------------------------------------------------------------------
 */
static bool heavy_compress_with_state_internal(
    const uint8_t* input,
    size_t input_length,
    const Adf2dmsHeavyState* initial_state,
    bool include_tree,
    ByteBuffer* output,
    Adf2dmsHeavyState* final_state,
    const Adf2dmsLzSearchConfig* search_config,
    size_t window_size,
    uint16_t window_mask,
    size_t p_symbol_count) {
    Adf2dmsBitWriter writer;
    HeavyTables tables;
    HeavyToken* tokens;
    size_t token_count;
    uint32_t c_frequency[HEAVY_C_SYMBOLS];
    uint32_t p_frequency[HEAVY_MAX_P_SYMBOLS];
    Adf2dmsHeavyState state_after;

    memset(c_frequency, 0, sizeof(c_frequency));
    memset(p_frequency, 0, sizeof(p_frequency));

    if (!heavy_tokenize_only_internal(
            input, input_length, initial_state, &tokens, &token_count,
            c_frequency, p_frequency, &state_after, search_config, window_size,
            window_mask, p_symbol_count)) {
        return false;
    }

    if (include_tree) {
        if (!heavy_build_tables(c_frequency, p_frequency, p_symbol_count,
                                &tables)) {
            free(tokens);
            return false;
        }
    } else {
        if (initial_state->tree_valid == 0u
            || initial_state->p_symbol_count != (uint8_t)p_symbol_count) {
            free(tokens);
            return false;
        }
        heavy_copy_tables_from_state(&tables, initial_state);
    }

    adf2dms_bit_writer_init(&writer, output);
    if (include_tree
        && (!heavy_write_tree(&writer, tables.c_lengths, HEAVY_C_SYMBOLS,
                              HEAVY_C_COUNT_BITS, HEAVY_C_LENGTH_BITS)
            || !heavy_write_tree(&writer, tables.p_lengths, p_symbol_count,
                                 HEAVY_P_COUNT_BITS, HEAVY_P_LENGTH_BITS))) {
        free(tokens);
        return false;
    }

    if (!heavy_write_tokens(&writer, tokens, token_count, &tables,
                            p_symbol_count)) {
        free(tokens);
        return false;
    }

    free(tokens);

    if (include_tree) {
        heavy_copy_tables_to_state(&state_after, &tables, p_symbol_count);
    }
    *final_state = state_after;
    return true;
}

/* ---------------------------------------------------------------------------
 * Batch path: tokenise item_count cylinders, build ONE shared tree, encode all.
 * ---------------------------------------------------------------------------
 */
static bool heavy_compress_batch_internal(
    const uint8_t* const* inputs,
    const size_t* input_lengths,
    const bool* use_rle,
    size_t item_count,
    const Adf2dmsHeavyState* initial_state,
    ByteBuffer* output_buffers,
    uint8_t* control_flags_out,
    uint16_t* runtime_packed_lengths_out,
    Adf2dmsHeavyState* final_state,
    size_t* actual_item_count_out,
    const Adf2dmsLzSearchConfig* search_config,
    size_t window_size,
    uint16_t window_mask,
    size_t p_symbol_count) {
    HeavyToken** all_tokens;
    size_t* all_token_counts;
    Adf2dmsHeavyState* inter_states;
    uint32_t combined_c_freq[HEAVY_C_SYMBOLS];
    uint32_t combined_p_freq[HEAVY_MAX_P_SYMBOLS];
    HeavyTables shared_tables;
    size_t item_index;
    size_t actual_item_count;
    bool ok;

    if (item_count == 0u) {
        return false;
    }

    all_tokens = (HeavyToken**)malloc(item_count * sizeof(HeavyToken*));
    all_token_counts = (size_t*)malloc(item_count * sizeof(size_t));
    /* item_count+1 states: initial + one after each cylinder */
    inter_states = (Adf2dmsHeavyState*)malloc((item_count + 1u)
                                              * sizeof(Adf2dmsHeavyState));

    if (all_tokens == NULL || all_token_counts == NULL
        || inter_states == NULL) {
        free(all_tokens);
        free(all_token_counts);
        free(inter_states);
        return false;
    }

    for (item_index = 0u; item_index < item_count; ++item_index) {
        all_tokens[item_index] = NULL;
        all_token_counts[item_index] = 0u;
    }

    memset(combined_c_freq, 0, sizeof(combined_c_freq));
    memset(combined_p_freq, 0, sizeof(combined_p_freq));
    inter_states[0] = *initial_state;

    /* ---- Phase 1: tokenise every cylinder, accumulate frequencies ----------
     */
    actual_item_count = item_count;
    ok = true;
    for (item_index = 0u; item_index < item_count; ++item_index) {
        if (!heavy_tokenize_only_internal(
                inputs[item_index], input_lengths[item_index],
                &inter_states[item_index], &all_tokens[item_index],
                &all_token_counts[item_index], combined_c_freq, combined_p_freq,
                &inter_states[item_index + 1u], search_config, window_size,
                window_mask, p_symbol_count)) {
            ok = false;
            break;
        }
    }

    if (!ok) {
        goto cleanup;
    }

    /* ---- Phase 2: build ONE shared Huffman tree from combined frequencies --
     */
    if (!heavy_build_tables(combined_c_freq, combined_p_freq, p_symbol_count,
                            &shared_tables)) {
        ok = false;
        goto cleanup;
    }

    /* ---- Phase 3: encode actual_item_count cylinders with the shared tree --
     */

    /* Initialise all output buffers (up to item_count) so cleanup is safe. */
    for (item_index = 0u; item_index < item_count; ++item_index) {
        byte_buffer_init(&output_buffers[item_index]);
    }

    for (item_index = 0u; item_index < actual_item_count; ++item_index) {
        bool include_tree;
        Adf2dmsBitWriter writer;

        include_tree = (item_index == 0u);

        adf2dms_bit_writer_init(&writer, &output_buffers[item_index]);

        if (include_tree
            && (!heavy_write_tree(&writer, shared_tables.c_lengths,
                                  HEAVY_C_SYMBOLS, HEAVY_C_COUNT_BITS,
                                  HEAVY_C_LENGTH_BITS)
                || !heavy_write_tree(&writer, shared_tables.p_lengths,
                                     p_symbol_count, HEAVY_P_COUNT_BITS,
                                     HEAVY_P_LENGTH_BITS))) {
            ok = false;
            break;
        }

        if (!heavy_write_tokens(&writer, all_tokens[item_index],
                                all_token_counts[item_index], &shared_tables,
                                p_symbol_count)) {
            ok = false;
            break;
        }

        control_flags_out[item_index]
            = 1u | (include_tree ? 2u : 0u) | (use_rle[item_index] ? 4u : 0u);
        runtime_packed_lengths_out[item_index]
            = (uint16_t)input_lengths[item_index];
    }

    if (!ok) {
        /* Free any buffers that were successfully written before the failure */
        for (item_index = 0u; item_index < item_count; ++item_index) {
            byte_buffer_free(&output_buffers[item_index]);
        }
        goto cleanup;
    }

    /* Final state: window from the last processed cylinder + shared tree */
    *final_state = inter_states[actual_item_count];
    heavy_copy_tables_to_state(final_state, &shared_tables, p_symbol_count);
    *actual_item_count_out = actual_item_count;

cleanup:
    for (item_index = 0u; item_index < item_count; ++item_index) {
        free(all_tokens[item_index]);
    }
    free(all_tokens);
    free(all_token_counts);
    free(inter_states);
    return ok;
}

/* ---- Public per-cylinder API (identical to heavy.c) ---------------------- */

bool adf2dms_heavy1_compress_with_state(const uint8_t* input,
                                        size_t input_length,
                                        const Adf2dmsHeavyState* initial_state,
                                        bool include_tree,
                                        ByteBuffer* output,
                                        Adf2dmsHeavyState* final_state) {
    return heavy_compress_with_state_internal(
        input, input_length, initial_state, include_tree, output, final_state,
        &heavy1_search_config, HEAVY1_WINDOW_SIZE, HEAVY1_WINDOW_MASK,
        HEAVY1_P_SYMBOLS);
}

bool adf2dms_heavy1_compress(const uint8_t* input,
                             size_t input_length,
                             ByteBuffer* output) {
    Adf2dmsHeavyState initial_state;
    Adf2dmsHeavyState final_state;

    adf2dms_heavy_state_init(&initial_state);
    return adf2dms_heavy1_compress_with_state(
        input, input_length, &initial_state, true, output, &final_state);
}

bool adf2dms_heavy2_compress_with_state(const uint8_t* input,
                                        size_t input_length,
                                        const Adf2dmsHeavyState* initial_state,
                                        bool include_tree,
                                        ByteBuffer* output,
                                        Adf2dmsHeavyState* final_state) {
    return heavy_compress_with_state_internal(
        input, input_length, initial_state, include_tree, output, final_state,
        &heavy2_search_config, HEAVY2_WINDOW_SIZE, HEAVY2_WINDOW_MASK,
        HEAVY2_P_SYMBOLS);
}

bool adf2dms_heavy2_compress(const uint8_t* input,
                             size_t input_length,
                             ByteBuffer* output) {
    Adf2dmsHeavyState initial_state;
    Adf2dmsHeavyState final_state;

    adf2dms_heavy_state_init(&initial_state);
    return adf2dms_heavy2_compress_with_state(
        input, input_length, &initial_state, true, output, &final_state);
}

/* ---- Public batch API -----------------------------------------------------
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
                                   size_t* actual_item_count_out) {
    return heavy_compress_batch_internal(
        inputs, input_lengths, use_rle, item_count, initial_state,
        output_buffers, control_flags_out, runtime_packed_lengths_out,
        final_state, actual_item_count_out, &heavy1_search_config,
        HEAVY1_WINDOW_SIZE, HEAVY1_WINDOW_MASK, HEAVY1_P_SYMBOLS);
}

bool adf2dms_heavy2_compress_batch(const uint8_t* const* inputs,
                                   const size_t* input_lengths,
                                   const bool* use_rle,
                                   size_t item_count,
                                   const Adf2dmsHeavyState* initial_state,
                                   ByteBuffer* output_buffers,
                                   uint8_t* control_flags_out,
                                   uint16_t* runtime_packed_lengths_out,
                                   Adf2dmsHeavyState* final_state,
                                   size_t* actual_item_count_out) {
    return heavy_compress_batch_internal(
        inputs, input_lengths, use_rle, item_count, initial_state,
        output_buffers, control_flags_out, runtime_packed_lengths_out,
        final_state, actual_item_count_out, &heavy2_search_config,
        HEAVY2_WINDOW_SIZE, HEAVY2_WINDOW_MASK, HEAVY2_P_SYMBOLS);
}
