#ifndef ADF2DMS_ADF_BITMAP_H
#define ADF2DMS_ADF_BITMAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Adf2dmsCylinderUsage
{
    bool* used_cylinders;
    size_t cylinder_count;
    bool set_nozero;
    bool selective;
    char reason[128];
} Adf2dmsCylinderUsage;

void adf2dms_cylinder_usage_init(Adf2dmsCylinderUsage* usage);
void adf2dms_cylinder_usage_free(Adf2dmsCylinderUsage* usage);
bool adf2dms_analyze_adf_cylinder_usage(const uint8_t* adf_data,
                                        size_t adf_length,
                                        bool force_nozero,
                                        Adf2dmsCylinderUsage* usage,
                                        char* error,
                                        size_t error_size);

#endif