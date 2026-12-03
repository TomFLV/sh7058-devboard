/* Simulator HAL: stand-ins for the pico-sdk and TinyUSB calls the firmware uses, so the UNMODIFIED firmware
 * sources (src/main.c, board.c, prom.c, aud.c, clk.c, proto.c, modesense.c, crc32.c) run on a PC or in a browser
 * against a model of the board and the SH7058 (sim.c). This is the firmware's own C code executing, not an
 * instruction-level emulation of the RP2350. */
#ifndef SHDEV_SIM_HAL_H
#define SHDEV_SIM_HAL_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef unsigned int uint;
typedef uint64_t absolute_time_t;      /* simulated microseconds since RP2350 start */

/* ---- gpio ---- */
#define NUM_BANK0_GPIOS 48
#define GPIO_OUT true
#define GPIO_IN false
enum { GPIO_SLEW_RATE_SLOW, GPIO_SLEW_RATE_FAST };
enum { GPIO_DRIVE_STRENGTH_2MA, GPIO_DRIVE_STRENGTH_4MA, GPIO_DRIVE_STRENGTH_8MA, GPIO_DRIVE_STRENGTH_12MA };
void gpio_init(uint pin);
void gpio_put(uint pin, bool value);
bool gpio_get(uint pin);
void gpio_set_dir(uint pin, bool out);
void gpio_disable_pulls(uint pin);
void gpio_set_pulls(uint pin, bool up, bool down);
void gpio_set_input_enabled(uint pin, bool enabled);
void gpio_set_dir_in_masked64(uint64_t mask);
void gpio_set_dir_out_masked64(uint64_t mask);
void gpio_put_masked64(uint64_t mask, uint64_t value);
uint64_t gpio_get_all64(void);
void gpio_set_slew_rate(uint pin, int slew);
void gpio_set_drive_strength(uint pin, int drive);

/* ---- adc ---- */
void adc_init(void);
void adc_gpio_init(uint pin);
void adc_select_input(uint input);
uint16_t adc_read(void);

/* ---- time ---- */
void busy_wait_us(uint64_t us);
void sleep_us(uint64_t us);
void sleep_ms(uint32_t ms);
absolute_time_t get_absolute_time(void);
uint32_t to_ms_since_boot(absolute_time_t t);
absolute_time_t make_timeout_time_ms(uint32_t ms);
bool time_reached(absolute_time_t t);

/* ---- clocks ---- */
enum { clk_sys = 0 };
bool set_sys_clock_khz(uint32_t khz, bool required);
uint32_t clock_get_hz(int clk);

/* ---- pio (only what src/clk.c uses: one state machine producing a square wave) ---- */
typedef struct sim_pio { int unused; } *PIO;
extern struct sim_pio sim_pio0;
#define pio0 (&sim_pio0)               /* an address constant, as in the SDK (src/clk.c uses it as an initialiser) */
typedef struct { uint set_pin; } pio_sm_config;
typedef struct { int unused; } pio_program_t;
extern const pio_program_t sqwave_program;
enum { pio_pins = 0 };
pio_sm_config sqwave_program_get_default_config(uint offset);
void pio_set_gpio_base(PIO pio, uint base);
uint pio_add_program(PIO pio, const pio_program_t *p);
void pio_gpio_init(PIO pio, uint pin);
void sm_config_set_set_pins(pio_sm_config *c, uint pin, uint count);
void pio_sm_init(PIO pio, uint sm, uint offset, const pio_sm_config *c);
void pio_sm_set_consecutive_pindirs(PIO pio, uint sm, uint pin, uint count, bool out);
void pio_sm_set_pins_with_mask64(PIO pio, uint sm, uint64_t values, uint64_t mask);
void pio_sm_set_enabled(PIO pio, uint sm, bool enabled);
void pio_sm_exec(PIO pio, uint sm, uint instr);
uint pio_encode_set(int dest, uint value);
uint pio_encode_jmp(uint addr);
void pio_sm_set_clkdiv_int_frac8(PIO pio, uint sm, uint16_t div_int, uint8_t div_frac);
void pio_sm_restart(PIO pio, uint sm);

/* ---- TinyUSB CDC (interface 0 = control port) ---- */
void tusb_init(void);
void tud_task(void);
bool tud_mounted(void);
bool tud_cdc_n_connected(uint8_t itf);
uint32_t tud_cdc_n_available(uint8_t itf);
int32_t tud_cdc_n_read_char(uint8_t itf);
uint32_t tud_cdc_n_write(uint8_t itf, const void *buf, uint32_t n);
uint32_t tud_cdc_n_write_flush(uint8_t itf);
void tud_cdc_n_write_clear(uint8_t itf);
#endif
