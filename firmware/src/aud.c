/* AUD RAM-monitor mode, HW manual section 20.4 (AUDMD is pulled high on the board).
 * Input frame while AUDSYNC is low: 0000, DIR (1 W SS), A3-A0 ... A31-A28, [D3-D0 ... ] (low nibble first).
 * Then the host releases AUDATA; the AUD returns 0000 (not ready) until 0001 (ready, bit2 = bus error,
 * bit1 = command error). For reads, data (low nibble first) follows once AUDSYNC is negated.
 * The host supplies AUDCK (<= 10 MHz); we run about 0.5 MHz.
 * UNVERIFIED ON HARDWARE: which AUDCK edge latches/changes AUDATA, and how many Ready nibbles
 * appear after AUDSYNC is negated (Fig 20.5 shows three). Both are constants below. */
#include "aud.h"
#include "board.h"
#include "proto.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"

#define AUD_HALF_US     1
#define AUD_READY_MAX   20000      /* clocks to wait for Ready */
#define AUD_SKIP_AFTER_SYNC 1      /* Ready nibbles still seen after AUDSYNC negation (Fig 20.5) */

static bool aud_up;
#define MASK_DATA (0xFull << PIN_AUDATA0)

static int check_user_mode(void) {
    mode_reading r = board_mode_stable();
    if (!(r.mode == MODE_RUN || r.mode == MODE_UPRG || r.mode == MODE_UBOOT)) return E_MODE;
    if (clk_hz() == 0) return E_CLOCK;     /* AUD needs the CPU running */
    return 0;
}

static void data_out(void) { gpio_set_dir_out_masked64(MASK_DATA); }
static void data_in(void) {
    for (uint p = PIN_AUDATA0; p < PIN_AUDATA0 + 4; p++) gpio_set_input_enabled(p, true);
    gpio_set_dir_in_masked64(MASK_DATA);
}
static inline void put_nib(uint8_t n) { gpio_put_masked64(MASK_DATA, (uint64_t)(n & 0xF) << PIN_AUDATA0); }
static inline uint8_t get_nib(void) { return (uint8_t)((gpio_get_all64() >> PIN_AUDATA0) & 0xF); }

/* host changes data while AUDCK is low; AUD samples on the rising edge */
static void clk_out_nib(uint8_t n) {
    put_nib(n);
    busy_wait_us(AUD_HALF_US);
    gpio_put(PIN_AUDCK, 1);
    busy_wait_us(AUD_HALF_US);
    gpio_put(PIN_AUDCK, 0);
}
/* AUD changes data after the falling edge; we sample just before the next rising edge */
static uint8_t clk_in_nib(void) {
    busy_wait_us(AUD_HALF_US);
    uint8_t n = get_nib();
    gpio_put(PIN_AUDCK, 1);
    busy_wait_us(AUD_HALF_US);
    gpio_put(PIN_AUDCK, 0);
    return n;
}

static void aud_pins_release(void) {
    board_release(MASK_AUD & ~(1ull << PIN_AUDRST));
    /* AUDRST: keep driven low (AUD held in reset) when not in use; the 100k does the same */
    gpio_put(PIN_AUDRST, 0);
    gpio_set_dir(PIN_AUDRST, GPIO_OUT);
}

int aud_reset(void) {
    int rc = check_user_mode();
    if (rc) return rc;
    gpio_put_masked64(MASK_AUD, 1ull << PIN_AUDSYNC);       /* CK low, SYNC high (negated), RST low */
    gpio_set_dir_out_masked64(MASK_AUD);
    for (int i = 0; i < 16; i++) clk_out_nib(0);
    gpio_put(PIN_AUDRST, 1);                                  /* AUDMD already settled high */
    for (int i = 0; i < 64; i++) clk_out_nib(0);
    aud_up = true;
    return 0;
}

static int frame(bool write, int size, uint32_t addr, uint32_t wval, uint32_t *rval) {
    int rc = check_user_mode();
    if (rc) return rc;
    if (!aud_up && (rc = aud_reset())) return rc;
    if ((size == 2 && (addr & 1)) || (size == 4 && (addr & 3))) return E_ARGS;
    uint8_t ss = size == 1 ? 0 : size == 2 ? 1 : 2;
    data_out();
    gpio_put(PIN_AUDSYNC, 0);
    clk_out_nib(0x0);                                        /* spare 0000 */
    clk_out_nib(0x8 | (write ? 4 : 0) | ss);                 /* DIR */
    for (int i = 0; i < 8; i++) clk_out_nib((addr >> (4 * i)) & 0xF);
    if (write)
        for (int i = 0; i < 2 * size; i++) clk_out_nib((wval >> (4 * i)) & 0xF);
    data_in();                                               /* input/output switchover */
    uint8_t n = 0;
    int k;
    for (k = 0; k < AUD_READY_MAX; k++) {
        n = clk_in_nib();
        if (n & 1) break;
        if ((k & 1023) == 1023) board_yield();
    }
    if (k == AUD_READY_MAX) { gpio_put(PIN_AUDSYNC, 1); aud_pins_release(); aud_up = false; return E_AUD; }
    if (n & 2) rc = E_ARGS;
    else if (n & 4) rc = E_BUSERR;
    gpio_put(PIN_AUDSYNC, 1);                                /* negate: data output starts */
    if (!rc && !write) {
        for (int i = 0; i < AUD_SKIP_AFTER_SYNC; i++) clk_in_nib();
        uint32_t v = 0;
        for (int i = 0; i < 2 * size; i++) v |= (uint32_t)clk_in_nib() << (4 * i);
        *rval = v;
    }
    for (int i = 0; i < 4; i++) clk_in_nib();
    data_out();
    put_nib(0);
    return rc;
}

int aud_read(int size, uint32_t addr, uint32_t *val) { return frame(false, size, addr, 0, val); }
int aud_write(int size, uint32_t addr, uint32_t val) { uint32_t d; return frame(true, size, addr, val, &d); }

/* ---------------- H-UDI (JTAG), section 19: IDCODE (expected H'001D200F) + raw shift ---------------- */
static void tck(void) { busy_wait_us(1); gpio_put(PIN_TCK, 1); busy_wait_us(1); gpio_put(PIN_TCK, 0); }
static void tms(int v) { gpio_put(PIN_TMS, v); tck(); }

static void jtag_begin(void) {
    gpio_put_masked64((1ull << PIN_TCK) | (1ull << PIN_TMS) | (1ull << PIN_TDI) | (1ull << PIN_TRST),
                      (1ull << PIN_TMS));
    gpio_set_dir_out_masked64((1ull << PIN_TCK) | (1ull << PIN_TMS) | (1ull << PIN_TDI) | (1ull << PIN_TRST));
    gpio_set_input_enabled(PIN_TDO, true);
    busy_wait_us(10);
    gpio_put(PIN_TRST, 1);                                   /* release TAP reset */
    for (int i = 0; i < 6; i++) tms(1);                      /* Test-Logic-Reset */
    tms(0);                                                  /* Run-Test/Idle */
}

static void jtag_end(void) {
    gpio_put(PIN_TRST, 0);                                   /* manual 19.6: TRST low at reset */
    busy_wait_us(10);
    board_release((1ull << PIN_TCK) | (1ull << PIN_TMS) | (1ull << PIN_TDI) | (1ull << PIN_TRST));
    gpio_set_input_enabled(PIN_TDO, true);                   /* board 10k keeps TRST low */
}

/* from Run-Test/Idle: shift nbits LSB first, end in Run-Test/Idle */
static void shift(bool ir, int nbits, const uint8_t *in, uint8_t *outb) {
    tms(1);                                                  /* Select-DR */
    if (ir) tms(1);                                          /* Select-IR */
    tms(0);                                                  /* Capture */
    tms(0);                                                  /* Shift */
    for (int i = 0; i < nbits; i++) {
        gpio_put(PIN_TDI, in ? (in[i / 8] >> (i % 8)) & 1 : 0);
        gpio_put(PIN_TMS, i == nbits - 1);                   /* last bit -> Exit1 */
        busy_wait_us(1);
        if (outb && gpio_get(PIN_TDO)) outb[i / 8] |= 1u << (i % 8);
        tck();
    }
    tms(1);                                                  /* Update */
    tms(0);                                                  /* Run-Test/Idle */
}

int jtag_idcode(uint32_t *id) {
    uint8_t ob[4] = {0};
    jtag_begin();                    /* after Test-Logic-Reset SDIR = IDCODE (Table 19.4 initial value) */
    shift(false, 32, NULL, ob);
    jtag_end();
    *id = ob[0] | ob[1] << 8 | ob[2] << 16 | (uint32_t)ob[3] << 24;
    return 0;
}

int jtag_shift(bool ir, int nbits, const uint8_t *in, uint8_t *outb) {
    jtag_begin();
    shift(ir, nbits, in, outb);
    jtag_end();
    return 0;
}
