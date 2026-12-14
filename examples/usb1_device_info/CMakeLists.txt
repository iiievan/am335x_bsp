set(USB1_DEVICE_INFO_TARGET am335x_usb1_device_info)
if(CMAKE_BUILD_TYPE STREQUAL "Release" OR NOT TARGET am335x::log_rtt)
    set(usb1_default_log UART0)
else()
    set(usb1_default_log RTT)
endif()
set(AM335X_USB1_LOG ${usb1_default_log} CACHE STRING "USB1 log output: RTT, UART0, or BOTH")
set_property(CACHE AM335X_USB1_LOG PROPERTY STRINGS RTT UART0 BOTH)
option(AM335X_USB1_TOUCH_RAW "Include raw packets in decoded touch logs" ON)
option(AM335X_USB1_DCACHE "Use the cached flat MMU map in USB1 PIO" OFF)

set(usb1_log_rtt 0)
set(usb1_log_uart 0)
set(usb1_log_library)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    # Release microSD image always uses UART0 only (no SEGGER RTT backend).
    set(usb1_log_uart 1)
else()
    if(AM335X_USB1_LOG STREQUAL "RTT" OR AM335X_USB1_LOG STREQUAL "BOTH")
        if(NOT TARGET am335x::log_rtt)
            message(FATAL_ERROR "USB1 RTT logging requires AM335X_BSP_ENABLE_RTT_BACKEND=ON")
        endif()
        set(usb1_log_rtt 1)
        set(usb1_log_library am335x::log_rtt)
    endif()
    if(AM335X_USB1_LOG STREQUAL "UART0" OR AM335X_USB1_LOG STREQUAL "BOTH")
        set(usb1_log_uart 1)
    endif()
    if(NOT usb1_log_rtt AND NOT usb1_log_uart)
        message(FATAL_ERROR "AM335X_USB1_LOG must be RTT, UART0, or BOTH")
    endif()
endif()

add_am335x_firmware(${USB1_DEVICE_INFO_TARGET}
    LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"
    SOURCES
        src/main.cpp
    LIBRARIES
        am335x::bsp
        am335x::baremetal_runtime
        ${usb1_log_library}
    COMPILE_DEFINITIONS
        AM335X_BAREMETAL=1
        AM335X_BAREMETAL_LOG_RTT=${usb1_log_rtt}
        AM335X_BAREMETAL_LOG_UART=${usb1_log_uart}
        AM335X_USB1_TOUCH_RAW=$<BOOL:${AM335X_USB1_TOUCH_RAW}>
        AM335X_USB1_DCACHE=$<BOOL:${AM335X_USB1_DCACHE}>
)

am335x_use_board_init(${USB1_DEVICE_INFO_TARGET} PioInit)
am335x_use_usb1_touch(${USB1_DEVICE_INFO_TARGET})

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    target_compile_options(${USB1_DEVICE_INFO_TARGET} PRIVATE -mno-unaligned-access)
endif()
