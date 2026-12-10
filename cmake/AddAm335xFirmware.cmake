include_guard(GLOBAL)

include(CMakeParseArguments)

function(add_am335x_firmware TARGET)
    set(options BOOTLOADER ELF_ONLY)

    set(oneValueArgs LINKER_SCRIPT)

    set(multiValueArgs
            SOURCES
            LIBRARIES
            INCLUDE_DIRECTORIES
            COMPILE_DEFINITIONS)

    cmake_parse_arguments(FW
            "${options}"
            "${oneValueArgs}"
            "${multiValueArgs}"
            ${ARGN}
    )

    if(NOT FW_LINKER_SCRIPT)
        message(FATAL_ERROR "${TARGET}: LINKER_SCRIPT is required")
    endif()

    if(NOT EXISTS "${FW_LINKER_SCRIPT}")
        message(FATAL_ERROR "${TARGET}: linker script does not exist: "
                            "${FW_LINKER_SCRIPT}")
    endif()

    if(NOT FW_SOURCES)
        message(FATAL_ERROR "${TARGET}: SOURCES list is empty"
        )
    endif()

    add_executable(${TARGET} ${FW_SOURCES})
    get_filename_component(example "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
    set(output_dir "${PROJECT_BINARY_DIR}/${example}")
    set(elf_dir "${output_dir}")
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        # The ELF is an input to objcopy. Keep it with other build internals.
        set(elf_dir "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/firmware")
    endif()
    set_target_properties(${TARGET} PROPERTIES
            SUFFIX ".elf"
            RUNTIME_OUTPUT_DIRECTORY "${elf_dir}")

    set(map_file "${elf_dir}/${TARGET}.map")

    target_link_options(${TARGET} PRIVATE
            -nostartfiles
            "-T${FW_LINKER_SCRIPT}"
            "-Wl,-Map=${map_file}"
            -Wl,--cref
            -Wl,-gc-sections
            -Wl,--print-memory-usage
            -Wl,--no-warn-rwx-segments
            -Wl,-e,Entry
            -Wl,-u,Entry
            -Wl,-u,__aeabi_uidiv
            -Wl,-u,__aeabi_idiv
            -lc
            -lgcc
    )

    set_property(TARGET ${TARGET} APPEND
                 PROPERTY ADDITIONAL_CLEAN_FILES "${map_file}")

    target_link_libraries(${TARGET} PRIVATE ${FW_LIBRARIES})

    target_include_directories(${TARGET} PRIVATE ${FW_INCLUDE_DIRECTORIES})

    target_compile_definitions(${TARGET} PRIVATE ${FW_COMPILE_DEFINITIONS})

    target_compile_options(${TARGET}
            PRIVATE
            -Wall
            -Wextra

            $<$<COMPILE_LANGUAGE:CXX>:
            -fno-exceptions
            -fno-rtti
            -fno-use-cxa-atexit
            >

            $<$<COMPILE_LANGUAGE:ASM>:
            -x
            assembler-with-cpp
            >

            $<$<CONFIG:Debug>:-O0;-g3>
            $<$<CONFIG:Release>:-Os;-g0>
            $<$<CONFIG:RelWithDebInfo>:-Os;-g3>
    )

    target_link_options(${TARGET} PRIVATE
            -nostartfiles
            "-T${FW_LINKER_SCRIPT}"
            -Wl,-gc-sections
            -Wl,--print-memory-usage
            -Wl,--no-warn-rwx-segments
            -Wl,-e,Entry
            -Wl,-u,Entry
            -Wl,-u,__aeabi_uidiv
            -Wl,-u,__aeabi_idiv
            -lc
            -lgcc
    )

    # Пересобрать ELF при изменении linker script.
    set_property(TARGET ${TARGET} APPEND
                 PROPERTY LINK_DEPENDS "${FW_LINKER_SCRIPT}")

    if(AM335X_SD_IMAGES AND NOT FW_ELF_ONLY)
        set(packer "${PROJECT_SOURCE_DIR}/tools/boot_image/pack.py")
        set(mlo "${output_dir}/MLO")
        set_property(TARGET ${TARGET} APPEND PROPERTY LINK_DEPENDS "${packer}")
        if(FW_BOOTLOADER)
            add_custom_command(TARGET ${TARGET} POST_BUILD
                    BYPRODUCTS "${mlo}"
                    COMMAND "${CMAKE_COMMAND}" -E make_directory "${output_dir}"
                    COMMAND "${Python3_EXECUTABLE}" "${packer}" --mlo
                            "$<TARGET_FILE:${TARGET}>" "${mlo}" "${CMAKE_OBJCOPY}"
                    COMMENT "Packing bootloader MLO"
                    VERBATIM)
        else()
            set(boot_mlo "${PROJECT_BINARY_DIR}/bootloader/MLO")
            set(app "${output_dir}/APP.BIN")
            add_dependencies(${TARGET} am335x_boot)
            # Rebuild the pair when MLO changes, even when the app sources are unchanged.
            set_property(TARGET ${TARGET} APPEND PROPERTY LINK_DEPENDS "${boot_mlo}")
            add_custom_command(TARGET ${TARGET} POST_BUILD
                    BYPRODUCTS "${mlo}" "${app}"
                    COMMAND "${CMAKE_COMMAND}" -E make_directory "${output_dir}"
                    COMMAND "${Python3_EXECUTABLE}" "${packer}"
                            "$<TARGET_FILE:${TARGET}>" "${app}" "${CMAKE_OBJCOPY}"
                    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${boot_mlo}" "${mlo}"
                    COMMENT "Packing ${example} microSD images"
                    VERBATIM)
        endif()
    endif()

    if(CMAKE_SIZE)
        add_custom_command(TARGET ${TARGET}
                           POST_BUILD
                           COMMAND
                           ${CMAKE_SIZE}
                           $<TARGET_FILE:${TARGET}>
                           COMMENT "Memory usage for ${TARGET}"
                           VERBATIM)
    endif()
endfunction()
