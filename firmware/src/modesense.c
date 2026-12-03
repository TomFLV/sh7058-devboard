#include "modesense.h"

/* Exact network (rev D): node <- Rsense_i <- source_i, where each source is 0 V or 3.3 V with a
 * state-dependent source resistance from the board straps:
 *   FWE: high = J9 shunt to +3V3 (0 R)        low  = R8 10k pull-down
 *   MD2: high = R5 10k pull-up                low  = SW1 to GND (0 R)
 *   MD1: high = R6 10k pull-up                low  = SW1 to GND (0 R)
 *   MD0: high = SW1 to +3V3 (0 R)             low  = R7 10k pull-down
 * ADC_AVDD is the same board +3V3 (Stamp XL LDO disabled), so the result is ratiometric. Index 0 = MD0 ... 3 = FWE.
 *
 * Error budget (worst case, all against the 53 kOhm Thevenin resistance of the node):
 *   - RP2350 pin input leakage IIN <= 1 uA (datasheet Table "Pin Input Leakage"):    +-53 mV = +-66 counts
 *   - ADC input impedance RIN_ADC >= 100 kOhm at 500 kS/s (Table 1685). That is a switched sample capacitor
 *     (~1/(100k * 500k) = 20 pF), not a DC load: each conversion shares charge with the 10 nF filter, which moves
 *     the node by <= 20p/10n = 0.2 % of (previous sample - node). The previous sample is the same node (only ADC6
 *     is ever converted) except the very first one, which is discarded (4 dummy reads). Budget +-0.2 % FS = +-8
 *     counts anyway. board_mode_adc() spaces the conversions about 22 us apart, so one burst lasts about 0.8 ms
 *     (longer than the node's tau of 0.53 ms) and the filter recovers between bursts.
 *   - 1 % sense resistors, 5 % strap resistors: about +-25 counts; ADC noise (ENOB 9) averaged: +-10 counts.
 *   Total <= ~110 counts < 138 (see MODESENSE_TOL): may read UNKNOWN at the extremes, never a wrong mode.
 *   Margin: simulation stays wrong-free up to ~1.3 uA leakage; at 3 uA (3x spec) wrong decodes DO occur.
 *   test/test_host.c simulates exactly this. */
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
