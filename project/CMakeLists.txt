cmake_minimum_required(VERSION 3.15)

set(PICO_SDK_PATH "C:/Repositories/pico/pico-sdk" CACHE PATH "Path to Raspberry Pi Pico SDK")
set(PICO_BOARD pico)
set(PICO_PLATFORM rp2040)

include(pico_sdk_import.cmake)

project(flower_pedal C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

add_executable(flower_pedal
    ${CMAKE_CURRENT_SOURCE_DIR}/main.c
)

target_link_libraries(flower_pedal
    pico_stdlib
    hardware_adc
    hardware_pwm
    hardware_uart
    m
)

pico_set_linker_script(flower_pedal ${CMAKE_CURRENT_SOURCE_DIR}/memmap_rp2040.ld)
pico_enable_stdio_uart(flower_pedal 0)
pico_enable_stdio_usb(flower_pedal 0)
pico_add_extra_outputs(flower_pedal)
