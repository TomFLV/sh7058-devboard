/* Simulated world for the firmware: RP2350 pads, time, ADC, PIO clock, USB CDC, and behind them the board
 * (MODE_SENSE network, MAX811 reset, level translators) and an SH7058 in programmer mode / with AUD and H-UDI.
 * The model follows firmware/PROTOCOL.md and the SH7058 manual sections the firmware cites; it is a functional
 * model for exercising the firmware and the hosts, not a timing-accurate one. */
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "sim_hal.h"
#include "board.h"
#include "sim.h"

/* ================================================================== time */
static uint64_t t_us;
static double slowdown;                /* bus cycles: real time = virtual time x slowdown (0 = no pacing) */
static bool realtime = false;
static double debt_ms;
static unsigned spin;
static bool activity;                  /* a pad or the ADC was touched since the last tud_task */

static void world_tick(void);

static void pace(double real_ms) {
    debt_ms += real_ms;
    if (debt_ms >= 4.0) { double d = debt_ms; debt_ms = 0; sim_platform_sleep_ms(d); }
}
static void advance_bus(uint64_t us) {         /* busy-waits inside bus cycles: optionally slowed down */
    t_us += us;
    world_tick();
    if (slowdown > 0) pace(us / 1000.0 * slowdown);
    else if (++spin >= 50000) { spin = 0; sim_platform_sleep_ms(0); }   /* keep the UI alive at full speed */
}
static void advance_idle(uint64_t us) {        /* waits and idle time: real time when enabled */
    t_us += us;
    world_tick();
    if (realtime) pace(us / 1000.0);
}

void busy_wait_us(uint64_t us) { advance_bus(us); }
void sleep_us(uint64_t us) { advance_idle(us); }
void sleep_ms(uint32_t ms) { advance_idle((uint64_t)ms * 1000); }
absolute_time_t get_absolute_time(void) { return t_us; }
uint32_t to_ms_since_boot(absolute_time_t t) { return (uint32_t)(t / 1000); }
absolute_time_t make_timeout_time_ms(uint32_t ms) { return t_us + (uint64_t)ms * 1000; }
bool time_reached(absolute_time_t t) { return t_us >= t; }

/* ================================================================== events + waveform */
#define NEV 64
static char ev[NEV][120];
static uint32_t ev_seq;
static void event(const char *fmt, ...) {
    char b[100];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    snprintf(ev[ev_seq % NEV], sizeof ev[0], "%10.3f ms  %s", t_us / 1000.0, b);
    ev_seq++;
}

#define NWAVE 4096
static struct { uint64_t t, pins; } wave[NWAVE];
static uint32_t wave_seq;

/* ================================================================== RP2350 pads */
static bool out_en[48], out_val[48], pull_up[48], pull_dn[48];
static bool ext_drive[48], ext_val[48], keep[48];     /* what the board drives; last level on a floating net */

static bool level(uint p) {
    bool v = out_en[p] ? out_val[p] : ext_drive[p] ? ext_val[p] : pull_up[p] ? true : pull_dn[p] ? false : keep[p];
    keep[p] = v;
    return v;
}
static void pads_changed(void) { activity = true; world_tick(); }

void gpio_init(uint p) { out_en[p] = false; out_val[p] = false; pads_changed(); }
void gpio_put(uint p, bool v) { out_val[p] = v; pads_changed(); }
bool gpio_get(uint p) { activity = true; return level(p); }
void gpio_set_dir(uint p, bool out) { out_en[p] = out; pads_changed(); }
void gpio_disable_pulls(uint p) { pull_up[p] = pull_dn[p] = false; pads_changed(); }
void gpio_set_pulls(uint p, bool up, bool down) { pull_up[p] = up; pull_dn[p] = down; pads_changed(); }
void gpio_set_input_enabled(uint p, bool e) { (void)p; (void)e; }
void gpio_set_dir_in_masked64(uint64_t m) { for (uint p = 0; p < 48; p++) if (m >> p & 1) out_en[p] = false; pads_changed(); }
void gpio_set_dir_out_masked64(uint64_t m) { for (uint p = 0; p < 48; p++) if (m >> p & 1) out_en[p] = true; pads_changed(); }
void gpio_put_masked64(uint64_t m, uint64_t v) { for (uint p = 0; p < 48; p++) if (m >> p & 1) out_val[p] = v >> p & 1; pads_changed(); }
uint64_t gpio_get_all64(void) {
    uint64_t v = 0;
    activity = true;
    for (uint p = 0; p < 48; p++) if (level(p)) v |= 1ull << p;
    return v;
}
void gpio_set_slew_rate(uint p, int s) { (void)p; (void)s; }
void gpio_set_drive_strength(uint p, int d) { (void)p; (void)d; }

/* ================================================================== clocks + PIO square wave (src/clk.c) */
struct sim_pio sim_pio0;
const pio_program_t sqwave_program = {0};
static uint32_t sys_hz = 150000000, rp_clk_hz;
static uint16_t pio_div = 1;
static bool pio_on;

bool set_sys_clock_khz(uint32_t khz, bool required) { (void)required; sys_hz = khz * 1000; return true; }
uint32_t clock_get_hz(int clk) { (void)clk; return sys_hz; }
pio_sm_config sqwave_program_get_default_config(uint offset) { (void)offset; pio_sm_config c = {0}; return c; }
void pio_set_gpio_base(PIO pio, uint base) { (void)pio; (void)base; }
uint pio_add_program(PIO pio, const pio_program_t *p) { (void)pio; (void)p; return 0; }
void pio_gpio_init(PIO pio, uint pin) { (void)pio; (void)pin; }
void sm_config_set_set_pins(pio_sm_config *c, uint pin, uint count) { (void)count; c->set_pin = pin; }
void pio_sm_init(PIO pio, uint sm, uint offset, const pio_sm_config *c) { (void)pio; (void)sm; (void)offset; (void)c; }
void pio_sm_set_consecutive_pindirs(PIO pio, uint sm, uint pin, uint count, bool out) { (void)pio; (void)sm; (void)pin; (void)count; (void)out; }
void pio_sm_set_pins_with_mask64(PIO pio, uint sm, uint64_t v, uint64_t m) { (void)pio; (void)sm; (void)v; (void)m; }
#define INSTR_SET_LOW 0x10000u
uint pio_encode_set(int dest, uint value) { (void)dest; return INSTR_SET_LOW | value; }
uint pio_encode_jmp(uint addr) { return 0x20000u | addr; }
static void clk_now(uint32_t hz) {      /* log real frequency changes only, not the stop/start inside one change */
    if (hz == rp_clk_hz) return;
    rp_clk_hz = hz;
    if (hz) event("RP_CLK %.3f MHz", hz / 1e6); else event("RP_CLK off");
}
/* src/clk.c parks the pin low with an immediate SET only when it turns the clock off. */
void pio_sm_exec(PIO pio, uint sm, uint instr) { (void)pio; (void)sm; if (!pio_on && instr == INSTR_SET_LOW) clk_now(0); }
void pio_sm_restart(PIO pio, uint sm) { (void)pio; (void)sm; }
void pio_sm_set_clkdiv_int_frac8(PIO pio, uint sm, uint16_t i, uint8_t f) { (void)pio; (void)sm; (void)f; pio_div = i ? i : 1; }
void pio_sm_set_enabled(PIO pio, uint sm, bool on) {
    (void)pio; (void)sm;
    pio_on = on;
    if (on) clk_now(sys_hz / (2u * pio_div));
}

/* ================================================================== board: switches, MODE_SENSE, faults */
static int switches = 0x6;             /* FWE MD2 MD1 MD0: all DIP off = mode 2 */
static bool f_no5v, f_host_stall;
static uint8_t f_d_open;
static uint32_t f_a_open;
static uint32_t noise = 12345;

void sim_set_switches(int bits) { if ((bits & 15) != switches) { switches = bits & 15; event("switches set to %d%d%d%d (FWE MD2 MD1 MD0)", switches >> 3 & 1, switches >> 2 & 1, switches >> 1 & 1, switches & 1); } }
int sim_get_switches(void) { return switches; }
void sim_set_fault(int kind, int index, bool on) {
    bool was;
    switch (kind) {
    case SIM_FAULT_NO_5V: was = f_no5v; f_no5v = on; if (was != on) event("fault: +5 V %s", on ? "missing" : "restored"); break;
    case SIM_FAULT_DATA_OPEN:
        was = f_d_open >> (index & 7) & 1;
        if (on) f_d_open |= 1u << (index & 7); else f_d_open &= ~(1u << (index & 7));
        if (was != on) event("fault: D%d ball %s", index & 7, on ? "open" : "connected");
        break;
    case SIM_FAULT_ADDR_OPEN:
        was = f_a_open >> (index % 20) & 1;
        if (on) f_a_open |= 1u << (index % 20); else f_a_open &= ~(1u << (index % 20));
        if (was != on) event("fault: A%d ball %s", index % 20, on ? "open" : "connected");
        break;
    case SIM_FAULT_HOST_STALL: was = f_host_stall; f_host_stall = on; if (was != on) event("fault: PC %s reading", on ? "stops" : "resumes"); break;
    }
    world_tick();
}
void sim_set_bus_slowdown(double f) { slowdown = f < 0 ? 0 : f; }
void sim_set_realtime(bool on) { realtime = on; }

void adc_init(void) {}
void adc_gpio_init(uint pin) { (void)pin; }
void adc_select_input(uint input) { (void)input; }
uint16_t adc_read(void) {
    activity = true;
    t_us += 2;
    noise = noise * 1103515245u + 12345u;
    int v = (int)modesense_expected(switches) + (int)(noise >> 28) - 8;     /* a few counts of ADC noise */
    return (uint16_t)(v < 0 ? 0 : v > 4095 ? 4095 : v);
}

/* ================================================================== SH7058 */
#define T_5V_UP_US      350000u        /* MCP100 delay before the +5V switch turns on */
#define T_MAX811_US     240000u        /* MAX811 reset timeout, typical */
#define T_PROG_US       2000u
#define T_ERASE_US      1500000u
#define IDCODE          0x001D200Fu

static uint8_t user_mat[SIM_USER_MAT], boot_mat[SIM_BOOT_MAT], ram[SIM_RAM_SIZE];
static bool flash_seeded;

static bool mr_low, res_low = true;    /* MAX811 ~MR input, RES output */
static uint64_t mr_release_us, button_until_us;
static int latched = -1;               /* switches latched at the last RES release */

enum { P_IDLE, P_READ, P_PROG, P_ERASE2, P_STATUS2, P_STATUS_OUT, P_BUSY };
static struct {
    int state, mat, count, pend;
    uint32_t addr;
    uint8_t page[128], status;
    uint64_t busy_until;
    bool ok;
} prom;
static struct { uint64_t reads, writes, aud_frames, jtag_shifts; uint32_t last_addr; uint8_t last_data; } cnt;
static bool prev_we = true, chip_drives_d;

static struct {
    int phase, n, need, wait, out_idx, out_n;      /* phase 0 idle, 1 receiving, 2 waiting/ready, 3 data out */
    uint8_t in[20], out[8], aout, ready;
    bool prev_ck, prev_sync;
} aud;
static struct { int state; uint32_t dr, ir; int instr; bool tdo, prev_tck; } tap;

uint8_t *sim_flash(int mat) { return mat ? boot_mat : user_mat; }
uint8_t *sim_ram(void) { return ram; }

static void seed_flash(void) {         /* a plausible image: vector table, pseudo-code, strings, erased tail */
    uint32_t s = 0x7058;
    memset(user_mat, 0xFF, sizeof user_mat);
    memset(boot_mat, 0xFF, sizeof boot_mat);
    for (uint32_t i = 0; i < 0x30000; i++) { s = s * 1664525u + 1013904223u; user_mat[i] = (uint8_t)(s >> 24); }
    static const uint8_t vec[8] = {0x00, 0x00, 0x8D, 0x0E, 0xFF, 0xFF, 0x08, 0x00};      /* reset PC, SP */
    memcpy(user_mat, vec, sizeof vec);
    memcpy(user_mat + 0x2F000, "SIMULATED SH7058 FLASH IMAGE - not real firmware", 49);
    for (uint32_t i = 0; i < 0x400; i++) { s = s * 1664525u + 1013904223u; boot_mat[i] = (uint8_t)(s >> 24); }
    flash_seeded = true;
}

static bool cpu_mode(void) { return latched >= 0 && (latched & 7) != 3; }
static bool prom_mode(void) { return latched >= 0 && (latched & 7) == 3 && !res_low && rp_clk_hz == 6000000; }

static void chip_reset(void) {
    memset(&prom, 0, sizeof prom);
    memset(&aud, 0, sizeof aud);
    aud.prev_sync = true;
    tap.state = 0; tap.instr = 0xE; tap.tdo = true;
}

static uint32_t addr_seen(void) {      /* A0-A19 as the SH7058 sees them */
    uint32_t a = 0;
    for (uint p = 0; p < 20; p++) if (level(PIN_A0 + p)) a |= 1u << p;
    return a & ~f_a_open;              /* an open ball: the input floats, modelled as low */
}

static uint8_t prom_out(uint32_t a) {
    switch (prom.state) {
    case P_READ: return prom.mat ? boot_mat[a & (SIM_BOOT_MAT - 1)] : user_mat[a & (SIM_USER_MAT - 1)];
    case P_BUSY: return t_us < prom.busy_until ? 0x00 : (uint8_t)(0x80 | (prom.ok ? 0x40 : 0));
    case P_STATUS_OUT: return prom.status;
    default: return 0xFF;
    }
}

static void prom_write(uint32_t a, uint8_t d) {
    bool fwe = latched >> 3 & 1;
    cnt.writes++;
    if (prom.state == P_PROG) {
        if (prom.count == 0) prom.addr = a;
        prom.page[prom.count++] = d;
        if (prom.count == 128) {
            uint8_t *m = prom.mat ? boot_mat : user_mat;
            uint32_t size = prom.mat ? SIM_BOOT_MAT : SIM_USER_MAT;
            prom.ok = fwe && !(prom.addr & 0x7F) && prom.addr + 128 <= size;
            if (prom.ok) for (int i = 0; i < 128; i++) m[prom.addr + i] &= prom.page[i];
            prom.status = prom.ok ? 0x00 : 0xA0;
            prom.busy_until = t_us + T_PROG_US;
            prom.state = P_BUSY;
            if ((prom.addr & 0xFFFF) == 0 || !prom.ok)
                event("PROM program page %s MAT 0x%05lX %s", prom.mat ? "boot" : "user", (unsigned long)prom.addr, prom.ok ? "ok" : "REFUSED (FWE low or bad address)");
        }
        return;
    }
    if (prom.state == P_ERASE2) {
        if (d == prom.pend) {
            prom.mat = d == 0x25;
            prom.ok = fwe;
            if (prom.ok) memset(prom.mat ? boot_mat : user_mat, 0xFF, prom.mat ? SIM_BOOT_MAT : SIM_USER_MAT);
            prom.status = prom.ok ? 0x00 : 0x90;
            prom.busy_until = t_us + T_ERASE_US;
            prom.state = P_BUSY;
            event("PROM ERASE %s MAT %s", prom.mat ? "boot" : "user", prom.ok ? "- flash contents are gone" : "REFUSED (FWE low)");
            return;
        }
        prom.state = P_IDLE;                 /* not a repeat: treat as a fresh command */
    } else if (prom.state == P_STATUS2) {
        if (d == 0x71) { prom.state = P_STATUS_OUT; return; }
        prom.state = P_IDLE;
    }
    switch (d) {
    case 0x00: case 0x05: prom.state = P_READ; prom.mat = d == 0x05; event("PROM command %02X: memory read, %s MAT", d, prom.mat ? "user-boot" : "user"); break;
    case 0x40: case 0x45: prom.state = P_PROG; prom.mat = d == 0x45; prom.count = 0; break;
    case 0x20: case 0x25: prom.state = P_ERASE2; prom.pend = d; break;
    case 0x71: prom.state = P_STATUS2; break;
    default: prom.status = 0xC0; event("PROM unknown command %02X", d); break;
    }
}

/* AUD RAM monitor: big-endian access to flash (read only), RAM and the register area. */
static bool mem_ok(uint32_t a, int size) {
    return (uint64_t)a + size <= SIM_USER_MAT || (a >= SIM_RAM_BASE && (uint64_t)a + size <= 0x100000000ull);
}
static uint8_t mem_rd(uint32_t a) {
    if (a < SIM_USER_MAT) return user_mat[a];
    if (a >= SIM_RAM_BASE && a - SIM_RAM_BASE < SIM_RAM_SIZE) return ram[a - SIM_RAM_BASE];
    return 0;
}
static void mem_wr(uint32_t a, uint8_t v) {
    if (a >= SIM_RAM_BASE && a - SIM_RAM_BASE < SIM_RAM_SIZE) ram[a - SIM_RAM_BASE] = v;
}

static void aud_command(void) {
    int cmd = aud.in[1], size = 1 << (cmd & 3);
    bool write = cmd & 4;
    uint32_t a = 0, v = 0;
    for (int i = 0; i < 8; i++) a |= (uint32_t)aud.in[2 + i] << (4 * i);
    for (int i = 0; write && i < 2 * size; i++) v |= (uint32_t)aud.in[10 + i] << (4 * i);
    bool bad_cmd = !(cmd & 8) || (cmd & 3) == 3;
    bool bus_err = !bad_cmd && (!mem_ok(a, size) || (a & (size - 1)));
    aud.ready = (uint8_t)(1 | (bad_cmd ? 2 : 0) | (bus_err ? 4 : 0));
    aud.out_n = 0;
    cnt.aud_frames++;
    if (!bad_cmd && !bus_err) {
        if (write) for (int i = 0; i < size; i++) mem_wr(a + i, (uint8_t)(v >> (8 * (size - 1 - i))));
        else {
            for (int i = 0; i < size; i++) v = v << 8 | mem_rd(a + i);
            for (int i = 0; i < 2 * size; i++) aud.out[aud.out_n++] = (v >> (4 * i)) & 0xF;
        }
    }
    event("AUD %s %d byte(s) at %08lX %s%0*lX%s", write ? "write" : "read", size, (unsigned long)a, write ? "= " : "-> ",
          2 * size, (unsigned long)v, bad_cmd ? " (command error)" : bus_err ? " (bus error)" : "");
}

static void world_tick(void) {
    /* ---- board RESET button and MAX811 ---- */
    bool mr = (out_en[PIN_RST] && out_val[PIN_RST]) || t_us < button_until_us;
    if (mr && !mr_low) event("RES asserted (%s)", t_us < button_until_us ? "board RESET button" : "RST_DRV high");
    if (!mr && mr_low) mr_release_us = t_us;
    mr_low = mr;
    uint64_t up = T_5V_UP_US > mr_release_us ? T_5V_UP_US : mr_release_us;
    bool res = f_no5v || mr_low || t_us < up + T_MAX811_US;
    if (res && !res_low) chip_reset();
    if (!res && res_low) {
        latched = switches;
        chip_reset();
        event("RES released: SH7058 latched %d%d%d%d = %s", latched >> 3 & 1, latched >> 2 & 1, latched >> 1 & 1, latched & 1,
              mode_name(modesense_decode(modesense_expected(latched)).mode));
    }
    res_low = res;

    /* ---- programmer-mode bus: CE/OE/WE reach the chip through U12; an undriven GPIO is pulled high ---- */
    bool ce = out_en[PIN_CE] ? out_val[PIN_CE] : true, oe = out_en[PIN_OE] ? out_val[PIN_OE] : true;
    bool we = out_en[PIN_WE] ? out_val[PIN_WE] : true;
    if (prom_mode()) {
        if (we && !prev_we && !ce) {                                   /* data latched on the WE rising edge */
            uint8_t d = 0;
            for (uint p = 0; p < 8; p++) if ((f_d_open >> p & 1) || level(PIN_D0 + p)) d |= 1u << p;
            prom_write(addr_seen(), d);
        }
        chip_drives_d = !ce && !oe && we;
        if (chip_drives_d) {
            uint32_t a = addr_seen();
            uint8_t d = prom_out(a);
            if (prom.state == P_READ && (a != cnt.last_addr || !ext_drive[PIN_D0])) cnt.reads++;
            cnt.last_addr = a; cnt.last_data = d;
            for (uint p = 0; p < 8; p++) { ext_drive[PIN_D0 + p] = !(f_d_open >> p & 1); ext_val[PIN_D0 + p] = d >> p & 1; }
        }
    } else chip_drives_d = false;
    if (!chip_drives_d) for (uint p = 0; p < 8; p++) ext_drive[PIN_D0 + p] = false;
    prev_we = we;

    /* ---- debug block reset: GPIO37 = ~TRST and (through U12) AUDRST; 1k pull-down when undriven ---- */
    bool dbg = out_en[PIN_TRST] && out_val[PIN_TRST];
    bool running = !res_low && cpu_mode() && rp_clk_hz > 0;

    /* ---- AUD: AUDCK low / AUDSYNC high when the GPIO is not driving ---- */
    bool ck = out_en[PIN_AUDCK] && out_val[PIN_AUDCK], sync = out_en[PIN_AUDSYNC] ? out_val[PIN_AUDSYNC] : true;
    bool to_sh = out_en[PIN_AUD_DIR] && out_val[PIN_AUD_DIR];
    if (!dbg || !running) { aud.phase = 0; aud.aout = 0; }
    else {
        if (!sync && aud.prev_sync) { aud.phase = 1; aud.n = 0; aud.need = 10; aud.aout = 0; }
        if (ck && !aud.prev_ck && aud.phase == 1 && !sync) {            /* the AUD samples on the rising edge */
            uint8_t nib = 0xF;
            if (to_sh) { nib = 0; for (uint p = 0; p < 4; p++) if (level(PIN_AUDATA0 + p)) nib |= 1u << p; }
            if (aud.n < (int)sizeof aud.in) aud.in[aud.n++] = nib;
            if (aud.n == 2 && (nib & 4)) aud.need = 10 + 2 * (1 << (nib & 3));
            if (aud.n >= aud.need) { aud_command(); aud.phase = 2; aud.wait = 0; }
        }
        if (!ck && aud.prev_ck) {                                       /* output changes after the falling edge */
            if (aud.phase == 2 && !sync && ++aud.wait >= 3) aud.aout = aud.ready;
            else if (aud.phase == 2 && sync) { aud.phase = 3; aud.out_idx = 0; }
            if (aud.phase == 3) aud.aout = aud.out_idx < aud.out_n ? aud.out[aud.out_idx++] : 0;
        }
    }
    aud.prev_ck = ck; aud.prev_sync = sync;
    for (uint p = 0; p < 4; p++) {         /* U13/U14 drive the RP side whenever AUD_DIR is low; idle lines read 1 */
        ext_drive[PIN_AUDATA0 + p] = !to_sh;
        ext_val[PIN_AUDATA0 + p] = (dbg && running && aud.phase >= 2) ? aud.aout >> p & 1 : true;
    }

    /* ---- H-UDI TAP: TCK low, TMS/TDI high when undriven ---- */
    bool tck = out_en[PIN_TCK] && out_val[PIN_TCK];
    bool tms = out_en[PIN_TMS] ? out_val[PIN_TMS] : true, tdi = out_en[PIN_TDI] ? out_val[PIN_TDI] : true;
    if (!dbg || !running) { tap.state = 0; tap.instr = 0xE; tap.tdo = true; }
    else if (tck && !tap.prev_tck) {
        /* 0 TLR 1 RTI 2 SelDR 3 CapDR 4 ShDR 5 Ex1DR 6 UpdDR 7 SelIR 8 CapIR 9 ShIR 10 Ex1IR 11 UpdIR */
        static const int next0[12] = {1, 1, 3, 4, 4, 4, 1, 8, 9, 9, 9, 1}, next1[12] = {0, 2, 7, 5, 5, 6, 2, 0, 10, 10, 11, 2};
        if (tap.state == 4) {
            if (tap.instr == 0xE) tap.dr = tap.dr >> 1 | (uint32_t)tdi << 31; else tap.dr = tdi;
            cnt.jtag_shifts++;
        }
        if (tap.state == 9) tap.ir = tap.ir >> 1 | (uint32_t)tdi << 31;
        tap.state = tms ? next1[tap.state] : next0[tap.state];
        if (tap.state == 3) tap.dr = tap.instr == 0xE ? IDCODE : 0;
        if (tap.state == 8) tap.ir = 0x00000001;
        if (tap.state == 11) { tap.instr = tap.ir >> 28 & 0xF; event("JTAG instruction %X loaded", tap.instr); }
        if (tap.state == 0) tap.instr = 0xE;
        tap.tdo = tap.state == 4 ? tap.dr & 1 : tap.state == 9 ? tap.ir & 1 : true;
    }
    tap.prev_tck = tck;
    ext_drive[PIN_TDO] = true;
    ext_val[PIN_TDO] = tap.tdo;

    /* ---- waveform: pad levels plus RES (bit 48) and "SH7058 drives D" (bit 49) ---- */
    uint64_t pins = 0;
    for (uint p = 0; p < 48; p++) if (level(p)) pins |= 1ull << p;
    if (!res_low) pins |= 1ull << 48;
    if (chip_drives_d) pins |= 1ull << 49;
    if (!wave_seq || wave[(wave_seq - 1) % NWAVE].pins != pins) { wave[wave_seq % NWAVE].t = t_us; wave[wave_seq % NWAVE].pins = pins; wave_seq++; }
}

void sim_press_reset_button(void) { button_until_us = t_us + 50000; world_tick(); }

/* ================================================================== USB CDC control port */
static char rx[8192];
static uint32_t rx_head, rx_tail;
static char txline[512];
static size_t txn;
static bool attached;
static void (*line_cb)(const char *);

void sim_host_attach(bool on) { attached = on; }
void sim_on_line(void (*cb)(const char *)) { line_cb = cb; }
void sim_host_send(const char *line) {
    for (const char *p = line; *p; p++) { rx[rx_head % sizeof rx] = *p; rx_head++; }
    rx[rx_head % sizeof rx] = '\n'; rx_head++;
}
void tusb_init(void) {}
bool tud_mounted(void) { return true; }
bool tud_cdc_n_connected(uint8_t itf) { return itf == 0 && attached; }
uint32_t tud_cdc_n_available(uint8_t itf) { return itf == 0 ? rx_head - rx_tail : 0; }
int32_t tud_cdc_n_read_char(uint8_t itf) { (void)itf; if (rx_head == rx_tail) return -1; char c = rx[rx_tail % sizeof rx]; rx_tail++; return c; }
uint32_t tud_cdc_n_write(uint8_t itf, const void *buf, uint32_t n) {
    if (itf != 0 || f_host_stall) return 0;
    const char *p = buf;
    for (uint32_t i = 0; i < n; i++) {
        if (p[i] == '\n') { txline[txn] = 0; txn = 0; if (line_cb) line_cb(txline); }
        else if (p[i] != '\r' && txn < sizeof txline - 1) txline[txn++] = p[i];
    }
    return n;
}
uint32_t tud_cdc_n_write_flush(uint8_t itf) { (void)itf; return 0; }
void tud_cdc_n_write_clear(uint8_t itf) { (void)itf; txn = 0; }

/* Called from every wait and from the idle loop. With nothing else going on, time passes here. */
void tud_task(void) {
    if (activity) { activity = false; advance_idle(20); }
    else advance_idle(1000);
    sim_platform_yield();
}
void bridge_init(uint32_t baud) { (void)baud; }       /* SCI1 bridge (src/bridge.c) is not simulated */
int bridge_baud(uint32_t baud) { (void)baud; return 0; }
void bridge_pump(void) {}

/* ================================================================== lifecycle + live view */
void sim_power_on(void) {
    if (!flash_seeded) seed_flash();
    t_us = 0; debt_ms = 0; spin = 0;
    memset(out_en, 0, sizeof out_en); memset(out_val, 0, sizeof out_val);
    memset(pull_up, 0, sizeof pull_up); memset(pull_dn, 0, sizeof pull_dn);
    memset(ext_drive, 0, sizeof ext_drive); memset(keep, 0, sizeof keep);
    for (uint p = 0; p < 48; p++) pull_dn[p] = true;      /* RP2350 pads come up as inputs with pull-downs */
    rp_clk_hz = 0; pio_on = false;
    mr_low = false; res_low = true; mr_release_us = 0; button_until_us = 0; latched = -1;
    prev_we = true; chip_drives_d = false;
    memset(&cnt, 0, sizeof cnt);
    rx_head = rx_tail = 0; txn = 0;
    chip_reset();
    event("power on");
    world_tick();
}

static char json[24000];
const char *sim_state_json(void) {
    uint64_t pins = wave_seq ? wave[(wave_seq - 1) % NWAVE].pins : 0;
    uint64_t dir = 0;
    for (uint p = 0; p < 48; p++) if (out_en[p]) dir |= 1ull << p;
    int n = snprintf(json, sizeof json,
        "{\"t_ms\":%.3f,\"pins\":\"%012llx\",\"dir\":\"%012llx\",\"switches\":%d,\"latched\":%d,\"res_low\":%d,"
        "\"clk_hz\":%lu,\"prom_mode\":%d,\"prom_state\":%d,\"chip_drives_d\":%d,\"reads\":%llu,\"writes\":%llu,"
        "\"aud_frames\":%llu,\"jtag_shifts\":%llu,\"last_addr\":%lu,\"last_data\":%u,\"wave_seq\":%lu,\"ev_seq\":%lu,\"events\":[",
        t_us / 1000.0, (unsigned long long)(pins & 0xFFFFFFFFFFFFull), (unsigned long long)dir, switches, latched, res_low,
        (unsigned long)rp_clk_hz, prom_mode(), prom.state, chip_drives_d, (unsigned long long)cnt.reads,
        (unsigned long long)cnt.writes, (unsigned long long)cnt.aud_frames, (unsigned long long)cnt.jtag_shifts,
        (unsigned long)cnt.last_addr, cnt.last_data, (unsigned long)wave_seq, (unsigned long)ev_seq);
    uint32_t first = ev_seq > 24 ? ev_seq - 24 : 0;
    for (uint32_t i = first; i < ev_seq; i++)
        n += snprintf(json + n, sizeof json - n, "%s\"%s\"", i > first ? "," : "", ev[i % NEV]);
    snprintf(json + n, sizeof json - n, "]}");
    return json;
}

const char *sim_wave_json(uint32_t since, int max) {
    uint32_t first = wave_seq > NWAVE ? wave_seq - NWAVE : 0;
    if (since > first) first = since;
    if (max > 0 && wave_seq - first > (uint32_t)max) first = wave_seq - (uint32_t)max;
    int n = snprintf(json, sizeof json, "{\"seq\":%lu,\"now\":%llu,\"s\":[", (unsigned long)wave_seq, (unsigned long long)t_us);
    for (uint32_t i = first; i < wave_seq && n < (int)sizeof json - 64; i++)
        n += snprintf(json + n, sizeof json - n, "%s[%llu,\"%013llx\"]", i > first ? "," : "",
                      (unsigned long long)wave[i % NWAVE].t, (unsigned long long)wave[i % NWAVE].pins);
    snprintf(json + n, sizeof json - n, "]}");
    return json;
}
