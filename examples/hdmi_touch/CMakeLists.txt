set(HDMI_TOUCH_TARGET am335x_hdmi_touch)
set(AM335X_HDMI_TOUCH_WIDTH_MM 154 CACHE STRING "Active display width in millimetres")
set(AM335X_HDMI_TOUCH_HEIGHT_MM 90 CACHE STRING "Active display height in millimetres")
foreach(axis WIDTH HEIGHT)
    set(mm "${AM335X_HDMI_TOUCH_${axis}_MM}")
    if(NOT mm MATCHES "^[1-9][0-9]*$" OR mm LESS 20 OR mm GREATER 1000)
        message(FATAL_ERROR "AM335X_HDMI_TOUCH_${axis}_MM must be an integer from 20 to 1000")
    endif()
endforeach()

add_am335x_firmware(${HDMI_TOUCH_TARGET} ELF_ONLY
    LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"
    SOURCES src/main.cpp src/TouchCursor.cpp
    LIBRARIES am335x::bsp am335x::baremetal_runtime am335x::log_rtt
    COMPILE_DEFINITIONS
        AM335X_BAREMETAL=1
        AM335X_BAREMETAL_LOG_RTT=1
        AM335X_BAREMETAL_LOG_UART=0
        AM335X_HDMI_TOUCH_WIDTH_MM=${AM335X_HDMI_TOUCH_WIDTH_MM}
        AM335X_HDMI_TOUCH_HEIGHT_MM=${AM335X_HDMI_TOUCH_HEIGHT_MM}
)

am335x_use_board_init(${HDMI_TOUCH_TARGET} PioInit)
am335x_use_hdmi_display(${HDMI_TOUCH_TARGET})
am335x_use_usb1_touch(${HDMI_TOUCH_TARGET})
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    target_compile_options(${HDMI_TOUCH_TARGET} PRIVATE -mno-unaligned-access)
endif()
