# Compile the selected profile with the firmware's log options and port headers.
function(am335x_use_board_init target profile)
    set(init_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/common/board_init")
    target_sources(${target} PRIVATE "${init_dir}/${profile}.cpp")
    target_include_directories(${target} PRIVATE "${init_dir}")
endfunction()

function(am335x_use_hdmi_display target)
    set(display_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/common/hdmi_display")
    target_sources(${target} PRIVATE "${display_dir}/HdmiDisplay.cpp")
    target_include_directories(${target} PRIVATE "${display_dir}")
endfunction()

option(AM335X_USB1_HS_NEGOTIATION "Allow USB1 host high-speed negotiation during reset" OFF)
option(AM335X_USB1_USE_IRQ "Drive USB1 host events through AINTC IRQ 19" ON)
option(AM335X_USB0_HS_NEGOTIATION "Allow High-Speed chirp negotiation on USB0 Device" ON)

function(am335x_use_usb1_host target)
    set(host_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/usb1_device_info/src")
    target_sources(${target} PRIVATE
        "${host_dir}/DeviceEnumerator.cpp")
    target_include_directories(${target} PRIVATE "${host_dir}")
    target_compile_definitions(${target} PRIVATE
        AM335X_USB1_HS_NEGOTIATION=$<BOOL:${AM335X_USB1_HS_NEGOTIATION}>
        AM335X_USB1_USE_IRQ=$<BOOL:${AM335X_USB1_USE_IRQ}>)
endfunction()

function(am335x_use_usb1_touch target)
    set(touch_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/common/usb1_touch")
    am335x_use_usb1_host(${target})
    target_sources(${target} PRIVATE "${touch_dir}/UsbTouch.cpp")
    target_include_directories(${target} PRIVATE "${touch_dir}")
endfunction()

if(CMAKE_BUILD_TYPE STREQUAL "Release" OR NOT TARGET am335x::log_rtt)
    set(hdmi_default_log UART0)
else()
    set(hdmi_default_log RTT)
endif()
set(AM335X_HDMI_LOG ${hdmi_default_log} CACHE STRING "HDMI examples log output: RTT, UART0, or BOTH")
set_property(CACHE AM335X_HDMI_LOG PROPERTY STRINGS RTT UART0 BOTH)

function(am335x_use_hdmi_logging target)
    set(log_rtt 0)
    set(log_uart 0)
    if(AM335X_HDMI_LOG STREQUAL "RTT" OR AM335X_HDMI_LOG STREQUAL "BOTH")
        if(NOT TARGET am335x::log_rtt)
            message(FATAL_ERROR "HDMI RTT logging requires AM335X_BSP_ENABLE_RTT_BACKEND=ON")
        endif()
        target_link_libraries(${target} PRIVATE am335x::log_rtt)
        set(log_rtt 1)
    endif()
    if(AM335X_HDMI_LOG STREQUAL "UART0" OR AM335X_HDMI_LOG STREQUAL "BOTH")
        set(log_uart 1)
    endif()
    if(NOT log_rtt AND NOT log_uart)
        message(FATAL_ERROR "AM335X_HDMI_LOG must be RTT, UART0, or BOTH")
    endif()
    target_compile_definitions(${target} PRIVATE
        AM335X_BAREMETAL_LOG_RTT=${log_rtt}
        AM335X_BAREMETAL_LOG_UART=${log_uart})
endfunction()

set(AM335X_SD_IMAGES OFF)
if(CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo)$")
    set(AM335X_SD_IMAGES ON)
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
endif()

add_subdirectory(common/baremetal_runtime)
add_subdirectory(bootloader)
add_subdirectory(freertos)

add_subdirectory(hdmi_bars)
add_subdirectory(hdmi_mouse)
add_subdirectory(hdmi_mouse_tinyusb)
add_subdirectory(hdmi_touch)
add_subdirectory(usb0_cdc_console)
add_subdirectory(repliclay_stepper_test)
add_subdirectory(usb0_msc_sd)
add_subdirectory(usb0_cdc_msc)
add_subdirectory(usb1_device_info)

# These examples use the RTT backend directly.
if(TARGET am335x::log_rtt)
    add_subdirectory(edma_test)
    add_subdirectory(uart_dma)
    add_subdirectory(uart_cli)
    add_subdirectory(sd_blocks)
    add_subdirectory(emmc_probe)
    add_subdirectory(i2c_eeprom)

    # FatFs must be vendored under thirdparty/ff16. See sd_fatfs/README.md.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/ff16/source/ff.c")
        add_subdirectory(sd_fatfs)
    else()
        message(STATUS "FatFs sources not found under thirdparty/ff16/source/ff.c - skipping am335x_sd_fatfs")
    endif()
endif()
