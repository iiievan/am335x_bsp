#include "hal/USB/UsbIrq.hpp"

#include "hal/USB/UsbSubsystem.hpp"

namespace HAL::USB {
namespace {

struct PortSlot {
    IrqCallback callback = nullptr;
    void* context = nullptr;
    volatile uint32_t irq_count = 0;
};

PortSlot s_ports[kPortCount]{};

constexpr size_t PortIndex(PortId port) noexcept {
    return static_cast<size_t>(port);
}

HAL::INTC::isr_handler_t PortIsrStub(PortId port) noexcept {
    return port == PortId::kUsb0 ? usb0_interrupt_handler : usb1_interrupt_handler;
}

}  // namespace

void usb0_interrupt_handler(void*) noexcept {
    UsbIrq::Dispatch(PortId::kUsb0);
}

void usb1_interrupt_handler(void*) noexcept {
    UsbIrq::Dispatch(PortId::kUsb1);
}

void UsbIrq::RegisterPort(PortId port,
                          IrqCallback callback,
                          void* context,
                          uint32_t priority) noexcept {
    const auto irq = UsbSubsystem::IrqId(port);
    const IrqGuard guard;
    HAL::INTC::mask_interrupt(irq);

    auto& slot = s_ports[PortIndex(port)];
    slot.callback = callback;
    slot.context = context;
    slot.irq_count = 0;

    HAL::INTC::register_handler(irq, PortIsrStub(port));
    HAL::INTC::priority_set(irq, priority);
}

void UsbIrq::UnregisterPort(PortId port) noexcept {
    const auto irq = UsbSubsystem::IrqId(port);
    const IrqGuard guard;
    HAL::INTC::mask_interrupt(irq);
    HAL::INTC::unregister_handler(irq);

    auto& slot = s_ports[PortIndex(port)];
    slot.callback = nullptr;
    slot.context = nullptr;
}

void UsbIrq::EnablePort(PortId port) noexcept {
    HAL::INTC::unmask_interrupt(UsbSubsystem::IrqId(port));
}

void UsbIrq::DisablePort(PortId port) noexcept {
    HAL::INTC::mask_interrupt(UsbSubsystem::IrqId(port));
}

uint32_t UsbIrq::IrqCount(PortId port) noexcept {
    return s_ports[PortIndex(port)].irq_count;
}

void UsbIrq::Dispatch(PortId port) noexcept {
    DispatchWrapper(port, UsbSubsystem::Wrapper(port));
}

void UsbIrq::DispatchWrapper(PortId port, REGS::USB::AM335x_USB_WRAP_Type& wrap) noexcept {
    const uint32_t stat0 = wrap.IRQSTAT0.reg;
    const uint32_t stat1 = wrap.IRQSTAT1.reg;

    if (stat0 != 0) {
        wrap.IRQSTAT0.reg = stat0;
    }
    if (stat1 != 0) {
        wrap.IRQSTAT1.reg = stat1;
    }
    if (stat0 == 0 && stat1 == 0) {
        return;
    }

    // Read-back + DSB guarantees posted L4 W1C writes de-assert the IRQ line before ISR exit.
    (void)wrap.IRQMSTAT.reg;
    DataSyncBarrier();

    auto& slot = s_ports[PortIndex(port)];
    slot.irq_count = slot.irq_count + 1u;
    if (slot.callback != nullptr) {
        slot.callback(port, IrqEvents{stat0, stat1}, slot.context);
    }
}

}  // namespace HAL::USB
