#ifndef AM335X_HAL_SPI_HPP
#define AM335X_HAL_SPI_HPP

#include <cstddef>
#include <cstdint>

#include "regs/MCSPI.hpp"

namespace HAL::SPI {

enum class Status : uint8_t {
    Ok,
    InvalidArgument,
    NotInitialized,
    ClockTimeout,
    ResetTimeout,
    Timeout,
};

enum class Mode : uint8_t {
    Mode0 = 0u,  // CPOL=0, CPHA=0 (sample on rising edge)
    Mode1 = 1u,  // CPOL=0, CPHA=1 (sample on falling edge)
    Mode2 = 2u,  // CPOL=1, CPHA=0
    Mode3 = 3u,  // CPOL=1, CPHA=1
};

// Selects which McSPI data pin (D0 or D1) drives MOSI.
// On RepliClay v1.0, SPI1_MOSI is routed to P9.30 (SPI1_D1).
enum class DataLine : uint8_t {
    D0 = 0u,
    D1 = 1u,
};

struct ClockDivider {
    uint8_t clkd = 0u;    // Low 4 bits (MCSPI_CHCONF.CLKD)
    uint8_t extclk = 0u;  // High 8 bits (MCSPI_CHCTRL.EXTCLK)
    uint32_t actual_hz = 0u;
};

struct Config {
    uint8_t channel = 1u;               // McSPI channel (0..3); RepliClay uses CS1 -> channel 1
    uint32_t clock_hz = 1'000'000u;     // Target SCLK frequency (48 MHz / N, N = 1..4096)
    Mode mode = Mode::Mode0;            // SN74AHC595 latches data on rising SCLK edge
    DataLine mosi_line = DataLine::D1;  // RepliClay P9.30 = SPI1_D1
    bool cs_active_low = true;          // EPOL=1: CS goes LOW during transfer, HIGH latches 595 RCLK
    bool enable_module_clock = true;    // Enable PRCM SPI0/SPI1 clock inside Init()
    uint32_t func_clock_hz = REGS::MCSPI::kFunctionalClockHz;
};

[[nodiscard]] const char* status_name(Status status) noexcept;

class Master final {
   public:
    using Clock = uint32_t (*)() noexcept;

    explicit Master(uintptr_t base, Clock now_ms = nullptr) noexcept;
    Master(const Master&) = delete;
    Master& operator=(const Master&) = delete;

    // Configure board pinmux (e.g. AM335x_CONTROL_MODULE->SPI1_repliclay_pin_mux_setup())
    // before calling Init().
    [[nodiscard]] Status Init(const Config& cfg) noexcept;
    [[nodiscard]] Status Init() noexcept { return Init(Config{}); }

    // Full-duplex or TX-only 8-bit transfer with CS held asserted across the entire frame.
    // When rx == nullptr, runs in TX-only mode (useful for shift registers with no MISO line).
    [[nodiscard]] Status Transfer(const uint8_t* tx,
                                  uint8_t* rx,
                                  size_t len,
                                  uint32_t timeout_ms = 50u) noexcept;

    [[nodiscard]] Status Write(const uint8_t* tx,
                               size_t len,
                               uint32_t timeout_ms = 50u) noexcept {
        return Transfer(tx, nullptr, len, timeout_ms);
    }

    [[nodiscard]] bool IsInitialized() const noexcept { return initialized_; }
    [[nodiscard]] uint32_t ActualClockHz() const noexcept { return actual_clock_hz_; }
    [[nodiscard]] uint8_t Channel() const noexcept { return channel_; }

    // Computes 12-bit linear divider (CLKG=1): SCLK = func_clock_hz / (1 + (EXTCLK<<4 | CLKD)).
    // Rounds divider UP and saturates at /4096. Init rejects slower requests.
    [[nodiscard]] static constexpr ClockDivider ComputeClockDivider(
        uint32_t target_hz,
        uint32_t func_clock_hz = REGS::MCSPI::kFunctionalClockHz) noexcept {
        if (target_hz == 0u || func_clock_hz == 0u) {
            return ClockDivider{0x0Fu, 0xFFu, func_clock_hz / 4096u};
        }
        uint32_t div = 1u + (func_clock_hz - 1u) / target_hz;  // ceiling
        if (div < 1u) {
            div = 1u;
        }
        if (div > 4096u) {
            div = 4096u;
        }
        const uint32_t ratio_minus_1 = div - 1u;
        return ClockDivider{
            static_cast<uint8_t>(ratio_minus_1 & 0x0Fu),
            static_cast<uint8_t>((ratio_minus_1 >> 4) & 0xFFu),
            func_clock_hz / div,
        };
    }

   private:
    [[nodiscard]] bool EnablePeripheralClock() noexcept;
    [[nodiscard]] bool WaitBitSet(volatile const uint32_t& reg,
                                  uint32_t mask,
                                  uint32_t timeout_ms) const noexcept;

    REGS::MCSPI::AM335x_MCSPI_Type* regs_;
    Clock now_ms_;
    uint8_t instance_ = 0u;
    uint8_t channel_ = 0u;
    bool initialized_ = false;
    uint32_t actual_clock_hz_ = 0u;
    uint32_t base_chconf_ = 0u;
    uint32_t base_chctrl_extclk_ = 0u;
};

}  // namespace HAL::SPI

#endif  // AM335X_HAL_SPI_HPP
