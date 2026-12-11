#ifndef AM335X_EXAMPLES_USB_TOUCH_HPP_
#define AM335X_EXAMPLES_USB_TOUCH_HPP_

#include "Usb1HostPort.hpp"

namespace EXAMPLES {
// Call after Start(). On success the port is ready to poll touch reports.
[[nodiscard]] bool ConnectMpi7002(
    usb1_example::Usb1HostPort& port,
    usb1_example::Usb1HostPort::AttachWait wait =
        usb1_example::Usb1HostPort::AttachWait::kFifteenSeconds) noexcept;
}  // namespace EXAMPLES

#endif  // AM335X_EXAMPLES_USB_TOUCH_HPP_
