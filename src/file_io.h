#ifndef ADF2DMS_FILE_IO_H
#define ADF2DMS_FILE_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "buffer.h"

bool read_file_to_buffer(const char* path,
                         ByteBuffer* buffer,
                         char* error,
                         size_t error_size);
bool write_buffer_to_file(const char* path,
                          const uint8_t* data,
                          size_t length,
                          char* error,
                          size_t error_size);
bool get_file_modification_time(const char* path,
                                uint32_t* mtime,
                                char* error,
                                size_t error_size);

#endif
