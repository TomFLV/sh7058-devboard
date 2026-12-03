#include <string.h>
#include "board.h"
#include "proto.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/adc.h"
#include "tusb.h"

_Static_assert(NUM_BANK0_GPIOS == 48, "build must target the RP2350B (48 GPIO) package");

extern void bridge_pump(void);

static bool latched_known;
static int latched_bits = -1;
static uint32_t release_ms;            /* when the firmware last released RST_DRV */
static uint32_t ready_delay_ms;        /* how long after release_ms the SH7058 counts as usable */

#define ADC_SAMPLE_US 20               /* pause between MODE_SENSE conversions: about 45 kS/s */

static uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

static void wait_ms(uint32_t ms) {     /* delay that keeps USB and the UART bridge serviced */
    absolute_time_t end = make_timeout_time_ms(ms);
    while (!time_reached(end)) board_yield();
}

void board_hiz(uint64_t mask) {
    gpio_set_dir_in_masked64(mask);
    for (uint p = 0; p < 48; p++) {
        if (!(mask >> p & 1)) continue;
        gpio_disable_pulls(p);            /* erratum E9: no pull-downs on inputs */
        gpio_set_input_enabled(p, false); /* and no input buffer while idle */
    }
}

static void out_init(uint pin, bool level) {
    gpio_init(pin);
    gpio_disable_pulls(pin);
    gpio_put(pin, level);
    gpio_set_dir(pin, GPIO_OUT);
}

/* RST_DRV: gpio_init leaves the pin an input with its output latch at 0, so the 100k pull-down keeps Q1 off.
 * Nothing here can assert the SH7058 reset; only board_reset_cycle() does, after its risk check. */
static void rst_drive(bool assert_reset) {
    gpio_put(PIN_RST, assert_reset);
    gpio_set_dir(PIN_RST, GPIO_OUT);
}

void board_reset_release(void) { rst_drive(false); }

void board_init(void) {
    /* 1. RST_DRV: claimed for SIO but left undriven. An RP2350-only restart (reflash, watchdog, RUN pin) must
     *    not reset an SH7058 that may be running with FWE high; main() decides once MODE_SENSE can be read. */
    gpio_init(PIN_RST);
    gpio_disable_pulls(PIN_RST);
    /* 2. PROM bus A0-A19, D0-D7: high-Z, no pulls, input buffers off (only driven inside PROM ops). */
    for (uint p = PIN_A0; p < PIN_D0 + 8; p++) gpio_init(p);
    board_hiz(MASK_A | MASK_D);
    /* 3. CE/OE/WE: driven HIGH (inactive). U12 is a fixed, always-enabled A->B buffer, so the SH7058 side
     *    (via 1k) sees exactly the same level whether the GPIO is high or high-Z (10k pull-up): driving it
     *    just removes the dependency on the pull-up. Outside PROM mode PL2/PL9/PL12 are SH port pins that
     *    SH software may make outputs; the 1k limits that contention to <= 5 mA either way. */
    out_init(PIN_CE, 1);
    out_init(PIN_OE, 1);
    out_init(PIN_WE, 1);
    /* 4. AUD: AUD_DIR low (SH -> RP) BEFORE anything else, AUDATA inputs, AUDCK low, AUDSYNC high (negated). */
    out_init(PIN_AUD_DIR, 0);
    for (uint p = PIN_AUDATA0; p < PIN_AUDATA0 + 4; p++) gpio_init(p);
    board_hiz(MASK_ADAT);
    out_init(PIN_AUDCK, 0);
    out_init(PIN_AUDSYNC, 1);
    /* 5. ~TRST/AUDRST low = TAP and AUD held in reset; TCK low, TMS/TDI high (match SH internal pull-ups). */
    out_init(PIN_TRST, 0);
    out_init(PIN_TCK, 0);
    out_init(PIN_TMS, 1);
    out_init(PIN_TDI, 1);
    gpio_init(PIN_TDO);
    board_hiz(1ull << PIN_TDO);
    /* 6. MODE_SENSE: ADC6, single conversions paced by board_mode_adc (see modesense.c for the error budget). */
    adc_init();
    adc_gpio_init(PIN_MODE);              /* disables digital input + pulls */
    adc_select_input(PIN_MODE - 40);      /* RP2350B: ADC channel = GPIO - 40 */
    latched_known = false;
    latched_bits = -1;
}

/* 4 discarded + 32 averaged conversions. adc_read() converts on demand (the ADC clock divider only paces
 * free-running mode), so the pause between conversions is explicit: one burst spans about 0.8 ms, longer than
 * the 0.53 ms time constant of the sense node, and averages over any ripple on it. */
uint16_t board_mode_adc(void) {
    uint32_t s = 0;
    adc_select_input(PIN_MODE - 40);
    for (int i = 0; i < 36; i++) {
        uint16_t v = adc_read();
        if (i >= 4) s += v;                            /* first 4: sample-cap charge sharing */
        busy_wait_us(ADC_SAMPLE_US);
    }
    return (uint16_t)(s / 32);
}

mode_reading board_mode(void) { return modesense_decode(board_mode_adc()); }

/* Two bursts about 1 ms apart (two time constants of the sense node) must decode to the same switches; a node
 * that is still moving after a switch change cannot satisfy both. */
mode_reading board_mode_stable(void) {
    mode_reading a = board_mode();
    sleep_us(200);
    mode_reading b = board_mode();
    if (a.bits != b.bits) b.bits = -1, b.mode = MODE_UNKNOWN, b.fwe = -1;
    return b;
}

static bool risky(mode_reading r) {
    if (r.bits < 0) return true;
    return r.fwe == 1 && (r.mode == MODE_BOOT || r.mode == MODE_UPRG || r.mode == MODE_UBOOT ||
                          r.mode == MODE_OTHER);
}

bool board_reset_is_risky(void) {
    if (risky(board_mode_stable())) return true;
    if (latched_known && risky(modesense_decode(modesense_expected(latched_bits)))) return true;
    return false;
}

/* Assert reset -> set the clock the selection wants -> wait -> record the switch state -> release.
 * When the CPU may be writing its own flash (FWE high in mode 4/6/8, or switches unreadable) the cycle needs the
 * arm, which it consumes. The risk is evaluated once, here, and nowhere else: callers that must never spend an
 * arm (boot, auto clock) pass may_use_arm = false and are simply refused. A refusal leaves RST_DRV untouched. */
int board_reset_cycle(uint32_t ms, bool may_use_arm) {
    if (board_reset_is_risky() && !(may_use_arm && proto_take_arm())) return E_NOTARMED;
    rst_drive(true);                                        /* assert (Q1 pulls ~MR low) */
    wait_ms(1);
    mode_reading r = board_mode_stable();
    uint32_t want = clk_wanted_hz(r);
    int clk_rc = want != clk_hz() ? clk_set_hz(want) : 0;   /* refused -> the old clock keeps running */
    wait_ms(ms < 1 ? 1 : ms);                               /* > 100 us (23.9.9); clock settles under reset */
    r = board_mode_stable();                                /* what the SH7058 will latch */
    latched_known = r.bits >= 0;
    latched_bits = r.bits;
    rst_drive(false);                                       /* release; MAX811 adds 140-560 ms */
    release_ms = now_ms();
    /* usable at max(release, T_5V_UP_MAX_MS after RP2350 start) + MAX811 timeout + settling */
    ready_delay_ms = (release_ms < T_5V_UP_MAX_MS ? T_5V_UP_MAX_MS - release_ms : 0) + T_MAX811_MAX_MS + T_SETTLE_MS;
    return clk_rc ? E_CLOCK : 0;                            /* board_gate still checks clk_hz() per operation */
}

int board_latched_bits(void) { return latched_known ? latched_bits : -1; }

/* Elapsed time is an unsigned difference, so it stays correct across the 49.7-day wrap of the millisecond clock. */
int32_t board_ready_in_ms(void) {
    if (!latched_known) return -1;
    uint32_t elapsed = now_ms() - release_ms;
    return elapsed >= ready_delay_ms ? 0 : (int32_t)(ready_delay_ms - elapsed);
}

bool board_switches_changed(void) {
    if (!latched_known) return false;
    return board_mode_stable().bits != latched_bits;
}

int board_gate(enum need need) {
    if (!latched_known) return E_LATCH;
    mode_reading cur = board_mode_stable();
    if (cur.bits != latched_bits) return E_LATCH;
    if (board_ready_in_ms() > 0) return E_BUSY;
    switch (need) {
    case NEED_PROM:
        if (cur.mode != MODE_PROM) return E_MODE;
        if (clk_hz() != 6000000) return E_CLOCK;        /* Table 23.13: programmer mode = 6 MHz input */
        return 0;
    case NEED_AUD:
        if (!(cur.mode == MODE_RUN || cur.mode == MODE_UPRG || cur.mode == MODE_UBOOT)) return E_MODE;
        return clk_hz() ? 0 : E_CLOCK;
    case NEED_JTAG:
        if (!(cur.mode == MODE_RUN || cur.mode == MODE_UPRG || cur.mode == MODE_UBOOT || cur.mode == MODE_BOOT))
            return E_MODE;
        return clk_hz() ? 0 : E_CLOCK;
    }
    return E_MODE;
}

void board_yield(void) {
    tud_task();
    bridge_pump();
}
