#ifndef AM335X_EXAMPLES_USB_TOUCH_HPP_
#define AM335X_EXAMPLES_USB_TOUCH_HPP_

#include "hal/USB/UsbHostPort.hpp"

namespace EXAMPLES {
// Call after Start(). On success the port is ready to poll touch reports.
[[nodiscard]] bool ConnectMpi7002(
    HAL::USB::UsbHostPort& port,
    HAL::USB::AttachWait wait = HAL::USB::AttachWait::kFifteenSeconds) noexcept;
}  // namespace EXAMPLES

#endif  // AM335X_EXAMPLES_USB_TOUCH_HPP_
