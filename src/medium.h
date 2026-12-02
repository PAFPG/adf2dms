#ifndef ADF2DMS_MEDIUM_H
#define ADF2DMS_MEDIUM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "buffer.h"

typedef struct Adf2dmsMediumState
{
    uint8_t window[16384];
    uint16_t window_index;
} Adf2dmsMediumState;

void adf2dms_medium_state_init(Adf2dmsMediumState* state);
void adf2dms_medium_cleanup(void);
bool adf2dms_medium_compress_with_state(const uint8_t* input,
                                        size_t input_length,
                                        const Adf2dmsMediumState* initial_state,
                                        ByteBuffer* output,
                                        Adf2dmsMediumState* final_state);
bool adf2dms_medium_compress(const uint8_t* input,
                             size_t input_length,
                             ByteBuffer* output);

#endif