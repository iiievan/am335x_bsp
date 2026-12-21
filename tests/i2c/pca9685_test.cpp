#include "../../examples/i2c_eeprom/src/PwmStair.hpp"
// Host unit test for DRIVERS::PWM::Pca9685 using an in-memory PCA9685 register model.
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "drivers/pwm/Pca9685.hpp"
#include "hal/boards/repliclay_v1.hpp"

namespace {

using DRIVERS::PWM::Pca9685;
using HAL::I2C::Result;
using HAL::I2C::Status;
namespace RC = HAL::BOARD::REPLICLAY::Pwm;

struct FakePca9685 {
    uint8_t address = Pca9685::kRepliClayAddress;
    std::array<uint8_t, 256> regs{};
    uint32_t sw_reset_count = 0;
    uint32_t prescale_ignored_while_awake = 0;
    uint32_t tx_count = 0;
    uint32_t rx_count = 0;
    bool inject_nack = false;

    void Reset() {
        regs.fill(0);
        regs[0x00] = Pca9685::Mode1::kSleep | Pca9685::Mode1::kAllCall;  // Power-up default: 0x11
        regs[0x01] = Pca9685::Mode2::kOutDrvTotemPole;                   // Power-up default: 0x04
        regs[0x05] = static_cast<uint8_t>(Pca9685::kAllCallAddress << 1);
        regs[0xFE] = 0x1E;  // Default 200 Hz
        for (uint8_t ch = 0; ch < Pca9685::kChannelCount; ++ch) {
            regs[0x06 + ch * 4 + 3] = 0x10;  // Power-up default: Full-OFF
        }
    }

    Result HandleTransfer(uint8_t addr,
                          const uint8_t* tx,
                          size_t tx_len,
                          uint8_t* rx,
                          size_t rx_len) {
        if (inject_nack) {
            return Result{Status::Nack, 0, 0, 0, 0};
        }

        if (addr == Pca9685::kGeneralCallAddress && tx_len == 1 &&
            tx[0] == Pca9685::kSoftwareResetCmd) {
            ++sw_reset_count;
            Reset();
            return Result{Status::Ok, 0, 1, 0, 0};
        }

        const bool all_call_ok =
            ((regs[0x00] & Pca9685::Mode1::kAllCall) != 0) && (addr == Pca9685::kAllCallAddress);
        if (addr != address && !all_call_ok) {
            return Result{Status::Nack, 0, 0, 0, 0};
        }

        if (tx_len == 0) {
            return Result{Status::InvalidArgument, 0, 0, 0, 0};
        }

        const uint8_t start_reg = tx[0];
        const bool auto_inc = (regs[0x00] & Pca9685::Mode1::kAutoInc) != 0;

        if (tx_len > 1) {
            ++tx_count;
            // Handle ALL_LED broadcast write (0xFA..0xFD)
            if (start_reg == 0xFA && tx_len == 5 && auto_inc) {
                for (uint8_t ch = 0; ch < Pca9685::kChannelCount; ++ch) {
                    regs[0x06 + ch * 4 + 0] = tx[1];
                    regs[0x06 + ch * 4 + 1] = tx[2];
                    regs[0x06 + ch * 4 + 2] = tx[3];
                    regs[0x06 + ch * 4 + 3] = tx[4];
                }
            } else {
                for (size_t i = 1; i < tx_len; ++i) {
                    const uint8_t reg =
                        auto_inc ? static_cast<uint8_t>(start_reg + (i - 1)) : start_reg;
                    const uint8_t val = tx[i];
                    if (reg == 0xFE) {
                        // Datasheet: writes to PRE_SCALE are blocked unless SLEEP=1.
                        if ((regs[0x00] & Pca9685::Mode1::kSleep) != 0) {
                            regs[reg] = val < Pca9685::kMinPrescale ? Pca9685::kMinPrescale : val;
                        } else {
                            ++prescale_ignored_while_awake;
                        }
                    } else if (reg == 0x00) {
                        const bool was_asleep = (regs[0x00] & Pca9685::Mode1::kSleep) != 0;
                        const bool now_asleep = (val & Pca9685::Mode1::kSleep) != 0;
                        uint8_t next = static_cast<uint8_t>(val & ~Pca9685::Mode1::kRestart);
                        if (was_asleep && !now_asleep) {
                            // Simulate hardware flagging RESTART after waking up.
                            next |= Pca9685::Mode1::kRestart;
                        } else if ((val & Pca9685::Mode1::kRestart) != 0 && !now_asleep) {
                            // Writing 1 to RESTART clears it.
                            next &= static_cast<uint8_t>(~Pca9685::Mode1::kRestart);
                        }
                        regs[0x00] = next;
                    } else {
                        regs[reg] = val;
                    }
                }
            }
        }

        if (rx_len > 0 && rx != nullptr) {
            ++rx_count;
            for (size_t i = 0; i < rx_len; ++i) {
                const uint8_t reg = auto_inc ? static_cast<uint8_t>(start_reg + i) : start_reg;
                rx[i] = regs[reg];
            }
        }

        return Result{Status::Ok, 0, static_cast<uint16_t>(tx_len), static_cast<uint16_t>(rx_len),
                      0};
    }
};

FakePca9685 g_chip{};
uint32_t g_fake_ms = 100;

uint32_t FakeNowMs() noexcept {
    return g_fake_ms++;
}

}  // namespace

namespace HAL::I2C {

Master::Master(uintptr_t base) noexcept : m_regs(reinterpret_cast<REGS::I2C::AM335x_I2C_Type*>(base)), m_instance(2) {}
Master::~Master() noexcept = default;

Result Master::transfer(uint8_t address,
                        const uint8_t* tx,
                        size_t tx_len,
                        uint8_t* rx,
                        size_t rx_len,
                        Clock,
                        uint32_t, AddressPolicy policy) noexcept {
    if (!AllowsAddress(address, policy)) return {Status::InvalidArgument};
    return g_chip.HandleTransfer(address, tx, tx_len, rx, rx_len);
}

}  // namespace HAL::I2C

int main() {
    static_assert(RC::BenchStep(100,150) && RC::BenchStep(300,250));
    static_assert(!RC::BenchStep(100,300) && !RC::BenchStep(300,350) && !RC::BenchStep(100,50));
    using Bus = HAL::I2C::Master;
    static_assert(!Bus::AllowsAddress(0x7F, Bus::AddressPolicy::Standard));
    static_assert(!Bus::AllowsAddress(0, Bus::AddressPolicy::Standard));
    static_assert(Bus::AllowsAddress(0x7F, Bus::AddressPolicy::Device7F));
    // 1. Constexpr math checks
    static_assert(Pca9685::ComputePrescale(200u) == 30u, "200 Hz -> prescale 0x1E");
    static_assert(Pca9685::ComputePrescale(50u) == 121u, "50 Hz -> prescale 121");
    static_assert(Pca9685::ComputePrescale(1526u) == 3u, "1526 Hz -> min prescale 3");
    static_assert(Pca9685::ComputePrescale(5000u) == 3u, "clamped to min prescale 3");
    static_assert(Pca9685::ComputePrescale(1u) == 255u, "clamped to max prescale 255");
    static_assert(Pca9685::ActualFrequencyHz(3u) == 1526u, "prescale 3 -> 1526 Hz");
    static_assert(Pca9685::DutyTicksFromPermille(0u) == 0u);
    static_assert(Pca9685::DutyTicksFromPermille(500u) == 2048u);
    static_assert(Pca9685::DutyTicksFromPermille(1000u) == 4096u);
    static_assert(Pca9685::DutyTicksFromPermille(1500u) == 4096u);

    // TMC2100 with R_SENSE = 0.10 Ohm, Vdd = 5.0 V:
    // 500 mA RMS -> VREF ~= 663 mV -> ticks ~= 543 / 4096
    static_assert(Pca9685::Tmc2100VrefMvForCurrentMa(500u, RC::kTmcRsenseMohm) == 663u);
    static_assert(Pca9685::Tmc2100DutyTicksForCurrentMa(500u, RC::kTmcRsenseMohm, 5000u) == 543u);
    // 1200 mA RMS -> VREF ~= 1591 mV -> ticks ~= 1303 / 4096
    static_assert(Pca9685::Tmc2100VrefMvForCurrentMa(1200u, RC::kTmcRsenseMohm) == 1591u);
    // Safety clamp: excessive current must never exceed 2500 mV (2048 ticks @ 5V)
    static_assert(Pca9685::Tmc2100VrefMvForCurrentMa(3000u, RC::kTmcRsenseMohm) == 2500u);
    static_assert(Pca9685::Tmc2100DutyTicksForCurrentMa(3000u, RC::kTmcRsenseMohm, 5000u) == 2048u);

    // 2. SoftwareReset + Init sequence on RepliClay v1.0 address (0x7F)
    g_chip.Reset();
    HAL::I2C::Master bus(0);
    Pca9685 pwm(bus, FakeNowMs, RC::kI2cAddress);

    assert(Pca9685::SoftwareReset(bus, FakeNowMs) == Status::Ok);
    assert(g_chip.sw_reset_count == 1u);

    Pca9685::Config cfg{};
    cfg.pwm_freq_hz = RC::kDefaultFreqHz;
    const auto rep = pwm.Init(cfg);
    assert(rep.ok);
    assert(rep.i2c_status == Status::Ok);
    assert(rep.prescale_requested == 3u);
    assert(rep.prescale_readback == 3u);
    assert(rep.actual_freq_hz == 1526u);
    assert((rep.mode1_after & Pca9685::Mode1::kSleep) == 0u);
    assert((rep.mode1_after & Pca9685::Mode1::kAutoInc) != 0u);
    assert((rep.mode1_after & Pca9685::Mode1::kRestart) == 0u);
    assert(rep.mode2_after == Pca9685::Mode2::kOutDrvTotemPole);
    assert(g_chip.prescale_ignored_while_awake == 0u);

    // 3. Channel duty ticks, Full-ON, Full-OFF, and readback
    const uint16_t iref_x_ticks =
        Pca9685::Tmc2100DutyTicksForCurrentMa(RC::kTmcSafeBenchCurrentMa, RC::kTmcRsenseMohm, RC::kPcaVddMv);
    assert(pwm.SetChannelDutyTicks(RC::Ch(RC::Channel::kIrefX), iref_x_ticks) == Status::Ok);
    uint16_t on_t = 0, off_t = 0;
    assert(pwm.GetChannelRaw(RC::Ch(RC::Channel::kIrefX), on_t, off_t) == Status::Ok);
    assert(on_t == 0u && off_t == (RC::kPcaVddMv == 5000 ? 109u : 165u));

    assert(pwm.SetChannelDutyPermille(RC::Ch(RC::Channel::kFan0), 1000u) == Status::Ok);
    assert(pwm.GetChannelRaw(RC::Ch(RC::Channel::kFan0), on_t, off_t) == Status::Ok);
    assert(on_t == Pca9685::kFullBit && off_t == 0u);

    assert(pwm.SetChannelDutyPermille(RC::Ch(RC::Channel::kFan0), 0u) == Status::Ok);
    assert(pwm.GetChannelRaw(RC::Ch(RC::Channel::kFan0), on_t, off_t) == Status::Ok);
    assert(on_t == 0u && off_t == Pca9685::kFullBit);

    // Invalid channel guard
    assert(pwm.SetChannelDutyTicks(16u, 100u) == Status::InvalidArgument);
    assert(pwm.GetChannelRaw(16u, on_t, off_t) == Status::InvalidArgument);

    // 4. Dynamic frequency update (must sleep before writing PRE_SCALE)
    assert(pwm.SetFrequency(200u) == Status::Ok);
    assert(g_chip.prescale_ignored_while_awake == 0u);
    uint8_t pre = 0;
    assert(pwm.ReadReg(Pca9685::Reg::kPreScale, pre) == Status::Ok);
    assert(pre == 30u);

    // DD27 pin walk. Independent pin/LED and voltage expectations.
    Pca9685::Config bench{};
    bench.enable_all_call = false;
    assert(pwm.Init(bench).ok);
    uint8_t channel = 0;
    assert(DD27::program(pwm, channel) == Status::Ok);
    assert(DD27::verify(pwm, channel) == Status::Ok);
    constexpr unsigned pins[] = {9,10,11,13,15,16,17,18,19,20,21,22};
    unsigned index = 0;
    for (unsigned led = 0; led < 16; ++led) {
        assert(pwm.GetChannelRaw(led,on_t,off_t) == Status::Ok && on_t == 0);
        if (led < 3 || led == 6) {
            assert(off_t == 4096);
            continue;
        }
        const auto o = DD27::outputs[index];
        assert(o.pin == pins[index] && o.led == led);
        const unsigned mv = 500 + index * 100;
        assert(off_t == (mv * 4096u + 1650u) / 3300u);
        std::printf("pin %u LED%u %s %u mV %u ticks\n",unsigned(o.pin),led,o.net,mv,unsigned(off_t));
        ++index;
    }
    assert(index == 12);
    g_chip.regs[0x06 + 6*4 + 3] = 0;
    assert(DD27::verify(pwm, channel) == Status::AccessError && channel == 6);
    // 5. NACK propagation
    g_chip.inject_nack = true;
    assert(DD27::verify(pwm,channel) == Status::Nack);
    assert(DD27::program(pwm,channel) == Status::Nack);
    assert(pwm.SetAllOff() == Status::Nack);
    g_chip.inject_nack = false;

    std::printf("pca9685_test: ALL PASSED (IREF 100mA -> %u ticks @ %lu Hz)\n",
                static_cast<unsigned>(iref_x_ticks),
                static_cast<unsigned long>(rep.actual_freq_hz));
    return 0;
}
