#include <cstdio>
#include <cstdlib>
#include <type_traits>

#include "kernel/Dispatcher.hpp"

#define CHECK(cond) do { if (!(cond)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); std::exit(1); \
} } while (0)

namespace {
using namespace BoobOS;

void test_foreign_dispatcher_and_reset() {
    Thread a{}, b{}, c{};
    Dispatcher d, other;
    CHECK(d.add_thread(a, 10) == Status::Ok);
    CHECK(other.set_effective_priority(a, 20) == Status::NotFound);
    CHECK(other.set_effective_priority(a, 10) == Status::NotFound);
    CHECK(other.ready_count_at(10) == 0 && d.ready_count_at(10) == 1);
    CHECK(d.start() == &a);
    CHECK(other.set_effective_priority(a, 20) == Status::NotFound);
    CHECK(d.block_current(static_cast<ThreadState>(255)) == &a);
    CHECK(d.block_current(ThreadState::BlockedReceive, &other) == nullptr);
    CHECK(other.make_ready(a) == Status::NotFound);
    CHECK(other.verify_invariants() && d.verify_invariants());
    CHECK(d.add_thread(b, 25) == Status::Ok);
    CHECK(d.add_thread(c, 5) == Status::Ok);
    CHECK(d.start() == &b && d.registered_count() == 3);

    PrilList waits;
    RawIntrusiveList timers;
    CHECK(a.wait_link.priority == a.effective_priority);
    CHECK(waits.insert(a.wait_link) == Status::Ok);
    CHECK(timers.push_back(a.timer_link) == Status::Ok);
    a.deadline_us = 42;
    d.reset();
    CHECK(!d.current() && !d.need_resched() && d.ready_count() == 0);
    CHECK(d.registered_count() == 0 && d.verify_invariants());
    CHECK(waits.empty() && timers.empty() && !a.blocked_on && !a.deadline_us);
    d.reset();
    for (auto* t : {&a, &b, &c}) {
        CHECK(t->state == ThreadState::Dead);
        CHECK(d.make_ready(*t) == Status::NotFound);
        CHECK(other.add_thread(*t, 5) == Status::Ok);
    }
    CHECK(other.start() == &a);
    CHECK(other.exit_current() == &b);
    CHECK(d.add_thread(a, 0) == Status::Ok);
    CHECK(d.verify_invariants() && other.verify_invariants());
    d.reset();
    other.reset();
}

void test_wait_priority_and_wake() {
    Thread a{};
    Dispatcher d;
    PrilList waits;
    PrilNode pulse;
    pulse.type = PrilType::Pulse;
    pulse.priority = 30;
    IntrusiveList<Thread, &Thread::timer_link> timers;
    CHECK(d.add_thread(a, 5) == Status::Ok);
    CHECK(d.start() == &a);
    CHECK(d.block_current(ThreadState::BlockedSend, &waits) == nullptr);
    CHECK(a.wait_link.priority == 5);
    CHECK(waits.insert(a.wait_link) == Status::Ok);
    CHECK(waits.insert(pulse) == Status::Ok);
    CHECK(timers.push_back(a) == Status::Ok);
    CHECK(waits.front() == &pulse);
    Dispatcher foreign;
    CHECK(foreign.set_effective_priority(a, 50) == Status::NotFound);
    CHECK(foreign.make_ready(a) == Status::NotFound);
    CHECK(timers.front() == &a && waits.front() == &pulse && a.effective_priority == 5);
    CHECK(d.set_effective_priority(a, 50) == Status::Ok);
    CHECK(waits.front() == &a.wait_link && timers.front() == &a);
    CHECK(waits.verify_invariants() && d.verify_invariants());
    CHECK(d.make_ready(a) == Status::Ok);
    CHECK(d.make_ready(a) == Status::Busy);
    CHECK(timers.empty() && waits.pop_front() == &pulse && waits.empty());
    CHECK(d.need_resched() && d.preempt() == &a);
    CHECK(!a.blocked_on && d.verify_invariants());
    d.reset();
}

void test_list_ownership() {
    static_assert(!std::is_copy_constructible_v<Thread>);
    RawIntrusiveList a, b;
    LinkNode n;
    CHECK(a.push_front(n) == Status::Ok);
    CHECK(a.push_back(n) == Status::Busy);
    CHECK(b.push_front(n) == Status::Busy);
    CHECK(b.remove(n) == Status::NotFound);
    CHECK(a.verify_invariants() && b.verify_invariants());
    CHECK(a.pop_front() == &n && !n.owner);
    CHECK(b.push_back(n) == Status::Ok);
    CHECK(b.remove(n) == Status::Ok);
    CHECK(b.remove(n) == Status::NotFound);
    PrilList x, y;
    PrilNode p;
    CHECK(x.insert(p) == Status::Ok);
    CHECK(x.insert(p) == Status::Busy);
    CHECK(y.insert(p) == Status::Busy);
    CHECK(y.remove(p) == Status::NotFound);
    CHECK(x.verify_invariants() && y.verify_invariants());
    CHECK(x.pop_front() == &p && !p.owner);
    CHECK(y.insert(p) == Status::Ok && y.remove(p) == Status::Ok);
}

void test_result() {
    const Result<int> bad(Status::Ok);
    CHECK(!bad && bad.status() == Status::InvalidArg && !bad.try_value());
    const Result<int> empty(Status::Busy);
    CHECK(!empty && empty.status() == Status::Busy && !empty.try_value());
    Result<int> value(5);
    CHECK(value && value.status() == Status::Ok && value.value() == 5);
    value.value() = 6;
    CHECK(*value.try_value() == 6);
    struct NonDefault { explicit NonDefault(int) {} };
    CHECK(!Result<NonDefault>(Status::NotFound));
}
}  // namespace

int main() {
    test_foreign_dispatcher_and_reset();
    test_wait_priority_and_wake();
    test_list_ownership();
    test_result();
    std::puts("test_regressions: PASS");
}
