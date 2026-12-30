#pragma once
#include <cstdint>

namespace Garland {
struct Frame { unsigned a, b; };
constexpr const char* names[] = {"", "Combination", "In wave", "Sequential", "Slo glo",
    "Chasing/Flash", "Slow fade", "Twinkle/Flash", "Steady on", "Off"};

inline unsigned ramp(uint32_t t, unsigned period) {
    unsigned phase = (t % period) * 200u / period;
    return phase <= 100 ? phase : 200 - phase;
}
// Percent of each fixed polarity window. Only the two banks are addressable.
inline Frame pattern(unsigned mode, uint32_t ms) {
    if (mode == 1) {
        mode = 2 + (ms / 12000) % 7;
        ms %= 12000;
    }
    const unsigned wave = ramp(ms, 2200);
    const unsigned fade = ramp(ms, 5000);
    const unsigned step = (ms / 220) % 4;
    uint32_t seed = (ms / 145 + 1) * 2654435761u;
    seed ^= seed >> 16;
    switch (mode) {
        case 2: return {wave, 100 - wave};
        case 3: return {step == 0 || step == 2 ? 100u : 0u,
                        step == 1 || step == 2 ? 100u : 0u};
        case 4: return {fade, ramp(ms + 1250u, 5000)};
        case 5:
            if (ms % 2400 >= 1600) {
                unsigned flash = ms % 400 < 120 ? 100u : 0u;
                return {flash, flash};
            }
            return ms % 400 < 200 ? Frame{100,0} : Frame{0,100};
        case 6: return {fade, fade};
        case 7: return {seed % 101, (seed >> 8) % 101};
        case 8: return {100,100};
        default: return {0,0};
    }
}
constexpr unsigned periodTicks = 50000; // 100 MHz / 2 / 50000 = 1 kHz
inline Frame widths(unsigned mode, uint32_t ms, unsigned percent) {
    const Frame f = pattern(mode, ms);
    // 240 us per bank at maximum. Suppress very short pulses.
    auto ticks = [percent](unsigned value) {
        unsigned w = value * percent * 12000u / 10000u;
        return w < 250 ? 0u : w;
    };
    return {ticks(f.a), ticks(f.b)};
}

struct Button {
    bool stable = false, armed = false;
    unsigned count = 0;
    bool sample(bool pressed) {
        if (armed && pressed == stable) { count = 0; return false; }
        if (!armed && pressed) { count = 0; return false; }
        if (++count < 7) return false;
        count = 0;
        armed = true;
        stable = pressed;
        return pressed;
    }
};
} // namespace Garland
