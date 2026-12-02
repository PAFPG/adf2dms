#include "buffer.h"

#include <stdlib.h>
#include <string.h>

static bool byte_buffer_grow(ByteBuffer* buffer, size_t required_capacity) {
    size_t new_capacity;
    uint8_t* new_data;

    if (required_capacity <= buffer->capacity) {
        return true;
    }

    new_capacity = buffer->capacity == 0 ? 256u : buffer->capacity;
    while (new_capacity < required_capacity) {
        if (new_capacity > (SIZE_MAX / 2u)) {
            new_capacity = required_capacity;
            break;
        }
        new_capacity *= 2u;
    }

    new_data = (uint8_t*)realloc(buffer->data, new_capacity);
    if (new_data == NULL) {
        return false;
    }

    buffer->data = new_data;
    buffer->capacity = new_capacity;
    return true;
}

void byte_buffer_init(ByteBuffer* buffer) {
    buffer->data = NULL;
    buffer->length = 0;
    buffer->capacity = 0;
}

void byte_buffer_free(ByteBuffer* buffer) {
    if (buffer->data != NULL) {
        free(buffer->data);
    }
    byte_buffer_init(buffer);
}

bool byte_buffer_resize(ByteBuffer* buffer, size_t new_length) {
    if (!byte_buffer_grow(buffer, new_length)) {
        return false;
    }

    buffer->length = new_length;
    return true;
}

bool byte_buffer_append(ByteBuffer* buffer, const void* data, size_t length) {
    size_t required_capacity;

    if (length == 0) {
        return true;
    }

    if (buffer->length > (SIZE_MAX - length)) {
        return false;
    }

    required_capacity = buffer->length + length;
    if (!byte_buffer_grow(buffer, required_capacity)) {
        return false;
    }

    memcpy(buffer->data + buffer->length, data, length);
    buffer->length += length;
    return true;
}

bool byte_buffer_append_byte(ByteBuffer* buffer, uint8_t value) {
    return byte_buffer_append(buffer, &value, sizeof(value));
}
