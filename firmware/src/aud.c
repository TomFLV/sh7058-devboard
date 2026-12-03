/* AUD RAM-monitor mode (HW manual 20.4; AUDMD pulled high on the board) and H-UDI JTAG (section 19).
 *
 * Shared reset: GPIO37 drives ~TRST directly AND AUDRST through U12, with a 1k pull-down. It is held LOW
 * (TAP + AUD in reset) except inside one AUD or JTAG operation; every command is a self-contained session that
 * ends with GPIO37 low, AUD_DIR low, AUDATA inputs, AUDCK low, AUDSYNC high.
 *
 * AUDATA direction (U13/U14 SN74LVC2T45, DIR = GPIO42, high = RP -> SH):
 *   to drive:   AUD_DIR high, wait, THEN GPIO33-36 outputs
 *   to receive: GPIO33-36 inputs FIRST, wait, THEN AUD_DIR low
 * so the RP and the translator never both drive GPIO33-36.
 *
 * AUD frame (20.4.2): AUDSYNC low; nibbles LSN first: 0000, DIR (1 W SS), A3-A0 ... A31-A28, [data]. Then the
 * AUD returns 0000 (not ready) ... 0001 (ready; bit2 bus error, bit1 command error); read data follows after
 * AUDSYNC is negated. AUDCK <= 10 MHz; we run ~250 kHz.
 * UNVERIFIED ON HARDWARE: which AUDCK edge latches/changes AUDATA (we change on falling, sample before rising),
 * the exact clock at which the AUD starts driving after the input frame (we turn around with AUDCK low and do not
 * clock during turnaround), and how many Ready nibbles follow AUDSYNC negation (Fig 20.5: AUD_SKIP_AFTER_SYNC). */
#include "aud.h"
#include "board.h"
#include "proto.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"

#define HALF_US             2          /* AUDCK and TCK half period: 250 kHz, far below Pphi (>= 6 MHz) */
#define AUD_READY_MAX       20000      /* clocks to wait for Ready */
#define AUD_SKIP_AFTER_SYNC 1
#define TRST_LOW_CLOCKS     25         /* 19.6: TRST low >= 20 TCK cycles (Table 27.16 tTRSW >= 20 tcyc) */

/* ------------------------------------------------------------------ shared */
static void half(void) { busy_wait_us(HALF_US); }

static void debug_idle(void) {
    gpio_put(PIN_TRST, 0);                                  /* TAP + AUD back in reset */
    gpio_set_dir_in_masked64(MASK_ADAT);                    /* AUDATA inputs FIRST ... */
    busy_wait_us(1);
    gpio_put(PIN_AUD_DIR, 0);                               /* ... then translator SH -> RP */
    board_hiz(MASK_ADAT);
    gpio_put(PIN_AUDCK, 0);
    gpio_put(PIN_AUDSYNC, 1);
    gpio_put(PIN_TCK, 0);
    gpio_put(PIN_TMS, 1);
    gpio_put(PIN_TDI, 1);
}

/* ------------------------------------------------------------------ AUD */
#define MASK_DATA MASK_ADAT
static void adat_drive(void) {                              /* RP -> SH */
    gpio_put(PIN_AUD_DIR, 1);
    busy_wait_us(1);
    gpio_put_masked64(MASK_DATA, 0);
    gpio_set_dir_out_masked64(MASK_DATA);
}
static void adat_receive(void) {                            /* SH -> RP */
    gpio_set_dir_in_masked64(MASK_DATA);
    for (uint p = PIN_AUDATA0; p < PIN_AUDATA0 + 4; p++) gpio_set_input_enabled(p, true);
    busy_wait_us(1);
    gpio_put(PIN_AUD_DIR, 0);
}
static inline void put_nib(uint8_t n) { gpio_put_masked64(MASK_DATA, (uint64_t)(n & 0xF) << PIN_AUDATA0); }
static inline uint8_t get_nib(void) { return (uint8_t)((gpio_get_all64() >> PIN_AUDATA0) & 0xF); }

static void clk_out_nib(uint8_t n) {        /* change while AUDCK low, AUD samples on the rising edge */
    put_nib(n);
    half();
    gpio_put(PIN_AUDCK, 1);
    half();
    gpio_put(PIN_AUDCK, 0);
}
static uint8_t clk_in_nib(void) {           /* AUD changes after the falling edge; sample before rising */
    half();
    uint8_t n = get_nib();
    gpio_put(PIN_AUDCK, 1);
    half();
    gpio_put(PIN_AUDCK, 0);
    return n;
}

static int aud_gate(bool write) {
    int rc = board_gate(NEED_AUD);
    if (rc) return rc;
    if (write && ((board_latched_bits() >> 3) & 1) && !proto_take_arm()) return E_NOTARMED;  /* FWE high: one arm per write */
    return 0;
}

/* AUD session start: AUD in reset gets clocks, then GPIO37 high (also releases the TAP: TMS held high keeps
 * it in Test-Logic-Reset). AUDATA stays SH -> RP until a frame needs it. */
static void aud_begin(void) {
    gpio_put(PIN_TMS, 1);
    gpio_put(PIN_AUDSYNC, 1);
    for (int i = 0; i < 16; i++) clk_in_nib();
    gpio_put(PIN_TRST, 1);
    for (int i = 0; i < 64; i++) clk_in_nib();
}

int aud_reset(void) {                        /* test that the session start works; leaves everything idle */
    int rc = aud_gate(false);
    if (rc) return rc;
    aud_begin();
    debug_idle();
    return 0;
}

static int frame(bool write, int size, uint32_t addr, uint32_t wval, uint32_t *rval) {
    if ((size == 2 && (addr & 1)) || (size == 4 && (addr & 3))) return E_ARGS;
    int rc = aud_gate(write);
    if (rc) return rc;
    aud_begin();
    uint8_t ss = size == 1 ? 0 : size == 2 ? 1 : 2;
    adat_drive();
    gpio_put(PIN_AUDSYNC, 0);
    clk_out_nib(0x0);                                        /* spare 0000 */
    clk_out_nib(0x8 | (write ? 4 : 0) | ss);                 /* DIR */
    for (int i = 0; i < 8; i++) clk_out_nib((addr >> (4 * i)) & 0xF);
    if (write)
        for (int i = 0; i < 2 * size; i++) clk_out_nib((wval >> (4 * i)) & 0xF);
    adat_receive();                                          /* input/output switchover, AUDCK low */
    uint8_t n = 0;
    int k;
    for (k = 0; k < AUD_READY_MAX; k++) {
        n = clk_in_nib();
        if (n) break;                                        /* not-ready is 0000; anything else ends the wait */
        if ((k & 1023) == 1023) board_yield();
    }
    /* Ready flag = 0 BE CE 1 (20.4.2). Any other nibble (bit 3 set, or bit 0 clear) is not an answer from the AUD:
     * with nothing driving, the SH7058 pull-ups read 1111. Report that as "no response", never as data. */
    if (k == AUD_READY_MAX || (n & 8) || !(n & 1)) rc = E_AUD;
    else if (n & 2) rc = E_ARGS;
    else if (n & 4) rc = E_BUSERR;
    gpio_put(PIN_AUDSYNC, 1);                                /* negate: data output starts */
    if (!rc && !write) {
        for (int i = 0; i < AUD_SKIP_AFTER_SYNC; i++) clk_in_nib();
        uint32_t v = 0;
        for (int i = 0; i < 2 * size; i++) v |= (uint32_t)clk_in_nib() << (4 * i);
        *rval = v;
    }
    for (int i = 0; i < 4; i++) clk_in_nib();
    debug_idle();                                            /* always: AUDRST/TRST low, AUD_DIR low */
    return rc;
}

int aud_read(int size, uint32_t addr, uint32_t *val) { return frame(false, size, addr, 0, val); }
int aud_write(int size, uint32_t addr, uint32_t val) { uint32_t d; return frame(true, size, addr, val, &d); }

/* ------------------------------------------------------------------ H-UDI JTAG: IDCODE (H'001D200F) + raw shift */
static void tck(void) { half(); gpio_put(PIN_TCK, 1); half(); gpio_put(PIN_TCK, 0); }   /* 50 % duty */
static void tms(int v) { gpio_put(PIN_TMS, v); tck(); }

static void jtag_begin(void) {
    gpio_set_input_enabled(PIN_TDO, true);
    gpio_put(PIN_TMS, 1);
    gpio_put(PIN_TDI, 1);
    for (int i = 0; i < TRST_LOW_CLOCKS; i++) tck();          /* TRST is low: >= 20 TCK cycles */
    gpio_put(PIN_TRST, 1);                                    /* release TAP (and AUD) */
    half();
    for (int i = 0; i < 6; i++) tms(1);                       /* Test-Logic-Reset: SDIR = IDCODE (19.5) */
    tms(0);                                                   /* Run-Test/Idle */
}

static void jtag_end(void) {
    for (int i = 0; i < 6; i++) tms(1);                       /* back to Test-Logic-Reset */
    debug_idle();                                             /* TRST low */
    for (int i = 0; i < TRST_LOW_CLOCKS; i++) tck();
    gpio_put(PIN_TMS, 1);
    board_hiz(1ull << PIN_TDO);
}

/* From Run-Test/Idle: shift nbits LSB first, end in Run-Test/Idle. TDO is updated on the falling edge for the
 * IEEE instructions (19.6) and sampled here before the rising edge. Shift-IR passes 32 bits: SDSR[0..15] then
 * SDIR[0..15]; the last four bits shifted in become TS0..TS3. */
static void shift(bool ir, int nbits, const uint8_t *in, uint8_t *outb) {
    tms(1);                                                  /* Select-DR */
    if (ir) tms(1);                                          /* Select-IR */
    tms(0);                                                  /* Capture */
    tms(0);                                                  /* Shift */
    for (int i = 0; i < nbits; i++) {
        gpio_put(PIN_TDI, in ? (in[i / 8] >> (i % 8)) & 1 : 1);
        gpio_put(PIN_TMS, i == nbits - 1);                   /* last bit -> Exit1 */
        half();
        if (outb && gpio_get(PIN_TDO)) outb[i / 8] |= 1u << (i % 8);
        gpio_put(PIN_TCK, 1);
        half();
        gpio_put(PIN_TCK, 0);
    }
    tms(1);                                                  /* Update */
    tms(0);                                                  /* Run-Test/Idle */
}

int jtag_idcode(uint32_t *id) {
    int rc = board_gate(NEED_JTAG);
    if (rc) return rc;
    uint8_t ob[4] = {0};
    jtag_begin();
    shift(false, 32, NULL, ob);
    jtag_end();
    *id = ob[0] | ob[1] << 8 | ob[2] << 16 | (uint32_t)ob[3] << 24;
    return 0;
}

/* The instruction allowlist (IDCODE/BYPASS/SAMPLE without arm) is enforced in proto.c before this is called. */
int jtag_shift(bool ir, int nbits, const uint8_t *in, uint8_t *outb) {
    int rc = board_gate(NEED_JTAG);
    if (rc) return rc;
    jtag_begin();
    shift(ir, nbits, in, outb);
    jtag_end();
    return 0;
}
