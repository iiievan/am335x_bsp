#include "BoardInit.hpp"
#include "DeviceEnumerator.hpp"
#include "Usb1HostPort.hpp"
#include "UsbSpec.hpp"
#include "drivers/touch_sensors/Mpi7002.hpp"
#include "log/log.h"

namespace {

using DRIVERS::TOUCH_SENSORS::Mpi7002;
using usb1_example::DeviceDescriptor;
using usb1_example::DeviceEnumerator;
using usb1_example::ScopedHostSession;
using usb1_example::Usb1HostPort;

constexpr char kTag[] = "usb1";
constexpr uint8_t kAssignedDeviceAddress = 1;

bool RunProbe(Usb1HostPort& port, Mpi7002::HidInterruptIn& endpoint) noexcept {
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

    return enumerator.ProbeMpi7002Touch(device.max_packet_size0(), endpoint);
}

void PollTouch(Usb1HostPort& port) noexcept {
    uint8_t packet[64];  // One full-speed Interrupt IN packet.
    Mpi7002::TouchReport report;
    bool bad_report = false;
    for (;;) {
        size_t received = 0;
        const auto result = port.PollInterruptIn(packet, sizeof(packet), received);
        if (result == Usb1HostPort::InterruptInResult::kFailed) return;
        if (result == Usb1HostPort::InterruptInResult::kPending) continue;

        if (report.Parse(packet, received)) {
            bad_report = false;
            report.Log(AM335X_USB1_TOUCH_RAW != 0);
        } else if (!bad_report) {
            bad_report = true;
            LOG_W(kTag,
                  "Unexpected touch report: %u bytes, ID=0x%02X",
                  unsigned(received),
                  received != 0 ? unsigned(packet[0]) : 0u);
        }
    }
}

}  // namespace

int main() {
    constexpr auto memory =
        AM335X_USB1_DCACHE ? EXAMPLES::PioMemory::kFlatCached : EXAMPLES::PioMemory::kFlatUncached;
    if (!EXAMPLES::InitPioBoard(memory)) {
        return 1;
    }

    LOG_I(kTag, "BBB USB1 Device Info (Host PIO)");

    Usb1HostPort host_port;
    if (!host_port.Start()) {
        return 1;
    }

    ScopedHostSession session_guard(host_port);
    Mpi7002::HidInterruptIn endpoint{};
    if (!RunProbe(host_port, endpoint)) {
        return 1;
    }
    if (endpoint.max_packet_size < Mpi7002::TouchReport::kSize) {
        LOG_E(kTag, "Interrupt IN max packet cannot hold one touch report");
        return 1;
    }
    if (!host_port.ConfigureInterruptIn(kAssignedDeviceAddress,
                                        endpoint.endpoint_address,
                                        endpoint.max_packet_size,
                                        endpoint.interval)) {
        return 1;
    }
    LOG_I(kTag, "Waiting for MPI7002 touch reports");
    PollTouch(host_port);
    return 1;
}
