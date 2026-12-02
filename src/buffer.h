#ifndef ADF2DMS_BUFFER_H
#define ADF2DMS_BUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct ByteBuffer
{
    uint8_t* data;
    size_t length;
    size_t capacity;
} ByteBuffer;

void byte_buffer_init(ByteBuffer* buffer);
void byte_buffer_free(ByteBuffer* buffer);
bool byte_buffer_resize(ByteBuffer* buffer, size_t new_length);
bool byte_buffer_append(ByteBuffer* buffer, const void* data, size_t length);
bool byte_buffer_append_byte(ByteBuffer* buffer, uint8_t value);

#endif
