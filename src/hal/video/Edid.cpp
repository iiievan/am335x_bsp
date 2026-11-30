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

        Mode detailed_timing(const uint8_t* dtd) noexcept
        {
            // EDID detailed timings pack the upper bits in separate bytes.
            // Only progressive digital separate-sync timings fit this pipeline.
            const unsigned flags = dtd[17];
            if ((flags & 0x80u) || (flags & 0x18u) != 0x18u || (flags & 0x61u) >= 0x20u)
                return {};

            Mode mode{};
            mode.clock_khz = (dtd[0] | (unsigned(dtd[1]) << 8)) * 10u;
            mode.width = dtd[2] | ((dtd[4] & 0xF0u) << 4);
            mode.height = dtd[5] | ((dtd[7] & 0xF0u) << 4);
            const unsigned h_blank = dtd[3] | ((dtd[4] & 0x0Fu) << 8);
            const unsigned v_blank = dtd[6] | ((dtd[7] & 0x0Fu) << 8);
            mode.h_front = dtd[8] | ((dtd[11] & 0xC0u) << 2);
            mode.h_sync = dtd[9] | ((dtd[11] & 0x30u) << 4);
            mode.v_front = (dtd[10] >> 4) | ((dtd[11] & 0x0Cu) << 2);
            mode.v_sync = (dtd[10] & 0x0Fu) | ((dtd[11] & 0x03u) << 4);
            const unsigned h_pulse_end = mode.h_front + mode.h_sync;
            const unsigned v_pulse_end = mode.v_front + mode.v_sync;
            if (h_blank < h_pulse_end || v_blank < v_pulse_end || dtd[15] != 0 || dtd[16] != 0)
                return {};
            mode.h_back = h_blank - h_pulse_end;
            mode.v_back = v_blank - v_pulse_end;
            mode.h_positive = (flags & 0x02u) != 0;
            mode.v_positive = (flags & 0x04u) != 0;
            return supported(mode) ? mode : Mode{};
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

    bool Edid::accept_base(const uint8_t (&block)[block_size]) noexcept
    {
        constexpr uint8_t signature[]{0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
        *this = {};
        if (!checksum_ok(block) || block[18] != 1)
            return false;
        for (unsigned i = 0; i < sizeof(signature); ++i)
            if (block[i] != signature[i])
                return false;

        m_extensions = block[126];
        for (unsigned offset = 54; offset + 18 <= 126; offset += 18)
        {
            m_base_timing = detailed_timing(block + offset);
            if (m_base_timing.clock_khz)
                break;
        }
        if (block[36] & 0x08)
            m_established = xga_60;
        else if (block[35] & 0x01)
            m_established = svga_60;
        else if (block[35] & 0x20)
            m_established = vga_60;
        return true;
    }

    bool Edid::accept_extension(const uint8_t (&block)[block_size]) noexcept
    {
        if (!checksum_ok(block))
            return false;
        if (block[0] != 0x02 || block[2] == 0)
            return true; // Unknown block type or an empty CTA extension.

        const unsigned dtd_start = block[2];
        if (dtd_start < 4 || dtd_start > 127)
            return false;

        // Keep partial results local until all data-block lengths have been checked.
        Edid candidate = *this;
        if (block[1] >= 3)
        {
            for (unsigned offset = 4; offset < dtd_start;)
            {
                const unsigned header = block[offset++];
                const unsigned length = header & 0x1Fu;
                const unsigned tag = header >> 5;
                if (length > dtd_start - offset)
                    return false;

                if (tag == 2)
                {
                    for (unsigned i = 0; i < length; ++i)
                    {
                        const auto descriptor = block[offset + i];
                        // CTA reserves 129–192 for native VICs 1–64; codes
                        // above this range must not be truncated to 7 bits.
                        if (descriptor > 192)
                            continue;
                        const auto mode = cta_mode(descriptor & 0x7Fu);
                        if (mode.clock_khz == 0)
                            continue;
                        if (candidate.m_cta_video.clock_khz == 0)
                            candidate.m_cta_video = mode;
                        if ((descriptor & 0x80u) && candidate.m_cta_native.clock_khz == 0)
                            candidate.m_cta_native = mode;
                    }
                }
                // HDMI and HDMI Forum vendor identifiers are little-endian.
                if (tag == 3 && length >= 3)
                {
                    const auto* oui = block + offset;
                    candidate.m_hdmi |= (oui[0] == 0x03 && oui[1] == 0x0C && oui[2] == 0x00) ||
                                        (oui[0] == 0xD8 && oui[1] == 0x5D && oui[2] == 0xC4);
                }
                offset += length;
            }
        }
        for (unsigned offset = dtd_start; offset + 18 <= 127 && !candidate.m_cta_timing.clock_khz; offset += 18)
            candidate.m_cta_timing = detailed_timing(block + offset);
        *this = candidate;
        return true;
    }

    Mode Edid::best_mode() const noexcept
    {
        for (const Mode mode : {m_base_timing, m_cta_native, m_cta_timing, m_cta_video, m_established})
            if (mode.clock_khz)
                return mode;
        return {};
    }
}
