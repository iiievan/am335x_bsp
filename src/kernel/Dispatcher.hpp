#pragma once

#include <array>
#include <bit>
#include <cstdint>

#include "kernel/IntrusiveList.hpp"
#include "kernel/Status.hpp"
#include "kernel/Thread.hpp"

namespace BoobOS {

// 64-level FIFO real-time scheduler (63 = highest, 0 = idle).
// Uses two 32-bit readiness bitmaps (`ready_hi_` for 32..63, `ready_lo_` for 0..31)
// so ARMv7-A selects the highest ready queue in O(1) via a single CLZ instruction
// without ever passing 0 to std::countl_zero.
class Dispatcher {
public:
    Dispatcher() noexcept = default;

    Dispatcher(const Dispatcher&) = delete;
    Dispatcher& operator=(const Dispatcher&) = delete;

    // Non-owning. Reset before registered TCBs or their queues go out of scope.
    // Only valid while scheduling and IRQ delivery are stopped.
    void reset() noexcept;

    // Register a Dead thread as Ready at `priority` and enqueue it at the tail
    // of that priority's FIFO queue.
    [[nodiscard]] Status add_thread(Thread& thread, uint8_t priority) noexcept;

    // Start scheduling by picking the highest-priority Ready thread as Running.
    Thread* start() noexcept;

    // Detach a registered blocked thread from wait/timer queues, then enqueue it.
    // Marks `need_resched_` if `thread.effective_priority > current_->effective_priority`.
    [[nodiscard]] Status make_ready(Thread& thread) noexcept;

    // Voluntary yield: moves `current_` to the tail of its priority queue and
    // dispatches the head of the highest non-empty ready queue.
    Thread* yield() noexcept;

    // Preemption (e.g. from IRQ or higher-priority wakeup): keeps `current_`
    // at the FRONT of its own priority queue (preserving its FIFO position)
    // and dispatches the highest-priority ready thread.
    Thread* preempt() noexcept;

    // Block `current_` into `blocked_state` (must not be Dead/Ready/Running)
    // and dispatch the next ready thread.
    Thread* block_current(ThreadState blocked_state, const void* blocked_on = nullptr) noexcept;

    // Mark `current_` as Dead and dispatch the next ready thread.
    // Caller must not free `current_`'s stack until context switch leaves it.
    Thread* exit_current() noexcept;

    // Change a thread's effective priority (base or inherited).
    // Reorders a linked wait node or ready queue and sets `need_resched_` if a
    // higher-priority thread is now ready than `current_`.
    [[nodiscard]] Status set_effective_priority(Thread& thread, uint8_t new_priority) noexcept;

    // Returns the highest priority level [0..63] with at least one Ready thread,
    // or -1 if all ready queues are empty.
    int32_t highest_ready_priority() const noexcept;

    Thread* current() const noexcept { return current_; }
    bool need_resched() const noexcept { return need_resched_; }
    bool registered(const Thread& t) const noexcept { return registry_.contains(t); }
    // Only after protocol-specific cancellation, while the kernel is serialized.
    [[nodiscard]] Status retire(Thread& thread) noexcept;
    uint32_t registered_count() const noexcept { return registry_.size(); }
    uint32_t ready_count() const noexcept { return ready_count_; }
    uint32_t ready_count_at(uint8_t prio) const noexcept {
        return (prio < kNumPriorities) ? queues_[prio].size() : 0u;
    }

    // Full structural invariant verification for host & debug tests.
    bool verify_invariants() const noexcept;

private:
    friend class IpcKernel;  // Cross-check all blocked TCBs in verify_invariants().
    using ReadyQueue = IntrusiveList<Thread, &Thread::ready_link>;

    void enqueue_tail(Thread& thread) noexcept;
    void enqueue_front(Thread& thread) noexcept;
    void dequeue_ready(Thread& thread) noexcept;
    void set_bit(uint8_t prio) noexcept;
    void clear_bit(uint8_t prio) noexcept;
    Thread* dispatch_highest() noexcept;
    void update_resched_flag() noexcept;

    IntrusiveList<Thread, &Thread::registry_link> registry_{};
    std::array<ReadyQueue, kNumPriorities> queues_{};
    uint32_t ready_lo_ = 0u;  // priorities 0..31
    uint32_t ready_hi_ = 0u;  // priorities 32..63
    uint32_t ready_count_ = 0u;
    Thread* current_ = nullptr;
    bool need_resched_ = false;
};

}  // namespace BoobOS
