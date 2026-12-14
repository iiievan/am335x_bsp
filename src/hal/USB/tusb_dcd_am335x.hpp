#ifndef AM335X_HAL_USB_TUSB_DCD_AM335X_HPP_
#define AM335X_HAL_USB_TUSB_DCD_AM335X_HPP_

#include <cstdint>

#include "hal/USB/UsbTypes.hpp"

namespace HAL::USB {

// Companion telemetry API for the AM335x TinyUSB Device Controller Driver
// (implemented in tusb_dcd_am335x.cpp).
class TinyUsbDevice final {
   public:
    struct Stats {
        uint32_t irq_count = 0;
        uint32_t bus_resets = 0;
        uint32_t setup_packets = 0;
        uint32_t xfer_completed = 0;
        uint32_t xfer_errors = 0;
        uint32_t fifo_used_bytes = 0;
        Speed speed = Speed::kUnknown;
        bool connected = false;
        bool suspended = false;
        uint8_t address = 0;
    };

    TinyUsbDevice() = delete;

    [[nodiscard]] static Stats GetStats(PortId port) noexcept;
};

}  // namespace HAL::USB

#endif  // AM335X_HAL_USB_TUSB_DCD_AM335X_HPP_
