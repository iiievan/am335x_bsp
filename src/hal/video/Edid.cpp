#include "Edid.hpp"
#include <initializer_list>

namespace HAL::VIDEO
{
    namespace
    {
        bool checksum_ok(const uint8_t (&block)[Edid::block_size]) noexcept
        {
            unsigned sum = 0;
            for (auto byte : block)
                sum += byte;
            return (sum & 0xFFu) == 0;
        }

        uint16_t little16(const uint8_t* data) noexcept
        {
            return data[0] | (uint16_t(data[1]) << 8);
        }

        Edid::DetailedTiming detailed_timing(const uint8_t* dtd) noexcept
        {
            Edid::DetailedTiming timing{};
            auto& mode = timing.mode;
            timing.flags = dtd[17];
            timing.width_mm = dtd[12] | ((dtd[14] & 0xF0u) << 4);
            timing.height_mm = dtd[13] | ((dtd[14] & 0x0Fu) << 8);
            timing.h_border = dtd[15];
            timing.v_border = dtd[16];
            mode.clock_khz = little16(dtd) * 10u;
            mode.width = dtd[2] | ((dtd[4] & 0xF0u) << 4);
            mode.height = dtd[5] | ((dtd[7] & 0xF0u) << 4);
            const unsigned h_blank = dtd[3] | ((dtd[4] & 0x0Fu) << 8);
            const unsigned v_blank = dtd[6] | ((dtd[7] & 0x0Fu) << 8);
            mode.h_front = dtd[8] | ((dtd[11] & 0xC0u) << 2);
            mode.h_sync = dtd[9] | ((dtd[11] & 0x30u) << 4);
            mode.v_front = (dtd[10] >> 4) | ((dtd[11] & 0x0Cu) << 2);
            mode.v_sync = (dtd[10] & 0x0Fu) | ((dtd[11] & 0x03u) << 4);
            const unsigned h_sync_end = mode.h_front + mode.h_sync;
            const unsigned v_sync_end = mode.v_front + mode.v_sync;
            if (h_blank < h_sync_end || v_blank < v_sync_end)
                return {};
            mode.h_back = h_blank - h_sync_end;
            mode.v_back = v_blank - v_sync_end;
            mode.h_positive = (timing.flags & 0x02u) != 0;
            mode.v_positive = (timing.flags & 0x04u) != 0;
            return timing;
        }

        void monitor_text(char (&out)[14], const uint8_t* data) noexcept
        {
            unsigned size = 0;
            while (size < 13 && data[size] && data[size] != 0x0A)
            {
                const unsigned c = data[size];
                out[size++] = c >= 0x20 && c <= 0x7E ? char(c) : '?';
            }
            while (size && out[size - 1] == ' ')
                --size;
            out[size] = '\0';
        }

        void standard_timing(Edid::DisplayInfo& info, const uint8_t* data) noexcept
        {
            if (data[0] <= 1)
                return; // Includes the 01 01 unused marker.
            constexpr unsigned ratio_w[]{16, 4, 5, 16};
            constexpr unsigned ratio_h[]{10, 3, 4, 9};
            const unsigned aspect = data[1] >> 6;
            const unsigned width = (unsigned(data[0]) + 31) * 8;
            const unsigned height = aspect == 0 && info.revision < 3
                ? width : width * ratio_h[aspect] / ratio_w[aspect];
            info.standard[info.standard_count++] = {uint16_t(width), uint16_t(height),
                                                      uint8_t(60 + (data[1] & 63))};
        }

        Edid::Range range_limits(uint8_t revision, const uint8_t* data) noexcept
        {
            const unsigned offsets = revision >= 4 ? data[4] : 0;
            Edid::Range range{};
            range.min_v_hz = data[5] + ((offsets & 1u) ? 255 : 0);
            range.max_v_hz = data[6] + ((offsets & 2u) ? 255 : 0);
            range.min_h_khz = data[7] + ((offsets & 4u) ? 255 : 0);
            range.max_h_khz = data[8] + ((offsets & 8u) ? 255 : 0);
            range.max_clock_mhz = data[9] == 0xFF ? 0 : data[9] * 10u;
            range.formula = data[10];
            range.present = true;
            return range;
        }

        constexpr Mode vga_60{25'175, 640, 480, 16, 96, 48, 10, 2, 33, false, false, 1};
        constexpr Mode svga_60{40'000, 800, 600, 40, 128, 88, 1, 4, 23, true, true};
        constexpr Mode xga_60{65'000, 1024, 768, 24, 136, 160, 3, 6, 29, false, false};

        Mode cta_mode(uint8_t vic) noexcept
        {
            switch (vic)
            {
                case 1: return vga_60;
                case 2: case 3:
                    return {27'000, 720, 480, 16, 62, 60, 9, 6, 30, false, false, vic};
                case 4:
                    return {74'250, 1280, 720, 110, 40, 220, 5, 5, 20, true, true, vic};
                case 17: case 18:
                    return {27'000, 720, 576, 12, 64, 68, 5, 5, 39, false, false, vic};
                case 19:
                    return {74'250, 1280, 720, 440, 40, 220, 5, 5, 20, true, true, vic};
                default: return {};
            }
        }
    }

    bool Edid::DetailedTiming::usable() const noexcept
    {
        // The parallel RGB path needs progressive digital separate sync and no borders/stereo.
        return !interlaced() && (flags & 0x18u) == 0x18u && (flags & 0x60u) == 0 &&
               h_border == 0 && v_border == 0 && supported(mode);
    }

    Mode Edid::VideoCode::mode() const noexcept { return cta_mode(vic); }

    Edid::VideoCode Edid::CtaDataBlock::video(unsigned index) const noexcept
    {
        if (tag != 2 || index >= length)
            return {};
        const uint8_t code = bytes[index];
        const bool native = code >= 129 && code <= 192;
        return {uint8_t(native ? code - 128 : code), native};
    }

    Edid::AudioCode Edid::CtaDataBlock::audio(unsigned index) const noexcept
    {
        if (tag != 1 || index >= length / 3u)
            return {};
        const auto* sad = bytes + 3 * index;
        return {uint8_t((sad[0] >> 3) & 15u), uint8_t((sad[0] & 7u) + 1u), sad[1], sad[2]};
    }

    uint32_t Edid::CtaDataBlock::oui() const noexcept
    {
        if (tag != 3 || length < 3)
            return 0;
        return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16);
    }

    bool Edid::Extension::next_cta_data(unsigned& offset, CtaDataBlock& data) const noexcept
    {
        if (tag != 2 || revision < 3 || offset < 4 || offset >= m_dtd_start)
            return false;
        const uint8_t header = m_bytes[offset++];
        const auto length = uint8_t(header & 31u);
        if (length > m_dtd_start - offset)
            return false;
        data = {uint8_t(header >> 5), length, m_bytes + offset};
        offset += data.length;
        return true;
    }

    bool Edid::Extension::next_cta_timing(unsigned& offset, DetailedTiming& timing) const noexcept
    {
        if (tag != 2 || m_dtd_start == 0)
            return false;
        if (offset == 0)
            offset = m_dtd_start;
        if (offset < m_dtd_start || offset > 127 - 18 || little16(m_bytes + offset) == 0)
            return false;
        timing = detailed_timing(m_bytes + offset);
        timing.preferred = offset < m_dtd_start + 18u * (flags & 15u);
        offset += 18;
        return true;
    }

    bool Edid::accept_base(const uint8_t (&block)[block_size]) noexcept
    {
        constexpr uint8_t signature[]{0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
        *this = {};
        if (!checksum_ok(block) || block[18] != 1 || block[19] > 4)
            return false;
        for (unsigned i = 0; i < sizeof(signature); ++i)
            if (block[i] != signature[i])
                return false;

        auto& info = m_display;
        const unsigned pnp = (unsigned(block[8]) << 8) | block[9];
        for (unsigned i = 0; i < 3; ++i)
        {
            const unsigned letter = (pnp >> (10 - 5 * i)) & 31u;
            info.manufacturer[i] = letter >= 1 && letter <= 26 ? char('A' + letter - 1) : '?';
        }
        info.product = little16(block + 10);
        info.serial = little16(block + 12) | (uint32_t(little16(block + 14)) << 16);
        info.week = block[16];
        info.year = 1990 + block[17];
        info.revision = block[19];
        info.input = block[20];
        info.width_cm = block[21];
        info.height_cm = block[22];
        info.gamma = block[23];
        info.features = block[24];
        for (unsigned i = 0; i < 8; ++i)
            info.chromaticity[i] = unsigned(block[27 + i]) * 4 +
                                   ((block[25 + i / 4] >> (6 - 2 * (i % 4))) & 3u);
        for (unsigned i = 0; i < 3; ++i)
            info.established[i] = block[35 + i];
        for (unsigned offset = 38; offset < 54; offset += 2)
            standard_timing(info, block + offset);

        for (unsigned offset = 54; offset < 126; offset += 18)
        {
            const auto* dtd = block + offset;
            if (little16(dtd))
            {
                auto timing = detailed_timing(dtd);
                timing.preferred = offset == 54 && ((info.features & 2u) || info.revision >= 4);
                info.detailed[info.detailed_count++] = timing;
                if (!m_base_timing.clock_khz && timing.usable())
                    m_base_timing = timing.mode;
                continue;
            }
            info.descriptor_tags[(offset - 54) / 18] = dtd[3];
            switch (dtd[3])
            {
                case 0xFC: monitor_text(info.name, dtd + 5); break;
                case 0xFF: monitor_text(info.serial_text, dtd + 5); break;
                case 0xFE: monitor_text(info.text, dtd + 5); break;
                case 0xFD: info.range = range_limits(info.revision, dtd); break;
                case 0xFA:
                    for (unsigned entry = 5; entry < 17; entry += 2)
                        standard_timing(info, dtd + entry);
                    break;
            }
        }

        m_extensions = block[126];
        if (block[36] & 0x08)
            m_established = xga_60;
        else if (block[35] & 0x01)
            m_established = svga_60;
        else if (block[35] & 0x20)
            m_established = vga_60;

        // Use exact timings only for known standardized modes. Do not guess porch values.
        for (const auto mode : {xga_60, svga_60, vga_60})
        {
            for (unsigned i = 0; i < info.standard_count && !m_standard.clock_khz; ++i)
            {
                const auto& entry = info.standard[i];
                if (entry.width == mode.width && entry.height == mode.height && entry.refresh_hz == 60)
                    m_standard = mode;
            }
        }
        return true;
    }

    bool Edid::accept_extension(const uint8_t (&block)[block_size], Extension* view) noexcept
    {
        if (view)
            *view = {};
        if (!checksum_ok(block))
            return false;
        Extension decoded{};
        decoded.tag = block[0];
        decoded.revision = block[1];
        decoded.flags = block[3];
        decoded.m_bytes = block;
        if (block[0] == 2)
        {
            const unsigned start = block[2];
            if (start != 0 && (start < 4 || start > 127))
                return false;
            decoded.m_dtd_start = start;
            // Validate the full collection before updating selection or exposing a view.
            if (block[1] >= 3)
                for (unsigned offset = 4; offset < start;)
                {
                    const unsigned length = block[offset++] & 31u;
                    if (length > start - offset)
                        return false;
                    offset += length;
                }

            CtaDataBlock data{};
            for (unsigned offset = 4; decoded.next_cta_data(offset, data);)
            {
                if (data.tag == 2)
                    for (unsigned i = 0; i < data.length; ++i)
                    {
                        const auto code = data.video(i);
                        const auto mode = code.mode();
                        if (!mode.clock_khz)
                            continue;
                        if (!m_cta_video.clock_khz)
                            m_cta_video = mode;
                        if (code.native && !m_cta_native.clock_khz)
                            m_cta_native = mode;
                    }
                if (data.tag == 3 && data.length >= 3)
                    m_hdmi |= data.oui() == 0x000C03 || data.oui() == 0xC45DD8;
                if (data.tag == 7 && data.length >= 3 && data.bytes[0] == 0x79)
                    m_hdmi = true; // HDMI Forum Sink Capability Data Block.
            }
            DetailedTiming timing{};
            for (unsigned offset = 0; !m_cta_timing.clock_khz && decoded.next_cta_timing(offset, timing);)
                if (timing.usable())
                    m_cta_timing = timing.mode;
        }
        if (view)
            *view = decoded;
        return true;
    }

    Mode Edid::best_mode() const noexcept
    {
        for (const auto mode : {m_base_timing, m_cta_native, m_cta_timing, m_cta_video, m_established, m_standard})
            if (mode.clock_khz)
                return mode;
        return {};
    }
}
