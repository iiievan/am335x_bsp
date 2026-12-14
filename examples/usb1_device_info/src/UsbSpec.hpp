#ifndef USB1_DEVICE_INFO_USB_SPEC_HPP_
#define USB1_DEVICE_INFO_USB_SPEC_HPP_

#include "hal/USB/UsbTypes.hpp"

namespace usb1_example {
using HAL::USB::ConfigurationHeader;
using HAL::USB::DescriptorType;
using HAL::USB::DeviceDescriptor;
using HAL::USB::IsValidEp0MaxPacketSize;
using HAL::USB::ReadLe16;
using HAL::USB::SetupPacket;
using HAL::USB::Speed;
using HAL::USB::SpeedName;
}  // namespace usb1_example

#endif  // USB1_DEVICE_INFO_USB_SPEC_HPP_
