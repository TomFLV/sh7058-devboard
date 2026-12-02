/* shdev: SH7058 dev board rev D debug/dump engine (RP2350B).
 * CDC0 = command protocol (PROTOCOL.md), CDC1 = raw UART bridge to SCI1. */
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/structs/powman.h"
#include "hardware/gpio.h"
#include "tusb.h"
#include "board.h"
#include "proto.h"
#include "prom.h"
#include "aud.h"

void bridge_init(uint32_t baud);
int bridge_baud(uint32_t baud);
void bridge_pump(void);

#define CMD_ITF 0

static void out_line(const char *s) {
    size_t n = strlen(s);
    const char *p = s;
    while (n) {                                   /* block until the host drains, keep USB alive */
        uint32_t w = tud_cdc_n_write(CMD_ITF, p, n);
        p += w, n -= w;
        if (n) { tud_cdc_n_write_flush(CMD_ITF); board_yield(); }
        if (!tud_cdc_n_connected(CMD_ITF)) return;
    }
    while (tud_cdc_n_write(CMD_ITF, "\r\n", 2) < 2) { tud_cdc_n_write_flush(CMD_ITF); board_yield(); }
}

static void bits_str(int b, char out[5]) {
    for (int i = 0; i < 4; i++) out[i] = b < 0 ? '?' : ((b >> (3 - i)) & 1 ? '1' : '0');
    out[4] = 0;
}

static int op_status(out_fn out) {
    uint16_t adc = board_mode_adc();
    mode_reading r = modesense_decode(adc);
    char b[260], bits[5], lb[5];
    bits_str(r.bits, bits);
    bits_str(board_latched_bits(), lb);
    int32_t rdy = board_ready_in_ms();
    snprintf(b, sizeof b,
             "OK mode=%s bits=%s fwe=%d adc=%u err=%d latched=%s ready_in_ms=%ld clk=%lu clksel=%s armed=%d "
             "reset_risky=%d uptime_ms=%lu",
             mode_name(r.mode), bits, r.fwe, adc, r.err, lb, (long)(rdy < 0 ? -1 : rdy), (unsigned long)clk_hz(),
             clk_selection(), proto_armed(), board_reset_is_risky(),
             (unsigned long)to_ms_since_boot(get_absolute_time()));
    out(b);
    return 0;
}

/* clk: record the selection, then reset-cycle (assert -> change -> wait -> release). Refused -> selection reverts. */
static int op_clk(const char *s) {
    char old[8];
    strncpy(old, clk_selection(), sizeof old);
    old[7] = 0;
    if (clk_select(s)) return E_ARGS;
    int rc = board_reset_cycle(20, false);
    if (rc) clk_select(old);
    return rc;
}
static int op_reset(uint32_t ms) { return board_reset_cycle(ms, false); }
static uint32_t op_now(void) { return to_ms_since_boot(get_absolute_time()); }

static const proto_ops OPS = {
    .status = op_status, .clk = op_clk, .reset = op_reset, .read = prom_read, .erase = prom_erase,
    .prog = prom_prog, .fstatus = prom_fstatus, .aud_reset = aud_reset, .aud_read = aud_read,
    .aud_write = aud_write, .jtag_idcode = jtag_idcode, .jtag_shift = jtag_shift, .baud = bridge_baud,
    .now_ms = op_now,
};

int main(void) {
    /* Was this a genuine power-on? Then +5V/MAX811 are still coming up and the SH7058 is in power-on reset, so
     * a boot reset is harmless whatever the switches say. After an RP2350-only reset (RUN pin, BOOTSEL reflash,
     * watchdog) the SH7058 may be running - possibly writing its own flash with FWE high - so only reset it when
     * that is not risky; otherwise leave the mode unlatched until the host sends an (armed) reset. */
    bool por = (powman_hw->chip_reset & (POWMAN_CHIP_RESET_HAD_POR_BITS | POWMAN_CHIP_RESET_HAD_BOR_BITS)) != 0;
    board_init();                                 /* RST_DRV high first: hold the SH7058 in reset */
    set_sys_clock_khz(120000, true);              /* 10 MHz = /12, 6 MHz = /20, both exact */
    clk_init();
    if (por || !board_reset_is_risky()) {
        board_reset_cycle(20, true);              /* clock chosen + running while RES is asserted */
    } else {
        clk_set_hz(clk_wanted_hz(board_mode_stable()));   /* restore the clock ASAP, no reset */
        gpio_put(PIN_RST, 0);
    }
    bridge_init(9600);
    proto_init(&OPS);
    tusb_init();

    static char line[PROTO_MAXLINE + 1];
    size_t len = 0;
    bool overflow = false;
    uint32_t last_auto = 0;
    while (true) {
        board_yield();
        while (tud_cdc_n_available(CMD_ITF)) {
            char c = (char)tud_cdc_n_read_char(CMD_ITF);
            if (c == '\n' || c == '\r') {
                if (len && !overflow) { line[len] = 0; proto_line(line, out_line); }
                else if (overflow) out_line("ERR 1 line too long");
                tud_cdc_n_write_flush(CMD_ITF);
                len = 0, overflow = false;
            } else if (len < PROTO_MAXLINE) line[len++] = c;
            else overflow = true;
        }
        uint32_t now = to_ms_since_boot(get_absolute_time());
        if (now - last_auto > 500) {              /* auto clock: follow the switches, but only via a */
            last_auto = now;                      /* reset cycle and never when a reset is risky */
            if (!strcmp(clk_selection(), "auto")) {
                mode_reading r = board_mode_stable();
                if (r.bits >= 0 && clk_wanted_hz(r) != clk_hz() && !board_reset_is_risky())
                    board_reset_cycle(20, false);
            }
        }
    }
}
