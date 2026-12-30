#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
run_test() {
    "${CXX:-g++}" -std=c++17 -Isrc -Iexamples/repliclay_stepper_test/src "$@" -o "$d/test"
    "$d/test"
}
run_test tests/i2c/master_irq_test.cpp src/hal/I2C/I2C.cpp src/hal/I2C/i2c_interrupt_handlers.cpp
run_test tests/i2c/pca9685_test.cpp src/drivers/pwm/Pca9685.cpp
run_test tests/spi/mcspi_shiftreg_test.cpp src/hal/SPI/SPI.cpp src/drivers/io/ShiftReg595.cpp
run_test tests/spi/stepgen_test.cpp examples/repliclay_stepper_test/src/StepGen.cpp

run_test tests/repliclay/x8.cpp
run_test tests/repliclay/iref_fit.cpp
run_test tests/repliclay/thermal.cpp
