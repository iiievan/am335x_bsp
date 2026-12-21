#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "hal/USB/Endpoint.hpp"
#include "hal/USB/FifoAllocator.hpp"
#include "hal/USB/UsbIrq.hpp"
#include "hal/USB/UsbSubsystem.hpp"

// Host stubs for HAL::INTC and HAL::TIMERS::sys_time so HAL::USB modules can be unit-tested.
namespace HAL::INTC {
static isr_handler_t s_registered[128]{};
static bool s_unmasked[128]{};
static uint32_t s_priority[128]{};

void register_handler(REGS::INTC::e_INT_ID id, isr_handler_t fn) noexcept {
    s_registered[static_cast<size_t>(id)] = fn;
}
void unregister_handler(REGS::INTC::e_INT_ID id) noexcept {
    s_registered[static_cast<size_t>(id)] = nullptr;
}
void mask_interrupt(REGS::INTC::e_INT_ID id) noexcept {
    s_unmasked[static_cast<size_t>(id)] = false;
}
void unmask_interrupt(REGS::INTC::e_INT_ID id) noexcept {
    s_unmasked[static_cast<size_t>(id)] = true;
}
void priority_set(REGS::INTC::e_INT_ID id, uint32_t prio, uint32_t) noexcept {
    s_priority[static_cast<size_t>(id)] = prio;
}
uint8_t sys_disable() noexcept { return 0; }
void sys_enable(uint8_t) noexcept {}
}  // namespace HAL::INTC

namespace HAL::USB {
REGS::INTC::e_INT_ID UsbSubsystem::IrqId(PortId port) noexcept {
    return port == PortId::kUsb0 ? REGS::INTC::USB0 : REGS::INTC::USB1;
}
REGS::USB::AM335x_USB_WRAP_Type& UsbSubsystem::Wrapper(PortId) noexcept {
    static REGS::USB::AM335x_USB_WRAP_Type dummy{};
    return dummy;
}
}  // namespace HAL::USB

using namespace HAL::USB;

static void TestFifoAllocator32KiB() {
    FifoAllocator alloc;
    assert(alloc.used_bytes() == 64u);
    assert(alloc.free_bytes() == 32'768u - 64u);

    // Allocate 4-byte mouse pipe -> rounded up to 8 bytes (block 8, SZ=0)
    const auto a1 = alloc.Allocate(4, false);
    assert(a1.valid());
    assert(a1.start_block == 8u);
    assert(a1.block_count == 1u);
    assert(a1.size_code == 0u);
    assert(a1.byte_offset() == 64u);
    assert(a1.total_bytes() == 8u);

    // Allocate 512-byte double-buffered Bulk pipe -> 1024 bytes (128 blocks, aligned to block 128)
    const auto a2 = alloc.Allocate(512, true);
    assert(a2.valid());
    assert(a2.start_block == 128u);
    assert((a2.byte_offset() % 1024u) == 0u);
    assert(a2.block_count == 128u);
    assert(a2.size_code == 6u);
    assert(a2.EncodeSizeReg().b.SZ == 6u);
    assert(a2.EncodeSizeReg().b.DPB == 1u);
    assert(a2.EncodeAddrReg().b.ADDR == 128u);

    // Allocate well beyond StarterWare's old 4 KiB limit (3 x 8192B = 24 KiB, aligned to 8 KiB)
    const auto b1 = alloc.Allocate(4096, true);
    const auto b2 = alloc.Allocate(4096, true);
    const auto b3 = alloc.Allocate(4096, true);
    assert(b1.valid() && b2.valid() && b3.valid());
    assert((b1.byte_offset() % 8192u) == 0u);
    assert(b3.byte_offset() + b3.total_bytes() <= 32'768u);
    assert(b3.byte_offset() > 4096u);

    // Another 8192B must fail cleanly (overflow protection)
    const auto overflow = alloc.Allocate(4096, true);
    assert(!overflow.valid());

    // Free middle block b2 and reallocate inside the freed hole (first-fit reuse)
    assert(alloc.Free(b2));
    const auto reused = alloc.Allocate(4096, true);
    assert(reused.valid());
    assert(reused.start_block == b2.start_block);

    // Freeing same slice twice must return false
    assert(alloc.Free(a1));
    assert(!alloc.Free(a1));

    alloc.Reset();
    assert(alloc.used_bytes() == 64u);
    assert(alloc.active_allocations() == 0u);
    std::printf("[PASS] FifoAllocator 32 KiB test\n");
}

static void TestUniversalEndpoint() {
    REGS::USB::AM335x_MUSB_HOST_Type fake_core{};
    FifoAllocator alloc;

    // 1. EP0 configuration & target routing (including hub fields)
    Endpoint ep0(fake_core, 0);
    assert(ep0.is_bound() && ep0.is_ep0() && !ep0.has_dma());
    assert(ep0.ConfigureHostEp0(Speed::kLow, 5, 2, 3, true, 10));
    assert(fake_core.EP0.TYPE0.b.SPEED == static_cast<uint8_t>(Speed::kLow));
    assert(fake_core.EP0.NAKLIMIT0.b.LIMIT == 10u);
    assert(fake_core.TARGET0.TXFUNCADDR.b.ADDR == 5u);
    assert(fake_core.TARGET0.TXHUBADDR.b.ADDR == 2u);
    assert(fake_core.TARGET0.TXHUBADDR.b.MULTI_TT == 1u);
    assert(fake_core.TARGET0.TXHUBPORT.b.PORT == 3u);

    // 2. EP1 Interrupt IN pipe configuration & FIFO programming
    Endpoint ep1(fake_core, 1);
    assert(ep1.is_bound() && !ep1.is_ep0() && !ep1.has_dma());
    HostEndpointConfig cfg{};
    cfg.device_address = 5;
    cfg.target_ep = 1;
    cfg.direction = Direction::kIn;
    cfg.type = TransferType::kInterrupt;
    cfg.speed = Speed::kLow;
    cfg.max_packet = 4;
    cfg.interval = 10;
    cfg.hub_address = 2;
    cfg.hub_port = 3;
    assert(ep1.ConfigureHostPipe(alloc, cfg));
    assert(ep1.is_configured());
    assert(fake_core.RXFIFOSZ.b.SZ == 0u);
    assert(fake_core.RXFIFOADD.b.ADDR == 8u);
    assert(fake_core.EP[0].RXMAXP.reg == 4u);
    assert(fake_core.EP[0].RXTYPE.b.TARGET_EP == 1u);
    assert(fake_core.EP[0].RXTYPE.b.PROTOCOL == 3u);
    assert(fake_core.EP[0].RXTYPE.b.SPEED == 3u);
    assert(fake_core.EP[0].RXINTERVAL.reg == 10u);
    assert(fake_core.TARGET[0].RXFUNCADDR.b.ADDR == 5u);
    assert(fake_core.TARGET[0].RXHUBADDR.b.ADDR == 2u);
    assert(fake_core.TARGET[0].RXHUBPORT.b.PORT == 3u);

    // 3. Reset releases FIFO slice back to allocator
    assert(alloc.active_allocations() == 1u);
    ep1.ResetHost(&alloc);
    assert(!ep1.is_configured());
    assert(alloc.active_allocations() == 0u);

    // 4. Alignment-safe FIFO tail handling (7 bytes = 4 + 2 + 1)
    const uint8_t pattern[7] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
    ep0.WriteFifo(pattern, sizeof(pattern));
    assert(fake_core.FIFO[0].reg8 == 0x77u);

    std::printf("[PASS] Universal Endpoint (EP0 + EP1..15) test\n");
}

static void TestUsbIrqDispatcher() {
    struct Capture {
        PortId port = PortId::kUsb0;
        IrqEvents events{};
        unsigned calls = 0;
    } cap{};

    auto cb = [](PortId port, const IrqEvents& ev, void* ctx) noexcept {
        auto* c = static_cast<Capture*>(ctx);
        c->port = port;
        c->events = ev;
        ++c->calls;
    };

    UsbIrq::RegisterPort(PortId::kUsb1, cb, &cap, 32);
    UsbIrq::EnablePort(PortId::kUsb1);
    assert(HAL::INTC::s_unmasked[static_cast<size_t>(REGS::INTC::USB1)]);
    assert(HAL::INTC::s_priority[static_cast<size_t>(REGS::INTC::USB1)] == 32u);

    REGS::USB::AM335x_USB_WRAP_Type fake_wrap{};
    // Spurious (empty) IRQ must not invoke callback or increment counter
    UsbIrq::DispatchWrapper(PortId::kUsb1, fake_wrap);
    assert(cap.calls == 0u);
    assert(UsbIrq::IrqCount(PortId::kUsb1) == 0u);

    // Active EP0 + CONNECT events
    fake_wrap.IRQSTAT0.reg = WrapperIrq0::kEp0 | WrapperIrq0::RxEp(1);
    fake_wrap.IRQSTAT1.reg = WrapperIrq1::kConnect;
    UsbIrq::DispatchWrapper(PortId::kUsb1, fake_wrap);
    assert(cap.calls == 1u);
    assert(cap.port == PortId::kUsb1);
    assert(cap.events.ep_status == (WrapperIrq0::kEp0 | WrapperIrq0::RxEp(1)));
    assert(cap.events.usb_status == WrapperIrq1::kConnect);
    assert(UsbIrq::IrqCount(PortId::kUsb1) == 1u);

    UsbIrq::UnregisterPort(PortId::kUsb1);
    assert(!HAL::INTC::s_unmasked[static_cast<size_t>(REGS::INTC::USB1)]);
    std::printf("[PASS] UsbIrq AINTC dispatcher test\n");
}

int main() {
    TestFifoAllocator32KiB();
    TestUniversalEndpoint();
    TestUsbIrqDispatcher();
    std::printf("ALL STAGE 1 HAL::USB UNIT TESTS PASSED!\n");
    return 0;
}
