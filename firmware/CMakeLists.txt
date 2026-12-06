cmake_minimum_required(VERSION 3.13)

# Waveshare Core2350B1/B2 (RP2350B, PSRAM on GPIO47). For another RP2350B
# board with PSRAM: cmake -DPICO_BOARD=<board> -DCAPTURE_PSRAM_CS_PIN=<gpio>
set(PICO_BOARD waveshare_core2350b CACHE STRING "Board type")
list(APPEND PICO_BOARD_HEADER_DIRS ${CMAKE_CURRENT_LIST_DIR}/boards)
set(PICO_PLATFORM rp2350-arm-s CACHE STRING "Platform")

include(pico_sdk_import.cmake)

project(msx_vdp_capture C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

set(CORE_DIR ${CMAKE_CURRENT_LIST_DIR}/../core)
set(FATFS_DIR ${CMAKE_CURRENT_LIST_DIR}/lib/fatfs)

add_executable(msx_vdp_capture
    src/main.c
    src/bus.c
    src/audio.c
    src/storage.c
    src/sd_spi.c
    src/diskio.c
    src/config.c
    src/ui.c
    src/psram.c
    ${CORE_DIR}/v9968.c
    ${CORE_DIR}/v9968_cmd.c
    ${CORE_DIR}/v9968_render.c
    ${CORE_DIR}/geo3d.c
    ${CORE_DIR}/v9990.c
    ${CORE_DIR}/v9990_cmd.c
    ${CORE_DIR}/v9990_render.c
    ${CORE_DIR}/snoop.c
    ${CORE_DIR}/capture.c
    ${CORE_DIR}/videnc.c
    ${CORE_DIR}/avi.c
    ${CORE_DIR}/png.c
    ${FATFS_DIR}/ff.c
    ${FATFS_DIR}/ffunicode.c
)

pico_generate_pio_header(msx_vdp_capture ${CMAKE_CURRENT_LIST_DIR}/src/bus.pio)
pico_generate_pio_header(msx_vdp_capture ${CMAKE_CURRENT_LIST_DIR}/src/audio.pio)

target_include_directories(msx_vdp_capture PRIVATE src ${CORE_DIR} ${FATFS_DIR})
target_compile_definitions(msx_vdp_capture PRIVATE
    PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS=0
    V9990_EXTERNAL_BUFFERS=1       # the V9990 renderer's buffers live in the pool (main.c)
)
target_compile_options(msx_vdp_capture PRIVATE -Wall -Wextra -Wno-unused-parameter -O2)
# the command engine has many specialised copies: -Os keeps them in the SRAM
set_source_files_properties(${CORE_DIR}/v9968_cmd.c PROPERTIES COMPILE_OPTIONS "-Os")
set_source_files_properties(${FATFS_DIR}/ff.c ${FATFS_DIR}/ffunicode.c PROPERTIES COMPILE_OPTIONS "-w")

set(CAPTURE_PSRAM_CS_PIN "" CACHE STRING "PSRAM CS GPIO for boards other than the Core2350B")
if(CAPTURE_PSRAM_CS_PIN)
    target_compile_definitions(msx_vdp_capture PRIVATE CAPTURE_PSRAM_CS_PIN=${CAPTURE_PSRAM_CS_PIN})
endif()

target_link_libraries(msx_vdp_capture
    pico_stdlib
    pico_multicore
    hardware_pio
    hardware_dma
    hardware_pwm
    hardware_spi
    hardware_clocks
    hardware_watchdog
)

# USB CDC (through the Core2350B FFC + Waveshare USB adapter): status and commands
pico_enable_stdio_usb(msx_vdp_capture 1)
pico_enable_stdio_uart(msx_vdp_capture 0)

# Run everything from SRAM: core1 (bus) and the render interrupt never wait
# for the flash, which shares the QMI with the PSRAM. Only main-loop code
# (files, settings, printf) stays in flash: see memmap_capture.ld.
pico_set_binary_type(msx_vdp_capture copy_to_ram)
pico_set_linker_script(msx_vdp_capture ${CMAKE_CURRENT_LIST_DIR}/memmap_capture.ld)

pico_add_extra_outputs(msx_vdp_capture)
