#include "I2C.hpp"

namespace HAL::I2C {
void i2c0_interrupt_handler(void*) noexcept {
    Master::dispatch(0);
}
void i2c1_interrupt_handler(void*) noexcept {
    Master::dispatch(1);
}
void i2c2_interrupt_handler(void*) noexcept {
    Master::dispatch(2);
}
}  // namespace HAL::I2C
