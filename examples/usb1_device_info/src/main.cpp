#include "DeviceEnumerator.hpp"
#include "Usb1HostPort.hpp"
#include "UsbSpec.hpp"
#include "drivers/touch_sensors/Mpi7002.hpp"
#include "log/log.h"

bool init_board() noexcept;

namespace {

using DRIVERS::TOUCH_SENSORS::Mpi7002;
using usb1_example::DeviceDescriptor;
using usb1_example::DeviceEnumerator;
using usb1_example::ScopedHostSession;
using usb1_example::Usb1HostPort;

constexpr char kTag[] = "usb1";
constexpr uint8_t kAssignedDeviceAddress = 1;

bool RunProbe(Usb1HostPort& port) noexcept {
    if (!port.Connect()) {
        return false;
    }

    DeviceEnumerator enumerator(port);
    DeviceDescriptor device{};
    if (!enumerator.EnumerateDevice(kAssignedDeviceAddress, &device)) {
        return false;
    }

    if (device.vendor_id() != Mpi7002::vendor_id || device.product_id() != Mpi7002::product_id) {
        LOG_W(kTag, "EP0 works; expected MPI7002 touch 0483:5750");
        return false;
    }

    LOG_I(kTag, "MPI7002 touch 0483:5750: EP0 probe OK");
    if (device.num_configurations() == 0) {
        LOG_E(kTag, "MPI7002 device advertises no configurations");
        return false;
    }

    return enumerator.ProbeMpi7002Touch(device.max_packet_size0());
}

}  // namespace

int main() {
    if (!init_board()) {
        return 1;
    }

    LOG_I(kTag, "BBB USB1 Device Info (Host PIO, RTT + UART0)");

    Usb1HostPort host_port;
    if (!host_port.Start()) {
        return 1;
    }

    ScopedHostSession session_guard(host_port);
    if (!RunProbe(host_port)) {
        return 1;
    }

    // Leave the successful Host session powered.
    session_guard.Release();
    return 0;
}
