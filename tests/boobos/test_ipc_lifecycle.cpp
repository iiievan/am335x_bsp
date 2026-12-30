#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>

#include "kernel/Ipc.hpp"

#define CHECK(cond) do { if (!(cond)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); std::exit(1); \
} } while (0)

namespace {
using namespace BoobOS;
using Kind = ReceiveEvent::Kind;

struct Fixture {
    Thread server{}, client{};
    Dispatcher d;
    TimerQueue timers;
    VirtualClock clock;
    IpcKernel ipc{d, clock, timers};
    ChannelHandle channel;
    ConnectHandle co;
    explicit Fixture(bool server_first = false) {
        CHECK(d.add_thread(server, 5) == Status::Ok);
        if (server_first) CHECK(d.start() == &server);
        CHECK(d.add_thread(client, 50) == Status::Ok);
        if (!server_first) CHECK(d.start() == &client);
        channel = ipc.channel_create(server).value();
        co = ipc.connect_attach(channel).value();
    }
    void wait(uint64_t deadline = 0) {
        ReceiveEvent local;
        CHECK(ipc.msg_receive(server, channel, local, deadline) == Status::Again);
        CHECK(ipc.verify_invariants());
        CHECK(ipc.take_receive_result(server).kind == Kind::None);
    }
};

void timeout_no_late_reply() {
    Fixture f;
    ReceiveEvent rx;
    CHECK(f.ipc.msg_send(f.client, f.co, {}, 10) == Status::Ok);
    CHECK(f.ipc.msg_receive(f.server, f.channel, rx) == Status::Ok);
    const auto stale = rx.rcvid;
    CHECK(f.clock.advance_to(10) == Status::Ok);
    CHECK(f.ipc.process_timeouts() == 1);
    CHECK(f.ipc.message_stats().used == 0 && f.server.effective_priority == 5);
    f.wait();
    CHECK(f.ipc.msg_send(f.client, f.co, {}) == Status::Busy);
    CHECK(f.ipc.take_client_result(f.client).status == Status::TimedOut);
    CHECK(f.ipc.msg_send(f.client, f.co, {}) == Status::Ok);
    CHECK(f.d.preempt() == &f.server);
    rx = f.ipc.take_receive_result(f.server);
    CHECK(rx.kind == Kind::Message);
    CHECK(f.ipc.msg_reply(f.server, stale, Status::Ok) == Status::Stale);
    CHECK(f.ipc.msg_reply(f.server, rx.rcvid, Status::Ok) == Status::Ok);
    CHECK(f.ipc.verify_invariants());
}

void deferred_receive() {
    Fixture f(true);
    f.wait(5);
    CHECK(f.clock.advance_to(5) == Status::Ok);
    CHECK(f.ipc.process_timeouts() == 1);
    CHECK(f.ipc.take_receive_result(f.server).kind == Kind::TimedOut);
    CHECK(f.d.block_current(ThreadState::BlockedSleep) == &f.server);
    f.wait();
    CHECK(f.ipc.send_pulse(f.co, 10, 1, 123) == Status::Ok);
    CHECK(f.d.preempt() == &f.server);
    auto event = f.ipc.take_receive_result(f.server);
    CHECK(event.kind == Kind::Pulse && event.pulse.value == 123);
    CHECK(f.ipc.take_receive_result(f.server).kind == Kind::None);
    CHECK(f.d.make_ready(f.client) == Status::Ok);
    f.wait();
    CHECK(f.ipc.msg_send(f.client, f.co, {}, 9) == Status::Ok);
    CHECK(f.clock.advance_to(9) == Status::Ok);
    CHECK(f.ipc.process_timeouts() == 1);
    CHECK(f.ipc.take_receive_result(f.server).kind == Kind::Cancelled);
    CHECK(f.ipc.verify_invariants());
    CHECK(f.d.preempt() == &f.client);
    CHECK(f.d.block_current(ThreadState::BlockedSleep) == &f.server);
    f.wait(12);
    CHECK(f.ipc.channel_destroy(f.server, f.channel) == Status::Ok);
    CHECK(f.ipc.take_receive_result(f.server).kind == Kind::Closed);
    CHECK(f.timers.empty() && f.ipc.verify_invariants());
}

void reset_and_exit() {
    for (bool accept : {false, true}) {
        Fixture f;
        ReceiveEvent rx;
        CHECK(f.ipc.msg_send(f.client, f.co, {}, 20) == Status::Ok);
        if (accept) CHECK(f.ipc.msg_receive(f.server, f.channel, rx) == Status::Ok);
        CHECK(f.ipc.send_pulse(f.co, 55, 1, 2) == Status::Ok);
        f.ipc.reset();
        CHECK(f.client.state == ThreadState::Ready && !f.client.wait_link.is_linked());
        CHECK(!f.client.blocked_on && f.timers.empty() && f.server.effective_priority == 5);
        CHECK(!f.ipc.pulse_stats().used && !f.ipc.message_stats().used);
        CHECK(!f.ipc.connection_stats().used && !f.ipc.channel_stats().used);
        CHECK(f.ipc.verify_invariants());
    }
    Fixture f;
    CHECK(f.ipc.msg_send(f.client, f.co, {}, 30) == Status::Ok);
    ReceiveEvent rx;
    CHECK(f.ipc.msg_receive(f.server, f.channel, rx) == Status::Ok);
    f.ipc.on_thread_exit(f.client);
    CHECK(f.client.state == ThreadState::Dead && f.timers.empty());
    CHECK(f.ipc.message_stats().used == 0 && f.ipc.cancel_notifications(f.channel) == 1);
    CHECK(f.ipc.msg_reply(f.server, rx.rcvid, Status::Ok) == Status::Stale);
    CHECK(f.d.add_thread(f.client, 40) == Status::Ok);
    CHECK(f.d.preempt() == &f.client);
    CHECK(f.ipc.msg_send(f.client, f.co, {}, 40) == Status::Ok);
    f.ipc.on_thread_exit(f.server);
    CHECK(f.d.current() == &f.client && f.server.state == ThreadState::Dead);
    CHECK(f.ipc.take_client_result(f.client).status == Status::Closed);
    CHECK(f.ipc.connect_detach(f.co) == Status::Ok);
    CHECK(f.ipc.verify_invariants() && f.timers.empty());
}

void boundaries() {
    Fixture f;
    Dispatcher other;
    Thread foreign;
    CHECK(other.add_thread(foreign, 1) == Status::Ok);
    CHECK(f.ipc.channel_create(foreign).status() == Status::InvalidArg);
    CHECK(f.clock.advance_to(100) == Status::Ok);
    CHECK(f.ipc.msg_send(f.client, f.co, {}, 99) == Status::TimedOut);
    CHECK(f.ipc.msg_send(f.client, f.co, {}, 100) == Status::TimedOut);
    CHECK(!f.ipc.message_stats().used && f.d.current() == &f.client);
    CHECK(f.d.block_current(ThreadState::BlockedSleep) == &f.server);
    ReceiveEvent rx;
    CHECK(f.ipc.msg_receive(f.server, f.channel, rx, 100) == Status::TimedOut);
    CHECK(f.ipc.verify_invariants());
}

void many_clients() {
    Fixture f;
    std::array<Thread, kMaxMessages * 3> clients{};
    CHECK(f.d.block_current(ThreadState::BlockedSleep) == &f.server);
    for (auto& client : clients) {
        CHECK(f.d.add_thread(client, 10) == Status::Ok);
        CHECK(f.d.preempt() == &client);
        CHECK(f.ipc.msg_send(client, f.co, {}) == Status::Ok);
        ReceiveEvent rx;
        CHECK(f.ipc.msg_receive(f.server, f.channel, rx) == Status::Ok);
        CHECK(f.ipc.msg_reply(f.server, rx.rcvid, Status::Ok) == Status::Ok);
        CHECK(f.ipc.take_client_result(client).status == Status::Ok);
        CHECK(f.d.preempt() == &client);
        CHECK(f.d.block_current(ThreadState::BlockedSleep) == &f.server);
        CHECK(f.ipc.verify_invariants());
    }
    f.ipc.reset();
    f.d.reset();
}
// All six serialized orders at the same absolute timestamp.
void completion_permutations() {
    enum Action { Reply, Timeout, Close };
    std::array<Action, 3> actions{Reply, Timeout, Close};
    do {
        Fixture f;
        CHECK(f.ipc.msg_send(f.client, f.co, {}, 100) == Status::Ok);
        ReceiveEvent rx;
        CHECK(f.ipc.msg_receive(f.server, f.channel, rx) == Status::Ok);
        CHECK(f.clock.advance_to(100) == Status::Ok);
        for (const auto action : actions) {
            if (action == Reply) {
                const auto result = f.ipc.msg_reply(f.server, rx.rcvid, Status::Ok);
                CHECK(result == (actions.front() == Reply ? Status::Ok : Status::Stale));
            } else if (action == Timeout) {
                CHECK(f.ipc.process_timeouts() == (actions.front() == Timeout ? 1u : 0u));
            } else {
                CHECK(f.ipc.channel_destroy(f.server, f.channel) == Status::Ok);
            }
            CHECK(f.ipc.verify_invariants());
        }
        const Status expected = actions.front() == Reply ? Status::Ok :
                                actions.front() == Timeout ? Status::TimedOut : Status::Closed;
        CHECK(f.ipc.take_client_result(f.client).status == expected);
        CHECK(f.ipc.take_client_result(f.client).status == Status::NotFound);
        CHECK(f.d.ready_count() == 1 && f.timers.empty());
        CHECK(f.ipc.connect_detach(f.co) == Status::Ok);
        CHECK(f.ipc.message_stats().used == 0 && f.server.effective_priority == 5);
    } while (std::next_permutation(actions.begin(), actions.end()));
}

void transitive_cancel() {
    Fixture f;
    Thread urgent;
    auto upstream = f.ipc.channel_create(f.client).value();
    auto co = f.ipc.connect_attach(upstream).value();
    CHECK(f.ipc.msg_send(f.client, f.co, {}) == Status::Ok);
    CHECK(f.server.effective_priority == 50);
    CHECK(f.d.add_thread(urgent, 63) == Status::Ok);
    CHECK(f.d.preempt() == &urgent);
    CHECK(f.ipc.msg_send(urgent, co, {}, 42) == Status::Ok);
    CHECK(f.server.effective_priority == 63 && f.client.effective_priority == 63);
    CHECK(f.ipc.verify_invariants());
    CHECK(f.clock.advance_to(42) == Status::Ok && f.ipc.process_timeouts() == 1);
    CHECK(f.server.effective_priority == 50 && f.client.effective_priority == 50);
    CHECK(f.ipc.take_client_result(urgent).status == Status::TimedOut);
    CHECK(f.ipc.verify_invariants());
    f.ipc.reset();
    CHECK(f.server.effective_priority == 5);
    f.d.reset();
}

}  // namespace

int main() {
    timeout_no_late_reply();
    deferred_receive();
    reset_and_exit();
    boundaries();
    many_clients();
    completion_permutations();
    transitive_cancel();
    std::puts("IPC lifecycle PASS");
}
