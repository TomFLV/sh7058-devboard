/* SH7058 programmer (PROM) mode, HW manual 23.9 / 23.10.2.
 * The RP2350 drives A0-A19, D0-D7, CE/OE/WE ONLY inside these functions and ONLY after
 * MODE_SENSE decodes programmer mode (reads: FWE=0 exactly; program/erase: FWE=1 + 6 MHz + armed).
 * Everything is released back to high-Z inputs before returning.
 *
 * Timing (Tables 23.22-23.28, VCC 3.3 V): tnxtc >= 20 us between command cycles; twep >= 70 ns;
 * tds/tdh >= 50 ns; tacc <= 20 us; twsts/tests >= 1 ms before status polling; twrite <= 3000 ms;
 * terase <= 40000 ms; tosc1 30 ms + tbmv 10 ms after reset before the first command. */
#include <stdio.h>
#include "prom.h"
#include "board.h"
#include "crc32.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"

#define T_NXTC_US   20
#define T_ACC_US    21
#define T_POLL0_MS  2
#define T_WRITE_MS  3500
#define T_ERASE_MS  45000
#define T_SETUP_MS  45          /* tosc1 + tbmv after reset release */
#define CMD_READ_USER 0x00
#define CMD_READ_BOOT 0x05

static int check_mode(bool want_fwe) {
    mode_reading r = board_mode_stable();
    if (r.mode != MODE_PROM || r.fwe != (want_fwe ? 1 : 0)) return E_MODE;
    if (clk_hz() == 0) return E_CLOCK;
    if (want_fwe && clk_hz() != 6000000) return E_CLOCK;
    if (board_ms_since_reset() < T_SETUP_MS) sleep_ms(T_SETUP_MS);
    return 0;
}

static void bus_claim(void) {
    /* control lines idle high (CE/OE/WE inactive) before they become outputs */
    gpio_put_masked64(MASK_CTL | MASK_A, MASK_CTL);
    gpio_set_dir_out_masked64(MASK_CTL | MASK_A);
    for (uint p = PIN_D0; p < PIN_D0 + 8; p++) gpio_set_input_enabled(p, true);
    gpio_set_dir_in_masked64(MASK_D);
}

static void bus_release(void) {
    gpio_put_masked64(MASK_CTL, MASK_CTL);       /* deassert first */
    sleep_us(1);
    board_release(MASK_A | MASK_D | MASK_CTL);
}

static inline void set_addr(uint32_t a) { gpio_put_masked64(MASK_A, (uint64_t)(a & 0xFFFFF) << PIN_A0); }
static inline uint8_t get_data(void) { return (uint8_t)(gpio_get_all64() >> PIN_D0); }

/* One write cycle (command or data). Data latched on WE rising edge. */
static void write_cycle(uint32_t addr, uint8_t data, uint32_t gap_us) {
    set_addr(addr);
    gpio_put(PIN_OE, 1);
    gpio_put_masked64(MASK_D, (uint64_t)data << PIN_D0);
    gpio_set_dir_out_masked64(MASK_D);
    gpio_put(PIN_CE, 0);                 /* tces >= 0 */
    busy_wait_us(1);                     /* tds >= 50 ns */
    gpio_put(PIN_WE, 0);
    busy_wait_us(1);                     /* twep >= 70 ns (TXB0108 adds a few ns) */
    gpio_put(PIN_WE, 1);
    busy_wait_us(1);                     /* tdh >= 50 ns */
    gpio_set_dir_in_masked64(MASK_D);
    gpio_put(PIN_CE, 1);
    busy_wait_us(gap_us);
}

static uint8_t read_cycle(uint32_t addr) {
    set_addr(addr);
    gpio_put(PIN_CE, 0);
    gpio_put(PIN_OE, 0);
    busy_wait_us(T_ACC_US);
    uint8_t d = get_data();
    gpio_put(PIN_OE, 1);
    gpio_put(PIN_CE, 1);
    return d;
}

/* Poll I/O7 (busy -> 1) then judge I/O6 (Table 23.17). */
static int poll_end(uint32_t timeout_ms) {
    sleep_ms(T_POLL0_MS);
    absolute_time_t end = make_timeout_time_ms(timeout_ms);
    gpio_put(PIN_CE, 0);
    gpio_put(PIN_OE, 0);
    int rc = E_TIMEOUT;
    while (!time_reached(end)) {
        busy_wait_us(5);
        uint8_t s = get_data();
        if (s & 0x80) { rc = (s & 0x40) ? 0 : E_FLASH; break; }
        board_yield();
    }
    gpio_put(PIN_OE, 1);
    gpio_put(PIN_CE, 1);
    return rc;
}

int prom_read(int mat, uint32_t addr, uint32_t len, out_fn out, uint32_t *crc) {
    int rc = check_mode(false);
    if (rc) return rc;
    bus_claim();
    write_cycle(0, mat ? CMD_READ_BOOT : CMD_READ_USER, T_NXTC_US);   /* select the MAT */
    uint8_t line[32];
    char txt[8 + 2 + 2 + 64 + 1];
    uint32_t c = 0;
    for (uint32_t off = 0; off < len; off += 32) {
        uint32_t n = len - off < 32 ? len - off : 32;
        for (uint32_t i = 0; i < n; i++) line[i] = read_cycle(addr + off + i);
        c = crc32_update(c, line, n);
        int k = snprintf(txt, sizeof txt, "D %08lx ", (unsigned long)(addr + off));
        for (uint32_t i = 0; i < n; i++) k += snprintf(txt + k, sizeof txt - k, "%02x", line[i]);
        out(txt);
        board_yield();                                /* keep USB serviced during the ~21 s pass */
        if ((off & 0xFFF) == 0xFE0) {                 /* every 4 KB: switches still in PROM, FWE off? */
            mode_reading r = board_mode_stable();
            if (r.mode != MODE_PROM || r.fwe != 0) { bus_release(); return E_MODE; }
        }
    }
    bus_release();
    *crc = c;
    return 0;
}

int prom_erase(int mat) {
    int rc = check_mode(true);
    if (rc) return rc;
    bus_claim();
    uint8_t cmd = mat ? 0x25 : 0x20;
    write_cycle(0, cmd, T_NXTC_US);
    write_cycle(0, cmd, 0);
    rc = poll_end(T_ERASE_MS);
    bus_release();
    return rc;
}

int prom_prog(int mat, uint32_t addr, const uint8_t page[128]) {
    if (addr & 0x7F) return E_ARGS;                  /* 23.9.4 (3): lower 7 bits must be 0 */
    int rc = check_mode(true);
    if (rc) return rc;
    bus_claim();
    write_cycle(0, mat ? 0x45 : 0x40, T_NXTC_US);   /* 1st cycle: command */
    for (int i = 0; i < 128; i++)                    /* 2nd..129th: address on 2nd, held after */
        write_cycle(addr, page[i], 2);
    rc = poll_end(T_WRITE_MS);
    bus_release();
    return rc;
}

int prom_fstatus(uint8_t *code) {
    mode_reading r = board_mode_stable();
    if (r.mode != MODE_PROM) return E_MODE;
    if (clk_hz() == 0) return E_CLOCK;
    bus_claim();
    write_cycle(0, 0x71, T_NXTC_US);
    write_cycle(0, 0x71, T_NXTC_US);
    *code = read_cycle(0);
    bus_release();
    return 0;
}
