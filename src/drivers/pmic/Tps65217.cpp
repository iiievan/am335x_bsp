#include "drivers/pmic/Tps65217.hpp"

namespace DRIVERS::PMIC {
namespace {

constexpr uint8_t kPpathIusbMask = 0x03u;
constexpr uint8_t kChgConfig1EnableBit = 0x01u;
constexpr uint8_t kDefDcdcVoltageMask = 0x3Fu;
constexpr uint8_t kDefSlewGoBit = 0x80u;

}  // namespace

HAL::I2C::Status Tps65217::ReadReg(Reg reg, uint8_t& value, uint32_t timeout_ms) noexcept {
    const uint8_t addr = static_cast<uint8_t>(reg);
    const auto res = bus_.transfer(kI2cAddress, &addr, 1u, &value, 1u, now_ms_, timeout_ms);
    return res.status;
}

HAL::I2C::Status Tps65217::WriteReg(Reg reg, uint8_t value, uint32_t timeout_ms) noexcept {
    const uint8_t payload[2] = {static_cast<uint8_t>(reg), value};
    const auto res =
        bus_.transfer(kI2cAddress, payload, sizeof(payload), nullptr, 0u, now_ms_, timeout_ms);
    return res.status;
}

HAL::I2C::Status Tps65217::WriteProtectedLevel2(Reg reg,
                                                uint8_t value,
                                                uint32_t timeout_ms) noexcept {
    const uint8_t key = static_cast<uint8_t>(static_cast<uint8_t>(reg) ^ kPasswordXor);
    for (unsigned pass = 0; pass < 2u; ++pass) {
        auto st = WriteReg(Reg::kPassword, key, timeout_ms);
        if (st != HAL::I2C::Status::Ok) {
            return st;
        }
        st = WriteReg(reg, value, timeout_ms);
        if (st != HAL::I2C::Status::Ok) {
            return st;
        }
    }
    return HAL::I2C::Status::Ok;
}

Tps65217::Report Tps65217::ConfigureBeagleBoneBlack(const Config& cfg) noexcept {
    Report rep{};
    const uint32_t to = cfg.i2c_timeout_ms;

    auto fail = [&rep](HAL::I2C::Status st) noexcept -> Report {
        rep.ok = false;
        rep.i2c_status = st;
        return rep;
    };

    auto st = ReadReg(Reg::kChipId, rep.chip_id, to);
    if (st != HAL::I2C::Status::Ok) return fail(st);

    st = ReadReg(Reg::kStatus, rep.status, to);
    if (st != HAL::I2C::Status::Ok) return fail(st);

    st = ReadReg(Reg::kPpath, rep.ppath_before, to);
    if (st != HAL::I2C::Status::Ok) return fail(st);

    st = ReadReg(Reg::kChgConfig1, rep.chg1_before, to);
    if (st != HAL::I2C::Status::Ok) return fail(st);

    st = ReadReg(Reg::kDefDcdc2, rep.dcdc2_before, to);
    if (st != HAL::I2C::Status::Ok) return fail(st);

    uint8_t slew = 0;
    st = ReadReg(Reg::kDefSlew, slew, to);
    if (st != HAL::I2C::Status::Ok) return fail(st);

    // 1. Disable Li-Ion battery charger (CHG_EN = 0) to eliminate unnecessary draw / noise.
    if (cfg.disable_charger) {
        const uint8_t new_chg1 = static_cast<uint8_t>(rep.chg1_before & ~kChgConfig1EnableBit);
        if (new_chg1 != rep.chg1_before) {
            st = WriteReg(Reg::kChgConfig1, new_chg1, to);
            if (st != HAL::I2C::Status::Ok) return fail(st);
        }
    }

    // 2. Raise USB input current limit (IUSB[1:0] = 0x03 -> 1800 mA) while preserving AC/USB_EN.
    const uint8_t new_ppath = static_cast<uint8_t>(
        (rep.ppath_before & ~kPpathIusbMask) | (static_cast<uint8_t>(cfg.usb_limit) & kPpathIusbMask));
    if (new_ppath != rep.ppath_before) {
        st = WriteReg(Reg::kPpath, new_ppath, to);
        if (st != HAL::I2C::Status::Ok) return fail(st);
    }

    // 3. Program DCDC2 (VDD_MPU on BeagleBone Black) to target OPP voltage and trigger slew.
    const uint8_t new_dcdc2 = static_cast<uint8_t>(
        (rep.dcdc2_before & ~kDefDcdcVoltageMask) | (cfg.vdd_mpu_code & kDefDcdcVoltageMask));
    if (new_dcdc2 != rep.dcdc2_before) {
        st = WriteProtectedLevel2(Reg::kDefDcdc2, new_dcdc2, to);
        if (st != HAL::I2C::Status::Ok) return fail(st);

        const uint8_t slew_go = static_cast<uint8_t>(slew | kDefSlewGoBit);
        st = WriteProtectedLevel2(Reg::kDefSlew, slew_go, to);
        if (st != HAL::I2C::Status::Ok) return fail(st);

        // Wait until the hardware clears DEFSLEW.GO (voltage ramp complete).
        const uint32_t start_ms = now_ms_ != nullptr ? now_ms_() : 0u;
        bool done = false;
        while (true) {
            uint8_t cur_slew = 0;
            st = ReadReg(Reg::kDefSlew, cur_slew, to);
            if (st != HAL::I2C::Status::Ok) return fail(st);
            if ((cur_slew & kDefSlewGoBit) == 0u) {
                done = true;
                break;
            }
            if (now_ms_ != nullptr && (now_ms_() - start_ms) >= cfg.slew_timeout_ms) {
                break;
            }
        }
        rep.slew_timed_out = !done;
    }

    // 4. Read back latched hardware state for telemetry.
    st = ReadReg(Reg::kPpath, rep.ppath_after, to);
    if (st != HAL::I2C::Status::Ok) return fail(st);

    st = ReadReg(Reg::kChgConfig1, rep.chg1_after, to);
    if (st != HAL::I2C::Status::Ok) return fail(st);

    st = ReadReg(Reg::kDefDcdc2, rep.dcdc2_after, to);
    if (st != HAL::I2C::Status::Ok) return fail(st);

    st = ReadReg(Reg::kPgood, rep.pgood_after, to);
    if (st != HAL::I2C::Status::Ok) return fail(st);

    rep.ok = !rep.slew_timed_out &&
             ((rep.dcdc2_after & kDefDcdcVoltageMask) == (cfg.vdd_mpu_code & kDefDcdcVoltageMask));
    rep.i2c_status = HAL::I2C::Status::Ok;
    return rep;
}

}  // namespace DRIVERS::PMIC
