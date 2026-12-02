set(I2C_EEPROM_TARGET am335x_i2c_eeprom)

add_am335x_firmware(${I2C_EEPROM_TARGET}
        LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"
        SOURCES src/init.cpp src/main.cpp
        LIBRARIES am335x::bsp am335x::log_rtt am335x::baremetal_runtime
        COMPILE_DEFINITIONS AM335X_BAREMETAL=1
)
