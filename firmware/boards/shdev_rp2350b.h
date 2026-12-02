/* SH7058 dev board rev D: RP2350B (QFN-80, 48 GPIO), W25Q16 (2 MB), 12 MHz ABM8-272-T3. */
#ifndef _BOARDS_SHDEV_RP2350B_H
#define _BOARDS_SHDEV_RP2350B_H
pico_board_cmake_set(PICO_PLATFORM, rp2350)
#define PICO_RP2350A 0                       /* B package: GPIO0-47 */
#define PICO_BOOT_STAGE2_CHOOSE_W25Q080 1
#ifndef PICO_FLASH_SPI_CLKDIV
#define PICO_FLASH_SPI_CLKDIV 2
#endif
pico_board_cmake_set_default(PICO_FLASH_SIZE_BYTES, (2 * 1024 * 1024))
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (2 * 1024 * 1024)
#endif
#ifndef PICO_XOSC_STARTUP_DELAY_MULTIPLIER
#define PICO_XOSC_STARTUP_DELAY_MULTIPLIER 64
#endif
/* No default UART/LED/I2C/SPI: every GPIO faces the SH7058. */
#endif
