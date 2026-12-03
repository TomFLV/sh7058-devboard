/* Simulated board + SH7058 for the unmodified firmware sources. See README.md in this directory for what the
 * model does and does not represent. */
#ifndef SHDEV_SIM_H
#define SHDEV_SIM_H
#include <stdint.h>
#include <stdbool.h>

#define SIM_USER_MAT 0x100000
#define SIM_BOOT_MAT 0x2000
#define SIM_RAM_BASE 0xFFFF0000u       /* SH7058 on-chip RAM, 48 KB */
#define SIM_RAM_SIZE 0xC000u

enum sim_fault {
    SIM_FAULT_NO_5V = 0,       /* +5V never comes up: RES stays low, the chip never drives the bus */
    SIM_FAULT_DATA_OPEN,       /* index = D line whose ball is open */
    SIM_FAULT_ADDR_OPEN,       /* index = A line whose ball is open (the chip sees it low) */
    SIM_FAULT_HOST_STALL,      /* the PC stops reading the control port */
};

void sim_power_on(void);                       /* reset the whole world to a cold start; flash contents are kept */
void sim_set_switches(int bits);               /* FWE<<3 | MD2<<2 | MD1<<1 | MD0 (FWE = the J9 shunt) */
int  sim_get_switches(void);
void sim_set_fault(int kind, int index, bool on);
void sim_set_bus_slowdown(double factor);      /* bus cycles take factor x real time; 0 = as fast as possible */
void sim_set_realtime(bool on);                /* idle time and reset waits track the wall clock (off for tests) */
void sim_press_reset_button(void);             /* board RESET button: MAX811 ~MR low for a moment */

void sim_host_attach(bool on);                 /* PC opens / closes the control port */
void sim_host_send(const char *line);          /* one command line from the PC */
void sim_on_line(void (*cb)(const char *line));/* one response line to the PC */

uint8_t *sim_flash(int mat);                   /* 0 = user MAT, 1 = user-boot MAT */
uint8_t *sim_ram(void);

/* Live view. JSON so the browser and the tests read the same thing. */
const char *sim_state_json(void);              /* pins, chip state, counters, recent events */
const char *sim_wave_json(uint32_t since_seq, int max);   /* pin samples newer than since_seq */

/* provided by the platform driver (native or WebAssembly) */
void sim_platform_sleep_ms(double ms);         /* let real time pass and the UI run; may return immediately */
void sim_platform_yield(void);                 /* called whenever the firmware yields (tud_task) */

int fw_main(void);                             /* the firmware's main(), renamed at compile time */
#endif
