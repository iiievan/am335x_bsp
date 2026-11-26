set(BOOTLOADER_TARGET am335x_boot)
option(AM335X_BOOT_FROM_SD "Load APP.BIN from the microSD card" OFF)
option(AM335X_BOOT_DDR_LAB "Run the SRAM DDR PHY calibration lab under Ozone" OFF)
option(AM335X_BOOT_LOG_UART "Mirror bootloader logs to polling UART0" ON)
option(AM335X_BOOT_LOG_RTT "Include RTT in bootloader (reserves 64 KiB)" OFF)

if(AM335X_BOOT_DDR_LAB AND (AM335X_BOOT_FROM_SD OR AM335X_BOOT_LOG_UART OR NOT AM335X_BOOT_LOG_RTT))
    message(FATAL_ERROR "DDR lab requires RTT ON, UART OFF and SD boot OFF")
endif()

set(BOOT_LOG_LIBRARIES)
if(AM335X_BOOT_LOG_RTT)
    if(NOT TARGET am335x::log_rtt)
        message(FATAL_ERROR "AM335X_BOOT_LOG_RTT requires AM335X_BSP_ENABLE_RTT_BACKEND=ON")
    endif()
    list(APPEND BOOT_LOG_LIBRARIES am335x::log_rtt)
    if(AM335X_BOOT_FROM_SD)
        # The larger SD loader and its stacks use part of the upper SRAM bank.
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
    set(BOOT_RTT_ORIGIN 0x40310000)
    set(BOOT_RTT_LENGTH 0x0)
endif()
if(AM335X_BOOT_FROM_SD)
    set(BOOT_FATFS_DIR "${PROJECT_SOURCE_DIR}/thirdparty/ff16/source")
    if(NOT EXISTS "${BOOT_FATFS_DIR}/ff.c")
        message(FATAL_ERROR "AM335X_BOOT_FROM_SD requires thirdparty/ff16/source/ff.c")
    endif()
    if(NOT AM335X_BOOT_LOG_RTT)
        # The exception vectors occupy the last KiB of OCMC SRAM.
        set(BOOT_SRAM_LENGTH 0x1F800)
    endif()
endif()

set(BOOTLOADER_LINKER_SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/am335x_boot.ld")
configure_file(am335x_boot.ld.in "${BOOTLOADER_LINKER_SCRIPT}" @ONLY)

add_am335x_firmware(${BOOTLOADER_TARGET}
        LINKER_SCRIPT
        "${BOOTLOADER_LINKER_SCRIPT}"

        SOURCES
        src/main.cpp
        src/init.cpp

        LIBRARIES
        am335x::bsp
        ${BOOT_LOG_LIBRARIES}
        am335x::baremetal_runtime

        INCLUDE_DIRECTORIES
        "${CMAKE_CURRENT_SOURCE_DIR}/src"

        GENERATE_HEX
        GENERATE_BIN
)

if(AM335X_BOOT_DDR_LAB)
    target_sources(${BOOTLOADER_TARGET} PRIVATE src/ddr_calibration.cpp)
    # Keep the ELF load segment out of the ROM-reserved bytes below Entry.
    target_link_options(${BOOTLOADER_TARGET} PRIVATE "-Wl,-n")
endif()

if(AM335X_BOOT_FROM_SD)
    target_compile_definitions(${BOOTLOADER_TARGET} PRIVATE AM335X_SD_BOOT_DISK_IO=1)
    target_sources(${BOOTLOADER_TARGET} PRIVATE
            src/boot_from_sd.cpp
            "${CMAKE_CURRENT_SOURCE_DIR}/../sd_fatfs/src/diskio.cpp"
            "${BOOT_FATFS_DIR}/ff.c")
    target_include_directories(${BOOTLOADER_TARGET} PRIVATE "${BOOT_FATFS_DIR}")
    target_compile_options(${BOOTLOADER_TARGET} PRIVATE
            "$<$<COMPILE_LANGUAGE:C,CXX>:-include${CMAKE_CURRENT_SOURCE_DIR}/src/boot_ffconf.h>")
    # The loader runs with the MMU off. FAT and MBR have unaligned fields.
    set_source_files_properties("${BOOT_FATFS_DIR}/ff.c"
            PROPERTIES COMPILE_OPTIONS "-w;-mno-unaligned-access")
endif()

# ELF будет называться am335x_boot.elf.
set_target_properties(${BOOTLOADER_TARGET} PROPERTIES SUFFIX ".elf")
target_compile_definitions(${BOOTLOADER_TARGET} PRIVATE
        AM335X_BOOT_DDR_LAB=$<BOOL:${AM335X_BOOT_DDR_LAB}>
        AM335X_BOOT_FROM_SD=$<BOOL:${AM335X_BOOT_FROM_SD}>
        AM335X_BOOT_LOG_RTT=$<BOOL:${AM335X_BOOT_LOG_RTT}>
        AM335X_BOOT_LOG_UART=$<BOOL:${AM335X_BOOT_LOG_UART}>)
if(NOT AM335X_BOOT_LOG_RTT)
    add_custom_command(TARGET ${BOOTLOADER_TARGET} POST_BUILD
            COMMAND ${CMAKE_COMMAND}
            "-DNM=${CMAKE_NM}"
            "-DELF=$<TARGET_FILE:${BOOTLOADER_TARGET}>"
            -P "${PROJECT_SOURCE_DIR}/cmake/CheckNoRtt.cmake"
            COMMENT "Checking bootloader has no SEGGER RTT symbols"
            VERBATIM)
endif()

# ============================================================================
# Генерация MLO
# ============================================================================

# The lab runs destructively before any application, directly from SRAM in Ozone.
if(AM335X_BOOT_DDR_LAB)
    return()
endif()

set(BOOT_MLO_FILE "${CMAKE_CURRENT_BINARY_DIR}/MLO")
if(AM335X_BOOT_FROM_SD)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(BOOT_PACKER "${PROJECT_SOURCE_DIR}/tools/boot_image/pack.py")
    set_property(TARGET ${BOOTLOADER_TARGET} APPEND PROPERTY LINK_DEPENDS "${BOOT_PACKER}")
    add_custom_command(TARGET ${BOOTLOADER_TARGET} POST_BUILD
            BYPRODUCTS "${BOOT_MLO_FILE}"
            COMMAND "${Python3_EXECUTABLE}" "${BOOT_PACKER}" --mlo
                    "$<TARGET_FILE:${BOOTLOADER_TARGET}>" "${BOOT_MLO_FILE}" "${CMAKE_OBJCOPY}"
            COMMENT "Generating AM335x MLO"
            VERBATIM)
    return()
endif()

set(GEN_MLO_SOURCE "${PROJECT_SOURCE_DIR}/tools/gen_mlo/gen_mlo.c")

# gen_mlo запускается на компьютере разработчика, поэтому он должен
# собираться host-компилятором, а не arm-none-eabi-gcc.
#
# Пока сохраняем ваш рабочий способ через системный gcc.
set(GEN_MLO_EXECUTABLE "${CMAKE_CURRENT_BINARY_DIR}/gen_mlo")

add_custom_command(TARGET ${BOOTLOADER_TARGET}
                   POST_BUILD

                   COMMAND
                   gcc
                   -O2
                   -Wall
                   -o "${GEN_MLO_EXECUTABLE}"
                   "${GEN_MLO_SOURCE}"

                   COMMAND
                   "${GEN_MLO_EXECUTABLE}"
                   "${CMAKE_CURRENT_BINARY_DIR}/${BOOTLOADER_TARGET}.bin"
                   "${CMAKE_CURRENT_BINARY_DIR}/MLO"

                   COMMENT "Generating AM335x MLO"
                   VERBATIM
)
