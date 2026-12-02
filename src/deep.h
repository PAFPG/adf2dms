#ifndef ADF2DMS_DEEP_H
#define ADF2DMS_DEEP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "buffer.h"

enum
{
    ADF2DMS_DEEP_T = 627,
    ADF2DMS_DEEP_N_CHAR = 314
};

typedef struct Adf2dmsDeepState
{
    uint8_t window[16384];
    uint16_t window_index;
    uint16_t freq[ADF2DMS_DEEP_T + 1];
    uint16_t prnt[ADF2DMS_DEEP_T + ADF2DMS_DEEP_N_CHAR];
    uint16_t son[ADF2DMS_DEEP_T];
} Adf2dmsDeepState;

void adf2dms_deep_state_init(Adf2dmsDeepState* state);
void adf2dms_deep_cleanup(void);
bool adf2dms_deep_compress_with_state(const uint8_t* input,
                                      size_t input_length,
                                      const Adf2dmsDeepState* initial_state,
                                      ByteBuffer* output,
                                      Adf2dmsDeepState* final_state);
bool adf2dms_deep_compress(const uint8_t* input,
                           size_t input_length,
                           ByteBuffer* output);

#endif