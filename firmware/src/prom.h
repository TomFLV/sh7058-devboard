#ifndef PROM_H
#define PROM_H
#include <stdint.h>
#include "proto.h"
int prom_read(int mat, uint32_t addr, uint32_t len, out_fn out, uint32_t *crc);
int prom_erase(int mat);
int prom_prog(int mat, uint32_t addr, const uint8_t page[128]);
int prom_fstatus(uint8_t *code);
#endif
