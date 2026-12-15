#include "hal/USB/tusb_dcd_am335x.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "hal/USB/FifoAllocator.hpp"
#include "hal/USB/UsbIrq.hpp"
#include "hal/USB/UsbSubsystem.hpp"
#include "log/log.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "tusb.h"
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

enum class Ep0DevState : uint8_t {
    kIdle,
    kDataIn,
    kDataOut,
    kStatusIn,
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
    volatile uint32_t xfer_completed = 0;
    volatile uint32_t xfer_errors = 0;
};

DevPortState s_dev_ports[kPortCount]{};

[[nodiscard]] constexpr bool IsValidRhport(uint8_t rhport) noexcept {
    return rhport < kPortCount;
}

[[nodiscard]] constexpr PortId ToPortId(uint8_t rhport) noexcept {
    return rhport == 0u ? PortId::kUsb0 : PortId::kUsb1;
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

void EmitDevXferComplete(uint8_t rhport,
                         uint8_t ep_addr,
                         uint32_t len,
                         xfer_result_t result,
                         bool in_isr) noexcept {
    auto& st = s_dev_ports[rhport];
    if (result == XFER_RESULT_SUCCESS) {
        ++st.xfer_completed;
    } else {
        ++st.xfer_errors;
    }
    dcd_event_xfer_complete(rhport, ep_addr, len, static_cast<uint8_t>(result), in_isr);
}

void DispatchEp0Setup(uint8_t rhport, const uint8_t setup[8], bool in_isr) noexcept {
    auto& st = s_dev_ports[rhport];
    st.ep0_remain_wlength =
        static_cast<uint16_t>(setup[6]) | (static_cast<uint16_t>(setup[7]) << 8u);
    st.ep0_last_in_packet = false;
    st.ep0_rxrdy_cleared = false;
    st.ep0_state = Ep0DevState::kIdle;
    ++st.setup_packets;
    dcd_event_setup_received(rhport, setup, in_isr);
}

void TryReplayDeferredSetup(uint8_t rhport, bool in_isr) noexcept {
    auto& st = s_dev_ports[rhport];
    if (!st.ep0_deferred_setup_valid) {
        return;
    }
    uint8_t setup[8]{};
    std::memcpy(setup, st.ep0_deferred_setup, sizeof(setup));
    st.ep0_deferred_setup_valid = false;
    DispatchEp0Setup(rhport, setup, in_isr);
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

void DrainDevRxPacket(uint8_t rhport,
                      AM335x_MUSB_DEV_Type& core,
                      uint8_t epn,
                      bool in_isr) noexcept {
    auto& st = s_dev_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(ToPortId(rhport));
    auto& slot = st.out_eps[epn - 1u];
    auto& ep = core.EP[epn - 1u];

    const uint16_t csr = ep.RXCSR.reg;
    if (csr & DevRxCsr::kSentStall) {
        ep.RXCSR.reg = static_cast<uint16_t>(csr & ~(DevRxCsr::kSentStall | DevRxCsr::kOverrun));
        DataSyncBarrier();
        return;
    }
    if (!(csr & DevRxCsr::kPacketReady)) {
        return;
    }

    if (!slot.opened || !slot.active) {
        // Packet arrived before TinyUSB submitted a buffer: mask RX IRQ and leave in FIFO.
        // dcd_edpt_xfer() will re-enable RX IRQ and drain it immediately.
        wrap.IRQENABLECLR0.reg = WrapperIrq0::RxEp(epn);
        core.INTRRXE.reg = static_cast<uint16_t>(core.INTRRXE.reg & ~(1u << epn));
        return;
    }

    const uint16_t count = ep.RXCOUNT.b.COUNT;
    const uint16_t remaining = static_cast<uint16_t>(slot.total_len - slot.xferred);
    const uint16_t take = count < remaining ? count : remaining;
    if (take > 0 && slot.buf != nullptr) {
        ReadDevFifo(core, epn, slot.buf + slot.xferred, take);
    }
    if (count > take) {
        ep.RXCSR.reg = DevRxCsr::kFlushFifo;
    } else {
        // Clear RXPKTRDY (W0C) while preserving ISO bit.
        ep.RXCSR.reg = slot.is_iso ? DevRxCsr::kIso : 0u;
    }
    DataSyncBarrier();

    slot.xferred = static_cast<uint16_t>(slot.xferred + take);
    if (count < slot.mps || slot.xferred >= slot.total_len) {
        slot.active = false;
        EmitDevXferComplete(rhport, epn, slot.xferred, XFER_RESULT_SUCCESS, in_isr);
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
                    // If the next SETUP already coalesced right after STATUS OUT, stash it
                    // so it replays cleanly once usbd completes the STATUS OUT stage.
                    CaptureCoalescedSetupIfPresent(core, st);
                }
                st.ep0_state = Ep0DevState::kIdle;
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
            DispatchEp0Setup(rhport, setup, true);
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

    slot.xferred = static_cast<uint16_t>(slot.xferred + slot.in_flight);
    slot.in_flight = 0;

    if (slot.xferred < slot.total_len) {
        StartDevTxPacket(core, epn, slot);
    } else if (slot.need_zlp) {
        slot.need_zlp = false;
        StartDevTxPacket(core, epn, slot);
    } else {
        slot.active = false;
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
    const auto& st = s_dev_ports[rhport];
    Stats out{};
    out.irq_count = UsbIrq::IrqCount(port);
    out.bus_resets = st.bus_resets;
    out.setup_packets = st.setup_packets;
    out.xfer_completed = st.xfer_completed;
    out.xfer_errors = st.xfer_errors;
    out.fifo_used_bytes = static_cast<uint32_t>(st.fifo_allocator.used_bytes());
    out.speed = st.speed;
    out.connected = st.connected;
    out.suspended = st.suspended;
    out.address = st.active_addr;
    return out;
}

}  // namespace HAL::USB

// =============================================================================
// TinyUSB 0.21.0 DCD C Interface
// =============================================================================

extern "C" {

bool dcd_init(uint8_t rhport, const tusb_rhport_init_t* rh_init) {
    if (!IsValidRhport(rhport)) {
        return false;
    }
    const PortId port = ToPortId(rhport);
    auto& st = s_dev_ports[rhport];
    auto& wrap = UsbSubsystem::Wrapper(port);
    auto& core = UsbSubsystem::DevCore(port);

    st = {};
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
    wrap.IRQENABLESET0.reg = WrapperIrq0::kEp0;
    wrap.IRQENABLESET1.reg = kDevBusEvents;

    UsbIrq::RegisterPort(port, &OnDevUsbIrq, &st);
    st.initialized = true;

    dcd_connect(rhport);
    DataSyncBarrier();

    LOG_I(kTag,
          "%s TinyUSB DCD started (USBSS=%08lX WRAP=%08lX MODE=%03lX HS=%u)",
          PortName(port),
          static_cast<unsigned long>(AM335x_USBSS->REVREG.reg),
          static_cast<unsigned long>(wrap.REV.reg),
          static_cast<unsigned long>(wrap.MODE.reg),
          unsigned(core.POWER.b.HSENABLE));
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

    const IrqGuard guard;
    DevEpSlot& slot = is_in ? st.in_eps[epn - 1u] : st.out_eps[epn - 1u];
    if (slot.opened && slot.fifo_alloc.valid()) {
        (void)st.fifo_allocator.Free(slot.fifo_alloc);
    }

    const FifoAllocation alloc = st.fifo_allocator.Allocate(mps, false);
    if (!alloc.valid()) {
        LOG_E(kTag, "%s FIFO alloc failed for EP %02X mps=%u", PortName(port), unsigned(ep_addr),
              unsigned(mps));
        return false;
    }

    const uint8_t saved_idx = core.INDEX.reg;
    core.INDEX.reg = epn;
    if (is_in) {
        core.TXFIFOSZ.reg = alloc.EncodeSizeReg().reg;
        core.TXFIFOADD.reg = alloc.EncodeAddrReg().reg;
    } else {
        core.RXFIFOSZ.reg = alloc.EncodeSizeReg().reg;
        core.RXFIFOADD.reg = alloc.EncodeAddrReg().reg;
    }
    core.INDEX.reg = saved_idx;

    auto& ep = core.EP[epn - 1u];
    if (is_in) {
        ep.TXMAXP.reg = mps;
        const uint16_t base_csr = DevTxCsr::kModeTx | DevTxCsr::kClearToggle |
                                  (is_iso ? DevTxCsr::kIso : 0u);
        ep.TXCSR.reg = (ep.TXCSR.reg & DevTxCsr::kFifoNotEmpty) ? (base_csr | DevTxCsr::kFlushFifo)
                                                               : base_csr;
        const uint32_t bit = WrapperIrq0::TxEp(epn);
        wrap.IRQSTAT0.reg = bit;
        core.INTRTXE.reg = static_cast<uint16_t>(core.INTRTXE.reg | (1u << epn));
        wrap.IRQENABLESET0.reg = bit;
    } else {
        ep.RXMAXP.reg = mps;
        const uint16_t base_csr = DevRxCsr::kClearToggle | (is_iso ? DevRxCsr::kIso : 0u);
        ep.RXCSR.reg = (ep.RXCSR.reg & DevRxCsr::kPacketReady) ? (base_csr | DevRxCsr::kFlushFifo)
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

    LOG_I(kTag,
          "%s open EP %02X (%s, FIFO +0x%04X/%uB, mps=%u)",
          PortName(port),
          unsigned(ep_addr),
          is_in ? "IN" : "OUT",
          unsigned(alloc.byte_offset()),
          unsigned(alloc.total_bytes()),
          unsigned(mps));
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
                st.ep0_state = Ep0DevState::kIdle;
                EmitDevXferComplete(rhport, ep_addr, 0u, XFER_RESULT_SUCCESS, is_isr);
                TryReplayDeferredSetup(rhport, is_isr);
            } else {
                st.ep0_state = Ep0DevState::kDataOut;
                if (!st.ep0_rxrdy_cleared) {
                    core.EP0.CSR0.reg = DevCsr0::kServicedRxReady;
                    st.ep0_rxrdy_cleared = true;
                    DataSyncBarrier();
                }
            }
        }
        return true;
    }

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
        StartDevTxPacket(core, epn, slot);
    } else {
        // Re-enable RX IRQ (in case it was masked while waiting for a buffer)
        const uint32_t bit = WrapperIrq0::RxEp(epn);
        core.INTRRXE.reg = static_cast<uint16_t>(core.INTRRXE.reg | (1u << epn));
        wrap.IRQENABLESET0.reg = bit;
        DataSyncBarrier();

        // Drain immediately if a packet was already staged in the RX FIFO.
        if (core.EP[epn - 1u].RXCSR.reg & DevRxCsr::kPacketReady) {
            DrainDevRxPacket(rhport, core, epn, is_isr);
        }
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

    const IrqGuard guard;
    if (epn == 0u) {
        if (st.ep0_deferred_setup_valid) {
            // Next SETUP already arrived for a fresh request; do not stall it.
            st.ep0_state = Ep0DevState::kIdle;
            TryReplayDeferredSetup(rhport, false);
            return;
        }
        uint16_t csr = DevCsr0::kSendStall;
        if (!st.ep0_rxrdy_cleared) {
            csr |= DevCsr0::kServicedRxReady;
            st.ep0_rxrdy_cleared = true;
        }
        core.EP0.CSR0.reg = csr;
        st.ep0_state = Ep0DevState::kIdle;
    } else if (epn <= kMaxLocalEps) {
        auto& ep = core.EP[epn - 1u];
        if (tu_edpt_dir(ep_addr) == TUSB_DIR_IN) {
            ep.TXCSR.reg = static_cast<uint16_t>(ep.TXCSR.reg | DevTxCsr::kSendStall);
            st.in_eps[epn - 1u].active = false;
        } else {
            ep.RXCSR.reg = static_cast<uint16_t>(ep.RXCSR.reg | DevRxCsr::kSendStall);
            st.out_eps[epn - 1u].active = false;
        }
    }
    DataSyncBarrier();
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
        const auto& slot = st.in_eps[epn - 1u];
        uint16_t csr = DevTxCsr::kModeTx | DevTxCsr::kClearToggle;
        if (slot.is_iso) {
            csr |= DevTxCsr::kIso;
        }
        ep.TXCSR.reg = csr;
    } else {
        const auto& slot = st.out_eps[epn - 1u];
        uint16_t csr = DevRxCsr::kClearToggle;
        if (slot.is_iso) {
            csr |= DevRxCsr::kIso;
        }
        ep.RXCSR.reg = csr;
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
        ResetAllDeviceEndpoints(rhport);
        core.FADDR.reg = 0;
        core.INTRTXE.reg = WrapperIrq0::kEp0;
        core.INTRRXE.reg = 0;
        st.active_addr = 0;
        st.pending_addr = 0;
        st.connected = true;
        st.suspended = false;
        const tusb_speed_t spd = core.POWER.b.HSMODE ? TUSB_SPEED_HIGH : TUSB_SPEED_FULL;
        st.speed = (spd == TUSB_SPEED_HIGH) ? Speed::kHigh : Speed::kFull;
        ++st.bus_resets;
        dcd_event_bus_reset(rhport, spd, true);
    }

    if (usb_stat & WrapperIrq1::kDisconnect) {
        st.connected = false;
        st.suspended = false;
        dcd_event_bus_signal(rhport, DCD_EVENT_UNPLUGGED, true);
    }

    if (usb_stat & WrapperIrq1::kSuspend) {
        st.suspended = true;
        dcd_event_bus_signal(rhport, DCD_EVENT_SUSPEND, true);
    }

    if (usb_stat & WrapperIrq1::kResume) {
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
        DrainDevRxPacket(rhport, core, static_cast<uint8_t>(idx + 1u), true);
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
