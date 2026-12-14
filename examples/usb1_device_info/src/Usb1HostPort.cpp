#include "Usb1HostPort.hpp"

#include "Am335xUsb1Defs.hpp"
#include "Time.hpp"
#include "hal/INTC.hpp"
#include "log/log.h"

namespace usb1_example {
namespace {

using namespace REGS::USB;
using namespace REGS::CONTROL_MODULE;
using namespace REGS::PRCM;
using hw::ControlModuleUsb1;
using hw::HostCsr0;
using hw::PortConfig;
using hw::VbusThreshold;
using hw::WrapperIrq0;
using hw::WrapperIrq1;

constexpr char kTag[] = "usb1";
constexpr unsigned kInterruptInLocalEp = 1;
constexpr unsigned kInterruptInEpIndex = kInterruptInLocalEp - 1;
constexpr unsigned kInterruptInFifoOffset = 64;  // Fixed EP0 FIFO occupies the first 64 bytes.

struct HostRxCsr {
    static constexpr uint16_t kPacketReady = BIT(0);
    static constexpr uint16_t kError = BIT(2);
    static constexpr uint16_t kDataError = BIT(3);
    static constexpr uint16_t kFlushFifo = BIT(4);
    static constexpr uint16_t kRequestPacket = BIT(5);
    static constexpr uint16_t kStall = BIT(6);
    static constexpr uint16_t kClearToggle = BIT(7);
    static constexpr uint16_t kHardErrors = kError | kStall;
    static constexpr uint16_t kPreserveStatus = kPacketReady | kHardErrors | kDataError;
};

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
        // After DISCONNECT, wait for idle on the powered A-port. HOSTMODE may
        // already be clear while no device is attached.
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
        const bool debounce_ok = (now - attached_at_ms_) >= PortConfig::kAttachDebounceMs;
        const bool settle_ok =
            !settle_vbus_ || ((now - vbus_valid_at_ms_) >= PortConfig::kVbusRecoveryStableMs);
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

struct Usb1HostPort::StartupTrace {
    void Capture(const char* phase, const Usb1HostPort& port) noexcept {
#if defined(DEBUG)
        (void)ReadIrq1(phase, port);
#else
        (void)phase;
        (void)port;
#endif
    }

    [[nodiscard]] uint32_t ReadIrq1(const char* phase, const Usb1HostPort& port) noexcept {
        const auto irq1 = port.wrapper_.IRQSTATRAW1.reg;
#if defined(DEBUG)
        // Sample the wrapper before the caller acknowledges any W1C event.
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

    void Print(unsigned attempt) const noexcept {
#if defined(DEBUG)
        // Print after the attempt so RTT or UART output cannot stretch the reset pulse.
        for (unsigned i = 0; i < count_; ++i) {
            const auto& sample = samples_[i];
            LOG_D(kTag,
                  "USB1 attach #%u %s t=%lu ms IRQ1=%08lX DEVCTL=%02X POWER=%02X DRVVBUS=%u",
                  attempt,
                  sample.phase,
                  static_cast<unsigned long>(sample.time_ms),
                  static_cast<unsigned long>(sample.irq1),
                  sample.devctl,
                  sample.power,
                  sample.drvvbus);
        }
#else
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

const char* Usb1HostPort::PhaseName(Ep0Phase phase) noexcept {
    switch (phase) {
        case Ep0Phase::kSetup:
            return "SETUP";
        case Ep0Phase::kDataIn:
            return "DATA IN";
        case Ep0Phase::kStatusIn:
            return "STATUS IN";
        case Ep0Phase::kStatusOut:
            return "STATUS OUT";
    }
    return "?";
}

const char* Usb1HostPort::PortErrorReason(uint32_t events) noexcept {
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

bool Usb1HostPort::LogPortFailure(const char* reason) const noexcept {
    LOG_E(kTag,
          "%s (IRQ0=%08lX IRQ1=%08lX DEVCTL=%02X POWER=%02X "
          "DRVVBUS=%u CSR0=%04X MODE=%03lX UTMI=%08lX)",
          reason,
          static_cast<unsigned long>(wrapper_.IRQSTATRAW0.reg),
          static_cast<unsigned long>(wrapper_.IRQSTATRAW1.reg),
          unsigned(core_.DEVCTL.reg),
          unsigned(core_.POWER.reg),
          unsigned(wrapper_.STAT.b.DRVVBUS),
          unsigned(core_.EP0.CSR0.reg),
          static_cast<unsigned long>(wrapper_.MODE.reg),
          static_cast<unsigned long>(wrapper_.UTMI.reg));
    return false;
}

bool Usb1HostPort::LogEp0Failure(Ep0Phase phase, const char* reason) const noexcept {
    LOG_E(kTag, "EP0 %s: %s", PhaseName(phase), reason);
    return LogPortFailure("EP0 transfer failed");
}

bool Usb1HostPort::IsBusStable(uint32_t duration_ms) const noexcept {
    return !WaitFor(duration_ms,
                    [this] { return (wrapper_.IRQSTAT1.reg & WrapperIrq1::kFailureEvents) != 0; });
}

bool Usb1HostPort::IsVbusValid(const MUSB_DEVCTL_reg_t& devctl) const noexcept {
    return devctl.b.SESSION && devctl.b.VBUS == VbusThreshold::kValid && wrapper_.STAT.b.DRVVBUS;
}

bool Usb1HostPort::IsVbusOff() const noexcept {
    return !wrapper_.STAT.b.DRVVBUS && core_.DEVCTL.b.VBUS < VbusThreshold::kAValid;
}

bool Usb1HostPort::CanRetrySession() const noexcept {
    MUSB_DEVCTL_reg_t devctl{};
    devctl.reg = core_.DEVCTL.reg;
    return IsVbusValid(devctl) && !(wrapper_.IRQSTATRAW1.reg & WrapperIrq1::kBusErrors);
}

Usb1HostPort::ConnectOutcome Usb1HostPort::ClassifyStartupEvents(uint32_t events) noexcept {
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
        if (!IsVbusValid(devctl)) return ConnectOutcome::kVbusFault;

        // IRQSTAT1 is W1C. Keep a CONNECT that may already be pending for the next
        // attach attempt. With DISCONNECT acknowledged, DEVCTL can also seed it.
        wrapper_.IRQSTAT1.reg = WrapperIrq1::kDisconnect;
        return ConnectOutcome::kDisconnected;
    }
    return ConnectOutcome::kReady;
}

bool Usb1HostPort::Start() noexcept {
    HAL::INTC::mask_interrupt(REGS::INTC::USB1);
    if (!EnableClocksAndPhy()) {
        return false;
    }
    return ResetAndStartSession();
}

const char* Usb1HostPort::DisconnectReasonName(DisconnectReason reason) noexcept {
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

void Usb1HostPort::Stop() noexcept {
    if (interrupt_in_max_packet_ != 0) {
        core_.EP[kInterruptInEpIndex].RXCSR.reg = 0;
        interrupt_in_max_packet_ = 0;
    }
    core_.DEVCTL.reg = 0;
    wrapper_.IRQENABLECLR0.reg = WrapperIrq0::kEp0;
    wrapper_.IRQENABLECLR1.reg = WrapperIrq1::kPortEvents;
    speed_ = Speed::kUnknown;
}

void Usb1HostPort::ResetDeviceState() noexcept {
    if (interrupt_in_max_packet_ != 0) {
        auto& ep = core_.EP[kInterruptInEpIndex];
        if (ep.RXCSR.reg & HostRxCsr::kPacketReady) {
            ep.RXCSR.reg = HostRxCsr::kFlushFifo;
        }
        ep.RXCSR.reg = 0;
        interrupt_in_max_packet_ = 0;
    }

    const uint16_t csr0 = core_.EP0.CSR0.reg;
    if (csr0 & (HostCsr0::kRxReady | HostCsr0::kTxReady)) {
        MUSB_CSR0_HOST_reg_t flush{};
        flush.b.FLUSHFIFO = 1;
        core_.EP0.CSR0.reg = flush.reg;
    }
    core_.EP0.CSR0.reg = 0;
    core_.EP0.TYPE0.reg = 0;
    core_.EP0.NAKLIMIT0.reg = 0;
    core_.TARGET0.TXFUNCADDR.reg = 0;
    core_.TARGET0.TXHUBADDR.reg = 0;
    core_.TARGET0.TXHUBPORT.reg = 0;

    wrapper_.IRQSTAT0.reg = WrapperIrq0::kEp0;
    wrapper_.IRQSTAT1.reg = WrapperIrq1::kDisconnect;
    speed_ = Speed::kUnknown;
}

Usb1HostPort::DisconnectReason Usb1HostPort::WaitForDisconnect() noexcept {
    for (;;) {
        const uint32_t events = wrapper_.IRQSTATRAW1.reg;
        if (events & WrapperIrq1::kVbusError) {
            LogPortFailure("USB1 VBUS error while device attached");
            return DisconnectReason::kVbusFault;
        }
        if (events & WrapperIrq1::kBabble) {
            LogPortFailure("USB1 bus babble while device attached");
            return DisconnectReason::kBabble;
        }

        MUSB_DEVCTL_reg_t devctl{};
        devctl.reg = core_.DEVCTL.reg;
        if (!IsVbusValid(devctl)) {
            LogPortFailure("USB1 VBUS lost while device attached");
            return DisconnectReason::kVbusFault;
        }

        const bool line_detached =
            !devctl.b.HOSTMODE || (!devctl.b.FSDEV && !devctl.b.LSDEV && !core_.POWER.b.HSMODE);
        if ((events & WrapperIrq1::kDisconnect) || line_detached) {
            LOG_I(kTag,
                  "USB1 device disconnected (IRQ1=%08lX DEVCTL=%02X POWER=%02X DRVVBUS=%u)",
                  static_cast<unsigned long>(events),
                  unsigned(devctl.reg),
                  unsigned(core_.POWER.reg),
                  unsigned(wrapper_.STAT.b.DRVVBUS));
            if (events & WrapperIrq1::kDisconnect) {
                wrapper_.IRQSTAT1.reg = WrapperIrq1::kDisconnect;
            }
            return DisconnectReason::kDisconnected;
        }
    }
}

bool Usb1HostPort::EnableClocksAndPhy() noexcept {
    // The BSP bootloader and Ozone DDR script lock PER DPLL at 960 MHz.
    // Keep its dedicated USB PHY output running throughout the probe.
    auto& wkup = *AM335x_CM_WKUP;
    CLKDCOLDO_DPLL_PER_reg_t phy_clock{};
    phy_clock.reg = wkup.CLKDCOLDO_DPLL_PER.reg;
    phy_clock.b.DPLL_CLKDCOLDO_PWDN = 0;
    phy_clock.b.DPLL_CLKDCOLDO_GATE_CTRL = 1;
    wkup.CLKDCOLDO_DPLL_PER.reg = phy_clock.reg;

    if (!WaitFor(PortConfig::kClockEnableTimeoutMs, [&wkup] {
            return wkup.IDLEST_DPLL_PER.b.ST_DPLL_CLK &&
                   wkup.CLKDCOLDO_DPLL_PER.b.ST_DPLL_CLKDCOLDO;
        })) {
        LOG_E(kTag,
              "USB PHY clock timeout (DPLL=%08lX CLKDCOLDO=%08lX)",
              static_cast<unsigned long>(wkup.IDLEST_DPLL_PER.reg),
              static_cast<unsigned long>(wkup.CLKDCOLDO_DPLL_PER.reg));
        return false;
    }

    auto& clock = AM335x_CM_PER->USB0_CLKCTRL;  // Shared USBSS clock.
    clock.b.MODULEMODE = MODULEMODE_ENABLE;
    if (!WaitFor(PortConfig::kClockEnableTimeoutMs,
                 [&clock] { return clock.b.IDLEST == IDLEST_FUNC; })) {
        LOG_E(kTag, "USBSS clock timeout (CLKCTRL=%08lX)", static_cast<unsigned long>(clock.reg));
        return false;
    }

    USBSS_SYSCONFIG_reg_t sysconfig{};
    sysconfig.reg = AM335x_USBSS->SYSCONFIG.reg;
    sysconfig.b.SOFT_RESET = 0;
    sysconfig.b.IDLEMODE = 1;  // No-idle during bring-up.
    sysconfig.b.STANDBY_MODE = 1;
    sysconfig.b.PHY1_UTMI_EN_N = 0;
    sysconfig.b.USB1_OCP_EN_N = 0;
    AM335x_USBSS->SYSCONFIG.reg = sysconfig.reg;

    auto& control = *AM335x_CONTROL_MODULE;
    conf_module_pin_reg_t pad{};
    pad.b.mode = PINMODE_0;  // USB1_DRVVBUS to the board's VBUS switch.
    pad.b.puden = PULL_DISABLED;
    control.conf_usb1_drvvbus.reg = pad.reg;

    usb_ctrl1_reg_t phy{};
    phy.reg =
        (control.usb_ctrl1.reg & ControlModuleUsb1::kPreserveMask) | ControlModuleUsb1::kWriteKey;
    phy.b.cm_pwrdn = 0;
    phy.b.otg_pwrdn = 0;
    phy.b.gpiomode = 0;
    phy.b.otgvdet_en = 1;
    phy.b.otgsessenden = 1;
    control.usb_ctrl1.reg = phy.reg;

    DelayMs(PortConfig::kPhyStabilizeDelayMs);
    return true;
}

bool Usb1HostPort::ResetAndStartSession() noexcept {
    speed_ = Speed::kUnknown;

    USB_WRAP_CTRL_reg_t reset{};
    reset.b.SOFT_RESET_ISOLATION = 1;
    reset.b.SOFT_RESET = 1;
    wrapper_.CTRL.reg = reset.reg;

    if (!WaitFor(PortConfig::kWrapperResetTimeoutMs, [this] {
            USB_WRAP_CTRL_reg_t ctrl{};
            ctrl.reg = wrapper_.CTRL.reg;
            return !ctrl.b.SOFT_RESET && !ctrl.b.SOFT_RESET_ISOLATION;
        })) {
        LOG_E(kTag,
              "USB1 wrapper reset timeout (CTRL=%08lX)",
              static_cast<unsigned long>(wrapper_.CTRL.reg));
        return false;
    }

    USB_WRAP_MODE_reg_t mode{};
    mode.b.IDDIG_MUX = 1;
    mode.b.IDDIG = 0;  // Force the A-role before starting the session.
    wrapper_.MODE.reg = mode.reg;

    USB_WRAP_UTMI_reg_t utmi{};
    utmi.reg = wrapper_.UTMI.reg;
    utmi.b.OTGDISABLE = 0;     // Required by the AM335x MUSB integration in Host mode.
    utmi.b.VBUSVLDEXTSEL = 0;  // Sample the BBB VBUS sense input.
    wrapper_.UTMI.reg = utmi.reg;

    wrapper_.IRQENABLECLR0.reg = WrapperIrq0::kAllSources;
    wrapper_.IRQENABLECLR1.reg = WrapperIrq1::kAllSources;
    wrapper_.IRQSTAT0.reg = WrapperIrq0::kAllSources;
    wrapper_.IRQSTAT1.reg = WrapperIrq1::kAllSources;

    core_.INTRTXE.reg = WrapperIrq0::kEp0;
    core_.INTRRXE.reg = 0;
    core_.INTRUSBE.reg = WrapperIrq1::kPortEvents;
    wrapper_.IRQENABLESET0.reg = WrapperIrq0::kEp0;
    wrapper_.IRQENABLESET1.reg = WrapperIrq1::kPortEvents;

    // AINTC keeps USBINT1 masked. Poll raw bus events during startup.
    MUSB_POWER_reg_t power{};
    power.b.HSENABLE = AM335X_USB1_HS_NEGOTIATION != 0;
    core_.POWER.reg = power.reg;

    core_.TARGET0.TXFUNCADDR.reg = 0;
    core_.TARGET0.TXHUBADDR.reg = 0;
    core_.TARGET0.TXHUBPORT.reg = 0;
    core_.EP0.NAKLIMIT0.reg = 0;  // The software timeout applies at every speed.

    MUSB_DEVCTL_reg_t session{};
    session.b.SESSION = 1;
    core_.DEVCTL.reg = session.reg;
    LOG_I(kTag,
          "USB1 Host session started (USBSS=%08lX WRAP=%08lX MODE=%03lX HSENABLE=%u)",
          static_cast<unsigned long>(AM335x_USBSS->REVREG.reg),
          static_cast<unsigned long>(wrapper_.REV.reg),
          static_cast<unsigned long>(wrapper_.MODE.reg),
          unsigned(core_.POWER.b.HSENABLE));
    return true;
}

bool Usb1HostPort::RestartSession(const char* reason, unsigned attempt, unsigned limit) noexcept {
    LOG_W(kTag,
          "%s (DEVCTL=%02X IRQ1=%08lX DRVVBUS=%u), restarting session %u/%u",
          reason,
          unsigned(core_.DEVCTL.reg),
          static_cast<unsigned long>(wrapper_.IRQSTATRAW1.reg),
          unsigned(wrapper_.STAT.b.DRVVBUS),
          attempt,
          limit);
    Stop();

    if (!WaitFor(PortConfig::kVbusFallTimeoutMs, [this] { return IsVbusOff(); })) {
        return LogPortFailure("USB1 VBUS did not fall before session restart");
    }
    DelayMs(PortConfig::kVbusOffDelayMs);
    if (!IsVbusOff()) {
        return LogPortFailure("USB1 VBUS rose with the session stopped");
    }
    return ResetAndStartSession();
}

Usb1HostPort::ConnectOutcome Usb1HostPort::WaitForAttach(ConnectOutcome restart_cause,
                                                         uint32_t vbus_valid_at_ms,
                                                         AttachWait wait,
                                                         IdleCallback on_idle) noexcept {
    const bool settle_vbus = (restart_cause == ConnectOutcome::kVbusFault);
    AttachTracker tracker(settle_vbus, vbus_valid_at_ms);
    bool power_lost = false;
    uint32_t edges_seen = 0;

    const auto attach_or_fault = [&] {
        const uint32_t events = wrapper_.IRQSTATRAW1.reg;
        if (events & WrapperIrq1::kBusErrors) return true;

        MUSB_DEVCTL_reg_t device{};
        device.reg = core_.DEVCTL.reg;
        if (!IsVbusValid(device)) {
            power_lost = true;
            return true;
        }

        const uint32_t changes = events & WrapperIrq1::kAttachEvents;
        if (changes) {
            edges_seen |= changes;
            wrapper_.IRQSTAT1.reg = changes;
            tracker.OnAttachEdge(changes, device);
        }

        tracker.SampleLiveLineState(device);
        if (on_idle != nullptr) on_idle();
        return tracker.IsDebounced();
    };

    for (;;) {
        const bool done = WaitFor(PortConfig::kConnectTimeoutMs, attach_or_fault);
        const ConnectOutcome status =
            ClassifyStartupEvents(wrapper_.IRQSTATRAW1.reg & WrapperIrq1::kBusErrors);
        if (status != ConnectOutcome::kReady) return status;
        if (power_lost) return ConnectOutcome::kVbusFault;
        if (done) break;
        if (wait == AttachWait::kFifteenSeconds) {
            LogPortFailure("USB1 attach timeout (15 s)");
            return ConnectOutcome::kFailed;
        }
        LOG_W(kTag,
              "Waiting for USB device (DEVCTL=%02X DRVVBUS=%u attach_edges=%02lX)",
              unsigned(core_.DEVCTL.reg),
              unsigned(wrapper_.STAT.b.DRVVBUS),
              static_cast<unsigned long>(edges_seen));
    }
    if (!tracker.connected_by_event()) {
        LOG_I(kTag, "USB1 attach confirmed by stable DEVCTL=%02X", unsigned(core_.DEVCTL.reg));
    }
    if (settle_vbus) {
        LOG_I(kTag,
              "USB1 VBUS stable for %lu ms after recovery",
              static_cast<unsigned long>(PortConfig::kVbusRecoveryStableMs));
    }
    return ConnectOutcome::kReady;
}

Usb1HostPort::ConnectOutcome Usb1HostPort::WaitForConnection(ConnectOutcome restart_cause,
                                                             AttachWait wait,
                                                             StartupTrace& trace,
                                                             IdleCallback on_idle) noexcept {
    const bool vbus_responded = WaitFor(PortConfig::kVbusRiseTimeoutMs, [this] {
        return (wrapper_.IRQSTATRAW1.reg & WrapperIrq1::kBusErrors) ||
               (wrapper_.STAT.b.DRVVBUS && core_.DEVCTL.b.VBUS == VbusThreshold::kValid);
    });

    const ConnectOutcome startup =
        ClassifyStartupEvents(wrapper_.IRQSTATRAW1.reg & WrapperIrq1::kBusErrors);
    if (startup != ConnectOutcome::kReady) {
        return startup;
    }
    if (!vbus_responded) {
        LogPortFailure("USB1 VBUS did not reach valid state");
        return ConnectOutcome::kFailed;
    }

    const uint32_t vbus_valid_at_ms = NowMs();
    LOG_I(
        kTag,
        "VBUS valid, DRVVBUS=%u; %s",
        unsigned(wrapper_.STAT.b.DRVVBUS),
        wait == AttachWait::kUntilAttached ? "waiting for USB device"
                                           : "waiting for attach (15 s)");

    if (on_idle != nullptr) on_idle();
    const ConnectOutcome attach = WaitForAttach(restart_cause, vbus_valid_at_ms, wait, on_idle);
    if (attach != ConnectOutcome::kReady) {
        return attach;
    }

    // CONNECT may be latched before the sampled role is ready for bus reset.
    trace.Capture("WAIT_HOST_MODE begin", *this);
    (void)WaitFor(PortConfig::kHostModeTimeoutMs, [this] {
        MUSB_DEVCTL_reg_t state{};
        state.reg = core_.DEVCTL.reg;
        return state.b.HOSTMODE || !IsVbusValid(state) ||
               (wrapper_.IRQSTATRAW1.reg & WrapperIrq1::kFailureEvents);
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

Usb1HostPort::ConnectOutcome Usb1HostPort::ResetBus(StartupTrace& trace) noexcept {
    MUSB_POWER_reg_t power{};
    power.reg = core_.POWER.reg;
    power.b.RESET = 1;
    core_.POWER.reg = power.reg;

    trace.Capture("RESET_ASSERTED begin", *this);
    const bool reset_complete = IsBusStable(PortConfig::kResetHoldMs);
    trace.Capture("RESET_ASSERTED end", *this);
    power.b.RESET = 0;
    core_.POWER.reg = power.reg;

    trace.Capture("RESET_DEASSERTED", *this);
    if (!reset_complete || !IsBusStable(PortConfig::kResetRecoveryMs)) {
        const auto events =
            trace.ReadIrq1(reset_complete ? "RESET_RECOVERY event" : "RESET_ABORT", *this);
        const auto outcome = ClassifyStartupEvents(events & WrapperIrq1::kFailureEvents);
        if (outcome != ConnectOutcome::kReady) return outcome;
        LogPortFailure("USB1 bus event during reset/recovery");
        return ConnectOutcome::kFailed;
    }
    trace.Capture("RESET_RECOVERY end", *this);

    MUSB_DEVCTL_reg_t devctl{};
    devctl.reg = core_.DEVCTL.reg;
    if (!IsVbusValid(devctl)) {
        return ConnectOutcome::kVbusFault;
    }
    if (!devctl.b.HOSTMODE) {
        LogPortFailure("USB1 lost HOSTMODE during reset/recovery");
        return ConnectOutcome::kFailed;
    }

    speed_ =
        core_.POWER.b.HSMODE
            ? Speed::kHigh
            : (devctl.b.LSDEV ? Speed::kLow : (devctl.b.FSDEV ? Speed::kFull : Speed::kUnknown));
    if (speed_ == Speed::kUnknown) {
        LogPortFailure("USB1 could not determine device speed");
        return ConnectOutcome::kFailed;
    }

    MUSB_TYPE0_reg_t type{};
    type.b.SPEED = static_cast<uint8_t>(speed_);
    core_.EP0.TYPE0.reg = type.reg;
    core_.TARGET0.TXFUNCADDR.reg = 0;
    core_.TARGET0.TXHUBADDR.reg = 0;
    core_.TARGET0.TXHUBPORT.reg = 0;
    core_.EP0.NAKLIMIT0.reg = 0;

    LOG_I(kTag,
          "Device attached, reset complete, %s (DEVCTL=%02X POWER=%02X)",
          SpeedName(speed_),
          unsigned(devctl.reg),
          unsigned(core_.POWER.reg));
    return ConnectOutcome::kReady;
}

bool Usb1HostPort::Connect(AttachWait wait, IdleCallback on_idle) noexcept {
    ConnectOutcome restart_cause = ConnectOutcome::kReady;
    unsigned vbus_restarts = 0;
    unsigned attempt = 0;

    for (;;) {
        StartupTrace trace;
        ConnectOutcome outcome = WaitForConnection(restart_cause, wait, trace, on_idle);
        if (outcome == ConnectOutcome::kReady) {
            outcome = ResetBus(trace);
        }
        trace.Print(++attempt);
        if (outcome == ConnectOutcome::kReady) {
            return true;
        }
        if (outcome == ConnectOutcome::kFailed) {
            return false;
        }
        if (outcome == ConnectOutcome::kDisconnected) {
            if (wait == AttachWait::kFifteenSeconds) {
                return LogPortFailure("USB1 device disconnected before EP0");
            }
            LOG_W(kTag, "USB1 disconnected during attach/reset; waiting again");
            continue;
        }

        if (outcome == ConnectOutcome::kVbusFault) {
            if (vbus_restarts == PortConfig::kMaxVbusRestarts) {
                return LogPortFailure("USB1 VBUS fault; recovery attempts exhausted");
            }
            ++vbus_restarts;
            if (!RestartSession("USB1 VBUS fault before EP0",
                                vbus_restarts,
                                PortConfig::kMaxVbusRestarts)) {
                return false;
            }
        } else {
            if (restart_cause != ConnectOutcome::kReady) {
                return LogPortFailure("USB1 HOSTMODE timeout after session restart");
            }
            if (!RestartSession("USB1 HOSTMODE timeout", 1, 1)) {
                return false;
            }
        }
        restart_cause = outcome;
    }
}

bool Usb1HostPort::WaitEp0Phase(Ep0Phase phase, uint16_t command) noexcept {
    wrapper_.IRQSTAT0.reg = WrapperIrq0::kEp0;
    core_.EP0.CSR0.reg = static_cast<uint16_t>(command | HostCsr0::kErrorMask);

    uint32_t bus_events = 0;
    const bool completed = WaitFor(PortConfig::kEp0TimeoutMs, [&] {
        bus_events = wrapper_.IRQSTAT1.reg & WrapperIrq1::kFailureEvents;
        return bus_events != 0 || (core_.EP0.CSR0.reg & HostCsr0::kErrorMask) != 0 ||
               (wrapper_.IRQSTAT0.reg & WrapperIrq0::kEp0) != 0;
    });

    // Read CSR0 after the wrapper event as well, in case it arrived after the first read.
    const uint16_t csr = core_.EP0.CSR0.reg;
    const auto fail = [this, phase](const char* reason) noexcept {
        LogEp0Failure(phase, reason);
        if (core_.EP0.CSR0.reg & (HostCsr0::kRxReady | HostCsr0::kTxReady)) {
            MUSB_CSR0_HOST_reg_t flush{};
            flush.b.FLUSHFIFO = 1;
            core_.EP0.CSR0.reg = flush.reg;
        }
        core_.EP0.CSR0.reg = 0;  // Clear W0C RXSTALL/ERROR/NAKTIMEOUT for subsequent EP0 transfers.
        wrapper_.IRQSTAT0.reg = WrapperIrq0::kEp0;
        return false;
    };

    if (const char* reason = PortErrorReason(bus_events | wrapper_.IRQSTAT1.reg)) {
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
        (phase == Ep0Phase::kSetup || phase == Ep0Phase::kStatusOut) && (csr & HostCsr0::kTxReady);
    if (bad_data_in || bad_status_in || bad_tx) {
        return fail("unexpected CSR0 state");
    }

    wrapper_.IRQSTAT0.reg = WrapperIrq0::kEp0;
    return true;
}

bool Usb1HostPort::SendSetup(const SetupPacket& setup) noexcept {
    // Write precisely eight bytes. The address of the FIFO port stays fixed.
    for (const uint8_t byte : setup.ToBytes()) {
        core_.FIFO[0].reg8 = byte;
    }
    return WaitEp0Phase(Ep0Phase::kSetup, HostCsr0::kSetupPacket | HostCsr0::kTxReady);
}

bool Usb1HostPort::ControlIn(const SetupPacket& setup,
                             uint8_t* buffer,
                             size_t length,
                             uint8_t max_packet,
                             size_t* bytes_received) noexcept {
    if (!SendSetup(setup)) {
        return false;
    }

    size_t received = 0;
    while (received < length) {
        // RequestPacket clears RXPKTRDY for the previous packet after its FIFO is drained.
        if (!WaitEp0Phase(Ep0Phase::kDataIn, HostCsr0::kRequestPacket)) {
            return false;
        }
        const size_t count = core_.EP0.COUNT0.b.COUNT;
        if (count > max_packet || count > (length - received)) {
            return LogEp0Failure(Ep0Phase::kDataIn, "packet length exceeds request or EP0 limit");
        }
        for (size_t i = 0; i < count; ++i) {
            buffer[received++] = core_.FIFO[0].reg8;
        }
        if (count < max_packet) {
            break;
        }
    }

    if (!WaitEp0Phase(Ep0Phase::kStatusOut,
                      HostCsr0::kStatusPacket | HostCsr0::kTxReady | HostCsr0::kDisablePing)) {
        return false;
    }
    core_.EP0.CSR0.reg = 0;

    if (bytes_received != nullptr) {
        *bytes_received = received;
    }
    return true;
}

bool Usb1HostPort::ControlNoData(const SetupPacket& setup) noexcept {
    if (!SendSetup(setup) || !WaitEp0Phase(Ep0Phase::kStatusIn,
                                           HostCsr0::kStatusPacket | HostCsr0::kRequestPacket |
                                               HostCsr0::kDisablePing)) {
        return false;
    }
    if ((core_.EP0.CSR0.reg & HostCsr0::kRxReady) && core_.EP0.COUNT0.b.COUNT != 0) {
        return LogEp0Failure(Ep0Phase::kStatusIn, "status packet was not zero length");
    }
    core_.EP0.CSR0.reg = 0;
    return true;
}

bool Usb1HostPort::SetDeviceAddress(uint8_t address) noexcept {
    if (!ControlNoData(SetupPacket::SetAddress(address))) {
        return false;
    }
    if (!IsBusStable(PortConfig::kSetAddressRecoveryMs)) {
        return LogPortFailure("USB1 bus event after SET_ADDRESS");
    }
    core_.TARGET0.TXFUNCADDR.reg = address;  // EP0 uses this for both directions.
    return true;
}

bool Usb1HostPort::ConfigureInterruptIn(uint8_t device_address,
                                        uint8_t endpoint_address,
                                        uint16_t max_packet,
                                        uint8_t interval) noexcept {
    const uint8_t target_ep = endpoint_address & 0x0Fu;
    const uint16_t speed_max_packet =
        (speed_ == Speed::kFull) ? 64u : (speed_ == Speed::kLow ? 8u : 0u);
    if (speed_max_packet == 0 || device_address == 0 || device_address > 127 ||
        (endpoint_address & 0xF0u) != 0x80 || target_ep == 0 || max_packet == 0 ||
        max_packet > speed_max_packet || interval == 0 || interrupt_in_max_packet_ != 0) {
        return LogPortFailure("Unsupported Interrupt IN setup");
    }

    auto& ep = core_.EP[kInterruptInEpIndex];
    auto& target = core_.TARGET[kInterruptInEpIndex];
    const auto index = core_.INDEX.reg;
    core_.INDEX.reg = kInterruptInLocalEp;
    MUSB_FIFOSZ_reg_t fifo_size{};
    for (unsigned bytes = 8; bytes < max_packet; bytes <<= 1)
        ++fifo_size.b.SZ;
    core_.RXFIFOSZ.reg = fifo_size.reg;
    core_.RXFIFOADD.reg = kInterruptInFifoOffset / 8;
    core_.INDEX.reg = index;

    target.RXFUNCADDR.reg = device_address;
    target.RXHUBADDR.reg = 0;
    target.RXHUBPORT.reg = 0;
    MUSB_TYPE_reg_t type{};
    type.b.TARGET_EP = target_ep;
    type.b.PROTOCOL = 3;  // Interrupt.
    type.b.SPEED = static_cast<uint8_t>(speed_);
    ep.RXTYPE.reg = type.reg;
    ep.RXMAXP.reg = max_packet;
    ep.RXINTERVAL.reg = interval;
    ep.RXCSR.reg = HostRxCsr::kClearToggle |
                   ((ep.RXCSR.reg & HostRxCsr::kPacketReady) ? HostRxCsr::kFlushFifo : 0u);
    // Use CSR polling. DMA, AUTOREQ, AUTOCLEAR and the RX IRQ remain disabled.
    interrupt_in_max_packet_ = max_packet;
    LOG_I(kTag,
          "Interrupt IN 0x%02X -> local RX EP%u, max=%u interval=%u frame(s)",
          unsigned(endpoint_address),
          kInterruptInLocalEp,
          unsigned(max_packet),
          unsigned(interval));
    return true;
}

Usb1HostPort::InterruptInResult Usb1HostPort::PollInterruptIn(uint8_t* buffer,
                                                              size_t capacity,
                                                              size_t& received) noexcept {
    received = 0;
    if (interrupt_in_max_packet_ == 0) return InterruptInResult::kFailed;

    const uint32_t bus_events = wrapper_.IRQSTATRAW1.reg & WrapperIrq1::kFailureEvents;
    if (bus_events & WrapperIrq1::kBusErrors) {
        LogPortFailure(PortErrorReason(bus_events));
        return InterruptInResult::kFailed;
    }
    MUSB_DEVCTL_reg_t devctl{};
    devctl.reg = core_.DEVCTL.reg;
    if (!IsVbusValid(devctl)) {
        LogPortFailure("USB1 lost VBUS in Interrupt IN");
        return InterruptInResult::kFailed;
    }
    if ((bus_events & WrapperIrq1::kDisconnect) || !devctl.b.HOSTMODE) {
        const uint32_t raw_irq1 = wrapper_.IRQSTATRAW1.reg;
        LOG_I(kTag,
              "USB1 device disconnected in Interrupt IN "
              "(IRQ0=%08lX IRQ1=%08lX DEVCTL=%02X POWER=%02X DRVVBUS=%u)",
              static_cast<unsigned long>(wrapper_.IRQSTATRAW0.reg),
              static_cast<unsigned long>(raw_irq1),
              unsigned(devctl.reg),
              unsigned(core_.POWER.reg),
              unsigned(wrapper_.STAT.b.DRVVBUS));
        if (raw_irq1 & WrapperIrq1::kDisconnect) {
            wrapper_.IRQSTAT1.reg = WrapperIrq1::kDisconnect;
        }
        return InterruptInResult::kFailed;
    }

    auto& ep = core_.EP[kInterruptInEpIndex];
    const uint16_t csr = ep.RXCSR.reg;
    if (csr & HostRxCsr::kHardErrors) {
        LOG_E(kTag, "Interrupt IN failed (RXCSR=%04X)", unsigned(csr));
        return InterruptInResult::kFailed;
    }
    if (csr & HostRxCsr::kPacketReady) {
        const size_t count = ep.RXCOUNT.b.COUNT;
        if (count > interrupt_in_max_packet_ || count > capacity) {
            ep.RXCSR.reg = HostRxCsr::kFlushFifo | HostRxCsr::kPreserveStatus;
            LOG_E(kTag,
                  "Interrupt IN packet exceeds buffer or endpoint limit (%u)",
                  unsigned(count));
            return InterruptInResult::kFailed;
        }
        for (size_t i = 0; i < count; ++i)
            buffer[i] = core_.FIFO[kInterruptInLocalEp].reg8;
        ep.RXCSR.reg = HostRxCsr::kHardErrors;  // Acknowledge the packet after draining the FIFO.
        received = count;
        return InterruptInResult::kPacket;
    }
    if (csr & HostRxCsr::kDataError) {
        // A NAK/idle indication leaves the periodic pipe active.
        ep.RXCSR.reg = (csr & HostRxCsr::kRequestPacket) |
                       (HostRxCsr::kPreserveStatus & ~HostRxCsr::kDataError);
    } else if (!(csr & HostRxCsr::kRequestPacket)) {
        ep.RXCSR.reg = HostRxCsr::kRequestPacket | HostRxCsr::kPreserveStatus;
    }
    return InterruptInResult::kPending;
}

}  // namespace usb1_example
