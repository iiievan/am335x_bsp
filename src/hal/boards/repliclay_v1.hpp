#ifndef AM335X_HAL_BOARDS_REPLICLAY_V1_HPP_
#define AM335X_HAL_BOARDS_REPLICLAY_V1_HPP_

#include <cstdint>

namespace HAL::BOARD::REPLICLAY {

// Hardware map for RepliClay v1.0 cape (verified against repliclay(2).NET).
// PCA9685PW (DD27) on I2C2 (P9.19 = SCL, P9.20 = SDA), ~OE = P9.41 (active-low, 4.7k pull-up to 3.3V).
namespace Pwm {

// DD27-1..5 (A0..A4) and DD27-24 (A5) are tied to +3.3V -> 7-bit address 0x7F.
// Default PCA9685 LED All Call address 0x70 is also active on power-up.
inline constexpr uint8_t kI2cAddress = 0x7Fu;
inline constexpr uint8_t kAllCallAddress = 0x70u;
inline constexpr uint8_t kEepromAddress = 0x54u;  // CAT24C256 (DD26): A0=GND, A1=GND, A2=+3.3V

// Recommended PWM frequency for RC-filtered TMC2100 VREF (10k+4.7uF -> 10k+4.7uF).
inline constexpr uint32_t kDefaultFreqHz = 1526u;

// Electrical parameters of the TMC2100-LA VREF & sense stage on RepliClay v1.0.
inline constexpr uint16_t kPcaVddMv = 3300u;  // modified DD27, pin 28
inline constexpr uint16_t kTmcRsenseMohm = 100u;       // R3/R4, R9/R10, R15/R16, R21/R22, R27/R28 = 0.1 Ohm
inline constexpr uint16_t kTmcMaxVrefMv = 2500u;       // TMC2100 AIN_IREF full-scale limit
inline constexpr uint16_t kTmcSafeBenchCurrentMa = 100u;  // Initial setpoint only. Verify VREF and phase current before use.
inline constexpr uint16_t kTmcMaxContinuousMa = 300u;    // X8 bench setpoint cap only

// Only allow a single manual 50 mA increment or decrement while holding.
constexpr bool BenchStep(unsigned previous, long target) noexcept {
    return target >= kTmcSafeBenchCurrentMa && target <= kTmcMaxContinuousMa &&
           (target == long(previous) + 50L || target == long(previous) - 50L);
}
// PCA9685PW (28-TSSOP) channel numbers verified pin-by-pin from repliclay(2).NET:
//   Pin 9  = LED3  -> HEATER_H   (VT3)
//   Pin 10 = LED4  -> HEATER_HBP (VT5)
//   Pin 11 = LED5  -> HEATER_E   (VT6)
//   Pin 13 = LED7  -> FAN0       (VT1)
//   Pin 15 = LED8  -> FAN1       (VT2)
//   Pin 16 = LED9  -> FAN2       (VT4)
//   Pin 17 = LED10 -> FAN3       (VT7)
//   Pin 18 = LED11 -> IREF_X_RAW (DD10 / X8)
//   Pin 19 = LED12 -> IREF_Y_RAW (DD15 / X9)
//   Pin 20 = LED13 -> IREF_Z_RAW (DD19 / X10)
//   Pin 21 = LED14 -> IREF_E_RAW (DD1  / X6)
//   Pin 22 = LED15 -> IREF_H_RAW (DD6  / X7)
enum class Channel : uint8_t {
    kHeaterH = 3u,
    kHeaterHbp = 4u,
    kHeaterE = 5u,
    kFan0 = 7u,
    kFan1 = 8u,
    kFan2 = 9u,
    kFan3 = 10u,
    kIrefX = 11u,
    kIrefY = 12u,
    kIrefZ = 13u,
    kIrefE = 14u,
    kIrefH = 15u,
};

[[nodiscard]] constexpr uint8_t Ch(Channel ch) noexcept {
    return static_cast<uint8_t>(ch);
}

}  // namespace Pwm


namespace Spi {

// RepliClay v1.0 5x SN74AHC595PW shift-register chain on McSPI1:
//   SCLK = P9.31 (mcasp0_aclkx, Mode 3)
//   MOSI = P9.30 (mcasp0_axr0,  Mode 3, SPI1_D1)
//   CS1  = P9.42 (ecap0_in_pwm0_out, Mode 2, SPI1_CS1 -> RCLK latch on rising edge)
inline constexpr uint8_t kChannel = 1u;
inline constexpr uint32_t kDefaultClockHz = 1'000'000u;

}  // namespace Spi

}  // namespace HAL::BOARD::REPLICLAY

#endif  // AM335X_HAL_BOARDS_REPLICLAY_V1_HPP_
