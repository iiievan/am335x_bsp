add_subdirectory(common/baremetal_runtime)
add_subdirectory(bootloader)
add_subdirectory(freertos)

if(AM335X_BOOT_FROM_SD)
    add_custom_target(am335x_sd_boot)
    add_dependencies(am335x_sd_boot am335x_boot am335x_freertos_sd_image)
endif()

add_subdirectory(hdmi_bars)

# These examples use the RTT backend directly.
if(TARGET am335x::log_rtt)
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
