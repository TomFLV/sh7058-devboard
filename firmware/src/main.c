/* shdev: SH7058 dev board rev D debug/dump engine (RP2350B).
 * CDC0 = command protocol (PROTOCOL.md), CDC1 = raw UART bridge to SCI1. */
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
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

static int op_status(out_fn out) {
    uint16_t adc = board_mode_adc();
    mode_reading r = modesense_decode(adc);
    char b[200], bits[5] = "????";
    if (r.bits >= 0)
        for (int i = 0; i < 4; i++) bits[i] = (r.bits >> (3 - i)) & 1 ? '1' : '0';
    snprintf(b, sizeof b, "OK mode=%s bits=%s fwe=%d adc=%u err=%d clk=%lu clksel=%s armed=%d uptime_ms=%lu",
             mode_name(r.mode), bits, r.fwe, adc, r.err, (unsigned long)clk_hz(), clk_selection(),
             proto_armed(), (unsigned long)to_ms_since_boot(get_absolute_time()));
    out(b);
    return 0;
}
static int op_clk(const char *s) {
    if (clk_select(s)) return E_ARGS;
    board_reset_pulse(20);                         /* never leave the CPU running on a changed clock */
    return 0;
}
static int op_reset(uint32_t ms) { board_reset_pulse(ms); return 0; }
static uint32_t op_now(void) { return to_ms_since_boot(get_absolute_time()); }

static const proto_ops OPS = {
    .status = op_status, .clk = op_clk, .reset = op_reset, .read = prom_read, .erase = prom_erase,
    .prog = prom_prog, .fstatus = prom_fstatus, .aud_reset = aud_reset, .aud_read = aud_read,
    .aud_write = aud_write, .jtag_idcode = jtag_idcode, .jtag_shift = jtag_shift, .baud = bridge_baud,
    .now_ms = op_now,
};

int main(void) {
    set_sys_clock_khz(120000, true);              /* 10 MHz = /12, 6 MHz = /20, both exact */
    board_init();                                 /* all CPU-facing pins high-Z first */
    clk_init();
    clk_auto_apply();                             /* EXTAL running before RES is released */
    board_reset_pulse(20);                        /* clean power-on-style reset on the new clock */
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
        if (now - last_auto > 500) {              /* switches are only changed with power off, */
            last_auto = now;                      /* but re-check in case auto was re-selected */
            if (!strcmp(clk_selection(), "auto")) {
                uint32_t before = clk_hz();
                clk_auto_apply();
                if (clk_hz() != before) board_reset_pulse(20);
            }
        }
    }
}
