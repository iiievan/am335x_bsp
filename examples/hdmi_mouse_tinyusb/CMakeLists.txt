set(HDMI_MOUSE_TINYUSB_TARGET am335x_hdmi_mouse_tinyusb)

set(FREERTOS_LOG_RTT 1)
set(FREERTOS_LOG_UART 1)
set(FREERTOS_USB_LOG_LIBRARIES)

if(CMAKE_BUILD_TYPE STREQUAL "Release" OR NOT TARGET am335x::log_rtt)
    set(FREERTOS_LOG_RTT 0)
    set(FREERTOS_LOG_UART 1)
else()
    list(APPEND FREERTOS_USB_LOG_LIBRARIES am335x::log_rtt)
endif()

add_am335x_firmware(${HDMI_MOUSE_TINYUSB_TARGET}
    LINKER_SCRIPT
        "${PROJECT_SOURCE_DIR}/examples/freertos/am335x_freertos.ld"
    SOURCES
        src/main.cpp
        "${PROJECT_SOURCE_DIR}/examples/freertos/src/logging.cpp"
        "${PROJECT_SOURCE_DIR}/examples/hdmi_mouse/src/MouseUi.cpp"
        "${PROJECT_SOURCE_DIR}/examples/hdmi_mouse/src/ScreenLog.cpp"
    LIBRARIES
        am335x_freertos_port
        ${FREERTOS_USB_LOG_LIBRARIES}
    INCLUDE_DIRECTORIES
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${PROJECT_SOURCE_DIR}/examples/freertos/src"
        "${PROJECT_SOURCE_DIR}/examples/freertos/config"
        "${PROJECT_SOURCE_DIR}/examples/hdmi_mouse/src"
    COMPILE_DEFINITIONS
        AM335X_FREERTOS=1
        AM335X_FREERTOS_LOG_RTT=${FREERTOS_LOG_RTT}
        AM335X_FREERTOS_LOG_UART=${FREERTOS_LOG_UART}
        AM335X_USB1_HS_NEGOTIATION=$<BOOL:${AM335X_USB1_HS_NEGOTIATION}>
)

am335x_use_board_init(${HDMI_MOUSE_TINYUSB_TARGET} FreeRtosInit)
am335x_use_hdmi_display(${HDMI_MOUSE_TINYUSB_TARGET})
am335x_use_tinyusb(${HDMI_MOUSE_TINYUSB_TARGET}
    HOST
    OS FREERTOS
    CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src"
    CLASSES HID_HOST
)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    target_compile_options(${HDMI_MOUSE_TINYUSB_TARGET} PRIVATE -mno-unaligned-access)
endif()
