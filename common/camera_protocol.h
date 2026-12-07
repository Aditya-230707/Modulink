#pragma once
#include <stddef.h>
#include <stdint.h>

#define ML_CAM_MAX_JPEG (128u * 1024u)
#define ML_CAM_CHUNK 1024u
#define ML_CAM_B64_MAX (4u * ((ML_CAM_CHUNK + 2u) / 3u))
#define ML_CAM_LINE_CAP (ML_CAM_B64_MAX + 80u)
#define ML_CAM_WIDTH 320
#define ML_CAM_HEIGHT 240

/* Standard CRC-32/ISO-HDLC; calculated over the original JPEG bytes. */
static inline uint32_t ml_cam_crc32(const uint8_t *p, size_t n)
{
    uint32_t crc = UINT32_MAX;
    while (n--) {
        crc ^= *p++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
