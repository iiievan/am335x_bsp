#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "hal/USB/FifoAllocator.hpp"
#include "hal/USB/UsbIrq.hpp"
#include "hal/USB/UsbSubsystem.hpp"
#include "hal/USB/tusb_dcd_am335x.hpp"
#include "log/log.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "tusb.h"
#include "device/dcd.h"
#if defined(AM335X_MSC_TRACE) && AM335X_MSC_TRACE
#include "msc_trace.h"
static unsigned g_snapshots = 0;
static bool g_saw_reset = false;
static bool g_saw_quiet = false;
static bool g_saw_partial = false;
#endif
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

static REGS::USB::AM335x_USB_WRAP_Type g_fake_wrap[2]{};
static REGS::USB::AM335x_MUSB_DEV_Type g_fake_dev[2]{};
static uint32_t g_fake_ms = 0;

extern "C" {
uint32_t tusb_time_millis_api(void) { return g_fake_ms; }
void log_print_format(log_level_t, const char*, const char* fmt, ...) {
#if defined(AM335X_MSC_TRACE) && AM335X_MSC_TRACE
    char line[256]{};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    if (std::strstr(line, "SNAPSHOT ")) {
        ++g_snapshots;
        g_saw_reset |= std::strstr(line, "BUS_RESET") != nullptr;
        g_saw_quiet |= std::strstr(line, "QUIET") != nullptr;
    }
    g_saw_partial |= std::strstr(line, "OUT=1:64/4096") != nullptr;
#else
    (void)fmt;
#endif
}
}

namespace HAL::INTC {
static isr_handler_t s_handlers[128]{};
static bool s_unmasked[128]{};
void register_handler(REGS::INTC::e_INT_ID id, isr_handler_t fn) noexcept {
    s_handlers[static_cast<size_t>(id)] = fn;
}
void unregister_handler(REGS::INTC::e_INT_ID id) noexcept {
    s_handlers[static_cast<size_t>(id)] = nullptr;
}
void mask_interrupt(REGS::INTC::e_INT_ID id) noexcept {
    s_unmasked[static_cast<size_t>(id)] = false;
}
void unmask_interrupt(REGS::INTC::e_INT_ID id) noexcept {
    s_unmasked[static_cast<size_t>(id)] = true;
}
void priority_set(REGS::INTC::e_INT_ID, uint32_t, uint32_t) noexcept {}
static uint8_t s_irq_disabled = 0;
uint8_t sys_disable() noexcept {
    const auto previous = s_irq_disabled;
    s_irq_disabled = 1;
    return previous;
}
void sys_enable(uint8_t previous) noexcept { s_irq_disabled = previous; }
}  // namespace HAL::INTC

namespace HAL::USB {
uint32_t NowMs() noexcept { return g_fake_ms; }
void DelayMs(uint32_t ms) noexcept { g_fake_ms += ms; }
bool UsbSubsystem::EnsureInitialized() noexcept { return true; }
bool UsbSubsystem::EnablePortPhy(PortId, Role) noexcept { return true; }
void UsbSubsystem::DisablePortPhy(PortId) noexcept {}
bool UsbSubsystem::ResetWrapper(PortId) noexcept { return true; }
void UsbSubsystem::ConfigureRole(PortId port, Role role) noexcept {
    auto& w = Wrapper(port);
    w.MODE.b.IDDIG_MUX = 1;
    w.MODE.b.IDDIG = (role == Role::kHost) ? 0u : 1u;
}
REGS::USB::AM335x_USB_WRAP_Type& UsbSubsystem::Wrapper(PortId port) noexcept {
    return g_fake_wrap[static_cast<size_t>(port)];
}
REGS::USB::AM335x_MUSB_HOST_Type& UsbSubsystem::HostCore(PortId port) noexcept {
    return *reinterpret_cast<REGS::USB::AM335x_MUSB_HOST_Type*>(
        &g_fake_dev[static_cast<size_t>(port)]);
}
REGS::USB::AM335x_MUSB_DEV_Type& UsbSubsystem::DevCore(PortId port) noexcept {
    return g_fake_dev[static_cast<size_t>(port)];
}
REGS::USB::AM335x_USB2PHY_Type& UsbSubsystem::Phy(PortId) noexcept {
    static REGS::USB::AM335x_USB2PHY_Type dummy{};
    return dummy;
}
REGS::INTC::e_INT_ID UsbSubsystem::IrqId(PortId port) noexcept {
    return port == PortId::kUsb0 ? REGS::INTC::USB0 : REGS::INTC::USB1;
}
}  // namespace HAL::USB


// Register mock: no physical USB bus, FIFO returns a repeated word, and wrapper
// W1C is represented by an explicit clear after dispatch.
namespace {

using namespace HAL::USB;

uint32_t g_completions = 0;
uint32_t g_bus_resets = 0;
uint32_t g_length = 0;
uint8_t g_result = 0;
bool g_from_isr = false;

#if defined(AM335X_MSC_TRACE) && AM335X_MSC_TRACE
constexpr uint8_t kEp = 1;
#else
constexpr uint8_t kEp = 3;
#endif
auto& g_ep = g_fake_dev[0].EP[kEp - 1u];

void Dispatch(uint32_t ep_status = 0, uint32_t bus_status = 0) {
    g_fake_wrap[0].IRQSTAT0.reg = ep_status;
    g_fake_wrap[0].IRQSTAT1.reg = bus_status;
    UsbIrq::Dispatch(PortId::kUsb0);
    g_fake_wrap[0].IRQSTAT0.reg = 0;
    g_fake_wrap[0].IRQSTAT1.reg = 0;
}

void Packet(uint16_t count, uint32_t pattern, bool dispatch = true) {
    assert(!(g_ep.RXCSR.reg & DevRxCsr::kPacketReady));
    g_fake_dev[0].FIFO[kEp].reg = pattern;
    const_cast<REGS::USB::MUSB_RXCOUNT_reg_t&>(g_ep.RXCOUNT).b.COUNT = count;
    g_ep.RXCSR.reg = DevRxCsr::kPacketReady;
    if (dispatch) {
        Dispatch(WrapperIrq0::RxEp(kEp));
    }
}

void Open(uint16_t mps, uint8_t address = kEp) {
    tusb_desc_endpoint_t desc{};
    desc.bLength = sizeof(desc);
    desc.bDescriptorType = TUSB_DESC_ENDPOINT;
    desc.bEndpointAddress = address;
    desc.bmAttributes.xfer = TUSB_XFER_BULK;
    desc.wMaxPacketSize = mps;
    assert(dcd_edpt_open(0, &desc));
}

void Arm(uint8_t* data, uint16_t length) {
    assert(dcd_edpt_xfer(0, kEp, data, length, false));
}

TinyUsbDevice::EpDebug Debug() {
    return TinyUsbDevice::GetEpDebug(PortId::kUsb0, kEp);
}

void Verify(uint8_t* data, size_t count, uint32_t pattern) {
    for (size_t i = 0; i < count; ++i) {
        assert(data[i] == reinterpret_cast<const uint8_t*>(&pattern)[i % sizeof(pattern)]);
    }
}

void ExerciseBulk(uint16_t mps, uint16_t chunk, uint32_t bytes) {
    assert(bytes % chunk == 0 && chunk % mps == 0);
    uint8_t data[4096]{};
    assert(chunk <= sizeof(data));
    for (uint32_t offset = 0; offset < bytes; offset += chunk) {
        const auto before = g_completions;
        // Every second chunk starts with a packet that arrived before arm.
        const bool staged = (offset / chunk) % 2u != 0u;
        if (staged) {
            Packet(mps, 0xA5B60000u ^ offset);
        }
        Arm(data, chunk);
        assert(!(g_ep.RXCSR.reg & DevRxCsr::kPacketReady));
        for (uint32_t pos = staged ? mps : 0u; pos < chunk; pos += mps) {
            const uint32_t pattern = 0xA5B60000u ^ (offset + pos);
            Packet(mps, pattern);
            Verify(data + pos, mps, pattern);
            assert(Debug().out_xferred == pos + mps);
            if (pos + mps < chunk) {
                assert(g_completions == before);
                assert(!(g_ep.RXCSR.reg & DevRxCsr::kPacketReady));
            }
        }
        for (uint32_t pos = 0; pos < chunk; pos += mps) {
            Verify(data + pos, mps, 0xA5B60000u ^ (offset + pos));
        }
        assert(g_completions == before + 1);
        assert(g_result == XFER_RESULT_SUCCESS && g_length == chunk && g_from_isr);
        assert(!Debug().out_active && Debug().rx_packets == Debug().rx_acked);
        assert(!(g_ep.RXCSR.reg & DevRxCsr::kPacketReady));
        // Even a duplicate wrapper IRQ cannot deliver this packet again.
        Dispatch(WrapperIrq0::RxEp(kEp));
        assert(g_completions == before + 1);
    }
}

}  // namespace

extern "C" void dcd_event_handler(dcd_event_t const* event, bool in_isr) {
    if (event->event_id == DCD_EVENT_XFER_COMPLETE) {
        if (!in_isr) {
            assert(HAL::INTC::s_irq_disabled == 0);
        }
        assert(event->xfer_complete.ep_addr == kEp || event->xfer_complete.ep_addr == (0x80u | kEp));
        ++g_completions;
        g_length = event->xfer_complete.len;
        g_result = event->xfer_complete.result;
        g_from_isr = in_isr;
    } else if (event->event_id == DCD_EVENT_BUS_RESET) {
        ++g_bus_resets;
    }
}

int main() {
    const tusb_rhport_init_t init = {TUSB_ROLE_DEVICE, TUSB_SPEED_FULL};
    assert(dcd_init(0, &init));
    Dispatch(0, WrapperIrq1::kResetBabble);
    Open(64);

    // One packet received before the class has queued a buffer.
    uint8_t data[4096]{};
    Packet(31, 0x44444444u);
    assert(Debug().rx_deferred_holds == 1 && g_completions == 0);
    Arm(data, 31);
    assert(g_completions == 1 && !g_from_isr && g_length == 31);
    assert(Debug().rx_packets == Debug().rx_acked && Debug().rx_task_drains == 1);
    assert(!(g_ep.RXCSR.reg & DevRxCsr::kPacketReady));
    Verify(data, 31, 0x44444444u);

    // BOT read direction: CBW OUT is acknowledged before DATA IN and CSW.
    // The register mock does not model the host ACK; explicitly simulate it.
    Open(64, 0x80u | kEp);
    for (uint16_t length : {uint16_t(4096), uint16_t(512), uint16_t(8)}) {
        Arm(data, 31);
        Packet(31, 0x11111111u);
        assert(!(g_ep.RXCSR.reg & DevRxCsr::kPacketReady));
        for (uint16_t n : {length, uint16_t(13)}) {
            const auto before = g_completions;
            assert(dcd_edpt_xfer(0, 0x80u | kEp, data, n, false));
            for (uint16_t pos = 0; pos < n; pos += 64u) {
                assert(g_ep.TXCSR.reg & DevTxCsr::kTxReady);
                assert(!(g_ep.RXCSR.reg & DevRxCsr::kPacketReady));
                g_ep.TXCSR.reg = DevTxCsr::kModeTx;
                Dispatch(WrapperIrq0::TxEp(kEp));
            }
            assert(g_completions == before + 1 && g_length == n);
            assert(!Debug().in_active);
        }
    }
    // An abandoned CSW must not complete following clear-halt.
    assert(dcd_edpt_xfer(0, 0x80u | kEp, data, 13, false));
    dcd_edpt_clear_stall(0, 0x80u | kEp);
    assert(!Debug().in_active && (g_ep.TXCSR.reg & DevTxCsr::kFlushFifo));

    // Two different chunk sizes, then 8 MiB sustained traffic in FS.
    ExerciseBulk(64, 512, 65536);
    ExerciseBulk(64, 4096, 8u * 1024u * 1024u);

    // Short packet and zero length packet are both terminal transfers.
    Arm(data, 64);
    Packet(17, 0xAA55BB66u);
    assert(g_result == XFER_RESULT_SUCCESS && g_length == 17);
    Verify(data, 17, 0xAA55BB66u);
    Arm(nullptr, 0);
    Packet(0, 0);
    assert(g_result == XFER_RESULT_SUCCESS && g_length == 0);
    assert(Debug().rx_packets == Debug().rx_acked && Debug().rx_overflows == 0);

    // Packet larger than the remaining transfer must not be accepted as success.
    memset(data, 0xAA, sizeof(data));
    Arm(data, 8);
    Packet(64, 0);
    assert(g_result == XFER_RESULT_FAILED && g_length == 0);
    assert(Debug().rx_overflows == 1 && !Debug().out_active);
    for (auto byte : data) {
        assert(byte == 0xAA);
    }
    dcd_edpt_clear_stall(0, kEp);
    Arm(data, 64);
    Packet(64, 0xFEEDBEEFu);
    assert(g_result == XFER_RESULT_SUCCESS);
    Verify(data, 64, 0xFEEDBEEFu);

    // Reset while an unread RX packet is staged, including old IRQ bits.
    Packet(31, 0x12121212u);
    assert(g_ep.RXCSR.reg & DevRxCsr::kPacketReady);
    const auto before = g_completions;
    g_fake_dev[0].POWER.b.HSMODE = 1;
    Dispatch(WrapperIrq0::RxEp(kEp), WrapperIrq1::kResetBabble);
    assert(g_bus_resets == 2 && g_completions == before);
    assert(!Debug().out_active && Debug().rx_acked == 0);
    Open(512);
    ExerciseBulk(512, 4096, 65536);
    assert(Debug().rx_packets == Debug().rx_acked && Debug().rx_overflows == 0);

#if defined(AM335X_MSC_TRACE) && AM335X_MSC_TRACE
    // The flight recorder must preserve a partial transfer across software reset.
    // Switch back to full-speed for a 64-byte packet.
    Dispatch(0, WrapperIrq1::kResetBabble);
    Open(64);
    am335x_msc_trace(MSC_TRACE_CBW, kEp, 0x2A, 0x12345678, 65536, 256);
    Arm(data, 4096);
    Packet(64, 0xABCD1234);
    am335x_msc_trace_monitor();
    g_fake_ms += 3000;
    am335x_msc_trace_monitor();
    assert(g_snapshots == 1 && g_saw_quiet && g_saw_partial);
    g_saw_partial = false;
    Dispatch(0, WrapperIrq1::kResetBabble);
    assert(!Debug().out_active);
    am335x_msc_trace_monitor();
    assert(g_snapshots == 2 && g_saw_reset && g_saw_partial);
    am335x_msc_trace_monitor();
    assert(g_snapshots == 2);
    puts("MSC EP1 flight recorder: stall and pre-cleanup reset snapshot PASS");
#endif
    puts("DCD RX: FS 8 MiB + 64 KiB / HS 64 KiB, BOT READ/CSW, unread/defer, short/ZLP, overflow, reset: PASS");
    return 0;
}
