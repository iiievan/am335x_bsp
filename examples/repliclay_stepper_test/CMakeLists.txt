function(add_bench REPLICLAY_TEST_TARGET MOTOR THERMAL)

set(FREERTOS_LOG_RTT 1)
set(FREERTOS_LOG_UART 1)
set(REPLICLAY_LOG_LIBRARIES)

if(CMAKE_BUILD_TYPE STREQUAL "Release" OR NOT TARGET am335x::log_rtt)
    set(FREERTOS_LOG_RTT 0)
    set(FREERTOS_LOG_UART 1)
else()
    list(APPEND REPLICLAY_LOG_LIBRARIES am335x::log_rtt)
endif()

add_am335x_firmware(${REPLICLAY_TEST_TARGET} ELF_ONLY
    LINKER_SCRIPT
        "${PROJECT_SOURCE_DIR}/examples/freertos/am335x_freertos.ld"
    SOURCES
        src/main.cpp
        src/RepliClayBoard.cpp
        src/StepGen.cpp
        src/usb_descriptors.c
        "${PROJECT_SOURCE_DIR}/examples/freertos/src/logging.cpp"
    LIBRARIES
        am335x_freertos_port
        ${REPLICLAY_LOG_LIBRARIES}
    INCLUDE_DIRECTORIES
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${PROJECT_SOURCE_DIR}/examples/freertos/src"
        "${PROJECT_SOURCE_DIR}/examples/freertos/config"
    COMPILE_DEFINITIONS
        X8_MOTOR=${MOTOR}
        XYZ_THERMAL=${THERMAL}
        AM335X_FREERTOS=1
        AM335X_FREERTOS_LOG_RTT=${FREERTOS_LOG_RTT}
        AM335X_FREERTOS_LOG_UART=${FREERTOS_LOG_UART}
        AM335X_USB0_HIGH_SPEED=$<BOOL:${AM335X_USB0_HIGH_SPEED}>
)

am335x_use_board_init(${REPLICLAY_TEST_TARGET} FreeRtosInit)
am335x_use_tinyusb(${REPLICLAY_TEST_TARGET}
    DEVICE
    OS FREERTOS
    CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src"
    CLASSES CDC_DEVICE
)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    target_compile_options(${REPLICLAY_TEST_TARGET} PRIVATE -mno-unaligned-access)
endif()

endfunction()
add_bench(am335x_repliclay_stepper_test 0 0)
add_bench(am335x_x8_motor 1 0)
add_bench(am335x_xyz_thermal 0 1)
add_subdirectory(iref_cal)
