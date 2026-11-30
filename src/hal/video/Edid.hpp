#ifndef AM335X_HAL_VIDEO_EDID_HPP
#define AM335X_HAL_VIDEO_EDID_HPP

#include "VideoMode.hpp"

namespace HAL::VIDEO
{
    struct Edid
    {
        static constexpr unsigned block_size = 128;

        [[nodiscard]] bool accept_base(const uint8_t (&block)[block_size]) noexcept;
        [[nodiscard]] bool accept_extension(const uint8_t (&block)[block_size]) noexcept;
        [[nodiscard]] Mode best_mode() const noexcept;
        [[nodiscard]] bool is_hdmi() const noexcept { return m_hdmi; }
        [[nodiscard]] uint8_t extension_count() const noexcept { return m_extensions; }

    private:
        Mode m_base_timing{};
        Mode m_cta_timing{};
        Mode m_cta_video{};
        Mode m_cta_native{};
        Mode m_established{};
        uint8_t m_extensions = 0;
        bool m_hdmi = false;
    };
}

#endif
