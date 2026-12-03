/* Host unit tests for the reset / mode-latch interlocks in src/board.c, run against a simulated board
 * (test/stubs). What is checked here cannot be seen from the protocol tests: whether RST_DRV is ever asserted.
 * Build: see run_tests.sh. */
#include <stdio.h>
#include <string.h>
#include "stub.h"
#include "board.h"
#include "proto.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---------------- simulated world ---------------- */
static uint64_t t_us;                  /* simulated time */
static int sw_bits;                    /* switches: FWE<<3 | MD2<<2 | MD1<<1 | MD0 */
static int adc_override = -1;          /* >= 0: raw ADC code instead of the switches (unreadable node) */
static bool pin_out[48], pin_val[48];
static int rst_asserts;                /* rising edges of a DRIVEN RST_DRV */
static uint32_t sim_clk_hz;
static int clk_fail;                   /* make clk_set_hz refuse */

static bool rst_asserted(void) { return pin_out[PIN_RST] && pin_val[PIN_RST]; }
static void pin_change(uint pin, bool was) {
    if (pin == PIN_RST && !was && rst_asserted()) rst_asserts++;
}

void gpio_init(uint pin) { bool was = rst_asserted(); pin_out[pin] = false; pin_val[pin] = false; pin_change(pin, was); }
void gpio_put(uint pin, bool v) { bool was = rst_asserted(); pin_val[pin] = v; pin_change(pin, was); }
void gpio_set_dir(uint pin, bool out) { bool was = rst_asserted(); pin_out[pin] = out; pin_change(pin, was); }
void gpio_disable_pulls(uint pin) { (void)pin; }
void gpio_set_input_enabled(uint pin, bool e) { (void)pin; (void)e; }
void gpio_set_dir_in_masked64(uint64_t mask) { for (uint p = 0; p < 48; p++) if (mask >> p & 1) pin_out[p] = false; }

void adc_init(void) {}
void adc_gpio_init(uint pin) { (void)pin; }
void adc_select_input(uint input) { (void)input; }
uint16_t adc_read(void) { t_us += 2; return adc_override >= 0 ? (uint16_t)adc_override : modesense_expected(sw_bits); }

void busy_wait_us(uint64_t us) { t_us += us; }
void sleep_us(uint64_t us) { t_us += us; }
absolute_time_t get_absolute_time(void) { return t_us; }
uint32_t to_ms_since_boot(absolute_time_t t) { return (uint32_t)(t / 1000); }
absolute_time_t make_timeout_time_ms(uint32_t ms) { return t_us + (uint64_t)ms * 1000; }
bool time_reached(absolute_time_t t) { return t_us >= t; }
void tud_task(void) { t_us += 100; }   /* every yield costs time, so waits terminate */
void bridge_pump(void) {}

/* clock module stand-in (src/clk.c needs PIO) */
uint32_t clk_hz(void) { return sim_clk_hz; }
int clk_set_hz(uint32_t hz) { if (clk_fail) return -1; sim_clk_hz = hz; return 0; }
uint32_t clk_wanted_hz(mode_reading r) { return r.bits < 0 ? (sim_clk_hz ? sim_clk_hz : 10000000) : r.mode == MODE_PROM ? 6000000 : 10000000; }

/* protocol layer: only the arm state is used here */
static uint32_t p_now(void) { return to_ms_since_boot(t_us); }
static const proto_ops OPS = {.now_ms = p_now};
static void sink(const char *s) { (void)s; }
static void arm(void) { proto_line("arm " ARM_TOKEN, sink); }

static void power_on(int bits, uint64_t at_us) {
    t_us = at_us;
    sw_bits = bits;
    adc_override = -1;
    memset(pin_out, 0, sizeof pin_out);
    memset(pin_val, 0, sizeof pin_val);
    rst_asserts = 0;
    sim_clk_hz = 0;
    clk_fail = 0;
    proto_init(&OPS);
    board_init();
}
static void advance_ms(uint32_t ms) { t_us += (uint64_t)ms * 1000; }

int main(void) {
    /* ---- board_init never asserts the SH7058 reset, whatever the switches say ---- */
    for (int bits = 0; bits < 16; bits++) {
        power_on(bits, 0);
        CHECK(rst_asserts == 0 && !rst_asserted());
    }

    /* ---- boot in the DDU-native mode (0110, FWE low): one reset, mode latched, then ready ---- */
    power_on(0x6, 0);
    CHECK(board_reset_cycle(20, false) == 0);
    CHECK(rst_asserts == 1 && !rst_asserted() && pin_out[PIN_RST]);      /* released and still driven low */
    CHECK(board_latched_bits() == 0x6 && sim_clk_hz == 10000000);
    CHECK(board_gate(NEED_AUD) == E_BUSY);                               /* MAX811 timeout not over yet */
    CHECK(board_ready_in_ms() > 0 && board_ready_in_ms() <= (int32_t)(T_5V_UP_MAX_MS + T_MAX811_MAX_MS + T_SETTLE_MS));
    advance_ms(T_5V_UP_MAX_MS + T_MAX811_MAX_MS + T_SETTLE_MS);
    CHECK(board_ready_in_ms() == 0 && board_gate(NEED_AUD) == 0 && board_gate(NEED_PROM) == E_MODE);

    /* ---- boot with FWE high in a CPU-running mode: NO reset, clock handling left to main(), all ops refuse ---- */
    for (int bits = 0x8; bits <= 0xE; bits++) {
        if (bits == 0xB) continue;                                       /* 1011 = programmer mode: CPU halted */
        power_on(bits, 0);
        CHECK(board_reset_is_risky());
        CHECK(board_reset_cycle(20, false) == E_NOTARMED);
        board_reset_release();
        CHECK(rst_asserts == 0 && !rst_asserted() && pin_out[PIN_RST]);
        CHECK(board_latched_bits() == -1 && board_ready_in_ms() == -1);
        CHECK(board_gate(NEED_AUD) == E_LATCH && board_gate(NEED_PROM) == E_LATCH && board_gate(NEED_JTAG) == E_LATCH);
    }

    /* ---- unreadable switches are treated as risky ---- */
    power_on(0x6, 0);
    adc_override = (modesense_expected(0x3) + modesense_expected(0x4)) / 2;
    CHECK(board_reset_is_risky() && board_reset_cycle(20, false) == E_NOTARMED && rst_asserts == 0);

    /* ---- a risky reset needs the arm, takes exactly one, and automatic callers can never spend it ---- */
    power_on(0xE, 0);
    CHECK(board_reset_cycle(10, true) == E_NOTARMED && rst_asserts == 0);            /* host reset, not armed */
    arm();
    CHECK(proto_arm_state() == 1);
    CHECK(board_reset_cycle(10, false) == E_NOTARMED && rst_asserts == 0);           /* auto clock / boot path */
    CHECK(proto_arm_state() == 1);                                                   /* ...left the arm alone */
    CHECK(board_reset_cycle(10, true) == 0 && rst_asserts == 1 && proto_arm_state() == 0);
    CHECK(board_reset_cycle(10, true) == E_NOTARMED && rst_asserts == 1);            /* single use */
    CHECK(board_latched_bits() == 0xE);

    /* ---- switches moved after the reset: latch check refuses, and a risky latched mode keeps resets guarded ---- */
    advance_ms(2000);
    CHECK(board_gate(NEED_AUD) == 0);
    sw_bits = 0x6;
    CHECK(board_switches_changed() && board_gate(NEED_AUD) == E_LATCH);
    CHECK(board_reset_is_risky());                                       /* SH7058 still runs the latched mode 6 */

    /* ---- programmer mode: the 6 MHz check, and a refused clock change is reported ---- */
    power_on(0x3, 0);
    CHECK(board_reset_cycle(20, false) == 0 && sim_clk_hz == 6000000);
    advance_ms(2000);
    CHECK(board_gate(NEED_PROM) == 0 && board_gate(NEED_AUD) == E_MODE);
    sim_clk_hz = 10000000;
    CHECK(board_gate(NEED_PROM) == E_CLOCK);
    power_on(0x3, 0);
    sim_clk_hz = 10000000;
    clk_fail = 1;
    CHECK(board_reset_cycle(20, false) == E_CLOCK && sim_clk_hz == 10000000);
    advance_ms(2000);
    CHECK(board_gate(NEED_PROM) == E_CLOCK);

    /* ---- ready time survives the 32-bit millisecond wrap (49.7 days) ---- */
    power_on(0x6, (0x100000000ull - 300) * 1000);                        /* 300 ms before the wrap */
    CHECK(board_reset_cycle(20, false) == 0);
    CHECK(board_ready_in_ms() > 0);
    advance_ms(T_MAX811_MAX_MS + T_SETTLE_MS + 1);                       /* crosses the wrap */
    CHECK(board_ready_in_ms() == 0 && board_gate(NEED_AUD) == 0);
    advance_ms(0x7FFFFFFF);                                              /* 24.8 days later */
    advance_ms(1000);
    CHECK(board_ready_in_ms() == 0 && board_gate(NEED_AUD) == 0);

    printf(fails ? "%d FAILED\n" : "all board tests passed\n", fails);
    return fails != 0;
}
