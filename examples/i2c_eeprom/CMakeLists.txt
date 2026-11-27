set(I2C_EEPROM_TARGET am335x_i2c_eeprom)
set(BOOT_SRAM_LENGTH 0xFC00)
set(BOOT_RTT_ORIGIN 0x40300000)
set(BOOT_RTT_LENGTH 0xFC00)

set(I2C_EEPROM_LINKER_SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/am335x_i2c_eeprom.ld")
configure_file(../bootloader/am335x_boot.ld.in "${I2C_EEPROM_LINKER_SCRIPT}" @ONLY)

add_am335x_firmware(${I2C_EEPROM_TARGET}
        LINKER_SCRIPT "${I2C_EEPROM_LINKER_SCRIPT}"
        SOURCES src/init.cpp src/main.cpp
        LIBRARIES am335x::bsp am335x::log_rtt am335x::baremetal_runtime
)
set_target_properties(${I2C_EEPROM_TARGET} PROPERTIES SUFFIX ".elf")
# Keep the ELF load segment out of the ROM-reserved bytes below Entry.
target_link_options(${I2C_EEPROM_TARGET} PRIVATE "-Wl,-n")
