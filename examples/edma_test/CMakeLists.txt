set(EDMA_TEST_TARGET am335x_edma_test)

add_am335x_firmware(${EDMA_TEST_TARGET}
        LINKER_SCRIPT
        "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"

        SOURCES
        src/main.cpp
        src/init.cpp
        src/edma_test.cpp

        LIBRARIES
        am335x::bsp
        "$<$<NOT:$<CONFIG:Release>>:am335x::log_rtt>"
        am335x::baremetal_runtime

        INCLUDE_DIRECTORIES
        "${CMAKE_CURRENT_SOURCE_DIR}/src"

        COMPILE_DEFINITIONS
        AM335X_BAREMETAL=1
        AM335X_CACHED_INIT_LOG_UART=$<IF:$<CONFIG:Release>,1,0>
)

am335x_use_board_init(${EDMA_TEST_TARGET} BaremetalInit)
