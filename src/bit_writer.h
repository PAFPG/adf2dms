#ifndef ADF2DMS_BIT_WRITER_H
#define ADF2DMS_BIT_WRITER_H

#include <stdbool.h>
#include <stdint.h>

#include "buffer.h"

typedef struct Adf2dmsBitWriter
{
    ByteBuffer* buffer;
    uint8_t current_byte;
    uint8_t bit_count;
} Adf2dmsBitWriter;

void adf2dms_bit_writer_init(Adf2dmsBitWriter* writer, ByteBuffer* buffer);
bool adf2dms_bit_writer_flush(Adf2dmsBitWriter* writer);
bool adf2dms_bit_writer_append_bits(Adf2dmsBitWriter* writer,
                                    uint32_t value,
                                    uint8_t bit_count);
bool adf2dms_bit_writer_finish(Adf2dmsBitWriter* writer,
                               bool pad_zero_on_byte_boundary);

#endif