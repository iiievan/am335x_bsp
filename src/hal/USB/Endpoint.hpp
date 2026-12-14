#ifndef AM335X_HAL_USB_ENDPOINT_HPP_
#define AM335X_HAL_USB_ENDPOINT_HPP_

#include <cstddef>
#include <cstdint>

#include "hal/USB/FifoAllocator.hpp"
#include "hal/USB/UsbTypes.hpp"

namespace HAL::USB {

// Host-mode pipe configuration for local endpoints EP1..EP15.
struct HostEndpointConfig {
    uint8_t device_address = 0;
    uint8_t target_ep = 0;  // Target endpoint number (1..15) without direction bit.
    Direction direction = Direction::kIn;
    TransferType type = TransferType::kInterrupt;
    Speed speed = Speed::kFull;
    uint16_t max_packet = 0;
    uint8_t interval = 0;
    uint8_t hub_address = 0;
    uint8_t hub_port = 0;
    bool multi_tt = false;
    bool double_buffered = false;
};

// Universal MUSB endpoint abstraction covering EP0 and EP1..EP15.
// - EP0 uses the fixed 64-byte FIFO with explicit DMB/DSB barriers around FIFO and CSR0 commits.
// - EP1..15 allocate FIFO RAM via FifoAllocator (full 32 KiB) and expose uniform PIO read/write.
// - Designed so Stage 6 CPPI 4.1 DMA can bind a CppiChannel to EP1..15 while EP0 stays PIO.
class Endpoint final {
   public:
    Endpoint() noexcept = default;
    explicit Endpoint(REGS::USB::AM335x_MUSB_HOST_Type& host_core, uint8_t local_ep) noexcept
        : core_(&host_core),
          local_ep_(local_ep) {}

    void Bind(REGS::USB::AM335x_MUSB_HOST_Type& host_core, uint8_t local_ep) noexcept {
        core_ = &host_core;
        local_ep_ = local_ep;
        configured_ = false;
        fifo_alloc_ = {};
        max_packet_ = 0;
        dma_channel_ = nullptr;
    }

    [[nodiscard]] bool is_bound() const noexcept { return core_ != nullptr && local_ep_ <= 15u; }
    [[nodiscard]] bool is_ep0() const noexcept { return local_ep_ == 0u; }
    [[nodiscard]] uint8_t local_ep() const noexcept { return local_ep_; }
    [[nodiscard]] bool is_configured() const noexcept { return configured_; }
    [[nodiscard]] uint16_t max_packet() const noexcept { return max_packet_; }
    [[nodiscard]] Direction direction() const noexcept { return direction_; }
    [[nodiscard]] const FifoAllocation& fifo_allocation() const noexcept { return fifo_alloc_; }

    // Future Stage 6 hook: attach a CPPI 4.1 DMA channel (always false for EP0).
    [[nodiscard]] bool has_dma() const noexcept { return !is_ep0() && dma_channel_ != nullptr; }

    // Configures EP0 for Host control transfers.
    bool ConfigureHostEp0(Speed speed,
                          uint8_t device_address = 0,
                          uint8_t hub_address = 0,
                          uint8_t hub_port = 0,
                          bool multi_tt = false,
                          uint8_t nak_limit = 0) noexcept;

    // Updates EP0 target function address (and optional hub routing) after SET_ADDRESS.
    void SetHostEp0Target(uint8_t device_address,
                          uint8_t hub_address = 0,
                          uint8_t hub_port = 0,
                          bool multi_tt = false) noexcept;

    // Configures EP1..EP15 for Host transfers (Interrupt, Bulk, Isochronous) and allocates FIFO.
    [[nodiscard]] bool ConfigureHostPipe(FifoAllocator& allocator,
                                         const HostEndpointConfig& config) noexcept;

    // Flushes pending packet(s) from this endpoint's FIFO (handles both EP0 and EP1..15).
    void FlushHost() noexcept;

    // Resets endpoint registers, flushes FIFO and optionally returns FIFO slice to allocator.
    void ResetHost(FifoAllocator* allocator = nullptr) noexcept;

    // Alignment-safe PIO FIFO writes/reads (32-bit word bulk + 16-bit/8-bit tail).
    // Always applies explicit DSB on EP0 and DMB on EP1..15 for cache/MMIO ordering.
    void WriteFifo(const uint8_t* data, size_t length) noexcept;
    void ReadFifo(uint8_t* data, size_t length) noexcept;
    void WriteSetup(const SetupPacket& setup) noexcept;

    // Register helpers with explicit ordering barriers on CSR0 / CSR writes.
    [[nodiscard]] uint16_t ReadCsr0() const noexcept;
    void WriteCsr0(uint16_t value) noexcept;
    [[nodiscard]] uint8_t ReadCount0() const noexcept;

    [[nodiscard]] uint16_t ReadTxCsr() const noexcept;
    void WriteTxCsr(uint16_t value) noexcept;
    [[nodiscard]] uint16_t ReadRxCsr() const noexcept;
    void WriteRxCsr(uint16_t value) noexcept;
    [[nodiscard]] uint16_t ReadRxCount() const noexcept;

   private:
    REGS::USB::AM335x_MUSB_HOST_Type* core_ = nullptr;
    uint8_t local_ep_ = 0;
    bool configured_ = false;
    Direction direction_ = Direction::kIn;
    TransferType type_ = TransferType::kControl;
    uint16_t max_packet_ = 0;
    FifoAllocation fifo_alloc_{};
    void* dma_channel_ = nullptr;  // Reserved for Stage 6 CppiChannel binding.
};

}  // namespace HAL::USB

#endif  // AM335X_HAL_USB_ENDPOINT_HPP_
