#include <cassert>
#include <cstdarg>
#include "hal/USB/UsbClockCheck.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>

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
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

static REGS::USB::AM335x_USB_WRAP_Type g_fake_wrap[2]{};
static REGS::USB::AM335x_MUSB_DEV_Type g_fake_dev[2]{};
static uint32_t g_fake_ms = 0;

extern "C" {
uint32_t tusb_time_millis_api(void) { return g_fake_ms; }
static unsigned clock_logs = 0;
static char last_clock[256];
void log_print_format(log_level_t, const char* tag, const char* fmt, ...) {
    if (std::strcmp(tag, "usb_clk") != 0) return;
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(last_clock, sizeof(last_clock), fmt, args);
    va_end(args);
    ++clock_logs;
    std::puts(last_clock);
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
uint8_t sys_disable() noexcept { return 0; }
void sys_enable(uint8_t) noexcept {}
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

int main() {
    using namespace HAL::USB;

#ifdef AM335X_USB_CLOCK_TEST
    using namespace REGS::PRCM;
    using namespace REGS::CONTROL_MODULE;
    static AM335x_CM_WKUP_Type w{};
    static AM335x_CTRL_MODULE_Type ctrl{};
    AM335x_CM_WKUP = &w;
    AM335x_CONTROL_MODULE = &ctrl;
    const_cast<control_status_reg_t&>(ctrl.control_status).b.sysboot1 = 1;
    const_cast<IDLEST_DPLL_CORE_reg_t&>(w.IDLEST_DPLL_CORE).reg = 1;
    const_cast<IDLEST_DPLL_PER_reg_t&>(w.IDLEST_DPLL_PER).reg = 1;
    w.CLKDCOLDO_DPLL_PER.reg = 0x300;
    w.DIV_M4_DPLL_CORE.reg = 0x200 | 16;
    w.DIV_M5_DPLL_CORE.reg = 8;
    w.DIV_M6_DPLL_CORE.reg = 4;
    w.CLKSEL_DPLL_CORE.reg = (500u << 8) | 23;
    w.CLKSEL_DPLL_PERIPH.reg = 0x0003C017;
    auto old = ClockCheck::Evaluate(ClockCheck::Read());
    assert(!old.core_ok && !old.per_ok && old.l3s == 31250 && old.phy == 960000);
    ClockCheck::OnSpeed(PortId::kUsb0, Speed::kFull);
    assert(clock_logs == 4 && std::strstr(last_clock, "SD_DIV=4"));
    w.DIV_M4_DPLL_CORE.reg = 0x200 | 10;
    w.CLKSEL_DPLL_CORE.reg = 0x0003E817;
    w.CLKSEL_DPLL_PERIPH.reg = 0x0403C017;
    auto good = ClockCheck::Read();
    assert(ClockCheck::Evaluate(good).ok());
    auto bad = good;
    bad.m4 = 0;
    assert(!ClockCheck::Evaluate(bad).ok() && ClockCheck::Evaluate(bad).l3s == 0);
    bad = good; bad.m5 = 9;
    assert(!ClockCheck::Evaluate(bad).ok() && ClockCheck::Evaluate(bad).l3s == 100000);
    bad = good; bad.phy_enabled = false;
    assert(!ClockCheck::Evaluate(bad).per_ok);
    bad = good; bad.core_lock = false;
    assert(!ClockCheck::Evaluate(bad).core_ok);
    bad = good; bad.per_m = 950;
    assert(!ClockCheck::Evaluate(bad).per_ok);
    bad = good; bad.per_ssc_enabled = true;
    assert(!ClockCheck::Evaluate(bad).per_ok);
    ClockCheck::OnSpeed(PortId::kUsb1, Speed::kLow);
    assert(std::strstr(last_clock, "USB1 low-speed OK"));
    ClockCheck::OnSpeed(PortId::kUsb0, Speed::kFull);
    assert(std::strstr(last_clock, "USB0 full-speed OK"));
    clock_logs = 0;
#endif
    const tusb_rhport_init_t init = {TUSB_ROLE_DEVICE, TUSB_SPEED_HIGH};
    assert(tusb_rhport_init(0u, &init));
    assert(HAL::INTC::s_unmasked[static_cast<size_t>(REGS::INTC::USB0)]);

    auto& wrap0 = g_fake_wrap[0];
    auto& dev0 = g_fake_dev[0];
#if defined(AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER) && AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER
    assert(dev0.POWER.b.SOFTCONN == 0u);
    assert(tud_connect());
    assert(dev0.POWER.b.SOFTCONN == 1u);
    assert(tud_disconnect());
    assert(dev0.POWER.b.SOFTCONN == 0u);
    assert(tud_connect());
#endif
    assert(dev0.POWER.b.SOFTCONN == 1u);
    assert(dev0.POWER.b.HSENABLE == 1u);

    // 1. Simulate High-Speed BUS_RESET IRQ
    dev0.POWER.b.HSMODE = 1u;
    wrap0.IRQSTAT1.reg = WrapperIrq1::kResetBabble;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT1.reg = 0;
    assert(clock_logs == 0);  // IRQ enqueues the event only.
    tud_task_ext(0u, false);
#ifdef AM335X_USB_CLOCK_TEST
    assert(clock_logs == 1 && std::strstr(last_clock, "USB0 high-speed OK"));
#endif
    auto stats = TinyUsbDevice::GetStats(PortId::kUsb0);
    assert(stats.bus_resets == 1u);
    assert(stats.speed == Speed::kHigh);
    assert(stats.connected);

    // 2. Simulate SET_ADDRESS(7) SETUP packet on EP0
    //    FADDR must stay 0 until Status IN ZLP completes!
    const uint8_t set_addr_setup[8] = {0x00, 0x05, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00};
    uint32_t w0 = 0;
    std::memcpy(&w0, set_addr_setup, 4u);
    dev0.FIFO[0].reg = w0;
    dev0.EP0.CSR0.reg = DevCsr0::kRxReady;
    const_cast<REGS::USB::MUSB_COUNT0_reg_t&>(dev0.EP0.COUNT0).b.COUNT = 8u;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;

    // TinyUSB processes SETUP -> calls dcd_set_address(0, 7)
    // Note: in our mock FIFO[0] is a single 32-bit word, so we invoke dcd_set_address directly
    // to verify deferred FADDR commit cleanly.
    dcd_set_address(0u, 7u);
    assert(dev0.FADDR.b.FUNCADDR == 0u);  // Must NOT be written before Status IN ACK!
    assert((dev0.EP0.CSR0.reg & (DevCsr0::kServicedRxReady | DevCsr0::kDataEnd)) ==
           (DevCsr0::kServicedRxReady | DevCsr0::kDataEnd));

    // Host ACKs Status IN ZLP -> EP0 IRQ fires -> FADDR commits to 7
    dev0.EP0.CSR0.reg = 0;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;
    assert(dev0.FADDR.b.FUNCADDR == 7u);
    assert(TinyUsbDevice::GetStats(PortId::kUsb0).address == 7u);

    // 2b. Verify EP0 DATA OUT (7 bytes, e.g. CDC SET_LINE_CODING) -> STATUS IN handoff
    uint8_t line_coding_rx[7]{};
    assert(dcd_edpt_xfer(0u, 0x00u, line_coding_rx, 7u, false));
    dev0.EP0.CSR0.reg = DevCsr0::kRxReady;
    const_cast<REGS::USB::MUSB_COUNT0_reg_t&>(dev0.EP0.COUNT0).b.COUNT = 7u;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;
    // RXPKTRDY must stay parked until usbd arms STATUS IN ZLP (ServicedRxPktRdy | DataEnd)
    assert(dcd_edpt_xfer(0u, 0x80u, nullptr, 0u, false));
    assert((dev0.EP0.CSR0.reg & (DevCsr0::kServicedRxReady | DevCsr0::kDataEnd)) ==
           (DevCsr0::kServicedRxReady | DevCsr0::kDataEnd));
    dev0.EP0.CSR0.reg = 0;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;

    // 2c. Multi-packet EP0 DATA IN (75-byte CDC Config Descriptor = 64B + 11B):
    //     Chunk 1 (64B) must NOT set DATAEND; Chunk 2 (11B) MUST set TXRDY | DATAEND.
    //     Put wLength=75 (0x004B) in FIFO0 word1? Since mock FIFO[0] is one 32-bit reg,
    //     both 4-byte reads return the same word: choose 0x004B0000 so bytes [6..7] == 0x004B (75)!
    dev0.FIFO[0].reg = 0x004B0080u;  // byte0=0x80 (IN), bytes[2..3]=bytes[6..7]=0x004B (wLength=75)
    dev0.EP0.CSR0.reg = DevCsr0::kRxReady;
    const_cast<REGS::USB::MUSB_COUNT0_reg_t&>(dev0.EP0.COUNT0).b.COUNT = 8u;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;

    uint8_t cfg_chunk[64]{};
    // Chunk 1: 64 bytes of 75 -> TXRDY ONLY (no DATAEND!)
    assert(dcd_edpt_xfer(0u, 0x80u, cfg_chunk, 64u, false));
    assert((dev0.EP0.CSR0.reg & DevCsr0::kTxReady) != 0u);
    assert((dev0.EP0.CSR0.reg & DevCsr0::kDataEnd) == 0u);

    // Chunk 1 TX complete IRQ
    dev0.EP0.CSR0.reg = 0;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;

    // Chunk 2: remaining 11 bytes -> TXRDY | DATAEND!
    assert(dcd_edpt_xfer(0u, 0x80u, cfg_chunk, 11u, false));
    assert((dev0.EP0.CSR0.reg & (DevCsr0::kTxReady | DevCsr0::kDataEnd)) ==
           (DevCsr0::kTxReady | DevCsr0::kDataEnd));

    // Chunk 2 TX complete IRQ + Status OUT ZLP
    dev0.EP0.CSR0.reg = 0;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;
    assert(dcd_edpt_xfer(0u, 0x00u, nullptr, 0u, false));

    // 2d. Back-to-back SETUP arriving after DATA IN (DATAEND) before usbd retires STATUS OUT:
    //     Must be deferred while in kStatusOut and replayed strictly AFTER EP0 OUT(0) completes.
    dev0.FIFO[0].reg = 0x000700A1u;  // wLength=7 (e.g., CDC GET_LINE_CODING)
    dev0.EP0.CSR0.reg = DevCsr0::kRxReady;
    const_cast<REGS::USB::MUSB_COUNT0_reg_t&>(dev0.EP0.COUNT0).b.COUNT = 8u;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;
    const uint32_t setups_before_back_to_back = TinyUsbDevice::GetStats(PortId::kUsb0).setup_packets;

    uint8_t line_coding_tx[7]{};
    assert(dcd_edpt_xfer(0u, 0x80u, line_coding_tx, 7u, false));
    assert((dev0.EP0.CSR0.reg & (DevCsr0::kTxReady | DevCsr0::kDataEnd)) ==
           (DevCsr0::kTxReady | DevCsr0::kDataEnd));

    // DATA IN completes -> DCD enters kStatusOut (not kIdle)
    dev0.EP0.CSR0.reg = 0;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;

    // Next SETUP arrives in FIFO0 BEFORE usbd calls dcd_edpt_xfer(0, 0x00, 0)!
    dev0.FIFO[0].reg = 0x00070021u;  // e.g., CDC SET_LINE_CODING
    dev0.EP0.CSR0.reg = DevCsr0::kRxReady;
    const_cast<REGS::USB::MUSB_COUNT0_reg_t&>(dev0.EP0.COUNT0).b.COUNT = 8u;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;
    // Must stay stashed (not yet emitted ahead of STATUS OUT XFER_COMPLETE)
    assert(TinyUsbDevice::GetStats(PortId::kUsb0).setup_packets == setups_before_back_to_back);

    // usbd retires STATUS OUT -> emits EP0 OUT(0) completion FIRST, then replays deferred SETUP
    assert(dcd_edpt_xfer(0u, 0x00u, nullptr, 0u, false));
    assert(TinyUsbDevice::GetStats(PortId::kUsb0).setup_packets == setups_before_back_to_back + 1u);
    // Complete that replayed SETUP with a clean STATUS IN so EP0 returns to kIdle
    assert(dcd_edpt_xfer(0u, 0x80u, nullptr, 0u, false));
    dev0.EP0.CSR0.reg = 0;
    wrap0.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb0);
    wrap0.IRQSTAT0.reg = 0;

    // 3. Open CDC Bulk IN (0x82, 512B) and Bulk OUT (0x02, 512B) + Notify IN (0x81, 8B)
    tusb_desc_endpoint_t ep_notif{};
    ep_notif.bLength = sizeof(ep_notif);
    ep_notif.bDescriptorType = TUSB_DESC_ENDPOINT;
    ep_notif.bEndpointAddress = 0x81u;
    ep_notif.bmAttributes.xfer = TUSB_XFER_INTERRUPT;
    ep_notif.wMaxPacketSize = 8u;

    tusb_desc_endpoint_t ep_out{};
    ep_out.bLength = sizeof(ep_out);
    ep_out.bDescriptorType = TUSB_DESC_ENDPOINT;
    ep_out.bEndpointAddress = 0x02u;
    ep_out.bmAttributes.xfer = TUSB_XFER_BULK;
    ep_out.wMaxPacketSize = 512u;

    tusb_desc_endpoint_t ep_in{};
    ep_in.bLength = sizeof(ep_in);
    ep_in.bDescriptorType = TUSB_DESC_ENDPOINT;
    ep_in.bEndpointAddress = 0x82u;
    ep_in.bmAttributes.xfer = TUSB_XFER_BULK;
    ep_in.wMaxPacketSize = 512u;

    assert(dcd_edpt_open(0u, &ep_notif));
    assert(dcd_edpt_open(0u, &ep_out));
    assert(dcd_edpt_open(0u, &ep_in));
    // 64B EP0 + 8B EP1 IN + 512B EP2 OUT + 512B EP2 IN = 1096 bytes
    assert(TinyUsbDevice::GetStats(PortId::kUsb0).fifo_used_bytes == 1096u);

    // 4. Close all endpoints -> FIFO back to 64B (EP0 only)
    dcd_edpt_close_all(0u);
    assert(TinyUsbDevice::GetStats(PortId::kUsb0).fifo_used_bytes == 64u);

    // 5. Clean deinit
    assert(tusb_deinit(0u));
    assert(dev0.POWER.b.SOFTCONN == 0u);
    assert(!HAL::INTC::s_unmasked[static_cast<size_t>(REGS::INTC::USB0)]);

    std::printf(
        "[PASS] TinyUSB 0.21.0 + AM335x DCD test (Reset -> Deferred SET_ADDR -> CDC EPs -> Deinit)\n");
    return 0;
}
