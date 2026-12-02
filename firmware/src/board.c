#include "board.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/adc.h"
#include "tusb.h"

_Static_assert(NUM_BANK0_GPIOS == 48, "build must target the RP2350B (48 GPIO) package");

static uint32_t last_reset_ms;
extern void bridge_pump(void);

void board_release(uint64_t mask) {
    gpio_set_dir_in_masked64(mask);
    for (uint p = 0; p < 48; p++) {
        if (!(mask >> p & 1)) continue;
        gpio_disable_pulls(p);            /* erratum E9: no pull-downs on inputs */
        gpio_set_input_enabled(p, false); /* and no input buffer while idle */
    }
}

void board_init(void) {
    /* Everything that faces the SH7058, except the UART bridge, MODE_SENSE and the clock. */
    uint64_t m = 0;
    for (uint p = 0; p <= PIN_RST; p++) m |= 1ull << p;
    for (uint p = 0; p <= PIN_RST; p++) {
        gpio_init(p);                     /* SIO, input, output latch 0 */
    }
    board_release(m);
    gpio_set_input_enabled(PIN_TDO, true);   /* TDO is a driven SH output; harmless to listen */
    adc_init();
    adc_gpio_init(PIN_MODE);              /* disables digital input + pulls */
    adc_select_input(PIN_MODE - 40);      /* RP2350B: ADC channel = GPIO - 40 */
    last_reset_ms = 0;
}

uint16_t board_mode_adc(void) {
    uint32_t s = 0;
    adc_select_input(PIN_MODE - 40);
    for (int i = 0; i < 32; i++) s += adc_read();
    return (uint16_t)(s / 32);
}

mode_reading board_mode(void) { return modesense_decode(board_mode_adc()); }

mode_reading board_mode_stable(void) {
    mode_reading a = board_mode();
    sleep_us(200);
    mode_reading b = board_mode();
    if (a.bits != b.bits) b.bits = -1, b.mode = MODE_UNKNOWN, b.fwe = -1;
    return b;
}

void board_reset_pulse(uint32_t ms) {
    gpio_put(PIN_RST, 0);
    gpio_set_dir(PIN_RST, GPIO_OUT);
    sleep_ms(ms < 1 ? 1 : ms);          /* manual 23.9.9: > 100 us; MAX811 then adds 140 ms */
    gpio_set_dir(PIN_RST, GPIO_IN);     /* back to high-Z: BAT54 blocks the 5 V ~MR pull-up */
    last_reset_ms = to_ms_since_boot(get_absolute_time()) + 140;   /* MAX811 timeout (typ) */
}

uint32_t board_ms_since_reset(void) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    return now > last_reset_ms ? now - last_reset_ms : 0;
}

void board_yield(void) {
    tud_task();
    bridge_pump();
}
