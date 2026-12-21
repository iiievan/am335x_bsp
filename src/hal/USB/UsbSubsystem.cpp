#include "hal/USB/UsbSubsystem.hpp"

#include "hal/sysTimer.hpp"
#include "log/log.h"

namespace HAL::USB {
namespace {

using namespace REGS::CONTROL_MODULE;
using namespace REGS::PRCM;
using namespace REGS::USB;

constexpr char kTag[] = "usb_hal";
bool s_subsystem_ready = false;

}  // namespace

uint32_t NowMs() noexcept {
    return static_cast<uint32_t>(HAL::TIMERS::sys_time.get_ms());
}

void DelayMs(uint32_t duration_ms) noexcept {
    const uint32_t start = NowMs();
    while (NowMs() - start < duration_ms) {
#if defined(__arm__)
        __asm__ volatile("nop");
#endif
    }
}

REGS::USB::AM335x_USB_WRAP_Type& UsbSubsystem::Wrapper(PortId port) noexcept {
    return port == PortId::kUsb0 ? *AM335x_USB0_CTRL : *AM335x_USB1_CTRL;
}

REGS::USB::AM335x_MUSB_HOST_Type& UsbSubsystem::HostCore(PortId port) noexcept {
    return port == PortId::kUsb0 ? *AM335x_USB0_CORE : *AM335x_USB1_CORE;
}

REGS::USB::AM335x_MUSB_DEV_Type& UsbSubsystem::DevCore(PortId port) noexcept {
    return port == PortId::kUsb0 ? *AM335x_USB0_DEV : *AM335x_USB1_DEV;
}

REGS::USB::AM335x_USB2PHY_Type& UsbSubsystem::Phy(PortId port) noexcept {
    return port == PortId::kUsb0 ? *AM335x_USB0_PHY : *AM335x_USB1_PHY;
}

REGS::INTC::e_INT_ID UsbSubsystem::IrqId(PortId port) noexcept {
    return port == PortId::kUsb0 ? REGS::INTC::USB0 : REGS::INTC::USB1;
}

bool UsbSubsystem::EnsureInitialized() noexcept {
    auto& wkup = *AM335x_CM_WKUP;
    auto& clock = AM335x_CM_PER->USB0_CLKCTRL;  // Shared USBSS clock for both USB0 and USB1.

    if (s_subsystem_ready && wkup.IDLEST_DPLL_PER.b.ST_DPLL_CLK &&
        wkup.CLKDCOLDO_DPLL_PER.b.ST_DPLL_CLKDCOLDO && clock.b.IDLEST == IDLEST_FUNC) {
        return true;
    }

    // Bootloader / Ozone script lock PER DPLL at 960 MHz. Ensure CLKDCOLDO stays un-gated.
    CLKDCOLDO_DPLL_PER_reg_t phy_clock{};
    phy_clock.reg = wkup.CLKDCOLDO_DPLL_PER.reg;
    phy_clock.b.DPLL_CLKDCOLDO_PWDN = 0;
    phy_clock.b.DPLL_CLKDCOLDO_GATE_CTRL = 1;
    wkup.CLKDCOLDO_DPLL_PER.reg = phy_clock.reg;

    if (!WaitFor(PortTimings::kClockEnableTimeoutMs, [&wkup] {
            return wkup.IDLEST_DPLL_PER.b.ST_DPLL_CLK &&
                   wkup.CLKDCOLDO_DPLL_PER.b.ST_DPLL_CLKDCOLDO;
        })) {
        LOG_E(kTag,
              "USB PHY clock timeout (DPLL=%08lX CLKDCOLDO=%08lX)",
              static_cast<unsigned long>(wkup.IDLEST_DPLL_PER.reg),
              static_cast<unsigned long>(wkup.CLKDCOLDO_DPLL_PER.reg));
        return false;
    }

    clock.b.MODULEMODE = MODULEMODE_ENABLE;
    if (!WaitFor(PortTimings::kClockEnableTimeoutMs,
                 [&clock] { return clock.b.IDLEST == IDLEST_FUNC; })) {
        LOG_E(kTag, "USBSS clock timeout (CLKCTRL=%08lX)", static_cast<unsigned long>(clock.reg));
        return false;
    }

    USBSS_SYSCONFIG_reg_t sysconfig{};
    sysconfig.reg = AM335x_USBSS->SYSCONFIG.reg;
    sysconfig.b.SOFT_RESET = 0;
    sysconfig.b.IDLEMODE = 1;      // No-idle.
    sysconfig.b.STANDBY_MODE = 1;  // No-standby.
    AM335x_USBSS->SYSCONFIG.reg = sysconfig.reg;
    DataSyncBarrier();

    s_subsystem_ready = true;
    return true;
}

bool UsbSubsystem::EnablePortPhy(PortId port, Role role) noexcept {
    if (!EnsureInitialized()) {
        return false;
    }

    USBSS_SYSCONFIG_reg_t sysconfig{};
    sysconfig.reg = AM335x_USBSS->SYSCONFIG.reg;
    sysconfig.b.SOFT_RESET = 0;
    if (port == PortId::kUsb0) {
        sysconfig.b.PHY0_UTMI_EN_N = 0;
        sysconfig.b.USB0_OCP_EN_N = 0;
    } else {
        sysconfig.b.PHY1_UTMI_EN_N = 0;
        sysconfig.b.USB1_OCP_EN_N = 0;
    }
    AM335x_USBSS->SYSCONFIG.reg = sysconfig.reg;

    auto& control = *AM335x_CONTROL_MODULE;
    if (role == Role::kHost) {
        conf_module_pin_reg_t pad{};
        pad.b.mode = PINMODE_0;  // USBx_DRVVBUS drives the board's 5 V VBUS switch.
        pad.b.puden = PULL_DISABLED;
        if (port == PortId::kUsb0) {
            control.conf_usb0_drvvbus.reg = pad.reg;
        } else {
            control.conf_usb1_drvvbus.reg = pad.reg;
        }
    }

    if (port == PortId::kUsb0) {
        usb_ctrl0_reg_t phy{};
        phy.reg = (control.usb_ctrl0.reg & ControlModuleUsbPhy::kPreserveMask) |
                  ControlModuleUsbPhy::kWriteKey;
        phy.b.cm_pwrdn = 0;
        phy.b.otg_pwrdn = 0;
        // Disable & bypass Charger Detection state machine so it cannot disturb DP/DM.
        phy.b.chgdet_dis = 1;
        phy.b.chgdet_rstrt = 0;
        phy.b.srcondm = 0;
        phy.b.sinkondp = 0;
        phy.b.chgisink_en = 0;
        phy.b.chgvsrc_en = 0;
        phy.b.dmpulldn = 0;
        phy.b.dppullup = 0;
        phy.b.cdet_extctl = 1;
        phy.b.gpiomode = 0;
        phy.b.otgvdet_en = 1;
        phy.b.otgsessenden = 1;
        control.usb_ctrl0.reg = phy.reg;
    } else {
        usb_ctrl1_reg_t phy{};
        phy.reg = (control.usb_ctrl1.reg & ControlModuleUsbPhy::kPreserveMask) |
                  ControlModuleUsbPhy::kWriteKey;
        phy.b.cm_pwrdn = 0;
        phy.b.otg_pwrdn = 0;
        phy.b.chgdet_dis = 1;
        phy.b.chgdet_rstrt = 0;
        phy.b.srcondm = 0;
        phy.b.sinkondp = 0;
        phy.b.chgisink_en = 0;
        phy.b.chgvsrc_en = 0;
        phy.b.dmpulldn = 0;
        phy.b.dppullup = 0;
        phy.b.cdet_extctl = 1;
        phy.b.gpiomode = 0;
        phy.b.otgvdet_en = 1;
        phy.b.otgsessenden = 1;
        control.usb_ctrl1.reg = phy.reg;
    }

    DataSyncBarrier();
    DelayMs(PortTimings::kPhyStabilizeDelayMs);
    return true;
}

void UsbSubsystem::DisablePortPhy(PortId port) noexcept {
    auto& control = *AM335x_CONTROL_MODULE;
    if (port == PortId::kUsb0) {
        usb_ctrl0_reg_t phy{};
        phy.reg = (control.usb_ctrl0.reg & ControlModuleUsbPhy::kPreserveMask) |
                  ControlModuleUsbPhy::kWriteKey;
        phy.b.cm_pwrdn = 1;
        phy.b.otg_pwrdn = 1;
        control.usb_ctrl0.reg = phy.reg;
    } else {
        usb_ctrl1_reg_t phy{};
        phy.reg = (control.usb_ctrl1.reg & ControlModuleUsbPhy::kPreserveMask) |
                  ControlModuleUsbPhy::kWriteKey;
        phy.b.cm_pwrdn = 1;
        phy.b.otg_pwrdn = 1;
        control.usb_ctrl1.reg = phy.reg;
    }
    DataSyncBarrier();
}

bool UsbSubsystem::ResetWrapper(PortId port) noexcept {
    auto& wrap = Wrapper(port);

    USB_WRAP_CTRL_reg_t reset{};
    reset.b.SOFT_RESET_ISOLATION = 1;
    reset.b.SOFT_RESET = 1;
    wrap.CTRL.reg = reset.reg;
    DataSyncBarrier();

    if (!WaitFor(PortTimings::kWrapperResetTimeoutMs, [&wrap] {
            USB_WRAP_CTRL_reg_t ctrl{};
            ctrl.reg = wrap.CTRL.reg;
            return !ctrl.b.SOFT_RESET && !ctrl.b.SOFT_RESET_ISOLATION;
        })) {
        LOG_E(kTag,
              "%s wrapper reset timeout (CTRL=%08lX)",
              PortName(port),
              static_cast<unsigned long>(wrap.CTRL.reg));
        return false;
    }
    return true;
}

void UsbSubsystem::ConfigureRole(PortId port, Role role) noexcept {
    auto& wrap = Wrapper(port);

    USB_WRAP_MODE_reg_t mode{};
    mode.b.IDDIG_MUX = 1;
    mode.b.IDDIG = (role == Role::kHost) ? 0u : 1u;  // 0 = A-role (Host), 1 = B-role (Device).
    wrap.MODE.reg = mode.reg;

    USB_WRAP_UTMI_reg_t utmi{};
    utmi.reg = wrap.UTMI.reg;
    utmi.b.OTGDISABLE = 0;     // Required by AM335x MUSB integration.
    utmi.b.VBUSVLDEXTSEL = 0;  // Sample board VBUS sense input.
    wrap.UTMI.reg = utmi.reg;
    DataSyncBarrier();
}

}  // namespace HAL::USB
