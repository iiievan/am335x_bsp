#ifndef USB1_DEVICE_INFO_TIME_HPP_
#define USB1_DEVICE_INFO_TIME_HPP_

#include <cstdint>

#include "hal/sysTimer.hpp"

namespace usb1_example {

[[nodiscard]] inline uint32_t NowMs() noexcept {
    return static_cast<uint32_t>(HAL::TIMERS::sys_time.get_ms());
}

inline void DelayMs(uint32_t duration_ms) noexcept {
    const uint32_t start = NowMs();
    while (NowMs() - start < duration_ms) {
        __asm__ volatile("nop");
    }
}

// Polls `condition()` until it returns true or `timeout_ms` elapses.
// Templated on the callable so `-Os`/`-O2` fully inlines the loop with zero overhead.
template <typename Condition>
[[nodiscard]] inline bool WaitFor(uint32_t timeout_ms, Condition&& condition) noexcept {
    const uint32_t start = NowMs();
    do {
        if (condition()) {
            return true;
        }
    } while (NowMs() - start < timeout_ms);
    return false;
}

class ElapsedTimer {
   public:
    ElapsedTimer() noexcept : start_ms_(NowMs()) {}
    explicit ElapsedTimer(uint32_t start_ms) noexcept : start_ms_(start_ms) {}

    void Reset() noexcept { start_ms_ = NowMs(); }
    void Reset(uint32_t timestamp_ms) noexcept { start_ms_ = timestamp_ms; }

    [[nodiscard]] uint32_t ElapsedMs() const noexcept { return NowMs() - start_ms_; }
    [[nodiscard]] uint32_t ElapsedAt(uint32_t now_ms) const noexcept { return now_ms - start_ms_; }
    [[nodiscard]] bool HasElapsed(uint32_t duration_ms) const noexcept {
        return ElapsedMs() >= duration_ms;
    }

   private:
    uint32_t start_ms_;
};

}  // namespace usb1_example

#endif  // USB1_DEVICE_INFO_TIME_HPP_
