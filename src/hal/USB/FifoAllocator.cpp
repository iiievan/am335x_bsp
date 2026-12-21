#include "hal/USB/FifoAllocator.hpp"

namespace HAL::USB {

void FifoAllocator::Reset() noexcept {
    active_count_ = 0;
    for (auto& slot : slots_) {
        slot = {};
    }
}

bool FifoAllocator::EncodePacketSize(uint16_t max_packet_bytes, uint8_t& size_code_out) noexcept {
    if (max_packet_bytes == 0 || max_packet_bytes > kMaxPacketBufferBytes) {
        return false;
    }
    uint8_t sz = 0;
    uint16_t bytes = kBlockSizeBytes;
    while (bytes < max_packet_bytes) {
        bytes = static_cast<uint16_t>(bytes << 1);
        ++sz;
    }
    size_code_out = sz;
    return true;
}

FifoAllocation FifoAllocator::Allocate(uint16_t max_packet_bytes, bool double_buffered) noexcept {
    FifoAllocation empty{};
    if (active_count_ >= kMaxSlots) {
        return empty;
    }

    uint8_t size_code = 0;
    if (!EncodePacketSize(max_packet_bytes, size_code)) {
        return empty;
    }

    const uint16_t single_blocks = static_cast<uint16_t>(1u << size_code);
    const uint16_t needed_blocks =
        double_buffered ? static_cast<uint16_t>(single_blocks * 2u) : single_blocks;

    // Align start_block to needed_blocks (natural power-of-two FIFO alignment:
    // e.g. 64B buffers on 0x40 boundaries, 512B buffers on 0x200 boundaries).
    auto align_up = [](uint16_t value, uint16_t align) noexcept -> uint16_t {
        const uint32_t mask = static_cast<uint32_t>(align) - 1u;
        return static_cast<uint16_t>((static_cast<uint32_t>(value) + mask) & ~mask);
    };

    // First-fit aligned search in the sorted slot list starting after EP0 (block 8).
    uint16_t candidate = align_up(kEp0ReservedBlocks, needed_blocks);
    size_t insert_pos = active_count_;
    for (size_t i = 0; i < active_count_; ++i) {
        if (slots_[i].start_block >= candidate &&
            static_cast<uint32_t>(slots_[i].start_block - candidate) >= needed_blocks) {
            insert_pos = i;
            break;
        }
        const uint16_t slot_end =
            static_cast<uint16_t>(slots_[i].start_block + slots_[i].block_count);
        if (slot_end > candidate) {
            candidate = align_up(slot_end, needed_blocks);
        }
    }

    if (static_cast<uint32_t>(candidate) + needed_blocks > kTotalBlocks) {
        return empty;
    }

    for (size_t i = active_count_; i > insert_pos; --i) {
        slots_[i] = slots_[i - 1];
    }
    slots_[insert_pos] = Slot{candidate, needed_blocks};
    ++active_count_;

    return FifoAllocation{candidate, needed_blocks, size_code, double_buffered};
}

bool FifoAllocator::Free(const FifoAllocation& allocation) noexcept {
    if (!allocation.valid()) {
        return false;
    }
    for (size_t i = 0; i < active_count_; ++i) {
        if (slots_[i].start_block == allocation.start_block &&
            slots_[i].block_count == allocation.block_count) {
            for (size_t j = i + 1; j < active_count_; ++j) {
                slots_[j - 1] = slots_[j];
            }
            --active_count_;
            slots_[active_count_] = {};
            return true;
        }
    }
    return false;
}

size_t FifoAllocator::used_bytes() const noexcept {
    size_t blocks = kEp0ReservedBlocks;
    for (size_t i = 0; i < active_count_; ++i) {
        blocks += slots_[i].block_count;
    }
    return blocks * kBlockSizeBytes;
}

}  // namespace HAL::USB
