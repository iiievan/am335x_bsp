#ifndef AM335X_EXAMPLES_REPLICLAY_BOARD_HPP_
#define AM335X_EXAMPLES_REPLICLAY_BOARD_HPP_

#include <array>
#include <cstdint>

#include "drivers/io/ShiftReg595.hpp"
#include "drivers/pwm/Pca9685.hpp"
#include "hal/I2C/I2C.hpp"
#include "hal/SPI/SPI.hpp"
#include "hal/boards/repliclay_v1.hpp"

namespace REPLICLAY_BENCH {

struct EndstopSnapshot {
    bool x1 = false;
    bool x2 = false;
    bool y1 = false;
    bool y2 = false;
    bool z1 = false;
    bool z2 = false;
};

struct FaultSnapshot {
    bool x = false;
    bool y = false;
    bool z = false;
    bool e = false;
    bool h = false;
};

struct BoardInitStatus {
    bool ready = false;
    bool i2c_ok = false;
    bool pca_ok = false;
    bool spi_ok = false;
    bool sr_ok = false;
    DRIVERS::PWM::Pca9685::InitReport pca_report{};
    HAL::SPI::Status spi_status = HAL::SPI::Status::Ok;
    uint32_t spi_actual_hz = 0u;
};

// Hardware facade for RepliClay v1.0 cape:
//   - 22 GPIO pins (5x STEP, 5x DIR, 5x FAULT, 6x END_STOP, 1x PCA9685 ~OE on P9.41)
//   - I2C2 + PCA9685PW @ 0x7F (IREF_X/Y/Z/E/H, FAN0..3, HEATER_*)
//   - SPI1 + 5x SN74AHC595PW (TMC2100 CFG0..CFG5, EN_XYZ_, EN_EH_, TRISTATE_STEPPERS)
class RepliClayBoard final {
   public:
    using Axis = DRIVERS::IO::RepliClayShiftReg::Axis;
    using StepperMode = DRIVERS::IO::RepliClayShiftReg::StepperMode;

    RepliClayBoard() noexcept;

    [[nodiscard]] BoardInitStatus Init() noexcept;

    // Low-level STEP/DIR pin hooks (safe to call from DMTimer4 ISR).
    static void SetStepPin(Axis axis, bool high) noexcept;
    static void SetDirPin(Axis axis, bool positive) noexcept;

    [[nodiscard]] EndstopSnapshot ReadEndstops() const noexcept;
    [[nodiscard]] FaultSnapshot ReadFaults() const noexcept;

    // Stepper enable & TMC2100 mode via 5x SN74AHC595PW over SPI1.
    [[nodiscard]] HAL::SPI::Status SetXyzEnabled(bool enabled) noexcept;
    [[nodiscard]] HAL::SPI::Status SetEhEnabled(bool enabled) noexcept;
    [[nodiscard]] HAL::SPI::Status SetAllSteppersEnabled(bool enabled) noexcept;
    [[nodiscard]] HAL::SPI::Status SetAxisMode(Axis axis, StepperMode mode) noexcept;
    [[nodiscard]] HAL::SPI::Status SetAllAxesMode(StepperMode mode) noexcept;

    // Stepper RMS current (mA) via PCA9685 IREF_X/Y/Z/E/H (reject outside bench limits, 0 = minimum reference only).
    [[nodiscard]] HAL::I2C::Status SetAxisCurrentMa(Axis axis, uint16_t current_ma) noexcept;
    [[nodiscard]] HAL::I2C::Status SetAllAxesCurrentMa(uint16_t current_ma) noexcept;
    [[nodiscard]] uint16_t GetAxisCurrentMa(Axis axis) const noexcept {
        return axis_current_ma_[static_cast<size_t>(axis)];
    }

#ifdef REPLICLAY_IREF_CAL
    // Bench only. Raw LED11..15 counts are independent of the motor-current model.
    [[nodiscard]] HAL::I2C::Status SetCalTicks(uint16_t ticks) noexcept;
    Axis CalAxis() const noexcept { return cal_axis_; }
    bool SelectCalAxis(Axis a) noexcept {
        if (cal_ticks_ || !init_status_.ready || a > Axis::H) return false;
        cal_axis_ = a;
        return true;
    }
    [[nodiscard]] uint16_t CalTicks() const noexcept { return cal_ticks_; }
#endif

    // Fan outputs FAN0..FAN3 (0..100%).
    [[nodiscard]] HAL::I2C::Status SetFanPercent(uint8_t fan_index, uint8_t percent) noexcept;

    // PCA9685 ~OE pin (P9.41, active-low).
    void SetPwmOutputsEnabled(bool enabled) noexcept;

    [[nodiscard]] const DRIVERS::IO::RepliClayShiftReg& ShiftReg() const noexcept { return sr_; }
    [[nodiscard]] const BoardInitStatus& InitStatus() const noexcept { return init_status_; }

    bool FaultActive() const noexcept {
        const auto f = ReadFaults();
        return !(f.x && f.y && f.z && f.e && f.h);  // ERROR open drain, active low
    }
    bool Enabled(Axis a) const noexcept {
        return (a == Axis::E || a == Axis::H) ? sr_.IsEhEnabled() : sr_.IsXyzEnabled();
    }
    bool Settled() const noexcept;
   private:
#ifdef REPLICLAY_IREF_CAL
    Axis cal_axis_ = Axis::X;
    uint16_t cal_ticks_ = 0;
#endif
    uint32_t last_change_ms_ = 0;
    HAL::SPI::Status Commit() noexcept;
    HAL::I2C::Status CheckPwm(HAL::I2C::Status st, uint8_t ch, uint16_t ticks) noexcept;
    static HAL::BOARD::REPLICLAY::Pwm::Channel IrefChannelForAxis(Axis axis) noexcept;

    HAL::I2C::Master i2c2_;
    DRIVERS::PWM::Pca9685 pca_;
    HAL::SPI::Master spi1_;
    DRIVERS::IO::RepliClayShiftReg sr_{};
    std::array<uint16_t, 5> axis_current_ma_{};
    BoardInitStatus init_status_{};
};

}  // namespace REPLICLAY_BENCH

#endif  // AM335X_EXAMPLES_REPLICLAY_BOARD_HPP_
