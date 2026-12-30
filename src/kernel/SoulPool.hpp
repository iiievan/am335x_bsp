#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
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

    struct Slot {
        alignas(T) std::byte storage[sizeof(T)];
        uint64_t generation = 0;
        T* object() noexcept { return std::launder(reinterpret_cast<T*>(storage)); }
        uint32_t next_free;
        bool in_use;
    };

    static constexpr uint32_t kInvalidIndex = 0xFFFFFFFFu;

public:
    // Handles belong to one live pool instance. A borrowed pointer expires at
    // free/reset. Serialize get + use against free (including interrupt paths).
    class Handle {
    public:
        constexpr Handle() noexcept = default;
        // Nonempty only. Use pool.owns(handle) to check liveness.
        constexpr explicit operator bool() const noexcept { return pool_ != nullptr; }

    private:
        friend class SoulPool;
        Handle(const SoulPool* pool, uint32_t index, uint64_t generation) noexcept
            : pool_(pool), index_(index), generation_(generation) {}
        const SoulPool* pool_ = nullptr;
        uint32_t index_ = kInvalidIndex;
        uint64_t generation_ = 0;
    };

    SoulPool() noexcept { reset(); }
    ~SoulPool() noexcept { destroy_live_objects(); }

    SoulPool(const SoulPool&) = delete;
    SoulPool& operator=(const SoulPool&) = delete;

    // Requires a quiescent pool. Never roll back slot generations.
    void reset() noexcept {
        destroy_live_objects();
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
    [[nodiscard]] Handle alloc(Args&&... args) noexcept {
        if (stats_.used >= (Capacity - Reserved)) {
            ++stats_.failed;
            return {};
        }
        return alloc_internal(std::forward<Args>(args)...);
    }

    template <typename... Args>
    [[nodiscard]] Handle alloc_reserved(Args&&... args) noexcept {
        if (stats_.used >= Capacity) {
            ++stats_.failed;
            return {};
        }
        return alloc_internal(std::forward<Args>(args)...);
    }

    bool owns(Handle h) const noexcept {
        return h.pool_ == this && h.index_ < Capacity && slots_[h.index_].in_use &&
               slots_[h.index_].generation == h.generation_;
    }

    [[nodiscard]] T* get(Handle h) noexcept {
        return owns(h) ? slots_[h.index_].object() : nullptr;
    }

    [[nodiscard]] const T* get(Handle h) const noexcept {
        if (!owns(h)) return nullptr;
        return std::launder(reinterpret_cast<const T*>(slots_[h.index_].storage));
    }

    [[nodiscard]] Status free(Handle h) noexcept {
        if (h.pool_ != this || h.index_ >= Capacity) return Status::InvalidArg;
        if (!owns(h)) return Status::Stale;
        Slot& slot = slots_[h.index_];
        slot.in_use = false;
        std::destroy_at(slot.object());
        slot.next_free = free_head_;
        free_head_ = h.index_;
        --stats_.used;
        ++stats_.total_frees;
        return Status::Ok;
    }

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
    void destroy_live_objects() noexcept {
        for (auto& slot : slots_) {
            if (slot.in_use) {
                slot.in_use = false;
                std::destroy_at(slot.object());
            }
        }
    }

    template <typename... Args>
    Handle alloc_internal(Args&&... args) noexcept {
        if (free_head_ == kInvalidIndex) {
            ++stats_.failed;
            return {};
        }
        const uint32_t idx = free_head_;
        // Fail closed on generation exhaustion instead of reviving old handles.
        if (slots_[idx].generation == UINT64_MAX) std::abort();
        ++slots_[idx].generation;
        free_head_ = slots_[idx].next_free;
        slots_[idx].next_free = kInvalidIndex;
        slots_[idx].in_use = true;

        ++stats_.used;
        ++stats_.total_allocs;
        if (stats_.used > stats_.highwater) {
            stats_.highwater = stats_.used;
        }

        ::new (static_cast<void*>(slots_[idx].storage)) T(std::forward<Args>(args)...);
        return Handle(this, idx, slots_[idx].generation);
    }

    std::array<Slot, Capacity> slots_{};
    uint32_t free_head_ = kInvalidIndex;
    SoulStats stats_{};
};

}  // namespace BoobOS
