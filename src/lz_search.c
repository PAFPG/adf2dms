#include "lz_search.h"

#include <stdbool.h>

static bool adf2dms_lz_candidate_is_better(
    size_t length,
    uint16_t distance_code,
    const Adf2dmsLzMatchCandidate* other) {
    return length > other->length
           || (length == other->length && length > 0u
               && distance_code < other->distance_code);
}

static void adf2dms_lz_insert_candidate(Adf2dmsLzMatchCandidate* candidates,
                                        size_t* candidate_count,
                                        size_t candidate_capacity,
                                        size_t length,
                                        uint16_t distance_code) {
    size_t insert_at;
    size_t index;

    if (candidate_capacity == 0u || length == 0u) {
        return;
    }

    for (index = 0u; index < *candidate_count; ++index) {
        if (candidates[index].distance_code != distance_code) {
            continue;
        }

        if (!adf2dms_lz_candidate_is_better(length, distance_code,
                                            &candidates[index])) {
            return;
        }

        for (; index + 1u < *candidate_count; ++index) {
            candidates[index] = candidates[index + 1u];
        }
        *candidate_count -= 1u;
        break;
    }

    insert_at = *candidate_count;
    for (index = 0u; index < *candidate_count; ++index) {
        if (adf2dms_lz_candidate_is_better(length, distance_code,
                                           &candidates[index])) {
            insert_at = index;
            break;
        }
    }

    if (*candidate_count < candidate_capacity) {
        *candidate_count += 1u;
    } else if (insert_at == candidate_capacity) {
        return;
    }

    for (index = *candidate_count - 1u; index > insert_at; --index) {
        candidates[index] = candidates[index - 1u];
    }

    candidates[insert_at].length = length;
    candidates[insert_at].distance_code = distance_code;
}

uint32_t adf2dms_lz_hash_bytes(uint8_t a,
                               uint8_t b,
                               uint8_t c,
                               size_t hash_size) {
    return ((((uint32_t)a << 8u) ^ ((uint32_t)b << 4u) ^ (uint32_t)c)
            & (uint32_t)(hash_size - 1u));
}

static uint8_t adf2dms_lz_history_byte(const Adf2dmsLzHistory* history,
                                       size_t absolute_position,
                                       size_t window_mask) {
    return history
        ->window[(history->window_index + absolute_position) & window_mask];
}

uint8_t adf2dms_lz_known_byte(const uint8_t* input,
                              size_t input_base,
                              const Adf2dmsLzHistory* history,
                              size_t absolute_position) {
    if (absolute_position < input_base) {
        return adf2dms_lz_history_byte(history, absolute_position,
                                       input_base - 1u);
    }

    return input[absolute_position - input_base];
}

void adf2dms_lz_insert_position(const uint8_t* input,
                                size_t input_base,
                                const Adf2dmsLzHistory* history,
                                size_t absolute_position,
                                const Adf2dmsLzSearchConfig* config,
                                int32_t* head,
                                int32_t* prev) {
    uint32_t hash;
    size_t slot;

    hash = adf2dms_lz_hash_bytes(
        adf2dms_lz_known_byte(input, input_base, history, absolute_position),
        adf2dms_lz_known_byte(input, input_base, history,
                              absolute_position + 1u),
        adf2dms_lz_known_byte(input, input_base, history,
                              absolute_position + 2u),
        config->hash_size);
    slot = (history->window_index + absolute_position) & config->window_mask;
    prev[slot] = head[hash];
    head[hash] = (int32_t)absolute_position;
}

size_t adf2dms_lz_simulated_match_length(const uint8_t* input,
                                         size_t input_length,
                                         const Adf2dmsLzHistory* history,
                                         size_t offset,
                                         size_t candidate_absolute_position,
                                         const Adf2dmsLzSearchConfig* config) {
    uint8_t produced[256];
    size_t current_absolute_position;
    size_t input_base;
    size_t match_length;
    size_t limit;

    current_absolute_position = config->window_size + offset;
    input_base = config->window_size;
    limit = input_length - offset;
    if (limit > config->max_match) {
        limit = config->max_match;
    }

    match_length = 0u;
    while (match_length < limit) {
        size_t source_absolute_position;
        uint8_t candidate_byte;

        source_absolute_position = candidate_absolute_position + match_length;
        if (source_absolute_position < current_absolute_position) {
            candidate_byte = adf2dms_lz_known_byte(input, input_base, history,
                                                   source_absolute_position);
        } else {
            candidate_byte = produced[source_absolute_position
                                      - current_absolute_position];
        }

        if (candidate_byte != input[offset + match_length]) {
            break;
        }

        produced[match_length] = candidate_byte;
        match_length += 1u;
    }

    return match_length;
}

void adf2dms_lz_find_best_match(const uint8_t* input,
                                size_t input_length,
                                const Adf2dmsLzHistory* history,
                                size_t offset,
                                const Adf2dmsLzSearchConfig* config,
                                const int32_t* head,
                                const int32_t* prev,
                                size_t* best_length,
                                uint16_t* best_distance_code) {
    Adf2dmsLzMatchCandidate candidate;
    size_t candidate_count;

    candidate.length = 0u;
    candidate.distance_code = 0u;
    candidate_count = 0u;
    adf2dms_lz_find_match_candidates(input, input_length, history, offset,
                                     config, head, prev, &candidate, 1u,
                                     &candidate_count);
    if (candidate_count == 0u) {
        *best_length = 0u;
        *best_distance_code = 0u;
        return;
    }

    *best_length = candidate.length;
    *best_distance_code = candidate.distance_code;
}

void adf2dms_lz_find_match_candidates(const uint8_t* input,
                                      size_t input_length,
                                      const Adf2dmsLzHistory* history,
                                      size_t offset,
                                      const Adf2dmsLzSearchConfig* config,
                                      const int32_t* head,
                                      const int32_t* prev,
                                      Adf2dmsLzMatchCandidate* candidates,
                                      size_t candidate_capacity,
                                      size_t* candidate_count) {
    size_t current_absolute_position;
    size_t current_limit;
    size_t index;

    if (candidate_count != NULL) {
        *candidate_count = 0u;
    }
    for (index = 0u; index < candidate_capacity; ++index) {
        candidates[index].length = 0u;
        candidates[index].distance_code = 0u;
    }

    current_absolute_position = config->window_size + offset;
    current_limit = input_length - offset;
    if (current_limit > config->max_match) {
        current_limit = config->max_match;
    }

    for (uint16_t distance_code = 0u; distance_code < 2u; ++distance_code) {
        size_t candidate_absolute_position;
        size_t candidate_length;

        if ((size_t)distance_code + 1u > current_absolute_position) {
            break;
        }

        candidate_absolute_position
            = current_absolute_position - distance_code - 1u;
        candidate_length = adf2dms_lz_simulated_match_length(
            input, input_length, history, offset, candidate_absolute_position,
            config);
        if (candidate_length >= config->min_match) {
            adf2dms_lz_insert_candidate(candidates, candidate_count,
                                        candidate_capacity, candidate_length,
                                        distance_code);
            if (candidate_count != NULL && *candidate_count > 0u
                && candidates[0].length == current_limit) {
                return;
            }
        }
    }

    if (offset + config->min_match > input_length) {
        return;
    }

    {
        int32_t candidate_absolute_position;
        uint32_t hash;
        size_t searched;

        hash = adf2dms_lz_hash_bytes(input[offset], input[offset + 1u],
                                     input[offset + 2u], config->hash_size);
        candidate_absolute_position = head[hash];
        searched = 0u;

        while (candidate_absolute_position >= 0
               && searched < config->max_chain) {
            size_t distance;

            distance = current_absolute_position
                       - (size_t)candidate_absolute_position - 1u;
            if (distance < config->window_size) {
                size_t candidate_length;

                candidate_length = adf2dms_lz_simulated_match_length(
                    input, input_length, history, offset,
                    (size_t)candidate_absolute_position, config);
                if (candidate_length >= config->min_match) {
                    adf2dms_lz_insert_candidate(
                        candidates, candidate_count, candidate_capacity,
                        candidate_length, (uint16_t)distance);
                    if (candidate_count != NULL && *candidate_count > 0u
                        && candidates[0].length == current_limit) {
                        return;
                    }
                }
            }

            candidate_absolute_position
                = prev[(history->window_index
                        + (size_t)candidate_absolute_position)
                       & config->window_mask];
            searched += 1u;
        }
    }
}