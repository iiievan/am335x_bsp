include(AddBoobOs)
set(app am335x_boobos_blink_uart)
add_am335x_firmware(${app}
    LINKER_SCRIPT "${PROJECT_SOURCE_DIR}/examples/common/baremetal_runtime/am335x_baremetal.ld"
    SOURCES main.cpp Worker.S
    INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/examples/common/board_init"
    LIBRARIES am335x::bsp)
am335x_use_boobos(${app})
