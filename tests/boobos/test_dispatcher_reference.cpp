// Independent host oracle. No bitmaps, intrusive links or scheduler helpers.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>

#include "kernel/Dispatcher.hpp"

namespace {
using namespace BoobOS;
constexpr int kThreads = 24;
constexpr int kLevels = 64;
constexpr unsigned kSteps = 50000;
static_assert(kLevels == kNumPriorities);

struct Model {
    std::array<std::deque<int>, kLevels> queues{};
    std::array<int, kThreads> priority{};
    std::array<ThreadState, kThreads> state{};
    int running = -1;

    int highest() const {
        for (int p = kLevels - 1; p >= 0; --p) {
            if (!queues[p].empty()) return p;
        }
        return -1;
    }

    bool should_preempt() const {
        return highest() > (running < 0 ? -1 : priority[running]);
    }

    void ready(int id, bool front = false) {
        auto& q = queues[priority[id]];
        if (front) q.push_front(id);
        else q.push_back(id);
        state[id] = ThreadState::Ready;
    }

    void pick() {
        const int p = highest();
        running = -1;
        if (p < 0) return;
        running = queues[p].front();
        queues[p].pop_front();
        state[running] = ThreadState::Running;
    }

    void change_priority(int id, int p) {
        if (p == priority[id]) return;
        if (state[id] == ThreadState::Ready) {
            auto& q = queues[priority[id]];
            const auto pos = std::find(q.begin(), q.end(), id);
            if (pos == q.end()) std::abort();
            q.erase(pos);
            queues[p].push_back(id);
        }
        priority[id] = p;
    }
};

#define CHECK(cond) do { if (!(cond)) { \
    std::fprintf(stderr, "seed=%u step=%u op=%u id=%d priority=%u line=%d: %s\n", \
                 seed, step, op, id, static_cast<unsigned>(p), __LINE__, #cond); std::exit(1); \
} } while (0)

void compare(unsigned seed) {
    Model m;
    std::array<Thread, kThreads> threads{};
    Dispatcher d;
    std::mt19937 rng(seed);
    for (unsigned step = 0; step < kSteps; ++step) {
        const int id = static_cast<int>(rng() % kThreads);
        const auto p = static_cast<uint8_t>(rng() % kLevels);
        const unsigned op = static_cast<unsigned>(rng() % 7u);
        Thread& t = threads[id];
        switch (op) {
        case 0:
            if (m.state[id] == ThreadState::Dead) {
                CHECK(d.add_thread(t, p) == Status::Ok);
                m.priority[id] = p;
                m.ready(id);
            } else {
                CHECK(d.add_thread(t, p) == Status::Busy);
            }
            break;
        case 1:
            d.yield();
            if (m.running >= 0) m.ready(m.running);
            m.pick();
            break;
        case 2:
            d.preempt();
            if (m.should_preempt()) {
                if (m.running >= 0) m.ready(m.running, true);
                m.pick();
            }
            break;
        case 3:
            d.block_current(ThreadState::BlockedSleep);
            if (m.running >= 0) {
                m.state[m.running] = ThreadState::BlockedSleep;
                m.pick();
            }
            break;
        case 4:
            if (m.state[id] == ThreadState::BlockedSleep) {
                CHECK(d.make_ready(t) == Status::Ok);
                m.ready(id);
            }
            break;
        case 5:
            d.exit_current();
            if (m.running >= 0) {
                m.state[m.running] = ThreadState::Dead;
                m.pick();
            }
            break;
        case 6:
            if (m.state[id] != ThreadState::Dead) {
                CHECK(d.set_effective_priority(t, p) == Status::Ok);
                m.change_priority(id, p);
            }
            break;
        }

        CHECK(d.current() == (m.running < 0 ? nullptr : &threads[m.running]));
        CHECK(d.highest_ready_priority() == m.highest());
        CHECK(d.need_resched() == m.should_preempt());
        uint32_t registered = 0;
        for (int i = 0; i < kThreads; ++i) {
            CHECK(threads[i].state == m.state[i]);
            CHECK(threads[i].effective_priority == m.priority[i]);
            if (m.state[i] != ThreadState::Dead) ++registered;
        }
        CHECK(d.registered_count() == registered);
        for (int level = 0; level < kLevels; ++level) {
            CHECK(d.ready_count_at(static_cast<uint8_t>(level)) == m.queues[level].size());
        }
        CHECK(d.verify_invariants());
    }
    d.reset();
}
}  // namespace

int main() {
    for (unsigned seed = 0; seed < 10; ++seed) compare(seed);
    std::puts("std::deque reference: 10 seeds x 50000 steps PASS");
}
