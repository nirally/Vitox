cmake_minimum_required(VERSION 3.13)

# Wi-Fi: the firmware keeps the network in flash, set up over USB by flash-picow.ps1, so one build works for everyone.
# For development a network can also be built in from wifi_secrets.cmake (not in git; see wifi_secrets.cmake.example).
# VITOX_RELEASE=ON never reads wifi_secrets.cmake: use it for every firmware that is shared.
option(VITOX_RELEASE "Shared firmware: no built-in Wi-Fi network" OFF)
if(NOT VITOX_RELEASE)
    include(${CMAKE_CURRENT_LIST_DIR}/wifi_secrets.cmake OPTIONAL)
else()
    unset(WIFI_SSID)
    unset(WIFI_PASSWORD)
endif()
if(DEFINED WIFI_SSID AND (WIFI_PASSWORD STREQUAL "your-password" OR WIFI_PASSWORD STREQUAL "TYPE-YOUR-WIFI-PASSWORD-HERE"))
    message(FATAL_ERROR "wifi_secrets.cmake still has the example password: type your real Wi-Fi password there")
endif()

set(PICO_BOARD pico_w CACHE STRING "Board type")
include(pico_sdk_import.cmake)
project(vitox_ds4_picow C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

set(FW_MAJOR 1)
set(FW_MINOR 1)
set(FW_PATCH 0)

add_executable(vitox_ds4_picow main.c ds4_bt.c ds4_report.c proto.c wifi_config.c)
target_include_directories(vitox_ds4_picow PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_compile_definitions(vitox_ds4_picow PRIVATE
    FW_MAJOR=${FW_MAJOR} FW_MINOR=${FW_MINOR} FW_PATCH=${FW_PATCH}
    CYW43_HOST_NAME=\"vitox-ds4-picow\"
    PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS=0
)
if(DEFINED WIFI_SSID AND NOT VITOX_RELEASE)
    target_compile_definitions(vitox_ds4_picow PRIVATE WIFI_SSID=\"${WIFI_SSID}\" WIFI_PASSWORD=\"${WIFI_PASSWORD}\")
    message(STATUS "Vitox DS4 bridge: built-in Wi-Fi network '${WIFI_SSID}' (development firmware, do not share)")
else()
    message(STATUS "Vitox DS4 bridge: no built-in Wi-Fi network (set up with flash-picow.ps1)")
endif()
target_compile_options(vitox_ds4_picow PRIVATE -Wall -Wno-unused-function)
target_link_libraries(vitox_ds4_picow
    pico_stdlib
    pico_cyw43_arch_lwip_poll
    pico_btstack_classic
    pico_btstack_cyw43
    pico_flash
    hardware_flash
)
option(COEX_EXPERIMENT "Cycle Wi-Fi power modes while a controller is connected and log Bluetooth timing" OFF)
if(COEX_EXPERIMENT)
    target_compile_definitions(vitox_ds4_picow PRIVATE COEX_EXPERIMENT)
endif()
pico_enable_stdio_usb(vitox_ds4_picow 1)
pico_enable_stdio_uart(vitox_ds4_picow 0)
pico_add_extra_outputs(vitox_ds4_picow)
