# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD pico CACHE STRING "Pico SDK board")
set(PICO_FLASH_SIZE_BYTES 2097152 CACHE STRING "Physical flash size in bytes")

if(NOT DEFINED PICO_SDK_PATH AND DEFINED ENV{PICO_SDK_PATH})
    set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
endif()
if(NOT DEFINED PICO_SDK_PATH)
    message(FATAL_ERROR "Set PICO_SDK_PATH to your Pico SDK installation.")
endif()
include("${PICO_SDK_PATH}/external/pico_sdk_import.cmake")

project(rp2040_adau1701 C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

pico_sdk_init()

add_executable(rp2040_adau1701
    main.cpp
    dsp.cpp
    display.cpp
    preset_store.cpp
)
target_link_libraries(rp2040_adau1701
    pico_stdlib
    hardware_flash
    hardware_gpio
    hardware_i2c
)

pico_enable_stdio_usb(rp2040_adau1701 1)
pico_enable_stdio_uart(rp2040_adau1701 0)
pico_add_extra_outputs(rp2040_adau1701)

set(PRESET_STORAGE_BYTES 8192)
add_custom_target(check_flash_fit ALL
    COMMAND ${CMAKE_COMMAND}
        "-DBINARY=${CMAKE_CURRENT_BINARY_DIR}/rp2040_adau1701.bin"
        "-DFLASH_SIZE=${PICO_FLASH_SIZE_BYTES}"
        "-DRESERVED_SIZE=${PRESET_STORAGE_BYTES}"
        -P "${CMAKE_CURRENT_LIST_DIR}/check_flash_size.cmake"
    DEPENDS rp2040_adau1701
    VERBATIM
)
