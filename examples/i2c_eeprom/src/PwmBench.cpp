#include "PwmStair.hpp"
#include "drivers/io/ShiftReg595.hpp"
#include "hal/pins/am3359_pins.hpp"
#include "log/log.h"

namespace DD27 {
namespace {
constexpr char tag[] = "DD27";
volatile HAL::PINS::XDMA_EVENT_INTR1 oe{REGS::GPIO::AM335x_GPIO_0};
volatile HAL::PINS::MCASP0_AXR1 p941b{REGS::GPIO::AM335x_GPIO_3};
volatile HAL::PINS::MCASP0_ACLKR p942b{REGS::GPIO::AM335x_GPIO_3};
enum class State { Blocked, Pending, Active };
State state = State::Blocked;
}

void block() noexcept {
    oe.set();
    state = State::Blocked;
    LOG_E(tag, "PWM BLOCKED, OE high. Check wiring and restart.");
}

void prepare(HAL::I2C::Master::Clock clock) noexcept {
    p941b.configure_as_gpio_input(HAL::PINS::e_MCASP0_AXR1::gpio3_20);
    oe.gpio_module_init();
    oe.set();
    oe.configure_as_gpio_output(HAL::PINS::e_XDMA_EVENT_INTR1::gpio0_20);
    oe.set();
    LOG_W(tag, "BENCH ONLY! Disconnect all loads. Heater, fan and IREF PWM test.");
    p942b.configure_as_gpio_input(HAL::PINS::e_MCASP0_ACLKR::gpio3_18);
    REGS::CONTROL_MODULE::AM335x_CONTROL_MODULE->SPI1_repliclay_pin_mux_setup();
    HAL::SPI::Master spi(REGS::MCSPI::AM335x_MCSPI1_BASE, clock);
    HAL::SPI::Config cfg{};
    cfg.channel = RC::Spi::kChannel;
    DRIVERS::IO::RepliClayShiftReg sr;
    sr.SetAllSteppersEnabled(false);
    auto st = spi.Init(cfg);
    if (st == HAL::SPI::Status::Ok) st = sr.Apply(spi);
    if (st != HAL::SPI::Status::Ok) {
        LOG_E(tag, "SPI OFF frame failed: %s", HAL::SPI::status_name(st));
        return block();
    }
    state = State::Pending;
}

void check(HAL::I2C::Master& bus, HAL::I2C::Master::Clock clock) noexcept {
    if (state == State::Blocked) return;
    Chip chip(bus, clock, RC::Pwm::kI2cAddress);
    auto fail = [&](const char* stage, Status st, unsigned channel = 255u) {
        block();
        LOG_E(tag, "I2C2 @0x7F %s: %s (LED=%u, 255=global)", stage,
              HAL::I2C::status_name(st), channel);
    };
    uint8_t mode{}, channel{};
    auto st = chip.ReadReg(Chip::Reg::kMode1, mode);
    if (st != Status::Ok) return fail("MODE1 read", st);
    if (state == State::Pending) {
        LOG_I(tag, "I2C2 @0x7F ACK MODE1 before=0x%02X", unsigned(mode));
        Chip::Config cfg{};
        cfg.enable_all_call = false;
        cfg.pwm_freq_hz = RC::Pwm::kDefaultFreqHz;
        const auto report = chip.Init(cfg);
        if (!report.ok) return fail("init/readback", report.i2c_status == Status::Ok ?
                                       Status::AccessError : report.i2c_status);
        st = program(chip, channel);
        if (st != Status::Ok) return fail("write", st, channel);
    }
    for (auto reg : {Chip::Reg::kMode1, Chip::Reg::kMode2, Chip::Reg::kPreScale}) {
        uint8_t value{};
        st = chip.ReadReg(reg, value);
        if (st != Status::Ok) return fail("control read", st);
        if ((reg == Chip::Reg::kMode1 && (value & 0x7Fu) != 0x20u) ||
            (reg == Chip::Reg::kMode2 && (value & 0x1Fu) != 4u) ||
            (reg == Chip::Reg::kPreScale && value != 3u))
            return fail("control mismatch", Status::AccessError);
    }
    st = verify(chip, channel);
    if (st != Status::Ok) return fail("LED readback", st, channel);
    if (state == State::Pending) {
        oe.clear();
        state = State::Active;
        for (auto o : outputs)
            LOG_I(tag, "pin %u LED%u %s  %u/4096  DC target %u mV",
                  unsigned(o.pin), unsigned(o.led), o.net, unsigned(ticks(o.led)),
                  unsigned(millivolts(o.led)));
    }
    LOG_I(tag, "I2C2 @0x7F register PASS, PWM ACTIVE 1526 Hz nominal, OE low");
}
}  // namespace DD27
