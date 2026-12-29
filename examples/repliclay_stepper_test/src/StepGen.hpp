#ifndef AM335X_EXAMPLES_REPLICLAY_STEPGEN_HPP_
#define AM335X_EXAMPLES_REPLICLAY_STEPGEN_HPP_

#include <cstdint>

#include "drivers/io/ShiftReg595.hpp"

namespace REPLICLAY_BENCH {

// Hardware-timed single-axis or continuous STEP/DIR pulse generator driven by AM335x DMTimer4 (24 MHz CLK_M_OSC).
// Generates a clean 50% duty-cycle STEP square wave (2 timer overflows per step) inside TINT4 ISR
// so pulse timing is independent of FreeRTOS / USB0 CDC jitter.
class StepGen final {
   public:
    using Axis = DRIVERS::IO::RepliClayShiftReg::Axis;
    using StepPinFn = void (*)(Axis axis, bool high) noexcept;
    using DirPinFn = void (*)(Axis axis, bool positive) noexcept;

    static constexpr uint32_t kTimerClockHz = 24'000'000u;
    static constexpr uint32_t kMinStepHz = 1u;
    static constexpr uint32_t kMaxStepHz = 50'000u;

    // Initializes DMTimer4 clock, AINTC IRQ (TINT4), and callback hooks for STEP/DIR pins.
    void Init(StepPinFn set_step, DirPinFn set_dir) noexcept;

    // Starts a non-blocking move of |steps| pulses at step_hz (negative steps reverses DIR).
    // Returns false if busy, invalid frequency, or zero steps.
    [[nodiscard]] bool Start(Axis axis, int32_t steps, uint32_t step_hz) noexcept;

    // Continuous stream. The caller supplies a grouped STEP/DIR callback.
    [[nodiscard]] bool StartStream(uint32_t target_hz) noexcept;
    // Immediately halts DMTimer4 and drives the active STEP pin LOW.
    void Stop() noexcept;

    [[nodiscard]] bool IsBusy() const noexcept { return busy_; }
    [[nodiscard]] Axis ActiveAxis() const noexcept { return active_axis_; }
    [[nodiscard]] uint32_t StepsRemaining() const noexcept { return steps_remaining_; }
    [[nodiscard]] uint32_t StepsDone() const noexcept { return steps_done_; }
    [[nodiscard]] uint32_t ActiveFreqHz() const noexcept { return active_freq_hz_; }

    // Pure constexpr DMTimer auto-reload value for 2*step_hz overflow rate.
    [[nodiscard]] static constexpr uint32_t ComputeReload(
        uint32_t step_hz,
        uint32_t timer_clk_hz = kTimerClockHz) noexcept {
        if (step_hz < kMinStepHz) {
            step_hz = kMinStepHz;
        }
        if (step_hz > kMaxStepHz) {
            step_hz = kMaxStepHz;
        }
        uint32_t half_period_ticks = timer_clk_hz / (2u * step_hz);
        if (half_period_ticks < 24u) {
            half_period_ticks = 24u;  // >= 1 us half-period floor
        }
        return static_cast<uint32_t>(0xFFFFFFFFu - half_period_ticks + 1u);
    }

    // Invoked by TINT4 ISR (also callable directly from host unit tests).
    void OnTimerTick() noexcept;

   private:
    bool Begin(Axis axis, int32_t steps, uint32_t step_hz, uint32_t stream_hz) noexcept;
    volatile uint32_t stream_hz_ = 0;
    static void IsrThunk(void* param) noexcept;

    StepPinFn set_step_ = nullptr;
    DirPinFn set_dir_ = nullptr;
    volatile bool busy_ = false;
    volatile bool step_high_ = false;
    volatile Axis active_axis_ = Axis::X;
    volatile uint32_t steps_remaining_ = 0u;
    volatile uint32_t steps_done_ = 0u;
    volatile uint32_t active_freq_hz_ = 0u;
};

}  // namespace REPLICLAY_BENCH

#endif  // AM335X_EXAMPLES_REPLICLAY_STEPGEN_HPP_
