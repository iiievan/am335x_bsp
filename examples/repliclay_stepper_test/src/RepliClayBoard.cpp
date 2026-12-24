#include "RepliClayBoard.hpp"
#ifdef REPLICLAY_IREF_CAL
#include "../iref_cal/CalPoints.hpp"
#endif

#include "hal/USB/UsbTypes.hpp"
#include "hal/boards/beaglebone_black.hpp"
#include "hal/pins/am3359_pins.hpp"
#include "regs/CONTROL_MODULE.hpp"

namespace REPLICLAY_BENCH {
namespace {

namespace RC = HAL::BOARD::REPLICLAY;

uint32_t BoardNowMs() noexcept {
    return HAL::USB::NowMs();
}

// RepliClay v1.0 GPIO instances verified against repliclay(2).NET and BBB Rev C SRM:
// STEP pins
volatile HAL::PINS::GPMC_AD11 g_step_x{REGS::GPIO::AM335x_GPIO_0};  // P8.17 = GPIO0_27
volatile HAL::PINS::GPMC_AD12 g_step_y{REGS::GPIO::AM335x_GPIO_1};  // P8.12 = GPIO1_12
volatile HAL::PINS::GPMC_AD9  g_step_z{REGS::GPIO::AM335x_GPIO_0};  // P8.13 = GPIO0_23
volatile HAL::PINS::GPMC_BEn1 g_step_e{REGS::GPIO::AM335x_GPIO_1};  // P9.12 = GPIO1_28
volatile HAL::PINS::GPMC_AD13 g_step_h{REGS::GPIO::AM335x_GPIO_1};  // P8.11 = GPIO1_13

// DIR pins
volatile HAL::PINS::GPMC_CSn0 g_dir_x{REGS::GPIO::AM335x_GPIO_1};   // P8.26 = GPIO1_29
volatile HAL::PINS::GPMC_AD8  g_dir_y{REGS::GPIO::AM335x_GPIO_0};   // P8.19 = GPIO0_22
volatile HAL::PINS::GPMC_AD10 g_dir_z{REGS::GPIO::AM335x_GPIO_0};   // P8.14 = GPIO0_26
volatile HAL::PINS::GPMC_AD15 g_dir_e{REGS::GPIO::AM335x_GPIO_1};   // P8.15 = GPIO1_15
volatile HAL::PINS::GPMC_AD14 g_dir_h{REGS::GPIO::AM335x_GPIO_1};   // P8.16 = GPIO1_14

// TMC2100 FAULT (ERROR) inputs
volatile HAL::PINS::GPMC_WEn      g_fault_x{REGS::GPIO::AM335x_GPIO_2};  // P8.10 = GPIO2_4
volatile HAL::PINS::GPMC_BEn0_CLE g_fault_y{REGS::GPIO::AM335x_GPIO_2};  // P8.09 = GPIO2_5
volatile HAL::PINS::GPMC_ADVn_ALE g_fault_z{REGS::GPIO::AM335x_GPIO_2};  // P8.07 = GPIO2_2
volatile HAL::PINS::GPMC_CLK      g_fault_e{REGS::GPIO::AM335x_GPIO_2};  // P8.18 = GPIO2_1
volatile HAL::PINS::GPMC_OEn_REn  g_fault_h{REGS::GPIO::AM335x_GPIO_2};  // P8.08 = GPIO2_3

// Endstop inputs (buffered via CD4050BDR DD24)
volatile HAL::PINS::MCASP0_AHCLKX g_end_x1{REGS::GPIO::AM335x_GPIO_3};  // P9.25 = GPIO3_21
volatile HAL::PINS::GPMC_WAIT0    g_end_x2{REGS::GPIO::AM335x_GPIO_0};  // P9.11 = GPIO0_30
volatile HAL::PINS::GPMC_A1       g_end_y1{REGS::GPIO::AM335x_GPIO_1};  // P9.23 = GPIO1_17
volatile HAL::PINS::MCASP0_AHCLKR g_end_y2{REGS::GPIO::AM335x_GPIO_3};  // P9.28 = GPIO3_17
volatile HAL::PINS::GPMC_WPn      g_end_z1{REGS::GPIO::AM335x_GPIO_0};  // P9.13 = GPIO0_31
volatile HAL::PINS::SPI0_D1       g_end_z2{REGS::GPIO::AM335x_GPIO_0};  // P9.18 = GPIO0_4

// PCA9685PW ~OE (active-low ENABLE on P9.41 = GPIO0_20)
volatile HAL::PINS::XDMA_EVENT_INTR1 g_pca_oe_n{REGS::GPIO::AM335x_GPIO_0};  // P9.41 = GPIO0_20

// BBB Rev C ties two pads to each pin through 0-ohm links.
volatile HAL::PINS::MCASP0_AXR1 g_p941_alt{REGS::GPIO::AM335x_GPIO_3};
volatile HAL::PINS::MCASP0_ACLKR g_p942_alt{REGS::GPIO::AM335x_GPIO_3};

void ConfigureAllGpios() noexcept {
    g_p941_alt.configure_as_gpio_input(HAL::PINS::e_MCASP0_AXR1::gpio3_20);
    g_p942_alt.configure_as_gpio_input(HAL::PINS::e_MCASP0_ACLKR::gpio3_18);
    g_pca_oe_n.gpio_module_init();
    g_pca_oe_n.set();  // preload DATAOUT before changing OE
    // Keep PCA9685 outputs disabled (OE = HIGH) until I2C configuration completes.
    g_pca_oe_n.configure_as_gpio_output(HAL::PINS::e_XDMA_EVENT_INTR1::gpio0_20);
    g_pca_oe_n.set();

    g_step_y.gpio_module_init();
    // Preload before switching pad direction, including after a warm restart.
    g_step_x.clear();
    g_step_y.clear();
    g_step_z.clear();
    g_step_e.clear();
    g_step_h.clear();
    // STEP outputs (idle LOW)
    g_step_x.configure_as_gpio_output(HAL::PINS::e_GPMC_AD11::gpio0_27);
    g_step_y.configure_as_gpio_output(HAL::PINS::e_GPMC_AD12::gpio1_12);
    g_step_z.configure_as_gpio_output(HAL::PINS::e_GPMC_AD9::gpio0_23);
    g_step_e.configure_as_gpio_output(HAL::PINS::e_GPMC_BEn1::gpio1_28);
    g_step_h.configure_as_gpio_output(HAL::PINS::e_GPMC_AD13::gpio1_13);

    // DIR outputs (idle LOW)
    g_dir_x.configure_as_gpio_output(HAL::PINS::e_GPMC_CSn0::gpio1_29);
    g_dir_y.configure_as_gpio_output(HAL::PINS::e_GPMC_AD8::gpio0_22);
    g_dir_z.configure_as_gpio_output(HAL::PINS::e_GPMC_AD10::gpio0_26);
    g_dir_e.configure_as_gpio_output(HAL::PINS::e_GPMC_AD15::gpio1_15);
    g_dir_h.configure_as_gpio_output(HAL::PINS::e_GPMC_AD14::gpio1_14);
    g_dir_x.clear();
    g_dir_y.clear();
    g_dir_z.clear();
    g_dir_e.clear();
    g_dir_h.clear();

    // FAULT inputs
    g_fault_x.configure_as_gpio_input(HAL::PINS::e_GPMC_WEn::gpio2_4);
    g_fault_y.configure_as_gpio_input(HAL::PINS::e_GPMC_BEn0_CLE::gpio2_5);
    g_fault_z.configure_as_gpio_input(HAL::PINS::e_GPMC_ADVn_ALE::gpio2_2);
    g_fault_e.configure_as_gpio_input(HAL::PINS::e_GPMC_CLK::gpio2_1);
    g_fault_h.configure_as_gpio_input(HAL::PINS::e_GPMC_OEn_REn::gpio2_3);

    // Endstop inputs
    g_end_x1.configure_as_gpio_input(HAL::PINS::e_MCASP0_AHCLKX::gpio3_21);
    g_end_x2.configure_as_gpio_input(HAL::PINS::e_GPMC_WAIT0::gpio0_30);
    g_end_y1.configure_as_gpio_input(HAL::PINS::e_GPMC_A1::gpio1_17);
    g_end_y2.configure_as_gpio_input(HAL::PINS::e_MCASP0_AHCLKR::gpio3_17);
    g_end_z1.configure_as_gpio_input(HAL::PINS::e_GPMC_WPn::gpio0_31);
    g_end_z2.configure_as_gpio_input(HAL::PINS::e_SPI0_D1::gpio0_4);
}

}  // namespace

RepliClayBoard::RepliClayBoard() noexcept
    : i2c2_(REGS::I2C::AM335x_I2C_2_BASE),
      pca_(i2c2_, &BoardNowMs, RC::Pwm::kI2cAddress),
      spi1_(REGS::MCSPI::AM335x_MCSPI1_BASE, &BoardNowMs) {}

RC::Pwm::Channel RepliClayBoard::IrefChannelForAxis(Axis axis) noexcept {
    switch (axis) {
        case Axis::X: return RC::Pwm::Channel::kIrefX;
        case Axis::Y: return RC::Pwm::Channel::kIrefY;
        case Axis::Z: return RC::Pwm::Channel::kIrefZ;
        case Axis::E: return RC::Pwm::Channel::kIrefE;
        case Axis::H: return RC::Pwm::Channel::kIrefH;
    }
    return RC::Pwm::Channel::kIrefX;
}

BoardInitStatus RepliClayBoard::Init() noexcept {
    init_status_ = {};
#ifdef REPLICLAY_IREF_CAL
    cal_ticks_ = 0;
#endif

    // 1. Configure all RepliClay GPIOs (PCA9685 ~OE stays HIGH / disabled).
    ConfigureAllGpios();

    // 2. Initialize SPI1 (P9.31/P9.30/P9.42) and shift safe default frame (all steppers OFF).
    REGS::CONTROL_MODULE::AM335x_CONTROL_MODULE->SPI1_repliclay_pin_mux_setup();
    HAL::SPI::Config spi_cfg{};
    spi_cfg.channel = RC::Spi::kChannel;
    spi_cfg.clock_hz = RC::Spi::kDefaultClockHz;
    spi_cfg.mode = HAL::SPI::Mode::Mode0;
    spi_cfg.mosi_line = HAL::SPI::DataLine::D1;
    spi_cfg.cs_active_low = true;

    init_status_.spi_status = spi1_.Init(spi_cfg);
    init_status_.spi_ok = (init_status_.spi_status == HAL::SPI::Status::Ok);
    init_status_.spi_actual_hz = spi1_.ActualClockHz();

    if (init_status_.spi_ok) {
        sr_.SetAllSteppersEnabled(false);
        const auto sr_st = sr_.Apply(spi1_);
        init_status_.sr_ok = (sr_st == HAL::SPI::Status::Ok);
    }

    if (!init_status_.sr_ok) return init_status_;

    // 3. Keep OE high until mode, frequency, full-off, IREF and fan writes read back.
    Board::configure_i2c2_pins();
    init_status_.i2c_ok = i2c2_.init(HAL::I2C::Speed::Standard) == HAL::I2C::Status::Ok;
    if (!init_status_.i2c_ok) return init_status_;
    DRIVERS::PWM::Pca9685::Config cfg{};
    cfg.pwm_freq_hz = RC::Pwm::kDefaultFreqHz;
    cfg.enable_all_call = false;
    init_status_.pca_report = pca_.Init(cfg);
    init_status_.pca_ok = init_status_.pca_report.ok;
    if (!init_status_.pca_ok) return init_status_;
    for (uint8_t ch = 0; ch < 16; ++ch) {
        if (CheckPwm(HAL::I2C::Status::Ok, ch, 0) != HAL::I2C::Status::Ok) return init_status_;
    }
#ifndef REPLICLAY_IREF_CAL
    if (SetAxisCurrentMa(Axis::X, RC::Pwm::kTmcSafeBenchCurrentMa) != HAL::I2C::Status::Ok ||
        SetFanPercent(0, 100) != HAL::I2C::Status::Ok) return init_status_;
#endif
    SetPwmOutputsEnabled(true);
    last_change_ms_ = BoardNowMs();
    init_status_.ready = true;
    return init_status_;
}

void RepliClayBoard::SetStepPin(Axis axis, bool high) noexcept {
    switch (axis) {
        case Axis::X: g_step_x.write(high); break;
        case Axis::Y: g_step_y.write(high); break;
        case Axis::Z: g_step_z.write(high); break;
        case Axis::E: g_step_e.write(high); break;
        case Axis::H: g_step_h.write(high); break;
    }
}

void RepliClayBoard::SetDirPin(Axis axis, bool positive) noexcept {
    switch (axis) {
        case Axis::X: g_dir_x.write(positive); break;
        case Axis::Y: g_dir_y.write(positive); break;
        case Axis::Z: g_dir_z.write(positive); break;
        case Axis::E: g_dir_e.write(positive); break;
        case Axis::H: g_dir_h.write(positive); break;
    }
}

EndstopSnapshot RepliClayBoard::ReadEndstops() const noexcept {
    return EndstopSnapshot{
        g_end_x1.read_input(),
        g_end_x2.read_input(),
        g_end_y1.read_input(),
        g_end_y2.read_input(),
        g_end_z1.read_input(),
        g_end_z2.read_input(),
    };
}

FaultSnapshot RepliClayBoard::ReadFaults() const noexcept {
    return FaultSnapshot{
        g_fault_x.read_input(),
        g_fault_y.read_input(),
        g_fault_z.read_input(),
        g_fault_e.read_input(),
        g_fault_h.read_input(),
    };
}

bool RepliClayBoard::Settled() const noexcept {
    return BoardNowMs() - last_change_ms_ >= 700u;  // loaded two-pole 10k / 4.7uF ladder
}

HAL::SPI::Status RepliClayBoard::Commit() noexcept {
    const auto st = sr_.Apply(spi1_);
    last_change_ms_ = BoardNowMs();
    if (st != HAL::SPI::Status::Ok) {
        // CS rising after timeout can latch a partial word. No physical readback.
        init_status_.ready = init_status_.sr_ok = false;
        SetPwmOutputsEnabled(false);
        sr_.SetAllSteppersEnabled(false);
        (void)sr_.Apply(spi1_);  // best effort only, keep interlock latched
    }
    return st;
}

HAL::I2C::Status RepliClayBoard::CheckPwm(HAL::I2C::Status st, uint8_t ch, uint16_t ticks) noexcept {
    using P = DRIVERS::PWM::Pca9685;
    using S = HAL::I2C::Status;
    uint16_t on = 0, off = 0;
    if (st == S::Ok) st = pca_.GetChannelRaw(ch, on, off);
    if (st == S::Ok && (on != (ticks == P::kMaxTicks ? P::kFullBit : 0u) ||
                        off != (ticks == 0 ? P::kFullBit : ticks & P::kTickMask))) st = S::AccessError;
    if (st != S::Ok) {
        init_status_.ready = init_status_.pca_ok = false;
        init_status_.pca_report.i2c_status = st;
        SetPwmOutputsEnabled(false);
        (void)SetAllSteppersEnabled(false);
    }
    return st;
}

HAL::SPI::Status RepliClayBoard::SetXyzEnabled(bool enabled) noexcept {
    sr_.SetXyzEnabled(enabled);
    return Commit();
}

HAL::SPI::Status RepliClayBoard::SetEhEnabled(bool enabled) noexcept {
    sr_.SetEhEnabled(enabled);
    return Commit();
}

HAL::SPI::Status RepliClayBoard::SetAllSteppersEnabled(bool enabled) noexcept {
    sr_.SetAllSteppersEnabled(enabled);
    return Commit();
}

HAL::SPI::Status RepliClayBoard::SetAxisMode(Axis axis, StepperMode mode) noexcept {
    sr_.SetAxisMode(axis, mode);
    return Commit();
}

HAL::SPI::Status RepliClayBoard::SetAllAxesMode(StepperMode mode) noexcept {
    sr_.SetAxisMode(Axis::X, mode);
    sr_.SetAxisMode(Axis::Y, mode);
    sr_.SetAxisMode(Axis::Z, mode);
    sr_.SetAxisMode(Axis::E, mode);
    sr_.SetAxisMode(Axis::H, mode);
    return Commit();
}

#ifdef REPLICLAY_IREF_CAL
HAL::I2C::Status RepliClayBoard::SetCalTicks(uint16_t ticks) noexcept {
    using S = HAL::I2C::Status;
    if (!IrefCal::Allowed(ticks)) return S::InvalidArgument;
    if (!init_status_.ready || (ticks && (!Settled() || FaultActive() ||
        sr_.IsXyzEnabled() || sr_.IsEhEnabled()))) return S::AccessError;
    const auto ch = RC::Pwm::Ch(IrefChannelForAxis(cal_axis_));
    const auto result = CheckPwm(pca_.SetChannelDutyTicks(ch, ticks), ch, ticks);
    last_change_ms_ = BoardNowMs();
    if (result == S::Ok) cal_ticks_ = ticks;
    return result;
}
#endif

HAL::I2C::Status RepliClayBoard::SetAxisCurrentMa(Axis axis, uint16_t current_ma) noexcept {
    if (current_ma > RC::Pwm::kTmcMaxContinuousMa) {
        current_ma = RC::Pwm::kTmcMaxContinuousMa;
    }
    const uint16_t ticks = DRIVERS::PWM::Pca9685::Tmc2100DutyTicksForCurrentMa(
        current_ma, RC::Pwm::kTmcRsenseMohm, RC::Pwm::kPcaVddMv, RC::Pwm::kTmcMaxVrefMv);
    const auto ch = RC::Pwm::Ch(IrefChannelForAxis(axis));
    const auto st = CheckPwm(pca_.SetChannelDutyTicks(ch, ticks), ch, ticks);
    last_change_ms_ = BoardNowMs();
    if (st == HAL::I2C::Status::Ok) {
        axis_current_ma_[static_cast<size_t>(axis)] = current_ma;
    }
    return st;
}

HAL::I2C::Status RepliClayBoard::SetAllAxesCurrentMa(uint16_t current_ma) noexcept {
    for (uint8_t i = 0u; i < 5u; ++i) {
        const auto st = SetAxisCurrentMa(static_cast<Axis>(i), current_ma);
        if (st != HAL::I2C::Status::Ok) {
            return st;
        }
    }
    return HAL::I2C::Status::Ok;
}

HAL::I2C::Status RepliClayBoard::SetFanPercent(uint8_t fan_index, uint8_t percent) noexcept {
    if (fan_index > 3u) {
        return HAL::I2C::Status::InvalidArgument;
    }
    if (percent > 100u) {
        percent = 100u;
    }
    const uint8_t ch = static_cast<uint8_t>(RC::Pwm::Ch(RC::Pwm::Channel::kFan0) + fan_index);
    const auto ticks = DRIVERS::PWM::Pca9685::DutyTicksFromPermille(percent * 10u);
    return CheckPwm(pca_.SetChannelDutyTicks(ch, ticks), ch, ticks);
}

void RepliClayBoard::SetPwmOutputsEnabled(bool enabled) noexcept {
    // Active-LOW ~OE pin on P9.41: LOW = enabled, HIGH = disabled.
    g_pca_oe_n.write(!enabled);
}

}  // namespace REPLICLAY_BENCH
