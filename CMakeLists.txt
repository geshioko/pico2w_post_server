cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.2.0)
set(toolchainVersion 14_2_Rel1)
set(picotoolVersion 2.2.0-a4)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico2_w CACHE STRING "Board type")

include(pico_sdk_import.cmake)

project(pico_wifi_text_bridge C CXX ASM)

pico_sdk_init()

# Windows 11 (KB5124008+) rejects the SDK's TinyUSB NCM driver with Code 10; see the file
include(cmake/tinyusb_ncm_fix.cmake)

# Embed web/<name>.html as <name>_html[] in generated/<name>_html.h
set(GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(WEB_HEADERS)
foreach(page viewer sender)
    set(src ${CMAKE_CURRENT_LIST_DIR}/web/${page}.html)
    set(hdr ${GEN_DIR}/${page}_html.h)
    add_custom_command(
        OUTPUT ${hdr}
        COMMAND ${CMAKE_COMMAND} -DIN=${src} -DOUT=${hdr} -DNAME=${page}_html
                -P ${CMAKE_CURRENT_LIST_DIR}/cmake/embed.cmake
        DEPENDS ${src} ${CMAKE_CURRENT_LIST_DIR}/cmake/embed.cmake
        COMMENT "Embedding web/${page}.html"
    )
    list(APPEND WEB_HEADERS ${hdr})
endforeach()

add_executable(pico_wifi_text_bridge
    src/main.c
    src/usb_net.c
    src/usb_descriptors.c
    src/dhcp_server.c
    src/http_server.c
    src/message.c
    src/body_parse.c
    ${WEB_HEADERS}
)

# config.h (all user settings) lives in the project root
target_include_directories(pico_wifi_text_bridge PRIVATE ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_CURRENT_LIST_DIR}/src ${GEN_DIR} ${TINYUSB_NCM_DIR})

# By default the SDK's malloc() halts the whole system when memory runs out. The HTTP
# server and lwIP check for NULL instead: that one request fails, everything else goes on.
target_compile_definitions(pico_wifi_text_bridge PRIVATE PICO_MALLOC_PANIC=0)

target_link_libraries(pico_wifi_text_bridge
    pico_stdlib
    hardware_watchdog
    pico_unique_id
    pico_rand
    pico_cyw43_arch_lwip_poll
    tinyusb_device
)

# USB is used for the network interface, so debug output goes to UART0 (GP0/GP1)
pico_enable_stdio_usb(pico_wifi_text_bridge 0)
pico_enable_stdio_uart(pico_wifi_text_bridge 1)

pico_set_program_name(pico_wifi_text_bridge "pico_wifi_text_bridge")
pico_add_extra_outputs(pico_wifi_text_bridge)
