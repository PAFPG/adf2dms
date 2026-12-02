#ifndef ADF2DMS_LZ_SEARCH_H
#define ADF2DMS_LZ_SEARCH_H

#include <stddef.h>
#include <stdint.h>

typedef struct Adf2dmsLzHistory
{
    const uint8_t* window;
    size_t window_index;
} Adf2dmsLzHistory;

typedef struct Adf2dmsLzSearchConfig
{
    size_t window_size;
    size_t window_mask;
    size_t min_match;
    size_t max_match;
    size_t hash_size;
    size_t max_chain;
} Adf2dmsLzSearchConfig;

typedef struct Adf2dmsLzMatchCandidate
{
    size_t length;
    uint16_t distance_code;
} Adf2dmsLzMatchCandidate;

uint32_t adf2dms_lz_hash_bytes(uint8_t a,
                               uint8_t b,
                               uint8_t c,
                               size_t hash_size);
uint8_t adf2dms_lz_known_byte(const uint8_t* input,
                              size_t input_base,
                              const Adf2dmsLzHistory* history,
                              size_t absolute_position);
void adf2dms_lz_insert_position(const uint8_t* input,
                                size_t input_base,
                                const Adf2dmsLzHistory* history,
                                size_t absolute_position,
                                const Adf2dmsLzSearchConfig* config,
                                int32_t* head,
                                int32_t* prev);
size_t adf2dms_lz_simulated_match_length(const uint8_t* input,
                                         size_t input_length,
                                         const Adf2dmsLzHistory* history,
                                         size_t offset,
                                         size_t candidate_absolute_position,
                                         const Adf2dmsLzSearchConfig* config);
void adf2dms_lz_find_match_candidates(const uint8_t* input,
                                      size_t input_length,
                                      const Adf2dmsLzHistory* history,
                                      size_t offset,
                                      const Adf2dmsLzSearchConfig* config,
                                      const int32_t* head,
                                      const int32_t* prev,
                                      Adf2dmsLzMatchCandidate* candidates,
                                      size_t candidate_capacity,
                                      size_t* candidate_count);
void adf2dms_lz_find_best_match(const uint8_t* input,
                                size_t input_length,
                                const Adf2dmsLzHistory* history,
                                size_t offset,
                                const Adf2dmsLzSearchConfig* config,
                                const int32_t* head,
                                const int32_t* prev,
                                size_t* best_length,
                                uint16_t* best_distance_code);

#endif