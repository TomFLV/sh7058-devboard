#include "modesense.h"

/* Exact network (rev D): node <- Rsense_i <- source_i, where each source is 0 V or 3.3 V with a
 * state-dependent source resistance from the board straps:
 *   FWE: high = J9 shunt to +3V3 (0 R)        low  = R8 10k pull-down
 *   MD2: high = R5 10k pull-up                low  = SW1 to GND (0 R)
 *   MD1: high = R6 10k pull-up                low  = SW1 to GND (0 R)
 *   MD0: high = SW1 to +3V3 (0 R)             low  = R7 10k pull-down
 * ADC_AVDD is the same +3V3 rail, so the result is ratiometric. Index 0 = MD0 ... 3 = FWE. */
static const double RS[4] = {806e3, 402e3, 200e3, 100e3};
static const double RSRC_HI[4] = {0, 10e3, 10e3, 0};
static const double RSRC_LO[4] = {10e3, 0, 0, 10e3};

uint16_t modesense_expected(int bits) {
    double num = 0, den = 0;
    for (int i = 0; i < 4; i++) {
        int hi = (bits >> i) & 1;
        double g = 1.0 / (RS[i] + (hi ? RSRC_HI[i] : RSRC_LO[i]));
        den += g;
        if (hi) num += g;
    }
    return (uint16_t)(4095.0 * num / den + 0.5);
}

static enum sh_mode classify(int bits) {
    switch (bits) {          /* FWE MD2 MD1 MD0 (REWORK_PLAN.md mode table) */
    case 0x6: return MODE_RUN;      /* 0110 mode 2, flash locked */
    case 0x3: return MODE_PROM;     /* 0011 programmer mode, read only */
    case 0xB: return MODE_PROM;     /* 1011 programmer mode, FWE high: program/erase possible */
    case 0xE: return MODE_UPRG;     /* 1110 mode 6 */
    case 0x8: return MODE_UBOOT;    /* 1000 mode 8 */
    case 0xC: return MODE_BOOT;     /* 1100 mode 4: Renesas boot, host erases all */
    default:  return MODE_OTHER;
    }
}

mode_reading modesense_decode(uint16_t adc12) {
    mode_reading r = {-1, MODE_UNKNOWN, -1, 0x7fff};
    for (int b = 0; b < 16; b++) {
        int d = (int)adc12 - (int)modesense_expected(b);
        if (d < 0) d = -d;
        if (d < r.err) { r.err = d; r.bits = b; }
    }
    if (r.err > MODESENSE_TOL) { r.bits = -1; return r; }
    r.fwe = (r.bits >> 3) & 1;
    r.mode = classify(r.bits);
    return r;
}

const char *mode_name(enum sh_mode m) {
    static const char *n[] = {"UNKNOWN", "RUN", "PROM", "UPRG", "UBOOT", "BOOT", "OTHER"};
    return n[m];
}
