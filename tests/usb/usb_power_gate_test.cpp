#include "../../examples/usb0_cdc_msc/src/UsbPowerGate.hpp"
#include <cassert>
using namespace UsbPower;
int main() {
    Gate gate;
    for (unsigned t = 0; t < 500; t += 50)
        assert(gate.sample(t, true, 4) == Action::None);
    assert(gate.sample(500, true, 12) == Action::None);
    assert(gate.sample(650, true, 4) == Action::None);
    assert(gate.sample(700, true, 8) == Action::None);
    assert(gate.sample(899, true, 12) == Action::None);
    assert(gate.sample(900, true, 12) == Action::Connect);
    assert(gate.sample(950, true, 8) == Action::None);
    assert(gate.sample(1000, true, 4) == Action::Disconnect);
    assert(gate.sample(1050, true, 4) == Action::None);
    assert(gate.sample(1100, true, 12) == Action::None);
    assert(gate.sample(1300, true, 12) == Action::Connect);
    assert(gate.sample(1350, false, 12) == Action::Disconnect);
    assert(gate.sample(1400, false, 12) == Action::None);
    assert(gate.sample(0xffffff9cu, true, 12) == Action::None);
    assert(gate.sample(99, true, 12) == Action::None);
    assert(gate.sample(100, true, 12) == Action::Connect);
}
