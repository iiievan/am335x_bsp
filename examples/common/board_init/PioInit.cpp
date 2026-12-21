#include "BoardInit.hpp"
#include "hal/CACHE.hpp"
#include "hal/INTC.hpp"
#include "hal/MMU.hpp"
#include "hal/sysTimer.hpp"
#include "log/log.h"
#ifndef AM335X_BAREMETAL_LOG_RTT
#define AM335X_BAREMETAL_LOG_RTT 1
#endif
#if AM335X_BAREMETAL_LOG_RTT
#include "log/sinks/RttSink.hpp"
#endif
#if AM335X_BAREMETAL_LOG_UART
#include "hal/boards/beaglebone_black.hpp"
#include "log/sinks/UartSink.hpp"
#endif
#include "startup/cp15.h"

extern "C" {
void Entry();
void UndefInstHandler();
void SVC_Handler();
void PrefetchAbortHandler();
void DataAbortHandler();
void IRQHandler();
void FIQHandler();
}

namespace {
using namespace REGS::PRCM;

// Each vector loads its handler address from the second half of the table.
alignas(32) const uint32_t vectors[] = {0xE59FF018,
                                        0xE59FF018,
                                        0xE59FF018,
                                        0xE59FF018,
                                        0xE59FF018,
                                        0xEAFFFFFE,
                                        0xE59FF018,
                                        0xE59FF018,
                                        reinterpret_cast<uint32_t>(Entry),
                                        reinterpret_cast<uint32_t>(UndefInstHandler),
                                        reinterpret_cast<uint32_t>(SVC_Handler),
                                        reinterpret_cast<uint32_t>(PrefetchAbortHandler),
                                        reinterpret_cast<uint32_t>(DataAbortHandler),
                                        0,
                                        reinterpret_cast<uint32_t>(IRQHandler),
                                        reinterpret_cast<uint32_t>(FIQHandler)};

template <typename Condition>
bool wait_for(Condition condition) noexcept {
    for (uint32_t attempt = 0; attempt < 1'000'000; ++attempt) {
        if (condition()) return true;
    }
    return false;
}

bool enable_interface_clocks() noexcept {
    auto& wkup = *AM335x_CM_WKUP;
    auto& per = *AM335x_CM_PER;

    // The bootloader or J-Link script has already configured the PLLs and DDR.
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

bool stop_watchdog() noexcept {
    auto& clock = AM335x_CM_WKUP->WDT1_CLKCTRL;
    clock.b.MODULEMODE = MODULEMODE_ENABLE;
    if (!wait_for([&] { return clock.b.IDLEST == IDLEST_FUNC; })) return false;

    auto& watchdog = *REGS::WDT::AM335x_WDT1;
    const auto ready = [&] { return !watchdog.WWPS.b.W_PEND_WSPR; };
    if (!wait_for(ready)) return false;
    watchdog.WSPR.reg = 0xAAAAu;
    if (!wait_for(ready)) return false;
    watchdog.WSPR.reg = 0x5555u;
    return wait_for(ready);
}

[[noreturn]] void report_fault(const char* kind, const uint32_t* frame) noexcept {
    LOG_E("pio_init",
          "%s PC=%08lX FSR=%08lX FAR=%08lX",
          kind,
          static_cast<unsigned long>(frame[13]),
          static_cast<unsigned long>(frame[15]),
          static_cast<unsigned long>(frame[16]));
    for (;;)
        __asm__ volatile("nop");
}
}  // namespace

extern "C" void c_data_abort_handler(const uint32_t* frame) {
    report_fault("DATA ABORT", frame);
}
extern "C" void c_prefetch_abort_handler(const uint32_t* frame) {
    report_fault("PREFETCH ABORT", frame);
}

bool EXAMPLES::InitPioBoard(PioMemory memory) noexcept {
    cp15_D_cache_disable();
    cp15_MMU_disable();
    cp15_I_cache_disable();
    cp15_control_feature_disable(1u << 13);  // Select VBAR instead of high vectors.
    cp15_vector_base_addr_set(reinterpret_cast<uint32_t>(vectors));
    cp15_DSB_ISB_sync_barrier();
#if AM335X_BAREMETAL_LOG_RTT
    if (!HAL::LOG::rtt_backend_init()) return false;
#endif
    const bool clocks_ready = enable_interface_clocks();
#if AM335X_BAREMETAL_LOG_UART
    if (clocks_ready) {
        auto& uart = Board::get_uart0();
        uart.init_polling();
        static HAL::LOG::UartSink<HAL::UART::uart0_t> sink{uart};
        if (!sink.registered()) return false;
    }
#endif
    if (!clocks_ready || !stop_watchdog()) {
        LOG_E("pio_init", "Clock or watchdog setup failed");
        return false;
    }
    if (memory != PioMemory::kMmuOff) {
        // DDR is cacheable. MMIO and the RTT buffer in OCMC remain uncached.
        HAL::CACHE::init();
        HAL::MMU::init();
        HAL::MMU::enable();
        if (!HAL::MMU::is_enabled()) {
            LOG_E("MMU", "Failed to enable the flat mapping");
            return false;
        }
        HAL::CACHE::enable(memory == PioMemory::kFlatCached ? HAL::CACHE::Type::ALL
                                                            : HAL::CACHE::Type::ICACHE);
        LOG_I("MMU",
              "Flat mapping active, D-cache %s, I-cache %s",
              HAL::CACHE::is_dcache_enabled() ? "on" : "off",
              HAL::CACHE::is_icache_enabled() ? "on" : "off");
    }
    HAL::INTC::init();
    HAL::TIMERS::sys_time.init();
    HAL::INTC::master_IRQ_enable();
    if (!wait_for([] { return HAL::TIMERS::sys_time.get_ms() != 0; })) {
        LOG_E("pio_init", "Timer IRQ did not arrive");
        return false;
    }
    return true;
}
