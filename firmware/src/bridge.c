/* CDC1 <-> UART0 (GPIO44 TX -> U12 SN74LVC8T245 -> 1k -> PC1/RxD1, GPIO45 RX <- 10k/20k divider <- PC0/TxD1).
 * Dumb byte pass-through only: the firmware never generates, inspects or filters bytes here, so it
 * can never issue a Renesas boot-mode command by itself. */
#include "board.h"
#include "pico/stdlib.h"
#include "hardware/uart.h"
#include "hardware/gpio.h"
#include "tusb.h"

#define BR_ITF 1

void bridge_init(uint32_t baud) {
    uart_init(uart0, baud);                       /* GPIO44/45 are UART0 TX/RX on RP2350 (F2) */
    gpio_set_function(PIN_UTX, GPIO_FUNC_UART);
    gpio_set_function(PIN_URX, GPIO_FUNC_UART);
    gpio_disable_pulls(PIN_URX);
}

int bridge_baud(uint32_t baud) { uart_set_baudrate(uart0, baud); return 0; }

void bridge_pump(void) {
    uint8_t b[64];
    if (tud_cdc_n_connected(BR_ITF) || tud_cdc_n_available(BR_ITF)) {
        uint32_t n = tud_cdc_n_read(BR_ITF, b, sizeof b);
        for (uint32_t i = 0; i < n; i++) uart_putc_raw(uart0, (char)b[i]);
    }
    uint32_t n = 0;
    while (uart_is_readable(uart0) && n < sizeof b) b[n++] = (uint8_t)uart_getc(uart0);
    if (n && tud_cdc_n_connected(BR_ITF)) {
        tud_cdc_n_write(BR_ITF, b, n);
        tud_cdc_n_write_flush(BR_ITF);
    }
}

void tud_cdc_line_coding_cb(uint8_t itf, cdc_line_coding_t const *lc) {
    if (itf == BR_ITF && lc->bit_rate >= 300 && lc->bit_rate <= 1000000) uart_set_baudrate(uart0, lc->bit_rate);
}
