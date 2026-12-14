set(HDMI_MOUSE_TARGET am335x_hdmi_mouse)

add_am335x_firmware(${HDMI_MOUSE_TARGET}
    LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"
    SOURCES src/main.cpp
    LIBRARIES am335x::bsp am335x::baremetal_runtime
    COMPILE_DEFINITIONS AM335X_BAREMETAL=1
)

am335x_use_board_init(${HDMI_MOUSE_TARGET} PioInit)
am335x_use_hdmi_logging(${HDMI_MOUSE_TARGET})
am335x_use_usb1_host(${HDMI_MOUSE_TARGET})
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    target_compile_options(${HDMI_MOUSE_TARGET} PRIVATE -mno-unaligned-access)
endif()
