cmake_minimum_required(VERSION 3.13)

# SDK lookup order: -DPICO_SDK_PATH, then the pico-sdk submodule, then $ENV{PICO_SDK_PATH}
if(NOT PICO_SDK_PATH)
    if(EXISTS ${CMAKE_CURRENT_LIST_DIR}/pico-sdk/pico_sdk_init.cmake)
        set(PICO_SDK_PATH ${CMAKE_CURRENT_LIST_DIR}/pico-sdk)
    elseif(DEFINED ENV{PICO_SDK_PATH})
        set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
    else()
        message(FATAL_ERROR "pico-sdk not found. Run 'git submodule update --init --recursive' or set PICO_SDK_PATH.")
    endif()
endif()
message(STATUS "Using pico-sdk: ${PICO_SDK_PATH}")

# If no installed picotool is found (-Dpicotool_DIR or system), the SDK builds it from git.
# Point it at the picotool submodule instead of GitHub so the build works offline.
if(NOT PICOTOOL_GIT_REPOSITORY_URL AND EXISTS ${CMAKE_CURRENT_LIST_DIR}/picotool/CMakeLists.txt)
    set(PICOTOOL_GIT_REPOSITORY_URL ${CMAKE_CURRENT_LIST_DIR}/picotool)
endif()

# initialize the SDK directly
include(${PICO_SDK_PATH}/pico_sdk_init.cmake)

project(main)

# initialize the Raspberry Pi Pico SDK
pico_sdk_init()

add_executable(main
    main.c
    ws2812_pio/ws2812.c
    stairway/stairway_leds.c
    stairway/stairway_sensors.c
    modbus_master/modbus_master.c
    light_sensor/light_sensor.c
    settings/settings.c
    commands/commands.c
    button/button.c
    cli/cli.c
    network/network.c
    network/dhcp_server/dhcpserver.c
    network/dns_server/dnsserver.c
    network/http_server/http_server.c
    network/http_server/content.c
    network/http_server/settings.c
    network/http_server/sensors_view.c
)

target_compile_options(main PRIVATE -Wall -Werror)

pico_generate_pio_header(main ${CMAKE_CURRENT_LIST_DIR}/ws2812_pio/ws2812.pio)

target_include_directories(main PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/ws2812_pio
    ${CMAKE_CURRENT_LIST_DIR}/stairway
    ${CMAKE_CURRENT_LIST_DIR}/modbus_master
    ${CMAKE_CURRENT_LIST_DIR}/light_sensor
    ${CMAKE_CURRENT_LIST_DIR}/settings
    ${CMAKE_CURRENT_LIST_DIR}/commands
    ${CMAKE_CURRENT_LIST_DIR}/button
    ${CMAKE_CURRENT_LIST_DIR}/cli
    ${CMAKE_CURRENT_LIST_DIR}/network
    ${CMAKE_CURRENT_LIST_DIR}/network/dhcp_server
    ${CMAKE_CURRENT_LIST_DIR}/network/dns_server
    ${CMAKE_CURRENT_LIST_DIR}/network/http_server
    ${CMAKE_CURRENT_LIST_DIR}/
)

# Add pico_stdlib library which aggregates commonly used features
target_link_libraries(
    main pico_stdlib 
    pico_cyw43_arch_lwip_poll
    hardware_pio
    hardware_clocks
    hardware_uart
    hardware_adc
    hardware_watchdog
    pico_time
)

set_property(TARGET main APPEND_STRING PROPERTY LINK_FLAGS "-Wl,--print-memory-usage")

# enable usb output, disable uart output
pico_enable_stdio_usb(main 1)
pico_enable_stdio_uart(main 0)

# You can change the address below to change the address of the access point
pico_configure_ip4_address(main PRIVATE
        CYW43_DEFAULT_IP_AP_ADDRESS 192.168.4.1
        )

# create map/bin/hex/uf2 file in addition to ELF.
pico_add_extra_outputs(main)