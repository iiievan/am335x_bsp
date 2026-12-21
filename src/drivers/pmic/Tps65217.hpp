#ifndef AM335X_DRIVERS_PMIC_TPS65217_HPP_
#define AM335X_DRIVERS_PMIC_TPS65217_HPP_

#include <cstdint>

#include "hal/I2C/I2C.hpp"

namespace DRIVERS::PMIC {

// TI TPS65217C PMIC driver over HAL::I2C::Master (BeagleBone Black I2C0 @ 0x24).
// Implements unprotected register access and Level-2 password-protected writes
// (SLVSB64I: PASSWORD = reg ^ 0x7D, repeated twice) for DCDC2 (VDD_MPU) & DEFSLEW.
class Tps65217 final {
   public:
    static constexpr uint8_t kI2cAddress = 0x24u;
    static constexpr uint8_t kPasswordXor = 0x7Du;
    static constexpr uint8_t kChipIdMask = 0xF0u;
    static constexpr uint8_t kChipIdRevC = 0xE0u;

    enum class Reg : uint8_t {
        kChipId = 0x00u,
        kPpath = 0x01u,
        kInt = 0x02u,
        kChgConfig0 = 0x03u,
        kChgConfig1 = 0x04u,
        kStatus = 0x0Au,
        kPassword = 0x0Bu,
        kPgood = 0x0Cu,
        kDefDcdc1 = 0x0Eu,
        kDefDcdc2 = 0x0Fu,
        kDefDcdc3 = 0x10u,
        kDefSlew = 0x11u,
    };

    enum class UsbCurrentLimit : uint8_t {
        k100mA = 0x00u,
        k500mA = 0x01u,
        k1300mA = 0x02u,
        k1800mA = 0x03u,
    };

    // TPS65217C DEFDCDC2[5:0] DAC codes (25 mV steps from 900 mV up to 1500 mV):
    //   0x08 = 1100 mV (reset default)
    //   0x0F = 1275 mV (OPP120 / 800 MHz)
    //   0x11 = 1325 mV (OPP_NITRO / 1000 MHz)
    static constexpr uint8_t kVddMpu1100mV = 0x08u;
    static constexpr uint8_t kVddMpu1275mV = 0x0Fu;
    static constexpr uint8_t kVddMpu1325mV = 0x11u;

    struct Config {
        uint8_t vdd_mpu_code = kVddMpu1325mV;
        UsbCurrentLimit usb_limit = UsbCurrentLimit::k1800mA;
        bool disable_charger = true;
        uint32_t i2c_timeout_ms = 50u;
        uint32_t slew_timeout_ms = 25u;
    };

    struct Report {
        bool ok = false;
        HAL::I2C::Status i2c_status = HAL::I2C::Status::Ok;
        uint8_t chip_id = 0;
        uint8_t status = 0;
        uint8_t ppath_before = 0;
        uint8_t ppath_after = 0;
        uint8_t chg1_before = 0;
        uint8_t chg1_after = 0;
        uint8_t dcdc2_before = 0;
        uint8_t dcdc2_after = 0;
        uint8_t pgood_after = 0;
        bool slew_timed_out = false;
    };

    Tps65217(HAL::I2C::Master& bus, HAL::I2C::Master::Clock now_ms) noexcept
        : bus_(bus), now_ms_(now_ms) {}

    [[nodiscard]] HAL::I2C::Status ReadReg(Reg reg,
                                           uint8_t& value,
                                           uint32_t timeout_ms = 50u) noexcept;
    [[nodiscard]] HAL::I2C::Status WriteReg(Reg reg,
                                            uint8_t value,
                                            uint32_t timeout_ms = 50u) noexcept;
    [[nodiscard]] HAL::I2C::Status WriteProtectedLevel2(Reg reg,
                                                        uint8_t value,
                                                        uint32_t timeout_ms = 50u) noexcept;

    [[nodiscard]] Report ConfigureBeagleBoneBlack(const Config& cfg) noexcept;
    [[nodiscard]] Report ConfigureBeagleBoneBlack() noexcept {
        return ConfigureBeagleBoneBlack(Config{});
    }

    [[nodiscard]] static constexpr uint16_t DecodeDcdcMv(uint8_t code) noexcept {
        const uint8_t c = code & 0x3Fu;
        if (c <= 0x18u) {
            return static_cast<uint16_t>(900u + static_cast<uint16_t>(c) * 25u);
        }
        if (c <= 0x30u) {
            return static_cast<uint16_t>(1500u + static_cast<uint16_t>(c - 0x18u) * 50u);
        }
        return static_cast<uint16_t>(2700u + static_cast<uint16_t>(c - 0x30u) * 100u);
    }

    [[nodiscard]] static constexpr uint16_t UsbLimitMa(UsbCurrentLimit limit) noexcept {
        switch (limit) {
            case UsbCurrentLimit::k100mA: return 100u;
            case UsbCurrentLimit::k500mA: return 500u;
            case UsbCurrentLimit::k1300mA: return 1300u;
            case UsbCurrentLimit::k1800mA: return 1800u;
        }
        return 0u;
    }

   private:
    HAL::I2C::Master& bus_;
    HAL::I2C::Master::Clock now_ms_;
};

}  // namespace DRIVERS::PMIC

#endif  // AM335X_DRIVERS_PMIC_TPS65217_HPP_
