#ifndef ADF2DMS_LZ_POSITION_H
#define ADF2DMS_LZ_POSITION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern const uint8_t adf2dms_lz_d_code[256];
extern const uint8_t adf2dms_lz_d_len[256];

bool adf2dms_build_position_code_table(uint32_t** table,
                                       size_t min_match,
                                       size_t max_match);
bool adf2dms_build_deep_position_code_table(uint32_t** table);

#endif