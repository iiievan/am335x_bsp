#pragma once
#include <cstdint>

namespace HAL::BOARD::REPLICLAY::Iref {
// RepliClay 1.0, DD27=3.3V, AIN measured after RC. Only N=0..1024 fitted.
// Index order matches RepliClayShiftReg::Axis. All voltages in microvolts.
struct Fit { uint32_t offset, span; };
inline constexpr Fit fit[] = {
    {150000,767600}, {150300,766700}, {145800,768100},
    {146300,767600}, {149400,767100}
};
constexpr uint32_t Voltage(unsigned axis, unsigned n) {
    return axis<5 && n<=1024 ? fit[axis].offset + (fit[axis].span*n+512)/1024 : 0;
}
// Nominal only: VFS=320mV, R+20=120mOhm, CFG3 open.
// 2500*120*sqrt(2)/320 = 1325.8252 uV per mA RMS.
constexpr uint32_t NominalMa(uint32_t uv) {
    return (uv*1000ull+662913)/1325825;
}
constexpr bool Ticks(unsigned axis, uint16_t ma, uint16_t& n) {
    if(axis>=5) return false;
    if(!ma) { n=0; return true; } // FULL OFF PWM. Only ENN disables the bridge!
    const uint32_t uv=(uint64_t(ma)*1325825+500)/1000;
    const auto f=fit[axis];
    if(uv<f.offset || uv>f.offset+f.span) return false;
    // Round down so quantization never increases a nominal bench request.
    n=uint16_t(((uv-f.offset)*1024)/f.span);
    return true;
}
}
