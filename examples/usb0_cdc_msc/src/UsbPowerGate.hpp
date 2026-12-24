#pragma once
#include <cstdint>

namespace UsbPower {
// TPS65217 STATUS (0x0A), SLVSB64I. USBPWR alone must never enable USB0.
constexpr uint8_t kAcPower = 1u << 3;
constexpr uint32_t kPollMs = 50;
constexpr uint32_t kStableMs = 200;

enum class Action { None, Connect, Disconnect };

class Gate {
 public:
    Action sample(uint32_t ms, bool valid, uint8_t status) noexcept {
        if (!valid || !(status & kAcPower)) {
            qualifying_ = false;
            if (!online_) return Action::None;
            online_ = false;
            return Action::Disconnect;
        }
        if (online_) return Action::None;
        if (!qualifying_) {
            since_ = ms;
            qualifying_ = true;
        }
        if (ms - since_ < kStableMs) return Action::None;
        online_ = true;
        return Action::Connect;
    }
 private:
    uint32_t since_ = 0;
    bool qualifying_ = false;
    bool online_ = false;
};
}  // namespace UsbPower
