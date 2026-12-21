#ifndef AM335X_DRIVERS_HID_HID_MOUSE_HPP
#define AM335X_DRIVERS_HID_HID_MOUSE_HPP

#include <stddef.h>
#include <stdint.h>

namespace DRIVERS::HID {

class HidMouse {
   public:
    static constexpr uint8_t kHidClass = 0x03;
    static constexpr uint8_t kBootSubclass = 0x01;
    static constexpr uint8_t kMouseProtocol = 0x02;
    static constexpr uint8_t kProtocolBoot = 0;
    static constexpr uint8_t kProtocolReport = 1;

    struct BootMouseEndpoint {
        uint8_t interface_number{};
        uint8_t alternate_setting{};
        uint8_t subclass{};
        uint8_t protocol{};
        uint16_t report_descriptor_length{};
        uint8_t endpoint_address{};
        uint16_t max_packet_size{};
        uint8_t interval{};
    };

    enum class ConfigurationStatus { Found, NoBootMouse, Malformed };

    // Finds the first alternate-setting-0 HID Boot Mouse (03/01/02) Interrupt IN endpoint.
    [[nodiscard]] static ConfigurationStatus scan_configuration(
        const uint8_t* data,
        size_t size,
        BootMouseEndpoint& out) noexcept;

    class Report {
       public:
        static constexpr size_t kMinSize = 3;  // Boot protocol: buttons, dx, dy.
        static constexpr size_t kMaxSize = 8;  // Low-speed Interrupt IN max packet.

        [[nodiscard]] bool Parse(const uint8_t* data, size_t size) noexcept;

        [[nodiscard]] uint8_t buttons() const noexcept { return buttons_; }
        [[nodiscard]] bool left() const noexcept { return (buttons_ & 0x01u) != 0; }
        [[nodiscard]] bool right() const noexcept { return (buttons_ & 0x02u) != 0; }
        [[nodiscard]] bool middle() const noexcept { return (buttons_ & 0x04u) != 0; }
        [[nodiscard]] int8_t dx() const noexcept { return dx_; }
        [[nodiscard]] int8_t dy() const noexcept { return dy_; }
        [[nodiscard]] int8_t wheel() const noexcept { return wheel_; }
        [[nodiscard]] bool has_wheel() const noexcept { return raw_size_ >= 4; }
        [[nodiscard]] size_t raw_size() const noexcept { return raw_size_; }
        [[nodiscard]] const uint8_t* raw() const noexcept { return raw_; }

        [[nodiscard]] bool HasActivity(uint8_t previous_buttons) const noexcept {
            return buttons_ != previous_buttons || dx_ != 0 || dy_ != 0 || wheel_ != 0;
        }

        // Uses active BSP log sinks. Call after a successful Parse().
        void Log(uint8_t previous_buttons,
                 int32_t pos_x,
                 int32_t pos_y,
                 int32_t wheel_total,
                 bool include_raw) const noexcept;

       private:
        uint8_t buttons_ = 0;
        int8_t dx_ = 0;
        int8_t dy_ = 0;
        int8_t wheel_ = 0;
        uint8_t raw_[kMaxSize]{};
        size_t raw_size_ = 0;
    };
};

}  // namespace DRIVERS::HID

#endif  // AM335X_DRIVERS_HID_HID_MOUSE_HPP
