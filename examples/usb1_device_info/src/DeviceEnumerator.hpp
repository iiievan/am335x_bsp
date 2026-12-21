#ifndef USB1_DEVICE_INFO_DEVICE_ENUMERATOR_HPP_
#define USB1_DEVICE_INFO_DEVICE_ENUMERATOR_HPP_

#include <cstdint>

#include "drivers/touch_sensors/Mpi7002.hpp"
#include "hal/USB/UsbHostPort.hpp"
#include "hal/USB/UsbTypes.hpp"

namespace usb1_example {

class DeviceEnumerator {
   public:
    explicit DeviceEnumerator(HAL::USB::UsbHostPort& port) noexcept : port_(port) {}

    [[nodiscard]] bool ReadDescriptor(HAL::USB::DescriptorType type,
                                      uint8_t index,
                                      uint8_t* data,
                                      uint16_t length,
                                      uint8_t max_packet) noexcept;
    [[nodiscard]] bool ReadDescriptor(const HAL::USB::SetupPacket& setup,
                                      uint8_t* data,
                                      uint8_t max_packet) noexcept;

    [[nodiscard]] bool EnumerateDevice(uint8_t assigned_address,
                                       HAL::USB::DeviceDescriptor* out) noexcept;
    [[nodiscard]] bool ProbeMpi7002Touch(
        uint8_t max_packet,
        DRIVERS::TOUCH_SENSORS::Mpi7002::HidInterruptIn& endpoint) noexcept;

   private:
    [[nodiscard]] bool ReadHidReportDescriptor(uint8_t interface_number,
                                               uint16_t length,
                                               uint8_t max_packet) noexcept;

    HAL::USB::UsbHostPort& port_;
};

}  // namespace usb1_example

#endif  // USB1_DEVICE_INFO_DEVICE_ENUMERATOR_HPP_
