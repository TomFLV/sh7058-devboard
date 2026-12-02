cmake_minimum_required(VERSION 3.13)
set(PICO_BOARD shdev_stampxl)
set(PICO_BOARD_HEADER_DIRS ${CMAKE_CURRENT_LIST_DIR}/boards)
set(PICO_PLATFORM rp2350-arm-s)
include(pico_sdk_import.cmake)
project(shdev C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_executable(shdev
    src/main.c src/proto.c src/modesense.c src/crc32.c src/board.c src/clk.c
    src/prom.c src/aud.c src/bridge.c src/usb_descriptors.c)
pico_generate_pio_header(shdev ${CMAKE_CURRENT_LIST_DIR}/src/clk.pio)
target_include_directories(shdev PRIVATE src)
target_compile_options(shdev PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_compile_definitions(shdev PRIVATE SHDEV_FW_VERSION="0.2.0")
target_link_libraries(shdev PRIVATE pico_stdlib pico_unique_id hardware_adc hardware_pio
    hardware_uart hardware_clocks hardware_powman tinyusb_device)
pico_enable_stdio_usb(shdev 0)
pico_enable_stdio_uart(shdev 0)
pico_add_extra_outputs(shdev)
