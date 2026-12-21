set(HDMI_BARS_TARGET am335x_hdmi_bars)

option(AM335X_HDMI_EDID_HEX "Also dump valid decoded EDID blocks as hex" OFF)

add_am335x_firmware(${HDMI_BARS_TARGET}
        LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"
        SOURCES src/main.cpp
        LIBRARIES am335x::bsp am335x::baremetal_runtime
        COMPILE_DEFINITIONS AM335X_BAREMETAL=1
            AM335X_HDMI_EDID_HEX=$<BOOL:${AM335X_HDMI_EDID_HEX}>
)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    # Board startup runs before the MMU is enabled.
    target_compile_options(${HDMI_BARS_TARGET} PRIVATE -mno-unaligned-access)
endif()

am335x_use_board_init(${HDMI_BARS_TARGET} PioInit)

am335x_use_hdmi_display(${HDMI_BARS_TARGET})
am335x_use_hdmi_logging(${HDMI_BARS_TARGET})
