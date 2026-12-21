#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "regs/PRCM.hpp"
#include "regs/RTC.hpp"
#include "regs/WDT.hpp"
#include "hal/BootControl.hpp"

int main() {
    using namespace HAL::BootControl;

    // Redirect register pointers to host RAM mocks.
    static REGS::PRCM::AM335x_CM_RTC_Type fake_cm_rtc{};
    static REGS::PRCM::AM335x_CM_WKUP_Type fake_cm_wkup{};
    static REGS::RTC::AM335x_RTC_Type fake_rtc{};
    static REGS::WDT::AM335x_WATCHDOG_Type fake_wdt1{};

    REGS::PRCM::AM335x_CM_RTC = &fake_cm_rtc;
    REGS::PRCM::AM335x_CM_WKUP = &fake_cm_wkup;
    REGS::RTC::AM335X_RTC = &fake_rtc;
    REGS::WDT::AM335x_WDT1 = &fake_wdt1;

    // 1. Seed reset defaults: CM_RTC active, RTC_OSC reset = 0x10 (OSC32K_GZ=1, EN_32KCLK=0)
    fake_cm_rtc.RTC_CLKCTRL.b.IDLEST = REGS::PRCM::IDLEST_FUNC;
    fake_cm_rtc.CLKSTCTRL.b.CLKACTIVITY_L4_RTC_GCLK = 1u;
    fake_rtc.RTC_OSC.reg = 0x10u;
    fake_rtc.RTC_CTRL.reg = 0x00u;

    // Initially no request pending
    assert(!ConsumeJtagDebugRequest());

    // 2. RequestJtagDebugOnNextBoot: verifies KICK lock, EN_32KCLK=1, Errata §3.1.7 hygiene, magic pair
    assert(RequestJtagDebugOnNextBoot());
    assert(fake_cm_rtc.CLKSTCTRL.b.CLKTRCTRL == REGS::PRCM::SW_WKUP);
    assert(fake_cm_rtc.RTC_CLKCTRL.b.MODULEMODE == REGS::PRCM::MODULEMODE_ENABLE);
    assert(fake_rtc.RTC_SCRATCH0.reg == kJtagMagic0);
    assert(fake_rtc.RTC_SCRATCH1.reg == kJtagMagic1);
    assert(fake_rtc.KICK0R.reg == REGS::RTC::KICK0_KICK0_KEY_EN);  // Re-locked
    assert(fake_rtc.RTC_OSC.b.EN_32KCLK == 1u);
    assert(fake_rtc.RTC_OSC.b.OSC32K_GZ == 1u);       // Untouched (Errata §3.1.7)
    assert(fake_rtc.RTC_OSC.b.SEL_32KCLK_SRC == 0u);  // Untouched
    assert(fake_rtc.RTC_CTRL.b.RTC_DISABLE == 0u);    // Untouched (TRM §20.3.3.2)

    // 3. ConsumeJtagDebugRequest: one-shot consumption and clear
    assert(ConsumeJtagDebugRequest());
    assert(fake_rtc.RTC_SCRATCH0.reg == 0u);
    assert(fake_rtc.RTC_SCRATCH1.reg == 0u);
    assert(fake_rtc.KICK0R.reg == REGS::RTC::KICK0_KICK0_KEY_EN);
    assert(!ConsumeJtagDebugRequest());  // Must be one-shot!

    // Half-written/corrupted scratch must be rejected
    fake_rtc.RTC_SCRATCH0.reg = kJtagMagic0;
    fake_rtc.RTC_SCRATCH1.reg = 0x12345678u;
    assert(!ConsumeJtagDebugRequest());
    assert(fake_rtc.RTC_SCRATCH0.reg == kJtagMagic0);  // Not clobbered on mismatch

    // 4. DisableWatchdog1 (TRM §20.4.3.8)
    fake_cm_wkup.WDT1_CLKCTRL.b.IDLEST = REGS::PRCM::IDLEST_FUNC;
    const_cast<REGS::WDT::WWPS_reg_t&>(fake_wdt1.WWPS).reg = 0u;
    assert(DisableWatchdog1());
    assert(fake_cm_wkup.WDT1_CLKCTRL.b.MODULEMODE == REGS::PRCM::MODULEMODE_ENABLE);
    assert(fake_wdt1.WSPR.reg == 0x5555u);

    // 5. ParseRomBootParams bounds & alignment validation (reject non-SRAM / unaligned pointers)
    assert(!ParseRomBootParams(0u).valid);
    assert(!ParseRomBootParams(0x80000000u).valid);
    assert(!ParseRomBootParams(0x40300001u).valid);  // Unaligned
    assert(!ParseRomBootParams(0x4030FFF0u).valid);  // Too close to end of SRAM

    std::printf("[PASS] BootControl host test (RTC_SCRATCH0/1 one-shot, Errata hygiene, WDT1 stop, ROM bounds)\n");
    return 0;
}
