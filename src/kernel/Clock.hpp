#pragma once

#include <cstdint>

#include "kernel/IntrusiveList.hpp"
#include "kernel/Status.hpp"
#include "kernel/Thread.hpp"

namespace BoobOS {

constexpr uint64_t kNoDeadline = 0u;

// Monotonic microsecond clock (injectable/virtual on host, DMTimer-backed on BBB).
class VirtualClock {
public:
    constexpr VirtualClock() noexcept = default;

    void reset(uint64_t start_us = 0u) noexcept { now_us_ = start_us; }
    uint64_t now_us() const noexcept { return now_us_; }

    // Advance monotonically to `target_us`. Rejects backward jumps.
    [[nodiscard]] Status advance_to(uint64_t target_us) noexcept {
        if (target_us < now_us_) return Status::InvalidArg;
        now_us_ = target_us;
        return Status::Ok;
    }

    // Advance by `delta_us` with overflow protection.
    [[nodiscard]] Status advance_by(uint64_t delta_us) noexcept {
        if (UINT64_MAX - now_us_ < delta_us) return Status::InvalidArg;
        now_us_ += delta_us;
        return Status::Ok;
    }

private:
    uint64_t now_us_ = 0u;
};

// Sorted deadline queue for sleeping / timed-IPC threads using `Thread::timer_link`.
// Ascending `deadline_us`, FIFO among equal deadlines.
class TimerQueue {
public:
    TimerQueue() noexcept = default;

    TimerQueue(const TimerQueue&) = delete;
    TimerQueue& operator=(const TimerQueue&) = delete;

    void reset() noexcept;

    bool empty() const noexcept { return list_.empty(); }
    uint32_t size() const noexcept { return list_.size(); }
    bool contains(const Thread& thread) const noexcept { return list_.contains(thread); }

    // Returns earliest armed deadline, or `kNoDeadline` if empty.
    uint64_t next_deadline_us() const noexcept;

    // Arm `thread` at absolute `deadline_us` (must be > 0 and not already armed).
    [[nodiscard]] Status arm(Thread& thread, uint64_t deadline_us) noexcept;

    // Cancel an armed timer. Returns NotFound if not armed in this queue.
    [[nodiscard]] Status cancel(Thread& thread) noexcept;

    // Pop the earliest thread whose `deadline_us <= now_us`, or nullptr if none.
    Thread* pop_expired(uint64_t now_us) noexcept;

    bool verify_invariants() const noexcept;

private:
    using List = IntrusiveList<Thread, &Thread::timer_link>;
    List list_{};
};

}  // namespace BoobOS
