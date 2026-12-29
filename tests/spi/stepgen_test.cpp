// Host unit test for StepGen reload calculation and pulse state machine.
#include <cassert>
#include <cstdint>
#include <cstdio>

#include "StepGen.hpp"
#include "hal/INTC.hpp"
#include "hal/hwTimer.hpp"

// Minimal host stubs for DMTimer4 and INTC so StepGen.cpp compiles & runs on x86_64.
namespace {

uint32_t g_reload_written = 0;
uint32_t g_enable_count = 0;
uint32_t g_disable_count = 0;
uint32_t g_step_rising_edges = 0;
uint32_t g_step_falling_edges = 0;
bool g_last_step = false;
bool g_last_dir = false;
REPLICLAY_BENCH::StepGen::Axis g_last_axis = REPLICLAY_BENCH::StepGen::Axis::X;

void MockSetStep(REPLICLAY_BENCH::StepGen::Axis axis, bool high) noexcept {
    g_last_axis = axis;
    if (high && !g_last_step) ++g_step_rising_edges;
    if (!high && g_last_step) ++g_step_falling_edges;
    g_last_step = high;
}

void MockSetDir(REPLICLAY_BENCH::StepGen::Axis axis, bool positive) noexcept {
    g_last_axis = axis;
    g_last_dir = positive;
}

}  // namespace

namespace HAL::INTC {
void register_handler(REGS::INTC::e_INT_ID, isr_handler_t) noexcept {}
void priority_set(REGS::INTC::e_INT_ID, uint32_t, uint32_t) noexcept {}
void unmask_interrupt(REGS::INTC::e_INT_ID) noexcept {}
}  // namespace HAL::INTC

namespace HAL::TIMERS {
template <> hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::hwTimer(REGS::DMTIMER::AM335x_DMTIMER_Type* p) noexcept : m_regs(*p) {}
static REGS::DMTIMER::AM335x_DMTIMER_Type g_fake_tmr4{};
hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type> dm_timer_4(&g_fake_tmr4);
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::enable() noexcept { ++g_enable_count; }
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::disable() noexcept { ++g_disable_count; }
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::reset() noexcept {}
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::posted_mode_config(bool) noexcept {}
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::prescaler_clk_disable() noexcept {}
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::mode_configure(REGS::DMTIMER::e_DMTIMER_mode) noexcept {}
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::IRQ_disable(REGS::DMTIMER::e_IRQ_flags) noexcept {}
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::IRQ_enable(REGS::DMTIMER::e_IRQ_flags) noexcept {}
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::IRQ_clear(REGS::DMTIMER::e_IRQ_flags) noexcept {}
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::reload_set(uint32_t r) noexcept { g_reload_written = r; }
template <> void hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::counter_set(uint32_t) noexcept {}
template <> REGS::INTC::e_INT_ID hwTimer<REGS::DMTIMER::AM335x_DMTIMER_Type>::get_DMTIMER_sys_interrupt() noexcept {
    return REGS::INTC::TINT4;
}
void run_clk_DMTIMER(REGS::DMTIMER::e_TIMER_NUM) noexcept {}
}  // namespace HAL::TIMERS

int main() {
    using REPLICLAY_BENCH::StepGen;
    using Axis = StepGen::Axis;

    // 1. Constexpr reload checks @ 24 MHz:
    // 1000 Hz -> 2000 overflows/s -> 12000 ticks per half-period -> reload = 0x100000000 - 12000 = 0xFFFFD120
    static_assert(StepGen::ComputeReload(1000u) == 0xFFFFD120u);
    // 10000 Hz -> 1200 ticks per half-period -> 0xFFFFFB50
    static_assert(StepGen::ComputeReload(10000u) == 0xFFFFFB50u);

    StepGen gen{};
    gen.Init(&MockSetStep, &MockSetDir);

    // 2. Forward move: 10 steps on Axis::X @ 1000 Hz
    assert(gen.Start(Axis::X, 10, 1000u));
    assert(gen.IsBusy());
    assert(g_last_dir == true);
    assert(g_reload_written == 0xFFFFD120u);
    assert(!gen.Start(Axis::Y, 5, 1000u));  // Rejects concurrent move while busy

    for (int i = 0; i < 20; ++i) {
        gen.OnTimerTick();
    }
    assert(!gen.IsBusy());
    assert(gen.StepsDone() == 10u);
    assert(gen.StepsRemaining() == 0u);
    assert(g_step_rising_edges == 10u);
    assert(g_step_falling_edges == 10u);
    assert(!g_last_step);

    // 3. Reverse move + mid-move Stop()
    assert(gen.Start(Axis::E, -5, 2000u));
    assert(g_last_dir == false);
    assert(g_last_axis == Axis::E);
    gen.OnTimerTick();  // rising edge 1
    assert(g_last_step);
    gen.Stop();
    assert(!gen.IsBusy());
    assert(!g_last_step);

    // Continuous timer must never fall back to a finite X8 move or wrap at 3200.
    assert(!gen.StartStream(99) && !gen.StartStream(801));
    assert(gen.StartStream(800));
    assert(!gen.StartStream(100));
    assert(gen.ActiveFreqHz()==100);
    for(unsigned i=0;i<20000;i++) gen.OnTimerTick();
    assert(gen.StepsDone()==10000 && gen.IsBusy() && gen.ActiveFreqHz()==800);
    assert(g_reload_written==StepGen::ComputeReload(800));
    gen.OnTimerTick();
    gen.Stop();
    assert(!g_last_step && !gen.IsBusy());
    assert(gen.StartStream(100));
    for(unsigned i=0;i<1000;i++) gen.OnTimerTick();
    assert(gen.ActiveFreqHz()==100 && gen.StepsDone()==500);
    gen.Stop();
    assert(gen.Start(Axis::X,1,1000));
    gen.OnTimerTick(); gen.OnTimerTick();
    assert(!gen.IsBusy() && gen.StepsDone()==1);
    std::printf("stepgen_test: ALL PASSED (1000 Hz reload=0x%08lX)\n",
                static_cast<unsigned long>(g_reload_written));
    return 0;
}
