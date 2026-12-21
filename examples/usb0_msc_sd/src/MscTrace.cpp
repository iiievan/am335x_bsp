#include "msc_trace.h"

#include <cstddef>
#include <cstdint>

#include "hal/USB/UsbIrq.hpp"
#include "hal/USB/UsbSubsystem.hpp"
#include "hal/USB/UsbTypes.hpp"
#include "hal/USB/tusb_dcd_am335x.hpp"
#include "log/log.h"
#include "tusb.h"

#if AM335X_MSC_TRACE
namespace {

using HAL::USB::IrqGuard;
using HAL::USB::NowMs;
using HAL::USB::PortId;
using HAL::USB::TinyUsbDevice;

constexpr char kTag[] = "msc_trace";
constexpr size_t kCapacity = 48;
constexpr uint32_t kQuietMs = 2500;
#ifndef AM335X_MSC_TRACE_EP
#define AM335X_MSC_TRACE_EP 1u
#endif
constexpr uint8_t kEndpoint = AM335X_MSC_TRACE_EP;

struct Entry {
    uint32_t seq;
    uint32_t ms;
    msc_trace_kind_t kind;
    uint8_t ep;
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t d;
};

struct Capture {
    Entry entries[kCapacity];
    TinyUsbDevice::TraceEntry packets[TinyUsbDevice::kTraceCapacity];
    TinyUsbDevice::EpDebug ep;
    TinyUsbDevice::Stats stats;
    size_t count;
    size_t packet_count;
    uint32_t time;
    uint32_t irq0;
    uint32_t irq1;
    uint32_t tag;
    uint8_t op;
    bool active;
    bool reset;
    // Physical layer & PER PLL snapshot
    uint32_t usb_ctrl0;
    uint32_t phy_pwr;
    uint32_t phy_term;
    uint32_t phy_chrg;
    uint32_t phy_rx_test2;
    uint32_t per_clksel;
    uint32_t per_clkdcoldo;
};

Entry ring[kCapacity]{};
size_t ring_next = 0;
size_t ring_count = 0;
uint32_t sequence = 0;
uint32_t last_event_ms = 0;
uint32_t last_tag = 0;
uint8_t last_op = 0;
bool command_active = false;
bool saw_write = false;
bool stall_reported = false;
bool reset_reported = false;
bool capture_ready = false;
Capture pending{};
Capture report{};

const char* Name(msc_trace_kind_t kind) noexcept {
    switch (kind) {
        case MSC_TRACE_CBW: return "CBW";
        case MSC_TRACE_ARM: return "ARM";
        case MSC_TRACE_ARM_BUSY: return "ARM_BUSY";
        case MSC_TRACE_ARM_FAIL: return "ARM_FAIL";
        case MSC_TRACE_DCD_DONE: return "DCD_DONE";
        case MSC_TRACE_QUEUE: return "QUEUE";
        case MSC_TRACE_QUEUE_FAIL: return "QUEUE_FAIL";
        case MSC_TRACE_DEQUEUE: return "DEQUEUE";
        case MSC_TRACE_CLASS: return "CLASS";
        case MSC_TRACE_IO_BEGIN: return "IO_BEGIN";
        case MSC_TRACE_IO_END: return "IO_END";
        case MSC_TRACE_CSW_ARM: return "CSW_ARM";
        case MSC_TRACE_CSW_DONE: return "CSW_DONE";
        case MSC_TRACE_BOT_RESET: return "BOT_RESET";
        case MSC_TRACE_CLEAR_HALT: return "CLEAR_HALT";
        case MSC_TRACE_BAD_CBW: return "BAD_CBW";
        case MSC_TRACE_BUS_RESET: return "BUS_RESET";
        case MSC_TRACE_CLASS_ERROR: return "CLASS_ERROR";
    }
    return "?";
}

void RecordLocked(msc_trace_kind_t kind, uint8_t ep, uint32_t a, uint32_t b,
                  uint32_t c, uint32_t d) noexcept {
    const uint32_t now = NowMs();
    ring[ring_next] = {++sequence, now, kind, ep, a, b, c, d};
    ring_next = (ring_next + 1u) % kCapacity;
    if (ring_count < kCapacity) {
        ++ring_count;
    }
    last_event_ms = now;
}

void CaptureLocked(bool reset, uint32_t irq0, uint32_t irq1) noexcept {
    // Never overwrite an incident that the monitor has not printed yet.
    if (capture_ready) {
        return;
    }
    pending.time = NowMs();
    pending.reset = reset;
    pending.irq0 = irq0;
    pending.irq1 = irq1;
    pending.tag = last_tag;
    pending.op = last_op;
    pending.active = command_active;
    pending.ep = TinyUsbDevice::GetEpDebug(PortId::kUsb0, kEndpoint);
    pending.stats = TinyUsbDevice::GetStats(PortId::kUsb0);
#if defined(__arm__)
    const auto& phy = HAL::USB::UsbSubsystem::Phy(PortId::kUsb0);
    pending.usb_ctrl0 = REGS::CONTROL_MODULE::AM335x_CONTROL_MODULE->usb_ctrl0.reg;
    pending.phy_pwr = phy.PWR_CNTL.reg;
    pending.phy_term = phy.TERMINATION_CONTROL.reg;
    pending.phy_chrg = phy.CHRG_DET.reg;
    pending.phy_rx_test2 = phy.RX_TEST_2.reg;
    pending.per_clksel = REGS::PRCM::AM335x_CM_WKUP->CLKSEL_DPLL_PERIPH.reg;
    pending.per_clkdcoldo = REGS::PRCM::AM335x_CM_WKUP->CLKDCOLDO_DPLL_PER.reg;
#else
    pending.usb_ctrl0 = 0;
    pending.phy_pwr = 0;
    pending.phy_term = 0;
    pending.phy_chrg = 0;
    pending.phy_rx_test2 = 0;
    pending.per_clksel = 0;
    pending.per_clkdcoldo = 0;
#endif
    pending.packet_count = TinyUsbDevice::CopyRecentTrace(
        PortId::kUsb0, pending.packets, TinyUsbDevice::kTraceCapacity);
    pending.count = ring_count;
    const size_t first = (ring_next + kCapacity - ring_count) % kCapacity;
    for (size_t i = 0; i < ring_count; ++i) {
        pending.entries[i] = ring[(first + i) % kCapacity];
    }
    capture_ready = true;
}

void PrintCapture() noexcept {
    const auto& e = report.ep;
    LOG_W(kTag, "SNAPSHOT %s t=%lu tag=%08lX op=%02X active=%u reset=%lu irq=%lu",
          report.reset ? "BUS_RESET" : "QUIET", static_cast<unsigned long>(report.time),
          static_cast<unsigned long>(report.tag), unsigned(report.op), unsigned(report.active),
          static_cast<unsigned long>(report.stats.bus_resets),
          static_cast<unsigned long>(report.stats.irq_count));
    LOG_W(kTag, "EP%u TXCSR=%04X RXCSR=%04X RXCOUNT=%u IN=%u:%u/%u OUT=%u:%u/%u",
          unsigned(kEndpoint), unsigned(e.txcsr), unsigned(e.rxcsr), unsigned(e.rxcount),
          unsigned(e.in_active), unsigned(e.in_xferred), unsigned(e.in_total),
          unsigned(e.out_active), unsigned(e.out_xferred), unsigned(e.out_total));
    LOG_W(kTag, "IRQ RAW=%08lX/%08lX EN=%08lX CORE=%04X/%04X RESET_IRQ=%08lX/%08lX",
          static_cast<unsigned long>(e.irq_raw0), static_cast<unsigned long>(e.irq_raw1),
          static_cast<unsigned long>(e.irq_en0), unsigned(e.intrtxe), unsigned(e.intrrxe),
          static_cast<unsigned long>(report.irq0), static_cast<unsigned long>(report.irq1));
    LOG_W(kTag, "RX pkts=%lu ack=%lu held=%lu drain=%lu empty=%lu ovf=%lu frame=%u DEVCTL=%02X POWER=%02X",
          static_cast<unsigned long>(e.rx_packets), static_cast<unsigned long>(e.rx_acked),
          static_cast<unsigned long>(e.rx_deferred_holds),
          static_cast<unsigned long>(e.rx_task_drains),
          static_cast<unsigned long>(e.rx_spurious_irqs),
          static_cast<unsigned long>(e.rx_overflows), unsigned(e.frame),
          unsigned(e.devctl), unsigned(e.power));
    LOG_W(kTag,
          "PHY CTRL0=%08lX PWR=%08lX TERM=%08lX CHRG=%08lX RXT2=%08lX PER=%08lX/%08lX",
          static_cast<unsigned long>(report.usb_ctrl0),
          static_cast<unsigned long>(report.phy_pwr),
          static_cast<unsigned long>(report.phy_term),
          static_cast<unsigned long>(report.phy_chrg),
          static_cast<unsigned long>(report.phy_rx_test2),
          static_cast<unsigned long>(report.per_clksel),
          static_cast<unsigned long>(report.per_clkdcoldo));
    for (size_t i = 0; i < report.count; ++i) {
        const auto& t = report.entries[i];
        LOG_W(kTag, "#%lu t=%lu %s ep=%02X a=%08lX b=%08lX c=%08lX d=%08lX",
              static_cast<unsigned long>(t.seq), static_cast<unsigned long>(t.ms), Name(t.kind),
              unsigned(t.ep), static_cast<unsigned long>(t.a), static_cast<unsigned long>(t.b),
              static_cast<unsigned long>(t.c), static_cast<unsigned long>(t.d));
    }
    for (size_t i = 0; i < report.packet_count; ++i) {
        const auto& t = report.packets[i];
        LOG_W(kTag, "PIO t=%lu %s csr=%04X cnt=%u xfer=%u/%u",
              static_cast<unsigned long>(t.time_ms), TinyUsbDevice::TraceKindName(t.kind),
              unsigned(t.csr), unsigned(t.count), unsigned(t.xferred), unsigned(t.total));
    }
    LOG_W(kTag, "END SNAPSHOT");
}
}  // namespace

extern "C" void am335x_msc_trace(msc_trace_kind_t kind, uint8_t ep, uint32_t a, uint32_t b,
                                  uint32_t c, uint32_t d) {
    const IrqGuard guard;
    if (kind == MSC_TRACE_CBW) {
        last_op = static_cast<uint8_t>(a);
        last_tag = b;
        command_active = true;
        saw_write = saw_write || last_op == 0x2Au;
    } else if (kind == MSC_TRACE_CSW_DONE || kind == MSC_TRACE_BOT_RESET) {
        command_active = false;
    }
    RecordLocked(kind, ep, a, b, c, d);
}

extern "C" void am335x_msc_trace_before_reset(uint32_t irq0, uint32_t irq1) {
    const IrqGuard guard;
    RecordLocked(MSC_TRACE_BUS_RESET, 0, irq0, irq1, last_tag, command_active);
    // Initial enumeration resets are normal; capture the first reset after a WRITE10.
    if (saw_write && !reset_reported && !capture_ready) {
        CaptureLocked(true, irq0, irq1);
        reset_reported = true;
    }
    command_active = false;
    saw_write = false;
}

extern "C" void am335x_msc_trace_monitor(void) {
    static uint32_t last_packets = 0;
    static uint32_t last_progress = 0;
    static uint16_t last_in = 0;
    static uint16_t last_out = 0;
    {
        const IrqGuard guard;
        const uint32_t now = NowMs();
        const auto ep = TinyUsbDevice::GetEpDebug(PortId::kUsb0, kEndpoint);
        if (ep.rx_packets != last_packets || ep.in_xferred != last_in ||
            ep.out_xferred != last_out) {
            last_packets = ep.rx_packets;
            last_in = ep.in_xferred;
            last_out = ep.out_xferred;
            last_progress = now;
        }
        // Do not confuse normal idle awaiting a fresh CBW with a stalled command.
        // Capture even if BOTH DCD slots are inactive (e.g. completion lost).
        if (!capture_ready && !stall_reported && command_active && saw_write &&
            now - last_event_ms >= kQuietMs && now - last_progress >= kQuietMs) {
            CaptureLocked(false, 0, 0);
            stall_reported = true;
        }
        if (!capture_ready) {
            return;
        }
        report = pending;
        capture_ready = false;
    }
    // Slow UART/RTT formatting is deliberately outside the IRQ guard, task only.
    PrintCapture();
}

#else
extern "C" void am335x_msc_trace_monitor(void) {}
#endif
