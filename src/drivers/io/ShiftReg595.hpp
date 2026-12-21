#ifndef AM335X_DRIVERS_IO_SHIFTREG595_HPP_
#define AM335X_DRIVERS_IO_SHIFTREG595_HPP_

#include <array>
#include <cstdint>

#include "hal/SPI/SPI.hpp"

namespace DRIVERS::IO {

// Controller for the 5x SN74AHC595PW daisy chain on RepliClay v1.0 (SPI1: SCLK=P9.31,
// MOSI=P9.30, LATCH/RCLK=P9.42/SPI1_CS1).
//
// Shift-chain topology verified from RepliClay_netlist.txt:
//   SPI_MOSI -> DD12 (X / DD10) -> DD16 (Y / DD15) -> DD20 (Z / DD19) -> DD3 (E / DD1) -> DD7 (H / DD6)
// Because bytes shift downstream, SPI byte[0] lands in DD7 (H) and SPI byte[4] lands in DD12 (X).
//
// Bit mapping inside each SN74AHC595PW (MSB shifted first -> bit 7 = QH pin 7, bit 0 = QA pin 15):
//   bit 7 (QH, pin 7): CFG1 tri-state buffer OE (M74VHC1GT126, active-HIGH: 0=OPEN, 1=drive bit 6)
//   bit 6 (QG, pin 6): CFG1 value (0=GND, 1=VCC_IO)
//   bit 5 (QF, pin 5): CFG2 tri-state buffer OE (M74VHC1GT126, active-HIGH: 0=OPEN, 1=drive bit 4)
//   bit 4 (QE, pin 4): CFG2 value (0=GND, 1=VCC_IO)
//   bit 3 (QD, pin 3): CFG0 (TMC2100 pin 5: chopper frequency)
//   bit 2 (QC, pin 2): CFG4 (TMC2100 pin 18: chopper hysteresis)
//   bit 1 (QB, pin 1): CFG5 (TMC2100 pin 19: chopper blank time)
//   bit 0 (QA, pin 15): Board control bit (unique per chip):
//     DD12 (X): EN_XYZ_           (feeds DD11 -> CFG6_ENN of X, Y, Z; 0=enabled, 1=disabled)
//     DD16 (Y): SERVO_0_EN        (DD23 OE, active-HIGH; 0=Hi-Z so END_STOP_X_2 is unaffected)
//     DD20 (Z): SERVO_1_EN        (DD25 OE, active-HIGH; 0=Hi-Z so END_STOP_Y_2 is unaffected)
//     DD3  (E): EN_EH_            (feeds DD2  -> CFG6_ENN of E, H; 0=enabled, 1=disabled)
//     DD7  (H): TRISTATE_STEPPERS (DD2 & DD11 OE, active-HIGH: 1=drive EN_XYZ_/EN_EH_, 0=OPEN=standstill power-down)
class RepliClayShiftReg final {
   public:
    static constexpr size_t kChainLength = 5u;

    enum class Axis : uint8_t {
        X = 0u,  // DD12 -> DD10 (X8)
        Y = 1u,  // DD16 -> DD15 (X9)
        Z = 2u,  // DD20 -> DD19 (X10)
        E = 3u,  // DD3  -> DD1  (X6)
        H = 4u,  // DD7  -> DD6  (X7)
    };

    enum class TriState : uint8_t {
        Open = 0u,  // 1GT126 OE = 0 (Hi-Z)
        Low = 1u,   // 1GT126 OE = 1, IN = 0 (GND)
        High = 2u,  // 1GT126 OE = 1, IN = 1 (VCC_IO)
    };

    // TMC2100-LA CFG1/CFG2 microstepping & chopper presets (datasheet rev 1.13).
    enum class StepperMode : uint8_t {
        FullStepSpreadCycle,          // CFG1=GND,  CFG2=GND  -> 1x, no interp, SpreadCycle
        HalfStepSpreadCycle,          // CFG1=VCC,  CFG2=GND  -> 1/2, no interp, SpreadCycle
        HalfStepInterpSpreadCycle,    // CFG1=OPEN, CFG2=GND  -> 1/2 -> 256 interp, SpreadCycle
        QuarterStepSpreadCycle,       // CFG1=GND,  CFG2=VCC  -> 1/4, no interp, SpreadCycle
        SixteenthStepSpreadCycle,     // CFG1=VCC,  CFG2=VCC  -> 1/16, no interp, SpreadCycle
        QuarterStepInterpSpreadCycle, // CFG1=OPEN, CFG2=VCC  -> 1/4 -> 256 interp, SpreadCycle
        SixteenthStepInterpSpreadCycle, // CFG1=GND, CFG2=OPEN -> 1/16 -> 256 interp, SpreadCycle
        QuarterStepStealthChop,       // CFG1=VCC,  CFG2=OPEN -> 1/4 -> 256 interp, StealthChop
        SixteenthStepStealthChop,     // CFG1=OPEN, CFG2=OPEN -> 1/16 -> 256 interp, StealthChop
    };

    struct AxisConfig {
        bool cfg0 = false;
        TriState cfg1 = TriState::Low;   // Default: 1/16 + 256 interp SpreadCycle
        TriState cfg2 = TriState::Open;
        bool cfg4 = false;
        bool cfg5 = false;
    };

    // Bit masks inside each 595 output byte.
    struct Bit {
        static constexpr uint8_t kQ0Control = 1u << 0;
        static constexpr uint8_t kCfg5 = 1u << 1;
        static constexpr uint8_t kCfg4 = 1u << 2;
        static constexpr uint8_t kCfg0 = 1u << 3;
        static constexpr uint8_t kCfg2Val = 1u << 4;
        static constexpr uint8_t kCfg2Oe = 1u << 5;
        static constexpr uint8_t kCfg1Val = 1u << 6;
        static constexpr uint8_t kCfg1Oe = 1u << 7;
    };

    // First software frame (power-up latch contents are unknown): all 5 axes in 1/16 SpreadCycle, XYZ and EH drivers DISABLED
    // (TRISTATE_STEPPERS=1, EN_XYZ_=1, EN_EH_=1), SERVO_0/1 outputs disabled (Hi-Z).
    constexpr RepliClayShiftReg() noexcept = default;

    void SetAxisMode(Axis axis, StepperMode mode) noexcept;
    void SetAxisConfig(Axis axis, const AxisConfig& cfg) noexcept;
    [[nodiscard]] const AxisConfig& GetAxisConfig(Axis axis) const noexcept;

    // Enables or disables XYZ (DD10/DD15/DD19) or EH (DD1/DD6) motor outputs.
    // Note: when standstill_power_down is true, TRISTATE_STEPPERS=0 leaves CFG6_ENN floating,
    // which keeps all 5 TMC2100 drivers enabled with automatic standstill current reduction (12/32 hold scale).
    void SetXyzEnabled(bool enabled) noexcept { xyz_enabled_ = enabled; if (!enabled) standstill_power_down_ = false; }
    void SetEhEnabled(bool enabled) noexcept { eh_enabled_ = enabled; if (!enabled) standstill_power_down_ = false; }
    void SetAllSteppersEnabled(bool enabled) noexcept {
        xyz_enabled_ = enabled;
        eh_enabled_ = enabled;
        if (!enabled) {
            standstill_power_down_ = false;
        }
    }
    void SetStandstillPowerDown(bool enabled) noexcept { standstill_power_down_ = enabled && xyz_enabled_ && eh_enabled_; }

    // Controls DD23 (SERVO_0_EN, shared with END_STOP_X_2_IN) and DD25 (SERVO_1_EN, END_STOP_Y_2_IN).
    void SetServoEnabled(uint8_t index, bool enabled) noexcept;

    [[nodiscard]] bool IsXyzEnabled() const noexcept { return xyz_enabled_; }
    [[nodiscard]] bool IsEhEnabled() const noexcept { return eh_enabled_; }
    [[nodiscard]] bool IsStandstillPowerDown() const noexcept { return standstill_power_down_; }

    // Builds the 5-byte SPI TX frame in shift order: [0]=DD7(H), [1]=DD3(E), [2]=DD20(Z), [3]=DD16(Y), [4]=DD12(X).
    [[nodiscard]] std::array<uint8_t, kChainLength> BuildFrame() const noexcept;

    // Shifts all 5 bytes over SPI and latches RCLK (SPI1_CS1 rising edge).
    [[nodiscard]] HAL::SPI::Status Apply(HAL::SPI::Master& spi,
                                         uint32_t timeout_ms = 50u) const noexcept;

    [[nodiscard]] static constexpr uint8_t EncodeAxisByte(const AxisConfig& cfg,
                                                          bool q0_bit) noexcept {
        uint8_t b = q0_bit ? Bit::kQ0Control : 0u;
        if (cfg.cfg5) b |= Bit::kCfg5;
        if (cfg.cfg4) b |= Bit::kCfg4;
        if (cfg.cfg0) b |= Bit::kCfg0;

        if (cfg.cfg2 != TriState::Open) {
            b |= Bit::kCfg2Oe;
            if (cfg.cfg2 == TriState::High) {
                b |= Bit::kCfg2Val;
            }
        }
        if (cfg.cfg1 != TriState::Open) {
            b |= Bit::kCfg1Oe;
            if (cfg.cfg1 == TriState::High) {
                b |= Bit::kCfg1Val;
            }
        }
        return b;
    }

   private:
    std::array<AxisConfig, kChainLength> axes_{};
    bool xyz_enabled_ = false;
    bool eh_enabled_ = false;
    bool standstill_power_down_ = false;
    bool servo0_enabled_ = false;
    bool servo1_enabled_ = false;
};

}  // namespace DRIVERS::IO

#endif  // AM335X_DRIVERS_IO_SHIFTREG595_HPP_
