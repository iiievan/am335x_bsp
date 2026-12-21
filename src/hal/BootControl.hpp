#ifndef AM335X_HAL_BOOT_CONTROL_HPP_
#define AM335X_HAL_BOOT_CONTROL_HPP_

#include <cstdint>

#include "regs/PRCM.hpp"
#include "regs/RTC.hpp"
#include "regs/WDT.hpp"

namespace HAL::BootControl {

// Redundant 64-bit handoff signature stored across RTC_SCRATCH0 / RTC_SCRATCH1.
// Survives AM335x global WARM reset (cleared only by RTC_PWRONRSTn or software).
constexpr uint32_t kJtagMagic0 = 0x4A544147u;  // "JTAG"
constexpr uint32_t kJtagMagic1 = ~kJtagMagic0;

// AM335x TRM §26.1.10.2 Table 26-39: Current Booting Device codes in ROM Booting Parameters.
constexpr uint8_t kRomDevMmc0 = 0x08u;  // microSD on BeagleBone Black
constexpr uint8_t kRomDevMmc1 = 0x09u;  // onboard eMMC on BeagleBone Black

// Public OCMC SRAM window holding the TI ROM Booting Parameters Structure.
constexpr uint32_t kRomParamsMinAddr = 0x4030'0000u;
constexpr uint32_t kRomParamsMaxAddr = 0x4030'FFECu;

enum class BootSource : uint8_t {
    kUnknown = 0u,
    kMmc0 = kRomDevMmc0,
    kMmc1 = kRomDevMmc1,
};

struct RomBootInfo {
    BootSource source = BootSource::kUnknown;
    uint8_t raw_device = 0u;
    uint8_t reset_reason = 0u;
    uint32_t params_ptr = 0u;
    bool valid = false;
};

inline void Barrier() noexcept {
#if defined(__arm__)
    __asm volatile("dsb" ::: "memory");
#endif
}

[[nodiscard]] inline const char* BootSourceName(BootSource src) noexcept {
    switch (src) {
        case BootSource::kMmc0: return "MMC0 (microSD)";
        case BootSource::kMmc1: return "MMC1 (eMMC)";
        default: return "unknown";
    }
}

[[nodiscard]] inline RomBootInfo ParseRomBootParams(uint32_t rom_r0) noexcept {
    RomBootInfo info{};
    info.params_ptr = rom_r0;
    if (rom_r0 == 0u || (rom_r0 & 3u) != 0u || rom_r0 < kRomParamsMinAddr ||
        rom_r0 > kRomParamsMaxAddr) {
        return info;
    }
    const auto* const base = reinterpret_cast<const volatile uint8_t*>(static_cast<uintptr_t>(rom_r0));
    info.raw_device = base[8u];
    info.reset_reason = base[9u];
    info.valid = true;
    if (info.raw_device == kRomDevMmc0) {
        info.source = BootSource::kMmc0;
    } else if (info.raw_device == kRomDevMmc1) {
        info.source = BootSource::kMmc1;
    }
    return info;
}

// Enables CM_RTC interface clock so RTC_SCRATCH0..2 / KICKnR are safely accessible over L4_WKUP.
[[nodiscard]] inline bool EnableRtcClock() noexcept {
    using namespace REGS::PRCM;
    auto& cm_rtc = *AM335x_CM_RTC;
    cm_rtc.CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
    cm_rtc.RTC_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
    Barrier();
    for (uint32_t retry = 0; retry < 1'000'000u; ++retry) {
        if (cm_rtc.RTC_CLKCTRL.b.IDLEST == IDLEST_FUNC &&
            cm_rtc.CLKSTCTRL.b.CLKACTIVITY_L4_RTC_GCLK != 0u) {
            return true;
        }
    }
    return false;
}

inline void UnlockRtcWrites(REGS::RTC::AM335x_RTC_Type& rtc) noexcept {
    // AM335x TRM §20.3.3.5 Fig. 20-58: Key0 -> Key1 transitions any KICK state into K1 (Unlocked).
    rtc.KICK0R.reg = REGS::RTC::KICK0R_KEY_DIS;
    rtc.KICK1R.reg = REGS::RTC::KICK1R_KEY_DIS;
    Barrier();
}

inline void LockRtcWrites(REGS::RTC::AM335x_RTC_Type& rtc) noexcept {
    // Writing any non-Key0 value to KICK0R transitions K1 -> Reset (Locked).
    rtc.KICK0R.reg = REGS::RTC::KICK0_KICK0_KEY_EN;
    rtc.KICK1R.reg = REGS::RTC::KICK1_KICK1_KEY_EN;
    Barrier();
}

// Arms one-shot JTAG debug mode across the next WARM reset via RTC_SCRATCH0/1.
// Errata hygiene:
//   - Never touches RTC_CTRL.RTC_DISABLE (TRM §20.3.3.2).
//   - Never modifies OSC32K_GZ or SEL_32KCLK_SRC (Errata §3.1.7 / 1.0.30).
//   - Verifies read-back after >= 4 OCP cycles before returning success.
[[nodiscard]] inline bool RequestJtagDebugOnNextBoot() noexcept {
    if (!EnableRtcClock()) {
        return false;
    }
    auto& rtc = *REGS::RTC::AM335X_RTC;
    UnlockRtcWrites(rtc);

    // Ensure the post-mux 32 kHz clock gate is enabled without altering clock source or OSC1 state.
    if (rtc.RTC_OSC.b.EN_32KCLK == 0u) {
        REGS::RTC::RTC_OSC_reg_t osc{};
        osc.reg = rtc.RTC_OSC.reg;
        osc.b.EN_32KCLK = 1u;
        rtc.RTC_OSC.reg = osc.reg;
        Barrier();
    }

    rtc.RTC_SCRATCH0.reg = kJtagMagic0;
    rtc.RTC_SCRATCH1.reg = kJtagMagic1;
    Barrier();

    // TRM §20.3.3.5: allow >= 4 OCP cycles before reading back modified RTC registers.
    for (unsigned i = 0; i < 8u; ++i) {
        (void)rtc.RTC_REVISION.reg;
    }
    const bool ok = (rtc.RTC_SCRATCH0.reg == kJtagMagic0 && rtc.RTC_SCRATCH1.reg == kJtagMagic1);
    LockRtcWrites(rtc);
    return ok;
}

// Checks and atomically consumes a pending JTAG debug request from RTC_SCRATCH0/1.
[[nodiscard]] inline bool ConsumeJtagDebugRequest() noexcept {
    if (!EnableRtcClock()) {
        return false;
    }
    auto& rtc = *REGS::RTC::AM335X_RTC;
    if (rtc.RTC_SCRATCH0.reg != kJtagMagic0 || rtc.RTC_SCRATCH1.reg != kJtagMagic1) {
        return false;
    }
    UnlockRtcWrites(rtc);
    rtc.RTC_SCRATCH0.reg = 0u;
    rtc.RTC_SCRATCH1.reg = 0u;
    Barrier();
    LockRtcWrites(rtc);
    return true;
}

// Disables WDT1 per AM335x TRM §20.4.3.8: 0xAAAA -> wait W_PEND_WSPR -> 0x5555 -> wait W_PEND_WSPR.
[[nodiscard]] inline bool DisableWatchdog1() noexcept {
    using namespace REGS::PRCM;
    auto& clock = AM335x_CM_WKUP->WDT1_CLKCTRL;
    clock.b.MODULEMODE = MODULEMODE_ENABLE;
    Barrier();
    for (uint32_t retry = 0; clock.b.IDLEST != IDLEST_FUNC; ++retry) {
        if (retry == 1'000'000u) {
            return false;
        }
    }

    auto& wdt = *REGS::WDT::AM335x_WDT1;
    const auto wait_wspr = [&wdt]() noexcept -> bool {
        for (uint32_t retry = 0; retry < 1'000'000u; ++retry) {
            if (!wdt.WWPS.b.W_PEND_WSPR) {
                return true;
            }
        }
        return false;
    };
    if (!wait_wspr()) return false;
    wdt.WSPR.reg = 0xAAAAu;
    Barrier();
    if (!wait_wspr()) return false;
    wdt.WSPR.reg = 0x5555u;
    Barrier();
    return wait_wspr();
}

[[noreturn]] inline void TriggerWarmReset() noexcept {
    Barrier();
    REGS::PRCM::AM335x_PRM_DEVICE->PRM_RSTCTRL.reg = 1u << 0;  // RST_GLOBAL_WARM_SW
    Barrier();
    for (;;) {}
}

[[noreturn]] inline void TriggerColdReset() noexcept {
    Barrier();
    REGS::PRCM::AM335x_PRM_DEVICE->PRM_RSTCTRL.reg = 1u << 1;  // RST_GLOBAL_COLD_SW
    Barrier();
    for (;;) {}
}

}  // namespace HAL::BootControl

#endif  // AM335X_HAL_BOOT_CONTROL_HPP_
