#include "hal/USB/tusb_hcd_am335x.hpp"

#include <cstddef>
#include <cstdint>

#include "hal/USB/Endpoint.hpp"
#include "hal/USB/FifoAllocator.hpp"
#include "hal/USB/UsbIrq.hpp"
#include "hal/USB/UsbSubsystem.hpp"
#include "hal/USB/UsbClockCheck.hpp"
#include "log/log.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "tusb.h"
#if CFG_TUH_ENABLED
#include "host/hcd.h"
#include "host/usbh.h"
#endif
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#if CFG_TUH_ENABLED

namespace {

using namespace HAL::USB;
using namespace REGS::USB;

constexpr char kTag[] = "tusb_hcd";
constexpr size_t kMaxLocalPipes = 15;   // Local endpoints 1..15 (TX and RX each).
constexpr size_t kMaxDeviceSlots = 16;  // daddr 0..15 (supports hubs + multiple devices).

enum class Ep0Stage : uint8_t {
    kIdle,
    kSetup,
    kDataIn,
    kDataOut,
    kStatusIn,
    kStatusOut,
};

struct PipeSlot {
    Endpoint ep{};
    bool opened = false;
    bool active = false;
    uint8_t dev_addr = 0;
    uint8_t ep_addr = 0;  // Includes bit 7 direction.
    TransferType type = TransferType::kInterrupt;
    uint16_t mps = 0;
    uint8_t* buf = nullptr;
    uint16_t total_len = 0;
    uint16_t xferred = 0;
    uint16_t in_flight = 0;
};

struct PortState {
    bool initialized = false;
    bool allow_high_speed = false;
    bool vbus_seen_valid = false;
    bool vbus_fault_pending = false;
    bool in_bus_reset = false;
    bool attach_notified = false;
    uint32_t session_start_ms = 0;
    uint32_t vbus_valid_at_ms = 0;
    uint32_t vbus_recovery_until_ms = 0;
    uint32_t line_seen_at_ms = 0;
    uint32_t hostmode_stuck_at_ms = 0;
    unsigned vbus_restarts = 0;
    unsigned hostmode_restarts = 0;

    // Pending wrapper IRQ snapshots handed from UsbIrq::Dispatch -> tusb_int_handler().
    volatile uint32_t isr_ep_status = 0;
    volatile uint32_t isr_usb_status = 0;

    FifoAllocator fifo_allocator{};
    Endpoint ep0{};

    // EP0 control transfer state.
    Ep0Stage ep0_stage = Ep0Stage::kIdle;
    uint8_t ep0_daddr = 0;
    bool ep0_req_dir_in = false;
    uint8_t* ep0_buf = nullptr;
    uint16_t ep0_total_len = 0;
    uint16_t ep0_xferred = 0;
    uint16_t ep0_in_flight = 0;
    uint8_t ctl_mps[kMaxDeviceSlots]{};

    // Separate local pipe tables for RX (IN) and TX (OUT) on local EP1..15.
    PipeSlot rx_pipes[kMaxLocalPipes]{};
    PipeSlot tx_pipes[kMaxLocalPipes]{};

    // Diagnostic counters.
    volatile uint32_t attach_events = 0;
    volatile uint32_t remove_events = 0;
    volatile uint32_t vbus_recoveries = 0;
    volatile uint32_t hostmode_recoveries = 0;
    volatile uint32_t xfer_completed = 0;
    volatile uint32_t xfer_errors = 0;
};

PortState s_ports[kPortCount]{};

[[nodiscard]] constexpr bool IsValidRhport(uint8_t rhport) noexcept {
    return rhport < kPortCount;
}

[[nodiscard]] constexpr PortId ToPortId(uint8_t rhport) noexcept {
    return rhport == 0u ? PortId::kUsb0 : PortId::kUsb1;
}

[[nodiscard]] constexpr Speed ToHalSpeed(uint8_t tusb_speed) noexcept {
    switch (static_cast<tusb_speed_t>(tusb_speed)) {
        case TUSB_SPEED_HIGH:
            return Speed::kHigh;
        case TUSB_SPEED_FULL:
            return Speed::kFull;
        case TUSB_SPEED_LOW:
            return Speed::kLow;
        default:
            return Speed::kUnknown;
    }
}

[[nodiscard]] constexpr TransferType ToHalTransferType(uint8_t xfer) noexcept {
    switch (xfer) {
        case TUSB_XFER_CONTROL:
            return TransferType::kControl;
        case TUSB_XFER_ISOCHRONOUS:
            return TransferType::kIsochronous;
        case TUSB_XFER_BULK:
            return TransferType::kBulk;
        default:
            return TransferType::kInterrupt;
    }
}

[[nodiscard]] bool IsVbusValid(PortId port) noexcept {
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::HostCore(port);
    MUSB_DEVCTL_reg_t devctl{};
    devctl.reg = core.DEVCTL.reg;
    return devctl.b.SESSION && devctl.b.VBUS == VbusThreshold::kValid && wrap.STAT.b.DRVVBUS;
}

[[nodiscard]] bool IsVbusOff(PortId port) noexcept {
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::HostCore(port);
    return !wrap.STAT.b.DRVVBUS && core.DEVCTL.b.VBUS < VbusThreshold::kAValid;
}

void EmitXferComplete(uint8_t rhport,
                      uint8_t dev_addr,
                      uint8_t ep_addr,
                      uint32_t xferred_bytes,
                      xfer_result_t result,
                      bool in_isr) noexcept {
    auto& st = s_ports[rhport];
    if (result == XFER_RESULT_SUCCESS) {
        st.xfer_completed = st.xfer_completed + 1u;
    } else {
        st.xfer_errors = st.xfer_errors + 1u;
    }

    hcd_event_t event{};
    event.rhport = rhport;
    event.event_id = HCD_EVENT_XFER_COMPLETE;
    event.dev_addr = dev_addr;
    event.xfer_complete.ep_addr = ep_addr;
    event.xfer_complete.result = static_cast<uint8_t>(result);
    event.xfer_complete.len = xferred_bytes;
    hcd_event_handler(&event, in_isr);
}

void EmitAttach(uint8_t rhport, bool in_isr) noexcept {
    auto& st = s_ports[rhport];
    st.attach_notified = true;
    st.attach_events = st.attach_events + 1u;
    hcd_event_device_attach(rhport, in_isr);
}

void EmitRemove(uint8_t rhport, bool in_isr) noexcept {
    auto& st = s_ports[rhport];
    st.attach_notified = false;
    st.line_seen_at_ms = 0;
    st.in_bus_reset = false;
    st.ep0_stage = Ep0Stage::kIdle;
    st.remove_events = st.remove_events + 1u;
    hcd_event_device_remove(rhport, in_isr);
}

void ResetAllPipes(PortState& st, PortId port) noexcept {
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::HostCore(port);

    for (size_t i = 0; i < kMaxLocalPipes; ++i) {
        if (st.rx_pipes[i].opened) {
            const uint8_t lep = st.rx_pipes[i].ep.local_ep();
            wrap.IRQENABLECLR0.reg = WrapperIrq0::RxEp(lep);
            core.INTRRXE.reg = static_cast<uint16_t>(core.INTRRXE.reg & ~(1u << lep));
            st.rx_pipes[i].ep.ResetHost(&st.fifo_allocator);
            st.rx_pipes[i].opened = false;
            st.rx_pipes[i].active = false;
            st.rx_pipes[i].dev_addr = 0;
            st.rx_pipes[i].ep_addr = 0;
        }
        if (st.tx_pipes[i].opened) {
            const uint8_t lep = st.tx_pipes[i].ep.local_ep();
            wrap.IRQENABLECLR0.reg = WrapperIrq0::TxEp(lep);
            core.INTRTXE.reg = static_cast<uint16_t>(core.INTRTXE.reg & ~(1u << lep));
            st.tx_pipes[i].ep.ResetHost(&st.fifo_allocator);
            st.tx_pipes[i].opened = false;
            st.tx_pipes[i].active = false;
            st.tx_pipes[i].dev_addr = 0;
            st.tx_pipes[i].ep_addr = 0;
        }
    }
    st.ep0.ResetHost(nullptr);
    st.ep0_stage = Ep0Stage::kIdle;
    st.fifo_allocator.Reset();
    for (size_t i = 0; i < kMaxDeviceSlots; ++i) {
        st.ctl_mps[i] = 8u;
    }
}

void OnUsbIrq(PortId port, const IrqEvents& events, void* context) noexcept {
    auto* st = static_cast<PortState*>(context);
    if (st == nullptr || !st->initialized) {
        return;
    }
    st->isr_ep_status |= events.ep_status;
    st->isr_usb_status |= events.usb_status;
    hcd_int_handler(static_cast<uint8_t>(port), true);
}

[[nodiscard]] bool ResetAndStartHostSession(uint8_t rhport) noexcept {
    const PortId port = ToPortId(rhport);
    auto& st = s_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::HostCore(port);

    UsbIrq::DisablePort(port);

    st.fifo_allocator.Reset();
    st.ep0.Bind(core, 0);
    for (size_t i = 0; i < kMaxLocalPipes; ++i) {
        st.rx_pipes[i] = {};
        st.rx_pipes[i].ep.Bind(core, static_cast<uint8_t>(i + 1u));
        st.tx_pipes[i] = {};
        st.tx_pipes[i].ep.Bind(core, static_cast<uint8_t>(i + 1u));
    }
    for (size_t i = 0; i < kMaxDeviceSlots; ++i) {
        st.ctl_mps[i] = 8u;
    }
    st.ep0_stage = Ep0Stage::kIdle;
    st.attach_notified = false;
    st.in_bus_reset = false;
    st.vbus_seen_valid = false;
    st.vbus_fault_pending = false;
    st.line_seen_at_ms = 0;
    st.hostmode_stuck_at_ms = 0;

    if (!UsbSubsystem::ResetWrapper(port)) {
        return false;
    }
    UsbSubsystem::ConfigureRole(port, Role::kHost);

    wrap.IRQENABLECLR0.reg = WrapperIrq0::kAllSources;
    wrap.IRQENABLECLR1.reg = WrapperIrq1::kAllSources;
    {
        const IrqGuard guard;
        st.isr_ep_status = 0;
        st.isr_usb_status = 0;
        wrap.IRQSTAT0.reg = WrapperIrq0::kAllSources;
        wrap.IRQSTAT1.reg = WrapperIrq1::kAllSources;
    }

    core.INTRTXE.reg = WrapperIrq0::kEp0;
    core.INTRRXE.reg = 0;
    core.INTRUSBE.reg = WrapperIrq1::kPortEvents;
    wrap.IRQENABLESET0.reg = WrapperIrq0::kEp0;
    wrap.IRQENABLESET1.reg = WrapperIrq1::kPortEvents;

    MUSB_POWER_reg_t power{};
    power.b.HSENABLE = st.allow_high_speed ? 1u : 0u;
    core.POWER.reg = power.reg;

    st.ep0.SetHostEp0Target(0);
    core.EP0.NAKLIMIT0.reg = 0;

    UsbIrq::RegisterPort(port, &OnUsbIrq, &st);

    MUSB_DEVCTL_reg_t session{};
    session.b.SESSION = 1;
    core.DEVCTL.reg = session.reg;
    DataSyncBarrier();

    st.session_start_ms = NowMs();
    LOG_I(kTag,
          "%s TinyUSB HCD started (USBSS=%08lX WRAP=%08lX MODE=%03lX HS=%u)",
          PortName(port),
          static_cast<unsigned long>(AM335x_USBSS->REVREG.reg),
          static_cast<unsigned long>(wrap.REV.reg),
          static_cast<unsigned long>(wrap.MODE.reg),
          unsigned(core.POWER.b.HSENABLE));
    return true;
}

[[nodiscard]] bool RestartSessionForRecovery(uint8_t rhport,
                                             [[maybe_unused]] const char* reason,
                                             bool vbus_recovery) noexcept {
    const PortId port = ToPortId(rhport);
    auto& st = s_ports[rhport];
    auto& core = UsbSubsystem::HostCore(port);

    LOG_W(kTag,
          "%s HCD %s (DEVCTL=%02X DRVVBUS=%u); restarting session",
          PortName(port),
          reason,
          unsigned(core.DEVCTL.reg),
          unsigned(UsbSubsystem::Wrapper(port).STAT.b.DRVVBUS));

    const bool was_attached = st.attach_notified;
    UsbIrq::DisablePort(port);
    ResetAllPipes(st, port);
    core.DEVCTL.reg = 0;
    DataSyncBarrier();

    if (was_attached) {
        EmitRemove(rhport, false);
    }

    (void)WaitFor(PortTimings::kVbusFallTimeoutMs, [port] { return IsVbusOff(port); });
    DelayMs(PortTimings::kVbusOffDelayMs);

    if (!ResetAndStartHostSession(rhport)) {
        return false;
    }
    if (vbus_recovery) {
        st.vbus_recovery_until_ms = NowMs() + PortTimings::kVbusRecoveryStableMs;
    }
    UsbIrq::EnablePort(port);
    return true;
}

[[nodiscard]] PipeSlot* FindPipe(PortState& st, uint8_t dev_addr, uint8_t ep_addr) noexcept {
    PipeSlot* table = tu_edpt_dir(ep_addr) == TUSB_DIR_IN ? st.rx_pipes : st.tx_pipes;
    for (size_t i = 0; i < kMaxLocalPipes; ++i) {
        if (table[i].opened && table[i].dev_addr == dev_addr && table[i].ep_addr == ep_addr) {
            return &table[i];
        }
    }
    return nullptr;
}

void StartTxPipePacket(PipeSlot& slot) noexcept {
    const uint16_t remaining = static_cast<uint16_t>(slot.total_len - slot.xferred);
    const uint16_t chunk = remaining < slot.mps ? remaining : slot.mps;
    if (chunk > 0 && slot.buf != nullptr) {
        slot.ep.WriteFifo(slot.buf + slot.xferred, chunk);
    }
    slot.in_flight = chunk;
    slot.ep.WriteTxCsr(HostTxCsr::kModeTx | HostTxCsr::kTxReady | HostTxCsr::kHardErrors);
}

void StartEp0DataOutPacket(PortState& st) noexcept {
    const uint8_t mps = st.ep0_daddr < kMaxDeviceSlots ? st.ctl_mps[st.ep0_daddr] : 8u;
    const uint16_t remaining = static_cast<uint16_t>(st.ep0_total_len - st.ep0_xferred);
    const uint16_t chunk = remaining < mps ? remaining : mps;
    if (chunk > 0 && st.ep0_buf != nullptr) {
        st.ep0.WriteFifo(st.ep0_buf + st.ep0_xferred, chunk);
    }
    st.ep0_in_flight = chunk;
    st.ep0.WriteCsr0(HostCsr0::kTxReady | HostCsr0::kErrorMask);
}

void ProcessEp0Irq(uint8_t rhport, bool in_isr) noexcept {
    auto& st = s_ports[rhport];
    const uint16_t csr = st.ep0.ReadCsr0();
    const Ep0Stage stage = st.ep0_stage;
    if (stage == Ep0Stage::kIdle) {
        if (csr & (HostCsr0::kRxReady | HostCsr0::kErrorMask)) {
            st.ep0.FlushHost();
            st.ep0.WriteCsr0(0);
        }
        return;
    }

    const uint8_t daddr = st.ep0_daddr;
    uint8_t ep_addr = tu_edpt_addr(0, TUSB_DIR_OUT);
    if (stage == Ep0Stage::kDataIn || stage == Ep0Stage::kStatusIn) {
        ep_addr = tu_edpt_addr(0, TUSB_DIR_IN);
    }

    if (csr & HostCsr0::kErrorMask) {
        st.ep0.FlushHost();
        st.ep0.WriteCsr0(0);
        st.ep0_stage = Ep0Stage::kIdle;
        const xfer_result_t res =
            (csr & HostCsr0::kRxStall) ? XFER_RESULT_STALLED : XFER_RESULT_FAILED;
        EmitXferComplete(rhport, daddr, ep_addr, st.ep0_xferred, res, in_isr);
        return;
    }

    switch (stage) {
        case Ep0Stage::kSetup:
            st.ep0_stage = Ep0Stage::kIdle;
            EmitXferComplete(rhport, daddr, ep_addr, 8u, XFER_RESULT_SUCCESS, in_isr);
            break;

        case Ep0Stage::kDataIn: {
            if (!(csr & HostCsr0::kRxReady)) {
                return;
            }
            const uint8_t mps = daddr < kMaxDeviceSlots ? st.ctl_mps[daddr] : 8u;
            const uint16_t count = st.ep0.ReadCount0();
            const uint16_t remaining = static_cast<uint16_t>(st.ep0_total_len - st.ep0_xferred);
            const uint16_t take = count < remaining ? count : remaining;
            if (take > 0 && st.ep0_buf != nullptr) {
                st.ep0.ReadFifo(st.ep0_buf + st.ep0_xferred, take);
            }
            if (count > take) {
                st.ep0.FlushHost();
            }
            st.ep0_xferred = static_cast<uint16_t>(st.ep0_xferred + take);

            if (count < mps || st.ep0_xferred >= st.ep0_total_len) {
                st.ep0.WriteCsr0(HostCsr0::kErrorMask);
                st.ep0_stage = Ep0Stage::kIdle;
                EmitXferComplete(rhport, daddr, ep_addr, st.ep0_xferred, XFER_RESULT_SUCCESS,
                                 in_isr);
            } else {
                st.ep0.WriteCsr0(HostCsr0::kRequestPacket | HostCsr0::kErrorMask);
            }
            break;
        }

        case Ep0Stage::kDataOut:
            st.ep0_xferred = static_cast<uint16_t>(st.ep0_xferred + st.ep0_in_flight);
            st.ep0_in_flight = 0;
            if (st.ep0_xferred >= st.ep0_total_len) {
                st.ep0_stage = Ep0Stage::kIdle;
                EmitXferComplete(rhport, daddr, ep_addr, st.ep0_xferred, XFER_RESULT_SUCCESS,
                                 in_isr);
            } else {
                StartEp0DataOutPacket(st);
            }
            break;

        case Ep0Stage::kStatusIn:
            if ((csr & HostCsr0::kRxReady) && st.ep0.ReadCount0() != 0u) {
                st.ep0.FlushHost();
            }
            st.ep0.WriteCsr0(0);
            st.ep0_stage = Ep0Stage::kIdle;
            EmitXferComplete(rhport, daddr, ep_addr, 0u, XFER_RESULT_SUCCESS, in_isr);
            break;

        case Ep0Stage::kStatusOut:
            st.ep0.WriteCsr0(0);
            st.ep0_stage = Ep0Stage::kIdle;
            EmitXferComplete(rhport, daddr, ep_addr, 0u, XFER_RESULT_SUCCESS, in_isr);
            break;

        case Ep0Stage::kIdle:
            break;
    }
}

void ProcessRxPipeIrq(uint8_t rhport, uint8_t local_ep, bool in_isr) noexcept {
    auto& st = s_ports[rhport];
    if (local_ep == 0 || local_ep > kMaxLocalPipes) {
        return;
    }
    auto& slot = st.rx_pipes[local_ep - 1u];
    const uint16_t csr = slot.ep.ReadRxCsr();
    if (!slot.opened || !slot.active) {
        if (csr & HostRxCsr::kPacketReady) {
            slot.ep.FlushHost();
        }
        return;
    }

    if (csr & HostRxCsr::kHardErrors) {
        if (csr & HostRxCsr::kPacketReady) {
            slot.ep.WriteRxCsr(HostRxCsr::kFlushFifo);
        } else {
            slot.ep.WriteRxCsr(0);
        }
        slot.active = false;
        const xfer_result_t res =
            (csr & HostRxCsr::kStall) ? XFER_RESULT_STALLED : XFER_RESULT_FAILED;
        EmitXferComplete(rhport, slot.dev_addr, slot.ep_addr, slot.xferred, res, in_isr);
        return;
    }

    if (csr & HostRxCsr::kPacketReady) {
        const uint16_t count = slot.ep.ReadRxCount();
        const uint16_t remaining = static_cast<uint16_t>(slot.total_len - slot.xferred);
        const uint16_t take = count < remaining ? count : remaining;
        if (take > 0 && slot.buf != nullptr) {
            slot.ep.ReadFifo(slot.buf + slot.xferred, take);
        }
        if (count > take) {
            slot.ep.FlushHost();
        }
        slot.xferred = static_cast<uint16_t>(slot.xferred + take);

        if (count < slot.mps || slot.xferred >= slot.total_len) {
            slot.ep.WriteRxCsr(HostRxCsr::kHardErrors);
            slot.active = false;
            EmitXferComplete(rhport, slot.dev_addr, slot.ep_addr, slot.xferred, XFER_RESULT_SUCCESS,
                             in_isr);
        } else {
            slot.ep.WriteRxCsr(HostRxCsr::kRequestPacket | HostRxCsr::kHardErrors);
        }
        return;
    }

    if (csr & HostRxCsr::kDataError) {
        slot.ep.WriteRxCsr(HostRxCsr::kRequestPacket | HostRxCsr::kPacketReady |
                           HostRxCsr::kHardErrors);
    }
}

void ProcessTxPipeIrq(uint8_t rhport, uint8_t local_ep, bool in_isr) noexcept {
    auto& st = s_ports[rhport];
    if (local_ep == 0 || local_ep > kMaxLocalPipes) {
        return;
    }
    auto& slot = st.tx_pipes[local_ep - 1u];
    const uint16_t csr = slot.ep.ReadTxCsr();
    if (!slot.opened || !slot.active) {
        return;
    }

    if (csr & HostTxCsr::kHardErrors) {
        if (csr & (HostTxCsr::kTxReady | HostTxCsr::kFifoNotEmpty)) {
            slot.ep.WriteTxCsr(HostTxCsr::kModeTx | HostTxCsr::kFlushFifo);
        } else {
            slot.ep.WriteTxCsr(HostTxCsr::kModeTx);
        }
        slot.active = false;
        const xfer_result_t res =
            (csr & HostTxCsr::kRxStall) ? XFER_RESULT_STALLED : XFER_RESULT_FAILED;
        EmitXferComplete(rhport, slot.dev_addr, slot.ep_addr, slot.xferred, res, in_isr);
        return;
    }

    slot.xferred = static_cast<uint16_t>(slot.xferred + slot.in_flight);
    slot.in_flight = 0;
    if (slot.xferred >= slot.total_len) {
        slot.active = false;
        EmitXferComplete(rhport, slot.dev_addr, slot.ep_addr, slot.xferred, XFER_RESULT_SUCCESS,
                         in_isr);
    } else {
        StartTxPipePacket(slot);
    }
}

}  // namespace

// =============================================================================
// HAL::USB::TinyUsbHost companion helpers
// =============================================================================

namespace HAL::USB {

void TinyUsbHost::ServicePort(PortId port) noexcept {
    const uint8_t rhport = static_cast<uint8_t>(port);
    auto& st = s_ports[rhport];
    if (!st.initialized) {
        return;
    }

    auto& core = UsbSubsystem::HostCore(port);
    const uint32_t now = NowMs();

    // 1. Handle VBUS fault latched by ISR or live VBUS drop after it became valid.
    const bool vbus_ok = IsVbusValid(port);
    if (vbus_ok && !st.vbus_seen_valid) {
        st.vbus_seen_valid = true;
        st.vbus_valid_at_ms = now;
        LOG_I(kTag, "%s VBUS valid, DRVVBUS=1", PortName(port));
    }

    if (st.vbus_fault_pending || (st.vbus_seen_valid && !vbus_ok)) {
        st.vbus_fault_pending = false;
        if (st.vbus_restarts < PortTimings::kMaxVbusRestarts) {
            ++st.vbus_restarts;
            st.vbus_recoveries = st.vbus_recoveries + 1u;
            (void)RestartSessionForRecovery(rhport, "VBUS fault", true);
        } else {
            LOG_E(kTag, "%s VBUS recovery attempts exhausted", PortName(port));
            st.vbus_seen_valid = false;
        }
        return;
    }

    if (!vbus_ok) {
        return;
    }

    // Hold off attach notifications during post-VBUS-recovery stabilization window.
    if (st.vbus_recovery_until_ms != 0 &&
        static_cast<int32_t>(now - st.vbus_recovery_until_ms) < 0) {
        return;
    }
    st.vbus_recovery_until_ms = 0;

    MUSB_DEVCTL_reg_t devctl{};
    devctl.reg = core.DEVCTL.reg;
    const bool line_present = !devctl.b.BDEVICE && (devctl.b.FSDEV != devctl.b.LSDEV);

    // 2. Cold-plug detection: device already visible in DEVCTL without a CONNECT IRQ edge.
    if (!st.attach_notified) {
        if (devctl.b.HOSTMODE && line_present) {
            st.hostmode_stuck_at_ms = 0;
            if (st.line_seen_at_ms == 0) {
                st.line_seen_at_ms = now;
            } else if ((now - st.line_seen_at_ms) >= PortTimings::kAttachDebounceMs) {
                LOG_I(kTag,
                      "%s cold-plug attach detected (DEVCTL=%02X)",
                      PortName(port),
                      unsigned(devctl.reg));
                st.vbus_restarts = 0;
                st.hostmode_restarts = 0;
                EmitAttach(rhport, false);
            }
        } else if (!devctl.b.HOSTMODE && line_present) {
            // Cold-start DEVCTL=0x39: device pulls D+/D- but MUSB did not enter HOSTMODE.
            st.line_seen_at_ms = 0;
            if (st.hostmode_stuck_at_ms == 0) {
                st.hostmode_stuck_at_ms = now;
            } else if ((now - st.hostmode_stuck_at_ms) >= PortTimings::kHostModeTimeoutMs &&
                       st.hostmode_restarts < PortTimings::kMaxHostModeRestarts) {
                ++st.hostmode_restarts;
                st.hostmode_recoveries = st.hostmode_recoveries + 1u;
                (void)RestartSessionForRecovery(rhport, "HOSTMODE timeout", false);
            }
        } else {
            st.line_seen_at_ms = 0;
            st.hostmode_stuck_at_ms = 0;
        }
        return;
    }

    // 3. Silent detach guard (skip while bus reset SE0 is actively driven).
    if (!st.in_bus_reset && !hcd_port_connect_status(rhport)) {
        LOG_I(kTag, "%s line detached (DEVCTL=%02X)", PortName(port), unsigned(devctl.reg));
        EmitRemove(rhport, false);
    }
}

TinyUsbHost::Stats TinyUsbHost::GetStats(PortId port) noexcept {
    const uint8_t rhport = static_cast<uint8_t>(port);
    const auto& st = s_ports[rhport];
    Stats out{};
    out.irq_count = UsbIrq::IrqCount(port);
    out.attach_events = st.attach_events;
    out.remove_events = st.remove_events;
    out.vbus_recoveries = st.vbus_recoveries;
    out.hostmode_recoveries = st.hostmode_recoveries;
    out.xfer_completed = st.xfer_completed;
    out.xfer_errors = st.xfer_errors;
    out.fifo_used_bytes = static_cast<uint32_t>(st.fifo_allocator.used_bytes());
    out.vbus_valid = st.initialized && IsVbusValid(port);
    out.device_present = st.initialized && hcd_port_connect_status(rhport);
    return out;
}

}  // namespace HAL::USB

// =============================================================================
// TinyUSB 0.21.0 HCD C Interface
// =============================================================================

extern "C" {

bool hcd_init(uint8_t rhport, const tusb_rhport_init_t* rh_init) {
    if (!IsValidRhport(rhport)) {
        return false;
    }
    const PortId port = ToPortId(rhport);
    auto& st = s_ports[rhport];

    st.allow_high_speed = (rh_init != nullptr && rh_init->speed == TUSB_SPEED_HIGH);
    st.vbus_restarts = 0;
    st.hostmode_restarts = 0;
    st.vbus_recovery_until_ms = 0;
    st.attach_events = 0;
    st.remove_events = 0;
    st.vbus_recoveries = 0;
    st.hostmode_recoveries = 0;
    st.xfer_completed = 0;
    st.xfer_errors = 0;

    if (!UsbSubsystem::EnablePortPhy(port, Role::kHost)) {
        return false;
    }
    if (!ResetAndStartHostSession(rhport)) {
        return false;
    }

    st.initialized = true;
    return true;
}

bool hcd_deinit(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return false;
    }
    const PortId port = ToPortId(rhport);
    auto& st = s_ports[rhport];
    if (!st.initialized) {
        return true;
    }

    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::HostCore(port);

    UsbIrq::DisablePort(port);
    ResetAllPipes(st, port);
    core.DEVCTL.reg = 0;
    wrap.IRQENABLECLR0.reg = WrapperIrq0::kAllSources;
    wrap.IRQENABLECLR1.reg = WrapperIrq1::kAllSources;
    wrap.IRQSTAT0.reg = WrapperIrq0::kAllSources;
    wrap.IRQSTAT1.reg = WrapperIrq1::kAllSources;
    UsbIrq::UnregisterPort(port);
    st.initialized = false;
    DataSyncBarrier();
    return true;
}

void hcd_int_enable(uint8_t rhport) {
    if (IsValidRhport(rhport)) {
        UsbIrq::EnablePort(ToPortId(rhport));
    }
}

void hcd_int_disable(uint8_t rhport) {
    if (IsValidRhport(rhport)) {
        UsbIrq::DisablePort(ToPortId(rhport));
    }
}

uint32_t hcd_frame_number(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return 0;
    }
    return UsbSubsystem::HostCore(ToPortId(rhport)).FRAME.b.NUMBER;
}

bool hcd_port_connect_status(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return false;
    }
    const PortId port = ToPortId(rhport);
    auto& core = UsbSubsystem::HostCore(port);
    MUSB_DEVCTL_reg_t devctl{};
    devctl.reg = core.DEVCTL.reg;
    if (!IsVbusValid(port) || !devctl.b.HOSTMODE) {
        return false;
    }
    return devctl.b.LSDEV || devctl.b.FSDEV || core.POWER.b.HSMODE;
}

void hcd_port_reset(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    auto& st = s_ports[rhport];
    auto& core = UsbSubsystem::HostCore(ToPortId(rhport));
    st.in_bus_reset = true;
    MUSB_POWER_reg_t power{};
    power.reg = core.POWER.reg;
    power.b.RESET = 1;
    core.POWER.reg = power.reg;
    DataSyncBarrier();
}

void hcd_port_reset_end(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    auto& st = s_ports[rhport];
    auto& core = UsbSubsystem::HostCore(ToPortId(rhport));
    MUSB_POWER_reg_t power{};
    power.reg = core.POWER.reg;
    power.b.RESET = 0;
    core.POWER.reg = power.reg;
    DataSyncBarrier();
    st.in_bus_reset = false;
}

tusb_speed_t hcd_port_speed_get(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return TUSB_SPEED_INVALID;
    }
    auto& core = UsbSubsystem::HostCore(ToPortId(rhport));
    MUSB_DEVCTL_reg_t devctl{};
    devctl.reg = core.DEVCTL.reg;
    const auto speed = core.POWER.b.HSMODE ? TUSB_SPEED_HIGH
                     : devctl.b.LSDEV ? TUSB_SPEED_LOW
                     : devctl.b.FSDEV ? TUSB_SPEED_FULL : TUSB_SPEED_INVALID;
    // Called by the TinyUSB host enumeration task after root port reset.
    HAL::USB::ClockCheck::OnSpeed(ToPortId(rhport), ToHalSpeed(speed));
    return speed;
}

void hcd_device_close(uint8_t rhport, uint8_t dev_addr) {
    if (!IsValidRhport(rhport) || dev_addr >= kMaxDeviceSlots) {
        return;
    }
    const PortId port = ToPortId(rhport);
    auto& st = s_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::HostCore(port);

    const IrqGuard guard;
    st.ctl_mps[dev_addr] = 8u;
    if (st.ep0_daddr == dev_addr && st.ep0_stage != Ep0Stage::kIdle) {
        st.ep0.FlushHost();
        st.ep0.WriteCsr0(0);
        st.ep0_stage = Ep0Stage::kIdle;
    }

    if (dev_addr == 0) {
        return;
    }

    for (size_t i = 0; i < kMaxLocalPipes; ++i) {
        if (st.rx_pipes[i].opened && st.rx_pipes[i].dev_addr == dev_addr) {
            const uint8_t lep = st.rx_pipes[i].ep.local_ep();
            wrap.IRQENABLECLR0.reg = WrapperIrq0::RxEp(lep);
            core.INTRRXE.reg = static_cast<uint16_t>(core.INTRRXE.reg & ~(1u << lep));
            wrap.IRQSTAT0.reg = WrapperIrq0::RxEp(lep);
            st.rx_pipes[i].ep.ResetHost(&st.fifo_allocator);
            st.rx_pipes[i].opened = false;
            st.rx_pipes[i].active = false;
            st.rx_pipes[i].dev_addr = 0;
            st.rx_pipes[i].ep_addr = 0;
        }
        if (st.tx_pipes[i].opened && st.tx_pipes[i].dev_addr == dev_addr) {
            const uint8_t lep = st.tx_pipes[i].ep.local_ep();
            wrap.IRQENABLECLR0.reg = WrapperIrq0::TxEp(lep);
            core.INTRTXE.reg = static_cast<uint16_t>(core.INTRTXE.reg & ~(1u << lep));
            wrap.IRQSTAT0.reg = WrapperIrq0::TxEp(lep);
            st.tx_pipes[i].ep.ResetHost(&st.fifo_allocator);
            st.tx_pipes[i].opened = false;
            st.tx_pipes[i].active = false;
            st.tx_pipes[i].dev_addr = 0;
            st.tx_pipes[i].ep_addr = 0;
        }
    }
}

bool hcd_setup_send(uint8_t rhport, uint8_t daddr, uint8_t const setup_packet[8]) {
    if (!IsValidRhport(rhport) || setup_packet == nullptr || daddr >= kMaxDeviceSlots) {
        return false;
    }
    auto& st = s_ports[rhport];

    tuh_bus_info_t bus_info{};
    tuh_bus_info_get(daddr, &bus_info);
    const Speed spd = ToHalSpeed(bus_info.speed);
    if (spd == Speed::kUnknown) {
        return false;
    }

    const IrqGuard guard;
    if (!st.ep0.ConfigureHostEp0(spd, daddr, bus_info.hub_addr, bus_info.hub_port, false, 0)) {
        return false;
    }
    st.ep0_stage = Ep0Stage::kSetup;
    st.ep0_daddr = daddr;
    st.ep0_req_dir_in = (setup_packet[0] & 0x80u) != 0;
    st.ep0_buf = nullptr;
    st.ep0_total_len = 8u;
    st.ep0_xferred = 0;
    st.ep0_in_flight = 8u;

    st.ep0.WriteFifo(setup_packet, 8u);
    st.ep0.WriteCsr0(HostCsr0::kSetupPacket | HostCsr0::kTxReady | HostCsr0::kErrorMask);
    return true;
}

bool hcd_edpt_open(uint8_t rhport, uint8_t daddr, tusb_desc_endpoint_t const* ep_desc) {
    if (!IsValidRhport(rhport) || ep_desc == nullptr || daddr >= kMaxDeviceSlots) {
        return false;
    }

    const PortId port = ToPortId(rhport);
    auto& st = s_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::HostCore(port);

    const uint8_t ep_addr = ep_desc->bEndpointAddress;
    const uint8_t ep_num = tu_edpt_number(ep_addr);
    const uint16_t mps = tu_edpt_packet_size(ep_desc);

    if (ep_num == 0) {
        st.ctl_mps[daddr] = static_cast<uint8_t>(mps > 0 ? mps : 8u);
        return true;
    }

    const bool is_in = (tu_edpt_dir(ep_addr) == TUSB_DIR_IN);
    if (FindPipe(st, daddr, ep_addr) != nullptr) {
        return true;
    }

    tuh_bus_info_t bus_info{};
    tuh_bus_info_get(daddr, &bus_info);
    const Speed spd = ToHalSpeed(bus_info.speed);
    if (spd == Speed::kUnknown || mps == 0) {
        return false;
    }

    PipeSlot* table = is_in ? st.rx_pipes : st.tx_pipes;
    PipeSlot* slot = nullptr;
    for (size_t i = 0; i < kMaxLocalPipes; ++i) {
        if (!table[i].opened) {
            slot = &table[i];
            break;
        }
    }
    if (slot == nullptr) {
        LOG_E(kTag, "%s no free %s pipe for dev %u EP %02X", PortName(port), is_in ? "RX" : "TX",
              unsigned(daddr), unsigned(ep_addr));
        return false;
    }

    HostEndpointConfig cfg{};
    cfg.device_address = daddr;
    cfg.target_ep = ep_num;
    cfg.direction = is_in ? Direction::kIn : Direction::kOut;
    cfg.type = ToHalTransferType(ep_desc->bmAttributes.xfer);
    cfg.speed = spd;
    cfg.max_packet = mps;
    // For Bulk pipes, interval=0 disables spurious NAK timeout.
    cfg.interval = (cfg.type == TransferType::kBulk) ? 0u : ep_desc->bInterval;
    cfg.hub_address = bus_info.hub_addr;
    cfg.hub_port = bus_info.hub_port;
    cfg.multi_tt = false;
    cfg.double_buffered = false;

    const IrqGuard guard;
    if (!slot->ep.ConfigureHostPipe(st.fifo_allocator, cfg)) {
        LOG_E(kTag, "%s FIFO/pipe alloc failed for dev %u EP %02X mps=%u", PortName(port),
              unsigned(daddr), unsigned(ep_addr), unsigned(mps));
        return false;
    }

    slot->opened = true;
    slot->active = false;
    slot->dev_addr = daddr;
    slot->ep_addr = ep_addr;
    slot->type = cfg.type;
    slot->mps = mps;
    slot->buf = nullptr;
    slot->total_len = 0;
    slot->xferred = 0;
    slot->in_flight = 0;

    const uint8_t lep = slot->ep.local_ep();
    if (is_in) {
        const uint32_t bit = WrapperIrq0::RxEp(lep);
        wrap.IRQSTAT0.reg = bit;
        core.INTRRXE.reg = static_cast<uint16_t>(core.INTRRXE.reg | (1u << lep));
        wrap.IRQENABLESET0.reg = bit;
    } else {
        const uint32_t bit = WrapperIrq0::TxEp(lep);
        wrap.IRQSTAT0.reg = bit;
        core.INTRTXE.reg = static_cast<uint16_t>(core.INTRTXE.reg | (1u << lep));
        wrap.IRQENABLESET0.reg = bit;
    }
    DataSyncBarrier();

    LOG_I(kTag,
          "%s open dev %u EP %02X -> local %s EP%u (FIFO +0x%04X/%uB mps=%u int=%u)",
          PortName(port),
          unsigned(daddr),
          unsigned(ep_addr),
          is_in ? "RX" : "TX",
          unsigned(lep),
          unsigned(slot->ep.fifo_allocation().byte_offset()),
          unsigned(slot->ep.fifo_allocation().total_bytes()),
          unsigned(mps),
          unsigned(cfg.interval));
    return true;
}

bool hcd_edpt_close(uint8_t rhport, uint8_t daddr, uint8_t ep_addr) {
    if (!IsValidRhport(rhport) || daddr >= kMaxDeviceSlots) {
        return false;
    }
    if (tu_edpt_number(ep_addr) == 0) {
        return true;
    }
    const PortId port = ToPortId(rhport);
    auto& st = s_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::HostCore(port);

    const IrqGuard guard;
    PipeSlot* slot = FindPipe(st, daddr, ep_addr);
    if (slot == nullptr) {
        return false;
    }

    const uint8_t lep = slot->ep.local_ep();
    if (tu_edpt_dir(ep_addr) == TUSB_DIR_IN) {
        wrap.IRQENABLECLR0.reg = WrapperIrq0::RxEp(lep);
        core.INTRRXE.reg = static_cast<uint16_t>(core.INTRRXE.reg & ~(1u << lep));
        wrap.IRQSTAT0.reg = WrapperIrq0::RxEp(lep);
    } else {
        wrap.IRQENABLECLR0.reg = WrapperIrq0::TxEp(lep);
        core.INTRTXE.reg = static_cast<uint16_t>(core.INTRTXE.reg & ~(1u << lep));
        wrap.IRQSTAT0.reg = WrapperIrq0::TxEp(lep);
    }
    slot->ep.ResetHost(&st.fifo_allocator);
    slot->opened = false;
    slot->active = false;
    slot->dev_addr = 0;
    slot->ep_addr = 0;
    return true;
}

bool hcd_edpt_xfer(uint8_t rhport, uint8_t daddr, uint8_t ep_addr, uint8_t* buffer,
                   uint16_t buflen) {
    if (!IsValidRhport(rhport) || daddr >= kMaxDeviceSlots) {
        return false;
    }
    auto& st = s_ports[rhport];
    const uint8_t ep_num = tu_edpt_number(ep_addr);
    const bool is_in = (tu_edpt_dir(ep_addr) == TUSB_DIR_IN);

    const IrqGuard guard;
    if (ep_num == 0) {
        tuh_bus_info_t bus_info{};
        tuh_bus_info_get(daddr, &bus_info);
        st.ep0.SetHostEp0Target(daddr, bus_info.hub_addr, bus_info.hub_port, false);
        st.ep0_daddr = daddr;
        st.ep0_buf = buffer;
        st.ep0_total_len = buflen;
        st.ep0_xferred = 0;
        st.ep0_in_flight = 0;

        if (is_in == st.ep0_req_dir_in) {
            if (is_in) {
                st.ep0_stage = Ep0Stage::kDataIn;
                st.ep0.WriteCsr0(HostCsr0::kRequestPacket | HostCsr0::kErrorMask);
            } else {
                st.ep0_stage = Ep0Stage::kDataOut;
                StartEp0DataOutPacket(st);
            }
        } else {
            if (is_in) {
                st.ep0_stage = Ep0Stage::kStatusIn;
                st.ep0.WriteCsr0(HostCsr0::kStatusPacket | HostCsr0::kRequestPacket |
                                 HostCsr0::kDisablePing | HostCsr0::kErrorMask);
            } else {
                st.ep0_stage = Ep0Stage::kStatusOut;
                st.ep0.WriteCsr0(HostCsr0::kStatusPacket | HostCsr0::kTxReady |
                                 HostCsr0::kDisablePing | HostCsr0::kErrorMask);
            }
        }
        return true;
    }

    PipeSlot* slot = FindPipe(st, daddr, ep_addr);
    if (slot == nullptr || slot->active) {
        return false;
    }

    slot->buf = buffer;
    slot->total_len = buflen;
    slot->xferred = 0;
    slot->in_flight = 0;
    slot->active = true;

    if (is_in) {
        slot->ep.WriteRxCsr(HostRxCsr::kRequestPacket | HostRxCsr::kPreserveStatus);
    } else {
        StartTxPipePacket(*slot);
    }
    return true;
}

bool hcd_edpt_abort_xfer(uint8_t rhport, uint8_t dev_addr, uint8_t ep_addr) {
    if (!IsValidRhport(rhport) || dev_addr >= kMaxDeviceSlots) {
        return false;
    }
    auto& st = s_ports[rhport];
    const IrqGuard guard;

    if (tu_edpt_number(ep_addr) == 0) {
        if (st.ep0_stage == Ep0Stage::kIdle || st.ep0_daddr != dev_addr) {
            return false;
        }
        st.ep0.FlushHost();
        st.ep0.WriteCsr0(0);
        st.ep0_stage = Ep0Stage::kIdle;
        return true;
    }

    PipeSlot* slot = FindPipe(st, dev_addr, ep_addr);
    if (slot == nullptr || !slot->active) {
        return false;
    }
    slot->ep.FlushHost();
    if (tu_edpt_dir(ep_addr) == TUSB_DIR_IN) {
        slot->ep.WriteRxCsr(0);
    } else {
        slot->ep.WriteTxCsr(HostTxCsr::kModeTx);
    }
    slot->active = false;
    return true;
}

bool hcd_edpt_clear_stall(uint8_t rhport, uint8_t dev_addr, uint8_t ep_addr) {
    if (!IsValidRhport(rhport) || dev_addr >= kMaxDeviceSlots) {
        return false;
    }
    auto& st = s_ports[rhport];
    const IrqGuard guard;

    PipeSlot* slot = FindPipe(st, dev_addr, ep_addr);
    if (slot == nullptr) {
        return false;
    }
    if (tu_edpt_dir(ep_addr) == TUSB_DIR_IN) {
        slot->ep.WriteRxCsr(HostRxCsr::kClearToggle);
    } else {
        slot->ep.WriteTxCsr(HostTxCsr::kModeTx | HostTxCsr::kClearToggle);
    }
    return true;
}

void hcd_int_handler(uint8_t rhport, bool in_isr) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    auto& st = s_ports[rhport];
    if (!st.initialized) {
        return;
    }

    uint32_t ep_stat = 0;
    uint32_t usb_stat = 0;
    {
        const IrqGuard guard;
        ep_stat = st.isr_ep_status;
        usb_stat = st.isr_usb_status;
        st.isr_ep_status = 0;
        st.isr_usb_status = 0;
    }

    // 1. Bus / port events (IRQSTAT1)
    if (usb_stat & WrapperIrq1::kVbusError) {
        st.vbus_fault_pending = true;
        if (st.attach_notified) {
            EmitRemove(rhport, in_isr);
        }
        return;
    }

    if (usb_stat & WrapperIrq1::kDisconnect) {
        if (!st.in_bus_reset && st.attach_notified) {
            EmitRemove(rhport, in_isr);
        }
    }

    if (usb_stat & WrapperIrq1::kConnect) {
        // Defer during post-VBUS recovery; ServicePort() emits attach after 600 ms.
        const bool in_recovery = (st.vbus_recovery_until_ms != 0 &&
                                  static_cast<int32_t>(NowMs() - st.vbus_recovery_until_ms) < 0);
        if (!in_recovery) {
            st.vbus_restarts = 0;
            st.hostmode_restarts = 0;
            EmitAttach(rhport, in_isr);
        }
    }

    // 2. Endpoint events (IRQSTAT0)
    if (ep_stat & WrapperIrq0::kEp0) {
        ProcessEp0Irq(rhport, in_isr);
    }

    uint32_t tx_bits = (ep_stat >> 1u) & 0x7FFFu;
    while (tx_bits != 0) {
        const uint8_t idx = static_cast<uint8_t>(__builtin_ctz(tx_bits));
        ProcessTxPipeIrq(rhport, static_cast<uint8_t>(idx + 1u), in_isr);
        tx_bits &= ~(1u << idx);
    }

    uint32_t rx_bits = (ep_stat >> 17u) & 0x7FFFu;
    while (rx_bits != 0) {
        const uint8_t idx = static_cast<uint8_t>(__builtin_ctz(rx_bits));
        ProcessRxPipeIrq(rhport, static_cast<uint8_t>(idx + 1u), in_isr);
        rx_bits &= ~(1u << idx);
    }
}

#if CFG_TUH_MEM_DCACHE_ENABLE
bool hcd_dcache_clean(void const* addr, uint32_t data_size) {
    if (addr != nullptr && data_size > 0) {
        cp15_D_cache_clean_buff(reinterpret_cast<unsigned int>(addr), data_size);
    }
    return true;
}

bool hcd_dcache_invalidate(void const* addr, uint32_t data_size) {
    if (addr != nullptr && data_size > 0) {
        cp15_D_cache_flush_buff(reinterpret_cast<unsigned int>(addr), data_size);
    }
    return true;
}

bool hcd_dcache_clean_invalidate(void const* addr, uint32_t data_size) {
    if (addr != nullptr && data_size > 0) {
        cp15_D_cache_clean_flush_buff(reinterpret_cast<unsigned int>(addr), data_size);
    }
    return true;
}
#endif

}  // extern "C"

#endif  // CFG_TUH_ENABLED
