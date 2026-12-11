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

function(am335x_use_usb1_touch target)
    set(touch_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/common/usb1_touch")
    set(host_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/usb1_device_info/src")
    target_sources(${target} PRIVATE
        "${touch_dir}/UsbTouch.cpp"
        "${host_dir}/Usb1HostPort.cpp"
        "${host_dir}/DeviceEnumerator.cpp")
    target_include_directories(${target} PRIVATE "${touch_dir}" "${host_dir}")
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
add_subdirectory(usb1_device_info)

# These examples use the RTT backend directly.
if(TARGET am335x::log_rtt)
    add_subdirectory(hdmi_touch)
    add_subdirectory(edma_test)
    add_subdirectory(uart_dma)
    add_subdirectory(uart_cli)
    add_subdirectory(sd_blocks)
    add_subdirectory(i2c_eeprom)

    # FatFs must be vendored under thirdparty/ff16. See sd_fatfs/README.md.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/ff16/source/ff.c")
        add_subdirectory(sd_fatfs)
    else()
        message(STATUS "FatFs sources not found under thirdparty/ff16/source/ff.c - skipping am335x_sd_fatfs")
    endif()
endif()
