set(HDMI_BARS_TARGET am335x_hdmi_bars)

if(TARGET am335x::log_rtt)
    set(hdmi_default_log RTT)
else()
    set(hdmi_default_log UART0)
endif()
set(AM335X_HDMI_LOG ${hdmi_default_log} CACHE STRING "HDMI Bars log output: RTT, UART0, or BOTH")
set_property(CACHE AM335X_HDMI_LOG PROPERTY STRINGS RTT UART0 BOTH)
option(AM335X_HDMI_EDID_HEX "Also dump valid decoded EDID blocks as hex" OFF)

set(hdmi_log_rtt 0)
set(hdmi_log_uart 0)
if(AM335X_HDMI_LOG STREQUAL "RTT" OR AM335X_HDMI_LOG STREQUAL "BOTH")
    if(NOT TARGET am335x::log_rtt)
        message(FATAL_ERROR "HDMI RTT logging requires AM335X_BSP_ENABLE_RTT_BACKEND=ON")
    endif()
    set(hdmi_log_rtt 1)
    set(hdmi_log_lib am335x::log_rtt)
endif()
if(AM335X_HDMI_LOG STREQUAL "UART0" OR AM335X_HDMI_LOG STREQUAL "BOTH")
    set(hdmi_log_uart 1)
endif()
if(NOT hdmi_log_rtt AND NOT hdmi_log_uart)
    message(FATAL_ERROR "AM335X_HDMI_LOG must be RTT, UART0, or BOTH")
endif()

add_am335x_firmware(${HDMI_BARS_TARGET}
        LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"
        # Reuse the DDR, timer, vector table and IRQ setup tested by i2c_eeprom.
        SOURCES ../i2c_eeprom/src/init.cpp src/main.cpp
        LIBRARIES am335x::bsp am335x::baremetal_runtime ${hdmi_log_lib}
        COMPILE_DEFINITIONS AM335X_BAREMETAL=1 AM335X_BAREMETAL_FLAT_MMU=1
            AM335X_BAREMETAL_LOG_RTT=${hdmi_log_rtt}
            AM335X_BAREMETAL_LOG_UART=${hdmi_log_uart}
            AM335X_HDMI_EDID_HEX=$<BOOL:${AM335X_HDMI_EDID_HEX}>
        GENERATE_BIN
)
set_target_properties(${HDMI_BARS_TARGET} PROPERTIES SUFFIX ".elf")
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    # Board startup runs before the MMU is enabled.
    target_compile_options(${HDMI_BARS_TARGET} PRIVATE -mno-unaligned-access)
endif()

if(AM335X_BOOT_FROM_SD)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(HDMI_BOOT_PACKER "${PROJECT_SOURCE_DIR}/tools/boot_image/pack.py")
    set(HDMI_APP_FILE "${CMAKE_CURRENT_BINARY_DIR}/APP.BIN")
    add_custom_command(OUTPUT "${HDMI_APP_FILE}"
            COMMAND "${Python3_EXECUTABLE}" "${HDMI_BOOT_PACKER}"
                    "$<TARGET_FILE:${HDMI_BARS_TARGET}>" "${HDMI_APP_FILE}" "${CMAKE_OBJCOPY}"
            DEPENDS ${HDMI_BARS_TARGET} "${HDMI_BOOT_PACKER}"
            COMMENT "Packing HDMI Bars APP.BIN for microSD"
            VERBATIM)
    add_custom_target(am335x_hdmi_bars_sd DEPENDS "${HDMI_APP_FILE}")
    add_dependencies(am335x_hdmi_bars_sd am335x_boot)
endif()
