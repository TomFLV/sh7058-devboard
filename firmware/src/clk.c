/* SH7058 EXTAL clock from PIO0 SM0 on GPIO47. sysclk = 120 MHz:
 *   10 MHz = 120 / (2*6)  (DDU-native run modes)     6 MHz = 120 / (2*10)  (programmer mode, Table 23.13)
 * Pad: fast slew + 12 mA (EXTAL rise/fall <= 8 ns, Table 27.7). Frequency changes only happen with the
 * SH7058 held in reset (board_reset_cycle). Caveat: if the XTAL+XTAL2 jumpers are closed and RPCLK cut, the SH
 * runs from the 10 MHz crystal and NOTHING here can detect it: the 6 MHz interlock then reports a lie. */
#include <string.h>
#include "board.h"
#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "clk.pio.h"

static PIO pio = pio0;
static uint sm = 0, offset;
static uint32_t cur_hz;
static char selection[8] = "auto";

void clk_init(void) {
    pio_set_gpio_base(pio, 16);              /* PIO0 sees GPIO16-47 */
    offset = pio_add_program(pio, &sqwave_program);
    pio_gpio_init(pio, PIN_CLK);
    gpio_set_slew_rate(PIN_CLK, GPIO_SLEW_RATE_FAST);
    gpio_set_drive_strength(PIN_CLK, GPIO_DRIVE_STRENGTH_12MA);
    pio_sm_config c = sqwave_program_get_default_config(offset);
    sm_config_set_set_pins(&c, PIN_CLK, 1);  /* absolute GPIO number; SDK applies the base */
    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_consecutive_pindirs(pio, sm, PIN_CLK, 1, true);
    pio_sm_set_pins_with_mask64(pio, sm, 0, 1ull << PIN_CLK);
    cur_hz = 0;
}

int clk_set_hz(uint32_t hz) {
    uint32_t sys = clock_get_hz(clk_sys);
    /* Integer divider only: exact frequency, 50 % duty. Checked BEFORE touching the running clock, so a refused
     * request leaves the output and clk_hz() exactly as they were. */
    if (hz && (sys % (2 * hz) || sys / (2 * hz) > 0xFFFF)) return -1;
    pio_sm_set_enabled(pio, sm, false);
    if (hz == 0) {
        pio_sm_exec(pio, sm, pio_encode_set(pio_pins, 0));
        cur_hz = 0;
        return 0;
    }
    pio_sm_set_clkdiv_int_frac8(pio, sm, (uint16_t)(sys / (2 * hz)), 0);
    pio_sm_restart(pio, sm);
    pio_sm_exec(pio, sm, pio_encode_jmp(offset));
    pio_sm_set_enabled(pio, sm, true);
    cur_hz = hz;
    return 0;
}

uint32_t clk_hz(void) { return cur_hz; }
const char *clk_selection(void) { return selection; }

uint32_t clk_wanted_hz(mode_reading r) {
    if (!strcmp(selection, "10m")) return 10000000;
    if (!strcmp(selection, "6m")) return 6000000;
    if (!strcmp(selection, "off")) return 0;
    if (r.bits < 0) return cur_hz ? cur_hz : 10000000;  /* unreadable: keep what runs */
    return r.mode == MODE_PROM ? 6000000 : 10000000;
}

int clk_select(const char *sel) {
    if (strcmp(sel, "auto") && strcmp(sel, "10m") && strcmp(sel, "6m") && strcmp(sel, "off")) return -1;
    strncpy(selection, sel, sizeof selection - 1);
    return 0;
}
