#include <array>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "kernel/Dispatcher.hpp"

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                         \
        }                                                                         \
    } while (0)

namespace {

using namespace BoobOS;

void test_bitmap_boundaries() {
    Dispatcher d;
    CHECK(d.highest_ready_priority() == -1);
    CHECK(d.start() == nullptr);
    CHECK(d.verify_invariants());

    Thread t0{}, t31{}, t32{}, t63{};
    t0.tid = 1;  t31.tid = 2;  t32.tid = 3;  t63.tid = 4;

    // Out-of-range priority rejected
    CHECK(d.add_thread(t0, 64) == Status::InvalidArg);

    CHECK(d.add_thread(t0, 0) == Status::Ok);
    CHECK(d.highest_ready_priority() == 0);
    CHECK(d.add_thread(t31, 31) == Status::Ok);
    CHECK(d.highest_ready_priority() == 31);
    CHECK(d.add_thread(t32, 32) == Status::Ok);
    CHECK(d.highest_ready_priority() == 32);
    CHECK(d.add_thread(t63, 63) == Status::Ok);
    CHECK(d.highest_ready_priority() == 63);
    CHECK(d.verify_invariants());

    CHECK(d.start() == &t63);
    CHECK(d.highest_ready_priority() == 32);
    CHECK(d.exit_current() == &t32);
    CHECK(d.highest_ready_priority() == 31);
    CHECK(d.exit_current() == &t31);
    CHECK(d.highest_ready_priority() == 0);
    CHECK(d.exit_current() == &t0);
    CHECK(d.highest_ready_priority() == -1);
    CHECK(d.exit_current() == nullptr);
    CHECK(d.verify_invariants());
}

void test_fifo_yield_and_preempt_preserves_place() {
    Dispatcher d;
    Thread a{}, b{}, c{}, hi{};
    a.tid = 1; b.tid = 2; c.tid = 3; hi.tid = 4;

    CHECK(d.add_thread(a, 10) == Status::Ok);
    CHECK(d.add_thread(b, 10) == Status::Ok);
    CHECK(d.add_thread(c, 10) == Status::Ok);

    // FIFO order: a -> b -> c -> a on yield()
    CHECK(d.start() == &a);
    CHECK(d.yield() == &b);
    CHECK(d.yield() == &c);
    CHECK(d.yield() == &a);
    CHECK(d.verify_invariants());

    // High-priority thread becomes ready while `a` is running:
    // preempt() must place `a` back at the FRONT of prio 10 (ahead of b and c).
    CHECK(d.add_thread(hi, 50) == Status::Ok);
    CHECK(d.need_resched());
    CHECK(d.preempt() == &hi);
    CHECK(!d.need_resched());
    CHECK(d.verify_invariants());

    // High-priority thread yields to itself when alone at prio 50 (starves prio 10).
    CHECK(d.yield() == &hi);

    // Once `hi` blocks, `a` (NOT `b`) must resume first!
    CHECK(d.block_current(ThreadState::BlockedSleep) == &a);
    CHECK(d.verify_invariants());

    // Now yield moves `a` to tail -> `b` runs.
    CHECK(d.yield() == &b);
    CHECK(d.verify_invariants());
}

void test_priority_change_and_simultaneous_wakeup() {
    Dispatcher d;
    Thread idle{}, low{}, mid{}, high{};
    idle.tid = 0; low.tid = 1; mid.tid = 2; high.tid = 3;

    CHECK(d.add_thread(idle, 0) == Status::Ok);
    CHECK(d.add_thread(low, 5) == Status::Ok);
    CHECK(d.start() == &low);

    // Block `low`, start `idle`, then wake `mid` and `high` simultaneously.
    CHECK(d.block_current(ThreadState::BlockedReceive) == &idle);
    CHECK(d.add_thread(mid, 20) == Status::Ok);
    CHECK(d.add_thread(high, 40) == Status::Ok);
    CHECK(d.need_resched());
    CHECK(d.preempt() == &high);

    // Demote `high` below `mid` -> resched needed, preempt switches to `mid`.
    CHECK(d.set_effective_priority(high, 10) == Status::Ok);
    CHECK(d.need_resched());
    CHECK(d.preempt() == &mid);

    // Promote `low` (while blocked) and wake it -> preempts `mid`.
    CHECK(d.set_effective_priority(low, 60) == Status::Ok);
    CHECK(d.make_ready(low) == Status::Ok);
    CHECK(d.need_resched());
    CHECK(d.preempt() == &low);
    CHECK(d.verify_invariants());
}

void test_seeded_fuzz_invariants() {
    constexpr uint32_t kSeed = 0xB00B0501u;
    constexpr uint32_t kSteps = 50000u;
    constexpr size_t kThreads = 16u;

    Dispatcher d;
    std::array<Thread, kThreads> threads{};
    for (size_t i = 0; i < kThreads; ++i) {
        threads[i].tid = static_cast<uint32_t>(i + 1u);
    }

    // Thread 0 is always-runnable idle thread at priority 0.
    CHECK(d.add_thread(threads[0], 0) == Status::Ok);
    for (size_t i = 1; i < kThreads; ++i) {
        CHECK(d.add_thread(threads[i], static_cast<uint8_t>((i * 4u) % 64u)) == Status::Ok);
    }
    CHECK(d.start() != nullptr);
    CHECK(d.verify_invariants());

    std::mt19937 rng(kSeed);
    for (uint32_t step = 0; step < kSteps; ++step) {
        const uint32_t op = rng() % 6u;
        const size_t idx = 1u + (rng() % (kThreads - 1u));
        Thread& t = threads[idx];

        switch (op) {
            case 0:  // yield
                (void)d.yield();
                break;
            case 1:  // preempt if needed
                (void)d.preempt();
                break;
            case 2:  // block current (never block idle thread 0)
                if (d.current() != nullptr && d.current() != &threads[0]) {
                    (void)d.block_current(ThreadState::BlockedSleep);
                }
                break;
            case 3:  // wake a blocked thread
                if (t.state == ThreadState::BlockedSleep) {
                    CHECK(d.make_ready(t) == Status::Ok);
                }
                break;
            case 4:  // change effective priority of a non-idle thread
                if (t.state != ThreadState::Dead) {
                    const uint8_t new_p = static_cast<uint8_t>(1u + (rng() % 63u));
                    CHECK(d.set_effective_priority(t, new_p) == Status::Ok);
                }
                break;
            case 5:  // exit current (non-idle) or respawn dead thread
                if (t.state == ThreadState::Dead) {
                    const uint8_t new_p = static_cast<uint8_t>(1u + (rng() % 63u));
                    CHECK(d.add_thread(t, new_p) == Status::Ok);
                } else if (d.current() != nullptr && d.current() != &threads[0]) {
                    (void)d.exit_current();
                }
                break;
        }
        CHECK(d.current() != nullptr);  // idle thread guarantees system never stalls
        CHECK(d.verify_invariants());
    }
}

}  // namespace

int main() {
    test_bitmap_boundaries();
    test_fifo_yield_and_preempt_preserves_place();
    test_priority_change_and_simultaneous_wakeup();
    test_seeded_fuzz_invariants();
    std::printf("test_dispatcher: PASS\n");
    return 0;
}
