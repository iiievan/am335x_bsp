#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <utility>

#include "kernel/Status.hpp"

namespace BoobOS {

struct SoulStats {
    uint32_t capacity = 0;
    uint32_t reserved = 0;
    uint32_t used = 0;
    uint32_t highwater = 0;
    uint32_t failed = 0;
    uint32_t total_allocs = 0;
    uint32_t total_frees = 0;
};

// Fixed-capacity O(1) object pool inspired by QNX Neutrino soul_entry.
// Supports an optional reserved headroom (Reserved) accessible only via
// alloc_reserved(), ensuring critical ISR/system paths can still allocate
// when normal pool capacity is exhausted.
template <typename T, uint32_t Capacity, uint32_t Reserved = 0u>
class SoulPool {
    static_assert(Capacity > 0u, "SoulPool Capacity must be > 0");
    static_assert(Reserved <= Capacity, "SoulPool Reserved must be <= Capacity");

    struct alignas(alignof(T)) Slot {
        std::byte storage[sizeof(T)];
        uint32_t next_free;
        bool in_use;
    };

    static constexpr uint32_t kInvalidIndex = 0xFFFFFFFFu;

public:
    SoulPool() noexcept { reset(); }

    SoulPool(const SoulPool&) = delete;
    SoulPool& operator=(const SoulPool&) = delete;

    void reset() noexcept {
        for (uint32_t i = 0; i < Capacity; ++i) {
            slots_[i].next_free = (i + 1u < Capacity) ? (i + 1u) : kInvalidIndex;
            slots_[i].in_use = false;
        }
        free_head_ = 0u;
        stats_ = SoulStats{};
        stats_.capacity = Capacity;
        stats_.reserved = Reserved;
    }

    template <typename... Args>
    T* alloc(Args&&... args) noexcept {
        if (stats_.used >= (Capacity - Reserved)) {
            ++stats_.failed;
            return nullptr;
        }
        return alloc_internal(std::forward<Args>(args)...);
    }

    template <typename... Args>
    T* alloc_reserved(Args&&... args) noexcept {
        if (stats_.used >= Capacity) {
            ++stats_.failed;
            return nullptr;
        }
        return alloc_internal(std::forward<Args>(args)...);
    }

    Status free(T* ptr) noexcept {
        if (ptr == nullptr) {
            return Status::InvalidArg;
        }
        const uint32_t idx = index_of(ptr);
        if (idx == kInvalidIndex) {
            return Status::InvalidArg;
        }
        if (!slots_[idx].in_use) {
            return Status::Stale;  // double free
        }

        ptr->~T();
        slots_[idx].in_use = false;
        slots_[idx].next_free = free_head_;
        free_head_ = idx;
        --stats_.used;
        ++stats_.total_frees;
        return Status::Ok;
    }

    bool owns(const T* ptr) const noexcept { return index_of(ptr) != kInvalidIndex; }

    uint32_t capacity() const noexcept { return Capacity; }
    uint32_t reserved() const noexcept { return Reserved; }
    uint32_t normal_limit() const noexcept { return Capacity - Reserved; }
    uint32_t used() const noexcept { return stats_.used; }
    uint32_t available() const noexcept {
        return (stats_.used < normal_limit()) ? (normal_limit() - stats_.used) : 0u;
    }
    uint32_t highwater() const noexcept { return stats_.highwater; }
    uint32_t failed() const noexcept { return stats_.failed; }
    const SoulStats& stats() const noexcept { return stats_; }

private:
    template <typename... Args>
    T* alloc_internal(Args&&... args) noexcept {
        if (free_head_ == kInvalidIndex) {
            ++stats_.failed;
            return nullptr;
        }
        const uint32_t idx = free_head_;
        free_head_ = slots_[idx].next_free;
        slots_[idx].next_free = kInvalidIndex;
        slots_[idx].in_use = true;

        ++stats_.used;
        ++stats_.total_allocs;
        if (stats_.used > stats_.highwater) {
            stats_.highwater = stats_.used;
        }

        return ::new (static_cast<void*>(slots_[idx].storage)) T(std::forward<Args>(args)...);
    }

    uint32_t index_of(const T* ptr) const noexcept {
        const auto base = reinterpret_cast<std::uintptr_t>(slots_.data());
        const auto addr = reinterpret_cast<std::uintptr_t>(ptr);
        const auto stride = static_cast<std::uintptr_t>(sizeof(Slot));
        const auto end = base + stride * Capacity;
        if (addr < base || addr >= end) {
            return kInvalidIndex;
        }
        const auto diff = addr - base;
        if ((diff % stride) != 0u) {
            return kInvalidIndex;
        }
        return static_cast<uint32_t>(diff / stride);
    }

    std::array<Slot, Capacity> slots_{};
    uint32_t free_head_ = kInvalidIndex;
    SoulStats stats_{};
};

}  // namespace BoobOS
