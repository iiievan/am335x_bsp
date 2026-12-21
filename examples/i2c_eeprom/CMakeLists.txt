set(I2C_EEPROM_TARGET am335x_i2c_eeprom)
option(AM335X_I2C_EEPROM_FAULT_DEMO "Run FIFO checks and one-shot I2C error tests" ON)

option(AM335X_I2C_EEPROM_EXTERNAL_AL "Probe I2C2 for an external arbitration injector" ON)

option(REPLICLAY_DD27_PWM "Drive heater, fan and IREF pins on unloaded 3.3V cape" ON)
if(REPLICLAY_DD27_PWM)
    set(AM335X_I2C_EEPROM_EXTERNAL_AL OFF)
    set(AM335X_I2C_EEPROM_FAULT_DEMO OFF)
endif()

add_am335x_firmware(${I2C_EEPROM_TARGET}
        LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/../common/baremetal_runtime/am335x_baremetal.ld"
        SOURCES src/init.cpp src/main.cpp
        LIBRARIES am335x::bsp am335x::log_rtt am335x::baremetal_runtime
        COMPILE_DEFINITIONS AM335X_BAREMETAL=1 AM335X_BAREMETAL_LOG_UART=1
            REPLICLAY_DD27_PWM=$<BOOL:${REPLICLAY_DD27_PWM}>
            AM335X_I2C_EEPROM_EXTERNAL_AL=$<BOOL:${AM335X_I2C_EEPROM_EXTERNAL_AL}>
            AM335X_I2C_EEPROM_FAULT_DEMO=$<BOOL:${AM335X_I2C_EEPROM_FAULT_DEMO}>
)

if(REPLICLAY_DD27_PWM)
    target_sources(${I2C_EEPROM_TARGET} PRIVATE src/PwmBench.cpp)
endif()
am335x_use_board_init(${I2C_EEPROM_TARGET} PioInit)
