#ifndef ADF2DMS_ENCODER_H
#define ADF2DMS_ENCODER_H

#include <stdbool.h>
#include <stddef.h>

#include "adf2dms.h"

typedef struct Adf2dmsEncodeResult
{
    size_t input_size;
    size_t output_size;
} Adf2dmsEncodeResult;

bool adf2dms_encode(const Adf2dmsOptions* options,
                    Adf2dmsEncodeResult* result,
                    char* error,
                    size_t error_size);
void adf2dms_cleanup_runtime(void);

#endif
