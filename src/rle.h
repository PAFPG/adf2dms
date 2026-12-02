#ifndef ADF2DMS_RLE_H
#define ADF2DMS_RLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "buffer.h"

bool adf2dms_rle_compress(const uint8_t* input,
                          size_t input_length,
                          ByteBuffer* output);

#endif
