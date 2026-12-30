#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "kernel/IntrusiveList.hpp"
#include "kernel/PrilList.hpp"

namespace BoobOS {

constexpr uint8_t kNumPriorities = 64u;
constexpr uint8_t kMinPriority = 0u;   // idle
constexpr uint8_t kMaxPriority = 63u;  // highest real-time priority

enum class ThreadState : uint8_t {
    Dead = 0,
    Ready,
    Running,
    BlockedSleep,
    BlockedSend,
    BlockedReply,
    BlockedReceive,
    BlockedMutex,
    BlockedCond,
};

// Thread Control Block (TCB).
// `saved_frame` is intentionally the first field (offset 0) so ARMv7-A ASM
// context-switch routines can dereference `Thread*` directly.
struct Thread {
    void* saved_frame = nullptr;

    uint32_t tid = 0u;
    uint32_t generation = 0u;
    const char* name = nullptr;

    uint8_t base_priority = 0u;
    uint8_t effective_priority = 0u;
    ThreadState state = ThreadState::Dead;
    uint8_t mutex_boost_priority = 0u;
    uint8_t flags = 0u;

    // Separate intrusive links: one primary state + dedicated links for ready,
    // wait (IPC/mutex/cond), and timer queues.
    LinkNode registry_link{};  // Registered until exit or dispatcher reset.
    LinkNode ready_link{};
    PrilNode wait_link{};
    LinkNode timer_link{};

    // Accounting & diagnostics (for pidin)
    uint64_t running_time_us = 0u;
    uint64_t deadline_us = 0u;
    std::uintptr_t stack_base = 0u;
    uint32_t stack_size = 0u;
    const void* blocked_on = nullptr;
};

static_assert(std::is_standard_layout_v<Thread>, "Thread must be standard-layout for ASM access");
static_assert(offsetof(Thread, saved_frame) == 0u, "saved_frame must remain at offset 0 of Thread");

}  // namespace BoobOS
