set(USB1_DEVICE_INFO_TARGET am335x_usb1_device_info)

add_am335x_firmware(${USB1_DEVICE_INFO_TARGET}
    LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"
    SOURCES
        ../i2c_eeprom/src/init.cpp
        src/main.cpp
        src/Usb1HostPort.cpp
        src/DeviceEnumerator.cpp
    LIBRARIES
        am335x::bsp
        am335x::baremetal_runtime
        am335x::log_rtt
    COMPILE_DEFINITIONS
        AM335X_BAREMETAL=1
        AM335X_BAREMETAL_FLAT_MMU=1
        AM335X_BAREMETAL_LOG_RTT=1
        AM335X_BAREMETAL_LOG_UART=1
)

target_include_directories(${USB1_DEVICE_INFO_TARGET} PRIVATE src)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    target_compile_options(${USB1_DEVICE_INFO_TARGET} PRIVATE -mno-unaligned-access)
endif()