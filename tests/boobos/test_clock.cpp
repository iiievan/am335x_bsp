#include <cstdio>
#include <cstdlib>

#include "kernel/Clock.hpp"

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                         \
        }                                                                         \
    } while (0)

namespace {

using namespace BoobOS;

void test_virtual_clock_monotonic_and_overflow() {
    VirtualClock clk;
    CHECK(clk.now_us() == 0u);
    CHECK(clk.advance_to(1000u) == Status::Ok);
    CHECK(clk.now_us() == 1000u);
    CHECK(clk.advance_to(999u) == Status::InvalidArg);  // backward rejected
    CHECK(clk.now_us() == 1000u);
    CHECK(clk.advance_by(500u) == Status::Ok);
    CHECK(clk.now_us() == 1500u);
    CHECK(clk.advance_by(UINT64_MAX) == Status::InvalidArg);  // overflow rejected
    CHECK(clk.now_us() == 1500u);
}

void test_timer_queue_ordering_and_equal_deadlines() {
    TimerQueue q;
    Thread t1{}, t2{}, t3{}, t4{};
    t1.tid = 1; t2.tid = 2; t3.tid = 3; t4.tid = 4;

    CHECK(q.empty());
    CHECK(q.next_deadline_us() == kNoDeadline);
    CHECK(q.arm(t1, kNoDeadline) == Status::InvalidArg);

    // Out-of-order arming + equal deadline FIFO (t2 before t4 at 200)
    CHECK(q.arm(t1, 500u) == Status::Ok);
    CHECK(q.arm(t2, 200u) == Status::Ok);
    CHECK(q.arm(t3, 100u) == Status::Ok);
    CHECK(q.arm(t4, 200u) == Status::Ok);
    CHECK(q.arm(t2, 300u) == Status::Busy);  // double arm rejected
    CHECK(q.size() == 4u);
    CHECK(q.next_deadline_us() == 100u);
    CHECK(q.verify_invariants());

    // Cancel before expiry
    CHECK(q.cancel(t3) == Status::Ok);
    CHECK(q.cancel(t3) == Status::NotFound);  // double cancel rejected
    CHECK(q.next_deadline_us() == 200u);
    CHECK(q.verify_invariants());

    // Not yet expired at 199
    CHECK(q.pop_expired(199u) == nullptr);

    // Exact deadline 200: t2 then t4 (FIFO), no third wakeup
    CHECK(q.pop_expired(200u) == &t2);
    CHECK(q.pop_expired(200u) == &t4);
    CHECK(q.pop_expired(200u) == nullptr);
    CHECK(q.next_deadline_us() == 500u);
    CHECK(q.verify_invariants());

    // Already-past deadline (now = 1000 > 500)
    CHECK(q.pop_expired(1000u) == &t1);
    CHECK(q.pop_expired(1000u) == nullptr);
    CHECK(q.empty());
    CHECK(q.verify_invariants());
}

}  // namespace

int main() {
    test_virtual_clock_monotonic_and_overflow();
    test_timer_queue_ordering_and_equal_deadlines();
    std::printf("test_clock: PASS\n");
    return 0;
}
