#ifndef AM335X_EXAMPLE_HDMI_MOUSE_SCREEN_LOG_HPP_
#define AM335X_EXAMPLE_HDMI_MOUSE_SCREEN_LOG_HPP_

#include <cstddef>
#include <cstdint>

#include "log/log.h"

namespace hdmi_mouse {

struct ScreenLogLine {
    log_level_t level = LOG_LEVEL_INFO;
    char text[160]{};
};

// Non-blocking foreground log sink backed by a tiny RAM ring buffer.
// Captures ERROR/WARN/INFO lines without touching the framebuffer so RTT/UART0
// stay primary and the display can flush lines only while idle.
class ScreenLogSink final {
   public:
    static constexpr size_t kVisibleLines = 2;

    ScreenLogSink() noexcept;
    ~ScreenLogSink() noexcept;

    ScreenLogSink(const ScreenLogSink&) = delete;
    ScreenLogSink& operator=(const ScreenLogSink&) = delete;

    [[nodiscard]] bool registered() const noexcept { return registered_; }
    [[nodiscard]] uint32_t sequence() const noexcept { return sequence_; }

    // Copies the latest visible lines (oldest -> newest) into `out` and returns the
    // current sequence number. Safe to call repeatedly when idle.
    [[nodiscard]] uint32_t Snapshot(ScreenLogLine (&out)[kVisibleLines]) const noexcept;

   private:
    static void Dispatch(void* context, log_level_t level, const char* data, size_t size);
    void Push(log_level_t level, const char* data, size_t size) noexcept;

    log_sink_t sink_;
    bool registered_ = false;
    bool writing_ = false;
    ScreenLogLine lines_[kVisibleLines]{};
    uint32_t sequence_ = 0;
};

}  // namespace hdmi_mouse

#endif  // AM335X_EXAMPLE_HDMI_MOUSE_SCREEN_LOG_HPP_
