/* SH7058 dev board rev D: RP2350B pin map (see REWORK_PLAN.md "Rev C/D"). */
#ifndef BOARD_H
#define BOARD_H
#include <stdint.h>
#include <stdbool.h>
#include "modesense.h"

#define PIN_A0      0       /* GPIO0-19  = A0-A19 = PE0-PE15, PF0-PF3 (3.3 V direct) */
#define PIN_D0      20      /* GPIO20-27 = D0-D7  = PH0-PH7 (3.3 V direct) */
#define PIN_CE      28      /* PL2  via TXB0108 (U13) */
#define PIN_OE      29      /* PL12 via TXB0108 */
#define PIN_WE      30      /* PL9  via TXB0108 */
#define PIN_AUDCK   31      /* via TXB0108 (U12) */
#define PIN_AUDSYNC 32
#define PIN_AUDATA0 33      /* 33-36 = AUDATA0-3 */
#define PIN_AUDRST  37      /* 100k pull-down on the 5 V side */
#define PIN_TCK     38      /* H-UDI, 3.3 V direct */
#define PIN_TMS     39
#define PIN_TDI     40
#define PIN_TDO     41      /* input */
#define PIN_TRST    42      /* 10k pull-down on board: TAP held in reset unless driven */
#define PIN_RST     43      /* low = pull MAX811 ~MR (via BAT54) = SH7058 reset; else high-Z */
#define PIN_UTX     44      /* UART0 TX -> TXB -> PC1/RxD1 */
#define PIN_URX     45      /* UART0 RX <- TXB <- PC0/TxD1 */
#define PIN_MODE    46      /* ADC6: MODE_SENSE resistor sum of FWE, MD2, MD1, MD0 */
#define PIN_CLK     47      /* PIO square wave -> SH7058 EXTAL (via solder jumper) */

#define MASK_A   (0xFFFFFull << PIN_A0)
#define MASK_D   (0xFFull << PIN_D0)
#define MASK_CTL ((1ull << PIN_CE) | (1ull << PIN_OE) | (1ull << PIN_WE))
#define MASK_AUD (0x7Full << PIN_AUDCK)

void board_init(void);           /* every CPU-facing pin -> input, no pulls, input buffer off */
void board_release(uint64_t mask);
mode_reading board_mode(void);   /* averaged ADC + decode */
mode_reading board_mode_stable(void);  /* two agreeing reads, else bits=-1 */
uint16_t board_mode_adc(void);
void board_reset_pulse(uint32_t ms);
uint32_t board_ms_since_reset(void);
void board_yield(void);          /* keep USB + UART bridge alive inside long operations */

/* clock (clk.c) */
void clk_init(void);
int clk_set_hz(uint32_t hz);     /* 0 = off (pin driven low) */
uint32_t clk_hz(void);
int clk_select(const char *sel); /* "auto" "10m" "6m" "off" */
const char *clk_selection(void);
void clk_auto_apply(void);       /* in auto: 6 MHz if switches say PROM, else 10 MHz */
#endif
