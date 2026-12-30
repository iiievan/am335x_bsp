#pragma once

// Executable IPC specification. Only the public status vocabulary is shared.
// No Thread, Dispatcher, IpcKernel, kernel clock, intrusive lists or handles.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <vector>
#include "kernel/Status.hpp"

namespace ipc_ref {
using BoobOS::Status;
constexpr int kActors = 52;
constexpr int kPorts = 36;
constexpr int kAbsent = -1;
constexpr int kClosed = -2;
using Bytes = std::vector<uint8_t>;

enum class Wait { Run, Send, Reply, Receive };
enum class Op { Create, Close, Attach, Detach, Send, Receive, Reply, Pulse, Advance, OldReply };

struct Signal {
    unsigned priority = 0;
    int code = 0;
    unsigned value = 0;
    int id = 0;
    unsigned count = 1;
    bool matches(const Signal& b) const {
        return priority == b.priority && code == b.code && value == b.value && id == b.id;
    }
};

struct Action {
    Op op;
    int actor;
    int port;
    uint64_t time = 0; // Absolute deadline, or absolute clock for Advance.
    Bytes bytes{};
    Signal signal{};
    bool reserved = false;
    Status answer = Status::Ok;
    Action(Op kind, int who = 0, int slot = 0) : op(kind), actor(who), port(slot) {}
};

struct Event {
    enum class Kind { None, Message, Pulse, Closed, TimedOut };
    Kind kind = Kind::None;
    Bytes bytes{};
    Signal signal{};
};

struct Actor {
    unsigned base = 0, effective = 0;
    bool open = false;
    unsigned cancellations = 0;
    Wait wait = Wait::Run;
    int target = kAbsent; // One outgoing edge per synchronous caller.
    uint64_t deadline = 0, armed = 0, order = 0;
    Bytes request{};
    Event event{};
    Status result = Status::NotFound;
    Bytes response{};
};

struct QueuedPulse {
    int server;
    Signal signal;
    uint64_t order;
};

struct Model {
    const int n;
    std::array<Actor, kActors> a{};
    std::array<int, kPorts> ports{};
    std::vector<QueuedPulse> pulses;
    uint64_t now = 0, serial = 0;
    unsigned fired = 0;
    unsigned accepted = 0, completed = 0;

    explicit Model(int size) : n(size) { ports.fill(kAbsent); }

    int active(int server) const {
        for (int i = 0; i < n; ++i)
            if (a[i].target == server && a[i].wait == Wait::Reply) return i;
        return kAbsent;
    }

    unsigned channels() const {
        unsigned count = 0;
        for (int i = 0; i < n; ++i) if (a[i].open) ++count;
        return count;
    }
    unsigned connections() const {
        return static_cast<unsigned>(std::count_if(ports.begin(), ports.end(),
            [](int dest) { return dest != kAbsent; }));
    }
    unsigned transactions() const {
        unsigned count = 0;
        for (int i = 0; i < n; ++i) if (a[i].target >= 0) ++count;
        return count;
    }

    // Rebuild the least fixed point from base priorities and the entire
    // dependency graph. This also removes expired donations from every hop.
    void resolve() {
        std::array<unsigned, kActors> p{};
        for (int i = 0; i < n; ++i) p[i] = a[i].base;
        for (const auto& q : pulses)
            p[q.server] = std::max(p[q.server], q.signal.priority);
        for (int pass = 0; pass < n; ++pass) {
            bool changed = false;
            for (int i = 0; i < n; ++i) {
                const int dest = a[i].target;
                if (dest >= 0 && p[i] > p[dest]) {
                    p[dest] = p[i];
                    changed = true;
                }
            }
            if (!changed) break;
        }
        for (int i = 0; i < n; ++i) {
            if (a[i].wait == Wait::Send && p[i] != a[i].effective)
                a[i].order = ++serial; // Rejoin at the end of the new priority.
            a[i].effective = p[i];
        }
    }

    void finish(int client, Status result, const Bytes& data = {}) {
        auto& t = a[client];
        t.wait = Wait::Run;
        t.target = kAbsent;
        t.deadline = 0;
        t.result = result;
        t.response = data;
        ++completed;
    }

    void deliver(int s, int client) {
        a[s].wait = Wait::Run;
        a[s].deadline = 0;
        a[s].event.kind = Event::Kind::Message;
        a[s].event.bytes = a[client].request;
        a[client].wait = Wait::Reply;
    }

    void signal(int s, const Signal& data) {
        a[s].wait = Wait::Run;
        a[s].deadline = 0;
        a[s].event.kind = Event::Kind::Pulse;
        a[s].event.signal = data;
    }

    // Select the maximum priority and then minimum sequence number by scan.
    // Queued senders and pulses compete in a single FIFO within each level.
    Status receive(int s, uint64_t deadline) {
        if (!a[s].open) return Status::Closed;
        if (active(s) >= 0) return Status::Busy;
        if (deadline && deadline <= now) return Status::TimedOut;
        int client = kAbsent;
        auto pulse = pulses.end();
        unsigned best = 0;
        uint64_t first = UINT64_MAX;
        auto better = [&](unsigned p, uint64_t seq) {
            if (p < best || (p == best && seq >= first)) return false;
            best = p;
            first = seq;
            return true;
        };
        for (int i = 0; i < n; ++i)
            if (a[i].target == s && better(a[i].effective, a[i].order)) client = i;
        for (auto it = pulses.begin(); it != pulses.end(); ++it)
            if (it->server == s && better(it->signal.priority, it->order)) pulse = it;
        if (pulse != pulses.end()) {
            signal(s, pulse->signal);
            pulses.erase(pulse);
        } else if (client >= 0) {
            deliver(s, client);
        } else {
            a[s].wait = Wait::Receive;
            a[s].deadline = deadline;
            a[s].armed = ++serial;
            return Status::Again;
        }
        return Status::Ok;
    }

    void advance(uint64_t time) {
        now = time;
        fired = 0;
        for (;;) {
            int next = kAbsent;
            for (int i = 0; i < n; ++i) {
                if (!a[i].deadline || a[i].deadline > now) continue;
                if (next < 0 || a[i].deadline < a[next].deadline ||
                    (a[i].deadline == a[next].deadline && a[i].armed < a[next].armed))
                    next = i;
            }
            if (next < 0) return;
            auto& t = a[next];
            if (t.wait == Wait::Receive) {
                t.event.kind = Event::Kind::TimedOut;
                t.deadline = 0;
                t.wait = Wait::Run;
            } else {
                if (t.wait == Wait::Reply) ++a[t.target].cancellations;
                finish(next, Status::TimedOut);
            }
            ++fired;
            resolve();
        }
    }

    Status apply(const Action& x) {
        const int id = x.actor;
        auto& t = a[id];
        auto& dest = ports[x.port];
        switch (x.op) {
        case Op::Create:
            if (t.open) return Status::Busy;
            if (channels() == 16) return Status::NoMem;
            t.open = true;
            t.cancellations = 0;
            return Status::Ok;
        case Op::Close:
            if (!t.open) return Status::Stale;
            t.open = false;
            t.cancellations = 0;
            if (t.wait == Wait::Receive) {
                t.event.kind = Event::Kind::Closed;
                t.wait = Wait::Run;
                t.deadline = 0;
            }
            for (int& slot : ports) if (slot == id) slot = kClosed;
            for (int i = 0; i < n; ++i)
                if (a[i].target == id) finish(i, Status::Closed);
            pulses.erase(std::remove_if(pulses.begin(), pulses.end(),
                [id](const QueuedPulse& q) { return q.server == id; }), pulses.end());
            return Status::Ok;
        case Op::Attach:
            if (!t.open) return Status::NotFound;
            if (connections() == 32) return Status::NoMem;
            dest = id;
            return Status::Ok;
        case Op::Detach:
            if (dest == kAbsent) return Status::InvalidArg;
            dest = kAbsent;
            return Status::Ok;
        case Op::Send:
            if (x.bytes.size() > 64) return Status::MsgSize;
            if (dest < 0) return dest == kAbsent ? Status::Stale : Status::Closed;
            for (int v = dest; v >= 0; v = a[v].target)
                if (v == id) return Status::Deadlock;
            if (x.time && x.time <= now) return Status::TimedOut;
            if (transactions() == 32) return Status::NoMem;
            t.wait = Wait::Send;
            t.target = dest;
            t.deadline = x.time;
            t.armed = t.order = ++serial;
            t.request = x.bytes;
            ++accepted;
            if (a[dest].wait == Wait::Receive) deliver(dest, id);
            return Status::Ok;
        case Op::Receive:
            return receive(id, x.time);
        case Op::OldReply:
            return Status::Stale;
        case Op::Reply:
            if (x.bytes.size() > 64) return Status::MsgSize;
            if (active(id) < 0) return Status::Stale;
            finish(active(id), x.answer, x.bytes);
            return Status::Ok;
        case Op::Pulse:
            if (x.signal.priority >= 64) return Status::InvalidArg;
            if (dest < 0) return dest == kAbsent ? Status::Stale : Status::Closed;
            if (a[dest].wait == Wait::Receive) {
                signal(dest, x.signal);
                return Status::Ok;
            }
            for (auto& q : pulses) {
                if (q.server == dest && q.signal.matches(x.signal)) {
                    if (q.signal.count < UINT32_MAX) ++q.signal.count;
                    return Status::Ok;
                }
            }
            if (pulses.size() >= (x.reserved ? 32u : 24u)) return Status::NoMem;
            pulses.push_back({dest, x.signal, ++serial});
            return Status::Ok;
        case Op::Advance:
            advance(x.time);
            return Status::Ok;
        }
        std::abort();
    }
};
}  // namespace ipc_ref
