#pragma once
#include "drivers/pwm/Pca9685.hpp"
#include "hal/boards/repliclay_v1.hpp"

namespace DD27 {
using Chip = DRIVERS::PWM::Pca9685;
using Status = HAL::I2C::Status;
namespace RC = HAL::BOARD::REPLICLAY;
static_assert(RC::Pwm::kPcaVddMv == 3300);
struct Output { uint8_t pin, led; const char* net; };
inline constexpr Output outputs[]{
    {9,3,"HEATER_H"}, {10,4,"HEATER_HBP"}, {11,5,"HEATER_E"}, {13,7,"FAN0"},
    {15,8,"FAN1"}, {16,9,"FAN2"}, {17,10,"FAN3"}, {18,11,"IREF_X_RAW"},
    {19,12,"IREF_Y_RAW"}, {20,13,"IREF_Z_RAW"}, {21,14,"IREF_E_RAW"}, {22,15,"IREF_H_RAW"}
};
constexpr uint16_t millivolts(unsigned led) {
    unsigned mv = 500;
    for (auto o : outputs) {
        if (o.led == led) return mv;
        mv += 100;
    }
    return 0;
}
constexpr uint16_t ticks(unsigned led) {
    return Chip::DutyTicksForVoltageMv(millivolts(led), RC::Pwm::kPcaVddMv);
}
// Caller keeps OE high until the complete image has been checked.
inline Status program(Chip& chip, uint8_t& channel) {
    for (auto o : outputs) {
        channel = o.led;
        auto st = chip.SetChannelDutyTicks(channel, ticks(channel));
        if (st != Status::Ok) return st;
    }
    return Status::Ok;
}
inline Status verify(Chip& chip, uint8_t& channel) {
    for (channel = 0; channel < 16; ++channel) {
        uint16_t on{}, off{};
        auto st = chip.GetChannelRaw(channel, on, off);
        if (st != Status::Ok) return st;
        if (on || off != (ticks(channel) ? ticks(channel) : Chip::kFullBit))
            return Status::AccessError;
    }
    return Status::Ok;
}
}  // namespace DD27
