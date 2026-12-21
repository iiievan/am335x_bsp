#include "drivers/io/ShiftReg595.hpp"

namespace DRIVERS::IO {

void RepliClayShiftReg::SetAxisMode(Axis axis, StepperMode mode) noexcept {
    auto& cfg = axes_[static_cast<size_t>(axis)];
    switch (mode) {
        case StepperMode::FullStepSpreadCycle:
            cfg.cfg1 = TriState::Low;
            cfg.cfg2 = TriState::Low;
            break;
        case StepperMode::HalfStepSpreadCycle:
            cfg.cfg1 = TriState::High;
            cfg.cfg2 = TriState::Low;
            break;
        case StepperMode::HalfStepInterpSpreadCycle:
            cfg.cfg1 = TriState::Open;
            cfg.cfg2 = TriState::Low;
            break;
        case StepperMode::QuarterStepSpreadCycle:
            cfg.cfg1 = TriState::Low;
            cfg.cfg2 = TriState::High;
            break;
        case StepperMode::SixteenthStepSpreadCycle:
            cfg.cfg1 = TriState::High;
            cfg.cfg2 = TriState::High;
            break;
        case StepperMode::QuarterStepInterpSpreadCycle:
            cfg.cfg1 = TriState::Open;
            cfg.cfg2 = TriState::High;
            break;
        case StepperMode::SixteenthStepInterpSpreadCycle:
            cfg.cfg1 = TriState::Low;
            cfg.cfg2 = TriState::Open;
            break;
        case StepperMode::QuarterStepStealthChop:
            cfg.cfg1 = TriState::High;
            cfg.cfg2 = TriState::Open;
            break;
        case StepperMode::SixteenthStepStealthChop:
            cfg.cfg1 = TriState::Open;
            cfg.cfg2 = TriState::Open;
            break;
    }
}

void RepliClayShiftReg::SetAxisConfig(Axis axis, const AxisConfig& cfg) noexcept {
    axes_[static_cast<size_t>(axis)] = cfg;
}

const RepliClayShiftReg::AxisConfig& RepliClayShiftReg::GetAxisConfig(Axis axis) const noexcept {
    return axes_[static_cast<size_t>(axis)];
}

void RepliClayShiftReg::SetServoEnabled(uint8_t index, bool enabled) noexcept {
    if (index == 0u) {
        servo0_enabled_ = enabled;
    } else if (index == 1u) {
        servo1_enabled_ = enabled;
    }
}

std::array<uint8_t, RepliClayShiftReg::kChainLength> RepliClayShiftReg::BuildFrame() const noexcept {
    // TRISTATE_STEPPERS (DD7.Q0): 1 = drive EN_XYZ_/EN_EH_ through DD11/DD2; 0 = Hi-Z (standstill power-down).
    const bool tristate_drive = !standstill_power_down_;
    // TMC2100 CFG6_ENN is active-LOW: 0 = enabled, 1 = disabled.
    const bool en_xyz_pin = !xyz_enabled_;
    const bool en_eh_pin = !eh_enabled_;

    return {
        EncodeAxisByte(axes_[static_cast<size_t>(Axis::H)], tristate_drive),  // [0] -> DD7  (H)
        EncodeAxisByte(axes_[static_cast<size_t>(Axis::E)], en_eh_pin),       // [1] -> DD3  (E)
        EncodeAxisByte(axes_[static_cast<size_t>(Axis::Z)], servo1_enabled_), // [2] -> DD20 (Z)
        EncodeAxisByte(axes_[static_cast<size_t>(Axis::Y)], servo0_enabled_), // [3] -> DD16 (Y)
        EncodeAxisByte(axes_[static_cast<size_t>(Axis::X)], en_xyz_pin),      // [4] -> DD12 (X)
    };
}

HAL::SPI::Status RepliClayShiftReg::Apply(HAL::SPI::Master& spi,
                                          uint32_t timeout_ms) const noexcept {
    const auto frame = BuildFrame();
    return spi.Write(frame.data(), frame.size(), timeout_ms);
}

}  // namespace DRIVERS::IO
