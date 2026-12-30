#include "drivers/pwm/Pca9685.hpp"

namespace DRIVERS::PWM {
using Policy = HAL::I2C::Master::AddressPolicy;
static constexpr Policy PolicyFor(uint8_t address) noexcept {
    return address == 0x7Fu ? Policy::Device7F : Policy::Standard;
}

void Pca9685::DelayMs(uint32_t ms) const noexcept {
    if (ms == 0u || now_ms_ == nullptr) {
        return;
    }
    const uint32_t start = now_ms_();
    while (static_cast<uint32_t>(now_ms_() - start) < ms) {
        // Spin until the monotonic millisecond clock advances.
    }
}

HAL::I2C::Status Pca9685::SoftwareReset(HAL::I2C::Master& bus,
                                        HAL::I2C::Master::Clock now_ms,
                                        uint32_t timeout_ms) noexcept {
    const uint8_t cmd = kSoftwareResetCmd;
    const auto res = bus.transfer(kGeneralCallAddress, &cmd, 1u, nullptr, 0u, now_ms, timeout_ms, Policy::GeneralCallReset);
    return res.status;
}

HAL::I2C::Status Pca9685::ReadReg(Reg reg, uint8_t& value, uint32_t timeout_ms) noexcept {
    const uint8_t reg_addr = static_cast<uint8_t>(reg);
    const auto res = bus_.transfer(address_, &reg_addr, 1u, &value, 1u, now_ms_, timeout_ms, PolicyFor(address_));
    return res.status;
}

HAL::I2C::Status Pca9685::WriteReg(Reg reg, uint8_t value, uint32_t timeout_ms) noexcept {
    const uint8_t payload[2] = {static_cast<uint8_t>(reg), value};
    const auto res =
        bus_.transfer(address_, payload, sizeof(payload), nullptr, 0u, now_ms_, timeout_ms, PolicyFor(address_));
    return res.status;
}

Pca9685::InitReport Pca9685::Init(const Config& cfg) noexcept {
    InitReport rep{};
    const uint32_t to = cfg.i2c_timeout_ms;

    auto fail = [&rep](HAL::I2C::Status st) noexcept -> InitReport {
        rep.ok = false;
        rep.i2c_status = st;
        return rep;
    };

    const uint8_t prescale = ComputePrescale(cfg.pwm_freq_hz, cfg.osc_hz);
    rep.prescale_requested = prescale;

    const uint8_t mode2 = static_cast<uint8_t>(
        (cfg.invert ? Mode2::kInvert : 0u) |
        (cfg.change_on_ack ? Mode2::kOutChangeOnAck : 0u) |
        (cfg.totem_pole ? Mode2::kOutDrvTotemPole : 0u) |
        (cfg.outne & Mode2::kOutNeMask));

    // 1. Put oscillator to SLEEP with Auto-Increment enabled so PRE_SCALE can be programmed.
    const uint8_t base_mode1 =
        static_cast<uint8_t>(Mode1::kAutoInc | (cfg.enable_all_call ? Mode1::kAllCall : 0u));
    auto st = WriteReg(Reg::kMode1, static_cast<uint8_t>(base_mode1 | Mode1::kSleep), to);
    if (st != HAL::I2C::Status::Ok) {
        return fail(st);
    }

    // 2. Configure output driver stage (totem-pole, polarity, ~OE disabled behavior).
    st = WriteReg(Reg::kMode2, mode2, to);
    if (st != HAL::I2C::Status::Ok) {
        return fail(st);
    }

    // 3. Program PWM prescaler while oscillator is asleep.
    st = WriteReg(Reg::kPreScale, prescale, to);
    if (st != HAL::I2C::Status::Ok) {
        return fail(st);
    }

    // 4. Zero all 16 channels before waking the oscillator so nothing glitches on startup.
    if (cfg.zero_outputs_on_init) {
        st = SetAllOff(to);
        if (st != HAL::I2C::Status::Ok) {
            return fail(st);
        }
    }

    // 5. Wake oscillator and wait >= 500 us for internal 25 MHz clock stabilization.
    st = WriteReg(Reg::kMode1, base_mode1, to);
    if (st != HAL::I2C::Status::Ok) {
        return fail(st);
    }
    DelayMs(cfg.osc_settle_ms);

    // 6. Issue RESTART if the chip flagged pending PWM channels after wake.
    uint8_t mode1_cur = 0;
    st = ReadReg(Reg::kMode1, mode1_cur, to);
    if (st != HAL::I2C::Status::Ok) {
        return fail(st);
    }
    if ((mode1_cur & Mode1::kRestart) != 0u) {
        st = WriteReg(Reg::kMode1, static_cast<uint8_t>(base_mode1 | Mode1::kRestart), to);
        if (st != HAL::I2C::Status::Ok) {
            return fail(st);
        }
    }

    // 7. Read back latched hardware state for telemetry and verification.
    st = ReadReg(Reg::kMode1, rep.mode1_after, to);
    if (st != HAL::I2C::Status::Ok) {
        return fail(st);
    }
    st = ReadReg(Reg::kMode2, rep.mode2_after, to);
    if (st != HAL::I2C::Status::Ok) {
        return fail(st);
    }
    st = ReadReg(Reg::kPreScale, rep.prescale_readback, to);
    if (st != HAL::I2C::Status::Ok) {
        return fail(st);
    }

    rep.actual_freq_hz = ActualFrequencyHz(rep.prescale_readback, cfg.osc_hz);
    rep.i2c_status = HAL::I2C::Status::Ok;
    rep.ok = ((rep.mode2_after & 0x1Fu) == mode2) &&
             ((rep.mode1_after & 0x7Fu) == base_mode1) && (rep.prescale_readback == prescale) &&
             ((rep.mode1_after & Mode1::kSleep) == 0u) &&
             ((rep.mode1_after & Mode1::kAutoInc) != 0u);
    return rep;
}

HAL::I2C::Status Pca9685::SetFrequency(uint32_t freq_hz,
                                       uint32_t osc_hz,
                                       uint32_t timeout_ms,
                                       uint32_t osc_settle_ms) noexcept {
    uint8_t old_mode1 = 0;
    auto st = ReadReg(Reg::kMode1, old_mode1, timeout_ms);
    if (st != HAL::I2C::Status::Ok) {
        return st;
    }

    const uint8_t prescale = ComputePrescale(freq_hz, osc_hz);
    const uint8_t active_mode1 =
        static_cast<uint8_t>((old_mode1 & ~(Mode1::kRestart | Mode1::kSleep)) | Mode1::kAutoInc);
    const uint8_t sleep_mode1 = static_cast<uint8_t>(active_mode1 | Mode1::kSleep);

    st = WriteReg(Reg::kMode1, sleep_mode1, timeout_ms);
    if (st != HAL::I2C::Status::Ok) {
        return st;
    }

    st = WriteReg(Reg::kPreScale, prescale, timeout_ms);
    if (st != HAL::I2C::Status::Ok) {
        return st;
    }

    st = WriteReg(Reg::kMode1, active_mode1, timeout_ms);
    if (st != HAL::I2C::Status::Ok) {
        return st;
    }
    DelayMs(osc_settle_ms);

    return WriteReg(Reg::kMode1, static_cast<uint8_t>(active_mode1 | Mode1::kRestart), timeout_ms);
}

HAL::I2C::Status Pca9685::SetChannelRaw(uint8_t channel,
                                        uint16_t on_tick,
                                        uint16_t off_tick,
                                        uint32_t timeout_ms) noexcept {
    if (channel >= kChannelCount) {
        return HAL::I2C::Status::InvalidArgument;
    }

    const uint8_t reg_addr = static_cast<uint8_t>(static_cast<uint8_t>(Reg::kLed0OnL) + channel * 4u);
    const uint8_t payload[5] = {
        reg_addr,
        static_cast<uint8_t>(on_tick & 0xFFu),
        static_cast<uint8_t>((on_tick >> 8) & 0x1Fu),
        static_cast<uint8_t>(off_tick & 0xFFu),
        static_cast<uint8_t>((off_tick >> 8) & 0x1Fu),
    };
    const auto res =
        bus_.transfer(address_, payload, sizeof(payload), nullptr, 0u, now_ms_, timeout_ms, PolicyFor(address_));
    return res.status;
}

HAL::I2C::Status Pca9685::GetChannelRaw(uint8_t channel,
                                        uint16_t& on_tick,
                                        uint16_t& off_tick,
                                        uint32_t timeout_ms) noexcept {
    if (channel >= kChannelCount) {
        return HAL::I2C::Status::InvalidArgument;
    }

    const uint8_t reg_addr = static_cast<uint8_t>(static_cast<uint8_t>(Reg::kLed0OnL) + channel * 4u);
    uint8_t raw[4]{};
    const auto res = bus_.transfer(address_, &reg_addr, 1u, raw, sizeof(raw), now_ms_, timeout_ms, PolicyFor(address_));
    if (res.status != HAL::I2C::Status::Ok) {
        return res.status;
    }

    on_tick = static_cast<uint16_t>(raw[0] | (static_cast<uint16_t>(raw[1] & 0x1Fu) << 8));
    off_tick = static_cast<uint16_t>(raw[2] | (static_cast<uint16_t>(raw[3] & 0x1Fu) << 8));
    return HAL::I2C::Status::Ok;
}

HAL::I2C::Status Pca9685::SetChannelDutyTicks(uint8_t channel,
                                              uint16_t duty_ticks,
                                              uint32_t timeout_ms) noexcept {
    if (duty_ticks == 0u) {
        return SetChannelFullOff(channel, timeout_ms);
    }
    if (duty_ticks >= kMaxTicks) {
        return SetChannelFullOn(channel, timeout_ms);
    }
    return SetChannelRaw(channel, 0u, static_cast<uint16_t>(duty_ticks & kTickMask), timeout_ms);
}

HAL::I2C::Status Pca9685::SetChannelDutyPermille(uint8_t channel,
                                                 uint16_t permille,
                                                 uint32_t timeout_ms) noexcept {
    return SetChannelDutyTicks(channel, DutyTicksFromPermille(permille), timeout_ms);
}

HAL::I2C::Status Pca9685::SetChannelFullOff(uint8_t channel, uint32_t timeout_ms) noexcept {
    return SetChannelRaw(channel, 0u, kFullBit, timeout_ms);
}

HAL::I2C::Status Pca9685::SetChannelFullOn(uint8_t channel, uint32_t timeout_ms) noexcept {
    return SetChannelRaw(channel, kFullBit, 0u, timeout_ms);
}

HAL::I2C::Status Pca9685::SetAllOff(uint32_t timeout_ms) noexcept {
    const uint8_t payload[5] = {
        static_cast<uint8_t>(Reg::kAllLedOnL),
        0x00u,
        0x00u,
        0x00u,
        static_cast<uint8_t>(kFullBit >> 8),
    };
    const auto res =
        bus_.transfer(address_, payload, sizeof(payload), nullptr, 0u, now_ms_, timeout_ms, PolicyFor(address_));
    return res.status;
}

}  // namespace DRIVERS::PWM
