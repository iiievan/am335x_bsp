option(AM335X_SD_BOOT_TRACE "Log SD loader sink test and first sector reads" OFF)
option(AM335X_BOOT_LOG_UART "Mirror bootloader logs to polling UART0" ON)
option(AM335X_BOOT_LOG_RTT "Include RTT in bootloader" OFF)
set(AM335X_BOOT_UART_BREAK_MS 350 CACHE STRING "UART0 break window in ms for entering MLO JTAG debug mode (0 disables)")

function(add_am335x_bootloader target from_sd ddr_lab log_uart log_rtt)
    set(boot_log_libraries)
    if(log_rtt)
        if(NOT TARGET am335x::log_rtt)
            message(FATAL_ERROR "${target}: RTT requires AM335X_BSP_ENABLE_RTT_BACKEND=ON")
        endif()
        list(APPEND boot_log_libraries am335x::log_rtt)
        if(from_sd)
            # The SD loader and its stacks occupy part of the upper SRAM bank.
            set(BOOT_SRAM_LENGTH 0x1D800)
            set(BOOT_RTT_ORIGIN 0x4030DC00)
            set(BOOT_RTT_LENGTH 0x2000)
        else()
            set(BOOT_SRAM_LENGTH 0xFC00)
            set(BOOT_RTT_ORIGIN 0x40300000)
            set(BOOT_RTT_LENGTH 0xFC00)
        endif()
    else()
        set(BOOT_SRAM_LENGTH 0x1FC00)
        if(from_sd)
            # The SD loader reserves the last KiB for exception vectors.
            set(BOOT_SRAM_LENGTH 0x1F800)
        endif()
        set(BOOT_RTT_ORIGIN 0x40310000)
        set(BOOT_RTT_LENGTH 0x0)
    endif()

    set(firmware_kind BOOTLOADER)
    if(ddr_lab)
        set(firmware_kind ELF_ONLY)
    endif()

    set(linker_script "${CMAKE_CURRENT_BINARY_DIR}/${target}.ld")
    configure_file(am335x_boot.ld.in "${linker_script}" @ONLY)

    add_am335x_firmware(${target} ${firmware_kind}
            LINKER_SCRIPT "${linker_script}"
            SOURCES src/main.cpp src/init.cpp
            LIBRARIES am335x::bsp ${boot_log_libraries} am335x::baremetal_runtime
            INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/src"
            COMPILE_DEFINITIONS
                AM335X_BOOT_DDR_LAB=$<BOOL:${ddr_lab}>
                AM335X_BOOT_FROM_SD=$<BOOL:${from_sd}>
                AM335X_BOOT_LOG_RTT=$<BOOL:${log_rtt}>
                AM335X_BOOT_LOG_UART=$<BOOL:${log_uart}>
                AM335X_BOOT_UART_BREAK_MS=${AM335X_BOOT_UART_BREAK_MS})

    am335x_use_board_init(${target} BootInit)

    if(ddr_lab)
        target_sources(${target} PRIVATE src/ddr_calibration.cpp)
        # Keep the ELF load segment out of the ROM-reserved bytes below Entry.
        target_link_options(${target} PRIVATE "-Wl,-n")
    endif()

    if(from_sd)
        set(fatfs_dir "${PROJECT_SOURCE_DIR}/thirdparty/ff16/source")
        if(NOT EXISTS "${fatfs_dir}/ff.c")
            message(FATAL_ERROR "SD boot requires thirdparty/ff16/source/ff.c")
        endif()
        target_compile_definitions(${target} PRIVATE AM335X_SD_BOOT_DISK_IO=1
            AM335X_SD_BOOT_TRACE=$<BOOL:${AM335X_SD_BOOT_TRACE}>)
        target_sources(${target} PRIVATE
                src/boot_from_sd.cpp
                src/boot_diskio.cpp
                "${fatfs_dir}/ff.c")
        target_include_directories(${target} PRIVATE "${fatfs_dir}")
        target_compile_options(${target} PRIVATE
                "$<$<COMPILE_LANGUAGE:C,CXX>:-include${CMAKE_CURRENT_SOURCE_DIR}/src/boot_ffconf.h>")
        # The loader runs with the MMU off. FAT and MBR have unaligned fields.
        set_source_files_properties("${fatfs_dir}/ff.c"
                PROPERTIES COMPILE_OPTIONS "-w;-mno-unaligned-access")
    endif()

    if(NOT log_rtt)
        set(check_no_rtt "${PROJECT_SOURCE_DIR}/cmake/CheckNoRtt.cmake")
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${check_no_rtt}")
        add_custom_command(TARGET ${target} POST_BUILD
                COMMAND "${CMAKE_COMMAND}"
                "-DNM=${CMAKE_NM}"
                "-DELF=$<TARGET_FILE:${target}>"
                -P "${check_no_rtt}"
                COMMENT "Checking bootloader has no SEGGER RTT symbols"
                VERBATIM)
    endif()
endfunction()

add_am335x_bootloader(am335x_boot "${AM335X_SD_IMAGES}" OFF
                     "${AM335X_BOOT_LOG_UART}" "${AM335X_BOOT_LOG_RTT}")

# DDR calibration is a destructive SRAM test for Ozone.
if(TARGET am335x::log_rtt AND NOT CMAKE_BUILD_TYPE STREQUAL "Release")
    add_am335x_bootloader(am335x_ddr_lab OFF ON OFF ON)
endif()
