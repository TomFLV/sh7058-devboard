#ifndef CRC32_H
#define CRC32_H
#include <stdint.h>
#include <stddef.h>
uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n);   /* IEEE 802.3, start with 0 */
#endif
