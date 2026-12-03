/* shdev: SH7058 dev board rev D debug/dump engine (RP2350B).
 * CDC0 = command protocol (PROTOCOL.md), CDC1 = raw UART bridge to SCI1. */
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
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
#define TX_STALL_MS 2000u                /* host accepted nothing for this long: give up on the reply */

/* Set when the host stops draining the control port. Output is then dropped (and long operations abort, see
 * board_host_stalled) until the next command line arrives, so the firmware can never hang in a write with the
 * address bus driven. */
static bool tx_stalled;

bool board_host_stalled(void) { return tx_stalled; }

static bool cdc_write_all(const char *p, size_t n) {
    uint32_t last = to_ms_since_boot(get_absolute_time());
    while (n) {
        uint32_t w = tud_cdc_n_write(CMD_ITF, p, n);
        uint32_t now = to_ms_since_boot(get_absolute_time());
        if (w) { p += w; n -= w; last = now; continue; }
        if (!tud_mounted() || now - last > TX_STALL_MS) return false;
        tud_cdc_n_write_flush(CMD_ITF);
        board_yield();
    }
    return true;
}

static void out_line(const char *s) {
    if (tx_stalled) return;
    if (!cdc_write_all(s, strlen(s)) || !cdc_write_all("\r\n", 2)) {
        tx_stalled = true;
        tud_cdc_n_write_clear(CMD_ITF);           /* drop the half-sent line; the host resynchronises */
    }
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
             clk_selection(), proto_arm_state(), board_reset_is_risky(),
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
    int rc = board_reset_cycle(20, true);
    if (rc) clk_select(old);
    return rc;
}
static int op_reset(uint32_t ms) { return board_reset_cycle(ms, true); }
static uint32_t op_now(void) { return to_ms_since_boot(get_absolute_time()); }

static const proto_ops OPS = {
    .status = op_status, .clk = op_clk, .reset = op_reset, .read = prom_read, .erase = prom_erase,
    .prog = prom_prog, .fstatus = prom_fstatus, .aud_reset = aud_reset, .aud_read = aud_read,
    .aud_write = aud_write, .jtag_idcode = jtag_idcode, .jtag_shift = jtag_shift, .baud = bridge_baud,
    .now_ms = op_now,
};

int main(void) {
    board_init();                                 /* safe idle levels; RST_DRV not asserted */
    set_sys_clock_khz(120000, true);              /* 10 MHz = /12, 6 MHz = /20, both exact */
    clk_init();
    bridge_init(9600);
    proto_init(&OPS);
    tusb_init();
    /* Boot reset. The RP2350 cannot tell a power-on from an RP2350-only restart (reflash, watchdog, RUN pin) in
     * a way this firmware can rely on, and after a restart the SH7058 may be running - possibly writing its own
     * flash with FWE high. So the rule is the same for every boot: reset the SH7058 only when the switches say
     * that is safe. Otherwise RST_DRV is never asserted, the clock is restored at once, and the mode stays
     * unlatched (every bus/AUD/JTAG operation refuses) until the host sends an armed `reset`. */
    if (board_reset_cycle(20, false)) {
        clk_set_hz(clk_wanted_hz(board_mode_stable()));
        board_reset_release();
    }

    static char line[PROTO_MAXLINE + 1];
    size_t len = 0;
    bool overflow = false, was_connected = false;
    uint32_t last_auto = 0;
    while (true) {
        board_yield();
        bool connected = tud_mounted() && tud_cdc_n_connected(CMD_ITF);
        if (was_connected && !connected) proto_disarm();          /* an arm never outlives its host session */
        was_connected = connected;
        while (tud_cdc_n_available(CMD_ITF)) {
            char c = (char)tud_cdc_n_read_char(CMD_ITF);
            if (c == '\n' || c == '\r') {
                tx_stalled = false;                               /* a command arrived: the host is reading */
                if (len && !overflow) { line[len] = 0; proto_line(line, out_line); }
                else if (overflow) out_line("ERR 1 line too long");
                tud_cdc_n_write_flush(CMD_ITF);
                len = 0, overflow = false;
            } else if (len < PROTO_MAXLINE) line[len++] = c;
            else overflow = true;
        }
        uint32_t now = to_ms_since_boot(get_absolute_time());
        if (now - last_auto > 500) {
            last_auto = now;
            proto_poll();                                         /* expire a stale arm */
            /* auto clock: follow the switches, but only through a reset cycle, which refuses when risky */
            if (!strcmp(clk_selection(), "auto")) {
                mode_reading r = board_mode_stable();
                if (r.bits >= 0 && clk_wanted_hz(r) != clk_hz()) board_reset_cycle(20, false);
            }
        }
    }
}
