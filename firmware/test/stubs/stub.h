/* Host stand-ins for the few pico-sdk / TinyUSB calls src/board.c uses, so its reset and gate logic can be unit
 * tested without hardware. The definitions and the simulated world live in test_board.c. */
#ifndef SHDEV_TEST_STUB_H
#define SHDEV_TEST_STUB_H
#include <stdint.h>
#include <stdbool.h>

typedef unsigned int uint;
typedef uint64_t absolute_time_t;      /* simulated microseconds since boot */

#define NUM_BANK0_GPIOS 48
#define GPIO_OUT true
#define GPIO_IN false

void gpio_init(uint pin);
void gpio_put(uint pin, bool value);
void gpio_set_dir(uint pin, bool out);
void gpio_disable_pulls(uint pin);
void gpio_set_input_enabled(uint pin, bool enabled);
void gpio_set_dir_in_masked64(uint64_t mask);

void adc_init(void);
void adc_gpio_init(uint pin);
void adc_select_input(uint input);
uint16_t adc_read(void);

void busy_wait_us(uint64_t us);
void sleep_us(uint64_t us);
absolute_time_t get_absolute_time(void);
uint32_t to_ms_since_boot(absolute_time_t t);
absolute_time_t make_timeout_time_ms(uint32_t ms);
bool time_reached(absolute_time_t t);

void tud_task(void);
#endif
