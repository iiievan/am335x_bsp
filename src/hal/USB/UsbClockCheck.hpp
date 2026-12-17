#ifndef AM335X_HAL_USB_CLOCK_CHECK_HPP_
#define AM335X_HAL_USB_CLOCK_CHECK_HPP_

#include "hal/USB/UsbTypes.hpp"
#include "log/log.h"

namespace HAL::USB::ClockCheck {

// AM335x TRM ch. 8, Core and Peripheral PLLs. Profile used by the BBB BSP.
// SYSBOOT[15:14] selects the nominal oscillator. This is not a frequency counter.
struct Snapshot {
    unsigned osc_khz, m, n, m4, m5, m6, per_m, per_n, sd;
    bool core_lock, per_lock, phy_enabled, m4_enabled;
    bool per_ssc_enabled = false;
};

constexpr unsigned OscKHz(unsigned strap) noexcept {
    constexpr unsigned khz[] = {19200, 24000, 25000, 26000};
    return khz[strap & 3u];
}

inline Snapshot Read() noexcept {
    using namespace REGS::PRCM;
    const auto& w = *AM335x_CM_WKUP;
    CLKSEL_DPLL_CORE_reg_t core{};
    CLKSEL_DPLL_PERIPH_reg_t per{};
    DIV_M4_DPLL_CORE_reg_t out{};
    core.reg = w.CLKSEL_DPLL_CORE.reg;
    per.reg = w.CLKSEL_DPLL_PERIPH.reg;
    out.reg = w.DIV_M4_DPLL_CORE.reg;
    return {OscKHz(REGS::CONTROL_MODULE::AM335x_CONTROL_MODULE->control_status.b.sysboot1),
            core.b.DPLL_MULT, core.b.DPLL_DIV, out.b.HSDIVIDER_CLKOUT1_DIV,
            w.DIV_M5_DPLL_CORE.b.HSDIVIDER_CLKOUT2_DIV,
            w.DIV_M6_DPLL_CORE.b.HSDIVIDER_CLKOUT3_DIV,
            per.b.DPLL_MULT, per.b.DPLL_DIV, per.b.DPLL_SD_DIV,
            bool(w.IDLEST_DPLL_CORE.b.ST_DPLL_CLK), bool(w.IDLEST_DPLL_PER.b.ST_DPLL_CLK),
            bool(w.CLKDCOLDO_DPLL_PER.b.ST_DPLL_CLKDCOLDO), bool(out.b.ST_HSDIVIDER_CLKOUT1),
            bool(w.CLKMODE_DPLL_PER.b.DPLL_SSC_EN)};
}

struct Result {
    unsigned m4, m5, m6, l3s, phy, expected_sd;
    bool core_ok, per_ok;
    constexpr bool ok() const noexcept { return core_ok && per_ok; }
};

constexpr Result Evaluate(const Snapshot& s) noexcept {
    // Divide CLKOUTX2 by M4 for L3F and by 2*M4 for L3S. M5/M6 are siblings.
    const unsigned core = s.m >= 2 ? 2u * s.osc_khz * s.m : 0;
    const unsigned per = s.per_m >= 2 ? s.osc_khz * s.per_m : 0;
    const unsigned cn = s.n + 1, pn = s.per_n + 1;
    const auto output = [=](unsigned d) { return d ? core / (cn * d) : 0u; };
    const unsigned step = 250000u * pn;
    const unsigned sd = (per + step - 1u) / step;
    // Compare ratios before truncating for display. Register ranges fit in uint32_t.
    return {output(s.m4), output(s.m5), output(s.m6), output(2u * s.m4), per / pn, sd,
            s.core_lock && s.m4_enabled && core == 2000000u * cn &&
                s.m4 == 10 && s.m5 == 8 && s.m6 == 4,
            s.per_lock && s.phy_enabled && !s.per_ssc_enabled && per == 960000u * pn && s.sd == sd};
}

// Task/foreground only. No PLL writes or polling. Frequencies are nominal kHz,
// even if a clock is stopped. In that case the warning includes live status.
inline void Report(PortId port, Speed speed, const Snapshot& s) noexcept {
#if LOG_COMPILED_LEVEL >= 3
    const auto r = Evaluate(s);
    constexpr char tag[] = "usb_clk";
    const char* name = PortName(port);
    if (r.ok()) {
        LOG_I(tag, "%s %s OK kHz: L3S=%u M4/5/6=%u/%u/%u PHY=%u SD=%u",
              name, SpeedName(speed), r.l3s, r.m4, r.m5, r.m6, r.phy, s.sd);
        return;
    }
    LOG_W(tag, "%s %s BBB mismatch, cfg/target kHz: L3S=%u/100000 PHY=%u/960000 OSC=%u",
          name, SpeedName(speed), r.l3s, r.phy, s.osc_khz);
    if (!r.core_ok) {
        LOG_W(tag, "CORE M/N=%u/%u M4/5/6=%u/%u/%u (%u/%u/%u kHz) lock=%u M4_on=%u",
              s.m, s.n, s.m4, s.m5, s.m6, r.m4, r.m5, r.m6,
              unsigned(s.core_lock), unsigned(s.m4_enabled));
        LOG_W(tag, "Check DdrClocks.hpp: CORE x2=2000000 kHz%s, M4/5/6=10/8/4 decimal; check lock and M4 gate",
              s.osc_khz == 24000 ? " (M/N=1000/23)" : "");
    }
    if (!r.per_ok) {
        LOG_W(tag, "PER M/N=%u/%u SD_DIV=%u lock=%u CLKDCOLDO_on=%u SSC=%u; check PER 960 MHz%s SD_DIV=%u SSC=0 and PHY gate",
              s.per_m, s.per_n, s.sd, unsigned(s.per_lock), unsigned(s.phy_enabled),
              unsigned(s.per_ssc_enabled), s.osc_khz == 24000 ? " M/N=960/23" : "",
              r.expected_sd);
    }
#else
    (void)port; (void)speed; (void)s;
#endif
}

inline void OnSpeed(PortId port, Speed speed) noexcept {
#if (defined(__arm__) || defined(AM335X_USB_CLOCK_TEST)) && LOG_COMPILED_LEVEL >= 3
    if (speed != Speed::kUnknown) Report(port, speed, Read());
#else
    (void)port; (void)speed;
#endif
}

}  // namespace HAL::USB::ClockCheck
#endif
