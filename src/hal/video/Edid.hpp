#ifndef AM335X_HAL_VIDEO_EDID_HPP
#define AM335X_HAL_VIDEO_EDID_HPP

#include "VideoMode.hpp"

namespace HAL::VIDEO
{
    class Edid
    {
    public:
        static constexpr unsigned block_size = 128;

        struct DetailedTiming
        {
            Mode mode{};
            uint16_t width_mm{}, height_mm{};
            uint8_t h_border{}, v_border{}, flags{};
            bool preferred{};
            [[nodiscard]] bool interlaced() const noexcept { return (flags & 0x80u) != 0; }
            [[nodiscard]] bool usable() const noexcept;
        };

        struct StandardTiming
        {
            uint16_t width{}, height{};
            uint8_t refresh_hz{};
        };

        struct Range
        {
            uint16_t min_v_hz{}, max_v_hz{}, min_h_khz{}, max_h_khz{}, max_clock_mhz{};
            uint8_t formula{};
            bool present{};
        };

        struct DisplayInfo
        {
            char manufacturer[4]{}, name[14]{}, serial_text[14]{}, text[14]{};
            uint32_t serial{};
            uint16_t product{}, year{};
            uint8_t week{}, revision{}, input{}, width_cm{}, height_cm{}, gamma{}, features{};
            uint16_t chromaticity[8]{}; // Red X/Y, green X/Y, blue X/Y, white X/Y in units of 1/1024.
            uint8_t established[3]{}, descriptor_tags[4]{};
            StandardTiming standard[32]{}; // Eight base entries and up to four groups of six.
            unsigned standard_count{};
            DetailedTiming detailed[4]{};
            unsigned detailed_count{};
            Range range{};
        };

        struct VideoCode
        {
            uint8_t vic{};
            bool native{};
            [[nodiscard]] Mode mode() const noexcept;
        };

        struct AudioCode
        {
            uint8_t format{}, channels{}, rates{}, detail{};
        };

        struct CtaDataBlock
        {
            uint8_t tag{}, length{};
            const uint8_t* bytes{};
            [[nodiscard]] VideoCode video(unsigned index) const noexcept;
            [[nodiscard]] AudioCode audio(unsigned index) const noexcept;
            [[nodiscard]] uint32_t oui() const noexcept;
        };

        // Validated view. The 128-byte input must outlive the view.
        struct Extension
        {
            uint8_t tag{}, revision{}, flags{};
            [[nodiscard]] bool next_cta_data(unsigned& offset, CtaDataBlock& data) const noexcept;
            [[nodiscard]] bool next_cta_timing(unsigned& offset, DetailedTiming& timing) const noexcept;

        private:
            friend class Edid;
            const uint8_t* m_bytes{};
            unsigned m_dtd_start{};
        };

        [[nodiscard]] bool accept_base(const uint8_t (&block)[block_size]) noexcept;
        [[nodiscard]] bool accept_extension(const uint8_t (&block)[block_size], Extension* view = nullptr) noexcept;
        [[nodiscard]] const DisplayInfo& display() const noexcept { return m_display; }
        [[nodiscard]] Mode best_mode() const noexcept;
        [[nodiscard]] bool is_hdmi() const noexcept { return m_hdmi; }
        [[nodiscard]] uint8_t extension_count() const noexcept { return m_extensions; }

    private:
        DisplayInfo m_display{};
        Mode m_base_timing{}, m_cta_timing{}, m_cta_video{}, m_cta_native{}, m_established{}, m_standard{};
        uint8_t m_extensions{};
        bool m_hdmi{};
    };
}

#endif
