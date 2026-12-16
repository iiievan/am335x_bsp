#ifndef AM335X_HAL_USB_TUSB_DCD_AM335X_HPP_
#define AM335X_HAL_USB_TUSB_DCD_AM335X_HPP_

#include <cstddef>
#include <cstdint>

#include "hal/USB/UsbTypes.hpp"

namespace HAL::USB {

// Companion telemetry API for the AM335x TinyUSB Device Controller Driver
// (implemented in tusb_dcd_am335x.cpp).
class TinyUsbDevice final {
   public:
    struct Stats {
        uint32_t irq_count = 0;
        uint32_t bus_resets = 0;
        uint32_t setup_packets = 0;
        uint32_t bus_disconnects = 0;
        uint32_t bus_suspends = 0;
        uint32_t bus_resumes = 0;
        uint32_t xfer_completed = 0;
        uint32_t xfer_errors = 0;
        uint32_t fifo_used_bytes = 0;
        Speed speed = Speed::kUnknown;
        bool connected = false;
        bool suspended = false;
        uint8_t address = 0;
    };

    struct EpDebug {
        uint16_t txcsr = 0;
        uint16_t rxcsr = 0;
        uint16_t rxcount = 0;
        uint8_t devctl = 0;
        uint8_t power = 0;
        uint16_t frame = 0;
        uint16_t rx_dpb_disable = 0;
        uint32_t irq_raw1 = 0;
        uint16_t intrtxe = 0;
        uint16_t intrrxe = 0;
        uint32_t irq_en0 = 0;
        uint32_t irq_raw0 = 0;
        uint16_t in_xferred = 0;
        uint16_t in_total = 0;
        uint16_t out_xferred = 0;
        uint16_t out_total = 0;
        bool in_active = false;
        bool out_active = false;
        bool rx_consumed = false;
        uint32_t rx_parked = 0;
        uint32_t rx_released = 0;
        uint32_t rx_overflows = 0;
        uint32_t rx_unexpected_release = 0;
        // MSC/Bulk flight-recorder counters for this endpoint
        uint32_t rx_packets = 0;
        uint32_t rx_deferred_holds = 0;
        uint32_t rx_task_drains = 0;
        uint32_t rx_short_pkts = 0;
        uint32_t rx_spurious_irqs = 0;
        uint32_t last_cbw_len = 0;
        uint32_t last_cbw_lba = 0;
        uint16_t last_cbw_blocks = 0;
        uint8_t last_cbw_cmd = 0;
        uint8_t last_cbw_dir = 0;
        uint32_t cbw_out_bytes = 0;
    };

    enum class TraceKind : uint8_t {
        kNone = 0,
        kArmOut,
        kArmIn,
        kTaskDrain,
        kIsrRx,
        kIsrRxHold,
        kIsrRxEmpty,
        kIsrTx,
        kDoneOut,
        kDoneIn,
        kCbw,
        kRxPark,
        kRxRelease,
        kRxError,
    };

    struct TraceEntry {
        uint32_t time_ms = 0;
        TraceKind kind = TraceKind::kNone;
        uint8_t epn = 0;
        uint16_t csr = 0;
        uint16_t count = 0;
        uint16_t xferred = 0;
        uint16_t total = 0;
    };

    static constexpr size_t kTraceCapacity = 16;

    TinyUsbDevice() = delete;

    [[nodiscard]] static Stats GetStats(PortId port) noexcept;
    [[nodiscard]] static EpDebug GetEpDebug(PortId port, uint8_t epn) noexcept;
    [[nodiscard]] static size_t CopyRecentTrace(PortId port,
                                                TraceEntry* out,
                                                size_t max_entries) noexcept;
    [[nodiscard]] static const char* TraceKindName(TraceKind kind) noexcept;
};

}  // namespace HAL::USB

#endif  // AM335X_HAL_USB_TUSB_DCD_AM335X_HPP_
