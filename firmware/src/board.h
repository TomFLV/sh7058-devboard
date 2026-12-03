/* SH7058 dev board rev D: Stamp XL (RP2350B) pin map, from gen/design.py (source of truth). */
#ifndef BOARD_H
#define BOARD_H
#include <stdint.h>
#include <stdbool.h>
#include "modesense.h"

#define PIN_A0      0       /* GPIO0-19  = A0-A19 = PE0-PE15, PF0-PF3 (3.3 V direct) */
#define PIN_D0      20      /* GPIO20-27 = D0-D7  = PH0-PH7 (3.3 V direct) */
#define PIN_CE      28      /* R_CE  -> U12 SN74LVC8T245 (fixed A->B, always on) -> 1k -> PL2;  10k pull-up */
#define PIN_OE      29      /* R_OE  -> U12 -> 1k -> PL12; 10k pull-up */
#define PIN_WE      30      /* R_WE  -> U12 -> 1k -> PL9;  10k pull-up */
#define PIN_AUDCK   31      /* R_AUDCK -> U12 -> AUDCK; 100k pull-down */
#define PIN_AUDSYNC 32      /* R_AUDSYNC -> U12 -> AUDSYNC; 10k pull-up */
#define PIN_AUDATA0 33      /* 33-36 = AUDATA0-3 via U13/U14 SN74LVC2T45, direction = PIN_AUD_DIR */
#define PIN_TRST    37      /* ~TRST (direct) AND -> U12 -> AUDRST: shared debug reset, 1k pull-down */
#define PIN_TCK     38      /* H-UDI, 3.3 V direct */
#define PIN_TMS     39
#define PIN_TDI     40
#define PIN_TDO     41      /* input */
#define PIN_AUD_DIR 42      /* high = RP -> SH, low = SH -> RP (100k pull-down) */
#define PIN_RST     43      /* RST_DRV: HIGH = 2N7002 pulls MAX811 ~MR = SH7058 in reset; 100k pull-down */
#define PIN_UTX     44      /* UART0 TX -> U12 -> 1k -> PC1/RxD1; 10k pull-up */
#define PIN_URX     45      /* UART0 RX <- 10k/20k divider <- PC0/TxD1 */
#define PIN_MODE    46      /* ADC6: MODE_SENSE resistor sum of FWE, MD2, MD1, MD0 */
#define PIN_CLK     47      /* RP_CLK PIO square wave -> RPCLK jumper -> SH7058 EXTAL */

#define MASK_A    (0xFFFFFull << PIN_A0)
#define MASK_D    (0xFFull << PIN_D0)
#define MASK_CTL  ((1ull << PIN_CE) | (1ull << PIN_OE) | (1ull << PIN_WE))
#define MASK_ADAT (0xFull << PIN_AUDATA0)
#define MASK_JTAG ((1ull << PIN_TCK) | (1ull << PIN_TMS) | (1ull << PIN_TDI))

/* power/reset timing (MAX811L Reset Active Timeout tRP 140..560 ms; MCP100 delays +5V ~350 ms typ) */
#define T_MAX811_MAX_MS   560u
#define T_5V_UP_MAX_MS    700u     /* budget for +5V (and the MAX811) to be up after RP2350 power-on: 2x typ */
#define T_SETTLE_MS       50u      /* programmer-mode setup tbmv >= 10 ms (Table 23.27) + margin */

enum need { NEED_PROM, NEED_AUD, NEED_JTAG };

void board_init(void);                 /* safe idle levels for every SH7058-facing pin; RST_DRV is NOT asserted */
void board_hiz(uint64_t mask);         /* input, no pulls, input buffer off */
mode_reading board_mode(void);
mode_reading board_mode_stable(void);  /* two agreeing reads, else bits = -1 */
uint16_t board_mode_adc(void);
void board_yield(void);                /* keep USB + UART bridge alive inside long operations */
bool board_host_stalled(void);         /* main.c: the host stopped reading the control port; abort long output */

/* Reset state machine. The SH7058 latches MD0-2/FWE-dependent mode at RES release, so every bus/AUD/JTAG
 * operation requires: a reset issued by this firmware since boot, current switches == switches at that reset,
 * and release + MAX811 max + settling elapsed. */
bool board_reset_is_risky(void);       /* FWE high in a CPU-running mode (BOOT/UPRG/UBOOT) or unreadable */
/* assert -> (auto) clock change -> wait -> release. A risky reset needs the arm: with may_use_arm it is taken
 * (single use); without (boot, auto clock) the cycle is refused and RST_DRV is not touched. */
int  board_reset_cycle(uint32_t ms, bool may_use_arm);
void board_reset_release(void);        /* drive RST_DRV low (not asserted) without a reset cycle */
int  board_gate(enum need need);       /* 0 or E_LATCH / E_MODE / E_BUSY / E_CLOCK */
int  board_latched_bits(void);         /* -1 = unknown */
int32_t board_ready_in_ms(void);       /* 0 when settled, -1 when no reset has been issued */
bool board_switches_changed(void);

/* clock (clk.c) */
void clk_init(void);
int clk_set_hz(uint32_t hz);           /* 0 = off (pin driven low) */
uint32_t clk_hz(void);
int clk_select(const char *sel);       /* "auto" "10m" "6m" "off": only records the selection */
const char *clk_selection(void);
uint32_t clk_wanted_hz(mode_reading r);/* frequency the selection asks for, given the switch reading */
#endif
