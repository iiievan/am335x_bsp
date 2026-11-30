#include "Tda19988.hpp"

namespace HAL::VIDEO
{
    namespace
    {
        // The CEC endpoint has an unpaged register map. The HDMI endpoint
        // selects a register page by writing to CURPAGE (0xFF).
        constexpr uint8_t cec_address = 0x34, hdmi_address = 0x70;
        constexpr uint8_t cec_hpd_level = 0xFE, cec_enable = 0xFF, cec_clock_control = 0xFB;
        constexpr uint8_t cec_irq_enable = 0xFC, cec_irq_status = 0xFD;
        constexpr uint8_t cec_hpd = 1u << 1, cec_rx_sense = 1u << 0;
        constexpr uint8_t enable_hpd_receiver = 1u << 2, enable_hdmi_core = 1u << 1;

        constexpr uint16_t version_low = 0x0000, version_high = 0x0002, main_control = 0x0001;
        constexpr uint16_t soft_reset = 0x000A, ddc_disable = 0x000B;
        constexpr uint16_t feature_power_down = 0x000E, flags_int2 = 0x0011;
        constexpr uint16_t video_enable0 = 0x0018, vip_control0 = 0x0020, vip_sync = 0x0023;
        constexpr uint16_t video_mux = 0x0027, matrix_control = 0x0080, video_format = 0x00A0;
        constexpr uint16_t reference_pixel = 0x00A1, timing_commit = 0x00CA, timing_control = 0x00CB;
        constexpr uint16_t enable_space = 0x00D6, filter_control0 = 0x00E4;
        constexpr uint16_t repeat_control = 0x00F0;
        constexpr uint16_t pll_serial1 = 0x0200, pll_serial2 = 0x0201;
        constexpr uint16_t clock_select = 0x0211, analog_control = 0x0212;
        constexpr uint16_t edid_data = 0x0900, edid_control = 0x09FA, ddc_address = 0x09FB;
        constexpr uint16_t avi_data = 0x1040, audio_control = 0x1100, encoder_control = 0x110D;
        constexpr uint16_t infoframe_enable = 0x110F, ddc_clock = 0x129A, tx_power = 0x129B;
        constexpr uint16_t tmds_control = 0x12B8;

        constexpr uint8_t edid_complete = 1u << 1, edid_ram_power_down = 1u << 1;
        constexpr uint8_t tmds_hdmi_mode = 1u << 1, avi_packet_enable = 1u << 2;
    }

    bool Tda19988::transfer(uint8_t address, uint16_t reg, const uint8_t* tx, size_t tx_len,
                           uint8_t* rx, size_t rx_len) noexcept
    {
        m_last_address = address;
        m_last_register = reg;
        m_result = m_bus.transfer(address, tx, tx_len, rx, rx_len, m_now_ms);
        if (m_result.status == I2C::Status::Ok)
            return true;
        m_page = 0x100;
        return false;
    }

    bool Tda19988::select_page(uint16_t reg) noexcept
    {
        const uint8_t page = static_cast<uint8_t>(reg >> 8);
        if (m_page != page)
        {
            const uint8_t command[]{0xFF, page};
            if (!transfer(hdmi_address, reg, command, sizeof(command)))
                return false;
            m_page = page;
        }
        return true;
    }

    bool Tda19988::read(uint16_t reg, uint8_t* data, size_t size) noexcept
    {
        const auto index = static_cast<uint8_t>(reg);
        return select_page(reg) && transfer(hdmi_address, reg, &index, 1, data, size);
    }

    bool Tda19988::write(uint16_t reg, uint8_t value) noexcept
    {
        const uint8_t bytes[]{static_cast<uint8_t>(reg), value};
        return select_page(reg) && transfer(hdmi_address, reg, bytes, sizeof(bytes));
    }

    bool Tda19988::write_range(uint16_t reg, const uint8_t* data, size_t size) noexcept
    {
        uint8_t bytes[41]; // Largest payload is the 20 packed timing words.
        if (size >= sizeof(bytes))
            return false;
        bytes[0] = static_cast<uint8_t>(reg);
        for (size_t i = 0; i < size; ++i)
            bytes[i + 1] = data[i];
        return select_page(reg) && transfer(hdmi_address, reg, bytes, size + 1);
    }

    bool Tda19988::update(uint16_t reg, uint8_t clear, uint8_t set) noexcept
    {
        uint8_t value = 0;
        return read(reg, &value) && write(reg, (value & ~clear) | set);
    }

    void Tda19988::delay(uint32_t ms) const noexcept
    {
        const auto before = m_now_ms();
        while (m_now_ms() - before < ms)
            __asm__ volatile("nop");
    }

    Tda19988::Status Tda19988::init() noexcept
    {
        m_ready = false;
        m_page = 0x100;
        m_revision = 0;
        if (m_now_ms == nullptr)
            return Status::NotReady;
        if (!transfer(cec_address, cec_enable, &cec_enable, 1, &m_initial_enable, 1))
            return Status::BusError;

        const uint8_t wake[]{cec_enable, enable_hpd_receiver | enable_hdmi_core};
        if (!transfer(cec_address, cec_enable, wake, sizeof(wake)))
            return Status::BusError;
        delay(10);

        // Reset the audio FIFO and DDC engine, then pulse the HDMI core reset.
        if (!write(soft_reset, 0x03))
            return Status::BusError;
        delay(50);
        if (!write(soft_reset, 0))
            return Status::BusError;
        delay(50);
        if (!update(main_control, 0, 0x01) || !update(main_control, 0x01, 0))
            return Status::BusError;
        m_page = 0x100;

        uint8_t low = 0, high = 0;
        if (!read(version_low, &low) || !read(version_high, &high))
            return Status::BusError;
        m_revision = (uint16_t(high) << 8) | low;
        if ((m_revision & 0xFFCFu) != 0x0301u)
            return Status::WrongChip;

        // Initialize the serializer and its reference clock before using DDC.
        static constexpr uint8_t pll[]{0, 1, 0, 0, 0, 0, 0x10, 0xFA, 0, 0x5B, 0};
        const uint8_t cec_clock[]{cec_clock_control, 0x82};
        const uint8_t mask_cec_irq[]{cec_irq_enable, 0};
        uint8_t stale = 0;
        if (!write_range(pll_serial1, pll, sizeof(pll)) || !write(clock_select, 0x09) ||
            !write(ddc_disable, 0) || !write(ddc_clock, 39) ||
            !transfer(cec_address, cec_clock_control, cec_clock, sizeof(cec_clock)) ||
            !transfer(cec_address, cec_irq_enable, mask_cec_irq, sizeof(mask_cec_irq)) ||
            !transfer(cec_address, cec_irq_status, &cec_irq_status, 1, &stale, 1) ||
            !read(flags_int2, &stale) || !write(flags_int2, edid_complete))
            return Status::BusError;

        // Leave video input ports disabled while the display mode is determined.
        constexpr uint8_t disabled[]{0, 0, 0};
        if (!write_range(video_enable0, disabled, sizeof(disabled)))
            return Status::BusError;
        m_ready = true;
        return Status::Ok;
    }

    Tda19988::Status Tda19988::connection(bool& hpd, bool& rx_sense) noexcept
    {
        if (!m_ready)
            return Status::NotReady;
        uint8_t level = 0;
        if (!transfer(cec_address, cec_hpd_level, &cec_hpd_level, 1, &level, 1))
            return Status::BusError;
        hpd = (level & cec_hpd) != 0;
        rx_sense = (level & cec_rx_sense) != 0;
        return Status::Ok;
    }

    Tda19988::Status Tda19988::read_edid(uint8_t block, uint8_t (&data)[Edid::block_size]) noexcept
    {
        if (!m_ready)
            return Status::NotReady;
        uint8_t power = 0;
        if (!read(tx_power, &power) || !write(tx_power, power & ~edid_ram_power_down))
            return Status::BusError;

        const auto result = [&]() noexcept {
            const uint8_t ddc_request[] = {0xA0, uint8_t((block & 1u) * 128u), 0x60, uint8_t(block / 2u)};
            uint8_t flags = 0;
            if (!write_range(ddc_address, ddc_request, sizeof(ddc_request)) ||
                !read(flags_int2, &flags) ||
                !write(edid_control, 1) || !write(edid_control, 0))
                return Status::BusError;

            const auto before = m_now_ms();
            do
            {
                delay(1);
                if (!read(flags_int2, &flags))
                    return Status::BusError;
                if (flags & edid_complete)
                    return read(edid_data, data, Edid::block_size) ? Status::Ok : Status::BusError;
            } while (m_now_ms() - before < 120);
            return Status::EdidTimeout;
        }();

        const auto bus_error = m_result;
        const auto failed_register = m_last_register;
        const auto failed_address = m_last_address;
        const bool restored = write(tx_power, power);
        if (result == Status::BusError)
        {
            m_result = bus_error;
            m_last_register = failed_register;
            m_last_address = failed_address;
            return result;
        }
        return restored ? result : Status::BusError;
    }

    bool Tda19988::avi_infoframe(uint8_t vic) noexcept
    {
        // Header (type, version, length), checksum, then 13 AVI data bytes.
        uint8_t frame[17]{0x82, 2, 13};
        if (vic != 0)
        {
            const bool wide = vic == 3 || vic == 4 || vic == 18 || vic == 19;
            frame[5] = wide ? 0x20 : 0x10; // Picture aspect ratio.
        }
        frame[7] = vic;
        uint8_t sum = 0;
        for (uint8_t byte : frame)
            sum += byte;
        frame[3] = uint8_t(0u - sum);
        return write_range(avi_data, frame, sizeof(frame)) &&
               write(infoframe_enable, avi_packet_enable);
    }

    Tda19988::Status Tda19988::start_video(const Mode& mode, bool hdmi) noexcept
    {
        if (!m_ready)
            return Status::NotReady;
        if (!supported(mode))
            return Status::InvalidMode;

        constexpr uint8_t disabled[]{0, 0, 0};
        if (!write_range(video_enable0, disabled, sizeof(disabled)) ||
            !write(audio_control, 0x01) || !write(infoframe_enable, 0) ||
            !write(timing_control, 0x40) || !update(tmds_control, tmds_hdmi_mode, 0) ||
            !write(encoder_control, 0))
            return Status::BusError;

        // RGB input without clock repetition. Pick the serializer range from
        // the TMDS clock, and use the normal TDA19988 serializer bias.
        const uint8_t divider = mode.clock_khz >= 80'000 ? 0 : (mode.clock_khz >= 40'000 ? 1 : 2);
        const uint8_t filters[]{0, 0};
        constexpr uint8_t straight_ports[]{0x23, 0x01, 0x45};
        if (!write(pll_serial2, divider) || !write(analog_control, 0x09) ||
            !write(video_mux, 0x24) || !write_range(vip_control0, straight_ports, sizeof(straight_ports)) ||
            !write(vip_sync + 1, 0) || !write(vip_sync + 2, 0) || !write(repeat_control, 0) ||
            !write_range(filter_control0, filters, sizeof(filters)) ||
            !write(feature_power_down, 0x03) || !write(matrix_control, 0x05))
            return Status::BusError;

        // The encoder anchors its counters to input sync. RGB needs a
        // three-pixel pipeline offset and the active area ends at the totals.
        const uint16_t words[] = {
            uint16_t(mode.h_front + 3), uint16_t(mode.v_front + 1), mode.h_total(), mode.v_total(),
            mode.v_front, mode.h_front, uint16_t(mode.v_front + mode.v_sync), mode.h_front,
            0, 0, 0, 0, // Field 2 is unused in progressive modes.
            mode.h_front, uint16_t(mode.h_front + mode.h_sync),
            uint16_t(mode.v_blank() - 1), uint16_t(mode.v_total() - 1), 0, 0,
            mode.h_blank(), mode.h_total()
        };
        uint8_t timing[sizeof(words)];
        for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); ++i)
        {
            timing[2 * i] = words[i] >> 8;
            timing[2 * i + 1] = words[i] & 0xFFu;
        }

        const uint8_t in_sync = 0x20 | (mode.h_positive ? 0 : 0x02) | (mode.v_positive ? 0 : 0x04);
        const uint8_t out_sync = 0x04 | (mode.h_positive ? 0 : 0x01) | (mode.v_positive ? 0 : 0x02);
        if (!write(vip_sync, in_sync) || !write(video_format, 0) ||
            !write_range(reference_pixel, timing, sizeof(timing)) ||
            !write(enable_space, 0) || !write(timing_control, 0x40 | out_sync) ||
            !write(timing_commit, 0))
            return Status::BusError;
        if (hdmi && (!write(timing_control, out_sync) || !write(encoder_control, 0x04) ||
                     !update(tmds_control, 0, tmds_hdmi_mode) || !avi_infoframe(mode.vic)))
            return Status::BusError;

        constexpr uint8_t enabled[]{0xFF, 0xFF, 0xFF};
        return write_range(video_enable0, enabled, sizeof(enabled)) ? Status::Ok : Status::BusError;
    }

    const char* status_name(Tda19988::Status status) noexcept
    {
        switch (status)
        {
            case Tda19988::Status::Ok: return "OK";
            case Tda19988::Status::BusError: return "I2C_ERROR";
            case Tda19988::Status::WrongChip: return "WRONG_CHIP";
            case Tda19988::Status::EdidTimeout: return "EDID_TIMEOUT";
            case Tda19988::Status::InvalidMode: return "INVALID_MODE";
            case Tda19988::Status::NotReady: return "NOT_READY";
        }
        return "UNKNOWN";
    }
}
