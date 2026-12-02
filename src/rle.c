#include "rle.h"

static size_t count_run_length(const uint8_t* input, size_t input_length) {
    size_t run_length;

    run_length = 1;
    while (run_length < input_length && input[run_length] == input[0]) {
        ++run_length;
    }

    return run_length;
}

static bool append_run(ByteBuffer* output, uint8_t value, size_t run_length) {
    uint8_t encoded[5];

    if (run_length == 1u && value == 0x90u) {
        encoded[0] = 0x90u;
        encoded[1] = 0x00u;
        return byte_buffer_append(output, encoded, 2u);
    }

    if (run_length < 255u) {
        encoded[0] = 0x90u;
        encoded[1] = (uint8_t)run_length;
        encoded[2] = value;
        return byte_buffer_append(output, encoded, 3u);
    }

    encoded[0] = 0x90u;
    encoded[1] = 0xFFu;
    encoded[2] = value;
    encoded[3] = (uint8_t)((run_length >> 8u) & 0xFFu);
    encoded[4] = (uint8_t)(run_length & 0xFFu);
    return byte_buffer_append(output, encoded, 5u);
}

static bool append_literals(ByteBuffer* output, uint8_t value, size_t count) {
    size_t index;

    for (index = 0; index < count; ++index) {
        if (!byte_buffer_append_byte(output, value)) {
            return false;
        }
    }

    return true;
}

bool adf2dms_rle_compress(const uint8_t* input,
                          size_t input_length,
                          ByteBuffer* output) {
    size_t offset;

    offset = 0;
    while (offset < input_length) {
        size_t run_length;
        uint8_t value;

        value = input[offset];
        run_length = count_run_length(input + offset, input_length - offset);

        if (value == 0x90u || run_length >= 3u) {
            if (!append_run(output, value, run_length)) {
                return false;
            }
        } else if (!append_literals(output, value, run_length)) {
            return false;
        }

        offset += run_length;
    }

    return true;
}
