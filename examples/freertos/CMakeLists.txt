set(FREERTOS_EXAMPLE_TARGET am335x_freertos)
option(AM335X_FREERTOS_LOG_RTT "FreeRTOS example RTT logging" ON)
option(AM335X_FREERTOS_LOG_UART "FreeRTOS example UART0 logging" ON)
set(FREERTOS_LOG_LIBRARIES)
if(AM335X_FREERTOS_LOG_RTT)
    if(NOT TARGET am335x::log_rtt)
        message(FATAL_ERROR "FreeRTOS RTT logging requires AM335X_BSP_ENABLE_RTT_BACKEND=ON")
    endif()
    list(APPEND FREERTOS_LOG_LIBRARIES am335x::log_rtt)
endif()

# ============================================================================
# Конечная FreeRTOS-прошивка (ядро и порт подключены через cmake/AddFreeRtos.cmake)
# ============================================================================

add_am335x_firmware(${FREERTOS_EXAMPLE_TARGET}
        LINKER_SCRIPT
        "${AM335X_FREERTOS_LINKER_SCRIPT}"

        SOURCES
        src/main.cpp
        src/init.cpp
        src/logging.cpp

        LIBRARIES
        am335x_freertos_port
        ${FREERTOS_LOG_LIBRARIES}

        INCLUDE_DIRECTORIES
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${AM335X_FREERTOS_CONFIG_DIR}"

        COMPILE_DEFINITIONS
        AM335X_FREERTOS=1
        AM335X_FREERTOS_LOG_RTT=$<BOOL:${AM335X_FREERTOS_LOG_RTT}>
        AM335X_FREERTOS_LOG_UART=$<BOOL:${AM335X_FREERTOS_LOG_UART}>
)

am335x_use_board_init(${FREERTOS_EXAMPLE_TARGET} FreeRtosInit)
