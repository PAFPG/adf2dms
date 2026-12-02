#include "quick.h"

#include "bit_writer.h"

enum
{
    QUICK_INITIAL_INDEX = 251,
    QUICK_MAX_MATCH = 5,
    QUICK_MIN_MATCH = 2,
    QUICK_WINDOW_SIZE = 256
};

static size_t simulated_match_length(const uint8_t* input,
                                     size_t input_length,
                                     size_t offset,
                                     const uint8_t* window,
                                     size_t window_index,
                                     uint8_t distance) {
    uint8_t produced[QUICK_MAX_MATCH];
    size_t match_length;
    size_t limit;

    limit = input_length - offset;
    if (limit > QUICK_MAX_MATCH) {
        limit = QUICK_MAX_MATCH;
    }

    match_length = 0u;
    while (match_length < limit) {
        size_t produced_index;
        size_t source_index;
        uint8_t candidate;

        source_index = (window_index + QUICK_WINDOW_SIZE - (size_t)distance - 1u
                        + match_length)
                       & (QUICK_WINDOW_SIZE - 1u);
        candidate = window[source_index];

        for (produced_index = 0u; produced_index < match_length;
             ++produced_index) {
            size_t written_index;

            written_index
                = (window_index + produced_index) & (QUICK_WINDOW_SIZE - 1u);
            if (written_index == source_index) {
                candidate = produced[produced_index];
                break;
            }
        }

        if (candidate != input[offset + match_length]) {
            break;
        }

        produced[match_length] = candidate;
        match_length += 1u;
    }

    return match_length;
}

static void find_best_match(const uint8_t* input,
                            size_t input_length,
                            size_t offset,
                            const uint8_t* window,
                            size_t window_index,
                            uint8_t* best_distance,
                            size_t* best_length) {
    uint16_t distance;

    *best_distance = 0u;
    *best_length = 0u;

    for (distance = 0u; distance < QUICK_WINDOW_SIZE; ++distance) {
        size_t candidate_length;

        candidate_length
            = simulated_match_length(input, input_length, offset, window,
                                     window_index, (uint8_t)distance);
        if (candidate_length > *best_length) {
            *best_distance = (uint8_t)distance;
            *best_length = candidate_length;
            if (candidate_length == QUICK_MAX_MATCH) {
                return;
            }
        }
    }
}

void adf2dms_quick_state_init(Adf2dmsQuickState* state) {
    size_t index;

    for (index = 0u; index < QUICK_WINDOW_SIZE; ++index) {
        state->window[index] = 0u;
    }

    state->window_index = QUICK_INITIAL_INDEX;
}

bool adf2dms_quick_compress_with_state(const uint8_t* input,
                                       size_t input_length,
                                       const Adf2dmsQuickState* initial_state,
                                       ByteBuffer* output,
                                       Adf2dmsQuickState* final_state) {
    Adf2dmsBitWriter writer;
    Adf2dmsQuickState state;
    size_t offset;
    size_t window_index;

    adf2dms_bit_writer_init(&writer, output);
    offset = 0u;
    state = *initial_state;
    window_index = state.window_index;

    while (offset < input_length) {
        size_t best_length;
        uint8_t best_distance;

        find_best_match(input, input_length, offset, state.window, window_index,
                        &best_distance, &best_length);
        if (best_length >= QUICK_MIN_MATCH) {
            size_t copy_index;

            if (!adf2dms_bit_writer_append_bits(&writer, 0u, 1u)
                || !adf2dms_bit_writer_append_bits(
                    &writer, (uint16_t)(best_length - QUICK_MIN_MATCH), 2u)
                || !adf2dms_bit_writer_append_bits(&writer, best_distance,
                                                   8u)) {
                return false;
            }

            for (copy_index = 0u; copy_index < best_length; ++copy_index) {
                state.window[window_index] = input[offset + copy_index];
                window_index = (window_index + 1u) & (QUICK_WINDOW_SIZE - 1u);
            }

            offset += best_length;
            continue;
        }

        if (!adf2dms_bit_writer_append_bits(&writer, 1u, 1u)
            || !adf2dms_bit_writer_append_bits(&writer, input[offset], 8u)) {
            return false;
        }

        state.window[window_index] = input[offset];
        window_index = (window_index + 1u) & (QUICK_WINDOW_SIZE - 1u);
        offset += 1u;
    }

    if (!adf2dms_bit_writer_finish(&writer, true)) {
        return false;
    }

    state.window_index = (uint16_t)((window_index + QUICK_MAX_MATCH)
                                    & (QUICK_WINDOW_SIZE - 1u));
    *final_state = state;
    return true;
}

bool adf2dms_quick_compress(const uint8_t* input,
                            size_t input_length,
                            ByteBuffer* output) {
    Adf2dmsQuickState initial_state;
    Adf2dmsQuickState final_state;

    adf2dms_quick_state_init(&initial_state);
    return adf2dms_quick_compress_with_state(
        input, input_length, &initial_state, output, &final_state);
}
