#ifndef AM335X_HAL_VIDEO_MODE_HPP
#define AM335X_HAL_VIDEO_MODE_HPP

#include <cstdint>

namespace HAL::VIDEO
{
    struct Mode
    {
        uint32_t clock_khz = 0;
        uint16_t width = 0;
        uint16_t height = 0;
        uint16_t h_front = 0;
        uint16_t h_sync = 0;
        uint16_t h_back = 0;
        uint16_t v_front = 0;
        uint16_t v_sync = 0;
        uint16_t v_back = 0;
        bool h_positive = false;
        bool v_positive = false;
        uint8_t vic = 0; ///< CTA video identification code (0 for detailed/non-CTA timing).

        constexpr uint16_t h_blank() const noexcept { return h_front + h_sync + h_back; }
        constexpr uint16_t v_blank() const noexcept { return v_front + v_sync + v_back; }
        constexpr uint16_t h_total() const noexcept { return width + h_blank(); }
        constexpr uint16_t v_total() const noexcept { return height + v_blank(); }
    };

    inline constexpr uint16_t max_width = 1280;
    inline constexpr uint16_t max_height = 1024;

    // Conservative limits for AM335x LCDC + BeagleBone Black HDMI bring-up.
    constexpr bool supported(const Mode& mode) noexcept
    {
        return mode.width >= 16 && mode.width <= max_width && mode.width % 16 == 0 &&
               mode.height != 0 && mode.height <= max_height &&
               mode.clock_khz >= 25'000 && mode.clock_khz <= 85'000 &&
               mode.h_front != 0 && mode.h_front <= 1024 &&
               mode.h_sync != 0 && mode.h_sync <= 1024 &&
               mode.h_back != 0 && mode.h_back <= 1024 &&
               mode.v_front <= 255 && mode.v_sync != 0 && mode.v_sync <= 64 &&
               mode.v_back <= 255;
    }
}

#endif
