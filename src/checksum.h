#ifndef ADF2DMS_CHECKSUM_H
#define ADF2DMS_CHECKSUM_H

#include <stddef.h>
#include <stdint.h>

uint16_t adf2dms_checksum16(const uint8_t* data, size_t length);
uint16_t adf2dms_crc16_arc(const uint8_t* data, size_t length);

#endif
