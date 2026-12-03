/* SH7058 programmer (PROM) mode, HW manual 23.9 / 23.10.2.
 * A0-A19 and D0-D7 are driven ONLY inside these functions, and only after board_gate(NEED_PROM):
 * a firmware reset latched PROM mode, the switches still match, MAX811 release + tbmv have elapsed and the
 * clock is 6 MHz. read additionally needs FWE = 0, erase/prog FWE = 1 + arm. CE/OE/WE (via U12) are driven
 * high whenever idle; A/D go back to high-Z inputs before returning.
 *
 * Timing (Tables 23.22-23.28, VCC 3.3 V): tnxtc >= 20 us between write cycles, including between the data
 * bytes of an auto-program (Fig. 23.36 shows tnxtc on both sides of each data cycle); twep >= 70 ns;
 * tds/tdh >= 50 ns; tacc <= 20 us; twsts/tests >= 1 ms before status polling; twrite <= 3000 ms;
 * terase <= 40000 ms. Extra delay per edge: U12 (~5 ns) + 1k into the pin capacitance (~10 ns). */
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
#define CMD_READ_USER 0x00
#define CMD_READ_BOOT 0x05
#define FLOAT_PROBES 8

static int gate(int want_fwe) {      /* want_fwe: 0, 1, or -1 = either */
    int rc = board_gate(NEED_PROM);
    if (rc) return rc;
    if (want_fwe >= 0 && board_latched_bits() >= 0 && ((board_latched_bits() >> 3) & 1) != want_fwe) return E_MODE;
    return 0;
}

static void bus_claim(void) {
    gpio_put_masked64(MASK_CTL, MASK_CTL);           /* already high from board_init; make sure */
    gpio_put_masked64(MASK_A, 0);
    gpio_set_dir_out_masked64(MASK_A);
    for (uint p = PIN_D0; p < PIN_D0 + 8; p++) { gpio_disable_pulls(p); gpio_set_input_enabled(p, true); }
    gpio_set_dir_in_masked64(MASK_D);
}

static void bus_release(void) {
    gpio_put_masked64(MASK_CTL, MASK_CTL);           /* CE/OE/WE stay driven high (inactive) */
    sleep_us(1);
    board_hiz(MASK_A | MASK_D);
}

static inline void set_addr(uint32_t a) { gpio_put_masked64(MASK_A, (uint64_t)(a & 0xFFFFF) << PIN_A0); }
static inline uint8_t get_data(void) { return (uint8_t)(gpio_get_all64() >> PIN_D0); }

/* One write cycle (command or data). Data latched on WE rising edge. */
static void write_cycle(uint32_t addr, uint8_t data, uint32_t gap_us) {
    set_addr(addr);
    gpio_put(PIN_OE, 1);
    gpio_put_masked64(MASK_D, (uint64_t)data << PIN_D0);
    gpio_set_dir_out_masked64(MASK_D);
    gpio_put(PIN_CE, 0);
    busy_wait_us(1);                     /* tds >= 50 ns */
    gpio_put(PIN_WE, 0);
    busy_wait_us(1);                     /* twep >= 70 ns */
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

/* Read addr with D0-D7 first precharged to `level` and then held by RP pulls in that direction.
 * A driven bus returns the same byte for both levels; a floating one returns FF / 00.
 * Erratum E9 (pull-down + input buffer can stick near 2.2 V after the pad was HIGH): the pads are actively
 * driven LOW just before the pull-down phase, so the latch-up condition (pad high, then released) never
 * occurs. CE/OE are high during precharge, so the SH7058 is not driving D (tdf <= 100 ns). */
static uint8_t read_pulled(uint32_t addr, bool level) {
    busy_wait_us(1);
    gpio_put_masked64(MASK_D, level ? MASK_D : 0);
    gpio_set_dir_out_masked64(MASK_D);
    busy_wait_us(1);
    for (uint p = PIN_D0; p < PIN_D0 + 8; p++) gpio_set_pulls(p, level, !level);
    gpio_set_dir_in_masked64(MASK_D);
    uint8_t v = read_cycle(addr);
    for (uint p = PIN_D0; p < PIN_D0 + 8; p++) gpio_disable_pulls(p);
    return v;
}

static int float_check(uint32_t addr, uint32_t len) {
    for (int i = 0; i < FLOAT_PROBES; i++) {
        uint32_t a = addr + (uint32_t)((uint64_t)len * i / FLOAT_PROBES);
        if (read_pulled(a, true) != read_pulled(a, false)) return E_FLOAT;
    }
    return 0;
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
    int rc = gate(0);
    if (rc) return rc;
    bus_claim();
    write_cycle(0, mat ? CMD_READ_BOOT : CMD_READ_USER, T_NXTC_US);   /* select the MAT */
    if ((rc = float_check(addr, len))) { bus_release(); return rc; }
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
        if (board_host_stalled()) { bus_release(); return E_TIMEOUT; }   /* nobody is reading: stop driving A */
        board_yield();
        if ((off & 0xFFF) == 0xFE0) {               /* every 4 KB: switches unchanged since the reset? */
            if (board_switches_changed()) { bus_release(); return E_LATCH; }
        }
        if ((off & 0xFFFF) == 0xFFE0 && off + 32 < len) {   /* every 64 KB: bus still driven? */
            if ((rc = float_check(addr + off + 32, 1))) { bus_release(); return rc; }
        }
    }
    bus_release();
    *crc = c;
    return 0;
}

int prom_erase(int mat) {
    int rc = gate(1);
    if (rc) return rc;
    bus_claim();
    if ((rc = float_check(0, 0x100))) { bus_release(); return rc; }   /* never write into a dead bus */
    uint8_t cmd = mat ? 0x25 : 0x20;
    write_cycle(0, cmd, T_NXTC_US);
    write_cycle(0, cmd, 0);
    rc = poll_end(T_ERASE_MS);
    bus_release();
    return rc;
}

int prom_prog(int mat, uint32_t addr, const uint8_t page[128]) {
    if (addr & 0x7F) return E_ARGS;                  /* 23.9.4 (3): lower 7 bits must be 0 */
    int rc = gate(1);
    if (rc) return rc;
    bus_claim();
    if ((rc = float_check(addr, 128))) { bus_release(); return rc; }
    write_cycle(0, mat ? 0x45 : 0x40, T_NXTC_US);   /* 1st cycle: command */
    for (int i = 0; i < 128; i++)                    /* 2nd..129th: address on 2nd, held after */
        write_cycle(addr, page[i], T_NXTC_US);
    rc = poll_end(T_WRITE_MS);
    bus_release();
    return rc;
}

/* Status-read (Table 23.16): bit7 = 0 normal end / 1 abnormal, bit6 command error, bit5 program error,
 * bit4 erase error, bit1 count exceeded, bit0 invalid address. */
int prom_fstatus(uint8_t *code) {
    int rc = gate(-1);
    if (rc) return rc;
    bus_claim();
    if ((rc = float_check(0, 0x100))) { bus_release(); return rc; }
    write_cycle(0, 0x71, T_NXTC_US);
    write_cycle(0, 0x71, T_NXTC_US);
    *code = read_cycle(0);
    bus_release();
    return 0;
}
