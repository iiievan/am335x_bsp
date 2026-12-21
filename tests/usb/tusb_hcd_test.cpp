#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "hal/USB/Endpoint.hpp"
#include "hal/USB/FifoAllocator.hpp"
#include "hal/USB/UsbIrq.hpp"
#include "hal/USB/UsbSubsystem.hpp"
#include "hal/USB/tusb_hcd_am335x.hpp"
#include "log/log.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "tusb.h"
#include "host/hcd.h"
#include "host/usbh.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

// Mock hardware register blocks in RAM to test real TinyUSB 0.21.0 + tusb_hcd_am335x.cpp
static REGS::USB::AM335x_USBSS_Type g_fake_usbss{};
static REGS::USB::AM335x_USB_WRAP_Type g_fake_wrap[2]{};
static REGS::USB::AM335x_MUSB_HOST_Type g_fake_core[2]{};
static uint32_t g_fake_ms = 0;

extern "C" {
uint32_t tusb_time_millis_api(void) { return g_fake_ms; }
void log_print_format(log_level_t, const char*, const char*, ...) {}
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
    return g_fake_core[static_cast<size_t>(port)];
}
REGS::USB::AM335x_MUSB_DEV_Type& UsbSubsystem::DevCore(PortId port) noexcept {
    return *reinterpret_cast<REGS::USB::AM335x_MUSB_DEV_Type*>(
        &g_fake_core[static_cast<size_t>(port)]);
}
REGS::USB::AM335x_USB2PHY_Type& UsbSubsystem::Phy(PortId) noexcept {
    static REGS::USB::AM335x_USB2PHY_Type dummy{};
    return dummy;
}
REGS::INTC::e_INT_ID UsbSubsystem::IrqId(PortId port) noexcept {
    return port == PortId::kUsb0 ? REGS::INTC::USB0 : REGS::INTC::USB1;
}
}  // namespace HAL::USB

// Provide test-local AM335x_USBSS pointer override? Wait: tusb_hcd_am335x.cpp only reads
// AM335x_USBSS->REVREG inside LOG_I(...) which is compiled out with LOG_COMPILED_LEVEL=0!
int main() {
    using namespace HAL::USB;
    (void)g_fake_usbss;

    const tusb_rhport_init_t init = {TUSB_ROLE_HOST, TUSB_SPEED_FULL};
    assert(tusb_rhport_init(1u, &init));
    assert(HAL::INTC::s_unmasked[static_cast<size_t>(REGS::INTC::USB1)]);

    // Simulate VBUS valid + Low-Speed mouse attached in HOSTMODE (DEVCTL=0x3D)
    auto& wrap1 = g_fake_wrap[1];
    auto& core1 = g_fake_core[1];
    const_cast<REGS::USB::USB_WRAP_STAT_reg_t&>(wrap1.STAT).b.DRVVBUS = 1;
    core1.DEVCTL.reg = 0x3Du;  // SESSION=1, HOSTMODE=1, VBUS=3, LSDEV=1
    assert(hcd_port_connect_status(1u));
    assert(hcd_port_speed_get(1u) == TUSB_SPEED_LOW);

    // Fire CONNECT IRQ via UsbIrq::Dispatch -> tusb_int_handler(1, true)
    wrap1.IRQSTAT1.reg = WrapperIrq1::kConnect;
    UsbIrq::Dispatch(PortId::kUsb1);
    wrap1.IRQSTAT1.reg = 0;  // Simulate hardware W1C
    auto stats = TinyUsbHost::GetStats(PortId::kUsb1);
    assert(stats.irq_count == 1u);
    assert(stats.attach_events == 1u);

    // Run TinyUSB host task through debounce + reset + EP0 SETUP
    tuh_task_ext(0u, false);
    g_fake_ms += 250u;
    tuh_task_ext(0u, false);
    assert(core1.POWER.b.RESET == 1u);  // hcd_port_reset() asserted RESET

    g_fake_ms += 60u;
    tuh_task_ext(0u, false);
    assert(core1.POWER.b.RESET == 0u);  // hcd_port_reset_end() cleared RESET

    // Advance past post-reset recovery -> TinyUSB sends GET_DESCRIPTOR(8) SETUP on EP0
    g_fake_ms += 100u;
    tuh_task_ext(0u, false);
    g_fake_ms += 100u;
    tuh_task_ext(0u, false);
    assert((core1.EP0.CSR0.reg & HostCsr0::kSetupPacket) != 0u);
    assert((core1.EP0.CSR0.reg & HostCsr0::kTxReady) != 0u);

    // Complete SETUP stage via EP0 IRQ -> TinyUSB moves to DATA IN stage (REQPKT)
    core1.EP0.CSR0.reg = 0;
    wrap1.IRQSTAT0.reg = WrapperIrq0::kEp0;
    UsbIrq::Dispatch(PortId::kUsb1);
    wrap1.IRQSTAT0.reg = 0;  // Simulate hardware W1C
    tuh_task_ext(0u, false);
    assert((core1.EP0.CSR0.reg & HostCsr0::kRequestPacket) != 0u);

    // Open & close an Interrupt IN endpoint 0x81 on daddr=1 and check FIFO allocation/release
    tusb_desc_endpoint_t ep_desc{};
    ep_desc.bLength = sizeof(ep_desc);
    ep_desc.bDescriptorType = TUSB_DESC_ENDPOINT;
    ep_desc.bEndpointAddress = 0x81u;
    ep_desc.bmAttributes.xfer = TUSB_XFER_INTERRUPT;
    ep_desc.wMaxPacketSize = 4u;
    ep_desc.bInterval = 10u;

    assert(hcd_edpt_open(1u, 1u, &ep_desc));
    assert(TinyUsbHost::GetStats(PortId::kUsb1).fifo_used_bytes == 72u);  // 64B EP0 + 8B EP1
    assert(hcd_edpt_close(1u, 1u, 0x81u));
    assert(TinyUsbHost::GetStats(PortId::kUsb1).fifo_used_bytes == 64u);

    // Clean deinit
    assert(tuh_deinit(1u));
    assert(!HAL::INTC::s_unmasked[static_cast<size_t>(REGS::INTC::USB1)]);

    std::printf(
        "[PASS] TinyUSB 0.21.0 + AM335x HCD test (IRQ -> Reset -> EP0 -> Pipe -> Deinit)\n");
    return 0;
}
