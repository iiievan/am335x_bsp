#ifndef USB1_DEVICE_INFO_DEVICE_ENUMERATOR_HPP_
#define USB1_DEVICE_INFO_DEVICE_ENUMERATOR_HPP_

#include <cstdint>

#include "Usb1HostPort.hpp"
#include "UsbSpec.hpp"
#include "drivers/touch_sensors/Mpi7002.hpp"

namespace usb1_example {

class DeviceEnumerator {
   public:
    explicit DeviceEnumerator(Usb1HostPort& port) noexcept : port_(port) {}

    [[nodiscard]] bool ReadDescriptor(DescriptorType type,
                                      uint8_t index,
                                      uint8_t* data,
                                      uint16_t length,
                                      uint8_t max_packet) noexcept;

    [[nodiscard]] bool EnumerateDevice(uint8_t assigned_address, DeviceDescriptor* out) noexcept;
    [[nodiscard]] bool ProbeMpi7002Touch(
        uint8_t max_packet,
        DRIVERS::TOUCH_SENSORS::Mpi7002::HidInterruptIn& endpoint) noexcept;

   private:
    [[nodiscard]] bool ReadDescriptor(const SetupPacket& setup,
                                      uint8_t* data,
                                      uint8_t max_packet) noexcept;
    [[nodiscard]] bool ReadHidReportDescriptor(uint8_t interface_number,
                                               uint16_t length,
                                               uint8_t max_packet) noexcept;

    Usb1HostPort& port_;
};

}  // namespace usb1_example

#endif  // USB1_DEVICE_INFO_DEVICE_ENUMERATOR_HPP_
