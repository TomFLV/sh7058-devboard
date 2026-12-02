#ifndef AUD_H
#define AUD_H
#include <stdint.h>
#include <stdbool.h>
int aud_reset(void);
int aud_read(int size, uint32_t addr, uint32_t *val);
int aud_write(int size, uint32_t addr, uint32_t val);
int jtag_idcode(uint32_t *id);
int jtag_shift(bool ir, int nbits, const uint8_t *in, uint8_t *outb);
#endif
