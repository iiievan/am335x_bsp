# Reusable TinyUSB 0.21.0 integration helper for AM335x BSP targets.
# Compiles upstream TinyUSB sources from thirdparty/tinyusb/src without portable/
# and binds our C++ AM335x HCD/DCD adapters from src/hal/USB/.

function(am335x_use_tinyusb target)
    cmake_parse_arguments(TUSB
        "HOST;DEVICE"
        "CONFIG_DIR;OS"
        "CLASSES"
        ${ARGN}
    )

    set(tusb_src_dir "${PROJECT_SOURCE_DIR}/thirdparty/tinyusb/src")
    if(NOT EXISTS "${tusb_src_dir}/tusb.c")
        message(FATAL_ERROR "TinyUSB sources not found under ${tusb_src_dir}")
    endif()
    if(NOT TUSB_CONFIG_DIR)
        message(FATAL_ERROR "am335x_use_tinyusb(${target}) requires CONFIG_DIR")
    endif()

    set(tusb_sources
        "${tusb_src_dir}/tusb.c"
        "${tusb_src_dir}/common/tusb_fifo.c"
    )

    if(TUSB_HOST)
        list(APPEND tusb_sources
            "${tusb_src_dir}/host/usbh.c"
            "${tusb_src_dir}/host/hub.c"
            "${PROJECT_SOURCE_DIR}/src/hal/USB/tusb_hcd_am335x.cpp"
        )
    endif()

    if(TUSB_DEVICE)
        target_compile_definitions(${target} PRIVATE AM335X_DCD_CLOCK_CHECK=1)
        list(APPEND tusb_sources
            "${tusb_src_dir}/device/usbd.c"
            "${PROJECT_SOURCE_DIR}/src/hal/USB/tusb_dcd_am335x.cpp"
        )
    endif()

    foreach(cls IN LISTS TUSB_CLASSES)
        if(cls STREQUAL "HID_HOST")
            list(APPEND tusb_sources "${tusb_src_dir}/class/hid/hid_host.c")
        elseif(cls STREQUAL "CDC_HOST")
            list(APPEND tusb_sources "${tusb_src_dir}/class/cdc/cdc_host.c")
        elseif(cls STREQUAL "MSC_HOST")
            list(APPEND tusb_sources "${tusb_src_dir}/class/msc/msc_host.c")
        elseif(cls STREQUAL "VENDOR_HOST")
            list(APPEND tusb_sources "${tusb_src_dir}/class/vendor/vendor_host.c")
        elseif(cls STREQUAL "CDC_DEVICE")
            list(APPEND tusb_sources "${tusb_src_dir}/class/cdc/cdc_device.c")
        elseif(cls STREQUAL "HID_DEVICE")
            list(APPEND tusb_sources "${tusb_src_dir}/class/hid/hid_device.c")
        elseif(cls STREQUAL "MSC_DEVICE")
            list(APPEND tusb_sources "${tusb_src_dir}/class/msc/msc_device.c")
        elseif(cls STREQUAL "VENDOR_DEVICE")
            list(APPEND tusb_sources "${tusb_src_dir}/class/vendor/vendor_device.c")
        else()
            message(FATAL_ERROR "Unknown TinyUSB class '${cls}' in am335x_use_tinyusb(${target})")
        endif()
    endforeach()

    if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
        set_source_files_properties(${tusb_sources} PROPERTIES
            COMPILE_OPTIONS "-mno-unaligned-access"
        )
    endif()

    target_sources(${target} PRIVATE ${tusb_sources})
    target_include_directories(${target} PRIVATE
        "${tusb_src_dir}"
        "${TUSB_CONFIG_DIR}"
    )

    if(TUSB_OS STREQUAL "FREERTOS")
        target_compile_definitions(${target} PRIVATE CFG_TUSB_OS=OPT_OS_FREERTOS)
    elseif(TUSB_OS STREQUAL "NONE")
        target_compile_definitions(${target} PRIVATE CFG_TUSB_OS=OPT_OS_NONE)
    endif()
endfunction()
