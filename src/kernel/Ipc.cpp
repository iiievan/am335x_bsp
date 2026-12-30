#include "kernel/Ipc.hpp"

#include <cstring>

namespace BoobOS {

void IpcKernel::reset() noexcept {
    for (auto h : live_channels_) {
        if (auto* ch = channels_.get(h)) destroy_channel_internal(*ch);
    }
    receive_slots_.fill({});
    channels_.reset();
    connections_.reset();
    messages_.reset();
    pulses_.reset();
    live_channels_.fill({});
    channel_active_rcvid_.fill({});
    pulse_handles_.fill({});
    client_states_.fill({});
}

IpcKernel::ClientState* IpcKernel::find_client_state(const Thread& thread) noexcept {
    for (auto& cs : client_states_) {
        if (cs.thread == &thread) return &cs;
    }
    return nullptr;
}

const IpcKernel::ClientState* IpcKernel::find_client_state(const Thread& thread) const noexcept {
    for (const auto& cs : client_states_) {
        if (cs.thread == &thread) return &cs;
    }
    return nullptr;
}

IpcKernel::ClientState* IpcKernel::find_or_alloc_client_state(const Thread& thread) noexcept {
    if (auto* existing = find_client_state(thread)) return existing;
    for (auto& cs : client_states_) {
        if (cs.thread == nullptr) {
            cs = ClientState{};
            cs.thread = &thread;
            return &cs;
        }
    }
    return nullptr;
}

Channel* IpcKernel::find_owned_channel(const Thread& owner) noexcept {
    for (const auto& ch_handle : live_channels_) {
        if (Channel* ch = channels_.get(ch_handle)) {
            if (ch->owner == &owner && !ch->closing) return ch;
        }
    }
    return nullptr;
}

const Channel* IpcKernel::find_owned_channel(const Thread& owner) const noexcept {
    for (const auto& ch_handle : live_channels_) {
        if (channels_.owns(ch_handle)) {
            const Channel* ch = channels_.get(ch_handle);
            if (ch && ch->owner == &owner && !ch->closing) return ch;
        }
    }
    return nullptr;
}

void IpcKernel::free_pulse_entry(PulseEntry& pe) noexcept {
    const uint32_t idx = pe.slot_idx;
    if (idx < kMaxPulses) {
        const PulseHandle ph = pulse_handles_[idx];
        pulse_handles_[idx] = {};
        (void)pulses_.free(ph);
    }
}

Result<ChannelHandle> IpcKernel::channel_create(Thread& owner) noexcept {
    if (!disp_.registered(owner) || owner.state == ThreadState::Dead) return Status::InvalidArg;
    // v0.2: one channel per server thread.
    if (find_owned_channel(owner) != nullptr) return Status::Busy;

    uint32_t free_idx = kMaxChannels;
    for (uint32_t i = 0u; i < kMaxChannels; ++i) {
        if (!channels_.owns(live_channels_[i])) {
            free_idx = i;
            break;
        }
    }
    if (free_idx == kMaxChannels) return Status::NoMem;

    ChannelHandle h = channels_.alloc();
    if (!h) return Status::NoMem;
    Channel* ch = channels_.get(h);
    ch->table_idx = free_idx;
    ch->owner = &owner;

    live_channels_[free_idx] = h;
    channel_active_rcvid_[free_idx] = {};
    return h;
}

Result<ConnectHandle> IpcKernel::connect_attach(ChannelHandle chid) noexcept {
    Channel* ch = channels_.get(chid);
    if (ch == nullptr || ch->closing) return Status::NotFound;

    ConnectHandle h = connections_.alloc();
    if (!h) return Status::NoMem;
    Connection* c = connections_.get(h);
    c->channel = chid;
    c->links = 1u;
    return h;
}

Status IpcKernel::connect_detach(ConnectHandle coid) noexcept {
    return connections_.free(coid);
}

uint8_t IpcKernel::compute_target_priority(const Thread& thread) const noexcept {
    uint8_t target = thread.base_priority;
    if (thread.mutex_boost_priority > target) {
        target = thread.mutex_boost_priority;
    }

    const Channel* ch = find_owned_channel(thread);
    if (ch != nullptr) {
        // Active accepted client's contribution (only while client is still waiting).
        const RcvId active_h = channel_active_rcvid_[ch->table_idx];
        if (messages_.owns(active_h)) {
            const MessageTx* active =
                messages_.get(active_h);
            if (active && active->phase == MessageTx::Phase::Received && active->client != nullptr) {
                if (active->client->effective_priority > target) {
                    target = active->client->effective_priority;
                }
            }
        }
        // Waiting senders (and pulses) in channel's PrilList (head has highest priority).
        if (const PrilNode* head = ch->send_queue.front()) {
            if (head->priority > target) {
                target = head->priority;
            }
        }
    }
    return target;
}

void IpcKernel::recompute_priority_chain(Thread* start) noexcept {
    Thread* cur = start;
    for (uint32_t depth = 0u; cur != nullptr && depth < kMaxPiDepth; ++depth) {
        if (cur->state == ThreadState::Dead) break;

        const uint8_t target = compute_target_priority(*cur);
        if (cur->effective_priority != target) {
            (void)disp_.set_effective_priority(*cur, target);
        }

        // If `cur` is itself blocked waiting on a downstream server (SEND_WAIT or REPLY_WAIT),
        // propagate priority update to that downstream server.
        const ClientState* cs = find_client_state(*cur);
        if (cs == nullptr || !messages_.owns(cs->pending_tx)) {
            break;
        }
        MessageTx* tx = messages_.get(cs->pending_tx);
        if (tx == nullptr) {
            break;
        }
        Channel* downstream = channels_.get(tx->channel);
        if (downstream == nullptr || downstream->closing || downstream->owner == cur) {
            break;
        }
        cur = downstream->owner;
    }
}

bool IpcKernel::would_create_cycle(const Thread& client, const Thread& target_server) const noexcept {
    if (&client == &target_server) return true;

    const Thread* cur = &target_server;
    for (uint32_t depth = 0u; cur != nullptr && depth < kMaxPiDepth; ++depth) {
        const ClientState* cs = find_client_state(*cur);
        if (cs == nullptr || !messages_.owns(cs->pending_tx)) {
            return false;
        }
        const MessageTx* tx =
            messages_.get(cs->pending_tx);
        if (tx == nullptr) {
            return false;
        }
        const Channel* next_ch =
            channels_.get(tx->channel);
        if (next_ch == nullptr || next_ch->closing) {
            return false;
        }
        if (next_ch->owner == &client) {
            return true;
        }
        cur = next_ch->owner;
    }
    // Fail closed if a configuration change makes the chain too long.
    return cur != nullptr;
}

IpcKernel::ReceiveSlot* IpcKernel::receive_slot(const Thread& server) noexcept {
    for (auto& slot : receive_slots_) {
        if (slot.thread == &server) return &slot;
    }
    return nullptr;
}

ReceiveEvent IpcKernel::take_receive_result(const Thread& server) noexcept {
    auto* slot = receive_slot(server);
    if (!slot || slot->event.kind == ReceiveEvent::Kind::None) return {};
    const ReceiveEvent event = slot->event;
    *slot = {};
    return event;
}

void IpcKernel::revoke_received(Channel& ch, RcvId id) noexcept {
    if (auto* slot = receive_slot(*ch.owner)) {
        // Direct handoff may have completed before the server was scheduled.
        slot->event = {};
        slot->event.kind = ReceiveEvent::Kind::Cancelled;
    }
    channel_active_rcvid_[ch.table_idx] = {};
    if (ch.cancel_notifications != UINT32_MAX) ++ch.cancel_notifications;
    (void)messages_.free(id);
}

void IpcKernel::complete_client(Thread& client, Status st, std::span<const uint8_t> reply) noexcept {
    if (auto* cs = find_or_alloc_client_state(client)) {
        cs->pending_tx = {};
        cs->result.status = st;
        cs->result.length = static_cast<uint32_t>(reply.size());
        if (!reply.empty()) {
            std::memcpy(cs->result.payload.data(), reply.data(), reply.size());
        }
        cs->has_result = true;
    }
    (void)timers_.cancel(client);
    (void)disp_.make_ready(client);
}

void IpcKernel::deliver_tx_to_waiting_server(Channel& ch, MessageTx& tx, RcvId tx_h) noexcept {
    tx.phase = MessageTx::Phase::Received;
    channel_active_rcvid_[ch.table_idx] = tx_h;
    ch.owner_waiting = false;

    if (auto* slot = receive_slot(*ch.owner)) {
        ReceiveEvent& out = slot->event;
        out.kind = ReceiveEvent::Kind::Message;
        out.rcvid = tx_h;
        out.length = tx.req_len;
        if (tx.req_len > 0u) {
            std::memcpy(out.payload.data(), tx.req_buf.data(), tx.req_len);
        }
    }

    (void)timers_.cancel(*ch.owner);
    (void)disp_.make_ready(*ch.owner);
    recompute_priority_chain(ch.owner);
}

void IpcKernel::deliver_pulse_to_waiting_server(Channel& ch, const PulseData& pdata) noexcept {
    ch.owner_waiting = false;
    if (auto* slot = receive_slot(*ch.owner)) {
        ReceiveEvent& out = slot->event;
        out.kind = ReceiveEvent::Kind::Pulse;
        out.rcvid = {};
        out.length = 0u;
        out.pulse = pdata;
    }
    (void)timers_.cancel(*ch.owner);
    (void)disp_.make_ready(*ch.owner);
}

void IpcKernel::complete_waiting_server(Channel& ch, ReceiveEvent::Kind kind) noexcept {
    ch.owner_waiting = false;
    if (auto* slot = receive_slot(*ch.owner)) {
        slot->event.kind = kind;
        slot->event.rcvid = {};
        slot->event.length = 0u;
    }
    (void)timers_.cancel(*ch.owner);
    (void)disp_.make_ready(*ch.owner);
}

Status IpcKernel::msg_send(Thread& client,
                           ConnectHandle coid,
                           std::span<const uint8_t> request,
                           uint64_t deadline_us) noexcept {
    // 1. Validate payload length BEFORE any state change.
    if (request.size() > kMaxInlineMsgBytes) return Status::MsgSize;

    // 2. Validate client & connection.
    if (disp_.current() != &client) return Status::InvalidArg;
    Connection* conn = connections_.get(coid);
    if (conn == nullptr) return Status::Stale;
    Channel* ch = channels_.get(conn->channel);
    if (ch == nullptr || ch->closing || ch->owner == nullptr) return Status::Closed;

    // 3. Deadlock cycle check BEFORE blocking.
    if (would_create_cycle(client, *ch->owner)) return Status::Deadlock;

    if (deadline_us && deadline_us <= clock_.now_us()) return Status::TimedOut;
    if (client.timer_link.is_linked() || client.wait_link.is_linked()) return Status::Busy;

    // 4. Allocate transaction object & client state.
    ClientState* cs = find_or_alloc_client_state(client);
    if (cs == nullptr) return Status::NoMem;
    if (cs->has_result || messages_.owns(cs->pending_tx)) return Status::Busy;

    RcvId tx_h = messages_.alloc();
    if (!tx_h) {
        *cs = {};
        return Status::NoMem;
    }
    if (deadline_us != kNoDeadline) {
        const auto armed = timers_.arm(client, deadline_us);
        if (!is_ok(armed)) {
            (void)messages_.free(tx_h);
            *cs = {};
            return armed;
        }
    }
    MessageTx* tx = messages_.get(tx_h);
    tx->client = &client;
    tx->channel = live_channels_[ch->table_idx];
    tx->req_len = static_cast<uint32_t>(request.size());
    if (!request.empty()) {
        std::memcpy(tx->req_buf.data(), request.data(), request.size());
    }

    cs->pending_tx = tx_h;
    cs->has_result = false;

    // 5. Immediate rendezvous if server is already blocked in MsgReceive.
    if (ch->owner_waiting && ch->owner->state == ThreadState::BlockedReceive) {
        (void)disp_.block_current(ThreadState::BlockedReply, ch);
        deliver_tx_to_waiting_server(*ch, *tx, tx_h);
        return Status::Ok;
    }

    // 6. Otherwise block client in SEND_WAIT and enqueue into channel's PrilList.
    tx->phase = MessageTx::Phase::Queued;
    (void)disp_.block_current(ThreadState::BlockedSend, ch);
    client.wait_link.type = PrilType::Thread;
    client.wait_link.priority = client.effective_priority;
    (void)ch->send_queue.insert(client.wait_link, &client);

    // BoobOS v0.2 PI: immediately boost server (and its chain) for waiting high-priority sender.
    recompute_priority_chain(ch->owner);
    return Status::Ok;
}

Status IpcKernel::msg_receive(Thread& server,
                              ChannelHandle chid,
                              ReceiveEvent& out,
                              uint64_t deadline_us) noexcept {
    if (disp_.current() != &server) return Status::InvalidArg;
    Channel* ch = channels_.get(chid);
    if (ch == nullptr || ch->closing) return Status::Closed;
    if (ch->owner != &server) return Status::InvalidArg;
    if (messages_.owns(channel_active_rcvid_[ch->table_idx])) return Status::Busy;

    if (receive_slot(server) || server.timer_link.is_linked()) return Status::Busy;
    if (deadline_us && deadline_us <= clock_.now_us()) return Status::TimedOut;
    out = ReceiveEvent{};

    // Pop highest-priority queued event (Pulse or waiting Thread).
    if (PrilNode* node = ch->send_queue.pop_front()) {
        if (node->type == PrilType::Pulse) {
            auto* pe = static_cast<PulseEntry*>(node->item);
            out.kind = ReceiveEvent::Kind::Pulse;
            out.pulse = pe->data;
            free_pulse_entry(*pe);
            recompute_priority_chain(&server);
            return Status::Ok;
        }

        // Waiting sender thread
        auto* client = static_cast<Thread*>(node->item);
        ClientState* cs = find_client_state(*client);
        const RcvId tx_h = (cs != nullptr) ? cs->pending_tx : RcvId{};
        MessageTx* tx = messages_.get(tx_h);
        if (tx == nullptr) return Status::Stale;

        tx->phase = MessageTx::Phase::Received;
        client->state = ThreadState::BlockedReply;
        channel_active_rcvid_[ch->table_idx] = tx_h;

        out.kind = ReceiveEvent::Kind::Message;
        out.rcvid = tx_h;
        out.length = tx->req_len;
        if (tx->req_len > 0u) {
            std::memcpy(out.payload.data(), tx->req_buf.data(), tx->req_len);
        }

        recompute_priority_chain(&server);
        return Status::Ok;
    }

    // Queue empty: block server in RECEIVE_WAIT.
    for (auto& slot : receive_slots_) {
        if (slot.thread) continue;
        if (deadline_us != kNoDeadline) {
            const auto armed = timers_.arm(server, deadline_us);
            if (!is_ok(armed)) return armed;
        }
        slot.thread = &server;
        ch->owner_waiting = true;
        (void)disp_.block_current(ThreadState::BlockedReceive, ch);
        return Status::Again;
    }
    return Status::NoMem;
}

Status IpcKernel::msg_reply(Thread& server,
                            RcvId rcvid,
                            Status reply_status,
                            std::span<const uint8_t> reply) noexcept {
    if (reply.size() > kMaxInlineMsgBytes) return Status::MsgSize;

    MessageTx* tx = messages_.get(rcvid);
    if (tx == nullptr) return Status::Stale;

    Channel* ch = channels_.get(tx->channel);
    if (ch == nullptr || ch->owner != &server) return Status::Stale;

    // Must match the server's currently active rcvid.
    if (messages_.get(channel_active_rcvid_[ch->table_idx]) != tx) return Status::Stale;

    if (disp_.current() != &server) return Status::InvalidArg;
    channel_active_rcvid_[ch->table_idx] = {};
    Thread* client = tx->client;
    (void)messages_.free(rcvid);

    // Wake client exactly once and drop its PI contribution from server.
    complete_client(*client, reply_status, reply);
    recompute_priority_chain(&server);
    return Status::Ok;
}

Status IpcKernel::send_pulse(ConnectHandle coid,
                             uint8_t priority,
                             int8_t code,
                             uint32_t value,
                             int32_t id,
                             bool use_reserved) noexcept {
    if (priority >= kNumPriorities) return Status::InvalidArg;
    Connection* conn = connections_.get(coid);
    if (conn == nullptr) return Status::Stale;
    Channel* ch = channels_.get(conn->channel);
    if (ch == nullptr || ch->closing || ch->owner == nullptr) return Status::Closed;

    PulseData pdata{};
    pdata.priority = priority;
    pdata.code = code;
    pdata.value = value;
    pdata.id = id;
    pdata.count = 1u;

    // Immediate delivery if server is waiting in RECEIVE_WAIT.
    if (ch->owner_waiting && ch->owner->state == ThreadState::BlockedReceive) {
        deliver_pulse_to_waiting_server(*ch, pdata);
        return Status::Ok;
    }

    // Coalesce with an identical queued pulse (same priority, code, value, id).
    for (PrilNode* cur = ch->send_queue.front(); cur != nullptr; cur = cur->next) {
        if (cur->type == PrilType::Pulse && cur->priority == priority) {
            auto* pe = static_cast<PulseEntry*>(cur->item);
            if (pe->data.code == code && pe->data.value == value && pe->data.id == id) {
                if (pe->data.count < UINT32_MAX) {
                    ++pe->data.count;
                }
                return Status::Ok;
            }
        }
    }

    uint32_t free_idx = kMaxPulses;
    for (uint32_t i = 0u; i < kMaxPulses; ++i) {
        if (!pulses_.owns(pulse_handles_[i])) {
            free_idx = i;
            break;
        }
    }
    if (free_idx == kMaxPulses) return Status::NoMem;

    PulseHandle ph = use_reserved ? pulses_.alloc_reserved() : pulses_.alloc();
    if (!ph) return Status::NoMem;
    PulseEntry* pe = pulses_.get(ph);
    pe->slot_idx = free_idx;
    pe->data = pdata;
    pe->node.type = PrilType::Pulse;
    pe->node.priority = priority;
    pulse_handles_[free_idx] = ph;
    (void)ch->send_queue.insert(pe->node, pe);

    recompute_priority_chain(ch->owner);
    return Status::Ok;
}

uint32_t IpcKernel::process_timeouts() noexcept {
    const uint64_t now = clock_.now_us();
    uint32_t fired = 0u;

    while (Thread* t = timers_.pop_expired(now)) {
        ++fired;
        if (t->state == ThreadState::BlockedSend) {
            // Timeout BEFORE receive: remove from channel queue; server never sees it.
            ClientState* cs = find_client_state(*t);
            const RcvId tx_h = (cs != nullptr) ? cs->pending_tx : RcvId{};
            MessageTx* tx = messages_.get(tx_h);
            Channel* ch = (tx != nullptr) ? channels_.get(tx->channel) : nullptr;
            if (ch != nullptr) {
                (void)ch->send_queue.remove(t->wait_link);
            }
            if (tx != nullptr) {
                (void)messages_.free(tx_h);
            }
            complete_client(*t, Status::TimedOut);
            if (ch != nullptr && ch->owner != nullptr) {
                recompute_priority_chain(ch->owner);
            }
        } else if (t->state == ThreadState::BlockedReply) {
            // Timeout AFTER receive: revoke reply write right & notify server of cancellation.
            ClientState* cs = find_client_state(*t);
            const RcvId tx_h = (cs != nullptr) ? cs->pending_tx : RcvId{};
            MessageTx* tx = messages_.get(tx_h);
            Channel* ch = (tx != nullptr) ? channels_.get(tx->channel) : nullptr;
            if (ch != nullptr) revoke_received(*ch, tx_h);
            complete_client(*t, Status::TimedOut);
            if (ch != nullptr && ch->owner != nullptr) {
                recompute_priority_chain(ch->owner);
            }
        } else if (t->state == ThreadState::BlockedReceive) {
            Channel* ch = find_owned_channel(*t);
            if (ch != nullptr && ch->owner_waiting) {
                complete_waiting_server(*ch, ReceiveEvent::Kind::TimedOut);
            } else {
                (void)disp_.make_ready(*t);
            }
        } else if (t->state == ThreadState::BlockedSleep) {
            (void)disp_.make_ready(*t);
        }
    }

    return fired;
}

void IpcKernel::destroy_channel_internal(Channel& ch) noexcept {
    ch.closing = true;
    const uint32_t idx = ch.table_idx;

    // 1. Drain send_queue: wake all waiting senders with Closed, free all pulses.
    while (PrilNode* node = ch.send_queue.pop_front()) {
        if (node->type == PrilType::Pulse) {
            auto* pe = static_cast<PulseEntry*>(node->item);
            free_pulse_entry(*pe);
        } else {
            auto* client = static_cast<Thread*>(node->item);
            ClientState* cs = find_client_state(*client);
            if (cs != nullptr && messages_.owns(cs->pending_tx)) {
                (void)messages_.free(cs->pending_tx);
            }
            complete_client(*client, Status::Closed);
        }
    }

    // 2. Complete any active REPLY_WAIT client with Closed.
    const RcvId active_h = channel_active_rcvid_[idx];
    if (MessageTx* active = messages_.get(active_h)) {
        Thread* client = active->client;
        const auto phase = active->phase;
        (void)messages_.free(active_h);
        channel_active_rcvid_[idx] = {};
        if (phase == MessageTx::Phase::Received && client != nullptr) {
            complete_client(*client, Status::Closed);
        }
    }

    // 3. If owner itself was waiting on this channel, wake it with Closed.
    Thread* owner = ch.owner;
    if (auto* slot = receive_slot(*owner)) {
        if (slot->event.kind == ReceiveEvent::Kind::Message) {
            slot->event = {};
            slot->event.kind = ReceiveEvent::Kind::Closed;
        }
    }
    if (ch.owner_waiting && owner != nullptr && owner->state == ThreadState::BlockedReceive) {
        complete_waiting_server(ch, ReceiveEvent::Kind::Closed);
    }

    // 4. Remove from live_channels and free channel object.
    const ChannelHandle h = live_channels_[idx];
    live_channels_[idx] = {};
    channel_active_rcvid_[idx] = {};
    (void)channels_.free(h);

    if (owner != nullptr && owner->state != ThreadState::Dead) {
        recompute_priority_chain(owner);
    }
}

Status IpcKernel::channel_destroy(Thread& owner, ChannelHandle chid) noexcept {
    Channel* ch = channels_.get(chid);
    if (ch == nullptr) return Status::Stale;
    if (ch->owner != &owner) return Status::InvalidArg;
    destroy_channel_internal(*ch);
    return Status::Ok;
}

void IpcKernel::on_thread_exit(Thread& thread) noexcept {
    if (!disp_.registered(thread)) return;
    (void)timers_.cancel(thread);

    // 1. If thread owns a channel, destroy it and release all clients.
    if (Channel* owned = find_owned_channel(thread)) {
        destroy_channel_internal(*owned);
    }

    // 2. If thread had a pending client request, invalidate it cleanly.
    if (ClientState* cs = find_client_state(thread)) {
        const RcvId tx_h = cs->pending_tx;
        if (MessageTx* tx = messages_.get(tx_h)) {
            Channel* ch = channels_.get(tx->channel);
            if (tx->phase == MessageTx::Phase::Queued) {
                if (ch != nullptr) (void)ch->send_queue.remove(thread.wait_link);
                (void)messages_.free(tx_h);
            } else if (tx->phase == MessageTx::Phase::Received) {
                if (ch != nullptr) revoke_received(*ch, tx_h);
            }
            if (ch != nullptr && ch->owner != nullptr) {
                recompute_priority_chain(ch->owner);
            }
        }
        *cs = ClientState{};
    }
    if (auto* slot = receive_slot(thread)) *slot = {};
    (void)disp_.retire(thread);
}

ReplyResult IpcKernel::take_client_result(const Thread& client) noexcept {
    ClientState* cs = find_client_state(client);
    if (cs == nullptr || !cs->has_result) {
        return ReplyResult{};
    }
    ReplyResult r = cs->result;
    *cs = {};
    return r;
}

uint32_t IpcKernel::cancel_notifications(ChannelHandle chid) const noexcept {
    if (!channels_.owns(chid)) return 0u;
    const Channel* ch = channels_.get(chid);
    return ch ? ch->cancel_notifications : 0u;
}

bool IpcKernel::verify_invariants() const noexcept {
    if (!disp_.verify_invariants()) return false;
    if (!timers_.verify_invariants()) return false;

    uint32_t channels = 0, pulses = 0, pending = 0, received = 0, queued = 0;
    for (uint32_t i = 0; i < kMaxChannels; ++i) {
        const Channel* ch = channels_.get(live_channels_[i]);
        const MessageTx* active = messages_.get(channel_active_rcvid_[i]);
        if (!ch) {
            if (live_channels_[i] || channel_active_rcvid_[i]) return false;
            continue;
        }
        ++channels;
        if (ch->table_idx != i || ch->closing || !ch->send_queue.verify_invariants() ||
            !ch->owner || !disp_.registered(*ch->owner) ||
            ch->owner->effective_priority != compute_target_priority(*ch->owner)) return false;
        if (ch->owner_waiting != (ch->owner->state == ThreadState::BlockedReceive)) return false;
        if (ch->owner_waiting && (active || !ch->send_queue.empty())) return false;
        if (channel_active_rcvid_[i]) {
            if (!active || active->phase != MessageTx::Phase::Received ||
                channels_.get(active->channel) != ch) return false;
            ++received;
        }
        for (auto* node = ch->send_queue.front(); node; node = node->next) {
            if (!node->item) return false;
            if (node->type == PrilType::Pulse) {
                const auto* pulse = static_cast<const PulseEntry*>(node->item);
                if (&pulse->node != node || pulse->slot_idx >= kMaxPulses ||
                    pulses_.get(pulse_handles_[pulse->slot_idx]) != pulse ||
                    pulse->data.priority != node->priority || !pulse->data.count) return false;
                ++pulses;
            } else {
                const auto* t = static_cast<const Thread*>(node->item);
                if (node->type != PrilType::Thread || &t->wait_link != node ||
                    t->state != ThreadState::BlockedSend || t->blocked_on != ch) return false;
                ++queued;
            }
        }
    }
    for (const auto& cs : client_states_) {
        if (!cs.thread) continue;
        const Thread& t = *cs.thread;
        if (!disp_.registered(t)) return false;
        if (cs.has_result) {
            if (cs.pending_tx) return false;
            continue;
        }
        const MessageTx* tx = messages_.get(cs.pending_tx);
        if (!tx || tx->client != &t) return false;
        const Channel* ch = channels_.get(tx->channel);
        if (!ch || t.blocked_on != ch) return false;
        if (tx->phase == MessageTx::Phase::Queued) {
            if (t.state != ThreadState::BlockedSend || t.wait_link.owner != &ch->send_queue)
                return false;
        } else if (t.state != ThreadState::BlockedReply || t.wait_link.is_linked() ||
                   messages_.get(channel_active_rcvid_[ch->table_idx]) != tx) return false;
        ++pending;
    }
    for (const auto& slot : receive_slots_) {
        if (!slot.thread) continue;
        if (!disp_.registered(*slot.thread)) return false;
        const auto* ch = find_owned_channel(*slot.thread);
        if (slot.event.kind == ReceiveEvent::Kind::None && (!ch || !ch->owner_waiting))
            return false;
        if (slot.event.kind == ReceiveEvent::Kind::Message &&
            (!ch || !messages_.owns(slot.event.rcvid) ||
             messages_.get(slot.event.rcvid) != messages_.get(channel_active_rcvid_[ch->table_idx])))
            return false;
    }
    using Registry = decltype(disp_.registry_);
    for (auto* t = disp_.registry_.front(); t; t = Registry::next_of(t)) {
        if (t->state == ThreadState::BlockedReceive) {
            const Channel* ch = find_owned_channel(*t);
            if (!ch || !ch->owner_waiting || t->blocked_on != ch) return false;
            bool waiting = false;
            for (const auto& slot : receive_slots_)
                if (slot.thread == t && slot.event.kind == ReceiveEvent::Kind::None) waiting = true;
            if (!waiting) return false;
        } else if (t->state == ThreadState::BlockedSend || t->state == ThreadState::BlockedReply) {
            const auto* cs = find_client_state(*t);
            if (!cs || !messages_.owns(cs->pending_tx)) return false;
        } else continue;
        if ((t->deadline_us != kNoDeadline) != timers_.contains(*t)) return false;
    }
    return channels == channels_.used() && pulses == pulses_.used() &&
           pending == messages_.used() && pending == queued + received;
}

}  // namespace BoobOS
