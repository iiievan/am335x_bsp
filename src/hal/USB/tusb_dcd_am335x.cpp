#include "hal/USB/tusb_dcd_am335x.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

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
#if defined(AM335X_MSC_TRACE) && AM335X_MSC_TRACE
#include "msc_trace.h"
#endif
#if CFG_TUD_ENABLED
#include "device/dcd.h"
#endif
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#if CFG_TUD_ENABLED

namespace {

using namespace HAL::USB;
using namespace REGS::USB;

constexpr char kTag[] = "tusb_dcd";
constexpr size_t kMaxLocalEps = 15;  // Local endpoints 1..15 (IN and OUT each).
constexpr uint16_t kEp0Mps = CFG_TUD_ENDPOINT0_SIZE;
#if defined(AM335X_MSC_TRACE_EP)
constexpr uint8_t kTraceEndpoint = AM335X_MSC_TRACE_EP;
#elif defined(AM335X_MSC_TRACE) && AM335X_MSC_TRACE
constexpr uint8_t kTraceEndpoint = 1u;  // MSC-only example default.
#else
constexpr uint8_t kTraceEndpoint = 3u;  // CDC+MSC example default.
#endif

enum class Ep0DevState : uint8_t {
    kIdle,
    kDataIn,
    kDataOut,
    kStatusIn,
    kStatusOut,
};

struct DevEpSlot {
    bool opened = false;
    bool active = false;
    bool is_iso = false;
    uint16_t mps = 0;
    FifoAllocation fifo_alloc{};
    uint8_t* buf = nullptr;
    uint16_t total_len = 0;
    uint16_t xferred = 0;
    uint16_t in_flight = 0;
    bool need_zlp = false;
    // Count packets acknowledged after copying their contents.
    uint32_t rx_acked = 0;
    uint32_t rx_overflows = 0;
    // Per-EP diagnostics
    uint32_t rx_packets = 0;
    uint32_t rx_deferred_holds = 0;
    uint32_t rx_task_drains = 0;
    uint32_t rx_short_pkts = 0;
    uint32_t rx_spurious_irqs = 0;
    uint32_t last_cbw_len = 0;
    uint32_t last_cbw_lba = 0;
    uint16_t last_cbw_blocks = 0;
    uint8_t last_cbw_cmd = 0;
    uint8_t last_cbw_dir = 0;
    uint32_t cbw_out_bytes = 0;
};

struct DevPortState {
    bool initialized = false;
    bool allow_high_speed = true;
    bool connected = false;
    bool suspended = false;
    Speed speed = Speed::kUnknown;

    volatile uint32_t isr_ep_status = 0;
    volatile uint32_t isr_usb_status = 0;

    FifoAllocator fifo_allocator{};

    // EP0 control transfer state machine
    Ep0DevState ep0_state = Ep0DevState::kIdle;
    uint8_t pending_addr = 0;
    uint8_t active_addr = 0;
    bool ep0_rxrdy_cleared = false;
    uint16_t ep0_remain_wlength = 0;
    bool ep0_last_in_packet = false;
    uint8_t* ep0_buf = nullptr;
    uint16_t ep0_total_len = 0;
    uint16_t ep0_xferred = 0;
    uint16_t ep0_in_flight = 0;
    bool ep0_deferred_setup_valid = false;
    uint8_t ep0_deferred_setup[8]{};

    // Non-control endpoints EP1..15: in_eps = Device->Host (TX), out_eps = Host->Device (RX)
    DevEpSlot in_eps[kMaxLocalEps]{};
    DevEpSlot out_eps[kMaxLocalEps]{};

    // Telemetry
    volatile uint32_t bus_resets = 0;
    volatile uint32_t setup_packets = 0;
    volatile uint32_t bus_disconnects = 0;
    volatile uint32_t bus_suspends = 0;
    volatile uint32_t bus_resumes = 0;
    volatile uint32_t xfer_completed = 0;
    volatile uint32_t xfer_errors = 0;

    // Lock-free (under ISR/IrqGuard) 16-entry ring buffer for bulk EP diagnostics
    TinyUsbDevice::TraceEntry trace[TinyUsbDevice::kTraceCapacity]{};
    uint32_t trace_head = 0;
};

DevPortState s_dev_ports[kPortCount]{};

[[nodiscard]] constexpr bool IsValidRhport(uint8_t rhport) noexcept {
    return rhport < kPortCount;
}

[[nodiscard]] constexpr PortId ToPortId(uint8_t rhport) noexcept {
    return rhport == 0u ? PortId::kUsb0 : PortId::kUsb1;
}

void PushTraceLocked(DevPortState& st,
                     TinyUsbDevice::TraceKind kind,
                     uint8_t epn,
                     uint16_t csr,
                     uint16_t count,
                     uint16_t xferred,
                     uint16_t total) noexcept {
    // Keep the packet-level window focused on the MSC endpoint.
    if (epn != kTraceEndpoint) {
        return;
    }
    auto& e = st.trace[st.trace_head % TinyUsbDevice::kTraceCapacity];
    e.time_ms = NowMs();
    e.kind = kind;
    e.epn = epn;
    e.csr = csr;
    e.count = count;
    e.xferred = xferred;
    e.total = total;
    ++st.trace_head;
}

void InspectPossibleCbwLocked(DevPortState& st, DevEpSlot& slot, uint8_t epn, uint16_t len) noexcept {
    if (epn != kTraceEndpoint || slot.buf == nullptr) {
        return;
    }
    if (len == 31u && slot.buf[0] == 0x55u && slot.buf[1] == 0x53u && slot.buf[2] == 0x42u &&
        slot.buf[3] == 0x43u) {
        slot.last_cbw_len = static_cast<uint32_t>(slot.buf[8]) |
                            (static_cast<uint32_t>(slot.buf[9]) << 8u) |
                            (static_cast<uint32_t>(slot.buf[10]) << 16u) |
                            (static_cast<uint32_t>(slot.buf[11]) << 24u);
        slot.last_cbw_dir = slot.buf[12];
        slot.last_cbw_cmd = slot.buf[15];
        slot.last_cbw_lba = (static_cast<uint32_t>(slot.buf[17]) << 24u) |
                            (static_cast<uint32_t>(slot.buf[18]) << 16u) |
                            (static_cast<uint32_t>(slot.buf[19]) << 8u) |
                            static_cast<uint32_t>(slot.buf[20]);
        slot.last_cbw_blocks =
            (static_cast<uint16_t>(slot.buf[22]) << 8u) | static_cast<uint16_t>(slot.buf[23]);
        slot.cbw_out_bytes = 0;
        PushTraceLocked(st, TinyUsbDevice::TraceKind::kCbw, epn, slot.last_cbw_cmd,
                        slot.last_cbw_blocks, 0u,
                        static_cast<uint16_t>(slot.last_cbw_len > 0xFFFFu ? 0xFFFFu
                                                                          : slot.last_cbw_len));
    } else if (slot.last_cbw_dir == 0u) {
        slot.cbw_out_bytes += len;
    }
}

// Alignment-safe PIO FIFO write/read (32-bit word bulk + 16/8-bit tail) with explicit barriers.
void WriteDevFifo(AM335x_MUSB_DEV_Type& core,
                  uint8_t ep_num,
                  const uint8_t* data,
                  size_t length) noexcept {
    if (data == nullptr || length == 0) {
        return;
    }
    auto& fifo = core.FIFO[ep_num];
    size_t offset = 0;
    while ((length - offset) >= 4u) {
        uint32_t word = 0;
        std::memcpy(&word, data + offset, sizeof(word));
        fifo.reg = word;
        offset += 4u;
    }
    if ((length - offset) >= 2u) {
        uint16_t half = 0;
        std::memcpy(&half, data + offset, sizeof(half));
        fifo.reg16 = half;
        offset += 2u;
    }
    if (offset < length) {
        fifo.reg8 = data[offset];
    }
    if (ep_num == 0u) {
        DataSyncBarrier();
    } else {
        DataMemoryBarrier();
    }
}

void ReadDevFifo(AM335x_MUSB_DEV_Type& core,
                 uint8_t ep_num,
                 uint8_t* data,
                 size_t length) noexcept {
    if (data == nullptr || length == 0) {
        return;
    }
    auto& fifo = core.FIFO[ep_num];
    size_t offset = 0;
    while ((length - offset) >= 4u) {
        const uint32_t word = fifo.reg;
        std::memcpy(data + offset, &word, sizeof(word));
        offset += 4u;
    }
    if ((length - offset) >= 2u) {
        const uint16_t half = fifo.reg16;
        std::memcpy(data + offset, &half, sizeof(half));
        offset += 2u;
    }
    if (offset < length) {
        data[offset] = fifo.reg8;
    }
    if (ep_num == 0u) {
        DataSyncBarrier();
    } else {
        DataMemoryBarrier();
    }
}

// IMPORTANT: When in_isr == false, callers MUST release IrqGuard before invoking this,
// because TinyUSB's FreeRTOS OSAL calls xQueueSend() which uses taskENTER/EXIT_CRITICAL().
void EmitDevXferComplete(uint8_t rhport,
                         uint8_t ep_addr,
                         uint32_t len,
                         xfer_result_t result,
                         bool in_isr) noexcept {
    auto& st = s_dev_ports[rhport];
    if (result == XFER_RESULT_SUCCESS) {
        st.xfer_completed = st.xfer_completed + 1u;
    } else {
        st.xfer_errors = st.xfer_errors + 1u;
    }
#if defined(AM335X_MSC_TRACE) && AM335X_MSC_TRACE
    if (rhport == 0u && tu_edpt_number(ep_addr) == kTraceEndpoint) {
        am335x_msc_trace(MSC_TRACE_DCD_DONE, ep_addr, len, static_cast<uint32_t>(result),
                         static_cast<uint32_t>(in_isr), 0u);
    }
#endif
    dcd_event_xfer_complete(rhport, ep_addr, len, static_cast<uint8_t>(result), in_isr);
}

// Updates EP0 SETUP tracking fields (must be called under IrqGuard or ISR).
void PrepareEp0SetupState(DevPortState& st, const uint8_t setup[8]) noexcept {
    st.ep0_remain_wlength =
        static_cast<uint16_t>(setup[6]) | (static_cast<uint16_t>(setup[7]) << 8u);
    st.ep0_last_in_packet = false;
    st.ep0_rxrdy_cleared = false;
    st.ep0_state = Ep0DevState::kIdle;
    st.setup_packets = st.setup_packets + 1u;
}

// Extracts any deferred SETUP under IrqGuard/ISR so dcd_event_setup_received() can be
// invoked safely after releasing IrqGuard.
bool TakeDeferredSetupLocked(DevPortState& st, uint8_t out_setup[8]) noexcept {
    if (!st.ep0_deferred_setup_valid) {
        return false;
    }
    std::memcpy(out_setup, st.ep0_deferred_setup, 8u);
    st.ep0_deferred_setup_valid = false;
    PrepareEp0SetupState(st, out_setup);
    return true;
}

void CaptureCoalescedSetupIfPresent(AM335x_MUSB_DEV_Type& core, DevPortState& st) noexcept {
    if ((core.EP0.CSR0.reg & DevCsr0::kRxReady) && core.EP0.COUNT0.b.COUNT == 8u &&
        !st.ep0_deferred_setup_valid) {
        ReadDevFifo(core, 0u, st.ep0_deferred_setup, sizeof(st.ep0_deferred_setup));
        st.ep0_deferred_setup_valid = true;
    }
}

void ResetAllDeviceEndpoints(uint8_t rhport) noexcept {
    const PortId port = ToPortId(rhport);
    auto& st = s_dev_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::DevCore(port);

    for (size_t i = 0; i < kMaxLocalEps; ++i) {
        const uint8_t epn = static_cast<uint8_t>(i + 1u);
        auto& ep = core.EP[i];

        if (st.in_eps[i].opened) {
            wrap.IRQENABLECLR0.reg = WrapperIrq0::TxEp(epn);
            core.INTRTXE.reg = static_cast<uint16_t>(core.INTRTXE.reg & ~(1u << epn));
            if (ep.TXCSR.reg & (DevTxCsr::kTxReady | DevTxCsr::kFifoNotEmpty)) {
                ep.TXCSR.reg = DevTxCsr::kFlushFifo | DevTxCsr::kClearToggle;
            } else {
                ep.TXCSR.reg = DevTxCsr::kClearToggle;
            }
            ep.TXMAXP.reg = 0;
            st.in_eps[i] = {};
        }
        if (st.out_eps[i].opened) {
            wrap.IRQENABLECLR0.reg = WrapperIrq0::RxEp(epn);
            core.INTRRXE.reg = static_cast<uint16_t>(core.INTRRXE.reg & ~(1u << epn));
            if (ep.RXCSR.reg & DevRxCsr::kPacketReady) {
                ep.RXCSR.reg = DevRxCsr::kFlushFifo | DevRxCsr::kClearToggle;
            } else {
                ep.RXCSR.reg = DevRxCsr::kClearToggle;
            }
            ep.RXMAXP.reg = 0;
            st.out_eps[i] = {};
        }
    }

    st.fifo_allocator.Reset();
    st.ep0_state = Ep0DevState::kIdle;
    st.ep0_rxrdy_cleared = false;
    st.ep0_remain_wlength = 0;
    st.ep0_last_in_packet = false;
    st.ep0_buf = nullptr;
    st.ep0_total_len = 0;
    st.ep0_xferred = 0;
    st.ep0_in_flight = 0;
    st.ep0_deferred_setup_valid = false;
    DataSyncBarrier();
}

void StartEp0InPacket(AM335x_MUSB_DEV_Type& core, DevPortState& st) noexcept {
    // Release shared FIFO0 from RX (SETUP) mode BEFORE loading TX bytes (TRM 16.3.6.2.1).
    if (!st.ep0_rxrdy_cleared) {
        core.EP0.CSR0.reg = DevCsr0::kServicedRxReady;
        st.ep0_rxrdy_cleared = true;
        DataSyncBarrier();
    }

    const uint16_t remaining = static_cast<uint16_t>(st.ep0_total_len - st.ep0_xferred);
    const uint16_t chunk = remaining < kEp0Mps ? remaining : kEp0Mps;
    if (chunk > 0 && st.ep0_buf != nullptr) {
        WriteDevFifo(core, 0u, st.ep0_buf + st.ep0_xferred, chunk);
    }
    st.ep0_in_flight = chunk;

    if (chunk >= st.ep0_remain_wlength) {
        st.ep0_remain_wlength = 0;
    } else {
        st.ep0_remain_wlength = static_cast<uint16_t>(st.ep0_remain_wlength - chunk);
    }

    // TinyUSB submits EP0 DATA IN in <= 64-byte chunks per dcd_edpt_xfer() call.
    // Set DATAEND ONLY when the entire control transfer's DATA stage finishes
    // (short packet / ZLP, or SETUP wLength exhausted) — never on an intermediate 64B chunk!
    const bool data_stage_done = (chunk < kEp0Mps) || (st.ep0_remain_wlength == 0u);
    st.ep0_last_in_packet = data_stage_done;

    uint16_t csr = DevCsr0::kTxReady;
    if (data_stage_done) {
        csr |= DevCsr0::kDataEnd;
    }
    core.EP0.CSR0.reg = csr;
    DataSyncBarrier();
}

void StartDevTxPacket(AM335x_MUSB_DEV_Type& core, uint8_t epn, DevEpSlot& slot) noexcept {
    const uint16_t remaining = static_cast<uint16_t>(slot.total_len - slot.xferred);
    const uint16_t chunk = remaining < slot.mps ? remaining : slot.mps;
    if (chunk > 0 && slot.buf != nullptr) {
        WriteDevFifo(core, epn, slot.buf + slot.xferred, chunk);
    }
    slot.in_flight = chunk;

    uint16_t csr = DevTxCsr::kModeTx | DevTxCsr::kTxReady;
    if (slot.is_iso) {
        csr |= DevTxCsr::kIso;
    }
    core.EP[epn - 1u].TXCSR.reg = csr;
    DataSyncBarrier();
}

// Outcome of a single packet service. Completion is emitted by the caller only
// after state and FIFO ownership have been committed.
enum class RxProgress : uint8_t { kPending, kComplete, kFailed };

// Mask/unmask only this source in the wrapper (core INTRRXE stays enabled).
// Clear an old IRQ only while RXPKTRDY still blocks further OUT traffic.
void RearmUnreadRxLocked(REGS::USB::AM335x_USB_WRAP_Type& wrap, uint8_t epn) noexcept {
    const uint32_t bit = WrapperIrq0::RxEp(epn);
    wrap.IRQSTAT0.reg = bit;
    wrap.IRQENABLESET0.reg = bit;
    (void)wrap.IRQMSTAT.reg;
    DataSyncBarrier();
}

void ReleaseDevRxPacketLocked(volatile REGS::USB::MUSB_EP_DEV_Type& ep,
                              DevEpSlot& slot) noexcept {
    // One explicit W0C acknowledgement per packet. Preserve configured ISO;
    // DMA and AUTOCLEAR remain disabled.
    ep.RXCSR.reg = slot.is_iso ? DevRxCsr::kIso : 0u;
    DataSyncBarrier();
    ++slot.rx_acked;
}

// Retain only an UNREAD packet when the class has not armed a buffer.
// Once the packet is copied, clear RXPKTRDY even at transfer completion.
// The next OUT can occupy the single-buffer FIFO; further OUTs get NAK.
// Do not retain a consumed CBW while the device sends DATA IN or CSW.
RxProgress DrainOneDevRxPacketLocked(uint8_t rhport,
                                     AM335x_MUSB_DEV_Type& core,
                                     uint8_t epn,
                                     bool from_task,
                                     uint16_t& out_len) noexcept {
    auto& st = s_dev_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(ToPortId(rhport));
    auto& slot = st.out_eps[epn - 1u];
    auto& ep = core.EP[epn - 1u];

    const uint16_t csr = ep.RXCSR.reg;
    if (csr & DevRxCsr::kSentStall) {
        // Preserve RXPKTRDY (W0C), including a packet that may just have arrived.
        ep.RXCSR.reg = static_cast<uint16_t>(
            (csr | DevRxCsr::kPacketReady) & ~(DevRxCsr::kSentStall | DevRxCsr::kOverrun));
        DataSyncBarrier();
        return RxProgress::kPending;
    }
    if (!(csr & DevRxCsr::kPacketReady)) {
        if (!from_task) {
            ++slot.rx_spurious_irqs;
            PushTraceLocked(st, TinyUsbDevice::TraceKind::kIsrRxEmpty, epn, csr, 0u, slot.xferred,
                            slot.total_len);
        }
        return RxProgress::kPending;
    }

    if (!slot.opened || !slot.active) {
        ++slot.rx_deferred_holds;
        PushTraceLocked(st, TinyUsbDevice::TraceKind::kIsrRxHold, epn, csr, ep.RXCOUNT.b.COUNT,
                        slot.xferred, slot.total_len);
        wrap.IRQENABLECLR0.reg = WrapperIrq0::RxEp(epn);
        DataSyncBarrier();
        return RxProgress::kPending;
    }

    const uint16_t count = ep.RXCOUNT.b.COUNT;
    const uint16_t remaining = static_cast<uint16_t>(slot.total_len - slot.xferred);
    if (count > remaining || count > slot.mps || (count != 0u && slot.buf == nullptr) ||
        (csr & DevRxCsr::kOverrun)) {
        // A protocol/controller error must not silently truncate a packet and
        // report a successful write. Discard only on this explicit error path.
        ++slot.rx_overflows;
        slot.active = false;
        out_len = 0u;
        RearmUnreadRxLocked(wrap, epn);
        ep.RXCSR.reg = static_cast<uint16_t>(DevRxCsr::kFlushFifo | DevRxCsr::kSendStall |
                                             (slot.is_iso ? DevRxCsr::kIso : 0u));
        DataSyncBarrier();
        PushTraceLocked(st, TinyUsbDevice::TraceKind::kRxError, epn, csr, count, slot.xferred,
                        slot.total_len);
        return RxProgress::kFailed;
    }
    if (count != 0u) {
        ReadDevFifo(core, epn, slot.buf + slot.xferred, count);
    }

    if (from_task) {
        ++slot.rx_task_drains;
        RearmUnreadRxLocked(wrap, epn);
    }

    ++slot.rx_packets;
    if (count < slot.mps) {
        ++slot.rx_short_pkts;
    }
    slot.xferred = static_cast<uint16_t>(slot.xferred + count);
    const bool done = count < slot.mps || slot.xferred == slot.total_len;
    PushTraceLocked(st,
                    from_task ? TinyUsbDevice::TraceKind::kTaskDrain
                              : TinyUsbDevice::TraceKind::kIsrRx,
                    epn, csr, count, slot.xferred, slot.total_len);

    if (done) {
        slot.active = false;
        out_len = slot.xferred;
        InspectPossibleCbwLocked(st, slot, epn, out_len);
        ReleaseDevRxPacketLocked(ep, slot);
        PushTraceLocked(st, TinyUsbDevice::TraceKind::kDoneOut, epn, ep.RXCSR.reg, count,
                        slot.xferred, slot.total_len);
        return RxProgress::kComplete;
    }

    // Publish byte count before hardware is allowed to receive another packet.
    ReleaseDevRxPacketLocked(ep, slot);
    return RxProgress::kPending;
}

void ProcessDevRxIrq(uint8_t rhport, AM335x_MUSB_DEV_Type& core, uint8_t epn) noexcept {
    // One packet per hardware IRQ. Do not spin on RXPKTRDY after a W0C
    // write: a fresh IRQ (or the arm path for a staged packet) owns the next one.
    uint16_t done_len = 0;
    const RxProgress progress = DrainOneDevRxPacketLocked(rhport, core, epn, false, done_len);
    if (progress != RxProgress::kPending) {
        EmitDevXferComplete(rhport, epn, done_len,
                            progress == RxProgress::kComplete ? XFER_RESULT_SUCCESS
                                                             : XFER_RESULT_FAILED,
                            true);
    }
}

void ProcessDevEp0Irq(uint8_t rhport, AM335x_MUSB_DEV_Type& core) noexcept {
    auto& st = s_dev_ports[rhport];
    const uint16_t csr = core.EP0.CSR0.reg;

    if (csr & DevCsr0::kSentStall) {
        core.EP0.CSR0.reg = 0;  // Clear SENTSTALL (W0C).
        st.ep0_state = Ep0DevState::kIdle;
        st.ep0_rxrdy_cleared = false;
        st.ep0_deferred_setup_valid = false;
        DataSyncBarrier();
    }

    if (csr & DevCsr0::kSetupEnd) {
        core.EP0.CSR0.reg = DevCsr0::kServicedSetupEnd;
        st.ep0_state = Ep0DevState::kIdle;
        st.ep0_rxrdy_cleared = false;
        st.ep0_deferred_setup_valid = false;
        DataSyncBarrier();
    }

    // Complete deferred SET_ADDRESS after host ACKs the Status IN ZLP.
    if (st.pending_addr != 0u && st.ep0_state == Ep0DevState::kStatusIn) {
        core.FADDR.b.FUNCADDR = st.pending_addr;
        st.active_addr = st.pending_addr;
        st.pending_addr = 0u;
        st.ep0_state = Ep0DevState::kIdle;
        DataSyncBarrier();
        EmitDevXferComplete(rhport, tu_edpt_addr(0, TUSB_DIR_IN), 0u, XFER_RESULT_SUCCESS, true);
        if (!(core.EP0.CSR0.reg & DevCsr0::kRxReady)) {
            return;
        }
    }

    switch (st.ep0_state) {
        case Ep0DevState::kDataIn: {
            if (csr & DevCsr0::kTxReady) {
                return;  // Packet still transmitting.
            }
            st.ep0_xferred = static_cast<uint16_t>(st.ep0_xferred + st.ep0_in_flight);
            st.ep0_in_flight = 0;
            if (st.ep0_xferred >= st.ep0_total_len) {
                if (st.ep0_last_in_packet) {
                    // Hardware handles STATUS OUT ZLP after DATAEND; stay in kStatusOut so any
                    // next SETUP arriving before usbd queues EP0 OUT(0) is deferred in FIFO order.
                    CaptureCoalescedSetupIfPresent(core, st);
                    st.ep0_state = Ep0DevState::kStatusOut;
                } else {
                    st.ep0_state = Ep0DevState::kIdle;
                }
                EmitDevXferComplete(rhport, tu_edpt_addr(0, TUSB_DIR_IN), st.ep0_xferred,
                                    XFER_RESULT_SUCCESS, true);
            } else {
                StartEp0InPacket(core, st);
            }
            return;
        }

        case Ep0DevState::kStatusIn:
            // If we are holding RXPKTRDY from the last DATA OUT packet, wait for usbd
            // to call dcd_edpt_xfer(EP0_IN, 0) instead of firing early on a stale IRQ.
            if (!st.ep0_rxrdy_cleared) {
                return;
            }
            st.ep0_state = Ep0DevState::kIdle;
            EmitDevXferComplete(rhport, tu_edpt_addr(0, TUSB_DIR_IN), 0u, XFER_RESULT_SUCCESS,
                                true);
            if (!(core.EP0.CSR0.reg & DevCsr0::kRxReady)) {
                return;
            }
            break;

        case Ep0DevState::kDataOut:
            if (csr & DevCsr0::kRxReady) {
                const uint16_t count = core.EP0.COUNT0.b.COUNT;
                const uint16_t remaining = static_cast<uint16_t>(st.ep0_total_len - st.ep0_xferred);
                const uint16_t take = count < remaining ? count : remaining;
                if (take > 0 && st.ep0_buf != nullptr) {
                    ReadDevFifo(core, 0u, st.ep0_buf + st.ep0_xferred, take);
                }
                st.ep0_xferred = static_cast<uint16_t>(st.ep0_xferred + take);
                if (count >= st.ep0_remain_wlength) {
                    st.ep0_remain_wlength = 0;
                } else {
                    st.ep0_remain_wlength = static_cast<uint16_t>(st.ep0_remain_wlength - count);
                }
                const bool data_stage_done = (count < kEp0Mps) || (st.ep0_remain_wlength == 0u);
                if (data_stage_done) {
                    // Hold RXPKTRDY until usbd processes the payload and arms STATUS IN
                    // (ServicedRxPktRdy | DataEnd in a single register write).
                    st.ep0_rxrdy_cleared = false;
                    st.ep0_state = Ep0DevState::kStatusIn;
                    EmitDevXferComplete(rhport, tu_edpt_addr(0, TUSB_DIR_OUT), st.ep0_xferred,
                                        XFER_RESULT_SUCCESS, true);
                } else if (st.ep0_xferred >= st.ep0_total_len) {
                    // Multi-packet DATA OUT chunk finished; hold RXPKTRDY as NAK flow control
                    // until usbd calls dcd_edpt_xfer() for the next DATA OUT chunk.
                    st.ep0_rxrdy_cleared = false;
                    st.ep0_state = Ep0DevState::kIdle;
                    EmitDevXferComplete(rhport, tu_edpt_addr(0, TUSB_DIR_OUT), st.ep0_xferred,
                                        XFER_RESULT_SUCCESS, true);
                } else {
                    core.EP0.CSR0.reg = DevCsr0::kServicedRxReady;
                    st.ep0_rxrdy_cleared = true;
                    DataSyncBarrier();
                }
            }
            return;

        case Ep0DevState::kStatusOut:
            // Waiting for usbd to retire the hardware-handled STATUS OUT stage via dcd_edpt_xfer(0x00, 0).
            CaptureCoalescedSetupIfPresent(core, st);
            return;

        case Ep0DevState::kIdle:
            break;
    }

    // Idle state: a fresh 8-byte SETUP packet arrived in FIFO0.
    if (core.EP0.CSR0.reg & DevCsr0::kRxReady) {
        if (st.ep0_deferred_setup_valid) {
            return;  // Already unloaded and waiting for STATUS OUT retirement.
        }
        const uint8_t count = core.EP0.COUNT0.b.COUNT;
        if (count == 8u) {
            uint8_t setup[8]{};
            ReadDevFifo(core, 0u, setup, sizeof(setup));
            PrepareEp0SetupState(st, setup);
            dcd_event_setup_received(rhport, setup, true);
        } else {
            core.EP0.CSR0.reg = DevCsr0::kServicedRxReady;
            DataSyncBarrier();
        }
    }
}

void ProcessDevTxIrq(uint8_t rhport, AM335x_MUSB_DEV_Type& core, uint8_t epn) noexcept {
    auto& st = s_dev_ports[rhport];
    auto& slot = st.in_eps[epn - 1u];
    auto& ep = core.EP[epn - 1u];

    const uint16_t csr = ep.TXCSR.reg;
    if (csr & DevTxCsr::kSentStall) {
        ep.TXCSR.reg = static_cast<uint16_t>(csr & ~(DevTxCsr::kSentStall | DevTxCsr::kUnderrun));
        DataSyncBarrier();
        return;
    }
    if (!slot.opened || !slot.active) {
        return;
    }
    if (csr & DevTxCsr::kTxReady) {
        return;  // Packet still transmitting in HW FIFO.
    }

    slot.xferred = static_cast<uint16_t>(slot.xferred + slot.in_flight);
    slot.in_flight = 0;

    if (slot.xferred < slot.total_len) {
        StartDevTxPacket(core, epn, slot);
    } else if (slot.need_zlp) {
        slot.need_zlp = false;
        StartDevTxPacket(core, epn, slot);
    } else {
        slot.active = false;
        PushTraceLocked(st, TinyUsbDevice::TraceKind::kDoneIn, epn, csr, 0u, slot.xferred,
                        slot.total_len);
        EmitDevXferComplete(rhport, tu_edpt_addr(epn, TUSB_DIR_IN), slot.xferred,
                            XFER_RESULT_SUCCESS, true);
    }
}

void OnDevUsbIrq(PortId port, const IrqEvents& events, void* context) noexcept {
    auto* st = static_cast<DevPortState*>(context);
    if (st == nullptr || !st->initialized) {
        return;
    }
    st->isr_ep_status |= events.ep_status;
    st->isr_usb_status |= events.usb_status;
    dcd_int_handler(static_cast<uint8_t>(port));
}

}  // namespace

// =============================================================================
// HAL::USB::TinyUsbDevice telemetry API
// =============================================================================

namespace HAL::USB {

TinyUsbDevice::Stats TinyUsbDevice::GetStats(PortId port) noexcept {
    const uint8_t rhport = static_cast<uint8_t>(port);
    Stats out{};
    if (rhport >= kPortCount) {
        return out;
    }
    const IrqGuard guard;
    const auto& st = s_dev_ports[rhport];
    out.irq_count = UsbIrq::IrqCount(port);
    out.bus_resets = st.bus_resets;
    out.setup_packets = st.setup_packets;
    out.bus_disconnects = st.bus_disconnects;
    out.bus_suspends = st.bus_suspends;
    out.bus_resumes = st.bus_resumes;
    out.xfer_completed = st.xfer_completed;
    out.xfer_errors = st.xfer_errors;
    out.fifo_used_bytes = static_cast<uint32_t>(st.fifo_allocator.used_bytes());
    out.speed = st.speed;
    out.connected = st.connected;
    out.suspended = st.suspended;
    out.address = st.active_addr;
    return out;
}

TinyUsbDevice::EpDebug TinyUsbDevice::GetEpDebug(PortId port, uint8_t epn) noexcept {
    EpDebug out{};
    const uint8_t rhport = static_cast<uint8_t>(port);
    if (rhport >= kPortCount || epn == 0u || epn > kMaxLocalEps) {
        return out;
    }
    const auto& st = s_dev_ports[rhport];
    if (!st.initialized) {
        return out;
    }
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::DevCore(port);

    const IrqGuard guard;
    const auto& ep = core.EP[epn - 1u];
    const auto& in_slot = st.in_eps[epn - 1u];
    const auto& out_slot = st.out_eps[epn - 1u];
    out.txcsr = ep.TXCSR.reg;
    out.rxcsr = ep.RXCSR.reg;
    out.rxcount = ep.RXCOUNT.b.COUNT;
    out.devctl = core.DEVCTL.reg;
    out.power = core.POWER.reg;
    out.frame = core.FRAME.b.NUMBER;
    out.rx_dpb_disable = core.RXDPKTBUFDIS.reg;
    out.irq_raw1 = wrap.IRQSTATRAW1.reg;
    out.intrtxe = core.INTRTXE.reg;
    out.intrrxe = core.INTRRXE.reg;
    out.irq_en0 = wrap.IRQENABLESET0.reg;
    out.irq_raw0 = wrap.IRQSTATRAW0.reg;
    out.in_xferred = in_slot.xferred;
    out.in_total = in_slot.total_len;
    out.out_xferred = out_slot.xferred;
    out.out_total = out_slot.total_len;
    out.in_active = in_slot.active;
    out.out_active = out_slot.active;
    out.rx_acked = out_slot.rx_acked;
    out.rx_overflows = out_slot.rx_overflows;
    out.rx_packets = out_slot.rx_packets;
    out.rx_deferred_holds = out_slot.rx_deferred_holds;
    out.rx_task_drains = out_slot.rx_task_drains;
    out.rx_short_pkts = out_slot.rx_short_pkts;
    out.rx_spurious_irqs = out_slot.rx_spurious_irqs;
    out.last_cbw_len = out_slot.last_cbw_len;
    out.last_cbw_lba = out_slot.last_cbw_lba;
    out.last_cbw_blocks = out_slot.last_cbw_blocks;
    out.last_cbw_cmd = out_slot.last_cbw_cmd;
    out.last_cbw_dir = out_slot.last_cbw_dir;
    out.cbw_out_bytes = out_slot.cbw_out_bytes;
    return out;
}

size_t TinyUsbDevice::CopyRecentTrace(PortId port,
                                      TraceEntry* out,
                                      size_t max_entries) noexcept {
    const uint8_t rhport = static_cast<uint8_t>(port);
    if (rhport >= kPortCount || out == nullptr || max_entries == 0u) {
        return 0u;
    }
    const auto& st = s_dev_ports[rhport];
    const IrqGuard guard;
    const uint32_t total = st.trace_head;
    const size_t avail = total < kTraceCapacity ? static_cast<size_t>(total) : kTraceCapacity;
    const size_t count = avail < max_entries ? avail : max_entries;
    const uint32_t start = total - static_cast<uint32_t>(count);
    for (size_t i = 0; i < count; ++i) {
        out[i] = st.trace[(start + i) % kTraceCapacity];
    }
    return count;
}

const char* TinyUsbDevice::TraceKindName(TraceKind kind) noexcept {
    switch (kind) {
        case TraceKind::kArmOut: return "ARM_OUT";
        case TraceKind::kArmIn: return "ARM_IN";
        case TraceKind::kTaskDrain: return "TASK_DRN";
        case TraceKind::kIsrRx: return "ISR_RX";
        case TraceKind::kIsrRxHold: return "RX_HOLD";
        case TraceKind::kIsrRxEmpty: return "RX_EMPTY";
        case TraceKind::kIsrTx: return "ISR_TX";
        case TraceKind::kDoneOut: return "DONE_OUT";
        case TraceKind::kDoneIn: return "DONE_IN";
        case TraceKind::kCbw: return "CBW";
        case TraceKind::kRxError: return "RX_ERR";
        default: return "NONE";
    }
}

}  // namespace HAL::USB

// =============================================================================
// TinyUSB 0.21.0 DCD C Interface
// =============================================================================

extern "C" {

// Invoked from the TinyUSB event consumer, never the DCD IRQ handler.
void am335x_dcd_speed_ready(uint8_t rhport, uint8_t speed) {
    if (!IsValidRhport(rhport)) return;
    using HAL::USB::Speed;
    const Speed negotiated = speed == TUSB_SPEED_HIGH ? Speed::kHigh
                           : speed == TUSB_SPEED_FULL ? Speed::kFull : Speed::kUnknown;
    HAL::USB::ClockCheck::OnSpeed(ToPortId(rhport), negotiated);
}

bool dcd_init(uint8_t rhport, const tusb_rhport_init_t* rh_init) {
    if (!IsValidRhport(rhport)) {
        return false;
    }
    const PortId port = ToPortId(rhport);
    auto& st = s_dev_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::DevCore(port);

    st = DevPortState{};
    st.allow_high_speed = (rh_init == nullptr || rh_init->speed == TUSB_SPEED_HIGH ||
                           rh_init->speed == TUSB_SPEED_AUTO);

    UsbIrq::DisablePort(port);
    if (!UsbSubsystem::EnablePortPhy(port, Role::kDevice)) {
        return false;
    }
    if (!UsbSubsystem::ResetWrapper(port)) {
        return false;
    }
    UsbSubsystem::ConfigureRole(port, Role::kDevice);

    wrap.IRQENABLECLR0.reg = WrapperIrq0::kAllSources;
    wrap.IRQENABLECLR1.reg = WrapperIrq1::kAllSources;
    wrap.IRQSTAT0.reg = WrapperIrq0::kAllSources;
    wrap.IRQSTAT1.reg = WrapperIrq1::kAllSources;

    constexpr uint32_t kDevBusEvents =
        WrapperIrq1::kResetBabble | WrapperIrq1::kSuspend | WrapperIrq1::kResume |
        WrapperIrq1::kDisconnect;

    core.FADDR.reg = 0;
    core.INTRTXE.reg = WrapperIrq0::kEp0;
    core.INTRRXE.reg = 0;
    core.INTRUSBE.reg = static_cast<uint8_t>(kDevBusEvents);
    core.TXDPKTBUFDIS.reg = 0xFFFEu;  // Single-packet buffering matches FifoAllocator(dpb=false)
    core.RXDPKTBUFDIS.reg = 0xFFFEu;
    wrap.IRQENABLESET0.reg = WrapperIrq0::kEp0;
    wrap.IRQENABLESET1.reg = kDevBusEvents;

    UsbIrq::RegisterPort(port, &OnDevUsbIrq, &st);
    st.initialized = true;

#if defined(AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER) && AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER
    // Leave SOFTCONN low until the composite task has qualified external power.
    // Set HSENABLE now so the startup diagnostics still describe this build.
    if (rhport == 0u) {
        MUSB_POWER_reg_t power{};
        power.reg = core.POWER.reg;
        power.b.SOFTCONN = 0u;
        power.b.HSENABLE = st.allow_high_speed ? 1u : 0u;
        core.POWER.reg = power.reg;
    } else
#endif
    {
        dcd_connect(rhport);
    }
    DataSyncBarrier();

#if defined(AM335X_MSC_TRACE) && !AM335X_MSC_TRACE
    LOG_I(kTag, "%s DCD started HSENABLE=%u", PortName(port), unsigned(core.POWER.b.HSENABLE));
#elif defined(__arm__)
    LOG_I(kTag,
          "%s TinyUSB DCD started (USBSS=%08lX WRAP=%08lX MODE=%03lX HS=%u "
          "CORE=%08lX/M4=%u PER=%08lX CTRL=%08lX)",
          PortName(port),
          static_cast<unsigned long>(AM335x_USBSS->REVREG.reg),
          static_cast<unsigned long>(wrap.REV.reg),
          static_cast<unsigned long>(wrap.MODE.reg),
          unsigned(core.POWER.b.HSENABLE),
          static_cast<unsigned long>(REGS::PRCM::AM335x_CM_WKUP->CLKSEL_DPLL_CORE.reg),
          unsigned(REGS::PRCM::AM335x_CM_WKUP->DIV_M4_DPLL_CORE.b.HSDIVIDER_CLKOUT1_DIV),
          static_cast<unsigned long>(REGS::PRCM::AM335x_CM_WKUP->CLKSEL_DPLL_PERIPH.reg),
          static_cast<unsigned long>(
              (port == PortId::kUsb0) ? REGS::CONTROL_MODULE::AM335x_CONTROL_MODULE->usb_ctrl0.reg
                                      : REGS::CONTROL_MODULE::AM335x_CONTROL_MODULE->usb_ctrl1.reg));
#else
    LOG_I(kTag,
          "%s TinyUSB DCD started (WRAP=%08lX MODE=%03lX HS=%u)",
          PortName(port),
          static_cast<unsigned long>(wrap.REV.reg),
          static_cast<unsigned long>(wrap.MODE.reg),
          unsigned(core.POWER.b.HSENABLE));
#endif
    return true;
}

bool dcd_deinit(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return false;
    }
    const PortId port = ToPortId(rhport);
    auto& st = s_dev_ports[rhport];
    if (!st.initialized) {
        return true;
    }

    auto& wrap = UsbSubsystem::Wrapper(port);
    dcd_disconnect(rhport);
    UsbIrq::DisablePort(port);
    ResetAllDeviceEndpoints(rhport);
    wrap.IRQENABLECLR0.reg = WrapperIrq0::kAllSources;
    wrap.IRQENABLECLR1.reg = WrapperIrq1::kAllSources;
    wrap.IRQSTAT0.reg = WrapperIrq0::kAllSources;
    wrap.IRQSTAT1.reg = WrapperIrq1::kAllSources;
    UsbIrq::UnregisterPort(port);
    st.initialized = false;
    DataSyncBarrier();
    return true;
}

void dcd_int_enable(uint8_t rhport) {
    if (IsValidRhport(rhport)) {
        UsbIrq::EnablePort(ToPortId(rhport));
    }
}

void dcd_int_disable(uint8_t rhport) {
    if (IsValidRhport(rhport)) {
        UsbIrq::DisablePort(ToPortId(rhport));
    }
}

void dcd_connect(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    auto& st = s_dev_ports[rhport];
    auto& core = UsbSubsystem::DevCore(ToPortId(rhport));
    MUSB_POWER_reg_t power{};
    power.reg = core.POWER.reg;
    power.b.HSENABLE = st.allow_high_speed ? 1u : 0u;
    power.b.SOFTCONN = 1u;
    core.POWER.reg = power.reg;
    DataSyncBarrier();
}

void dcd_disconnect(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    auto& st = s_dev_ports[rhport];
    auto& core = UsbSubsystem::DevCore(ToPortId(rhport));
    MUSB_POWER_reg_t power{};
    power.reg = core.POWER.reg;
    power.b.SOFTCONN = 0u;
    core.POWER.reg = power.reg;
    st.connected = false;
    DataSyncBarrier();
}

void dcd_set_address(uint8_t rhport, uint8_t dev_addr) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    auto& st = s_dev_ports[rhport];
    auto& core = UsbSubsystem::DevCore(ToPortId(rhport));

    const IrqGuard guard;
    st.pending_addr = dev_addr;
    st.ep0_state = Ep0DevState::kStatusIn;
    st.ep0_buf = nullptr;
    st.ep0_total_len = 0;
    st.ep0_xferred = 0;
    st.ep0_in_flight = 0;
    // Acknowledge SETUP and trigger Status IN ZLP; FADDR is committed on the completion IRQ.
    core.EP0.CSR0.reg = DevCsr0::kServicedRxReady | DevCsr0::kDataEnd;
    st.ep0_rxrdy_cleared = true;
    DataSyncBarrier();
}

void dcd_remote_wakeup(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    auto& core = UsbSubsystem::DevCore(ToPortId(rhport));
    MUSB_POWER_reg_t power{};
    power.reg = core.POWER.reg;
    power.b.RESUME = 1u;
    core.POWER.reg = power.reg;
    DataSyncBarrier();
    DelayMs(10u);
    power.b.RESUME = 0u;
    core.POWER.reg = power.reg;
    DataSyncBarrier();
}

void dcd_sof_enable(uint8_t rhport, bool en) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    const PortId port = ToPortId(rhport);
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::DevCore(port);
    if (en) {
        core.INTRUSBE.b.SOF = 1u;
        wrap.IRQENABLESET1.reg = WrapperIrq1::kSof;
    } else {
        core.INTRUSBE.b.SOF = 0u;
        wrap.IRQENABLECLR1.reg = WrapperIrq1::kSof;
    }
    DataSyncBarrier();
}

void dcd_edpt_close_all(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    const IrqGuard guard;
    ResetAllDeviceEndpoints(rhport);
}

bool dcd_edpt_open(uint8_t rhport, tusb_desc_endpoint_t const* desc_ep) {
    if (!IsValidRhport(rhport) || desc_ep == nullptr) {
        return false;
    }
    const uint8_t ep_addr = desc_ep->bEndpointAddress;
    const uint8_t epn = tu_edpt_number(ep_addr);
    const uint16_t mps = tu_edpt_packet_size(desc_ep);
    if (epn == 0u || epn > kMaxLocalEps || mps == 0u) {
        return epn == 0u;
    }

    const PortId port = ToPortId(rhport);
    auto& st = s_dev_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::DevCore(port);
    const bool is_in = (tu_edpt_dir(ep_addr) == TUSB_DIR_IN);
    const bool is_iso = (desc_ep->bmAttributes.xfer == TUSB_XFER_ISOCHRONOUS);

    FifoAllocation alloc{};
    {
        const IrqGuard guard;
        DevEpSlot& slot = is_in ? st.in_eps[epn - 1u] : st.out_eps[epn - 1u];
        if (slot.opened && slot.fifo_alloc.valid()) {
            (void)st.fifo_allocator.Free(slot.fifo_alloc);
        }

        alloc = st.fifo_allocator.Allocate(mps, false);
        if (!alloc.valid()) {
            LOG_E(kTag, "%s FIFO alloc failed for EP %02X mps=%u", PortName(port),
                  unsigned(ep_addr), unsigned(mps));
            return false;
        }

        const uint8_t saved_idx = core.INDEX.reg;
        core.INDEX.reg = epn;
        if (is_in) {
            core.TXFIFOSZ.reg = alloc.EncodeSizeReg().reg;
            core.TXFIFOADD.reg = alloc.EncodeAddrReg().reg;
            core.TXDPKTBUFDIS.reg = static_cast<uint16_t>(core.TXDPKTBUFDIS.reg | (1u << epn));
        } else {
            core.RXFIFOSZ.reg = alloc.EncodeSizeReg().reg;
            core.RXFIFOADD.reg = alloc.EncodeAddrReg().reg;
            core.RXDPKTBUFDIS.reg = static_cast<uint16_t>(core.RXDPKTBUFDIS.reg | (1u << epn));
        }
        core.INDEX.reg = saved_idx;

        auto& ep = core.EP[epn - 1u];
        if (is_in) {
            ep.TXMAXP.reg = mps;
            const uint16_t base_csr = DevTxCsr::kModeTx | DevTxCsr::kClearToggle |
                                      (is_iso ? DevTxCsr::kIso : 0u);
            ep.TXCSR.reg = (ep.TXCSR.reg & DevTxCsr::kFifoNotEmpty)
                               ? (base_csr | DevTxCsr::kFlushFifo)
                               : base_csr;
            const uint32_t bit = WrapperIrq0::TxEp(epn);
            wrap.IRQSTAT0.reg = bit;
            core.INTRTXE.reg = static_cast<uint16_t>(core.INTRTXE.reg | (1u << epn));
            wrap.IRQENABLESET0.reg = bit;
        } else {
            ep.RXMAXP.reg = mps;
            const uint16_t base_csr = DevRxCsr::kClearToggle | (is_iso ? DevRxCsr::kIso : 0u);
            ep.RXCSR.reg = (ep.RXCSR.reg & DevRxCsr::kPacketReady)
                               ? (base_csr | DevRxCsr::kFlushFifo)
                               : base_csr;
            const uint32_t bit = WrapperIrq0::RxEp(epn);
            wrap.IRQSTAT0.reg = bit;
            core.INTRRXE.reg = static_cast<uint16_t>(core.INTRRXE.reg | (1u << epn));
            wrap.IRQENABLESET0.reg = bit;
        }

        slot = {};
        slot.opened = true;
        slot.is_iso = is_iso;
        slot.mps = mps;
        slot.fifo_alloc = alloc;
        DataSyncBarrier();
    }

#if defined(AM335X_DCD_VERBOSE_OPEN) && AM335X_DCD_VERBOSE_OPEN
    LOG_D(kTag,
          "%s open EP %02X (%s, FIFO +0x%04X/%uB, mps=%u)",
          PortName(port),
          unsigned(ep_addr),
          is_in ? "IN" : "OUT",
          unsigned(alloc.byte_offset()),
          unsigned(alloc.total_bytes()),
          unsigned(mps));
#endif
    return true;
}

bool dcd_edpt_iso_alloc(uint8_t rhport, uint8_t ep_addr, uint16_t largest_packet_size) {
    (void)rhport;
    (void)ep_addr;
    (void)largest_packet_size;
    return true;
}

bool dcd_edpt_iso_activate(uint8_t rhport, tusb_desc_endpoint_t const* desc_ep) {
    return dcd_edpt_open(rhport, desc_ep);
}

bool dcd_edpt_xfer(uint8_t rhport,
                   uint8_t ep_addr,
                   uint8_t* buffer,
                   uint16_t total_bytes,
                   bool is_isr) {
    if (!IsValidRhport(rhport)) {
        return false;
    }
    const PortId port = ToPortId(rhport);
    auto& st = s_dev_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::DevCore(port);

    const uint8_t epn = tu_edpt_number(ep_addr);
    const bool is_in = (tu_edpt_dir(ep_addr) == TUSB_DIR_IN);

    bool emit_xfer_done = false;
    xfer_result_t emit_result = XFER_RESULT_SUCCESS;
    uint16_t emit_len = 0;
    bool replay_setup = false;
    uint8_t deferred_setup[8]{};

    {
        const IrqGuard guard;
        if (epn == 0u) {
            st.ep0_buf = buffer;
            st.ep0_total_len = total_bytes;
            st.ep0_xferred = 0;
            st.ep0_in_flight = 0;

            if (is_in) {
                if (total_bytes == 0u) {
                    if (!st.ep0_rxrdy_cleared) {
                        // STATUS IN ZLP (wLength==0 request or after DATA OUT):
                        // ServicedRxPktRdy | DataEnd (no TxPktRdy) triggers automatic ZLP.
                        st.ep0_state = Ep0DevState::kStatusIn;
                        st.ep0_rxrdy_cleared = true;
                        core.EP0.CSR0.reg = DevCsr0::kServicedRxReady | DevCsr0::kDataEnd;
                        DataSyncBarrier();
                    } else {
                        // DATA IN trailing ZLP (exact-multiple descriptor < wLength):
                        // TxPktRdy | DataEnd sends a 0-byte DATA IN packet and ends Data stage.
                        st.ep0_state = Ep0DevState::kDataIn;
                        st.ep0_last_in_packet = true;
                        core.EP0.CSR0.reg = DevCsr0::kTxReady | DevCsr0::kDataEnd;
                        DataSyncBarrier();
                    }
                } else {
                    st.ep0_state = Ep0DevState::kDataIn;
                    StartEp0InPacket(core, st);
                }
            } else {
                if (total_bytes == 0u) {
                    // STATUS OUT ZLP (handled by MUSB hardware after DATAEND on last DATA IN).
                    CaptureCoalescedSetupIfPresent(core, st);
                    st.ep0_state = Ep0DevState::kIdle;
                    emit_xfer_done = true;
                    emit_len = 0u;
                    replay_setup = TakeDeferredSetupLocked(st, deferred_setup);
                } else {
                    st.ep0_state = Ep0DevState::kDataOut;
                    if (!st.ep0_rxrdy_cleared) {
                        core.EP0.CSR0.reg = DevCsr0::kServicedRxReady;
                        st.ep0_rxrdy_cleared = true;
                        DataSyncBarrier();
                    }
                }
            }
        } else {
            if (epn > kMaxLocalEps) {
                return false;
            }
            DevEpSlot& slot = is_in ? st.in_eps[epn - 1u] : st.out_eps[epn - 1u];
            if (!slot.opened) {
                return false;
            }

            slot.buf = buffer;
            slot.total_len = total_bytes;
            slot.xferred = 0;
            slot.in_flight = 0;
            slot.need_zlp = false;
            slot.active = true;

            if (is_in) {
                PushTraceLocked(st, TinyUsbDevice::TraceKind::kArmIn, epn,
                                core.EP[epn - 1u].TXCSR.reg, 0u, 0u, total_bytes);
                StartDevTxPacket(core, epn, slot);
            } else {
                const uint32_t bit = WrapperIrq0::RxEp(epn);
                auto& ep = core.EP[epn - 1u];
                PushTraceLocked(st, TinyUsbDevice::TraceKind::kArmOut, epn,
                                ep.RXCSR.reg, ep.RXCOUNT.b.COUNT, 0u, total_bytes);
                // Enable before checking RXPKTRDY to close the lost-edge window.
                // A pending packet here is always unread and belongs to this arm.
                wrap.IRQENABLESET0.reg = bit;
                DataSyncBarrier();
                if (ep.RXCSR.reg & DevRxCsr::kPacketReady) {
                    const RxProgress progress =
                        DrainOneDevRxPacketLocked(rhport, core, epn, true, emit_len);
                    emit_xfer_done = progress != RxProgress::kPending;
                    emit_result = progress == RxProgress::kFailed ? XFER_RESULT_FAILED
                                                                  : XFER_RESULT_SUCCESS;
                }
            }
        }
    }

    // Emit FreeRTOS queue events strictly OUTSIDE IrqGuard!
    if (emit_xfer_done) {
        EmitDevXferComplete(rhport, ep_addr, emit_len, emit_result, is_isr);
    }
    if (replay_setup) {
        dcd_event_setup_received(rhport, deferred_setup, is_isr);
    }
    return true;
}

void dcd_edpt_stall(uint8_t rhport, uint8_t ep_addr) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    auto& st = s_dev_ports[rhport];
    auto& core = UsbSubsystem::DevCore(ToPortId(rhport));
    const uint8_t epn = tu_edpt_number(ep_addr);

    bool replay_setup = false;
    uint8_t deferred_setup[8]{};
    {
        const IrqGuard guard;
        if (epn == 0u) {
            // usbd stalls TU_EP0_OUT then TU_EP0_IN; MUSB EP0 is bidirectional, handle once.
            if (ep_addr == TU_EP0_OUT) {
                if (st.ep0_state == Ep0DevState::kStatusOut) {
                    CaptureCoalescedSetupIfPresent(core, st);
                }
                if (st.ep0_deferred_setup_valid) {
                    // Next SETUP already arrived for a fresh request; do not stall it.
                    st.ep0_state = Ep0DevState::kIdle;
                    replay_setup = TakeDeferredSetupLocked(st, deferred_setup);
                } else {
                    uint16_t csr = DevCsr0::kSendStall;
                    if (!st.ep0_rxrdy_cleared) {
                        csr |= DevCsr0::kServicedRxReady;
                        st.ep0_rxrdy_cleared = true;
                    }
                    core.EP0.CSR0.reg = csr;
                    st.ep0_state = Ep0DevState::kIdle;
                    DataSyncBarrier();
                }
            }
        } else if (epn <= kMaxLocalEps) {
            auto& ep = core.EP[epn - 1u];
            if (tu_edpt_dir(ep_addr) == TUSB_DIR_IN) {
                ep.TXCSR.reg = static_cast<uint16_t>(ep.TXCSR.reg | DevTxCsr::kSendStall);
                st.in_eps[epn - 1u].active = false;
            } else {
                // RXPKTRDY is W0C; a newly arrived packet must not be discarded here.
                ep.RXCSR.reg = static_cast<uint16_t>(ep.RXCSR.reg | DevRxCsr::kSendStall |
                                                     DevRxCsr::kPacketReady);
                st.out_eps[epn - 1u].active = false;
            }
            DataSyncBarrier();
        }
    }

    if (replay_setup) {
        dcd_event_setup_received(rhport, deferred_setup, false);
    }
}

void dcd_edpt_clear_stall(uint8_t rhport, uint8_t ep_addr) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    auto& core = UsbSubsystem::DevCore(ToPortId(rhport));
    const uint8_t epn = tu_edpt_number(ep_addr);
    if (epn == 0u || epn > kMaxLocalEps) {
        return;
    }

    const IrqGuard guard;
    auto& st = s_dev_ports[rhport];
    auto& ep = core.EP[epn - 1u];
    if (tu_edpt_dir(ep_addr) == TUSB_DIR_IN) {
        auto& slot = st.in_eps[epn - 1u];
        const uint16_t old_csr = ep.TXCSR.reg;
        uint16_t csr = DevTxCsr::kModeTx | DevTxCsr::kClearToggle;
        if (slot.is_iso) {
            csr |= DevTxCsr::kIso;
        }
        if (old_csr & (DevTxCsr::kTxReady | DevTxCsr::kFifoNotEmpty)) {
            csr |= DevTxCsr::kFlushFifo;
        }
        slot.active = false;
        ep.TXCSR.reg = csr;
    } else {
        auto& slot = st.out_eps[epn - 1u];
        auto& wrap = UsbSubsystem::Wrapper(ToPortId(rhport));
        const uint16_t old_csr = ep.RXCSR.reg;
        uint16_t csr = DevRxCsr::kClearToggle;
        if (slot.is_iso) {
            csr |= DevRxCsr::kIso;
        }
        // CLEAR_FEATURE after HALT is an explicit recovery boundary.
        // Discard old data only here (or on reset/error), never between chunks.
        if (old_csr & DevRxCsr::kPacketReady) {
            csr |= DevRxCsr::kFlushFifo;
        }
        slot.active = false;
        ep.RXCSR.reg = csr;
        const uint32_t bit = WrapperIrq0::RxEp(epn);
        // Do not acknowledge the wrapper after releasing the FIFO: an OUT
        // from the next command could have arrived already.
        wrap.IRQENABLESET0.reg = bit;
    }
    DataSyncBarrier();
}

void dcd_int_handler(uint8_t rhport) {
    if (!IsValidRhport(rhport)) {
        return;
    }
    auto& st = s_dev_ports[rhport];
    if (!st.initialized) {
        return;
    }
    auto& core = UsbSubsystem::DevCore(ToPortId(rhport));

    uint32_t ep_stat = 0;
    uint32_t usb_stat = 0;
    {
        const IrqGuard guard;
        ep_stat = st.isr_ep_status;
        usb_stat = st.isr_usb_status;
        st.isr_ep_status = 0;
        st.isr_usb_status = 0;
    }

    if (usb_stat & WrapperIrq1::kResetBabble) {
#if defined(AM335X_MSC_TRACE) && AM335X_MSC_TRACE
        if (rhport == 0u) {
            // Preserve the state at RESET IRQ, before software clears endpoint slots.
            am335x_msc_trace_before_reset(ep_stat, usb_stat);
        }
#endif
        ResetAllDeviceEndpoints(rhport);
        core.FADDR.reg = 0;
        core.INTRTXE.reg = WrapperIrq0::kEp0;
        core.INTRRXE.reg = 0;
        core.TXDPKTBUFDIS.reg = 0xFFFEu;
        core.RXDPKTBUFDIS.reg = 0xFFFEu;
        st.active_addr = 0;
        st.pending_addr = 0;
        st.connected = true;
        st.suspended = false;
        const tusb_speed_t spd = core.POWER.b.HSMODE ? TUSB_SPEED_HIGH : TUSB_SPEED_FULL;
        st.speed = (spd == TUSB_SPEED_HIGH) ? Speed::kHigh : Speed::kFull;
        st.bus_resets = st.bus_resets + 1u;
        // Old non-control endpoint IRQs from before reset do not belong to the new session.
        ep_stat &= WrapperIrq0::kEp0;
        dcd_event_bus_reset(rhport, spd, true);
    }

    if (usb_stat & WrapperIrq1::kDisconnect) {
        st.bus_disconnects = st.bus_disconnects + 1u;
        st.connected = false;
        st.suspended = false;
        dcd_event_bus_signal(rhport, DCD_EVENT_UNPLUGGED, true);
    }

    if (usb_stat & WrapperIrq1::kSuspend) {
        st.bus_suspends = st.bus_suspends + 1u;
        st.suspended = true;
        dcd_event_bus_signal(rhport, DCD_EVENT_SUSPEND, true);
    }

    if (usb_stat & WrapperIrq1::kResume) {
        st.bus_resumes = st.bus_resumes + 1u;
        st.suspended = false;
        dcd_event_bus_signal(rhport, DCD_EVENT_RESUME, true);
    }

    if (usb_stat & WrapperIrq1::kSof) {
        dcd_event_sof(rhport, core.FRAME.b.NUMBER, true);
    }

    if (ep_stat & WrapperIrq0::kEp0) {
        ProcessDevEp0Irq(rhport, core);
    }

    uint32_t tx_bits = (ep_stat >> 1u) & 0x7FFFu;
    while (tx_bits != 0u) {
        const uint8_t idx = static_cast<uint8_t>(__builtin_ctz(tx_bits));
        ProcessDevTxIrq(rhport, core, static_cast<uint8_t>(idx + 1u));
        tx_bits &= ~(1u << idx);
    }

    uint32_t rx_bits = (ep_stat >> 17u) & 0x7FFFu;
    while (rx_bits != 0u) {
        const uint8_t idx = static_cast<uint8_t>(__builtin_ctz(rx_bits));
        ProcessDevRxIrq(rhport, core, static_cast<uint8_t>(idx + 1u));
        rx_bits &= ~(1u << idx);
    }
}

#if CFG_TUD_MEM_DCACHE_ENABLE
bool dcd_dcache_clean(const void* addr, uint32_t data_size) {
    if (addr != nullptr && data_size > 0u) {
        cp15_D_cache_clean_buff(static_cast<unsigned int>(reinterpret_cast<uintptr_t>(addr)),
                                data_size);
    }
    return true;
}

bool dcd_dcache_invalidate(const void* addr, uint32_t data_size) {
    if (addr != nullptr && data_size > 0u) {
        cp15_D_cache_flush_buff(static_cast<unsigned int>(reinterpret_cast<uintptr_t>(addr)),
                                data_size);
    }
    return true;
}

bool dcd_dcache_clean_invalidate(const void* addr, uint32_t data_size) {
    if (addr != nullptr && data_size > 0u) {
        cp15_D_cache_clean_flush_buff(
            static_cast<unsigned int>(reinterpret_cast<uintptr_t>(addr)), data_size);
    }
    return true;
}
#endif

}  // extern "C"

#endif  // CFG_TUD_ENABLED
