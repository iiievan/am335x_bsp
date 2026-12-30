#pragma once
#include "Garland.hpp"

// BBB Rev C, no cape. AM335x TRM CM_PER, CONTROL_MODULE, GPIO2 and PWMSS1.
// eHRPWM uses 16-bit peripheral accesses. Other registers here are 32-bit.
namespace Garland {
inline volatile uint32_t& reg32(uintptr_t address) {
    return *reinterpret_cast<volatile uint32_t*>(address);
}
inline volatile uint16_t& pwm(unsigned offset) {
    return *reinterpret_cast<volatile uint16_t*>(0x48302200u + offset);
}
inline bool enableClock(unsigned offset) {
    auto& control = reg32(0x44e00000u + offset);
    control = (control & ~3u) | 2u;
    for (unsigned i = 0; i < 1000000; ++i)
        if ((control & 0x30003u) == 2u) return true;
    return false;
}
inline bool initButton() {
    if (!enableClock(0xb0)) return false;
    reg32(0x481ac134) |= 1u << 8; // GPIO2 OE input
    reg32(0x44e108a8) = 0x37;     // LCD_DATA2 mux7, RX, pull-up
    return true;
}
inline bool pressed() { return (reg32(0x481ac138) & (1u << 8)) == 0; }

inline bool initPwm() {
    if (!enableClock(0xcc)) return false;
    reg32(0x48302008) = (reg32(0x48302008) & ~(1u << 9)) | (1u << 8); // PWMSS1 CLKCONFIG, ePWMCLK_EN
    reg32(0x44e10664) |= 2u; // PWMSS1_TBCLKEN
    pwm(0x00) = 0x0083; // freeze, HSPCLKDIV /2
    pwm(0x1a) = 0xc0;   // immediate continuous force
    pwm(0x1c) = 5;      // both low
    pwm(0x1e) = 0;      // bypass dead-band unit
    pwm(0x08) = 0;      // TBCTR
    pwm(0x0a) = periodTicks / 2;
    pwm(0x0e) = 0;      // CMPCTL, load both shadows at zero
    pwm(0x12) = 250;
    pwm(0x14) = periodTicks / 2 - 250;
    pwm(0x16) = 0x90;   // CAD sets A, CAU clears A, centered at zero
    pwm(0x18) = 0x600;  // CBU sets B, CBD clears B, centered at PRD
    pwm(0x00) = 0x0082; // up-down, 50 MHz / (2 * 25000) = 1 kHz
    const auto start = pwm(0x08);
    unsigned tries = 1000000;
    while (pwm(0x08) == start)
        if (--tries == 0) return false;
    pwm(0x1a) = 0;      // AQCSFRC also shadowed at zero
    pwm(0x1c) = 5;
    reg32(0x44e10848) = 6; // P9.14 GPMC_A2
    reg32(0x44e1084c) = 6; // P9.16 GPMC_A3
    return true;
}
inline void output(Frame w) {
    // Both half-widths <= 6000 ticks, even across frame updates.
    // Never compare at zero or PRD. Force unused banks low.
    pwm(0x12) = static_cast<uint16_t>(w.a ? w.a / 2 : 125);
    pwm(0x14) = static_cast<uint16_t>(periodTicks / 2 - (w.b ? w.b / 2 : 125));
    pwm(0x1c) = static_cast<uint16_t>((w.a ? 0 : 1) | (w.b ? 0 : 4));
}
} // namespace Garland

namespace Garland {
inline bool initShield() {
    if (!enableClock(0x408)) return false; // CM_WKUP_GPIO0_CLKCTRL
    reg32(0x44e07134) |= (1u << 4) | (1u << 12);
    reg32(0x44e10958) = 0x37; // SPI0_D1, P9.18
    reg32(0x44e10978) = 0x37; // UART1_CTSn, P9.20
    return true;
}
inline unsigned shieldKeys() {
    const auto low = ~reg32(0x44e07138);
    return ((low >> 4) & 1u) | ((low >> 11) & 2u);
}
}
