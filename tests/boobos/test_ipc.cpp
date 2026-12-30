#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "kernel/Ipc.hpp"

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                         \
        }                                                                         \
    } while (0)

namespace {

using namespace BoobOS;

struct Env {
    Dispatcher disp{};
    VirtualClock clock{};
    TimerQueue timers{};
    IpcKernel ipc{disp, clock, timers};
    Thread idle{};

    Env() {
        idle.tid = 0;
        idle.name = "idle";
        CHECK(disp.add_thread(idle, 0) == Status::Ok);
    }

    void assert_all_pools_empty() const {
        CHECK(ipc.channel_stats().used == 0u);
        CHECK(ipc.connection_stats().used == 0u);
        CHECK(ipc.message_stats().used == 0u);
        CHECK(ipc.pulse_stats().used == 0u);
    }
};

void test_basic_send_receive_reply_and_msgsize() {
    Env e;
    Thread server{}, client{};
    server.tid = 1; client.tid = 2;
    CHECK(e.disp.add_thread(server, 20) == Status::Ok);
    CHECK(e.disp.add_thread(client, 10) == Status::Ok);
    CHECK(e.disp.start() == &server);

    auto ch_res = e.ipc.channel_create(server);
    CHECK(ch_res.ok());
    const ChannelHandle ch = ch_res.value();

    auto co_res = e.ipc.connect_attach(ch);
    CHECK(co_res.ok());
    const ConnectHandle co = co_res.value();

    // Server calls MsgReceive on empty channel -> blocks in RECEIVE_WAIT, client runs.
    ReceiveEvent rx{};
    CHECK(e.ipc.msg_receive(server, ch, rx) == Status::Again);
    CHECK(e.disp.current() == &client);
    CHECK(server.state == ThreadState::BlockedReceive);

    // Oversized message (> 64 B) rejected BEFORE any state change.
    std::array<uint8_t, 65> too_big{};
    CHECK(e.ipc.msg_send(client, co, too_big) == Status::MsgSize);
    CHECK(e.disp.current() == &client);
    CHECK(server.state == ThreadState::BlockedReceive);

    // Valid 8-byte message -> immediate rendezvous with waiting server.
    const std::array<uint8_t, 8> req = {1, 2, 3, 4, 5, 6, 7, 8};
    CHECK(e.ipc.msg_send(client, co, req) == Status::Ok);
    CHECK(client.state == ThreadState::BlockedReply);
    CHECK(e.disp.current() == &e.idle || e.disp.current() == &server);
    if (e.disp.current() != &server) {
        CHECK(e.disp.preempt() == &server);
    }
    rx = e.ipc.take_receive_result(server);
    CHECK(rx.kind == ReceiveEvent::Kind::Message);
    CHECK(rx.length == 8u);
    CHECK(std::memcmp(rx.payload.data(), req.data(), 8u) == 0);

    // Server replies with 64-byte payload.
    std::array<uint8_t, 64> rep{};
    for (uint8_t i = 0; i < 64u; ++i) rep[i] = static_cast<uint8_t>(0xA0u + i);
    CHECK(e.ipc.msg_reply(server, rx.rcvid, Status::Ok, rep) == Status::Ok);

    // Duplicate reply to same rcvid must fail Stale.
    CHECK(e.ipc.msg_reply(server, rx.rcvid, Status::Ok, rep) == Status::Stale);

    // Let client run and verify its reply payload.
    CHECK(e.disp.block_current(ThreadState::BlockedSleep) == &client);
    const ReplyResult res = e.ipc.take_client_result(client);
    CHECK(res.status == Status::Ok);
    CHECK(res.length == 64u);
    CHECK(std::memcmp(res.payload.data(), rep.data(), 64u) == 0);

    // 0-byte MsgSend is distinct from Pulse!
    CHECK(e.disp.make_ready(server) == Status::Ok);
    CHECK(e.disp.preempt() == &server);
    CHECK(e.ipc.msg_receive(server, ch, rx) == Status::Again);
    CHECK(e.disp.current() == &client);
    CHECK(e.ipc.msg_send(client, co, {}) == Status::Ok);
    CHECK(e.disp.preempt() == &server);
    rx = e.ipc.take_receive_result(server);
    CHECK(rx.kind == ReceiveEvent::Kind::Message);
    CHECK(rx.length == 0u);
    CHECK(static_cast<bool>(rx.rcvid));
    CHECK(e.ipc.msg_reply(server, rx.rcvid, Status::Ok) == Status::Ok);

    CHECK(e.ipc.connect_detach(co) == Status::Ok);
    CHECK(e.ipc.channel_destroy(server, ch) == Status::Ok);
    CHECK(e.ipc.verify_invariants());
    e.assert_all_pools_empty();
}

void test_pulse_coalescing_and_reserved_pool() {
    Env e;
    Thread server{};
    server.tid = 1;
    CHECK(e.disp.add_thread(server, 20) == Status::Ok);
    CHECK(e.disp.start() == &server);

    const ChannelHandle ch = e.ipc.channel_create(server).value();
    const ConnectHandle co = e.ipc.connect_attach(ch).value();

    // Coalesce 3 identical pulses into 1 slot with count == 3.
    CHECK(e.ipc.send_pulse(co, 15, 7, 0x1234u, 9) == Status::Ok);
    CHECK(e.ipc.send_pulse(co, 15, 7, 0x1234u, 9) == Status::Ok);
    CHECK(e.ipc.send_pulse(co, 15, 7, 0x1234u, 9) == Status::Ok);
    CHECK(e.ipc.pulse_stats().used == 1u);

    // Fill normal pulse capacity (kMaxPulses - kReservedPulses = 24), then verify reserved works.
    for (uint32_t i = 1; i < (kMaxPulses - kReservedPulses); ++i) {
        CHECK(e.ipc.send_pulse(co, 10, 1, i, 0, false) == Status::Ok);
    }
    CHECK(e.ipc.send_pulse(co, 10, 1, 9999u, 0, false) == Status::NoMem);
    CHECK(e.ipc.send_pulse(co, 60, 2, 0xBEEFu, 0, true) == Status::Ok);  // reserved succeeds!

    // Highest priority pulse (60) arrives first, then coalesced (15, count=3).
    ReceiveEvent rx{};
    CHECK(e.ipc.msg_receive(server, ch, rx) == Status::Ok);
    CHECK(rx.kind == ReceiveEvent::Kind::Pulse);
    CHECK(!static_cast<bool>(rx.rcvid));  // Pulse has no reply right
    CHECK(rx.pulse.priority == 60u && rx.pulse.value == 0xBEEFu && rx.pulse.count == 1u);

    CHECK(e.ipc.msg_receive(server, ch, rx) == Status::Ok);
    CHECK(rx.kind == ReceiveEvent::Kind::Pulse);
    CHECK(rx.pulse.priority == 15u && rx.pulse.code == 7 && rx.pulse.count == 3u);

    // Destroy channel drains remaining pulses without leaking pool slots.
    CHECK(e.ipc.connect_detach(co) == Status::Ok);
    CHECK(e.ipc.channel_destroy(server, ch) == Status::Ok);
    CHECK(e.ipc.verify_invariants());
    e.assert_all_pools_empty();
}

void test_timeouts_before_and_after_receive_and_slot_reuse() {
    Env e;
    Thread server{}, c1{}, c2{};
    server.tid = 1; c1.tid = 2; c2.tid = 3;
    CHECK(e.disp.add_thread(server, 10) == Status::Ok);
    CHECK(e.disp.add_thread(c1, 20) == Status::Ok);
    CHECK(e.disp.add_thread(c2, 20) == Status::Ok);
    CHECK(e.disp.start() == &c1);

    // Let server create channel first.
    CHECK(e.disp.set_effective_priority(server, 30) == Status::Ok);
    CHECK(e.disp.preempt() == &server);
    const ChannelHandle ch = e.ipc.channel_create(server).value();
    const ConnectHandle co = e.ipc.connect_attach(ch).value();
    CHECK(e.disp.set_effective_priority(server, 10) == Status::Ok);
    CHECK(e.disp.preempt() == &c1);

    // --- Case 1: Timeout BEFORE receive ---
    // Server is NOT in MsgReceive yet. c1 sends with deadline 1000.
    const std::array<uint8_t, 4> req1 = {1, 1, 1, 1};
    CHECK(e.ipc.msg_send(c1, co, req1, 1000u) == Status::Ok);
    CHECK(c1.state == ThreadState::BlockedSend);
    // Server got boosted to 20 by waiting c1!
    CHECK(server.effective_priority == 20u);

    // Advance clock to 1000 -> c1 times out before server receives!
    CHECK(e.clock.advance_to(1000u) == Status::Ok);
    CHECK(e.ipc.process_timeouts() == 1u);
    CHECK(c1.state == ThreadState::Ready);
    CHECK(e.ipc.take_client_result(c1).status == Status::TimedOut);
    // Server's boost is gone, and server never sees req1!
    CHECK(server.effective_priority == 10u);
    CHECK(e.ipc.message_stats().used == 0u);

    // --- Case 2: Timeout AFTER receive + stale reply even after slot reuse ---
    CHECK(e.disp.current() == &c2);
    const std::array<uint8_t, 4> req2 = {2, 2, 2, 2};
    CHECK(e.ipc.msg_send(c2, co, req2, 2000u) == Status::Ok);
    CHECK(c2.state == ThreadState::BlockedSend);
    CHECK(e.disp.current() == &c1);
    CHECK(e.disp.block_current(ThreadState::BlockedSleep) == &server);

    // Server receives req2 -> c2 moves to BlockedReply.
    ReceiveEvent rx{};
    CHECK(e.ipc.msg_receive(server, ch, rx) == Status::Ok);
    CHECK(rx.kind == ReceiveEvent::Kind::Message);
    CHECK(c2.state == ThreadState::BlockedReply);
    const RcvId stale_rcvid = rx.rcvid;

    // Clock hits 2000 -> c2 times out AFTER receive!
    CHECK(e.clock.advance_to(2000u) == Status::Ok);
    CHECK(e.ipc.process_timeouts() == 1u);
    CHECK(c2.state == ThreadState::Ready);
    CHECK(e.ipc.take_client_result(c2).status == Status::TimedOut);
    CHECK(e.ipc.cancel_notifications(ch) == 1u);
    CHECK(server.effective_priority == 10u);

    // Late MsgReply from server must return Stale and NOT wake c2 again.
    const std::array<uint8_t, 4> late_rep = {9, 9, 9, 9};
    CHECK(e.ipc.msg_reply(server, stale_rcvid, Status::Ok, late_rep) == Status::Stale);
    CHECK(e.ipc.take_client_result(c2).status == Status::NotFound);  // nothing written to c2!

    // Reuse same MessageTx slot for a new request from c1; old `stale_rcvid` must STILL fail!
    CHECK(e.disp.make_ready(c1) == Status::Ok);
    CHECK(e.disp.preempt() == &c2);
    CHECK(e.disp.block_current(ThreadState::BlockedSleep) == &c1);
    CHECK(e.ipc.msg_send(c1, co, req1) == Status::Ok);
    CHECK(e.disp.current() == &server);
    ReceiveEvent rx_new{};
    CHECK(e.ipc.msg_receive(server, ch, rx_new) == Status::Ok);
    CHECK(e.ipc.msg_reply(server, stale_rcvid, Status::Ok, late_rep) == Status::Stale);
    CHECK(e.ipc.msg_reply(server, rx_new.rcvid, Status::Ok, late_rep) == Status::Ok);

    CHECK(e.ipc.connect_detach(co) == Status::Ok);
    CHECK(e.ipc.channel_destroy(server, ch) == Status::Ok);
    CHECK(e.ipc.verify_invariants());
    e.assert_all_pools_empty();
}

void test_tie_break_reply_vs_timeout() {
    // Exact same timestamp: single-winner completion in BOTH orders.
    {
        // Order A: MsgReply wins at T == deadline, then process_timeouts() does nothing.
        Env e;
        Thread server{}, client{};
        server.tid = 1; client.tid = 2;
        CHECK(e.disp.add_thread(server, 20) == Status::Ok);
        CHECK(e.disp.add_thread(client, 10) == Status::Ok);
        CHECK(e.disp.start() == &server);

        const ChannelHandle ch = e.ipc.channel_create(server).value();
        const ConnectHandle co = e.ipc.connect_attach(ch).value();

        ReceiveEvent rx{};
        CHECK(e.ipc.msg_receive(server, ch, rx) == Status::Again);
        CHECK(e.ipc.msg_send(client, co, {}, 500u) == Status::Ok);
        CHECK(e.disp.preempt() == &server);

        rx = e.ipc.take_receive_result(server);
        CHECK(e.clock.advance_to(500u) == Status::Ok);
        const std::array<uint8_t, 2> rep = {0x42u, 0x24u};
        CHECK(e.ipc.msg_reply(server, rx.rcvid, Status::Ok, rep) == Status::Ok);
        CHECK(e.ipc.process_timeouts() == 0u);  // timer already cancelled!

        const ReplyResult res = e.ipc.take_client_result(client);
        CHECK(res.status == Status::Ok && res.length == 2u && res.payload[0] == 0x42u);

        CHECK(e.ipc.connect_detach(co) == Status::Ok);
        CHECK(e.ipc.channel_destroy(server, ch) == Status::Ok);
        e.assert_all_pools_empty();
    }
    {
        // Order B: process_timeouts() wins at T == deadline, then MsgReply returns Stale.
        Env e;
        Thread server{}, client{};
        server.tid = 1; client.tid = 2;
        CHECK(e.disp.add_thread(server, 20) == Status::Ok);
        CHECK(e.disp.add_thread(client, 10) == Status::Ok);
        CHECK(e.disp.start() == &server);

        const ChannelHandle ch = e.ipc.channel_create(server).value();
        const ConnectHandle co = e.ipc.connect_attach(ch).value();

        ReceiveEvent rx{};
        CHECK(e.ipc.msg_receive(server, ch, rx) == Status::Again);
        CHECK(e.ipc.msg_send(client, co, {}, 500u) == Status::Ok);
        CHECK(e.disp.preempt() == &server);

        rx = e.ipc.take_receive_result(server);
        CHECK(e.clock.advance_to(500u) == Status::Ok);
        CHECK(e.ipc.process_timeouts() == 1u);
        CHECK(e.ipc.msg_reply(server, rx.rcvid, Status::Ok) == Status::Stale);

        const ReplyResult res = e.ipc.take_client_result(client);
        CHECK(res.status == Status::TimedOut);

        CHECK(e.ipc.connect_detach(co) == Status::Ok);
        CHECK(e.ipc.channel_destroy(server, ch) == Status::Ok);
        e.assert_all_pools_empty();
    }
}

void test_priority_inversion_5_10_30_50_and_cancel() {
    // Exact roadmap Stage 2B scenario:
    // Server (5) serves Client1 (10). CPU-bound (30) is ready.
    // Urgent Client2 (50) sends a request -> Server must immediately boost to 50!
    // If Client2 cancels/times out, Server must drop back to 10 (NOT 5) while serving Client1.
    Env e;
    Thread server{}, c1{}, cpu30{}, c2{};
    server.tid = 1; c1.tid = 2; cpu30.tid = 3; c2.tid = 4;

    CHECK(e.disp.add_thread(server, 5) == Status::Ok);
    CHECK(e.disp.start() == &server);
    const ChannelHandle ch = e.ipc.channel_create(server).value();
    const ConnectHandle co = e.ipc.connect_attach(ch).value();

    // Server waits for work.
    ReceiveEvent rx{};
    CHECK(e.ipc.msg_receive(server, ch, rx) == Status::Again);
    CHECK(e.disp.current() == &e.idle);

    // Client1 (10) sends -> Server wakes at effective priority 10.
    CHECK(e.disp.add_thread(c1, 10) == Status::Ok);
    CHECK(e.disp.preempt() == &c1);
    CHECK(e.ipc.msg_send(c1, co, {}) == Status::Ok);
    CHECK(server.effective_priority == 10u);
    CHECK(e.disp.need_resched());
    CHECK(e.disp.preempt() == &server);

    rx = e.ipc.take_receive_result(server);
    // CPU-bound thread (30) arrives and preempts Server (10 < 30).
    CHECK(e.disp.add_thread(cpu30, 30) == Status::Ok);
    CHECK(e.disp.need_resched());
    CHECK(e.disp.preempt() == &cpu30);
    CHECK(server.state == ThreadState::Ready);

    // Urgent Client2 (50) arrives, preempts cpu30, and sends to Server with deadline 500!
    CHECK(e.disp.add_thread(c2, 50) == Status::Ok);
    CHECK(e.disp.preempt() == &c2);
    CHECK(e.ipc.msg_send(c2, co, {}, 500u) == Status::Ok);

    // Server MUST now be boosted to 50 and immediately preempt cpu30!
    CHECK(server.effective_priority == 50u);
    CHECK(e.disp.need_resched());
    CHECK(e.disp.preempt() == &server);
    CHECK(e.ipc.verify_invariants());

    // Subcase: Client2 times out before Server accepts it -> Server drops to 10 (Client1's boost),
    // so cpu30 (30) needs resched!
    CHECK(e.clock.advance_to(500u) == Status::Ok);
    CHECK(e.ipc.process_timeouts() == 1u);
    CHECK(e.ipc.take_client_result(c2).status == Status::TimedOut);
    CHECK(server.effective_priority == 10u);
    CHECK(e.disp.need_resched());
    CHECK(e.ipc.verify_invariants());

    // Server replies to Client1 -> drops back to base priority 5.
    CHECK(e.ipc.msg_reply(server, rx.rcvid, Status::Ok) == Status::Ok);
    CHECK(server.effective_priority == 5u);
    CHECK(e.ipc.verify_invariants());

    CHECK(e.ipc.connect_detach(co) == Status::Ok);
    CHECK(e.ipc.channel_destroy(server, ch) == Status::Ok);
    e.assert_all_pools_empty();
}

void test_transitive_chain_and_deadlock_detection() {
    // Chain: A (50) -> B (10) -> C (5)
    Env e;
    Thread a{}, b{}, c{};
    a.tid = 1; b.tid = 2; c.tid = 3;

    CHECK(e.disp.add_thread(c, 5) == Status::Ok);
    CHECK(e.disp.start() == &c);
    const ChannelHandle ch_c = e.ipc.channel_create(c).value();
    const ConnectHandle co_c = e.ipc.connect_attach(ch_c).value();

    // Self-send deadlock check: C -> C
    CHECK(e.ipc.msg_send(c, co_c, {}) == Status::Deadlock);

    CHECK(e.disp.add_thread(b, 10) == Status::Ok);
    CHECK(e.disp.preempt() == &b);
    const ChannelHandle ch_b = e.ipc.channel_create(b).value();
    const ConnectHandle co_b = e.ipc.connect_attach(ch_b).value();

    // B sends to C (C hasn't received yet) -> B in BlockedSend, C boosted to 10.
    CHECK(e.ipc.msg_send(b, co_c, {}) == Status::Ok);
    CHECK(c.effective_priority == 10u);
    CHECK(e.disp.current() == &c);

    // Cycle check: C trying to send to B while B is waiting on C -> Deadlock!
    CHECK(e.ipc.msg_send(c, co_b, {}) == Status::Deadlock);

    // Now A (50) sends to B -> B boosted to 50 AND C transitively boosted to 50!
    CHECK(e.disp.add_thread(a, 50) == Status::Ok);
    CHECK(e.disp.preempt() == &a);
    CHECK(e.ipc.msg_send(a, co_b, {}) == Status::Ok);
    CHECK(b.effective_priority == 50u);
    CHECK(c.effective_priority == 50u);
    CHECK(e.disp.current() == &c);
    CHECK(e.ipc.verify_invariants());

    // C receives B's request and replies -> C drops to base 5, B runs at 50!
    ReceiveEvent rx_c{};
    CHECK(e.ipc.msg_receive(c, ch_c, rx_c) == Status::Ok);
    CHECK(e.ipc.msg_reply(c, rx_c.rcvid, Status::Ok) == Status::Ok);
    CHECK(c.effective_priority == 5u);
    CHECK(e.disp.preempt() == &b);
    CHECK(b.effective_priority == 50u);

    // B receives A's request and replies -> B drops to base 10!
    ReceiveEvent rx_b{};
    CHECK(e.ipc.msg_receive(b, ch_b, rx_b) == Status::Ok);
    CHECK(e.ipc.msg_reply(b, rx_b.rcvid, Status::Ok) == Status::Ok);
    CHECK(b.effective_priority == 10u);
    CHECK(e.ipc.verify_invariants());

    CHECK(e.ipc.connect_detach(co_b) == Status::Ok);
    CHECK(e.ipc.connect_detach(co_c) == Status::Ok);
    CHECK(e.ipc.channel_destroy(b, ch_b) == Status::Ok);
    CHECK(e.ipc.channel_destroy(c, ch_c) == Status::Ok);
    e.assert_all_pools_empty();
}

void test_channel_destroy_unblocks_send_and_reply_clients() {
    Env e;
    Thread server{}, c1{}, c2{};
    server.tid = 1; c1.tid = 2; c2.tid = 3;

    CHECK(e.disp.add_thread(server, 5) == Status::Ok);
    CHECK(e.disp.add_thread(c1, 20) == Status::Ok);
    CHECK(e.disp.add_thread(c2, 30) == Status::Ok);
    CHECK(e.disp.start() == &c2);

    // Let server create channel and receive c1, while c2 sits in BlockedSend.
    CHECK(e.disp.set_effective_priority(server, 40) == Status::Ok);
    CHECK(e.disp.preempt() == &server);
    const ChannelHandle ch = e.ipc.channel_create(server).value();
    const ConnectHandle co = e.ipc.connect_attach(ch).value();
    CHECK(e.disp.set_effective_priority(server, 5) == Status::Ok);
    CHECK(e.disp.preempt() == &c2);

    CHECK(e.ipc.msg_send(c2, co, {}) == Status::Ok);  // c2 in BlockedSend (prio 30)
    CHECK(server.effective_priority == 30u);
    CHECK(e.disp.need_resched());
    CHECK(e.disp.preempt() == &server);

    ReceiveEvent rx{};
    CHECK(e.ipc.msg_receive(server, ch, rx) == Status::Ok);  // c2 now BlockedReply
    CHECK(c2.state == ThreadState::BlockedReply);

    // c1 sends and queues in BlockedSend while c2 is in BlockedReply.
    CHECK(e.disp.set_effective_priority(c1, 35) == Status::Ok);
    CHECK(e.disp.preempt() == &c1);
    CHECK(e.ipc.msg_send(c1, co, {}) == Status::Ok);
    CHECK(c1.state == ThreadState::BlockedSend);
    CHECK(e.disp.current() == &server);
    CHECK(server.effective_priority == 35u);

    // Destroy channel -> both c1 and c2 wake with Status::Closed, server drops to base 5!
    CHECK(e.ipc.channel_destroy(server, ch) == Status::Ok);
    CHECK(c1.state == ThreadState::Ready);
    CHECK(c2.state == ThreadState::Ready);
    CHECK(e.ipc.take_client_result(c1).status == Status::Closed);
    CHECK(e.ipc.take_client_result(c2).status == Status::Closed);
    CHECK(server.effective_priority == 5u);
    CHECK(e.ipc.connect_detach(co) == Status::Ok);
    CHECK(e.ipc.verify_invariants());
    e.assert_all_pools_empty();
}

}  // namespace

int main() {
    test_basic_send_receive_reply_and_msgsize();
    test_pulse_coalescing_and_reserved_pool();
    test_timeouts_before_and_after_receive_and_slot_reuse();
    test_tie_break_reply_vs_timeout();
    test_priority_inversion_5_10_30_50_and_cancel();
    test_transitive_chain_and_deadlock_detection();
    test_channel_destroy_unblocks_send_and_reply_clients();
    std::printf("test_ipc: PASS\n");
    return 0;
}
