#include "../../examples/usb0_cdc_console/src/Garland.hpp"
#include <cassert>

int main() {
    using namespace Garland;
    for (unsigned mode = 1; mode <= 9; ++mode) {
        bool anyA = false, anyB = false;
        for (unsigned t = 0; t < 84000; t += 5) {
            auto f = pattern(mode,t);
            assert(f.a <= 100 && f.b <= 100);
            anyA |= f.a != 0;
            anyB |= f.b != 0;
            if (mode == 1) {
                auto ref = pattern(2 + t / 12000, t % 12000);
                assert(f.a == ref.a && f.b == ref.b);
            }
            for (unsigned level = 0; level <= 100; ++level) {
                auto w = widths(mode,t,level);
                assert(w.a <= 12000 && w.b <= 12000);
                assert(w.a + w.b < periodTicks / 2);
                if (!level || mode == 9) assert(!w.a && !w.b);
                if (mode == 8) assert(w.a == w.b);
            }
        }
        assert(anyA == (mode != 9) && anyB == (mode != 9));
    }
    assert(widths(8,0,50).a == 6000 && widths(8,0,100).b == 12000);
    Button button;
    for (int i = 0; i < 100; ++i) assert(!button.sample(true));
    for (int n = 0; n < 9; ++n) {
        for (int i = 0; i < 10; ++i) assert(!button.sample(false));
        for (int i = 0; i < 10; ++i) assert(!button.sample(i % 2 == 0));
        for (int i = 0; i < 6; ++i) assert(!button.sample(true));
        assert(button.sample(true));
        for (int i = 0; i < 100; ++i) assert(!button.sample(true));
    }
}
