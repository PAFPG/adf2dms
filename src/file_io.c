#include "file_io.h"

#include <stdarg.h>
#include <stdio.h>

#ifdef _WIN32
#include <sys/stat.h>
#include <sys/types.h>

#define adf2dms_stat _stat64
#else
#include <sys/stat.h>
#define adf2dms_stat stat
#endif

static void set_error_message(char* error,
                              size_t error_size,
                              const char* format,
                              ...) {
    va_list args;

    if (error == NULL || error_size == 0u) {
        return;
    }

    va_start(args, format);
    (void)vsnprintf(error, error_size, format, args);
    va_end(args);
}

bool read_file_to_buffer(const char* path,
                         ByteBuffer* buffer,
                         char* error,
                         size_t error_size) {
    FILE* file;
    long file_size;
    size_t bytes_read;

    file = fopen(path, "rb");
    if (file == NULL) {
        set_error_message(error, error_size, "Could not open input file: %s",
                          path);
        return false;
    }

    if (fseek(file, 0L, SEEK_END) != 0) {
        fclose(file);
        set_error_message(error, error_size, "Could not seek in input file: %s",
                          path);
        return false;
    }

    file_size = ftell(file);
    if (file_size < 0) {
        fclose(file);
        set_error_message(error, error_size,
                          "Could not determine input file size: %s", path);
        return false;
    }

    if (fseek(file, 0L, SEEK_SET) != 0) {
        fclose(file);
        set_error_message(error, error_size, "Could not rewind input file: %s",
                          path);
        return false;
    }

    if (file_size > 0 && !byte_buffer_resize(buffer, (size_t)file_size)) {
        fclose(file);
        set_error_message(error, error_size,
                          "Out of memory while reading input file");
        return false;
    }

    bytes_read = fread(buffer->data, 1u, buffer->length, file);
    fclose(file);

    if (bytes_read != buffer->length) {
        set_error_message(error, error_size, "Could not read input file: %s",
                          path);
        return false;
    }

    return true;
}

bool write_buffer_to_file(const char* path,
                          const uint8_t* data,
                          size_t length,
                          char* error,
                          size_t error_size) {
    FILE* file;
    size_t bytes_written;

    file = fopen(path, "wb");
    if (file == NULL) {
        set_error_message(error, error_size, "Could not open output file: %s",
                          path);
        return false;
    }

    bytes_written = fwrite(data, 1u, length, file);
    fclose(file);

    if (bytes_written != length) {
        set_error_message(error, error_size, "Could not write output file: %s",
                          path);
        return false;
    }

    return true;
}

bool get_file_modification_time(const char* path,
                                uint32_t* mtime,
                                char* error,
                                size_t error_size) {
    struct adf2dms_stat file_info;

    if (adf2dms_stat(path, &file_info) != 0) {
        set_error_message(error, error_size, "Could not read file metadata: %s",
                          path);
        return false;
    }

    if (file_info.st_mtime < 0) {
        *mtime = 0u;
    } else {
        *mtime = (uint32_t)file_info.st_mtime;
    }

    return true;
}
