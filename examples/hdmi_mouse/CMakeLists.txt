set(HDMI_MOUSE_TARGET am335x_hdmi_mouse)
option(AM335X_HDMI_MOUSE_RAW "Include raw packet bytes in decoded mouse logs" ON)
option(AM335X_HDMI_MOUSE_BOOT_PROTOCOL "Force HID Boot Protocol (3-byte report without wheel)" OFF)
option(AM335X_HDMI_MOUSE_LOG_MOVES "Log every mouse movement report to RTT/UART" OFF)

add_am335x_firmware(${HDMI_MOUSE_TARGET}
    LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"
    SOURCES
        src/main.cpp
        src/MouseUi.cpp
        src/ScreenLog.cpp
    LIBRARIES
        am335x::bsp
        am335x::baremetal_runtime
    COMPILE_DEFINITIONS
        AM335X_BAREMETAL=1
        AM335X_HDMI_MOUSE_RAW=$<BOOL:${AM335X_HDMI_MOUSE_RAW}>
        AM335X_HDMI_MOUSE_BOOT_PROTOCOL=$<BOOL:${AM335X_HDMI_MOUSE_BOOT_PROTOCOL}>
        AM335X_HDMI_MOUSE_LOG_MOVES=$<BOOL:${AM335X_HDMI_MOUSE_LOG_MOVES}>
)

am335x_use_board_init(${HDMI_MOUSE_TARGET} PioInit)
am335x_use_hdmi_display(${HDMI_MOUSE_TARGET})
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    # Release microSD image always uses UART0 only (no SEGGER RTT backend) plus on-screen log.
    target_compile_definitions(${HDMI_MOUSE_TARGET} PRIVATE
        AM335X_BAREMETAL_LOG_RTT=0
        AM335X_BAREMETAL_LOG_UART=1)
else()
    am335x_use_hdmi_logging(${HDMI_MOUSE_TARGET})
endif()
am335x_use_usb1_host(${HDMI_MOUSE_TARGET})
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    target_compile_options(${HDMI_MOUSE_TARGET} PRIVATE -mno-unaligned-access)
endif()
