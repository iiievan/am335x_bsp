set(USB0_CDC_MSC_TARGET am335x_usb0_cdc_msc)
option(AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER
    "USB0 CDC+MSC only: require TPS65217 ACPWR before enabling the USB pull-up" ON)
option(AM335X_USB0_MSC_READ_ONLY "Start microSD in read-only mode (can be toggled via CDC CLI)" OFF)

set(AM335X_USB0_MSC_BUFFER_SIZE 4096 CACHE STRING
    "MSC I/O chunk in bytes (512, 1024, 2048, 4096, 8192 or 16384)")
set_property(CACHE AM335X_USB0_MSC_BUFFER_SIZE PROPERTY STRINGS 512 1024 2048 4096 8192 16384)
if(NOT AM335X_USB0_MSC_BUFFER_SIZE MATCHES "^(512|1024|2048|4096|8192|16384)$")
    message(FATAL_ERROR "Invalid AM335X_USB0_MSC_BUFFER_SIZE")
endif()

# ChaN's FatFs R0.16 (vendored under thirdparty/ff16) for in-console 'part' and 'mkfs' commands.
set(FATFS_DIR "${PROJECT_SOURCE_DIR}/thirdparty/ff16/source")
foreach(required ff.c ff.h ffunicode.c diskio.h)
    if(NOT EXISTS "${FATFS_DIR}/${required}")
        message(FATAL_ERROR "thirdparty/ff16/source/${required} is missing")
    endif()
endforeach()

set(FREERTOS_LOG_RTT 1)
set(FREERTOS_LOG_UART 1)
set(USB0_CDC_MSC_LOG_LIBRARIES)

if(CMAKE_BUILD_TYPE STREQUAL "Release" OR NOT TARGET am335x::log_rtt)
    set(FREERTOS_LOG_RTT 0)
    set(FREERTOS_LOG_UART 1)
else()
    list(APPEND USB0_CDC_MSC_LOG_LIBRARIES am335x::log_rtt)
endif()

add_am335x_firmware(${USB0_CDC_MSC_TARGET}
    LINKER_SCRIPT
        "${PROJECT_SOURCE_DIR}/examples/freertos/am335x_freertos.ld"
    SOURCES
        src/main.cpp
        src/DiskTools.cpp
        src/usb_descriptors.c
        "${PROJECT_SOURCE_DIR}/examples/freertos/src/logging.cpp"
        "${FATFS_DIR}/ff.c"
        "${FATFS_DIR}/ffunicode.c"
    LIBRARIES
        am335x_freertos_port
        ${USB0_CDC_MSC_LOG_LIBRARIES}
    INCLUDE_DIRECTORIES
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${PROJECT_SOURCE_DIR}/examples/freertos/src"
        "${PROJECT_SOURCE_DIR}/examples/freertos/config"
        "${FATFS_DIR}"
    COMPILE_DEFINITIONS
        AM335X_FREERTOS=1
        AM335X_FREERTOS_LOG_RTT=${FREERTOS_LOG_RTT}
        AM335X_FREERTOS_LOG_UART=${FREERTOS_LOG_UART}
        AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER=$<BOOL:${AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER}>
        AM335X_USB0_HIGH_SPEED=$<BOOL:${AM335X_USB0_HIGH_SPEED}>
        AM335X_USB0_MSC_READ_ONLY=$<BOOL:${AM335X_USB0_MSC_READ_ONLY}>
        AM335X_USB0_MSC_BUFFER_SIZE=${AM335X_USB0_MSC_BUFFER_SIZE}
)

# Force-include the target's FatFs configuration without modifying thirdparty/ff16.
target_compile_options(${USB0_CDC_MSC_TARGET} PRIVATE
    "$<$<COMPILE_LANGUAGE:C,CXX>:-include${CMAKE_CURRENT_SOURCE_DIR}/src/cdc_msc_ffconf.h>")

# Keep vendored FatFs sources free of project warning noise.
set_source_files_properties("${FATFS_DIR}/ff.c" "${FATFS_DIR}/ffunicode.c"
    TARGET_DIRECTORY ${USB0_CDC_MSC_TARGET}
    PROPERTIES COMPILE_OPTIONS "-w")

am335x_use_board_init(${USB0_CDC_MSC_TARGET} FreeRtosInit)
am335x_use_tinyusb(${USB0_CDC_MSC_TARGET}
    DEVICE
    OS FREERTOS
    CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src"
    CLASSES CDC_DEVICE MSC_DEVICE
)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    target_compile_options(${USB0_CDC_MSC_TARGET} PRIVATE -mno-unaligned-access)
endif()
