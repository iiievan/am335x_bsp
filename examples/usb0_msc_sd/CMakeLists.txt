set(USB0_MSC_TARGET am335x_usb0_msc_sd)
option(AM335X_USB0_HS_NEGOTIATION "Allow High-Speed chirp negotiation on USB0 Device" ON)
option(AM335X_USB0_MSC_READ_ONLY "Expose microSD as read-only USB Mass Storage" OFF)
option(AM335X_USB0_MSC_TRACE "Capture MSC-only BOT/DCD diagnostics" OFF)
set(AM335X_USB0_MSC_BUFFER_SIZE 4096 CACHE STRING "MSC I/O chunk in bytes")
set_property(CACHE AM335X_USB0_MSC_BUFFER_SIZE PROPERTY STRINGS 512 1024 2048 4096 8192 16384)
if(NOT AM335X_USB0_MSC_BUFFER_SIZE MATCHES "^(512|1024|2048|4096|8192|16384)$")
    message(FATAL_ERROR "Invalid AM335X_USB0_MSC_BUFFER_SIZE")
endif()

set(FREERTOS_LOG_RTT 1)
set(FREERTOS_LOG_UART 1)
set(USB0_MSC_LOG_LIBRARIES)

if(CMAKE_BUILD_TYPE STREQUAL "Release" OR NOT TARGET am335x::log_rtt)
    set(FREERTOS_LOG_RTT 0)
    set(FREERTOS_LOG_UART 1)
else()
    list(APPEND USB0_MSC_LOG_LIBRARIES am335x::log_rtt)
endif()

add_am335x_firmware(${USB0_MSC_TARGET}
    LINKER_SCRIPT
        "${PROJECT_SOURCE_DIR}/examples/freertos/am335x_freertos.ld"
    SOURCES
        src/main.cpp
        src/MscTrace.cpp
        src/usb_descriptors.c
        "${PROJECT_SOURCE_DIR}/examples/freertos/src/logging.cpp"
    LIBRARIES
        am335x_freertos_port
        ${USB0_MSC_LOG_LIBRARIES}
    INCLUDE_DIRECTORIES
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${PROJECT_SOURCE_DIR}/examples/freertos/src"
        "${PROJECT_SOURCE_DIR}/examples/freertos/config"
    COMPILE_DEFINITIONS
        AM335X_FREERTOS=1
        AM335X_FREERTOS_LOG_RTT=${FREERTOS_LOG_RTT}
        AM335X_FREERTOS_LOG_UART=${FREERTOS_LOG_UART}
        AM335X_USB0_HS_NEGOTIATION=$<BOOL:${AM335X_USB0_HS_NEGOTIATION}>
        AM335X_USB0_MSC_READ_ONLY=$<BOOL:${AM335X_USB0_MSC_READ_ONLY}>
        AM335X_USB0_MSC_BUFFER_SIZE=${AM335X_USB0_MSC_BUFFER_SIZE}
        AM335X_MSC_TRACE=$<BOOL:${AM335X_USB0_MSC_TRACE}>
)

am335x_use_board_init(${USB0_MSC_TARGET} FreeRtosInit)
am335x_use_tinyusb(${USB0_MSC_TARGET}
    DEVICE
    OS FREERTOS
    CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src"
    CLASSES MSC_DEVICE
)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    target_compile_options(${USB0_MSC_TARGET} PRIVATE -mno-unaligned-access)
endif()
