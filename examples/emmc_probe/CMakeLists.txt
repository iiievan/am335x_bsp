set(EMMC_PROBE_TARGET am335x_emmc_probe)

add_am335x_firmware(${EMMC_PROBE_TARGET}
    ELF_ONLY
    LINKER_SCRIPT "${PROJECT_SOURCE_DIR}/examples/common/baremetal_runtime/am335x_baremetal.ld"
    SOURCES src/main.cpp
    LIBRARIES am335x::bsp am335x::baremetal_runtime am335x::log_rtt
    COMPILE_DEFINITIONS AM335X_BAREMETAL=1 AM335X_BAREMETAL_LOG_RTT=1 AM335X_BAREMETAL_LOG_UART=0
)

am335x_use_board_init(${EMMC_PROBE_TARGET} PioInit)
