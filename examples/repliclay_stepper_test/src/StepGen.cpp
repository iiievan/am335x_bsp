#include "StepGen.hpp"

#include "hal/INTC.hpp"
#include "hal/hwTimer.hpp"

namespace REPLICLAY_BENCH {
namespace {

StepGen* g_stepgen_instance = nullptr;

}  // namespace

void StepGen::IsrThunk(void* param) noexcept {
    (void)param;
    HAL::TIMERS::dm_timer_4.IRQ_clear(REGS::DMTIMER::IRQ_OVF);
    if (g_stepgen_instance != nullptr) {
        g_stepgen_instance->OnTimerTick();
    }
}

void StepGen::Init(StepPinFn set_step, DirPinFn set_dir) noexcept {
    set_step_ = set_step;
    set_dir_ = set_dir;
    g_stepgen_instance = this;

    busy_ = false;
    step_high_ = false;
    steps_remaining_ = 0u;
    steps_done_ = 0u;
    active_freq_hz_ = 0u;

    HAL::TIMERS::run_clk_DMTIMER(REGS::DMTIMER::TIMER_4);

    auto& tmr = HAL::TIMERS::dm_timer_4;
    tmr.disable();
    tmr.reset();
    tmr.posted_mode_config(false);
    tmr.prescaler_clk_disable();
    tmr.mode_configure(REGS::DMTIMER::MODE_AUTORLD_NOCMP_ENABLE);
    tmr.IRQ_disable(REGS::DMTIMER::IRQ_OVF);
    tmr.IRQ_clear(REGS::DMTIMER::IRQ_OVF);

    const auto int_id = tmr.get_DMTIMER_sys_interrupt();
    HAL::INTC::register_handler(int_id, &StepGen::IsrThunk);
    HAL::INTC::priority_set(int_id, 0x08u, REGS::INTC::HOSTINT_ROUTE_IRQ);
    HAL::INTC::unmask_interrupt(int_id);
}

bool StepGen::Start(Axis axis, int32_t steps, uint32_t step_hz) noexcept {
    return Begin(axis, steps, step_hz, 0);
}

bool StepGen::StartStream(uint32_t hz) noexcept {
    if (hz < 100 || hz > 800) return false;
    return Begin(Axis::X, 1, 100, hz);
}

bool StepGen::Begin(Axis axis, int32_t steps, uint32_t step_hz, uint32_t stream) noexcept {
    if (busy_ || set_step_ == nullptr || set_dir_ == nullptr || steps == 0) {
        return false;
    }
    if (step_hz < kMinStepHz || step_hz > kMaxStepHz) {
        return false;
    }

    const bool positive = (steps > 0);
    const uint32_t abs_steps =
        positive ? static_cast<uint32_t>(steps) : static_cast<uint32_t>(-static_cast<int64_t>(steps));

    stream_hz_ = stream;
    active_axis_ = axis;
    steps_remaining_ = abs_steps;
    steps_done_ = 0u;
    active_freq_hz_ = step_hz;
    step_high_ = false;

    set_step_(axis, false);
    set_dir_(axis, positive);

    const uint32_t reload = ComputeReload(step_hz, kTimerClockHz);
    auto& tmr = HAL::TIMERS::dm_timer_4;
    tmr.disable();
    tmr.IRQ_clear(REGS::DMTIMER::IRQ_OVF);
    tmr.reload_set(reload);
    tmr.counter_set(reload);

    busy_ = true;
    tmr.IRQ_enable(REGS::DMTIMER::IRQ_OVF);
    tmr.enable();
    return true;
}

void StepGen::Stop() noexcept {
    auto& tmr = HAL::TIMERS::dm_timer_4;
    tmr.IRQ_disable(REGS::DMTIMER::IRQ_OVF);
    tmr.disable();
    tmr.IRQ_clear(REGS::DMTIMER::IRQ_OVF);

    if (set_step_ != nullptr) {
        set_step_(active_axis_, false);
    }
    step_high_ = false;
    steps_remaining_ = 0u;
    busy_ = false;
}

void StepGen::OnTimerTick() noexcept {
    if (!busy_) {
        return;
    }

    if (!step_high_) {
        if (steps_remaining_ == 0u) {
            Stop();
            return;
        }
        step_high_ = true;
        set_step_(active_axis_, true);
    } else {
        step_high_ = false;
        set_step_(active_axis_, false);
        steps_done_ = steps_done_ + 1u;
        if (stream_hz_) {
            // Change reload only after a complete pulse. No per-turn restart.
            if (active_freq_hz_ < stream_hz_) {
                const auto next = active_freq_hz_ + 2u;
                active_freq_hz_ = next < stream_hz_ ? next : stream_hz_;
                HAL::TIMERS::dm_timer_4.reload_set(ComputeReload(active_freq_hz_));
            }
            return;
        }
        const uint32_t rem = steps_remaining_ - 1u;
        steps_remaining_ = rem;
        if (rem == 0u) {
            Stop();
        }
    }
}

}  // namespace REPLICLAY_BENCH
