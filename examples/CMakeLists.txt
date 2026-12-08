set(AM335X_SD_IMAGES OFF)
if(CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo)$")
    set(AM335X_SD_IMAGES ON)
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
endif()

add_subdirectory(common/baremetal_runtime)
add_subdirectory(bootloader)
add_subdirectory(freertos)

add_subdirectory(hdmi_bars)

# These examples use the RTT backend directly.
if(TARGET am335x::log_rtt)
    add_subdirectory(edma_test)
    add_subdirectory(uart_dma)
    add_subdirectory(uart_cli)
    add_subdirectory(sd_blocks)
    add_subdirectory(i2c_eeprom)
    add_subdirectory(usb1_device_info)

    # FatFs must be vendored under thirdparty/ff16. See sd_fatfs/README.md.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/ff16/source/ff.c")
        add_subdirectory(sd_fatfs)
    else()
        message(STATUS "FatFs sources not found under thirdparty/ff16/source/ff.c - skipping am335x_sd_fatfs")
    endif()
endif()
