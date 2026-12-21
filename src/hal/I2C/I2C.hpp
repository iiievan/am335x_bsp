#ifndef AM335X_HAL_I2C_HPP
#define AM335X_HAL_I2C_HPP

#include "regs/I2C.hpp"

namespace HAL::I2C {
enum class Speed : uint32_t { Standard = 100'000, Fast = 400'000 };

enum class Status : uint8_t {
    Ok,
    Pending,
    InvalidArgument,
    InUse,
    NotInitialized,
    InterruptsDisabled,
    ClockTimeout,
    ResetTimeout,
    BusBusy,
    Nack,
    ArbitrationLost,
    AccessError,
    ReceiveOverrun,
    TransmitUnderflow,
    ShortTransfer,
    Timeout
};

struct Result {
    Status status;
    uint32_t irq_status = 0;
    // Count DATA accesses and record only FIFO events actually serviced.
    uint16_t tx_bytes = 0;
    uint16_t rx_bytes = 0;
    uint32_t fifo_events = 0;
};

[[nodiscard]] const char* status_name(Status status) noexcept;

class Master final {
   public:
    using Clock = uint32_t (*)() noexcept;

    explicit Master(uintptr_t base) noexcept;
    ~Master() noexcept;
    Master(const Master&) = delete;
    Master& operator=(const Master&) = delete;

    // Configure the board's pinmux and initialize INTC before calling init.
    // The I2C functional clock must be 48 MHz.
    [[nodiscard]] Status init(Speed speed = Speed::Standard, unsigned fifo_threshold = 1) noexcept;

    // Buffers remain owned by the caller until poll returns a terminal status.
    // A TX+RX request sends a repeated START with no STOP between phases.
    // start and poll are called from the same foreground owner. now_ms wraps naturally.
    // Explicit opt-in for devices wired to reserved addresses. Never used by bus scans.
    enum class AddressPolicy : uint8_t { Standard, Device7F, GeneralCallReset };
    static constexpr bool AllowsAddress(uint8_t addr, AddressPolicy policy) noexcept {
        if (policy == AddressPolicy::Device7F) return addr == 0x7Fu;
        if (policy == AddressPolicy::GeneralCallReset) return addr == 0u;
        return addr >= 0x08u && addr <= 0x77u;
    }

    [[nodiscard]] Status start(uint8_t address,
                               const uint8_t* tx,
                               size_t tx_len,
                               uint8_t* rx,
                               size_t rx_len,
                               uint32_t now_ms,
                               uint32_t timeout_ms = 50,
                               AddressPolicy policy = AddressPolicy::Standard) noexcept;
    [[nodiscard]] Result poll(uint32_t now_ms) noexcept;

    // Blocking convenience wrapper. The monotonic clock and CPU IRQs must be running.
    [[nodiscard]] Result transfer(uint8_t address,
                                  const uint8_t* tx,
                                  size_t tx_len,
                                  uint8_t* rx,
                                  size_t rx_len,
                                  Clock now_ms,
                                  uint32_t timeout_ms = 50,
                               AddressPolicy policy = AddressPolicy::Standard) noexcept;

    // Called by the three AINTC handlers.
    static void dispatch(unsigned instance) noexcept;

   private:
    enum class Phase : uint8_t { Idle, Transmit, Receive, Stop, Recover };

    [[nodiscard]] bool reset_controller() noexcept;
    void start_phase(Phase phase) noexcept;
    void on_interrupt() noexcept;
    void finish_phase(Status status, Phase phase) noexcept;

    REGS::I2C::AM335x_I2C_Type* m_regs;
    const unsigned m_instance;
    bool m_initialized = false;
    Speed m_speed = Speed::Standard;
    unsigned m_threshold = 1;
    bool m_rx_ardy = false;
    Phase m_phase = Phase::Idle;
    Result m_result{Status::NotInitialized};
    const uint8_t* m_tx = nullptr;
    uint8_t* m_rx = nullptr;
    size_t m_tx_remaining = 0;
    size_t m_rx_remaining = 0;
    uint32_t m_started_at = 0;
    uint32_t m_timeout_ms = 0;
};
}  // namespace HAL::I2C

#endif
