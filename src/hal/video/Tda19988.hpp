#ifndef AM335X_HAL_VIDEO_TDA19988_HPP
#define AM335X_HAL_VIDEO_TDA19988_HPP

#include "Edid.hpp"
#include "hal/I2C/I2C.hpp"

namespace HAL::VIDEO
{
    class Tda19988 final
    {
    public:
        enum class Status : uint8_t { Ok, BusError, WrongChip, EdidTimeout, InvalidMode, NotReady };

        Tda19988(I2C::Master& bus, I2C::Master::Clock now_ms) noexcept : m_bus(bus), m_now_ms(now_ms) {}
        Tda19988(const Tda19988&) = delete;
        Tda19988& operator=(const Tda19988&) = delete;

        /// Wake the transmitter, read the silicon ID, and initialize its DDC engine.
        [[nodiscard]] Status init() noexcept;
        [[nodiscard]] Status connection(bool& hpd, bool& rx_sense) noexcept;
        /// Read one 128-byte block through the transmitter's DDC engine.
        [[nodiscard]] Status read_edid(uint8_t block, uint8_t (&data)[Edid::block_size]) noexcept;
        /// Progressive RGB video with the BeagleBone Black's straight input wiring.
        [[nodiscard]] Status start_video(const Mode& mode, bool hdmi) noexcept;

        [[nodiscard]] uint16_t revision() const noexcept { return m_revision; }
        [[nodiscard]] uint8_t initial_enable() const noexcept { return m_initial_enable; }
        [[nodiscard]] I2C::Result last_bus_result() const noexcept { return m_result; }
        [[nodiscard]] uint16_t last_register() const noexcept { return m_last_register; }
        [[nodiscard]] uint8_t last_address() const noexcept { return m_last_address; }

    private:
        bool transfer(uint8_t address, uint16_t reg, const uint8_t* tx, size_t tx_len,
                      uint8_t* rx = nullptr, size_t rx_len = 0) noexcept;
        bool select_page(uint16_t reg) noexcept;
        bool read(uint16_t reg, uint8_t* data, size_t size = 1) noexcept;
        bool write(uint16_t reg, uint8_t value) noexcept;
        bool write_range(uint16_t reg, const uint8_t* data, size_t size) noexcept;
        bool update(uint16_t reg, uint8_t clear, uint8_t set) noexcept;
        bool avi_infoframe(uint8_t vic) noexcept;
        void delay(uint32_t ms) const noexcept;

        I2C::Master& m_bus;
        I2C::Master::Clock m_now_ms;
        I2C::Result m_result{I2C::Status::NotInitialized};
        uint16_t m_last_register = 0;
        uint16_t m_page = 0x100;
        uint16_t m_revision = 0;
        uint8_t m_last_address = 0;
        uint8_t m_initial_enable = 0;
        bool m_ready = false;
    };

    [[nodiscard]] const char* status_name(Tda19988::Status status) noexcept;
}

#endif
