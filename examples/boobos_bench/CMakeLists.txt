include(AddBoobOs)
set(app am335x_boobos_bench)
set(bench_libs am335x::bsp)
if(TARGET am335x::log_rtt)
    list(APPEND bench_libs am335x::log_rtt)
endif()
add_am335x_firmware(${app}
    LINKER_SCRIPT "${PROJECT_SOURCE_DIR}/examples/common/baremetal_runtime/am335x_baremetal.ld"
    SOURCES main.cpp Probe.S
    INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/examples/common/board_init"
    COMPILE_DEFINITIONS BOOBOS_BENCH=1 BENCH_RTT=$<BOOL:${AM335X_BSP_ENABLE_RTT_BACKEND}>
    LIBRARIES ${bench_libs})
am335x_use_boobos(${app})
