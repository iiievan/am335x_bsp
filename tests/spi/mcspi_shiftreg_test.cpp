// Host unit test for REGS::MCSPI, HAL::SPI::Master, and DRIVERS::IO::RepliClayShiftReg.
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "drivers/io/ShiftReg595.hpp"
#include "hal/SPI/SPI.hpp"
#include "regs/MCSPI.hpp"

namespace {

using DRIVERS::IO::RepliClayShiftReg;
using HAL::SPI::Config;
using HAL::SPI::DataLine;
using HAL::SPI::Master;
using HAL::SPI::Mode;
using HAL::SPI::Status;

uint32_t g_fake_ms = 10u;
uint32_t FakeNowMs() noexcept {
    return g_fake_ms++;
}

}  // namespace

int main() {
    // 1. Constexpr McSPI clock divider checks (48 MHz functional clock, CLKG=1 linear divider)
    static_assert(Master::ComputeClockDivider(1'000'000u).actual_hz == 1'000'000u);
    static_assert(Master::ComputeClockDivider(1'000'000u).clkd == 0x0Fu);    // div=48 -> 47 = 0x2F
    static_assert(Master::ComputeClockDivider(1'000'000u).extclk == 0x02u);
    static_assert(Master::ComputeClockDivider(48'000'000u).actual_hz == 48'000'000u);
    static_assert(Master::ComputeClockDivider(48'000'000u).clkd == 0u);
    static_assert(Master::ComputeClockDivider(48'000'000u).extclk == 0u);
    static_assert(Master::ComputeClockDivider(5'000'000u).actual_hz == 4'800'000u);  // ceil(48/5)=10

    // 2. RepliClayShiftReg bit encoding & chain ordering checks
    RepliClayShiftReg sr{};
    // Safe power-on default: all axes 1/16 SpreadCycle (CFG1=Low -> OE=1,VAL=0 => 0x80; CFG2=Open => 0x00)
    // DD7(H): TRISTATE_STEPPERS=1 -> Q0=1 -> 0x81
    // DD3(E): EN_EH_=1 (disabled) -> Q0=1 -> 0x81
    // DD20(Z): SERVO_1_EN=0       -> Q0=0 -> 0x80
    // DD16(Y): SERVO_0_EN=0       -> Q0=0 -> 0x80
    // DD12(X): EN_XYZ_=1 (disabled)-> Q0=1 -> 0x81
    auto frame = sr.BuildFrame();
    assert((frame == std::array<uint8_t, 5>{0x81u, 0x81u, 0x80u, 0x80u, 0x81u}));

    // Enable XYZ only (DD12.Q0 = 0), switch X to 1/16 StealthChop (CFG1=Open, CFG2=Open -> 0x00)
    sr.SetXyzEnabled(true);
    sr.SetAxisMode(RepliClayShiftReg::Axis::X, RepliClayShiftReg::StepperMode::SixteenthStepStealthChop);
    frame = sr.BuildFrame();
    assert(frame[0] == 0x81u);  // H: TRISTATE_STEPPERS=1
    assert(frame[1] == 0x81u);  // E: still disabled
    assert(frame[4] == 0x00u);  // X: CFG1=Open, CFG2=Open, EN_XYZ_=0 (enabled!)

    // Switch Y to 1/4 SpreadCycle (CFG1=Low=0x80, CFG2=High=0x30 -> 0xB0) and enable SERVO_0 (Q0=1 -> 0xB1)
    sr.SetAxisMode(RepliClayShiftReg::Axis::Y, RepliClayShiftReg::StepperMode::QuarterStepSpreadCycle);
    sr.SetServoEnabled(0u, true);
    frame = sr.BuildFrame();
    assert(frame[3] == 0xB1u);

    sr.SetStandstillPowerDown(true);
    assert(!sr.IsStandstillPowerDown());  // EH disabled, must not float both ENN lines
    sr.SetEhEnabled(true);
    // Enable standstill power-down (TRISTATE_STEPPERS = 0 -> DD7.Q0 = 0)
    sr.SetStandstillPowerDown(true);
    frame = sr.BuildFrame();
    assert((frame[0] & RepliClayShiftReg::Bit::kQ0Control) == 0u);

    // Disabling all steppers must clear standstill power-down so drivers truly turn OFF
    sr.SetAllSteppersEnabled(false);
    frame = sr.BuildFrame();
    assert((frame[0] & RepliClayShiftReg::Bit::kQ0Control) == 1u);  // TRISTATE_STEPPERS = 1 (drive EN pins)
    assert((frame[1] & RepliClayShiftReg::Bit::kQ0Control) == 1u);  // EN_EH_ = 1 (OFF)
    assert((frame[4] & RepliClayShiftReg::Bit::kQ0Control) == 1u);  // EN_XYZ_ = 1 (OFF)

    // 3. HAL::SPI::Master Init + Write against an in-memory McSPI register block
    REGS::MCSPI::AM335x_MCSPI_Type fake_spi{};
    const_cast<uint32_t&>(fake_spi.SYSSTATUS.reg) = REGS::MCSPI::sysstatus::kResetDone;
    const_cast<uint32_t&>(fake_spi.CH[1].STAT.reg) = REGS::MCSPI::chstat::kTxs | REGS::MCSPI::chstat::kEot |
                              REGS::MCSPI::chstat::kRxs;

    Master spi(reinterpret_cast<uintptr_t>(&fake_spi), FakeNowMs);
    Config cfg{};
    cfg.channel = 1u;
    cfg.clock_hz = 1'000'000u;
    cfg.mode = Mode::Mode0;
    cfg.mosi_line = DataLine::D1;
    cfg.cs_active_low = true;
    cfg.enable_module_clock = false;  // No real PRCM MMIO on host

    assert(spi.Init(cfg) == Status::Ok);
    assert(spi.IsInitialized());
    assert(spi.ActualClockHz() == 1'000'000u);
    assert(fake_spi.MODULCTRL.b.SINGLE == 1u);
    assert(fake_spi.MODULCTRL.b.MS == 0u);
    assert(fake_spi.MODULCTRL.b.PIN34 == 0u);
    assert(fake_spi.CH[1].CONF.b.CLKG == 1u);
    assert(fake_spi.CH[1].CONF.b.CLKD == 0x0Fu);
    assert(fake_spi.CH[1].CTRL.b.EXTCLK == 0x02u);
    assert(fake_spi.CH[1].CONF.b.EPOL == 1u);
    assert(fake_spi.CH[1].CONF.b.DPE1 == 0u);
    assert(fake_spi.CH[1].CONF.b.DPE0 == 1u);

    // Apply 5-byte shift-register frame; verify FORCE is de-asserted and channel disabled afterward.
    assert(sr.Apply(spi) == Status::Ok);
    assert(fake_spi.CH[1].CONF.b.FORCE == 0u);
    assert(fake_spi.CH[1].CTRL.b.EN == 0u);
    assert(fake_spi.CH[1].TX.reg == frame[4]);  // Final byte clocked out is DD12 (X)

    const_cast<uint32_t&>(fake_spi.CH[1].STAT.reg) = REGS::MCSPI::chstat::kTxs;
    assert(sr.Apply(spi, 2) == Status::Timeout);
    assert(!fake_spi.CH[1].CONF.b.FORCE && !fake_spi.CH[1].CTRL.b.EN);
    cfg.clock_hz = 100u;
    assert(spi.Init(cfg) == Status::InvalidArgument);
    std::printf("mcspi_shiftreg_test: ALL PASSED (SPI1 @ %lu Hz, frame=%02X %02X %02X %02X %02X)\n",
                static_cast<unsigned long>(spi.ActualClockHz()),
                frame[0], frame[1], frame[2], frame[3], frame[4]);
    return 0;
}
