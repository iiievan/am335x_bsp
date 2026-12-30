# Reusable FreeRTOS Kernel + AM335x Cortex-A8 port targets.
# Extracted from examples/freertos so all FreeRTOS-based firmwares share
# a single OS layer alongside future BoobOS targets.

include_guard(GLOBAL)

set(AM335X_FREERTOS_OS_DIR "${PROJECT_SOURCE_DIR}/src/os/freertos")
set(AM335X_FREERTOS_PORT_DIR "${AM335X_FREERTOS_OS_DIR}/port")
set(AM335X_FREERTOS_CONFIG_DIR "${AM335X_FREERTOS_OS_DIR}/config")
set(AM335X_FREERTOS_LINKER_SCRIPT "${AM335X_FREERTOS_OS_DIR}/am335x_freertos.ld")

set(FREERTOS_KERNEL_DIR "${PROJECT_SOURCE_DIR}/thirdparty/FreeRTOS-Kernel")

if(EXISTS "${FREERTOS_KERNEL_DIR}/tasks.c")
    # ========================================================================
    # FreeRTOS Kernel
    # ========================================================================
    add_library(freertos_kernel STATIC
        "${FREERTOS_KERNEL_DIR}/tasks.c"
        "${FREERTOS_KERNEL_DIR}/list.c"
        "${FREERTOS_KERNEL_DIR}/queue.c"
        "${FREERTOS_KERNEL_DIR}/timers.c"
        "${FREERTOS_KERNEL_DIR}/event_groups.c"
        "${FREERTOS_KERNEL_DIR}/stream_buffer.c"
        "${FREERTOS_KERNEL_DIR}/portable/MemMang/heap_4.c"
    )

    target_include_directories(freertos_kernel
        PUBLIC
            "${FREERTOS_KERNEL_DIR}/include"
            "${AM335X_FREERTOS_CONFIG_DIR}"
    )

    target_compile_options(freertos_kernel
        PUBLIC
            -mcpu=cortex-a8
            -mtune=cortex-a8
            -mfloat-abi=hard
            -mfpu=neon
            -marm
            -mthumb-interwork
            -mlong-calls
            -ffreestanding
            -fdata-sections
            -ffunction-sections
    )

    target_compile_definitions(freertos_kernel
        PUBLIC
            __ARM_ARCH_7A__=1
            ARM_ARCH_7A=1
            AM335X_FREERTOS=1
    )

    # ========================================================================
    # AM335x FreeRTOS port
    # ========================================================================
    add_library(am335x_freertos_port STATIC
        "${AM335X_FREERTOS_PORT_DIR}/port.c"
        "${AM335X_FREERTOS_PORT_DIR}/startup.s"
        "${AM335X_FREERTOS_PORT_DIR}/exceptionhandlers.s"
    )
    add_library(am335x::freertos_port ALIAS am335x_freertos_port)

    target_include_directories(am335x_freertos_port
        PUBLIC
            "${AM335X_FREERTOS_PORT_DIR}"
            "${AM335X_FREERTOS_CONFIG_DIR}"
    )

    target_link_libraries(am335x_freertos_port
        PUBLIC
            freertos_kernel
            am335x::bsp
    )

    target_compile_options(am335x_freertos_port
        PRIVATE
            $<$<COMPILE_LANGUAGE:ASM>:-x;assembler-with-cpp>
    )
else()
    message(STATUS "FreeRTOS-Kernel not found under ${FREERTOS_KERNEL_DIR} - skipping FreeRTOS targets")
endif()
