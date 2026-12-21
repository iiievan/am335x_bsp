#include "hal/USB/UsbHostPort.hpp"

#include "hal/USB/UsbClockCheck.hpp"
#include "log/log.h"

namespace HAL::USB {
namespace {

using namespace REGS::USB;

constexpr char kTag[] = "usb_hal";
constexpr uint8_t kInterruptInLocalEp = 1;

// Tracks connect/disconnect edges and live DEVCTL line state. An attached device
// may already be visible in DEVCTL without a pending CONNECT IRQ.
class AttachTracker {
   public:
    AttachTracker(bool settle_vbus, uint32_t vbus_valid_at_ms) noexcept
        : settle_vbus_(settle_vbus),
          vbus_valid_at_ms_(vbus_valid_at_ms) {}

    void OnAttachEdge(uint32_t changes, const MUSB_DEVCTL_reg_t& devctl) noexcept {
        // Both edges can latch during contact bounce; fall back to live line flags then.
        connected_by_event_ =
            (changes == WrapperIrq1::kConnect) ||
            (changes == WrapperIrq1::kAttachEvents && (devctl.b.FSDEV != devctl.b.LSDEV));
        wait_for_idle_ = !connected_by_event_;
        line_speed_ = Speed::kUnknown;
        attached_at_ms_ = NowMs();
    }

    void SampleLiveLineState(const MUSB_DEVCTL_reg_t& devctl) noexcept {
        if (connected_by_event_) {
            return;
        }

        const Speed detected =
            (devctl.b.HOSTMODE && !devctl.b.BDEVICE && (devctl.b.FSDEV != devctl.b.LSDEV))
                ? (devctl.b.LSDEV ? Speed::kLow : Speed::kFull)
                : Speed::kUnknown;
        if (!devctl.b.BDEVICE && !devctl.b.FSDEV && !devctl.b.LSDEV) {
            wait_for_idle_ = false;
        }

        const Speed candidate = wait_for_idle_ ? Speed::kUnknown : detected;
        if (candidate != line_speed_) {
            line_speed_ = candidate;
            attached_at_ms_ = NowMs();
        }
    }

    [[nodiscard]] bool IsDebounced() const noexcept {
        if (!connected_by_event_ && line_speed_ == Speed::kUnknown) {
            return false;
        }
        const uint32_t now = NowMs();
        const bool debounce_ok = (now - attached_at_ms_) >= PortTimings::kAttachDebounceMs;
        const bool settle_ok =
            !settle_vbus_ || ((now - vbus_valid_at_ms_) >= PortTimings::kVbusRecoveryStableMs);
        return debounce_ok && settle_ok;
    }

    [[nodiscard]] bool connected_by_event() const noexcept { return connected_by_event_; }

   private:
    bool settle_vbus_;
    uint32_t vbus_valid_at_ms_;
    bool connected_by_event_ = false;
    bool wait_for_idle_ = false;
    Speed line_speed_ = Speed::kUnknown;
    uint32_t attached_at_ms_ = 0;
};

}  // namespace

struct UsbHostPort::StartupTrace {
    void Capture(const char* phase, const UsbHostPort& port) noexcept {
#if defined(DEBUG)
        (void)ReadIrq1(phase, port);
#else
        (void)phase;
        (void)port;
#endif
    }

    [[nodiscard]] uint32_t ReadIrq1(const char* phase, const UsbHostPort& port) noexcept {
        const uint32_t irq1 =
            port.PeekIrq1(WrapperIrq1::kAllSources) | port.wrapper_.IRQSTATRAW1.reg;
#if defined(DEBUG)
        if (count_ < kMaxSamples) {
            samples_[count_++] = {phase,
                                  NowMs(),
                                  irq1,
                                  port.core_.DEVCTL.reg,
                                  port.core_.POWER.reg,
                                  port.wrapper_.STAT.b.DRVVBUS};
        }
#else
        (void)phase;
#endif
        return irq1;
    }

    void Print(PortId port, unsigned attempt) const noexcept {
#if defined(DEBUG)
        for (unsigned i = 0; i < count_; ++i) {
            const auto& sample = samples_[i];
            LOG_D(kTag,
                  "%s attach #%u %s t=%lu ms IRQ1=%08lX DEVCTL=%02X POWER=%02X DRVVBUS=%u",
                  PortName(port),
                  attempt,
                  sample.phase,
                  static_cast<unsigned long>(sample.time_ms),
                  static_cast<unsigned long>(sample.irq1),
                  sample.devctl,
                  sample.power,
                  sample.drvvbus);
        }
#else
        (void)port;
        (void)attempt;
#endif
    }

   private:
#if defined(DEBUG)
    struct Sample {
        const char* phase;
        uint32_t time_ms;
        uint32_t irq1;
        unsigned devctl;
        unsigned power;
        unsigned drvvbus;
    };

    static constexpr unsigned kMaxSamples = 6;
    Sample samples_[kMaxSamples];
    unsigned count_ = 0;
#endif
};

UsbHostPort::UsbHostPort(PortId port, bool allow_high_speed, bool use_irq) noexcept
    : port_(port),
      allow_high_speed_(allow_high_speed),
      use_irq_(use_irq),
      wrapper_(UsbSubsystem::Wrapper(port)),
      core_(UsbSubsystem::HostCore(port)),
      ep0_(core_, 0),
      ep_in_(core_, kInterruptInLocalEp) {}

UsbHostPort::~UsbHostPort() noexcept {
    if (started_) {
        Stop();
    }
}

void UsbHostPort::OnPortIrq(PortId, const IrqEvents& events, void* context) noexcept {
    auto* self = static_cast<UsbHostPort*>(context);
    if (self == nullptr) {
        return;
    }
    self->irq0_latched_ |= events.ep_status;
    self->irq1_latched_ |= events.usb_status;
}

const char* UsbHostPort::PhaseName(Ep0Phase phase) noexcept {
    switch (phase) {
        case Ep0Phase::kSetup:
            return "SETUP";
        case Ep0Phase::kDataIn:
            return "DATA IN";
        case Ep0Phase::kDataOut:
            return "DATA OUT";
        case Ep0Phase::kStatusIn:
            return "STATUS IN";
        case Ep0Phase::kStatusOut:
            return "STATUS OUT";
    }
    return "?";
}

const char* UsbHostPort::PortErrorReason(uint32_t events) noexcept {
    if (events & WrapperIrq1::kVbusError) {
        return "VBUS error";
    }
    if (events & WrapperIrq1::kBabble) {
        return "bus babble";
    }
    if (events & WrapperIrq1::kDisconnect) {
        return "device disconnected";
    }
    return nullptr;
}

const char* UsbHostPort::DisconnectReasonName(DisconnectReason reason) noexcept {
    switch (reason) {
        case DisconnectReason::kDisconnected:
            return "disconnected";
        case DisconnectReason::kVbusFault:
            return "VBUS fault";
        case DisconnectReason::kBabble:
            return "bus babble";
    }
    return "?";
}

uint32_t UsbHostPort::PeekIrq0(uint32_t mask) const noexcept {
    if (use_irq_) {
        return (irq0_latched_ | wrapper_.IRQSTAT0.reg) & mask;
    }
    return wrapper_.IRQSTAT0.reg & mask;
}

uint32_t UsbHostPort::TakeIrq0(uint32_t mask) noexcept {
    if (use_irq_) {
        const IrqGuard guard;
        const uint32_t hw = wrapper_.IRQSTAT0.reg & mask;
        if (hw != 0) {
            wrapper_.IRQSTAT0.reg = hw;
        }
        const uint32_t hit = (irq0_latched_ & mask) | hw;
        irq0_latched_ &= ~mask;
        return hit;
    }
    const uint32_t hit = wrapper_.IRQSTAT0.reg & mask;
    if (hit != 0) {
        wrapper_.IRQSTAT0.reg = hit;
    }
    return hit;
}

void UsbHostPort::ClearIrq0(uint32_t mask) noexcept {
    const IrqGuard guard;
    irq0_latched_ &= ~mask;
    wrapper_.IRQSTAT0.reg = mask;
}

uint32_t UsbHostPort::PeekIrq1(uint32_t mask) const noexcept {
    if (use_irq_) {
        return (irq1_latched_ | wrapper_.IRQSTATRAW1.reg) & mask;
    }
    return wrapper_.IRQSTATRAW1.reg & mask;
}

uint32_t UsbHostPort::TakeIrq1(uint32_t mask) noexcept {
    if (use_irq_) {
        const IrqGuard guard;
        const uint32_t hw = wrapper_.IRQSTAT1.reg & mask;
        if (hw != 0) {
            wrapper_.IRQSTAT1.reg = hw;
        }
        const uint32_t hit = (irq1_latched_ & mask) | hw;
        irq1_latched_ &= ~mask;
        return hit;
    }
    const uint32_t hit = wrapper_.IRQSTATRAW1.reg & mask;
    if (hit != 0) {
        wrapper_.IRQSTAT1.reg = hit;
    }
    return hit;
}

void UsbHostPort::ClearIrq1(uint32_t mask) noexcept {
    const IrqGuard guard;
    irq1_latched_ &= ~mask;
    wrapper_.IRQSTAT1.reg = mask;
}

bool UsbHostPort::LogPortFailure([[maybe_unused]] const char* reason) const noexcept {
    LOG_E(kTag,
          "%s: %s (IRQ0=%08lX IRQ1=%08lX DEVCTL=%02X POWER=%02X "
          "DRVVBUS=%u CSR0=%04X MODE=%03lX UTMI=%08lX)",
          PortName(port_),
          reason,
          static_cast<unsigned long>(PeekIrq0(WrapperIrq0::kAllSources) | wrapper_.IRQSTATRAW0.reg),
          static_cast<unsigned long>(PeekIrq1(WrapperIrq1::kAllSources)),
          unsigned(core_.DEVCTL.reg),
          unsigned(core_.POWER.reg),
          unsigned(wrapper_.STAT.b.DRVVBUS),
          unsigned(ep0_.ReadCsr0()),
          static_cast<unsigned long>(wrapper_.MODE.reg),
          static_cast<unsigned long>(wrapper_.UTMI.reg));
    return false;
}

bool UsbHostPort::LogEp0Failure([[maybe_unused]] Ep0Phase phase,
                                [[maybe_unused]] const char* reason) const noexcept {
    LOG_E(kTag, "%s EP0 %s: %s", PortName(port_), PhaseName(phase), reason);
    return LogPortFailure("EP0 transfer failed");
}

bool UsbHostPort::IsBusStable(uint32_t duration_ms) const noexcept {
    return !WaitFor(duration_ms, [this] { return PeekIrq1(WrapperIrq1::kFailureEvents) != 0; });
}

bool UsbHostPort::IsVbusValid(const MUSB_DEVCTL_reg_t& devctl) const noexcept {
    return devctl.b.SESSION && devctl.b.VBUS == VbusThreshold::kValid && wrapper_.STAT.b.DRVVBUS;
}

bool UsbHostPort::IsVbusOff() const noexcept {
    return !wrapper_.STAT.b.DRVVBUS && core_.DEVCTL.b.VBUS < VbusThreshold::kAValid;
}

bool UsbHostPort::CanRetrySession() const noexcept {
    MUSB_DEVCTL_reg_t devctl{};
    devctl.reg = core_.DEVCTL.reg;
    return IsVbusValid(devctl) && !(PeekIrq1(WrapperIrq1::kBusErrors));
}

UsbHostPort::ConnectOutcome UsbHostPort::ClassifyStartupEvents(uint32_t events) noexcept {
    if (events & WrapperIrq1::kVbusError) {
        return ConnectOutcome::kVbusFault;
    }
    if (const char* reason = PortErrorReason(events & WrapperIrq1::kBabble)) {
        LogPortFailure(reason);
        return ConnectOutcome::kFailed;
    }
    if (events & WrapperIrq1::kDisconnect) {
        MUSB_DEVCTL_reg_t devctl{};
        devctl.reg = core_.DEVCTL.reg;
        if (!IsVbusValid(devctl)) {
            return ConnectOutcome::kVbusFault;
        }
        ClearIrq1(WrapperIrq1::kDisconnect);
        return ConnectOutcome::kDisconnected;
    }
    return ConnectOutcome::kReady;
}

bool UsbHostPort::Start() noexcept {
    UsbIrq::DisablePort(port_);
    if (!UsbSubsystem::EnablePortPhy(port_, Role::kHost)) {
        return false;
    }
    started_ = ResetAndStartSession();
    return started_;
}

void UsbHostPort::Stop() noexcept {
    UsbIrq::DisablePort(port_);
    if (ep_in_.is_configured()) {
        ep_in_.ResetHost(&fifo_allocator_);
    }
    ep0_.ResetHost(nullptr);
    core_.DEVCTL.reg = 0;
    wrapper_.IRQENABLECLR0.reg = WrapperIrq0::kAllSources;
    wrapper_.IRQENABLECLR1.reg = WrapperIrq1::kAllSources;
    ClearIrq0(WrapperIrq0::kAllSources);
    ClearIrq1(WrapperIrq1::kAllSources);
    if (use_irq_) {
        UsbIrq::UnregisterPort(port_);
    }
    fifo_allocator_.Reset();
    speed_ = Speed::kUnknown;
    started_ = false;
}

void UsbHostPort::ResetDeviceState() noexcept {
    const uint32_t rx_bit = WrapperIrq0::RxEp(ep_in_.local_ep());
    wrapper_.IRQENABLECLR0.reg = rx_bit;
    core_.INTRRXE.reg = 0;

    if (ep_in_.is_configured()) {
        ep_in_.ResetHost(&fifo_allocator_);
    }
    ep0_.ResetHost(nullptr);

    ClearIrq0(WrapperIrq0::kEp0 | rx_bit);
    ClearIrq1(WrapperIrq1::kDisconnect);
    speed_ = Speed::kUnknown;
}

DisconnectReason UsbHostPort::WaitForDisconnect() noexcept {
    for (;;) {
        const uint32_t events = PeekIrq1(WrapperIrq1::kFailureEvents);
        if (events & WrapperIrq1::kVbusError) {
            LogPortFailure("VBUS error while device attached");
            return DisconnectReason::kVbusFault;
        }
        if (events & WrapperIrq1::kBabble) {
            LogPortFailure("bus babble while device attached");
            return DisconnectReason::kBabble;
        }

        MUSB_DEVCTL_reg_t devctl{};
        devctl.reg = core_.DEVCTL.reg;
        if (!IsVbusValid(devctl)) {
            LogPortFailure("VBUS lost while device attached");
            return DisconnectReason::kVbusFault;
        }

        const bool line_detached =
            !devctl.b.HOSTMODE || (!devctl.b.FSDEV && !devctl.b.LSDEV && !core_.POWER.b.HSMODE);
        if ((events & WrapperIrq1::kDisconnect) || line_detached) {
            LOG_I(kTag,
                  "%s device disconnected (IRQ1=%08lX DEVCTL=%02X POWER=%02X DRVVBUS=%u IRQs=%lu)",
                  PortName(port_),
                  static_cast<unsigned long>(events),
                  unsigned(devctl.reg),
                  unsigned(core_.POWER.reg),
                  unsigned(wrapper_.STAT.b.DRVVBUS),
                  static_cast<unsigned long>(irq_count()));
            ClearIrq1(WrapperIrq1::kDisconnect);
            return DisconnectReason::kDisconnected;
        }
    }
}

bool UsbHostPort::ResetAndStartSession() noexcept {
    speed_ = Speed::kUnknown;
    UsbIrq::DisablePort(port_);
    fifo_allocator_.Reset();
    ep0_.Bind(core_, 0);
    ep_in_.Bind(core_, kInterruptInLocalEp);

    if (!UsbSubsystem::ResetWrapper(port_)) {
        return false;
    }
    UsbSubsystem::ConfigureRole(port_, Role::kHost);

    wrapper_.IRQENABLECLR0.reg = WrapperIrq0::kAllSources;
    wrapper_.IRQENABLECLR1.reg = WrapperIrq1::kAllSources;
    {
        const IrqGuard guard;
        irq0_latched_ = 0;
        irq1_latched_ = 0;
        wrapper_.IRQSTAT0.reg = WrapperIrq0::kAllSources;
        wrapper_.IRQSTAT1.reg = WrapperIrq1::kAllSources;
    }

    core_.INTRTXE.reg = WrapperIrq0::kEp0;
    core_.INTRRXE.reg = 0;
    core_.INTRUSBE.reg = WrapperIrq1::kPortEvents;
    wrapper_.IRQENABLESET0.reg = WrapperIrq0::kEp0;
    wrapper_.IRQENABLESET1.reg = WrapperIrq1::kPortEvents;

    MUSB_POWER_reg_t power{};
    power.b.HSENABLE = allow_high_speed_ ? 1u : 0u;
    core_.POWER.reg = power.reg;

    ep0_.SetHostEp0Target(0);
    core_.EP0.NAKLIMIT0.reg = 0;

    if (use_irq_) {
        UsbIrq::RegisterPort(port_, &UsbHostPort::OnPortIrq, this);
        UsbIrq::EnablePort(port_);
    }

    MUSB_DEVCTL_reg_t session{};
    session.b.SESSION = 1;
    core_.DEVCTL.reg = session.reg;
    DataSyncBarrier();

    LOG_I(kTag,
          "%s Host session started (USBSS=%08lX WRAP=%08lX MODE=%03lX HSENABLE=%u IRQ=%u)",
          PortName(port_),
          static_cast<unsigned long>(AM335x_USBSS->REVREG.reg),
          static_cast<unsigned long>(wrapper_.REV.reg),
          static_cast<unsigned long>(wrapper_.MODE.reg),
          unsigned(core_.POWER.b.HSENABLE),
          use_irq_ ? 1u : 0u);
    return true;
}

bool UsbHostPort::RestartSession([[maybe_unused]] const char* reason,
                                 [[maybe_unused]] unsigned attempt,
                                 [[maybe_unused]] unsigned limit) noexcept {
    LOG_W(kTag,
          "%s: %s (DEVCTL=%02X IRQ1=%08lX DRVVBUS=%u), restarting session %u/%u",
          PortName(port_),
          reason,
          unsigned(core_.DEVCTL.reg),
          static_cast<unsigned long>(PeekIrq1(WrapperIrq1::kAllSources)),
          unsigned(wrapper_.STAT.b.DRVVBUS),
          attempt,
          limit);
    Stop();

    if (!WaitFor(PortTimings::kVbusFallTimeoutMs, [this] { return IsVbusOff(); })) {
        return LogPortFailure("VBUS did not fall before session restart");
    }
    DelayMs(PortTimings::kVbusOffDelayMs);
    if (!IsVbusOff()) {
        return LogPortFailure("VBUS rose with the session stopped");
    }
    started_ = ResetAndStartSession();
    return started_;
}

UsbHostPort::ConnectOutcome UsbHostPort::WaitForAttach(ConnectOutcome restart_cause,
                                                       uint32_t vbus_valid_at_ms,
                                                       AttachWait wait,
                                                       IdleCallback on_idle) noexcept {
    const bool settle_vbus = (restart_cause == ConnectOutcome::kVbusFault);
    AttachTracker tracker(settle_vbus, vbus_valid_at_ms);
    bool power_lost = false;
    uint32_t edges_seen = 0;

    const auto attach_or_fault = [&] {
        if (PeekIrq1(WrapperIrq1::kBusErrors) != 0) {
            return true;
        }

        MUSB_DEVCTL_reg_t device{};
        device.reg = core_.DEVCTL.reg;
        if (!IsVbusValid(device)) {
            power_lost = true;
            return true;
        }

        const uint32_t changes = TakeIrq1(WrapperIrq1::kAttachEvents);
        if (changes != 0) {
            edges_seen |= changes;
            tracker.OnAttachEdge(changes, device);
        }

        tracker.SampleLiveLineState(device);
        if (on_idle != nullptr) {
            on_idle();
        }
        return tracker.IsDebounced();
    };

    for (;;) {
        const bool done = WaitFor(PortTimings::kConnectTimeoutMs, attach_or_fault);
        const ConnectOutcome status = ClassifyStartupEvents(PeekIrq1(WrapperIrq1::kBusErrors));
        if (status != ConnectOutcome::kReady) {
            return status;
        }
        if (power_lost) {
            return ConnectOutcome::kVbusFault;
        }
        if (done) {
            break;
        }
        if (wait == AttachWait::kFifteenSeconds) {
            LogPortFailure("attach timeout (15 s)");
            return ConnectOutcome::kFailed;
        }
        LOG_W(kTag,
              "Waiting for USB device on %s (DEVCTL=%02X DRVVBUS=%u attach_edges=%02lX)",
              PortName(port_),
              unsigned(core_.DEVCTL.reg),
              unsigned(wrapper_.STAT.b.DRVVBUS),
              static_cast<unsigned long>(edges_seen));
    }
    if (!tracker.connected_by_event()) {
        LOG_I(kTag,
              "%s attach confirmed by stable DEVCTL=%02X",
              PortName(port_),
              unsigned(core_.DEVCTL.reg));
    }
    if (settle_vbus) {
        LOG_I(kTag,
              "%s VBUS stable for %lu ms after recovery",
              PortName(port_),
              static_cast<unsigned long>(PortTimings::kVbusRecoveryStableMs));
    }
    return ConnectOutcome::kReady;
}

UsbHostPort::ConnectOutcome UsbHostPort::WaitForConnection(ConnectOutcome restart_cause,
                                                           AttachWait wait,
                                                           StartupTrace& trace,
                                                           IdleCallback on_idle) noexcept {
    const bool vbus_responded = WaitFor(PortTimings::kVbusRiseTimeoutMs, [this] {
        return (PeekIrq1(WrapperIrq1::kBusErrors) != 0) ||
               (wrapper_.STAT.b.DRVVBUS && core_.DEVCTL.b.VBUS == VbusThreshold::kValid);
    });

    const ConnectOutcome startup = ClassifyStartupEvents(PeekIrq1(WrapperIrq1::kBusErrors));
    if (startup != ConnectOutcome::kReady) {
        return startup;
    }
    if (!vbus_responded) {
        LogPortFailure("VBUS did not reach valid state");
        return ConnectOutcome::kFailed;
    }

    const uint32_t vbus_valid_at_ms = NowMs();
    LOG_I(kTag,
          "%s VBUS valid, DRVVBUS=%u; %s",
          PortName(port_),
          unsigned(wrapper_.STAT.b.DRVVBUS),
          wait == AttachWait::kUntilAttached ? "waiting for USB device"
                                             : "waiting for attach (15 s)");

    if (on_idle != nullptr) {
        on_idle();
    }
    const ConnectOutcome attach = WaitForAttach(restart_cause, vbus_valid_at_ms, wait, on_idle);
    if (attach != ConnectOutcome::kReady) {
        return attach;
    }

    trace.Capture("WAIT_HOST_MODE begin", *this);
    (void)WaitFor(PortTimings::kHostModeTimeoutMs, [this] {
        MUSB_DEVCTL_reg_t state{};
        state.reg = core_.DEVCTL.reg;
        return state.b.HOSTMODE || !IsVbusValid(state) ||
               (PeekIrq1(WrapperIrq1::kFailureEvents) != 0);
    });

    const auto events = trace.ReadIrq1("WAIT_HOST_MODE end", *this);
    const ConnectOutcome host = ClassifyStartupEvents(events & WrapperIrq1::kFailureEvents);
    if (host != ConnectOutcome::kReady) {
        return host;
    }

    MUSB_DEVCTL_reg_t state{};
    state.reg = core_.DEVCTL.reg;
    if (!IsVbusValid(state)) {
        return ConnectOutcome::kVbusFault;
    }
    return state.b.HOSTMODE ? ConnectOutcome::kReady : ConnectOutcome::kHostModeTimeout;
}

UsbHostPort::ConnectOutcome UsbHostPort::ResetBus(StartupTrace& trace) noexcept {
    MUSB_POWER_reg_t power{};
    power.reg = core_.POWER.reg;
    power.b.RESET = 1;
    core_.POWER.reg = power.reg;
    DataSyncBarrier();

    trace.Capture("RESET_ASSERTED begin", *this);
    const bool reset_complete = IsBusStable(PortTimings::kResetHoldMs);
    trace.Capture("RESET_ASSERTED end", *this);
    power.b.RESET = 0;
    core_.POWER.reg = power.reg;
    DataSyncBarrier();

    trace.Capture("RESET_DEASSERTED", *this);
    if (!reset_complete || !IsBusStable(PortTimings::kResetRecoveryMs)) {
        const auto events =
            trace.ReadIrq1(reset_complete ? "RESET_RECOVERY event" : "RESET_ABORT", *this);
        const auto outcome = ClassifyStartupEvents(events & WrapperIrq1::kFailureEvents);
        if (outcome != ConnectOutcome::kReady) {
            return outcome;
        }
        LogPortFailure("bus event during reset/recovery");
        return ConnectOutcome::kFailed;
    }
    trace.Capture("RESET_RECOVERY end", *this);

    MUSB_DEVCTL_reg_t devctl{};
    devctl.reg = core_.DEVCTL.reg;
    if (!IsVbusValid(devctl)) {
        return ConnectOutcome::kVbusFault;
    }
    if (!devctl.b.HOSTMODE) {
        LogPortFailure("lost HOSTMODE during reset/recovery");
        return ConnectOutcome::kFailed;
    }

    speed_ =
        core_.POWER.b.HSMODE
            ? Speed::kHigh
            : (devctl.b.LSDEV ? Speed::kLow : (devctl.b.FSDEV ? Speed::kFull : Speed::kUnknown));
    if (speed_ == Speed::kUnknown) {
        LogPortFailure("could not determine device speed");
        return ConnectOutcome::kFailed;
    }

    ClockCheck::OnSpeed(port_, speed_);
    if (!ep0_.ConfigureHostEp0(speed_, 0)) {
        LogPortFailure("EP0 configuration failed");
        return ConnectOutcome::kFailed;
    }

    LOG_I(kTag,
          "%s device attached, reset complete, %s (DEVCTL=%02X POWER=%02X IRQs=%lu)",
          PortName(port_),
          SpeedName(speed_),
          unsigned(devctl.reg),
          unsigned(core_.POWER.reg),
          static_cast<unsigned long>(irq_count()));
    return ConnectOutcome::kReady;
}

bool UsbHostPort::Connect(AttachWait wait, IdleCallback on_idle) noexcept {
    ConnectOutcome restart_cause = ConnectOutcome::kReady;
    unsigned vbus_restarts = 0;
    unsigned hostmode_restarts = 0;
    unsigned disconnect_retries = 0;
    unsigned attempt = 0;

    for (;;) {
        StartupTrace trace;
        ConnectOutcome outcome = WaitForConnection(restart_cause, wait, trace, on_idle);
        if (outcome == ConnectOutcome::kReady) {
            outcome = ResetBus(trace);
        }
        trace.Print(port_, ++attempt);
        if (outcome == ConnectOutcome::kReady) {
            return true;
        }
        if (outcome == ConnectOutcome::kFailed) {
            return false;
        }
        if (outcome == ConnectOutcome::kDisconnected) {
            if (wait == AttachWait::kFifteenSeconds) {
                if (disconnect_retries >= PortTimings::kMaxVbusRestarts) {
                    return LogPortFailure("device disconnected before EP0");
                }
                ++disconnect_retries;
                LOG_W(kTag,
                      "%s disconnected during attach/reset (retry %u/%u)",
                      PortName(port_),
                      disconnect_retries,
                      PortTimings::kMaxVbusRestarts);
                continue;
            }
            LOG_W(kTag, "%s disconnected during attach/reset; waiting again", PortName(port_));
            continue;
        }

        if (outcome == ConnectOutcome::kVbusFault) {
            if (vbus_restarts == PortTimings::kMaxVbusRestarts) {
                return LogPortFailure("VBUS fault; recovery attempts exhausted");
            }
            ++vbus_restarts;
            if (!RestartSession("VBUS fault before EP0",
                                vbus_restarts,
                                PortTimings::kMaxVbusRestarts)) {
                return false;
            }
        } else {
            if (hostmode_restarts == PortTimings::kMaxHostModeRestarts) {
                return LogPortFailure("HOSTMODE timeout after session restarts");
            }
            ++hostmode_restarts;
            if (!RestartSession("HOSTMODE timeout",
                                hostmode_restarts,
                                PortTimings::kMaxHostModeRestarts)) {
                return false;
            }
        }
        restart_cause = outcome;
    }
}

bool UsbHostPort::WaitEp0Phase(Ep0Phase phase, uint16_t command) noexcept {
    {
        const IrqGuard guard;
        irq0_latched_ &= ~WrapperIrq0::kEp0;
        wrapper_.IRQSTAT0.reg = WrapperIrq0::kEp0;
        ep0_.WriteCsr0(static_cast<uint16_t>(command | HostCsr0::kErrorMask));
    }

    uint32_t bus_events = 0;
    const bool completed = WaitFor(PortTimings::kEp0TimeoutMs, [&] {
        bus_events = PeekIrq1(WrapperIrq1::kFailureEvents);
        return bus_events != 0 || (ep0_.ReadCsr0() & HostCsr0::kErrorMask) != 0 ||
               PeekIrq0(WrapperIrq0::kEp0) != 0;
    });

    const uint16_t csr = ep0_.ReadCsr0();
    const auto fail = [this, phase](const char* reason) noexcept {
        LogEp0Failure(phase, reason);
        ep0_.FlushHost();
        ep0_.WriteCsr0(0);  // Clear W0C RXSTALL/ERROR/NAKTIMEOUT.
        ClearIrq0(WrapperIrq0::kEp0);
        return false;
    };

    if (const char* reason =
            PortErrorReason(bus_events | PeekIrq1(WrapperIrq1::kFailureEvents))) {
        return fail(reason);
    }
    if (csr & HostCsr0::kRxStall) {
        return fail("STALL");
    }
    if (csr & HostCsr0::kEp0Error) {
        return fail("controller transaction error");
    }
    if (csr & HostCsr0::kNakTimeout) {
        return fail("NAK limit reached");
    }
    if (!completed) {
        return fail("500 ms timeout");
    }

    const bool bad_data_in = (phase == Ep0Phase::kDataIn) && !(csr & HostCsr0::kRxReady);
    const bool bad_status_in = (phase == Ep0Phase::kStatusIn) && !(csr & HostCsr0::kRxReady) &&
                               (csr & HostCsr0::kRequestPacket);
    const bool bad_tx =
        (phase == Ep0Phase::kSetup || phase == Ep0Phase::kDataOut ||
         phase == Ep0Phase::kStatusOut) &&
        (csr & HostCsr0::kTxReady);
    if (bad_data_in || bad_status_in || bad_tx) {
        return fail("unexpected CSR0 state");
    }

    ClearIrq0(WrapperIrq0::kEp0);
    return true;
}

bool UsbHostPort::SendSetup(const SetupPacket& setup) noexcept {
    ep0_.WriteSetup(setup);
    return WaitEp0Phase(Ep0Phase::kSetup, HostCsr0::kSetupPacket | HostCsr0::kTxReady);
}

bool UsbHostPort::ControlIn(const SetupPacket& setup,
                            uint8_t* buffer,
                            size_t length,
                            uint8_t max_packet,
                            size_t* bytes_received) noexcept {
    if (!SendSetup(setup)) {
        return false;
    }

    size_t received = 0;
    while (received < length) {
        if (!WaitEp0Phase(Ep0Phase::kDataIn, HostCsr0::kRequestPacket)) {
            return false;
        }
        const size_t count = ep0_.ReadCount0();
        if (count > max_packet || count > (length - received)) {
            return LogEp0Failure(Ep0Phase::kDataIn, "packet length exceeds request or EP0 limit");
        }
        ep0_.ReadFifo(buffer + received, count);
        received += count;
        if (count < max_packet) {
            break;
        }
    }

    if (!WaitEp0Phase(Ep0Phase::kStatusOut,
                      HostCsr0::kStatusPacket | HostCsr0::kTxReady | HostCsr0::kDisablePing)) {
        return false;
    }
    ep0_.WriteCsr0(0);

    if (bytes_received != nullptr) {
        *bytes_received = received;
    }
    return true;
}

bool UsbHostPort::ControlOut(const SetupPacket& setup,
                             const uint8_t* data,
                             size_t length,
                             uint8_t max_packet) noexcept {
    if (max_packet == 0 || (length > 0 && data == nullptr)) {
        return false;
    }
    if (!SendSetup(setup)) {
        return false;
    }

    size_t sent = 0;
    while (sent < length) {
        const size_t remaining = length - sent;
        const size_t chunk = remaining < max_packet ? remaining : max_packet;
        ep0_.WriteFifo(data + sent, chunk);
        if (!WaitEp0Phase(Ep0Phase::kDataOut, HostCsr0::kTxReady)) {
            return false;
        }
        sent += chunk;
    }

    if (!WaitEp0Phase(Ep0Phase::kStatusIn,
                      HostCsr0::kStatusPacket | HostCsr0::kRequestPacket |
                          HostCsr0::kDisablePing)) {
        return false;
    }
    if ((ep0_.ReadCsr0() & HostCsr0::kRxReady) && ep0_.ReadCount0() != 0) {
        return LogEp0Failure(Ep0Phase::kStatusIn, "status packet was not zero length");
    }
    ep0_.WriteCsr0(0);
    return true;
}

bool UsbHostPort::ControlNoData(const SetupPacket& setup) noexcept {
    if (!SendSetup(setup) || !WaitEp0Phase(Ep0Phase::kStatusIn,
                                           HostCsr0::kStatusPacket | HostCsr0::kRequestPacket |
                                               HostCsr0::kDisablePing)) {
        return false;
    }
    if ((ep0_.ReadCsr0() & HostCsr0::kRxReady) && ep0_.ReadCount0() != 0) {
        return LogEp0Failure(Ep0Phase::kStatusIn, "status packet was not zero length");
    }
    ep0_.WriteCsr0(0);
    return true;
}

bool UsbHostPort::SetDeviceAddress(uint8_t address) noexcept {
    if (!ControlNoData(SetupPacket::SetAddress(address))) {
        return false;
    }
    if (!IsBusStable(PortTimings::kSetAddressRecoveryMs)) {
        return LogPortFailure("bus event after SET_ADDRESS");
    }
    ep0_.SetHostEp0Target(address);
    return true;
}

bool UsbHostPort::ConfigureInterruptIn(uint8_t device_address,
                                       uint8_t endpoint_address,
                                       uint16_t max_packet,
                                       uint8_t interval) noexcept {
    const uint8_t target_ep = endpoint_address & 0x0Fu;
    const uint16_t speed_max_packet =
        (speed_ == Speed::kHigh)
            ? 1024u
            : ((speed_ == Speed::kFull) ? 64u : (speed_ == Speed::kLow ? 8u : 0u));
    if (speed_max_packet == 0 || device_address == 0 || device_address > 127u ||
        (endpoint_address & 0xF0u) != 0x80u || target_ep == 0 || max_packet == 0 ||
        max_packet > speed_max_packet || interval == 0 || ep_in_.is_configured()) {
        return LogPortFailure("Unsupported Interrupt IN setup");
    }

    HostEndpointConfig cfg{};
    cfg.device_address = device_address;
    cfg.target_ep = target_ep;
    cfg.direction = Direction::kIn;
    cfg.type = TransferType::kInterrupt;
    cfg.speed = speed_;
    cfg.max_packet = max_packet;
    cfg.interval = interval;

    if (!ep_in_.ConfigureHostPipe(fifo_allocator_, cfg)) {
        return LogPortFailure("Interrupt IN FIFO/pipe allocation failed");
    }

    if (use_irq_) {
        const uint32_t rx_irq_bit = WrapperIrq0::RxEp(ep_in_.local_ep());
        ClearIrq0(rx_irq_bit);
        core_.INTRRXE.reg = static_cast<uint16_t>(core_.INTRRXE.reg | (1u << ep_in_.local_ep()));
        wrapper_.IRQENABLESET0.reg = rx_irq_bit;
        DataSyncBarrier();
    }

    LOG_I(kTag,
          "%s Interrupt IN 0x%02X -> local RX EP%u (FIFO +0x%04X/%uB), max=%u interval=%u",
          PortName(port_),
          unsigned(endpoint_address),
          unsigned(ep_in_.local_ep()),
          unsigned(ep_in_.fifo_allocation().byte_offset()),
          unsigned(ep_in_.fifo_allocation().total_bytes()),
          unsigned(max_packet),
          unsigned(interval));
    return true;
}

InterruptInResult UsbHostPort::PollInterruptIn(uint8_t* buffer,
                                               size_t capacity,
                                               size_t& received) noexcept {
    received = 0;
    if (!ep_in_.is_configured()) {
        return InterruptInResult::kFailed;
    }

    const uint32_t bus_events = PeekIrq1(WrapperIrq1::kFailureEvents);
    if (bus_events & WrapperIrq1::kBusErrors) {
        LogPortFailure(PortErrorReason(bus_events));
        return InterruptInResult::kFailed;
    }

    MUSB_DEVCTL_reg_t devctl{};
    devctl.reg = core_.DEVCTL.reg;
    if (!IsVbusValid(devctl)) {
        LogPortFailure("lost VBUS in Interrupt IN");
        return InterruptInResult::kFailed;
    }
    if ((bus_events & WrapperIrq1::kDisconnect) || !devctl.b.HOSTMODE) {
        LOG_I(kTag,
              "%s device disconnected in Interrupt IN "
              "(IRQ0=%08lX IRQ1=%08lX DEVCTL=%02X POWER=%02X DRVVBUS=%u IRQs=%lu)",
              PortName(port_),
              static_cast<unsigned long>(PeekIrq0(WrapperIrq0::kAllSources)),
              static_cast<unsigned long>(PeekIrq1(WrapperIrq1::kAllSources)),
              unsigned(devctl.reg),
              unsigned(core_.POWER.reg),
              unsigned(wrapper_.STAT.b.DRVVBUS),
              static_cast<unsigned long>(irq_count()));
        ClearIrq1(WrapperIrq1::kDisconnect);
        return InterruptInResult::kFailed;
    }

    // Consume latched RX_EP interrupt flag without touching CPSR when idle.
    const uint32_t rx_irq_bit = WrapperIrq0::RxEp(ep_in_.local_ep());
    if (use_irq_ && ((irq0_latched_ & rx_irq_bit) != 0u)) {
        (void)TakeIrq0(rx_irq_bit);
    }

    const uint16_t csr = ep_in_.ReadRxCsr();
    if (csr & HostRxCsr::kHardErrors) {
        LOG_E(kTag, "%s Interrupt IN failed (RXCSR=%04X)", PortName(port_), unsigned(csr));
        return InterruptInResult::kFailed;
    }
    if (csr & HostRxCsr::kPacketReady) {
        const size_t count = ep_in_.ReadRxCount();
        if (count > ep_in_.max_packet() || count > capacity) {
            ep_in_.WriteRxCsr(HostRxCsr::kFlushFifo | HostRxCsr::kPreserveStatus);
            LOG_E(kTag,
                  "%s Interrupt IN packet exceeds buffer or endpoint limit (%u)",
                  PortName(port_),
                  unsigned(count));
            return InterruptInResult::kFailed;
        }
        ep_in_.ReadFifo(buffer, count);
        ep_in_.WriteRxCsr(HostRxCsr::kHardErrors);  // Clear RXPKTRDY after draining FIFO.
        received = count;
        return InterruptInResult::kPacket;
    }
    if (csr & HostRxCsr::kDataError) {
        ep_in_.WriteRxCsr(static_cast<uint16_t>(
            (csr & HostRxCsr::kRequestPacket) |
            (HostRxCsr::kPreserveStatus & ~HostRxCsr::kDataError)));
    } else if (!(csr & HostRxCsr::kRequestPacket)) {
        ep_in_.WriteRxCsr(HostRxCsr::kRequestPacket | HostRxCsr::kPreserveStatus);
    }
    return InterruptInResult::kPending;
}

}  // namespace HAL::USB
