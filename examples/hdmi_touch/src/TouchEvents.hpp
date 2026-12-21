#ifndef AM335X_EXAMPLE_HDMI_TOUCH_EVENTS_HPP_
#define AM335X_EXAMPLE_HDMI_TOUCH_EVENTS_HPP_

#include "drivers/touch_sensors/Mpi7002.hpp"

namespace hdmi_touch {

enum class TouchKind { kDown, kMove, kUp };

struct TouchEvent {
    TouchKind kind{};
    uint8_t id{};
    uint16_t x{}, y{};
    uint8_t pressure{};
};

class TouchEvents {
   public:
    [[nodiscard]] bool Update(const DRIVERS::TOUCH_SENSORS::Mpi7002::TouchReport& report,
                              TouchEvent& event) noexcept {
        const auto id = report.contact_id();
        if (active_ && id != previous_.id) return false;

        if (!report.tip()) {
            if (!active_) return false;
            event = {TouchKind::kUp, id, report.x(), report.y(), 0};
            active_ = false;
            return true;
        }

        const TouchEvent next{active_ ? TouchKind::kMove : TouchKind::kDown,
                              id,
                              report.x(),
                              report.y(),
                              report.pressure()};
        if (active_ && next.x == previous_.x && next.y == previous_.y &&
            next.pressure == previous_.pressure) {
            return false;
        }

        active_ = true;
        previous_ = next;
        event = next;
        return true;
    }

   private:
    bool active_ = false;
    TouchEvent previous_{};
};

}  // namespace hdmi_touch

#endif  // AM335X_EXAMPLE_HDMI_TOUCH_EVENTS_HPP_
