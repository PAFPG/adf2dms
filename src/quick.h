#ifndef ADF2DMS_QUICK_H
#define ADF2DMS_QUICK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "buffer.h"

typedef struct Adf2dmsQuickState
{
    uint8_t window[256];
    uint16_t window_index;
} Adf2dmsQuickState;

void adf2dms_quick_state_init(Adf2dmsQuickState* state);
bool adf2dms_quick_compress_with_state(const uint8_t* input,
                                       size_t input_length,
                                       const Adf2dmsQuickState* initial_state,
                                       ByteBuffer* output,
                                       Adf2dmsQuickState* final_state);

bool adf2dms_quick_compress(const uint8_t* input,
                            size_t input_length,
                            ByteBuffer* output);

#endif
