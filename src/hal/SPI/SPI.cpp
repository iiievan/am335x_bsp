#include "hal/SPI/SPI.hpp"

#include "regs/PRCM.hpp"

namespace HAL::SPI {
namespace {

constexpr uint32_t kSpinFallbackLimit = 200'000u;

uint8_t InstanceFromBase(uintptr_t base) noexcept {
    if (base == REGS::MCSPI::AM335x_MCSPI1_BASE) {
        return 1u;
    }
    return 0u;
}

}  // namespace

const char* status_name(Status status) noexcept {
    switch (status) {
        case Status::Ok: return "Ok";
        case Status::InvalidArgument: return "InvalidArgument";
        case Status::NotInitialized: return "NotInitialized";
        case Status::ClockTimeout: return "ClockTimeout";
        case Status::ResetTimeout: return "ResetTimeout";
        case Status::Timeout: return "Timeout";
    }
    return "Unknown";
}

Master::Master(uintptr_t base, Clock now_ms) noexcept
    : regs_(reinterpret_cast<REGS::MCSPI::AM335x_MCSPI_Type*>(base)),
      now_ms_(now_ms),
      instance_(InstanceFromBase(base)) {}

bool Master::WaitBitSet(volatile const uint32_t& reg,
                        uint32_t mask,
                        uint32_t timeout_ms) const noexcept {
    if (now_ms_ != nullptr && timeout_ms > 0u) {
        const uint32_t start = now_ms_();
        while ((reg & mask) == 0u) {
            if (static_cast<uint32_t>(now_ms_() - start) >= timeout_ms) {
                return (reg & mask) != 0u;
            }
        }
        return true;
    }
    for (uint32_t spin = 0u; spin < kSpinFallbackLimit; ++spin) {
        if ((reg & mask) != 0u) {
            return true;
        }
    }
    return (reg & mask) != 0u;
}

bool Master::EnablePeripheralClock() noexcept {
    auto& clkctrl = (instance_ == 1u) ? REGS::PRCM::AM335x_CM_PER->SPI1_CLKCTRL
                                      : REGS::PRCM::AM335x_CM_PER->SPI0_CLKCTRL;
    clkctrl.b.MODULEMODE = REGS::PRCM::MODULEMODE_ENABLE;

    for (uint32_t spin = 0u; spin < kSpinFallbackLimit; ++spin) {
        if (clkctrl.b.IDLEST == REGS::PRCM::IDLEST_FUNC) {
            return true;
        }
    }
    return clkctrl.b.IDLEST == REGS::PRCM::IDLEST_FUNC;
}

Status Master::Init(const Config& cfg) noexcept {
    if (regs_ == nullptr || cfg.channel >= REGS::MCSPI::kChannelCount || cfg.clock_hz == 0u ||
        cfg.func_clock_hz == 0u || uint64_t(cfg.clock_hz) * 4096u < cfg.func_clock_hz) {
        return Status::InvalidArgument;
    }

    initialized_ = false;
    channel_ = cfg.channel;

    if (cfg.enable_module_clock) {
        if (!EnablePeripheralClock()) {
            return Status::ClockTimeout;
        }
    }

    // 1. Soft-reset the McSPI module and wait for RESETDONE.
    regs_->SYSCONFIG.reg = REGS::MCSPI::sysconfig::kSoftReset;
    if (!WaitBitSet(regs_->SYSSTATUS.reg, REGS::MCSPI::sysstatus::kResetDone, 50u)) {
        return Status::ResetTimeout;
    }

    // Keep functional & OCP clocks active and disable idle gating during active transfers.
    regs_->SYSCONFIG.reg =
        REGS::MCSPI::sysconfig::kNoIdle | REGS::MCSPI::sysconfig::kBothClocksActive;

    // 2. Disable all interrupts (polling mode) and clear any pending status.
    regs_->IRQENABLE.reg = 0u;
    regs_->IRQSTATUS.reg = 0x0002777Fu;

    // 3. Single-channel master, 4-pin mode (SPIEN active).
    REGS::MCSPI::MCSPI_MODULCTRL_reg_t mod{};
    mod.b.SINGLE = 1u;
    mod.b.PIN34 = 0u;
    mod.b.MS = 0u;
    regs_->MODULCTRL.reg = mod.reg;

    // 4. Program channel clock divider (CLKG=1 linear 12-bit divider), SPI mode, and pin routing.
    const ClockDivider div = ComputeClockDivider(cfg.clock_hz, cfg.func_clock_hz);
    actual_clock_hz_ = div.actual_hz;

    REGS::MCSPI::MCSPI_CHCONF_reg_t chconf{};
    const uint8_t mode_bits = static_cast<uint8_t>(cfg.mode);
    chconf.b.PHA = mode_bits & 0x01u;
    chconf.b.POL = (mode_bits >> 1) & 0x01u;
    chconf.b.CLKD = div.clkd;
    chconf.b.EPOL = cfg.cs_active_low ? 1u : 0u;
    chconf.b.WL = 7u;  // 8-bit words (WL = word_len - 1)
    chconf.b.TRM = REGS::MCSPI::trm::kTxRx;
    chconf.b.CLKG = 1u;  // Linear divider: 1 + ((EXTCLK << 4) | CLKD)
    chconf.b.TCS0 = 1u;  // 1.5 SCLK cycles between CS edge and clock edge

    if (cfg.mosi_line == DataLine::D1) {
        // MOSI on D1, MISO on D0.
        chconf.b.DPE1 = 0u;
        chconf.b.DPE0 = 1u;
        chconf.b.IS = 0u;
    } else {
        // MOSI on D0, MISO on D1.
        chconf.b.DPE0 = 0u;
        chconf.b.DPE1 = 1u;
        chconf.b.IS = 1u;
    }

    REGS::MCSPI::MCSPI_CHCTRL_reg_t chctrl{};
    chctrl.b.EN = 0u;
    chctrl.b.EXTCLK = div.extclk;

    base_chconf_ = chconf.reg;
    base_chctrl_extclk_ = chctrl.reg;

    auto& ch = regs_->CH[channel_];
    ch.CTRL.reg = base_chctrl_extclk_;
    ch.CONF.reg = base_chconf_;

    initialized_ = true;
    return Status::Ok;
}

Status Master::Transfer(const uint8_t* tx,
                        uint8_t* rx,
                        size_t len,
                        uint32_t timeout_ms) noexcept {
    if (!initialized_) {
        return Status::NotInitialized;
    }
    if (len == 0u) {
        return Status::Ok;
    }
    if (tx == nullptr && rx == nullptr) {
        return Status::InvalidArgument;
    }

    auto& ch = regs_->CH[channel_];
    const bool tx_only = (rx == nullptr);

    REGS::MCSPI::MCSPI_CHCONF_reg_t chconf{};
    chconf.reg = base_chconf_;
    chconf.b.TRM = tx_only ? REGS::MCSPI::trm::kTxOnly : REGS::MCSPI::trm::kTxRx;
    chconf.b.FORCE = 0u;
    ch.CONF.reg = chconf.reg;

    // Enable channel and assert CS (FORCE=1) across the full multi-byte frame.
    ch.CTRL.reg = base_chctrl_extclk_ | 1u;
    chconf.b.FORCE = 1u;
    ch.CONF.reg = chconf.reg;

    Status status = Status::Ok;
    for (size_t i = 0u; i < len; ++i) {
        if (!WaitBitSet(ch.STAT.reg, REGS::MCSPI::chstat::kTxs, timeout_ms)) {
            status = Status::Timeout;
            break;
        }
        ch.TX.reg = (tx != nullptr) ? static_cast<uint32_t>(tx[i]) : 0xFFu;

        if (!tx_only) {
            if (!WaitBitSet(ch.STAT.reg, REGS::MCSPI::chstat::kRxs, timeout_ms)) {
                status = Status::Timeout;
                break;
            }
            rx[i] = static_cast<uint8_t>(ch.RX.reg & 0xFFu);
        }
    }

    // EOT may still describe the preceding word while the final byte waits in TX.
    if (status == Status::Ok && !WaitBitSet(ch.STAT.reg, REGS::MCSPI::chstat::kTxs, timeout_ms)) {
        status = Status::Timeout;
    }
    if (status == Status::Ok) {
        // Wait for the shift register to finish clocking out the final bit before releasing CS.
        if (!WaitBitSet(ch.STAT.reg, REGS::MCSPI::chstat::kEot, timeout_ms)) {
            status = Status::Timeout;
        }
    }

    // De-assert CS (LOW -> HIGH on active-low CS1, latching SN74AHC595 RCLK) and disable channel.
    chconf.b.FORCE = 0u;
    ch.CONF.reg = chconf.reg;
    ch.CTRL.reg = base_chctrl_extclk_;

    return status;
}

}  // namespace HAL::SPI
