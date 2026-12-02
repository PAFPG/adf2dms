#include "adf_bitmap.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum
{
    ADF_BLOCK_SIZE = 512,
    ADF_DD_BLOCK_COUNT = 1760,
    ADF_DD_ROOT_BLOCK = 880,
    ADF_BLOCKS_PER_CYLINDER = 22,
    ADF_ROOT_BM_FLAG_OFFSET = 312,
    ADF_ROOT_BM_PAGES_OFFSET = 316,
    ADF_CHECKSUM_OFFSET = 20,
    ADF_BITMAP_MAP_OFFSET = 4,
    ADF_BITMAP_VALID = 0xFFFFFFFFu
};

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

static uint32_t read_u32_be(const uint8_t* data) {
    return ((uint32_t)data[0] << 24u) | ((uint32_t)data[1] << 16u)
           | ((uint32_t)data[2] << 8u) | (uint32_t)data[3];
}

static uint32_t adf_block_checksum(const uint8_t* block) {
    uint32_t sum;
    size_t index;

    sum = 0u;
    for (index = 0u; index < ADF_BLOCK_SIZE; index += 4u) {
        if (index == ADF_CHECKSUM_OFFSET) {
            continue;
        }
        sum += read_u32_be(block + index);
    }

    return (uint32_t)(0u - sum);
}

static bool bitmap_bit_is_free(const uint8_t* bitmap_block, uint32_t block) {
    uint32_t bit_index;
    uint32_t long_index;
    uint32_t bit_in_long;
    uint32_t value;

    bit_index = block - 2u;
    long_index = bit_index / 32u;
    bit_in_long = bit_index % 32u;
    value = read_u32_be(bitmap_block + ADF_BITMAP_MAP_OFFSET + long_index * 4u);
    return ((value >> bit_in_long) & 1u) != 0u;
}

void adf2dms_cylinder_usage_init(Adf2dmsCylinderUsage* usage) {
    usage->used_cylinders = NULL;
    usage->cylinder_count = 0u;
    usage->set_nozero = false;
    usage->selective = false;
    usage->reason[0] = '\0';
}

void adf2dms_cylinder_usage_free(Adf2dmsCylinderUsage* usage) {
    free(usage->used_cylinders);
    adf2dms_cylinder_usage_init(usage);
}

bool adf2dms_analyze_adf_cylinder_usage(const uint8_t* adf_data,
                                        size_t adf_length,
                                        bool force_nozero,
                                        Adf2dmsCylinderUsage* usage,
                                        char* error,
                                        size_t error_size) {
    const uint8_t* root_block;
    const uint8_t* bitmap_block;
    uint32_t bm_flag;
    uint32_t bm_page0;
    size_t cylinder_count;
    size_t block;

    adf2dms_cylinder_usage_init(usage);

    if ((adf_length % (ADF_BLOCK_SIZE * ADF_BLOCKS_PER_CYLINDER)) != 0u) {
        set_error_message(error, error_size,
                          "ADF length is not aligned to a full Amiga cylinder");
        return false;
    }

    cylinder_count = adf_length / (ADF_BLOCK_SIZE * ADF_BLOCKS_PER_CYLINDER);
    usage->cylinder_count = cylinder_count;
    usage->used_cylinders = (bool*)malloc(sizeof(bool) * cylinder_count);
    if (usage->used_cylinders == NULL) {
        set_error_message(error, error_size,
                          "Out of memory while allocating cylinder-usage map");
        return false;
    }

    memset(usage->used_cylinders, 1, sizeof(bool) * cylinder_count);

    if (force_nozero) {
        usage->set_nozero = true;
        return true;
    }

    if (adf_length != (size_t)ADF_DD_BLOCK_COUNT * ADF_BLOCK_SIZE) {
        usage->set_nozero = true;
        (void)snprintf(usage->reason, sizeof(usage->reason),
                       "non-standard ADF size, keeping all cylinders");
        return true;
    }

    root_block = adf_data + (size_t)ADF_DD_ROOT_BLOCK * ADF_BLOCK_SIZE;
    bm_flag = read_u32_be(root_block + ADF_ROOT_BM_FLAG_OFFSET);
    if (bm_flag != ADF_BITMAP_VALID) {
        usage->set_nozero = true;
        (void)snprintf(usage->reason, sizeof(usage->reason),
                       "root block bitmap flag is invalid");
        return true;
    }

    bm_page0 = read_u32_be(root_block + ADF_ROOT_BM_PAGES_OFFSET);
    if (bm_page0 < 2 || bm_page0 >= ADF_DD_BLOCK_COUNT) {
        usage->set_nozero = true;
        (void)snprintf(usage->reason, sizeof(usage->reason),
                       "bitmap block pointer is out of range");
        return true;
    }

    if (adf_block_checksum(root_block)
        != read_u32_be(root_block + ADF_CHECKSUM_OFFSET)) {
        usage->set_nozero = true;
        (void)snprintf(usage->reason, sizeof(usage->reason),
                       "root block checksum is invalid");
        return true;
    }

    bitmap_block = adf_data + (size_t)bm_page0 * ADF_BLOCK_SIZE;
    if (adf_block_checksum(bitmap_block)
        != read_u32_be(bitmap_block + ADF_CHECKSUM_OFFSET)) {
        usage->set_nozero = true;
        (void)snprintf(usage->reason, sizeof(usage->reason),
                       "bitmap block checksum is invalid");
        return true;
    }

    memset(usage->used_cylinders, 0, sizeof(bool) * cylinder_count);
    usage->used_cylinders[0] = true;

    for (block = 2u; block < ADF_DD_BLOCK_COUNT; ++block) {
        if (!bitmap_bit_is_free(bitmap_block, (uint32_t)block)) {
            usage->used_cylinders[block / ADF_BLOCKS_PER_CYLINDER] = true;
        }
    }

    usage->selective = true;
    (void)snprintf(usage->reason, sizeof(usage->reason),
                   "using AmigaDOS bitmap from block %u",
                   (unsigned int)bm_page0);
    return true;
}