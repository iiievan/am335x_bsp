set(I2C_EEPROM_TARGET am335x_i2c_eeprom)

add_am335x_firmware(${I2C_EEPROM_TARGET}
        LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"
        SOURCES src/init.cpp src/main.cpp
        LIBRARIES am335x::bsp am335x::log_rtt am335x::baremetal_runtime
        COMPILE_DEFINITIONS AM335X_BAREMETAL=1
        GENERATE_HEX
        GENERATE_BIN
)
set_target_properties(${I2C_EEPROM_TARGET} PROPERTIES SUFFIX ".elf")

if(AM335X_BOOT_FROM_SD)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(I2C_BOOT_PACKER "${PROJECT_SOURCE_DIR}/tools/boot_image/pack.py")
    set(I2C_APP_FILE "${CMAKE_CURRENT_BINARY_DIR}/APP.BIN")
    add_custom_command(OUTPUT "${I2C_APP_FILE}"
            COMMAND "${Python3_EXECUTABLE}" "${I2C_BOOT_PACKER}"
                    "$<TARGET_FILE:${I2C_EEPROM_TARGET}>" "${I2C_APP_FILE}" "${CMAKE_OBJCOPY}"
            DEPENDS ${I2C_EEPROM_TARGET} "${I2C_BOOT_PACKER}"
            COMMENT "Packing I2C EEPROM APP.BIN for microSD"
            VERBATIM)
    add_custom_target(am335x_i2c_eeprom_sd DEPENDS "${I2C_APP_FILE}")
    add_dependencies(am335x_i2c_eeprom_sd am335x_boot)
endif()
