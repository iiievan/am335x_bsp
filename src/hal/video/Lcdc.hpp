#ifndef AM335X_HAL_VIDEO_LCDC_HPP
#define AM335X_HAL_VIDEO_LCDC_HPP

#include <cstddef>

#include "VideoMode.hpp"

namespace HAL::VIDEO {
class Lcdc final {
   public:
    using Clock = uint32_t (*)() noexcept;
    enum class Status : uint8_t {
        Ok,
        InvalidBuffer,
        InvalidMode,
        ClockTimeout,
        PaletteTimeout,
        FrameTimeout
    };

    /// Start RGB565 scanout. The DDR buffer must remain alive, word-aligned,
    /// and DMA-visible (non-cacheable or cleaned by the caller).
    [[nodiscard]] Status start(const Mode& mode,
                               const uint16_t* pixels,
                               size_t count,
                               Clock now_ms) noexcept;
    void stop() noexcept;
    [[nodiscard]] uint32_t pixel_hz() const noexcept { return m_pixel_hz; }
    [[nodiscard]] uint32_t raw_status() const noexcept;

   private:
    uint32_t m_pixel_hz = 0;
    bool m_powered = false;
};

[[nodiscard]] const char* status_name(Lcdc::Status status) noexcept;
}  // namespace HAL::VIDEO

#endif
