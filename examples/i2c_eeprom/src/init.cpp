#include "hal/INTC.hpp"
#include "hal/sysTimer.hpp"
#include "log/log.h"
#include "log/sinks/RttSink.hpp"
#include "startup/cp15.h"

extern "C"
{
    void Entry();
    void UndefInstHandler();
    void SVC_Handler();
    void PrefetchAbortHandler();
    void DataAbortHandler();
    void IRQHandler();
    void FIQHandler();
}

namespace
{
    using namespace REGS::PRCM;

    // Each vector loads its handler address from the second half of the table.
    alignas(32) const uint32_t vectors[] = {
        0xE59FF018, 0xE59FF018, 0xE59FF018, 0xE59FF018,
        0xE59FF018, 0xEAFFFFFE, 0xE59FF018, 0xE59FF018,
        reinterpret_cast<uint32_t>(Entry), reinterpret_cast<uint32_t>(UndefInstHandler),
        reinterpret_cast<uint32_t>(SVC_Handler), reinterpret_cast<uint32_t>(PrefetchAbortHandler),
        reinterpret_cast<uint32_t>(DataAbortHandler), 0,
        reinterpret_cast<uint32_t>(IRQHandler), reinterpret_cast<uint32_t>(FIQHandler)
    };

    template <typename Condition>
    bool wait_for(Condition condition) noexcept
    {
        for (uint32_t attempt = 0; attempt < 1'000'000; ++attempt)
        {
            if (condition())
                return true;
        }
        return false;
    }

    bool setup_clocks() noexcept
    {
        auto& wkup = *AM335x_CM_WKUP;
        auto& per = *AM335x_CM_PER;

        // Same CORE and PER clock plan as the BSP bootloader on the BBB (24 MHz OSC0).
        wkup.CLKMODE_DPLL_CORE.b.DPLL_EN = DPLL_MNBYPASS;
        if (!wait_for([&] { return wkup.IDLEST_DPLL_CORE.b.ST_MN_BYPASS != 0; }))
            return false;
        wkup.CLKSEL_DPLL_CORE.reg = (500u << 8) | 23u;
        wkup.DIV_M4_DPLL_CORE.b.HSDIVIDER_CLKOUT1_DIV = 0x10;
        wkup.DIV_M5_DPLL_CORE.b.HSDIVIDER_CLKOUT2_DIV = 0x08;
        wkup.DIV_M6_DPLL_CORE.b.HSDIVIDER_CLKOUT3_DIV = 0x04;
        wkup.CLKMODE_DPLL_CORE.b.DPLL_EN = DPLL_LOCKMODE;
        if (!wait_for([&] { return wkup.IDLEST_DPLL_CORE.b.ST_DPLL_CLK != 0; }))
            return false;

        wkup.CLKMODE_DPLL_PER.b.DPLL_EN = PER_MNBYPASS;
        if (!wait_for([&] { return wkup.IDLEST_DPLL_PER.b.ST_MN_BYPASS != 0; }))
            return false;
        wkup.CLKSEL_DPLL_PERIPH.reg = (960u << 8) | 23u;
        wkup.DIV_M2_DPLL_PER.b.DPLL_CLKOUT_DIV = 5;
        wkup.CLKMODE_DPLL_PER.b.DPLL_EN = PER_LOCKMODE;
        if (!wait_for([&] { return wkup.IDLEST_DPLL_PER.b.ST_DPLL_CLK != 0; }))
            return false;

        wkup.CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
        per.L3S_CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
        per.L4LS_CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
        wkup.CONTROL_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
        per.L3_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
        per.L4LS_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
        return wait_for([&] {
            return wkup.CONTROL_CLKCTRL.b.IDLEST == IDLEST_FUNC &&
                   per.L3_CLKCTRL.b.IDLEST == IDLEST_FUNC && per.L4LS_CLKCTRL.b.IDLEST == IDLEST_FUNC;
        });
    }

    bool stop_watchdog() noexcept
    {
        auto& clock = AM335x_CM_WKUP->WDT1_CLKCTRL;
        clock.b.MODULEMODE = MODULEMODE_ENABLE;
        if (!wait_for([&] { return clock.b.IDLEST == IDLEST_FUNC; }))
            return false;

        auto& watchdog = *REGS::WDT::AM335x_WDT1;
        const auto ready = [&] { return !watchdog.WWPS.b.W_PEND_WSPR; };
        if (!wait_for(ready))
            return false;
        watchdog.WSPR.reg = 0xAAAAu;
        if (!wait_for(ready))
            return false;
        watchdog.WSPR.reg = 0x5555u;
        return wait_for(ready);
    }

    [[noreturn]] void report_fault(const char* kind, const uint32_t* frame) noexcept
    {
        LOG_E("i2c_init", "%s PC=%08lX FSR=%08lX FAR=%08lX", kind,
              static_cast<unsigned long>(frame[13]), static_cast<unsigned long>(frame[15]),
              static_cast<unsigned long>(frame[16]));
        for (;;)
            __asm__ volatile("nop");
    }
}

extern "C" void c_data_abort_handler(const uint32_t* frame) { report_fault("DATA ABORT", frame); }
extern "C" void c_prefetch_abort_handler(const uint32_t* frame) { report_fault("PREFETCH ABORT", frame); }

bool init_board() noexcept
{
    cp15_D_cache_disable();
    cp15_MMU_disable();
    cp15_I_cache_disable();
    cp15_control_feature_disable(1u << 13); // Select VBAR instead of high vectors.
    cp15_vector_base_addr_set(reinterpret_cast<uint32_t>(vectors));
    cp15_DSB_ISB_sync_barrier();
    if (!HAL::LOG::rtt_backend_init())
        return false;

    if (!setup_clocks() || !stop_watchdog())
    {
        LOG_E("i2c_init", "Clock or watchdog setup failed");
        return false;
    }
    HAL::INTC::init();
    HAL::TIMERS::sys_time.init();
    HAL::INTC::master_IRQ_enable();
    if (!wait_for([] { return HAL::TIMERS::sys_time.get_ms() != 0; }))
    {
        LOG_E("i2c_init", "Timer IRQ did not arrive");
        return false;
    }
    return true;
}
