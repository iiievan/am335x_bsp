#ifndef AM335X_DRIVERS_PWM_PCA9685_HPP_
#define AM335X_DRIVERS_PWM_PCA9685_HPP_

#include <cstdint>

#include "hal/I2C/I2C.hpp"

namespace DRIVERS::PWM {

// NXP PCA9685 16-channel, 12-bit Fm+ I2C PWM controller driver over HAL::I2C::Master.
// All 16 channels share one programmable PWM frequency (24..1526 Hz with internal 25 MHz osc).
// Designed for bare-metal / FreeRTOS builds without exceptions, RTTI, or libm.
class Pca9685 final {
   public:
    static constexpr uint8_t kDefaultAddress = 0x40u;   // A5..A0 = 000000
    static constexpr uint8_t kRepliClayAddress = 0x7Fu; // A5..A0 = 111111 (RepliClay v1.0 DD27)
    static constexpr uint8_t kAllCallAddress = 0x70u;   // Default LED All Call address
    static constexpr uint8_t kGeneralCallAddress = 0x00u;
    static constexpr uint8_t kSoftwareResetCmd = 0x06u;

    static constexpr uint8_t kChannelCount = 16u;
    static constexpr uint16_t kMaxTicks = 4096u;
    static constexpr uint16_t kFullBit = 0x1000u;
    static constexpr uint16_t kTickMask = 0x0FFFu;

    static constexpr uint32_t kInternalOscHz = 25'000'000u;
    static constexpr uint8_t kMinPrescale = 0x03u;  // ~1526 Hz @ 25 MHz
    static constexpr uint8_t kMaxPrescale = 0xFFu;  // ~24 Hz   @ 25 MHz

    enum class Reg : uint8_t {
        kMode1 = 0x00u,
        kMode2 = 0x01u,
        kSubAdr1 = 0x02u,
        kSubAdr2 = 0x03u,
        kSubAdr3 = 0x04u,
        kAllCallAdr = 0x05u,
        kLed0OnL = 0x06u,
        kLed0OnH = 0x07u,
        kLed0OffL = 0x08u,
        kLed0OffH = 0x09u,
        kAllLedOnL = 0xFAu,
        kAllLedOnH = 0xFBu,
        kAllLedOffL = 0xFCu,
        kAllLedOffH = 0xFDu,
        kPreScale = 0xFEu,
    };

    // MODE1 register bits (datasheet section 7.3.1)
    struct Mode1 {
        static constexpr uint8_t kRestart = 1u << 7;
        static constexpr uint8_t kExtClk = 1u << 6;
        static constexpr uint8_t kAutoInc = 1u << 5;
        static constexpr uint8_t kSleep = 1u << 4;
        static constexpr uint8_t kSub1 = 1u << 3;
        static constexpr uint8_t kSub2 = 1u << 2;
        static constexpr uint8_t kSub3 = 1u << 1;
        static constexpr uint8_t kAllCall = 1u << 0;
    };

    // MODE2 register bits (datasheet section 7.3.1)
    struct Mode2 {
        static constexpr uint8_t kInvert = 1u << 4;
        static constexpr uint8_t kOutChangeOnAck = 1u << 3;
        static constexpr uint8_t kOutDrvTotemPole = 1u << 2;
        static constexpr uint8_t kOutNeMask = 0x03u;
        static constexpr uint8_t kOutNeLow = 0x00u;     // LEDn = 0 when ~OE = 1
        static constexpr uint8_t kOutNeHighOrHiZ = 0x01u;
        static constexpr uint8_t kOutNeHiZ = 0x02u;
    };

    struct Config {
        uint32_t pwm_freq_hz = 1526u;          // High PWM frequency reduces ripple on RC-filtered IREF
        uint32_t osc_hz = kInternalOscHz;      // Internal 25 MHz oscillator
        bool totem_pole = true;                // Push-pull outputs (required for MOSFET gates & RC filters)
        bool invert = false;                   // Non-inverted outputs
        bool change_on_ack = false;            // Update outputs on I2C STOP (clean multi-byte updates)
        uint8_t outne = Mode2::kOutNeLow;      // Force outputs LOW while ~OE is HIGH
        bool enable_all_call = true;           // Keep 0x70 All Call enabled
        bool zero_outputs_on_init = true;      // Set all 16 channels Full-OFF before enabling PWM
        uint32_t i2c_timeout_ms = 50u;
        uint32_t osc_settle_ms = 2u;           // Datasheet requires >= 500 us after clearing SLEEP
    };

    struct InitReport {
        bool ok = false;
        HAL::I2C::Status i2c_status = HAL::I2C::Status::Ok;
        uint8_t prescale_requested = 0;
        uint8_t prescale_readback = 0;
        uint8_t mode1_after = 0;
        uint8_t mode2_after = 0;
        uint32_t actual_freq_hz = 0;
    };

    Pca9685(HAL::I2C::Master& bus,
            HAL::I2C::Master::Clock now_ms,
            uint8_t address = kDefaultAddress) noexcept
        : bus_(bus), now_ms_(now_ms), address_(address) {}

    [[nodiscard]] uint8_t Address() const noexcept { return address_; }

    // I2C General Call Software Reset (resets all PCA9685 devices on the bus).
    [[nodiscard]] static HAL::I2C::Status SoftwareReset(HAL::I2C::Master& bus,
                                                        HAL::I2C::Master::Clock now_ms,
                                                        uint32_t timeout_ms = 50u) noexcept;

    [[nodiscard]] HAL::I2C::Status ReadReg(Reg reg,
                                           uint8_t& value,
                                           uint32_t timeout_ms = 50u) noexcept;
    [[nodiscard]] HAL::I2C::Status WriteReg(Reg reg,
                                            uint8_t value,
                                            uint32_t timeout_ms = 50u) noexcept;

    [[nodiscard]] InitReport Init(const Config& cfg) noexcept;
    [[nodiscard]] InitReport Init() noexcept { return Init(Config{}); }

    // Updates PRE_SCALE using the datasheet SLEEP -> PRE_SCALE -> WAKE -> wait -> RESTART sequence.
    [[nodiscard]] HAL::I2C::Status SetFrequency(uint32_t freq_hz,
                                                uint32_t osc_hz = kInternalOscHz,
                                                uint32_t timeout_ms = 50u,
                                                uint32_t osc_settle_ms = 2u) noexcept;

    // Raw 12-bit ON/OFF register write (bit 12 = FULL_ON / FULL_OFF).
    [[nodiscard]] HAL::I2C::Status SetChannelRaw(uint8_t channel,
                                                 uint16_t on_tick,
                                                 uint16_t off_tick,
                                                 uint32_t timeout_ms = 50u) noexcept;

    [[nodiscard]] HAL::I2C::Status GetChannelRaw(uint8_t channel,
                                                 uint16_t& on_tick,
                                                 uint16_t& off_tick,
                                                 uint32_t timeout_ms = 50u) noexcept;

    // Sets duty cycle in 12-bit ticks: 0 = Full-OFF, 1..4095 = PWM, >= 4096 = Full-ON.
    [[nodiscard]] HAL::I2C::Status SetChannelDutyTicks(uint8_t channel,
                                                       uint16_t duty_ticks,
                                                       uint32_t timeout_ms = 50u) noexcept;

    // Sets duty cycle in permille: 0 = 0.0% (Full-OFF), 1000 = 100.0% (Full-ON).
    [[nodiscard]] HAL::I2C::Status SetChannelDutyPermille(uint8_t channel,
                                                          uint16_t permille,
                                                          uint32_t timeout_ms = 50u) noexcept;

    [[nodiscard]] HAL::I2C::Status SetChannelFullOff(uint8_t channel,
                                                     uint32_t timeout_ms = 50u) noexcept;

    [[nodiscard]] HAL::I2C::Status SetChannelFullOn(uint8_t channel,
                                                    uint32_t timeout_ms = 50u) noexcept;

    // Sets all 16 channels to Full-OFF in a single 5-byte I2C transaction.
    [[nodiscard]] HAL::I2C::Status SetAllOff(uint32_t timeout_ms = 50u) noexcept;

    // Pure constexpr helpers (integer-only, safe for bare-metal & host unit tests).
    [[nodiscard]] static constexpr uint8_t ComputePrescale(uint32_t freq_hz,
                                                           uint32_t osc_hz = kInternalOscHz) noexcept {
        if (freq_hz == 0u) {
            return kMaxPrescale;
        }
        const uint64_t denom = 4096ull * static_cast<uint64_t>(freq_hz);
        const uint64_t rounded = (static_cast<uint64_t>(osc_hz) + denom / 2ull) / denom;
        if (rounded <= static_cast<uint64_t>(kMinPrescale) + 1ull) {
            return kMinPrescale;
        }
        const uint64_t prescale = rounded - 1ull;
        if (prescale > kMaxPrescale) {
            return kMaxPrescale;
        }
        return static_cast<uint8_t>(prescale);
    }

    [[nodiscard]] static constexpr uint32_t ActualFrequencyHz(
        uint8_t prescale,
        uint32_t osc_hz = kInternalOscHz) noexcept {
        const uint64_t denom = 4096ull * (static_cast<uint64_t>(prescale) + 1ull);
        return static_cast<uint32_t>((static_cast<uint64_t>(osc_hz) + denom / 2ull) / denom);
    }

    [[nodiscard]] static constexpr uint16_t DutyTicksFromPermille(uint16_t permille) noexcept {
        if (permille == 0u) {
            return 0u;
        }
        if (permille >= 1000u) {
            return kMaxTicks;
        }
        return static_cast<uint16_t>((static_cast<uint32_t>(permille) * kMaxTicks + 500u) / 1000u);
    }

    // Converts a target RC-filtered analog voltage (mV) to 12-bit PCA9685 duty ticks.
    [[nodiscard]] static constexpr uint16_t DutyTicksForVoltageMv(uint16_t target_mv,
                                                                  uint16_t vdd_mv = 5000u) noexcept {
        if (vdd_mv == 0u || target_mv == 0u) {
            return 0u;
        }
        if (target_mv >= vdd_mv) {
            return kMaxTicks;
        }
        return static_cast<uint16_t>(
            (static_cast<uint32_t>(target_mv) * kMaxTicks + (vdd_mv / 2u)) / vdd_mv);
    }

    // TMC2100 datasheet rev 1.13:
    //   I_RMS = (V_AIN / 2.5 V) * (0.320 V / (R_SENSE + 0.02 Ohm)) / sqrt(2)
    // => V_AIN [mV] = I_RMS [mA] * 2500 * (R_SENSE_mOhm + 20) * sqrt(2) / 320000
    // With R_SENSE = 100 mOhm (RepliClay v1.0): V_AIN [mV] ~= 1.325825 * I_RMS [mA].
    [[nodiscard]] static constexpr uint16_t Tmc2100VrefMvForCurrentMa(
        uint16_t current_rms_ma,
        uint16_t rsense_mohm = 100u,
        uint16_t max_vref_mv = 2500u) noexcept {
        if (current_rms_ma == 0u) {
            return 0u;
        }
        constexpr uint64_t kSqrt2Scaled = 1'414'214ull;  // sqrt(2) * 1e6
        constexpr uint64_t kDenom = 320'000ull * 1'000'000ull;
        const uint64_t num = static_cast<uint64_t>(current_rms_ma) * 2500ull *
                             static_cast<uint64_t>(rsense_mohm + 20u) * kSqrt2Scaled;
        const uint64_t vref_mv = (num + kDenom / 2ull) / kDenom;
        if (vref_mv > max_vref_mv) {
            return max_vref_mv;
        }
        return static_cast<uint16_t>(vref_mv);
    }

    // Converts desired TMC2100 RMS motor current (mA) into PCA9685 duty ticks, clamping V_AIN
    // to max_vref_mv (2500 mV max full-scale on TMC2100 AIN_IREF) so 5V PWM never overdrives VREF.
    [[nodiscard]] static constexpr uint16_t Tmc2100DutyTicksForCurrentMa(
        uint16_t current_rms_ma,
        uint16_t rsense_mohm = 100u,
        uint16_t vdd_mv = 5000u,
        uint16_t max_vref_mv = 2500u) noexcept {
        const uint16_t vref_mv = Tmc2100VrefMvForCurrentMa(current_rms_ma, rsense_mohm, max_vref_mv);
        return DutyTicksForVoltageMv(vref_mv, vdd_mv);
    }

   private:
    void DelayMs(uint32_t ms) const noexcept;

    HAL::I2C::Master& bus_;
    HAL::I2C::Master::Clock now_ms_;
    uint8_t address_;
};

}  // namespace DRIVERS::PWM

#endif  // AM335X_DRIVERS_PWM_PCA9685_HPP_
