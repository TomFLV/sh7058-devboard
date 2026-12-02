/* MODE_SENSE (GPIO46/ADC6): FWE via 100k, MD2 via 200k, MD1 via 402k, MD0 via 806k into one node
 * (+10 nF). V/3.3 = sum(bit*G)/sum(G). Pure math: also compiled into the host unit test. */
#ifndef MODESENSE_H
#define MODESENSE_H
#include <stdint.h>

enum sh_mode { MODE_UNKNOWN = 0, MODE_RUN, MODE_PROM, MODE_UPRG, MODE_UBOOT, MODE_BOOT, MODE_OTHER };

typedef struct {
    int bits;            /* FWE<<3 | MD2<<2 | MD1<<1 | MD0, or -1 when the reading is not near any code */
    enum sh_mode mode;
    int fwe;             /* -1 if unknown */
    int err;             /* distance (ADC counts) to the nearest expected code */
} mode_reading;

uint16_t modesense_expected(int bits);           /* ideal 12-bit ADC code for a bit pattern */
mode_reading modesense_decode(uint16_t adc12);
const char *mode_name(enum sh_mode m);
/* Codes are >= 218 counts apart (closest pair 0x7/0x8: 1970 vs 2188). Accepting only readings within 80 counts
 * of a code means a WRONG decode needs an error >= 218 - 80 = 138 counts; the worst-case budget in
 * modesense.c is ~105 counts, so the failure mode at the limits is UNKNOWN (refuse), never a wrong mode. */
#define MODESENSE_TOL 80
#endif
