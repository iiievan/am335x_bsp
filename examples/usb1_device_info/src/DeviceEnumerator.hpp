#ifndef USB1_DEVICE_INFO_DEVICE_ENUMERATOR_HPP_
#define USB1_DEVICE_INFO_DEVICE_ENUMERATOR_HPP_

#include <cstdint>

#include "Usb1HostPort.hpp"
#include "UsbSpec.hpp"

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
    [[nodiscard]] bool ProbeMpi7002Touch(uint8_t max_packet) noexcept;

   private:
    [[nodiscard]] bool ReadTouchConfiguration(uint8_t max_packet) noexcept;

    Usb1HostPort& port_;
};

}  // namespace usb1_example

#endif  // USB1_DEVICE_INFO_DEVICE_ENUMERATOR_HPP_
