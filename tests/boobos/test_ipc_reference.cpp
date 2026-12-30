// Replay one stream: test_ipc_reference 0 (always runs directed cases first).
#include "IpcReference.hpp"
#include "kernel/Ipc.hpp"

#include <cstdio>
#include <cstdlib>
#include <random>

namespace {
using namespace ipc_ref;
using namespace BoobOS;

constexpr unsigned kSeeds = 10;
constexpr unsigned kSteps = 5000;
constexpr const char* names[] = {"create", "close", "attach", "detach", "send",
                                 "receive", "reply", "pulse", "advance", "old-reply"};

struct Counts {
    unsigned sends = 0, replies = 0, expired = 0, cycles = 0, nested = 0;
    unsigned pulses = 0, merges = 0, creates = 0, closes = 0, attaches = 0, detaches = 0;
};

#define CHECK(c) do { if (!(c)) fail(#c, __LINE__); } while (0)

struct Run {
    Model ref;
    std::array<Thread, kActors> threads{};
    Dispatcher disp;
    VirtualClock clock;
    TimerQueue timers;
    IpcKernel ipc{disp, clock, timers};
    std::array<ChannelHandle, kActors> channels{};
    std::array<ConnectHandle, kPorts> connections{};
    std::array<RcvId, kActors> current{}, retired{};
    const unsigned seed;
    Counts& counts;
    unsigned step = 0;
    Action last{Op::Create};
    int checking = -1;

    [[noreturn]] void fail(const char* what, int line) const {
        std::fprintf(stderr, "seed=%u step=%u op=%s actor=%d port=%d time=%llu bytes=%zu "
                     "checking=%d line=%d: %s\n", seed, step, names[static_cast<unsigned>(last.op)],
                     last.actor, last.port, static_cast<unsigned long long>(last.time),
                     last.bytes.size(), checking, line, what);
        std::exit(1);
    }

    Run(int n, unsigned initial, Counts& metrics) : ref(n), seed(initial), counts(metrics) {
        for (int i = 0; i < n; ++i) {
            const auto p = static_cast<uint8_t>(1 + (i * 7) % 60);
            ref.a[i].base = ref.a[i].effective = p;
            CHECK(disp.add_thread(threads[i], p) == Status::Ok);
        }
        disp.start();
    }

    // Test driver only. Select any runnable actor without changing its priority.
    // Park other runnable threads temporarily, then restore them before the call.
    void select_actor(int actor) {
        CHECK(ref.a[actor].wait == Wait::Run);
        std::array<Thread*, kActors> parked{};
        int count = 0;
        while (disp.current() != &threads[actor]) {
            CHECK(disp.current() && count < ref.n);
            parked[count++] = disp.current();
            disp.block_current(ThreadState::BlockedSleep);
        }
        while (count) CHECK(disp.make_ready(*parked[--count]) == Status::Ok);
    }

    Status execute(const Action& x, ReceiveEvent& out) {
        const int i = x.actor;
        auto& t = threads[i];
        auto& h = channels[i];
        auto& co = connections[x.port];
        switch (x.op) {
        case Op::Create: {
            auto r = ipc.channel_create(t);
            if (r.ok()) h = r.value();
            return r.status();
        }
        case Op::Close: return ipc.channel_destroy(t, h);
        case Op::Attach: {
            auto r = ipc.connect_attach(h);
            if (r.ok()) co = r.value();
            return r.status();
        }
        case Op::Detach: {
            const auto status = ipc.connect_detach(co);
            if (is_ok(status)) {
                CHECK(ipc.send_pulse(co, 1, 0, 0) == Status::Stale);
                co = {};
            }
            return status;
        }
        case Op::Send: return ipc.msg_send(t, co, x.bytes, x.time);
        case Op::Receive: return ipc.msg_receive(t, h, out, x.time);
        case Op::Reply: return ipc.msg_reply(t, current[i], x.answer, x.bytes);
        case Op::OldReply: return ipc.msg_reply(t, retired[i], Status::Ok);
        case Op::Pulse:
            return ipc.send_pulse(co, static_cast<uint8_t>(x.signal.priority),
                                  static_cast<int8_t>(x.signal.code), x.signal.value,
                                  x.signal.id, x.reserved);
        case Op::Advance:
            CHECK(clock.advance_to(x.time) == Status::Ok);
            CHECK(ipc.process_timeouts() == ref.fired);
            return Status::Ok;
        }
        std::abort();
    }

    void compare_event(int i, const ReceiveEvent& got) {
        using K = ReceiveEvent::Kind;
        auto& e = ref.a[i].event;
        switch (e.kind) {
        case Event::Kind::None: CHECK(got.kind == K::None); break;
        case Event::Kind::Message:
            CHECK(got.kind == K::Message && got.rcvid && !current[i]);
            CHECK(got.length == e.bytes.size());
            CHECK(std::equal(e.bytes.begin(), e.bytes.end(), got.payload.begin()));
            current[i] = got.rcvid;
            break;
        case Event::Kind::Pulse:
            CHECK(got.kind == K::Pulse && !got.rcvid);
            CHECK(got.pulse.priority == e.signal.priority && got.pulse.code == e.signal.code);
            CHECK(got.pulse.value == e.signal.value && got.pulse.id == e.signal.id);
            CHECK(got.pulse.count == e.signal.count);
            break;
        case Event::Kind::Closed: CHECK(got.kind == K::Closed); break;
        case Event::Kind::TimedOut: CHECK(got.kind == K::TimedOut); break;
        }
        e = {};
    }

    // Consume both mailboxes after each atomic action. Delayed consumption and
    // cancellation before the receiver runs are covered in test_ipc_lifecycle.
    void check_all(int immediate, const ReceiveEvent& out) {
        unsigned armed = 0;
        uint64_t first = 0;
        int highest = -1;
        for (int i = 0; i < ref.n; ++i) {
            checking = i;
            auto& t = threads[i];
            auto& a = ref.a[i];
            CHECK(t.base_priority == a.base && t.effective_priority == a.effective);
            switch (a.wait) {
            case Wait::Run:
                CHECK(t.state == (disp.current() == &t ? ThreadState::Running : ThreadState::Ready));
                highest = std::max(highest, static_cast<int>(a.effective));
                break;
            case Wait::Send: CHECK(t.state == ThreadState::BlockedSend); break;
            case Wait::Reply: CHECK(t.state == ThreadState::BlockedReply); break;
            case Wait::Receive: CHECK(t.state == ThreadState::BlockedReceive); break;
            }
            CHECK(t.wait_link.is_linked() == (a.wait == Wait::Send));
            CHECK(t.deadline_us == a.deadline && timers.contains(t) == (a.deadline != 0));
            if (a.deadline) {
                ++armed;
                if (!first || a.deadline < first) first = a.deadline;
            }
            CHECK(ipc.cancel_notifications(channels[i]) == a.cancellations);
            if (i == immediate) compare_event(i, out);
            compare_event(i, ipc.take_receive_result(t));
            if (current[i] && ref.active(i) < 0) {
                retired[i] = current[i];
                current[i] = {};
            }
            CHECK(static_cast<bool>(current[i]) == (ref.active(i) >= 0));
            const auto got = ipc.take_client_result(t);
            CHECK(got.status == a.result && got.length == a.response.size());
            CHECK(std::equal(a.response.begin(), a.response.end(), got.payload.begin()));
            if (a.result != Status::NotFound)
                CHECK(ipc.take_client_result(t).status == Status::NotFound);
            a.result = Status::NotFound;
            a.response.clear();
        }
        checking = -1;
        CHECK(clock.now_us() == ref.now && timers.size() == armed);
        CHECK(timers.next_deadline_us() == first);
        CHECK(ipc.channel_stats().used == ref.channels());
        CHECK(ipc.connection_stats().used == ref.connections());
        CHECK(ipc.message_stats().used == ref.transactions());
        CHECK(ipc.pulse_stats().used == ref.pulses.size());
        CHECK(ref.accepted == ref.completed + ref.transactions());
        CHECK(ipc.verify_invariants());
        Thread* next = disp.preempt();
        CHECK((next ? static_cast<int>(next->effective_priority) : -1) == highest);
    }

    Status run(const Action& x) {
        ++step;
        last = x;
        if (x.op == Op::Attach) CHECK(ref.ports[x.port] == kAbsent);
        if (x.op == Op::Send || x.op == Op::Receive || x.op == Op::Reply || x.op == Op::OldReply)
            select_actor(x.actor);
        const bool nested = ref.active(x.actor) >= 0;
        const auto before = ref.pulses.size();
        const auto expected = ref.apply(x);
        ref.resolve();
        ReceiveEvent out;
        const auto actual = execute(x, out);
        if (actual != expected) {
            std::fprintf(stderr, "expected=%d got=%d\n", static_cast<int>(expected),
                         static_cast<int>(actual));
            fail("status", __LINE__);
        }
        if (actual == Status::Deadlock) ++counts.cycles;
        if (is_ok(actual)) {
            switch (x.op) {
            case Op::Send: ++counts.sends; if (nested) ++counts.nested; break;
            case Op::Reply: ++counts.replies; break;
            case Op::Create: ++counts.creates; break;
            case Op::Close: ++counts.closes; break;
            case Op::Attach: ++counts.attaches; break;
            case Op::Detach: ++counts.detaches; break;
            case Op::Advance: counts.expired += ref.fired; break;
            case Op::Pulse:
                ++counts.pulses;
                if (before == ref.pulses.size() && ref.a[ref.ports[x.port]].event.kind == Event::Kind::None)
                    ++counts.merges;
                break;
            default: break;
            }
        }
        check_all(x.op == Op::Receive && is_ok(actual) ? x.actor : -1, out);
        return actual;
    }

    void drain() {
        for (int i = 0; i < ref.n; ++i)
            if (ref.a[i].open) run({Op::Close, i});
        for (int i = 0; i < kPorts; ++i)
            if (ref.ports[i] != kAbsent) run({Op::Detach, 0, i});
        CHECK(ref.accepted == ref.completed && !ref.transactions() && timers.empty());
        for (int i = 0; i < ref.n; ++i) CHECK(ref.a[i].wait == Wait::Run);
        ipc.reset();
        disp.reset();
    }
};
#undef CHECK

Action pulse(int port, unsigned priority, unsigned value, bool reserved = false) {
    Action x(Op::Pulse, 0, port);
    x.signal = {priority, -3, value, 7, 1};
    x.reserved = reserved;
    return x;
}

void capacity_test() {
    Counts stats;
    Run r(kActors, 10001, stats);
    for (int i = 0; i < 16; ++i) r.run({Op::Create, i});
    r.run({Op::Create, 16}); // channel pool full
    for (int i = 0; i < 32; ++i) r.run({Op::Attach, i % 16, i});
    r.run({Op::Attach, 0, 32}); // connection pool full
    for (int i = 16; i < 48; ++i) r.run({Op::Send, i, 0});
    r.run({Op::Send, 48, 0}); // message pool full
    for (unsigned i = 0; i < 24; ++i) r.run(pulse(1, i, i));
    r.run(pulse(1, 63, 99)); // ordinary quota exhausted
    r.run(pulse(1, 5, 5));   // identical still coalesces
    for (unsigned i = 24; i < 32; ++i) r.run(pulse(1, i, i, true));
    r.run(pulse(1, 63, 100, true)); // even the IRQ reserve is exhausted
    for (int i = 0; i < 32; ++i) r.run({Op::Receive, 1});
    r.run({Op::Receive, 0});
    r.run({Op::Reply, 0});
    r.run({Op::Send, 48, 0}); // slot recycled
    r.run({Op::Close, 0});
    r.run({Op::Create, 0});
    r.run({Op::Send, 48, 0}); // old connection still names the closed channel
    r.run({Op::Detach, 0, 0});
    r.run({Op::Attach, 0, 0});
    r.run({Op::Send, 48, 0});
    r.run({Op::Receive, 0});
    r.run({Op::OldReply, 0});
    r.run({Op::Reply, 0});
    r.drain();
}

void nested_test() {
    Counts stats;
    Run r(18, 10002, stats);
    for (int i = 0; i < 16; ++i) {
        r.run({Op::Create, i});
        r.run({Op::Attach, i, i});
    }
    // Sixteen servers. Actor 17 has priority 60. Propagate and unwind donations.
    Action send(Op::Send, 17, 0);
    send.time = 50;
    r.run(send);
    for (int i = 0; i < 16; ++i) {
        r.run({Op::Receive, i});
        if (i != 15) r.run({Op::Send, i, i + 1});
    }
    r.run({Op::Send, 15, 0}); // cycle through all servers
    Action tick(Op::Advance);
    tick.time = 50;
    r.run(tick);
    for (int i = 15; i >= 0; --i) r.run({Op::Reply, i});
    // Interleave equal-priority messages and pulses; test FIFO via distinct data.
    r.run(pulse(0, 53, 11));
    Action request(Op::Send, 16, 0);
    request.bytes = {1, 2, 3};
    r.run(request);
    r.run(pulse(0, 53, 12));
    r.run({Op::Receive, 0});
    r.run({Op::Receive, 0});
    r.run({Op::Reply, 0});
    r.run({Op::Receive, 0});
    r.drain();
}

// mt19937 output and modulo are deterministic across GCC and MSVC.
// Draw one argument per statement to avoid unspecified evaluation order.
void random_test(unsigned seed, Counts& stats) {
    constexpr int servers = 5;
    constexpr int slots = 10;
    Run r(12, seed, stats);
    std::mt19937 engine(seed);
    auto draw = [&](unsigned bound) { return static_cast<unsigned>(engine() % bound); };
    for (int i = 0; i < servers; ++i) {
        r.run({Op::Create, i});
        r.run({Op::Attach, i, i});
    }
    for (unsigned i = 0; i < kSteps; ++i) {
        const auto& m = r.ref;
        const unsigned op = draw(100);
        const int server = static_cast<int>(draw(servers));
        int port = static_cast<int>(draw(slots));
        const auto seek = [&](int index, int bound, auto permitted) {
            for (int j = 0; j < bound; ++j) {
                const int v = (index + j) % bound;
                if (permitted(v)) return v;
            }
            return -1;
        };
        const auto runnable = [&](int j) { return m.a[j].wait == Wait::Run; };
        Action x(Op::Advance);
        x.time = m.now + draw(7);
        if (op < 10) {
            x = Action(m.a[server].open && draw(4) != 0 ? Op::Close : Op::Create, server);
        } else if (op < 23) {
            if (m.ports[port] != kAbsent) x = Action(Op::Detach, 0, port);
            else x = Action(Op::Attach, server, port);
        } else if (op < 54) {
            if (draw(5)) {
                const int valid = seek(port, slots, [&](int j) { return m.ports[j] >= 0; });
                if (valid >= 0) port = valid;
            }
            if (op < 32) {
                const unsigned priority = draw(65);
                const unsigned value = draw(16);
                x = pulse(port, priority, value, draw(4) == 0);
                x.signal.id = static_cast<int>(draw(5));
                x.signal.code = static_cast<int>(draw(7)) - 3;
                if (!m.pulses.empty() && draw(5) == 0)
                    x.signal = m.pulses[draw(static_cast<unsigned>(m.pulses.size()))].signal;
                x.signal.count = 1; // Reuse the key, never the accumulated count.
            } else {
                const int client = seek(static_cast<int>(draw(12)), m.n, runnable);
                if (client >= 0) x = Action(Op::Send, client, port);
            }
        } else if (op < 86) {
            const int s = seek(server, servers, [&](int j) { return m.a[j].open && runnable(j); });
            if (s >= 0) {
                const bool reply = m.active(s) >= 0 && draw(5) != 0;
                x = Action(reply ? Op::Reply : Op::Receive, s);
                if (draw(16) == 0) x = Action(Op::OldReply, s);
            }
        }
        if (x.op == Op::Send || x.op == Op::Receive) {
            if (draw(4) != 0) x.time = m.now + draw(30);
        }
        if (x.op == Op::Send || x.op == Op::Reply) {
            const unsigned sizes[] = {0, 1, 4, 13, 64, 65};
            x.bytes.resize(sizes[draw(6)]);
            for (auto& b : x.bytes) b = static_cast<uint8_t>(draw(256));
            if (x.op == Op::Reply && draw(5) == 0) x.answer = Status::InvalidArg;
        }
        r.run(x);
    }
    r.drain();
}
}  // namespace

int main(int argc, char** argv) {
    Counts stats;
    capacity_test();
    nested_test();
    if (argc == 2) {
        random_test(static_cast<unsigned>(std::strtoul(argv[1], nullptr, 10)), stats);
    } else {
        for (unsigned seed = 0; seed < kSeeds; ++seed) random_test(seed, stats);
    }
    std::printf("Random IPC: create=%u close=%u attach=%u detach=%u send=%u reply=%u "
                "timeouts=%u cycles=%u nested=%u pulses=%u merged=%u\n",
                stats.creates, stats.closes, stats.attaches, stats.detaches, stats.sends,
                stats.replies, stats.expired, stats.cycles, stats.nested, stats.pulses, stats.merges);
    if (argc == 1 && (!stats.nested || !stats.expired || !stats.cycles || !stats.merges ||
                      !stats.replies || !stats.detaches || !stats.closes)) return 1;
    std::puts("IPC reference PASS");
}
