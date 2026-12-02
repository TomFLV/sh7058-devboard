/* SH7058 EXTAL clock from PIO0 SM0 on GPIO47. sysclk = 120 MHz:
 *   10 MHz = 120 / (2*6)  (DDU-native run modes)     6 MHz = 120 / (2*10)  (programmer mode, Table 23.13) */
#include <string.h>
#include "board.h"
#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "hardware/clocks.h"
#include "clk.pio.h"

static PIO pio = pio0;
static uint sm = 0, offset;
static uint32_t cur_hz;
static char selection[8] = "auto";

void clk_init(void) {
    pio_set_gpio_base(pio, 16);              /* PIO0 sees GPIO16-47 */
    offset = pio_add_program(pio, &sqwave_program);
    pio_gpio_init(pio, PIN_CLK);
    pio_sm_config c = sqwave_program_get_default_config(offset);
    sm_config_set_set_pins(&c, PIN_CLK, 1);  /* absolute GPIO number; SDK applies the base */
    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_consecutive_pindirs(pio, sm, PIN_CLK, 1, true);
    pio_sm_set_pins_with_mask64(pio, sm, 0, 1ull << PIN_CLK);
    cur_hz = 0;
}

int clk_set_hz(uint32_t hz) {
    uint32_t sys = clock_get_hz(clk_sys);
    pio_sm_set_enabled(pio, sm, false);
    if (hz == 0) {
        pio_sm_exec(pio, sm, pio_encode_set(pio_pins, 0));
        cur_hz = 0;
        return 0;
    }
    if (sys % (2 * hz)) return -1;           /* integer divider only: exact frequency, 50 % duty */
    pio_sm_set_clkdiv_int_frac8(pio, sm, (uint16_t)(sys / (2 * hz)), 0);
    pio_sm_restart(pio, sm);
    pio_sm_exec(pio, sm, pio_encode_jmp(offset));
    pio_sm_set_enabled(pio, sm, true);
    cur_hz = hz;
    return 0;
}

uint32_t clk_hz(void) { return cur_hz; }
const char *clk_selection(void) { return selection; }

void clk_auto_apply(void) {
    if (strcmp(selection, "auto")) return;
    mode_reading r = board_mode_stable();
    uint32_t want = (r.mode == MODE_PROM) ? 6000000 : 10000000;
    if (r.bits < 0) want = 10000000;         /* unreadable switches: DDU-native clock */
    if (want != cur_hz) clk_set_hz(want);
}

int clk_select(const char *sel) {
    uint32_t hz;
    if (!strcmp(sel, "auto")) hz = 1;
    else if (!strcmp(sel, "10m")) hz = 10000000;
    else if (!strcmp(sel, "6m")) hz = 6000000;
    else if (!strcmp(sel, "off")) hz = 0;
    else return -1;
    strncpy(selection, sel, sizeof selection - 1);
    if (hz == 1) clk_auto_apply();
    else clk_set_hz(hz);
    return 0;
}
