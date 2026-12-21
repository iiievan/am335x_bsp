#include "UsbTouch.hpp"

#include "DeviceEnumerator.hpp"
#include "drivers/touch_sensors/Mpi7002.hpp"
#include "log/log.h"

namespace {
using DRIVERS::TOUCH_SENSORS::Mpi7002;
using HAL::USB::AttachWait;
using HAL::USB::DeviceDescriptor;
using HAL::USB::UsbHostPort;
using usb1_example::DeviceEnumerator;

constexpr char kTag[] = "usb1";
constexpr uint8_t kAssignedDeviceAddress = 1;
}  // namespace

bool EXAMPLES::ConnectMpi7002(UsbHostPort& port, AttachWait wait) noexcept {
    if (!port.Connect(wait)) {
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

    Mpi7002::HidInterruptIn endpoint{};
    if (!enumerator.ProbeMpi7002Touch(device.max_packet_size0(), endpoint)) return false;
    if (endpoint.max_packet_size < Mpi7002::TouchReport::kSize) {
        LOG_E(kTag, "Interrupt IN max packet cannot hold one touch report");
        return false;
    }
    return port.ConfigureInterruptIn(kAssignedDeviceAddress,
                                     endpoint.endpoint_address,
                                     endpoint.max_packet_size,
                                     endpoint.interval);
}
