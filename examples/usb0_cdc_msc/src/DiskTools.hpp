#ifndef AM335X_USB0_CDC_MSC_DISK_TOOLS_HPP_
#define AM335X_USB0_CDC_MSC_DISK_TOOLS_HPP_

#include <cstddef>
#include <cstdint>

namespace DiskTools {

constexpr uint32_t kSectorSize = 512u;
// Exact BeagleBone Black layout matching tools/prepare_sd_card.py:
//   MBR, p1 = Active FAT32 "BOOT" (offset 1 MiB, size 128 MiB, 1024 B cluster)
//        p2 = exFAT        "DATA" (offset 129 MiB, remaining space)
constexpr uint32_t kAlignSectors = 2048u;                     // 1 MiB
constexpr uint32_t kBbbBootStartLba = kAlignSectors;          // LBA 2048 (1 MiB)
constexpr uint32_t kBbbBootSectors = 128u * 2048u;            // 262144 sectors (128 MiB)
constexpr uint32_t kBbbDataStartLba = kBbbBootStartLba + kBbbBootSectors;  // LBA 264192 (129 MiB)
constexpr uint32_t kBbbBootClusterBytes = 1024u;              // 2 sectors/cluster (-s 2)
constexpr uint32_t kBackupGptSectors = 33u;

enum class FsKind : uint8_t {
    kFat16 = 0,
    kFat32,
    kExFat,
};

struct BlockDevice {
    uint8_t pdrv = 0;  // 0 = microSD (MMC0), 1 = eMMC (MMC1)
    const char* name = "";
    uint32_t block_count = 0;
    void* ctx = nullptr;
    bool (*read_blocks)(void* ctx, uint32_t lba, uint8_t* buf, uint32_t count) = nullptr;
    bool (*write_blocks)(void* ctx, uint32_t lba, const uint8_t* buf, uint32_t count) = nullptr;
    bool (*sync)(void* ctx) = nullptr;
};

using PrintFn = void (*)(void* ctx, const char* text);

struct MbrPartition {
    uint8_t boot_flag = 0;
    uint8_t type = 0;
    uint32_t start_lba = 0;
    uint32_t sector_count = 0;
};

struct MbrInfo {
    bool valid_sig = false;
    bool is_gpt_protective = false;
    uint32_t disk_sig = 0;
    MbrPartition parts[4]{};
};

[[nodiscard]] const char* MbrTypeName(uint8_t type) noexcept;
[[nodiscard]] const char* FsKindName(FsKind fs) noexcept;
[[nodiscard]] bool ParseFsKind(const char* text, FsKind& out) noexcept;
[[nodiscard]] bool ParsePartitionType(const char* text, uint8_t& out) noexcept;

// Read-only MBR/GPT inspection (safe to call while LUN is attached under drive mutex).
[[nodiscard]] bool ReadMbr(const BlockDevice& dev, MbrInfo& out) noexcept;
bool PrintPartitionTable(const BlockDevice& dev, PrintFn print, void* print_ctx) noexcept;

// Destructive operations (caller MUST ensure the target USB MSC LUN is EJECTED and mutex locked).
// Zeroes LBA 0..2047 (MBR, primary GPT, and raw AM335x ROM SPL/MLO slots) plus last 33 sectors
// (backup GPT header/entries).
bool WipeHeaders(const BlockDevice& dev, PrintFn print, void* print_ctx) noexcept;

// Exact equivalent of tools/prepare_sd_card.py:
//   Wipes headers -> MBR (p1 Active 0x0C 128 MiB @ 1 MiB, p2 0x07 rest @ 129 MiB) ->
//   formats p1 FAT32 (1024 B cluster, label "BOOT") & p2 exFAT (label "DATA") -> verifies mounts.
bool FormatBbbLayout(const BlockDevice& dev, PrintFn print, void* print_ctx) noexcept;

// Single primary MBR partition starting at 1 MiB spanning the whole disk, formatted with fs + label.
bool FormatSinglePartition(const BlockDevice& dev,
                           FsKind fs,
                           const char* label,
                           PrintFn print,
                           void* print_ctx) noexcept;

// Writes 1..4 aligned primary MBR partitions starting at LBA 2048.
// sizes_mib[i] == 0 (only allowed on the last entry) means "use all remaining space".
// Does NOT format filesystems; follow with FormatPartition() for each FAT/exFAT slot.
bool WriteCustomPartitions(const BlockDevice& dev,
                           const uint32_t* sizes_mib,
                           size_t count,
                           PrintFn print,
                           void* print_ctx) noexcept;

// Updates MBR type byte and optional active flag on an existing non-empty partition slot (1..4).
bool SetPartitionType(const BlockDevice& dev,
                      uint8_t part_num,
                      uint8_t mbr_type,
                      int8_t bootable_override,  // -1 keep, 0 clear (0x00), 1 set (0x80)
                      PrintFn print,
                      void* print_ctx) noexcept;

// Formats an existing MBR partition slot (1..4) as FAT16, FAT32, or exFAT with optional label.
bool FormatPartition(const BlockDevice& dev,
                     uint8_t part_num,
                     FsKind fs,
                     const char* label,
                     uint32_t explicit_au_bytes,
                     PrintFn print,
                     void* print_ctx) noexcept;

}  // namespace DiskTools

#endif  // AM335X_USB0_CDC_MSC_DISK_TOOLS_HPP_
