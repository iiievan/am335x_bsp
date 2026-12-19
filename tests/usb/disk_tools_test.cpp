#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "DiskTools.hpp"
#include "ff.h"

namespace {

constexpr uint32_t kDiskSectors = 524288u;  // 256 MiB virtual disk (512 B/sector)
std::vector<uint8_t> g_disk(static_cast<size_t>(kDiskSectors) * 512u, 0xCCu);
uint32_t g_write_ops = 0;

bool MemRead(void*, uint32_t lba, uint8_t* buf, uint32_t count) noexcept {
    if (lba >= kDiskSectors || count > kDiskSectors - lba) return false;
    std::memcpy(buf, g_disk.data() + static_cast<size_t>(lba) * 512u,
                static_cast<size_t>(count) * 512u);
    return true;
}

bool MemWrite(void*, uint32_t lba, const uint8_t* buf, uint32_t count) noexcept {
    if (lba >= kDiskSectors || count > kDiskSectors - lba) return false;
    std::memcpy(g_disk.data() + static_cast<size_t>(lba) * 512u, buf,
                static_cast<size_t>(count) * 512u);
    ++g_write_ops;
    return true;
}

bool MemSync(void*) noexcept { return true; }

void QuietPrint(void*, const char*) noexcept {}

uint16_t Le16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(uint16_t{p[0]} | (uint16_t{p[1]} << 8u));
}

uint32_t Le32(const uint8_t* p) noexcept {
    return uint32_t{p[0]} | (uint32_t{p[1]} << 8u) | (uint32_t{p[2]} << 16u) |
           (uint32_t{p[3]} << 24u);
}

}  // namespace

int main() {
    DiskTools::BlockDevice dev{};
    dev.pdrv = 1u;  // Test pdrv=1 (eMMC -> FatFs volumes 4:..7:)
    dev.name = "TEST_EMMC_256M";
    dev.block_count = kDiskSectors;
    dev.read_blocks = MemRead;
    dev.write_blocks = MemWrite;
    dev.sync = MemSync;

    // Seed fake factory SPL at raw offset 0x20000 (LBA 256) and fake backup GPT at last sector.
    std::memset(g_disk.data() + 256u * 512u, 0x5Au, 512u);
    std::memcpy(g_disk.data() + (kDiskSectors - 1u) * 512u, "EFI PART", 8u);

    // 1. Test FormatBbbLayout (exact prepare_sd_card.py compatibility)
    assert(DiskTools::FormatBbbLayout(dev, QuietPrint, nullptr));

    // Verify raw SPL at LBA 256 and backup GPT at last sector were wiped!
    for (size_t i = 0; i < 512u; ++i) {
        assert(g_disk[256u * 512u + i] == 0u);
        assert(g_disk[(kDiskSectors - 1u) * 512u + i] == 0u);
    }

    // Verify MBR structure matches prepare_sd_card.py byte-for-byte
    DiskTools::MbrInfo mbr{};
    assert(DiskTools::ReadMbr(dev, mbr));
    assert(mbr.valid_sig);
    assert(!mbr.is_gpt_protective);
    assert(mbr.disk_sig != 0u);

    // p1: Active (0x80), Type 0x0C (FAT32 LBA), Start 2048 (1 MiB), Size 262144 (128 MiB)
    assert(mbr.parts[0].boot_flag == 0x80u);
    assert(mbr.parts[0].type == 0x0Cu);
    assert(mbr.parts[0].start_lba == 2048u);
    assert(mbr.parts[0].sector_count == 262144u);

    // p2: Inactive (0x00), Type 0x07 (exFAT), Start 264192 (129 MiB), Size rest
    assert(mbr.parts[1].boot_flag == 0x00u);
    assert(mbr.parts[1].type == 0x07u);
    assert(mbr.parts[1].start_lba == 264192u);
    assert(mbr.parts[1].sector_count == kDiskSectors - 264192u);
    assert(mbr.parts[2].type == 0u && mbr.parts[3].type == 0u);

    // Verify FAT32 VBR on p1: 1024 B cluster (BPB_SecPerClus == 2), 2 FATs, label "BOOT       "
    const uint8_t* const p1_vbr = g_disk.data() + 2048u * 512u;
    assert(Le16(p1_vbr + 510u) == 0xAA55u);
    assert(Le16(p1_vbr + 11u) == 512u);   // BPB_BytsPerSec
    assert(p1_vbr[13u] == 2u);            // BPB_SecPerClus == 2 -> 1024 B clusters!
    assert(p1_vbr[16u] == 2u);            // BPB_NumFATs == 2
    assert(std::memcmp(p1_vbr + 71u, "BOOT       ", 11u) == 0);
    assert(std::memcmp(p1_vbr + 82u, "FAT32   ", 8u) == 0);
    // Backup VBR at +6 must also carry "BOOT       "
    const uint8_t* const p1_bk = g_disk.data() + (2048u + 6u) * 512u;
    assert(std::memcmp(p1_bk + 71u, "BOOT       ", 11u) == 0);

    // Verify exFAT VBR on p2
    const uint8_t* const p2_vbr = g_disk.data() + 264192u * 512u;
    assert(std::memcmp(p2_vbr + 3u, "EXFAT   ", 8u) == 0);
    assert(Le32(p2_vbr + 64u) == 264192u);  // PartitionOffset

    // 2. Test PrintPartitionTable does zero writes
    const uint32_t writes_before_list = g_write_ops;
    assert(DiskTools::PrintPartitionTable(dev, QuietPrint, nullptr));
    assert(g_write_ops == writes_before_list);

    // 3. Test FormatSinglePartition (FAT32 and exFAT)
    assert(DiskTools::FormatSinglePartition(dev, DiskTools::FsKind::kFat32, "MYBOOT", QuietPrint, nullptr));
    assert(DiskTools::ReadMbr(dev, mbr));
    assert(mbr.parts[0].boot_flag == 0x80u && mbr.parts[0].type == 0x0Cu);
    assert(mbr.parts[0].start_lba == 2048u && mbr.parts[0].sector_count == kDiskSectors - 2048u);
    assert(mbr.parts[1].type == 0u);
    assert(std::memcmp(g_disk.data() + 2048u * 512u + 71u, "MYBOOT     ", 11u) == 0);

    // 4. Test WriteCustomPartitions (64 MiB + 64 MiB + rest) + FormatPartition + SetPartitionType
    const uint32_t custom[3] = {64u, 64u, 0u};
    assert(DiskTools::WriteCustomPartitions(dev, custom, 3u, QuietPrint, nullptr));
    assert(DiskTools::ReadMbr(dev, mbr));
    assert(mbr.parts[0].start_lba == 2048u && mbr.parts[0].sector_count == 64u * 2048u);
    assert(mbr.parts[1].start_lba == 2048u + 64u * 2048u && mbr.parts[1].sector_count == 64u * 2048u);
    assert(mbr.parts[2].start_lba == 2048u + 128u * 2048u &&
           mbr.parts[2].sector_count == kDiskSectors - (2048u + 128u * 2048u));

    assert(DiskTools::FormatPartition(dev, 1u, DiskTools::FsKind::kFat16, "SPL16", 0u, QuietPrint, nullptr));
    assert(DiskTools::FormatPartition(dev, 2u, DiskTools::FsKind::kExFat, "LOGS", 0u, QuietPrint, nullptr));
    assert(DiskTools::SetPartitionType(dev, 3u, 0x83u, 0, QuietPrint, nullptr));
    assert(DiskTools::ReadMbr(dev, mbr));
    assert(mbr.parts[0].type == 0x06u);  // FAT16B
    assert(mbr.parts[1].type == 0x07u);  // exFAT
    assert(mbr.parts[2].type == 0x83u && mbr.parts[2].boot_flag == 0x00u);  // Linux

    // 5. Reject invalid / overflow custom partition specs
    const uint32_t bad_mid_wildcard[2] = {0u, 64u};
    assert(!DiskTools::WriteCustomPartitions(dev, bad_mid_wildcard, 2u, QuietPrint, nullptr));
    const uint32_t bad_overflow[2] = {200u, 100u};
    assert(!DiskTools::WriteCustomPartitions(dev, bad_overflow, 2u, QuietPrint, nullptr));

    // 5b. Test ParsePartitionType (aliases + hex with/without 0x)
    uint8_t pt = 0;
    assert(DiskTools::ParsePartitionType("linux", pt) && pt == 0x83u);
    assert(DiskTools::ParsePartitionType("0x83", pt) && pt == 0x83u);
    assert(DiskTools::ParsePartitionType("0c", pt) && pt == 0x0Cu);
    assert(!DiskTools::ParsePartitionType("0x00", pt));
    assert(!DiskTools::ParsePartitionType("0x100", pt));
    assert(!DiskTools::ParsePartitionType("xyz", pt));

    // 6. Test WipeHeaders clears MBR signature
    assert(DiskTools::WipeHeaders(dev, QuietPrint, nullptr));
    assert(DiskTools::ReadMbr(dev, mbr));
    assert(!mbr.valid_sig);

    std::printf("[PASS] DiskTools + FatFs R0.16 host test (BBB layout, FAT16/32/exFAT, labels, custom MBR, wipe)\n");
    return 0;
}
