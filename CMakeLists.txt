cmake_minimum_required(VERSION 3.24)
project(am335x_bsp VERSION 1.0.0 LANGUAGES ASM C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(AM335X_BSP_BUILD_EXAMPLES "Build AM335x BSP examples" ON)
option(BSP_USE_HARD_FLOAT "Use hardware floating point" ON)
option(AM335X_BSP_ENABLE_RTT_BACKEND "Build the optional SEGGER RTT log backend" ON)
set(BSP_LOG_COMPILED_LEVEL 6 CACHE STRING
        "Maximum compiled log level: 0=off, 2=error, 3=warn, 4=info, 5=debug, 6=trace")

if(NOT BSP_LOG_COMPILED_LEVEL MATCHES "^[0-6]$")
    message(FATAL_ERROR "BSP_LOG_COMPILED_LEVEL must be an integer from 0 to 6")
endif()

if(NOT CMAKE_C_COMPILER MATCHES "arm-none-eabi")
    message(WARNING "Expected arm-none-eabi-gcc, found ${CMAKE_C_COMPILER}")
    message(WARNING "Please set CMAKE_TOOLCHAIN_FILE or use proper compiler")
endif()

list(APPEND CMAKE_MODULE_PATH
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake"
)

if(AM335X_BSP_ENABLE_RTT_BACKEND)
    add_subdirectory(thirdparty/SEGGER_RTT)
endif()

set(BSP_SOURCES  src/hal/INTC.cpp
                 src/hal/BRANCH_PREDICTION.cpp
                 src/hal/MMU.cpp
                 src/hal/CACHE.cpp
                 src/hal/hwTimer.cpp
                 src/hal/pins/am335x_pins.cpp
                 src/hal/boards/beaglebone_black.cpp
                 src/log/log.c
                 src/log/log_time.cpp
                 src/startup/cp15.s
                 src/startup/cpu.s
                 src/startup/cxx_support.cpp
                 src/hal/UART.hpp
                 src/hal/UART.cpp
                 src/hal/I2C/I2C.cpp
                 src/hal/I2C/i2c_interrupt_handlers.cpp
                 src/hal/SPI/SPI.cpp
                 src/hal/video/Edid.cpp
                 src/hal/video/EdidReport.cpp
                 src/hal/video/Lcdc.cpp
                 src/hal/video/Tda19988.cpp
                 src/drivers/hid/HidMouse.cpp
                 src/drivers/pmic/Tps65217.cpp
                 src/drivers/pwm/Pca9685.cpp
                 src/drivers/io/ShiftReg595.cpp
                 src/drivers/touch_sensors/Mpi7002.cpp
                 src/hal/USB/UsbSubsystem.cpp
                 src/hal/USB/FifoAllocator.cpp
                 src/hal/USB/Endpoint.cpp
                 src/hal/USB/UsbIrq.cpp
                 src/hal/USB/UsbHostPort.cpp
                 src/hal/EDMA/periph/UartBackend.hpp
                 src/hal/EDMA/EDMA.cpp
                 src/hal/MMCSD/MMCSD.hpp
                 src/hal/MMCSD/MMCSD.cpp
                 src/hal/MMCSD/Card.hpp
                 src/hal/MMCSD/Card.cpp
                 src/hal/EDMA/EDMA.hpp
                 src/hal/EDMA/ParamBuilder.hpp
                 src/hal/EDMA/DmaChannel.hpp
                 src/hal/EDMA/InterruptDispatcher.hpp
                 src/hal/EDMA/edma_interrupt_handlers.cpp
                 src/hal/EDMA/QdmaChannel.hpp
                 src/hal/EDMA/EDMA_diagnostics.cpp
                 src/hal/EDMA/EDMA_diagnostics.hpp
                 src/hal/PERF.cpp
                 src/hal/PERF.hpp
                 src/regs/CONTROL_MODULE.cpp
                 src/regs/REGS.cpp
                 src/regs/EDMA.cpp
)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    # Keep byte-array accesses safe for callers that run before enabling
    # the MMU or use regions with stricter alignment requirements.
    set_property(SOURCE
            src/hal/video/Edid.cpp
            src/hal/video/Lcdc.cpp
            src/hal/video/Tda19988.cpp
            src/drivers/touch_sensors/Mpi7002.cpp
            src/drivers/hid/HidMouse.cpp
            src/hal/USB/UsbSubsystem.cpp
            src/hal/USB/FifoAllocator.cpp
            src/hal/USB/Endpoint.cpp
            src/hal/USB/UsbIrq.cpp
            src/hal/USB/UsbHostPort.cpp
            APPEND PROPERTY COMPILE_OPTIONS -mno-unaligned-access)
endif()

add_library(am335x_bsp STATIC ${BSP_SOURCES})
add_library(am335x::bsp ALIAS am335x_bsp)

target_include_directories(am335x_bsp PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src)

if(AM335X_BSP_ENABLE_RTT_BACKEND)
    add_library(am335x_log_rtt STATIC
            src/log/sinks/RttSink.cpp)
    add_library(am335x::log_rtt ALIAS am335x_log_rtt)

    target_include_directories(am335x_log_rtt PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/src)

    target_link_libraries(am335x_log_rtt PUBLIC SEGGER_RTT)

    target_compile_options(am335x_log_rtt PRIVATE
            $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti -fno-use-cxa-atexit>)
endif()

target_compile_definitions(am335x_bsp PUBLIC
        __ARM_ARCH_7A__=1
        __ARM_ARCH_7__=1
        __CORTEX_A=1
        am335x
        LOG_COMPILED_LEVEL=${BSP_LOG_COMPILED_LEVEL}
)

if(CMAKE_C_COMPILER MATCHES "arm-none-eabi")
    target_compile_options(am335x_bsp PUBLIC
            -mcpu=cortex-a8
            -mtune=cortex-a8
            -mlong-calls
            -ffreestanding
            -fdata-sections
            -ffunction-sections
            -funsigned-char
    )

if(BSP_USE_HARD_FLOAT)
    target_compile_options(am335x_bsp
            PUBLIC
            -mfloat-abi=hard
            -mfpu=neon
    )
else()
    target_compile_options(am335x_bsp
            PUBLIC
            -mfloat-abi=soft
    )
endif()

    # Предупреждения относятся только к самой библиотеке (для всех режимов float).
    target_compile_options(am335x_bsp
            PRIVATE
            -Wall
            -Wextra
    )
else()
    message(WARNING "Skipping ARM-specific flags for ${CMAKE_C_COMPILER}")
endif()


target_compile_options(am335x_bsp PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti -fno-use-cxa-atexit>
)

target_compile_options(am335x_bsp PRIVATE
        $<$<COMPILE_LANGUAGE:ASM>:-x assembler-with-cpp>
)

target_compile_options(am335x_bsp
        PRIVATE
        $<$<CONFIG:Debug>:-O0;-g3>
        $<$<CONFIG:Release>:-Os;-g0>
        $<$<CONFIG:RelWithDebInfo>:-Os;-g3>
)

target_compile_definitions(am335x_bsp
        PUBLIC
        $<$<CONFIG:Debug>:
        DEBUG;
        BSP_VOLATILE_OVERLOADS=0;
        BSP_BUILD_TYPE=\"Debug\"
        >

        $<$<CONFIG:Release>:
        NDEBUG;
        BSP_VOLATILE_OVERLOADS=1;
        BSP_BUILD_TYPE=\"Release\"
        >

        $<$<CONFIG:RelWithDebInfo>:
        NDEBUG;
        BSP_VOLATILE_OVERLOADS=1;
        BSP_BUILD_TYPE=\"RelWithDebInfo\"
        >
)

include(AddFreeRtos)
include(AddTinyUsb)

if(AM335X_BSP_BUILD_EXAMPLES)
    include(AddAm335xFirmware)
    add_subdirectory(examples)
endif()

message(STATUS "Building am335x_bsp version ${PROJECT_VERSION}")
message(STATUS "  C Compiler: ${CMAKE_C_COMPILER}")
message(STATUS "  CXX Compiler: ${CMAKE_CXX_COMPILER}")
message(STATUS "  Include: ${CMAKE_CURRENT_SOURCE_DIR}/src")
message(STATUS "  Build examples: ${AM335X_BSP_BUILD_EXAMPLES}")
message(STATUS "  RTT log backend: ${AM335X_BSP_ENABLE_RTT_BACKEND}")
message(STATUS "  Compiled log level: ${BSP_LOG_COMPILED_LEVEL}")


file(GLOB VSCODE_LLVM_DIRS "$ENV{USERPROFILE}/.vscode/extensions/ms-vscode.cpptools-*/LLVM/bin")
file(GLOB CLION_CLANG_DIRS
    "C:/Program Files/JetBrains/CLion*/bin/clang/win/x64/bin"
    "C:/Program Files/JetBrains/CLion*/bin/clang/win/bin"
)
file(GLOB VS_LLVM_DIRS
    "C:/Program Files/Microsoft Visual Studio/*/*/VC/Tools/Llvm/x64/bin"
    "C:/Program Files/Microsoft Visual Studio/*/*/VC/Tools/Llvm/bin"
)

find_program(CLANG_FORMAT_EXE
    NAMES clang-format clang-format.exe
    HINTS
        ${VSCODE_LLVM_DIRS}
        ${CLION_CLANG_DIRS}
        ${VS_LLVM_DIRS}
        "C:/Program Files/LLVM/bin"
)

file(GLOB_RECURSE PROJECT_FORMAT_FILES
    CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/examples/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/examples/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/examples/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/examples/*.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_mlo/*.c"
)
list(FILTER PROJECT_FORMAT_FILES EXCLUDE REGEX ".*/src/regs/.*|.*/am3359_pins\\.hpp$")

if(CLANG_FORMAT_EXE)
    message(STATUS "  clang-format: ${CLANG_FORMAT_EXE}")
    add_custom_target(format
        COMMAND ${CLANG_FORMAT_EXE} -i -style=file ${PROJECT_FORMAT_FILES}
        COMMENT "Formatting project C/C++ sources with clang-format"
        VERBATIM
    )
else()
    add_custom_target(format
        COMMAND ${CMAKE_COMMAND} -E echo "clang-format.exe not found; pass -DCLANG_FORMAT_EXE=C:/path/to/clang-format.exe"
        VERBATIM
    )
endif()
