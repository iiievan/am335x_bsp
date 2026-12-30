#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "kernel/Clock.hpp"
#include "kernel/Dispatcher.hpp"
#include "kernel/PrilList.hpp"
#include "kernel/SoulPool.hpp"
#include "kernel/Status.hpp"
#include "kernel/Thread.hpp"

namespace BoobOS {

constexpr std::size_t kMaxInlineMsgBytes = 64u;
constexpr uint32_t kMaxChannels = 16u;
constexpr uint32_t kMaxConnections = 32u;
constexpr uint32_t kMaxMessages = 32u;
constexpr uint32_t kMaxPulses = 32u;
constexpr uint32_t kReservedPulses = 8u;
constexpr uint32_t kMaxPiDepth = 16u;

struct PulseData {
    uint8_t priority = 0u;
    int8_t code = 0;
    uint32_t value = 0u;
    int32_t id = 0;
    uint32_t count = 1u;
};

struct ReplyResult {
    Status status = Status::NotFound;
    uint32_t length = 0u;
    std::array<uint8_t, kMaxInlineMsgBytes> payload{};
};

struct PulseEntry {
    PrilNode node{};
    PulseData data{};
    uint32_t slot_idx = 0u;
};
using PulseHandle = SoulPool<PulseEntry, kMaxPulses, kReservedPulses>::Handle;

struct Channel {
    uint32_t table_idx = 0u;
    Thread* owner = nullptr;
    PrilList send_queue{};  // Waiting senders (PrilType::Thread) + Pulses (PrilType::Pulse)
    bool owner_waiting = false;
    uint32_t cancel_notifications = 0u;
    bool closing = false;
};
using ChannelHandle = SoulPool<Channel, kMaxChannels>::Handle;

struct Connection {
    ChannelHandle channel{};
    uint32_t links = 1u;
};
using ConnectHandle = SoulPool<Connection, kMaxConnections>::Handle;

struct MessageTx {
    enum class Phase : uint8_t {
        Queued = 0,       // Client in BlockedSend, waiting in channel.send_queue
        Received,         // Server accepted, client in BlockedReply
    };

    Phase phase = Phase::Queued;
    Thread* client = nullptr;
    ChannelHandle channel{};
    uint32_t req_len = 0u;
    std::array<uint8_t, kMaxInlineMsgBytes> req_buf{};
};
using RcvId = SoulPool<MessageTx, kMaxMessages>::Handle;

struct ReceiveEvent {
    enum class Kind : uint8_t {
        None = 0,
        Message,
        Pulse,
        TimedOut,
        Closed,
        Cancelled,
    };

    Kind kind = Kind::None;
    RcvId rcvid{};
    uint32_t length = 0u;
    std::array<uint8_t, kMaxInlineMsgBytes> payload{};
    PulseData pulse{};
};

// Serialized host model: caller owns the kernel lock on a preemptible target.
// Keep TCBs alive until on_thread_exit. Reset IPC before resetting the dispatcher.
class IpcKernel {
public:
    IpcKernel(Dispatcher& dispatcher, VirtualClock& clock, TimerQueue& timers) noexcept
        : disp_(dispatcher), clock_(clock), timers_(timers) {}

    IpcKernel(const IpcKernel&) = delete;
    IpcKernel& operator=(const IpcKernel&) = delete;

    // Quiescent reset wakes blocked IPC participants and discards unread results.
    // Non-IPC timers (e.g. sleep) remain armed.
    void reset() noexcept;

    // Connections are caller-owned. Detach even after channel destruction.
    // A detached handle is stale. In-flight transactions use the channel directly.
    [[nodiscard]] Result<ChannelHandle> channel_create(Thread& owner) noexcept;
    [[nodiscard]] Status channel_destroy(Thread& owner, ChannelHandle chid) noexcept;
    [[nodiscard]] Result<ConnectHandle> connect_attach(ChannelHandle chid) noexcept;
    [[nodiscard]] Status connect_detach(ConnectHandle coid) noexcept;

    // Synchronous MsgSend / MsgReceive / MsgReply (copy <= 64 B in v0.2)
    // - MsgSend blocks `client` (must be current running thread) and returns:
    //   * Status::Ok when queued/delivered (client is now BlockedSend or BlockedReply).
    //     Once woken, inspect client's outcome via `take_client_result(client)`.
    //   * Busy for an unread result. An expired nonzero deadline returns TimedOut
    //     immediately. For existing waits, process_timeouts() commits expiration;
    //     the first serialized completion wins, including at an equal timestamp.
    [[nodiscard]] Status msg_send(Thread& client,
                                  ConnectHandle coid,
                                  std::span<const uint8_t> request,
                                  uint64_t deadline_us = kNoDeadline) noexcept;

    // - MsgReceive: if a pulse or sender is waiting, fills `out` immediately and
    //   returns Status::Ok without blocking `server`.
    //   If queue is empty, blocks `server` in BlockedReceive (returns Status::Again)
    //   without retaining a pointer to out. After wake, consume the event once
    //   with take_receive_result. It may also report cancellation or close.
    [[nodiscard]] Status msg_receive(Thread& server,
                                     ChannelHandle chid,
                                     ReceiveEvent& out,
                                     uint64_t deadline_us = kNoDeadline) noexcept;

    [[nodiscard]] ReceiveEvent take_receive_result(const Thread& server) noexcept;

    // - MsgReply: replies to an accepted `rcvid` owned by `server`.
    //   Returns Status::Stale if `rcvid` was already replied, timed out, or reused.
    [[nodiscard]] Status msg_reply(Thread& server,
                                   RcvId rcvid,
                                   Status reply_status,
                                   std::span<const uint8_t> reply = {}) noexcept;

    // Non-blocking Pulse delivery (with coalescing on matching priority/code/value/id).
    [[nodiscard]] Status send_pulse(ConnectHandle coid,
                                    uint8_t priority,
                                    int8_t code,
                                    uint32_t value,
                                    int32_t id = 0,
                                    bool use_reserved = false) noexcept;

    // Process all timers with deadline_us <= clock_.now_us().
    // Returns number of expired threads processed.
    uint32_t process_timeouts() noexcept;

    // Cancel IPC and retire the registered thread, including blocked threads.
    // This replaces Dispatcher::exit_current for IPC participants.
    void on_thread_exit(Thread& thread) noexcept;

    // Retrieve the completed reply/timeout/close result for a client after wakeup.
    [[nodiscard]] ReplyResult take_client_result(const Thread& client) noexcept;

    // Diagnostics & pool telemetry
    uint32_t cancel_notifications(ChannelHandle chid) const noexcept;
    const SoulStats& channel_stats() const noexcept { return channels_.stats(); }
    const SoulStats& connection_stats() const noexcept { return connections_.stats(); }
    const SoulStats& message_stats() const noexcept { return messages_.stats(); }
    const SoulStats& pulse_stats() const noexcept { return pulses_.stats(); }

    // Full structural + priority inheritance invariant check.
    bool verify_invariants() const noexcept;

private:
    struct ReceiveSlot {
        const Thread* thread = nullptr;
        ReceiveEvent event{};
    };
    ReceiveSlot* receive_slot(const Thread& server) noexcept;
    void revoke_received(Channel& ch, RcvId id) noexcept;

    struct ClientState {
        const Thread* thread = nullptr;
        RcvId pending_tx{};
        ReplyResult result{};
        bool has_result = false;
    };

    ClientState* find_or_alloc_client_state(const Thread& thread) noexcept;
    ClientState* find_client_state(const Thread& thread) noexcept;
    const ClientState* find_client_state(const Thread& thread) const noexcept;

    Channel* find_owned_channel(const Thread& owner) noexcept;
    const Channel* find_owned_channel(const Thread& owner) const noexcept;

    // Priority Inheritance (BoobOS v0.2):
    // effective_priority(T) = max(base, mutex_boost, active_client, waiting_senders)
    uint8_t compute_target_priority(const Thread& thread) const noexcept;
    void recompute_priority_chain(Thread* start) noexcept;
    bool would_create_cycle(const Thread& client, const Thread& target_server) const noexcept;

    void deliver_tx_to_waiting_server(Channel& ch, MessageTx& tx, RcvId tx_h) noexcept;
    void deliver_pulse_to_waiting_server(Channel& ch, const PulseData& pdata) noexcept;
    void complete_client(Thread& client, Status st, std::span<const uint8_t> reply = {}) noexcept;
    void complete_waiting_server(Channel& ch, ReceiveEvent::Kind kind) noexcept;
    void destroy_channel_internal(Channel& ch) noexcept;
    void free_pulse_entry(PulseEntry& pe) noexcept;

    Dispatcher& disp_;
    VirtualClock& clock_;
    TimerQueue& timers_;

    SoulPool<Channel, kMaxChannels> channels_{};
    SoulPool<Connection, kMaxConnections> connections_{};
    SoulPool<MessageTx, kMaxMessages> messages_{};
    SoulPool<PulseEntry, kMaxPulses, kReservedPulses> pulses_{};

    std::array<ChannelHandle, kMaxChannels> live_channels_{};
    std::array<RcvId, kMaxChannels> channel_active_rcvid_{};
    std::array<PulseHandle, kMaxPulses> pulse_handles_{};
    std::array<ReceiveSlot, kMaxChannels> receive_slots_{};
    std::array<ClientState, kMaxMessages> client_states_{};
};

}  // namespace BoobOS
