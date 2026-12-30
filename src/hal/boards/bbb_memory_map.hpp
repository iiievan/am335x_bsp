#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Board::Bbb::MemMap {

constexpr uint32_t kKiB = 1024u;
constexpr uint32_t kMiB = 1024u * 1024u;
constexpr uint32_t kL1SectionSize = 1u * kMiB;

// -----------------------------------------------------------------------------
// Physical & currently MMU-mapped address space (BeagleBone Black Rev. C)
// -----------------------------------------------------------------------------
// Physical DDR3L on BBB Rev. C is 512 MiB [0x80000000, 0xA0000000).
// Until a dedicated high-address / anti-aliasing DDR test is passed, BoobOS v0.x
// and the BSP MMU map strictly the first 128 MiB [0x80000000, 0x88000000).
constexpr uint32_t kDdrPhysBase = 0x80000000u;
constexpr uint32_t kDdrPhysSize = 512u * kMiB;

constexpr uint32_t kDdrMappedSections = 128u;
constexpr uint32_t kDdrMappedSize = kDdrMappedSections * kL1SectionSize;
constexpr uint32_t kDdrMappedEnd = kDdrPhysBase + kDdrMappedSize;  // 0x88000000

// On-chip OCMC0 SRAM (64 KiB physical, mapped as a single 1 MiB Non-cacheable L1 section)
constexpr uint32_t kOcmcBase = 0x40300000u;
constexpr uint32_t kOcmcMappedSections = 1u;
constexpr uint32_t kOcmcMappedSize = kOcmcMappedSections * kL1SectionSize;
constexpr uint32_t kRttBase = 0x40300000u;
constexpr uint32_t kRttSize = 64u * kKiB;
constexpr uint32_t kRttEnd = kRttBase + kRttSize;  // 0x40310000

// AM335x L3/L4 peripheral MMIO window (Device Shareable, XN)
constexpr uint32_t kDevBase = 0x44000000u;
constexpr uint32_t kDevMappedSections = 960u;

// -----------------------------------------------------------------------------
// BoobOS v0.x DDR partition inside [0x80000000, 0x88000000)
// All sub-regions are 1 MiB-aligned so L1 MMU section attributes can be applied
// independently without creating cacheable/non-cacheable aliases.
// -----------------------------------------------------------------------------
// 1) Kernel image: Entry at 0x80000000 (MLO APP.BIN contract), .text, .rodata,
//    .data, .bss, L1 page table, framebuffer, mode stacks, kernel pools & heap.
constexpr uint32_t kKernelImageBase = kDdrPhysBase;      // 0x80000000
constexpr uint32_t kKernelImageSize = 96u * kMiB;        // 96 MiB
constexpr uint32_t kKernelImageEnd = kKernelImageBase + kKernelImageSize;  // 0x86000000

// 2) Normal Non-cacheable DMA pool (Stage 3 CPSW/CPDMA descriptors & buffers).
constexpr uint32_t kDmaPoolBase = kKernelImageEnd;       // 0x86000000
constexpr uint32_t kDmaPoolSize = 8u * kMiB;             // 8 MiB
constexpr uint32_t kDmaPoolEnd = kDmaPoolBase + kDmaPoolSize;  // 0x86800000

// 3) Reserved slot for Stage 7 dynamic ELF module loading (within 128 MiB).
constexpr uint32_t kModuleSlotBase = kDmaPoolEnd;        // 0x86800000
constexpr uint32_t kModuleSlotSize = 24u * kMiB;         // 24 MiB
constexpr uint32_t kModuleSlotEnd = kModuleSlotBase + kModuleSlotSize;  // 0x88000000

// -----------------------------------------------------------------------------
// Default ARMv7-A exception mode stack sizes for BoobOS
// -----------------------------------------------------------------------------
constexpr uint32_t kSysStackSize = 32u * kKiB;
constexpr uint32_t kSvcStackSize = 8u * kKiB;
constexpr uint32_t kIrqStackSize = 8u * kKiB;
constexpr uint32_t kFiqStackSize = 1u * kKiB;
constexpr uint32_t kUndStackSize = 1u * kKiB;
constexpr uint32_t kAbtStackSize = 1u * kKiB;
constexpr uint32_t kKernelHeapSize = 512u * kKiB;

// -----------------------------------------------------------------------------
// Compile-time region descriptor & overlap/bounds validator
// -----------------------------------------------------------------------------
enum class MemoryKind : uint8_t {
    DdrCacheable,
    DdrNonCacheable,
    OcmcNonCacheable,
    DeviceMmio,
};

struct Region {
    const char* name;
    uint32_t base;
    uint32_t size;
    MemoryKind kind;
    bool require_l1_align;

    constexpr uint64_t end64() const noexcept {
        return static_cast<uint64_t>(base) + static_cast<uint64_t>(size);
    }
};

constexpr bool regions_overlap(const Region& a, const Region& b) noexcept {
    return (static_cast<uint64_t>(a.base) < b.end64()) &&
           (static_cast<uint64_t>(b.base) < a.end64());
}

constexpr bool is_l1_aligned(uint32_t addr) noexcept {
    return (addr % kL1SectionSize) == 0u;
}

template <size_t N>
constexpr bool validate_regions(const std::array<Region, N>& regions) noexcept {
    for (size_t i = 0; i < N; ++i) {
        const auto& r = regions[i];
        if (r.size == 0u) return false;
        if (r.end64() > 0x100000000ull) return false;
        if (r.require_l1_align) {
            if (!is_l1_aligned(r.base) || !is_l1_aligned(r.size)) return false;
        }
        if (r.kind == MemoryKind::DdrCacheable || r.kind == MemoryKind::DdrNonCacheable) {
            if (r.base < kDdrPhysBase || r.end64() > kDdrMappedEnd) return false;
        }
        if (r.kind == MemoryKind::OcmcNonCacheable) {
            if (r.base < kOcmcBase || r.end64() > static_cast<uint64_t>(kOcmcBase) + kOcmcMappedSize) {
                return false;
            }
        }
        for (size_t j = i + 1; j < N; ++j) {
            if (regions_overlap(r, regions[j])) return false;
        }
    }
    return true;
}

inline constexpr std::array<Region, 4> kBoobOsRegions = {{
    {"kernel_image", kKernelImageBase, kKernelImageSize, MemoryKind::DdrCacheable, true},
    {"dma_pool",     kDmaPoolBase,     kDmaPoolSize,     MemoryKind::DdrNonCacheable, true},
    {"module_slot",  kModuleSlotBase,  kModuleSlotSize,  MemoryKind::DdrCacheable, true},
    {"rtt_ocmc",     kRttBase,         kRttSize,         MemoryKind::OcmcNonCacheable, false},
}};

static_assert(kDdrMappedSize <= kDdrPhysSize, "Mapped DDR exceeds physical 512 MiB DDR3L");
static_assert(kModuleSlotEnd == kDdrMappedEnd, "BoobOS DDR partition must fill mapped window cleanly");
static_assert(validate_regions(kBoobOsRegions), "BoobOS memory map has overlap, misalignment, or out-of-bounds region");
static_assert((kSysStackSize % 8u) == 0u && (kSvcStackSize % 8u) == 0u &&
              (kIrqStackSize % 8u) == 0u && (kFiqStackSize % 8u) == 0u &&
              (kUndStackSize % 8u) == 0u && (kAbtStackSize % 8u) == 0u,
              "ARMv7-A stacks must be 8-byte aligned");

}  // namespace Board::Bbb::MemMap
