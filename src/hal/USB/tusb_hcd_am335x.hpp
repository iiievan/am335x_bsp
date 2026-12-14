#ifndef AM335X_HAL_USB_TUSB_HCD_AM335X_HPP_
#define AM335X_HAL_USB_TUSB_HCD_AM335X_HPP_

#include <cstdint>

#include "hal/USB/UsbTypes.hpp"

namespace HAL::USB {

// Companion control/telemetry API for the AM335x TinyUSB Host Controller Driver
// (implemented in tusb_hcd_am335x.cpp).
class TinyUsbHost final {
   public:
    struct Stats {
        uint32_t irq_count = 0;
        uint32_t attach_events = 0;
        uint32_t remove_events = 0;
        uint32_t vbus_recoveries = 0;
        uint32_t hostmode_recoveries = 0;
        uint32_t xfer_completed = 0;
        uint32_t xfer_errors = 0;
        uint32_t fifo_used_bytes = 0;
        bool vbus_valid = false;
        bool device_present = false;
    };

    TinyUsbHost() = delete;

    // Periodic housekeeping called from the USB Host task (e.g. every 20..50 ms):
    // - Detects cold-plugged devices already visible in DEVCTL without a CONNECT edge IRQ.
    // - Runs bounded 3-attempt VBUS recovery + 600 ms stability window after VBUS_ERROR.
    // - Recovers cold-start HOSTMODE stalls (DEVCTL=0x39).
    // - Emits remove if line state drops silently without a DISCONNECT IRQ.
    static void ServicePort(PortId port) noexcept;

    [[nodiscard]] static Stats GetStats(PortId port) noexcept;
};

}  // namespace HAL::USB

#endif  // AM335X_HAL_USB_TUSB_HCD_AM335X_HPP_
