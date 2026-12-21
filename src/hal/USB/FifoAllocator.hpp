#ifndef AM335X_HAL_USB_FIFO_ALLOCATOR_HPP_
#define AM335X_HAL_USB_FIFO_ALLOCATOR_HPP_

#include <cstddef>
#include <cstdint>

#include "regs/USB.hpp"

namespace HAL::USB {

// Describes one allocated slice inside a controller's 32 KiB MUSB FIFO RAM.
struct FifoAllocation {
    uint16_t start_block = 0;  // Start offset in 8-byte units (0x0008..0x0FFF for EP1..15).
    uint16_t block_count = 0;  // Total reserved 8-byte blocks (doubled when DPB is enabled).
    uint8_t size_code = 0;     // MUSB_FIFOSZ.SZ encoding (packet buffer = 8 << size_code).
    bool double_buffered = false;

    [[nodiscard]] constexpr bool valid() const noexcept { return block_count != 0; }
    [[nodiscard]] constexpr size_t byte_offset() const noexcept {
        return size_t{start_block} * 8u;
    }
    [[nodiscard]] constexpr size_t packet_bytes() const noexcept {
        return block_count != 0 ? (size_t{8u} << size_code) : 0u;
    }
    [[nodiscard]] constexpr size_t total_bytes() const noexcept {
        return size_t{block_count} * 8u;
    }

    [[nodiscard]] constexpr REGS::USB::MUSB_FIFOSZ_reg_t EncodeSizeReg() const noexcept {
        REGS::USB::MUSB_FIFOSZ_reg_t reg{};
        reg.b.SZ = size_code;
        reg.b.DPB = double_buffered ? 1u : 0u;
        return reg;
    }

    [[nodiscard]] constexpr REGS::USB::MUSB_FIFOADD_reg_t EncodeAddrReg() const noexcept {
        REGS::USB::MUSB_FIFOADD_reg_t reg{};
        reg.b.ADDR = start_block;
        return reg;
    }
};

// Dynamic allocator for the full 32 KiB MUSB FIFO RAM per AM335x controller.
// Bytes 0..63 (blocks 0..7) are permanently reserved for EP0.
// Supports arbitrary allocate/free order with first-fit reuse and overlap/bounds checking.
class FifoAllocator final {
   public:
    static constexpr size_t kTotalBytes = 32'768u;
    static constexpr uint16_t kBlockSizeBytes = 8u;
    static constexpr uint16_t kTotalBlocks = static_cast<uint16_t>(kTotalBytes / kBlockSizeBytes);
    static constexpr size_t kEp0ReservedBytes = 64u;
    static constexpr uint16_t kEp0ReservedBlocks =
        static_cast<uint16_t>(kEp0ReservedBytes / kBlockSizeBytes);
    static constexpr uint16_t kMaxPacketBufferBytes = 4096u;  // SZ = 9 -> 8 << 9 = 4096
    static constexpr size_t kMaxSlots = 30u;                  // 15 TX + 15 RX endpoints

    FifoAllocator() noexcept = default;

    void Reset() noexcept;

    // Allocates a power-of-two FIFO slice >= max(8, max_packet_bytes) with optional DPB.
    // Returns an invalid allocation (valid() == false) if RAM or slots are exhausted.
    [[nodiscard]] FifoAllocation Allocate(uint16_t max_packet_bytes,
                                          bool double_buffered = false) noexcept;

    // Releases a previously allocated slice so its blocks can be reused.
    bool Free(const FifoAllocation& allocation) noexcept;

    [[nodiscard]] size_t used_bytes() const noexcept;
    [[nodiscard]] size_t free_bytes() const noexcept { return kTotalBytes - used_bytes(); }
    [[nodiscard]] size_t active_allocations() const noexcept { return active_count_; }

    // Encodes a packet size into MUSB_FIFOSZ.SZ (0..9) without modifying allocator state.
    [[nodiscard]] static bool EncodePacketSize(uint16_t max_packet_bytes,
                                               uint8_t& size_code_out) noexcept;

   private:
    struct Slot {
        uint16_t start_block = 0;
        uint16_t block_count = 0;
    };

    Slot slots_[kMaxSlots]{};  // Kept sorted by start_block for O(N) first-fit gap scan.
    size_t active_count_ = 0;
};

}  // namespace HAL::USB

#endif  // AM335X_HAL_USB_FIFO_ALLOCATOR_HPP_
