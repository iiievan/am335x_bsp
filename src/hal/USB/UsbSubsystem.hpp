#ifndef AM335X_HAL_USB_SUBSYSTEM_HPP_
#define AM335X_HAL_USB_SUBSYSTEM_HPP_

#include "hal/USB/UsbTypes.hpp"

namespace HAL::USB {

// Shared idempotent AM335x USBSS, PER DPLL, PHY and wrapper manager for USB0 and USB1.
class UsbSubsystem final {
   public:
    UsbSubsystem() = delete;

    // Enables PER DPLL 960 MHz PHY clock, shared CM_PER.USB0_CLKCTRL and USBSS.SYSCONFIG.
    // Safe to call repeatedly when bringing up both USB0 and USB1.
    [[nodiscard]] static bool EnsureInitialized() noexcept;

    // Enables port OCP/UTMI clocks, configures DRVVBUS pinmux (in Host role),
    // and powers up usb_ctrl0/1 with the mandatory 0x3C000000 write key.
    [[nodiscard]] static bool EnablePortPhy(PortId port, Role role) noexcept;

    // Powers down the port's USB PHY in Control Module (preserves the other port).
    static void DisablePortPhy(PortId port) noexcept;

    // Issues an isolated wrapper soft reset (SOFT_RESET | SOFT_RESET_ISOLATION) and waits.
    [[nodiscard]] static bool ResetWrapper(PortId port) noexcept;

    // Configures wrapper MODE (forced A-role for Host or B-role for Device) and UTMI flags.
    static void ConfigureRole(PortId port, Role role) noexcept;

    [[nodiscard]] static REGS::USB::AM335x_USB_WRAP_Type& Wrapper(PortId port) noexcept;
    [[nodiscard]] static REGS::USB::AM335x_MUSB_HOST_Type& HostCore(PortId port) noexcept;
    [[nodiscard]] static REGS::USB::AM335x_MUSB_DEV_Type& DevCore(PortId port) noexcept;
    [[nodiscard]] static REGS::USB::AM335x_USB2PHY_Type& Phy(PortId port) noexcept;
    [[nodiscard]] static REGS::INTC::e_INT_ID IrqId(PortId port) noexcept;
};

}  // namespace HAL::USB

#endif  // AM335X_HAL_USB_SUBSYSTEM_HPP_
