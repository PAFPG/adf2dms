#include "bit_writer.h"

void adf2dms_bit_writer_init(Adf2dmsBitWriter* writer, ByteBuffer* buffer) {
    writer->buffer = buffer;
    writer->current_byte = 0u;
    writer->bit_count = 0u;
}

bool adf2dms_bit_writer_flush(Adf2dmsBitWriter* writer) {
    if (writer->bit_count == 0u) {
        return true;
    }

    if (!byte_buffer_append_byte(writer->buffer, writer->current_byte)) {
        return false;
    }

    writer->current_byte = 0u;
    writer->bit_count = 0u;
    return true;
}

bool adf2dms_bit_writer_append_bits(Adf2dmsBitWriter* writer,
                                    uint32_t value,
                                    uint8_t bit_count) {
    uint8_t remaining;

    remaining = bit_count;
    while (remaining > 0u) {
        uint8_t shift;
        uint8_t bit;

        shift = (uint8_t)(remaining - 1u);
        bit = (uint8_t)((value >> shift) & 1u);
        writer->current_byte |= (uint8_t)(bit << (7u - writer->bit_count));
        writer->bit_count += 1u;
        remaining -= 1u;

        if (writer->bit_count == 8u && !adf2dms_bit_writer_flush(writer)) {
            return false;
        }
    }

    return true;
}

bool adf2dms_bit_writer_finish(Adf2dmsBitWriter* writer,
                               bool pad_zero_on_byte_boundary) {
    bool ended_on_byte_boundary;

    ended_on_byte_boundary = writer->bit_count == 0u;
    if (!adf2dms_bit_writer_flush(writer)) {
        return false;
    }

    if (pad_zero_on_byte_boundary && ended_on_byte_boundary
        && !byte_buffer_append_byte(writer->buffer, 0u)) {
        return false;
    }

    return true;
}