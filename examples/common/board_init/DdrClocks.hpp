#ifndef AM335X_EXAMPLES_DDR_CLOCKS_HPP_
#define AM335X_EXAMPLES_DDR_CLOCKS_HPP_

#include "regs/REGS.hpp"

namespace EXAMPLES {

namespace detail {
inline void mpu_pll_init() {
    using namespace REGS::PRCM;
    auto& wkup = *AM335x_CM_WKUP;

    // Switch dpll mpu to bypass mode and  wait for bypass status
    wkup.CLKMODE_DPLL_MPU.reg = DPLL_MNBYPASS;
    while (wkup.IDLEST_DPLL_MPU.b.ST_MN_BYPASS == 0) {}

    // configure divider and multipler
    // DPLL_MULT = 1000, DPLL_DIV = 23 (actual division factor is N+1)
    // 24MHz*1000/24 = 1GHz
    wkup.CLKSEL_DPLL_MPU.reg = (1000 << 8) | (23);

    wkup.DIV_M2_DPLL_MPU.b.DPLL_CLKOUT_DIV = 1u;

    // Lock dpll mpu and  wait locking status
    wkup.CLKMODE_DPLL_MPU.reg = DPLL_LOCKMODE;
    while (wkup.IDLEST_DPLL_MPU.b.DPLL == 0) {}
}

// Core PLL Configuration based on AM335x TRM 8.1.6.7.1
// All values based on AM335x TRM Table 8-22 Core PLL Typical Frequencies OPP100
// clock source is 24MHz crystal on OSC0-IN (BBB schematic page 3)
inline void core_pll_init() {
    using namespace REGS::PRCM;
    auto& wkup = *AM335x_CM_WKUP;

    // Switch dpll core to bypass mode and wait to baypass status
    wkup.CLKMODE_DPLL_CORE.b.DPLL_EN = DPLL_MNBYPASS;
    while (wkup.IDLEST_DPLL_CORE.b.ST_MN_BYPASS == 0) {}

    // AM335x TRM Table 8-22 (Core PLL OPP100, 24 MHz OSC0):
    // CLKDCOLDO = 2 * M / (N + 1) * 24 MHz = 2 * 1000 / 24 * 24 MHz = 2000 MHz
    // M4 = 10 (decimal!) -> CORE_CLKOUTM4 = 200 MHz -> L3F = 200 MHz, L3S = 100 MHz (USBSS OCP!)
    // M5 = 8             -> CORE_CLKOUTM5 = 250 MHz
    // M6 = 4             -> CORE_CLKOUTM6 = 500 MHz
    wkup.CLKSEL_DPLL_CORE.reg = (1000u << 8) | 23u;

    wkup.DIV_M4_DPLL_CORE.b.HSDIVIDER_CLKOUT1_DIV = 10u;
    wkup.DIV_M5_DPLL_CORE.b.HSDIVIDER_CLKOUT2_DIV = 8u;
    wkup.DIV_M6_DPLL_CORE.b.HSDIVIDER_CLKOUT3_DIV = 4u;

    // Lock dpll core and wait locking status
    wkup.CLKMODE_DPLL_CORE.b.DPLL_EN = DPLL_LOCKMODE;
    while (wkup.IDLEST_DPLL_CORE.b.ST_DPLL_CLK == 0) {}
}

// PER PLL Configuration based on AM335x TRM 8.1.6.8.1
// All values based on AM335x TRM Table 8-24 PER PLL Typical Frequencies OPP100
// clock source is 24MHz crystal on OSC0-IN (BBB schematic page 3)
inline void per_pll_init() {
    using namespace REGS::PRCM;
    auto& wkup = *AM335x_CM_WKUP;

    // Switch dpll per to bypas mode and wait bypass status
    wkup.CLKMODE_DPLL_PER.b.DPLL_EN = PER_MNBYPASS;
    while (wkup.IDLEST_DPLL_PER.b.ST_MN_BYPASS == 0) {}

    // AM335x TRM 8.1.6.8.1 (Table 8-24): DPLL_SD_DIV = ceil(960 / 250) = 4
    wkup.CLKSEL_DPLL_PERIPH.reg = (4u << 24) | (960u << 8) | 23u;
    wkup.DIV_M2_DPLL_PER.b.DPLL_CLKOUT_DIV = 5u;

    // Lock dpll per and wait locking status
    wkup.CLKMODE_DPLL_PER.b.DPLL_EN = PER_LOCKMODE;
    while (wkup.IDLEST_DPLL_PER.b.ST_DPLL_CLK == 0) {}
}

inline void interface_clocks_init() {
    using namespace REGS::PRCM;
    auto& per = *AM335x_CM_PER;
    auto& wkup = *AM335x_CM_WKUP;

    wkup.CONTROL_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
    per.L4LS_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
    per.L3_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
    wkup.CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
    per.L4LS_CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
    per.L3S_CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
}

}  // namespace detail

inline void InitDdrPeripheralClocks() {
    detail::core_pll_init();
    detail::per_pll_init();
    detail::interface_clocks_init();
}

inline void InitMpuPll() {
    detail::mpu_pll_init();
}

inline void InitDdrApplicationClocks() {
    InitMpuPll();
    InitDdrPeripheralClocks();
}

}  // namespace EXAMPLES

#endif  // AM335X_EXAMPLES_DDR_CLOCKS_HPP_
