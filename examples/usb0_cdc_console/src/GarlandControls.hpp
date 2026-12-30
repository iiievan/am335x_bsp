#pragma once
#include "Garland.hpp"

namespace Garland {
struct Settings {
    unsigned mode = 9, brightness = 50, last = 1;
    bool operator==(const Settings& s) const {
        return mode == s.mode && brightness == s.brightness && last == s.last;
    }
};
enum class Action { None, Next, Previous, Step, Ramp, Toggle, Reset };
struct Controls {
    Button a, b;
    unsigned mask = 0;
    bool consumed = false, released = false;
    uint32_t start = 0, repeat = 0;
    Action sample(bool one, bool two, uint32_t now) {
        a.sample(one);
        b.sample(two);
        if (!released) {
            released = a.armed && b.armed && !one && !two && !a.stable && !b.stable;
            return Action::None;
        }
        const unsigned keys = unsigned(a.stable) | (unsigned(b.stable) << 1);
        if (!keys) {
            const unsigned old = mask;
            mask = 0;
            if (consumed || !old) return Action::None;
            return old == 3 ? Action::Toggle : old == 1 ? Action::Next : Action::Step;
        }
        if (!mask || (keys == 3 && mask != 3)) {
            mask = keys;
            start = now;
            consumed = false;
        }
        // Latch a chord until BOTH contacts have been released.
        if (keys != mask) {
            if (mask == 3) start = now;
            return Action::None;
        }
        if (consumed) {
            if (mask != 2 || now - repeat < 40) return Action::None;
        } else if (now - start < (mask == 3 ? 2000u : 600u)) return Action::None;
        consumed = true;
        repeat = now;
        return mask == 3 ? Action::Reset : mask == 1 ? Action::Previous : Action::Ramp;
    }
};
struct Panel {
    Settings s;
    uint32_t epoch = 0, changed = 0;
    bool up = true;
    void select(unsigned n, uint32_t now) {
        s.mode = n;
        if (n != 9) s.last = n;
        epoch = changed = now;
    }
    void level(unsigned n, uint32_t now) {
        s.brightness = n;
        changed = now;
    }
    void apply(Action action, uint32_t now) {
        switch (action) {
        case Action::Next: select(s.mode % 9 + 1, now); break;
        case Action::Previous: select(s.mode == 1 ? 9 : s.mode - 1, now); break;
        case Action::Step: level(s.brightness >= 100 ? 10 :
            s.brightness > 90 ? 100 : s.brightness + 10, now); break;
        case Action::Ramp:
            if (s.brightness >= 100) up = false;
            if (s.brightness <= 1) up = true;
            level(up ? s.brightness + 1 : s.brightness - 1, now);
            break;
        case Action::Toggle: select(s.mode == 9 ? s.last : 9, now); break;
        case Action::Reset: s = Settings{}; up = true; epoch = changed = now; break;
        default: break;
        }
    }
};
} // namespace Garland
