#ifndef AM335X_HAL_USB_IRQ_HPP_
#define AM335X_HAL_USB_IRQ_HPP_

#include <cstdint>

#include "hal/INTC.hpp"
#include "hal/USB/UsbTypes.hpp"

namespace HAL::USB {

// RAII IRQ critical section guard (matches HAL::I2C pattern).
class IrqGuard final {
   public:
    IrqGuard() noexcept : previous_(HAL::INTC::sys_disable()) {
        __asm__ volatile("" ::: "memory");
    }
    ~IrqGuard() noexcept {
        __asm__ volatile("" ::: "memory");
        HAL::INTC::sys_enable(previous_);
    }

    IrqGuard(const IrqGuard&) = delete;
    IrqGuard& operator=(const IrqGuard&) = delete;

   private:
    uint8_t previous_;
};

// AINTC interrupt dispatcher for USB0 (IRQ 18) and USB1 (IRQ 19).
// Uses TRM Rev. Q W1C acknowledgment in wrapper.IRQSTAT0/1 (never touches legacy IRQ_EOI).
class UsbIrq final {
   public:
    static constexpr uint32_t kDefaultPriority = 32;

    UsbIrq() = delete;

    static void RegisterPort(PortId port,
                             IrqCallback callback,
                             void* context,
                             uint32_t priority = kDefaultPriority) noexcept;

    static void UnregisterPort(PortId port) noexcept;

    static void EnablePort(PortId port) noexcept;
    static void DisablePort(PortId port) noexcept;

    [[nodiscard]] static uint32_t IrqCount(PortId port) noexcept;

    // Dispatches wrapper IRQSTAT0/1 for a hardware port (called from AINTC stubs).
    static void Dispatch(PortId port) noexcept;

    // Testable overload taking an explicit wrapper reference.
    static void DispatchWrapper(PortId port, REGS::USB::AM335x_USB_WRAP_Type& wrap) noexcept;
};

void usb0_interrupt_handler(void*) noexcept;
void usb1_interrupt_handler(void*) noexcept;

}  // namespace HAL::USB

#endif  // AM335X_HAL_USB_IRQ_HPP_
