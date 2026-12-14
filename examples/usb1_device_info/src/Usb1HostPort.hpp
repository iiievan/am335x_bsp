#ifndef USB1_DEVICE_INFO_USB1_HOST_PORT_HPP_
#define USB1_DEVICE_INFO_USB1_HOST_PORT_HPP_

#include "hal/USB/UsbHostPort.hpp"

namespace usb1_example {
using HAL::USB::AttachWait;
using HAL::USB::DisconnectReason;
using HAL::USB::InterruptInResult;
using HAL::USB::ScopedHostSession;
using HAL::USB::UsbHostPort;
}  // namespace usb1_example

#endif  // USB1_DEVICE_INFO_USB1_HOST_PORT_HPP_
