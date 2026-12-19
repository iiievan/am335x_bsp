#include "DiskTools.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "ff.h"
// diskio.h relies on integer typedefs declared in ff.h.
#include "diskio.h"

static_assert(FF_MULTI_PARTITION == 1, "DiskTools requires FF_MULTI_PARTITION == 1");
static_assert(FF_VOLUMES == 8, "DiskTools expects 8 logical volumes (4 SD + 4 eMMC)");
static_assert(FF_USE_MKFS == 1, "DiskTools requires FF_USE_MKFS == 1");
static_assert(FF_USE_LABEL == 1, "DiskTools requires FF_USE_LABEL == 1");
static_assert(FF_FS_EXFAT == 1, "DiskTools requires FF_FS_EXFAT == 1");
static_assert(FF_MIN_SS == 512 && FF_MAX_SS == 512, "DiskTools expects 512-byte sectors");

// Physical drive mapping consumed by vendored FatFs (ff.c):
//   0:..3: -> pdrv 0 (MMC0 microSD), MBR partitions 1..4
//   4:..7: -> pdrv 1 (MMC1 eMMC),    MBR partitions 1..4
extern "C" {
PARTITION VolToPart[FF_VOLUMES] = {
    {0u, 1u}, {0u, 2u}, {0u, 3u}, {0u, 4u},
    {1u, 1u}, {1u, 2u}, {1u, 3u}, {1u, 4u},
};
}

namespace {

using DiskTools::BlockDevice;
using DiskTools::FsKind;
using DiskTools::MbrInfo;
using DiskTools::MbrPartition;
using DiskTools::PrintFn;
using DiskTools::kAlignSectors;
using DiskTools::kBackupGptSectors;
using DiskTools::kBbbBootClusterBytes;
using DiskTools::kBbbBootSectors;
using DiskTools::kBbbBootStartLba;
using DiskTools::kBbbDataStartLba;
using DiskTools::kSectorSize;

constexpr size_t kWorkBufBytes = 16384u;  // 32 sectors per multi-block write
alignas(64) uint8_t g_work_buf[kWorkBufBytes]{};
FATFS g_fatfs_obj{};
uint32_t g_disk_sig_seq = 1u;

const BlockDevice* g_active_devs[2]{nullptr, nullptr};

class ScopedDiskBind final {
   public:
    explicit ScopedDiskBind(const BlockDevice& dev) noexcept : pdrv_(dev.pdrv) {
        if (pdrv_ < 2u) {
            g_active_devs[pdrv_] = &dev;
        }
    }
    ~ScopedDiskBind() noexcept {
        if (pdrv_ < 2u) {
            g_active_devs[pdrv_] = nullptr;
        }
    }
    ScopedDiskBind(const ScopedDiskBind&) = delete;
    ScopedDiskBind& operator=(const ScopedDiskBind&) = delete;

   private:
    uint8_t pdrv_;
};

void Emit(PrintFn print, void* ctx, const char* fmt, ...) noexcept {
    if (print == nullptr) {
        return;
    }
    char line[256]{};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    print(ctx, line);
}

uint16_t ReadLe16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(uint16_t{p[0]} | (uint16_t{p[1]} << 8u));
}

uint32_t ReadLe32(const uint8_t* p) noexcept {
    return uint32_t{p[0]} | (uint32_t{p[1]} << 8u) | (uint32_t{p[2]} << 16u) |
           (uint32_t{p[3]} << 24u);
}

void WriteLe16(uint8_t* p, uint16_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
}

void WriteLe32(uint8_t* p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
}

void EncodeChs(uint32_t lba, uint8_t out[3]) noexcept {
    constexpr uint32_t kSectorsPerTrack = 63u;
    constexpr uint32_t kHeads = 255u;
    constexpr uint32_t kMaxChsLba = 1023u * kHeads * kSectorsPerTrack;
    if (lba >= kMaxChsLba) {
        out[0] = 0xFEu;
        out[1] = 0xFFu;
        out[2] = 0xFFu;
        return;
    }
    const uint32_t cyl = lba / (kHeads * kSectorsPerTrack);
    const uint32_t rem = lba % (kHeads * kSectorsPerTrack);
    const uint32_t head = rem / kSectorsPerTrack;
    const uint32_t sec = (rem % kSectorsPerTrack) + 1u;
    out[0] = static_cast<uint8_t>(head & 0xFFu);
    out[1] = static_cast<uint8_t>((sec & 0x3Fu) | ((cyl >> 2u) & 0xC0u));
    out[2] = static_cast<uint8_t>(cyl & 0xFFu);
}

constexpr char AsciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

constexpr char AsciiUpper(char c) noexcept {
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

bool ParseHexByte(const char* text, uint8_t& out) noexcept {
    if (text == nullptr || text[0] == '\0') {
        return false;
    }
    const char* p = text;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
    }
    if (*p == '\0') {
        return false;
    }
    uint32_t val = 0;
    for (; *p != '\0'; ++p) {
        uint32_t digit = 0;
        if (*p >= '0' && *p <= '9') {
            digit = static_cast<uint32_t>(*p - '0');
        } else if (*p >= 'a' && *p <= 'f') {
            digit = static_cast<uint32_t>(*p - 'a' + 10);
        } else if (*p >= 'A' && *p <= 'F') {
            digit = static_cast<uint32_t>(*p - 'A' + 10);
        } else {
            return false;
        }
        val = (val << 4u) | digit;
        if (val > 0xFFu) {
            return false;
        }
    }
    if (val == 0u) {
        return false;
    }
    out = static_cast<uint8_t>(val);
    return true;
}

bool StrEqCaseInsensitive(const char* a, const char* b) noexcept {
    if (a == nullptr || b == nullptr) {
        return false;
    }
    while (*a != '\0' && *b != '\0') {
        if (AsciiLower(*a) != AsciiLower(*b)) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

const char* FatFsErrorName(FRESULT fr) noexcept {
    switch (fr) {
        case FR_OK: return "OK";
        case FR_DISK_ERR: return "DISK_ERR";
        case FR_INT_ERR: return "INT_ERR";
        case FR_NOT_READY: return "NOT_READY";
        case FR_NO_FILE: return "NO_FILE";
        case FR_NO_PATH: return "NO_PATH";
        case FR_INVALID_NAME: return "INVALID_NAME";
        case FR_DENIED: return "DENIED";
        case FR_EXIST: return "EXIST";
        case FR_INVALID_OBJECT: return "INVALID_OBJECT";
        case FR_WRITE_PROTECTED: return "WRITE_PROTECTED";
        case FR_INVALID_DRIVE: return "INVALID_DRIVE";
        case FR_NOT_ENABLED: return "NOT_ENABLED";
        case FR_NO_FILESYSTEM: return "NO_FILESYSTEM";
        case FR_MKFS_ABORTED: return "MKFS_ABORTED";
        case FR_TIMEOUT: return "TIMEOUT";
        case FR_LOCKED: return "LOCKED";
        case FR_NOT_ENOUGH_CORE: return "NOT_ENOUGH_CORE";
        case FR_TOO_MANY_OPEN_FILES: return "TOO_MANY_OPEN_FILES";
        case FR_INVALID_PARAMETER: return "INVALID_PARAMETER";
        default: return "UNKNOWN";
    }
}

uint8_t VolumeIndex(uint8_t pdrv, uint8_t part_num) noexcept {
    return static_cast<uint8_t>(pdrv * 4u + (part_num - 1u));
}

bool ZeroRange(const BlockDevice& dev, uint32_t start_lba, uint32_t count) noexcept {
    if (count == 0u || start_lba >= dev.block_count || count > dev.block_count - start_lba) {
        return false;
    }
    std::memset(g_work_buf, 0, sizeof(g_work_buf));
    constexpr uint32_t kChunkBlocks = static_cast<uint32_t>(kWorkBufBytes / kSectorSize);
    uint32_t done = 0;
    while (done < count) {
        const uint32_t chunk = (count - done) < kChunkBlocks ? (count - done) : kChunkBlocks;
        if (!dev.write_blocks(dev.ctx, start_lba + done, g_work_buf, chunk)) {
            return false;
        }
        done += chunk;
    }
    return true;
}

bool WriteMbrSector(const BlockDevice& dev, const MbrPartition parts[4]) noexcept {
    uint8_t mbr[kSectorSize]{};
    // Deterministic non-zero MBR disk signature so Windows recognizes an initialized MBR disk
    // immediately (even when mounted Read-Only) and refreshes cached partition metadata.
    const uint32_t sig = (0x42420000u ^ (dev.block_count * 2654435761u) ^ (g_disk_sig_seq++)) | 1u;
    WriteLe32(mbr + 440u, sig);

    for (size_t i = 0; i < 4u; ++i) {
        const auto& p = parts[i];
        if (p.type == 0u || p.sector_count == 0u) {
            continue;
        }
        uint8_t* const entry = mbr + 446u + i * 16u;
        entry[0] = p.boot_flag;
        EncodeChs(p.start_lba, entry + 1u);
        entry[4] = p.type;
        EncodeChs(p.start_lba + p.sector_count - 1u, entry + 5u);
        WriteLe32(entry + 8u, p.start_lba);
        WriteLe32(entry + 12u, p.sector_count);
    }
    WriteLe16(mbr + 510u, 0xAA55u);

    if (!dev.write_blocks(dev.ctx, 0u, mbr, 1u)) {
        return false;
    }
    return dev.sync == nullptr || dev.sync(dev.ctx);
}

// Keep FAT16/FAT32 VBR volume label (and FAT32 backup VBR at +6) aligned with the root-dir label.
bool SyncFatVbrLabel(const BlockDevice& dev,
                     uint32_t part_start_lba,
                     FsKind fs,
                     const char* label) noexcept {
    if (fs == FsKind::kExFat || label == nullptr || label[0] == '\0') {
        return true;
    }
    uint8_t vbr[kSectorSize]{};
    if (!dev.read_blocks(dev.ctx, part_start_lba, vbr, 1u)) {
        return false;
    }
    if (ReadLe16(vbr + 510u) != 0xAA55u) {
        return false;
    }

    char lab11[11];
    std::memset(lab11, ' ', sizeof(lab11));
    size_t out_i = 0;
    for (size_t i = 0; label[i] != '\0' && out_i < sizeof(lab11); ++i) {
        const unsigned char ch = static_cast<unsigned char>(label[i]);
        if (ch >= 0x20u && ch <= 0x7Eu) {
            lab11[out_i++] = AsciiUpper(static_cast<char>(ch));
        }
    }

    const size_t offset = (fs == FsKind::kFat32) ? 71u : 43u;
    std::memcpy(vbr + offset, lab11, sizeof(lab11));
    if (!dev.write_blocks(dev.ctx, part_start_lba, vbr, 1u)) {
        return false;
    }
    if (fs == FsKind::kFat32) {
        const uint16_t bk_boot = ReadLe16(vbr + 50u);
        if (bk_boot > 0u && bk_boot < 16u) {
            if (!dev.write_blocks(dev.ctx, part_start_lba + bk_boot, vbr, 1u)) {
                return false;
            }
        }
    }
    return dev.sync == nullptr || dev.sync(dev.ctx);
}

void ProbeVbrLabel(const BlockDevice& dev,
                   const MbrPartition& p,
                   char* out_fs,
                   size_t out_fs_sz,
                   char* out_label,
                   size_t out_label_sz) noexcept {
    std::snprintf(out_fs, out_fs_sz, "-");
    std::snprintf(out_label, out_label_sz, "-");
    if (p.type == 0u || p.sector_count < 16u || p.start_lba >= dev.block_count) {
        return;
    }
    uint8_t vbr[kSectorSize]{};
    if (!dev.read_blocks(dev.ctx, p.start_lba, vbr, 1u)) {
        return;
    }
    if (std::memcmp(vbr + 3u, "EXFAT   ", 8u) == 0) {
        std::snprintf(out_fs, out_fs_sz, "exFAT");
        return;
    }
    if (ReadLe16(vbr + 510u) == 0xAA55u) {
        if (std::memcmp(vbr + 82u, "FAT32   ", 8u) == 0) {
            std::snprintf(out_fs, out_fs_sz, "FAT32");
            size_t len = 11u;
            while (len > 0u && vbr[71u + len - 1u] == ' ') --len;
            if (len > 0u && len + 1u <= out_label_sz) {
                std::memcpy(out_label, vbr + 71u, len);
                out_label[len] = '\0';
            }
            return;
        }
        if (std::memcmp(vbr + 54u, "FAT16   ", 8u) == 0 ||
            std::memcmp(vbr + 54u, "FAT12   ", 8u) == 0 ||
            std::memcmp(vbr + 54u, "FAT     ", 8u) == 0) {
            std::snprintf(out_fs, out_fs_sz, "FAT16");
            size_t len = 11u;
            while (len > 0u && vbr[43u + len - 1u] == ' ') --len;
            if (len > 0u && len + 1u <= out_label_sz) {
                std::memcpy(out_label, vbr + 43u, len);
                out_label[len] = '\0';
            }
            return;
        }
    }
    // Check ext2/3/4 superblock magic 0xEF53 at partition offset +1024 + 56 (LBA + 2, byte +56).
    if (p.start_lba + 2u < dev.block_count) {
        uint8_t sb[kSectorSize]{};
        if (dev.read_blocks(dev.ctx, p.start_lba + 2u, sb, 1u) && ReadLe16(sb + 56u) == 0xEF53u) {
            std::snprintf(out_fs, out_fs_sz, "ext2/3/4");
            // ext4 s_volume_name is at offset 120 (16 bytes, NUL-terminated).
            char ext_lab[17]{};
            std::memcpy(ext_lab, sb + 120u, 16u);
            if (ext_lab[0] != '\0') {
                std::snprintf(out_label, out_label_sz, "%s", ext_lab);
            }
        }
    }
}

bool VerifyAndLabelVolume(const BlockDevice& dev,
                          uint8_t part_num,
                          uint32_t part_start_lba,
                          FsKind fs,
                          const char* label,
                          PrintFn print,
                          void* print_ctx) noexcept {
    const uint8_t vol = VolumeIndex(dev.pdrv, part_num);
    char drv[4]{static_cast<char>('0' + vol), ':', '\0', '\0'};

    FRESULT fr = f_mount(&g_fatfs_obj, drv, 1);
    if (fr != FR_OK) {
        Emit(print, print_ctx, "  [ERR] verify mount %s failed: %s (%u)\r\n",
             drv, FatFsErrorName(fr), unsigned(fr));
        return false;
    }

    if (label != nullptr && label[0] != '\0') {
        char cmd_label[24]{};
        std::snprintf(cmd_label, sizeof(cmd_label), "%u:%s", unsigned(vol), label);
        fr = f_setlabel(cmd_label);
        if (fr != FR_OK) {
            Emit(print, print_ctx, "  [WARN] f_setlabel('%s') failed: %s (%u)\r\n",
                 label, FatFsErrorName(fr), unsigned(fr));
        }
    }

    char read_label[24]{};
    DWORD vsn = 0;
    const FRESULT lab_fr = f_getlabel(drv, read_label, &vsn);
    DWORD free_clst = 0;
    FATFS* fs_ptr = nullptr;
    const FRESULT free_fr = f_getfree(drv, &free_clst, &fs_ptr);

    const uint32_t csize_bytes =
        (fs_ptr != nullptr) ? static_cast<uint32_t>(fs_ptr->csize) * kSectorSize : 0u;
    const uint32_t free_mib =
        (free_fr == FR_OK && fs_ptr != nullptr)
            ? static_cast<uint32_t>((uint64_t{free_clst} * fs_ptr->csize * kSectorSize) >> 20u)
            : 0u;

    (void)f_mount(nullptr, drv, 0);

    if (label != nullptr && label[0] != '\0' && fs != FsKind::kExFat) {
        (void)SyncFatVbrLabel(dev, part_start_lba, fs, label);
    }

    Emit(print, print_ctx,
         "  p%u verified: %s label='%s' cluster=%luB free=%lu MiB\r\n",
         unsigned(part_num),
         DiskTools::FsKindName(fs),
         (lab_fr == FR_OK && read_label[0] != '\0') ? read_label : "-",
         static_cast<unsigned long>(csize_bytes),
         static_cast<unsigned long>(free_mib));
    return true;
}

}  // namespace

// =============================================================================
// FatFs Disk I/O Glue (pdrv 0 = MMC0 microSD, pdrv 1 = MMC1 eMMC)
// =============================================================================

extern "C" {

DSTATUS disk_status(BYTE pdrv) {
    if (pdrv >= 2u || g_active_devs[pdrv] == nullptr || g_active_devs[pdrv]->block_count == 0u) {
        return STA_NOINIT;
    }
    return 0u;
}

DSTATUS disk_initialize(BYTE pdrv) {
    return disk_status(pdrv);
}

DRESULT disk_read(BYTE pdrv, BYTE* buff, LBA_t sector, UINT count) {
    if (pdrv >= 2u || g_active_devs[pdrv] == nullptr || buff == nullptr || count == 0u) {
        return RES_PARERR;
    }
    const auto& dev = *g_active_devs[pdrv];
    if (dev.read_blocks == nullptr) {
        return RES_NOTRDY;
    }
    return dev.read_blocks(dev.ctx, static_cast<uint32_t>(sector), buff,
                           static_cast<uint32_t>(count))
               ? RES_OK
               : RES_ERROR;
}

DRESULT disk_write(BYTE pdrv, const BYTE* buff, LBA_t sector, UINT count) {
    if (pdrv >= 2u || g_active_devs[pdrv] == nullptr || buff == nullptr || count == 0u) {
        return RES_PARERR;
    }
    const auto& dev = *g_active_devs[pdrv];
    if (dev.write_blocks == nullptr) {
        return RES_NOTRDY;
    }
    return dev.write_blocks(dev.ctx, static_cast<uint32_t>(sector), buff,
                            static_cast<uint32_t>(count))
               ? RES_OK
               : RES_ERROR;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void* buff) {
    if (pdrv >= 2u || g_active_devs[pdrv] == nullptr) {
        return RES_PARERR;
    }
    const auto& dev = *g_active_devs[pdrv];
    switch (cmd) {
        case CTRL_SYNC:
            if (dev.sync == nullptr) return RES_OK;
            return dev.sync(dev.ctx) ? RES_OK : RES_ERROR;
        case GET_SECTOR_COUNT:
            if (buff == nullptr) return RES_PARERR;
            *static_cast<LBA_t*>(buff) = static_cast<LBA_t>(dev.block_count);
            return RES_OK;
        case GET_SECTOR_SIZE:
            if (buff == nullptr) return RES_PARERR;
            *static_cast<WORD*>(buff) = static_cast<WORD>(kSectorSize);
            return RES_OK;
        case GET_BLOCK_SIZE:
            if (buff == nullptr) return RES_PARERR;
            *static_cast<DWORD*>(buff) = 1u;
            return RES_OK;
        default:
            return RES_PARERR;
    }
}

}  // extern "C"

// =============================================================================
// Public DiskTools API
// =============================================================================

namespace DiskTools {

const char* MbrTypeName(uint8_t type) noexcept {
    switch (type) {
        case 0x00u: return "empty";
        case 0x01u: return "FAT12";
        case 0x04u: return "FAT16<32M";
        case 0x05u: return "Extended";
        case 0x06u: return "FAT16B";
        case 0x07u: return "exFAT/IFS";
        case 0x0Bu: return "FAT32-CHS";
        case 0x0Cu: return "FAT32-LBA";
        case 0x0Eu: return "FAT16-LBA";
        case 0x0Fu: return "Ext-LBA";
        case 0x82u: return "LinuxSwap";
        case 0x83u: return "Linux";
        case 0xEEu: return "GPT-Prot";
        case 0xEFu: return "EFI-Sys";
        default: return "Other";
    }
}

const char* FsKindName(FsKind fs) noexcept {
    switch (fs) {
        case FsKind::kFat16: return "FAT16";
        case FsKind::kFat32: return "FAT32";
        case FsKind::kExFat: return "exFAT";
        default: return "?";
    }
}

bool ParseFsKind(const char* text, FsKind& out) noexcept {
    if (StrEqCaseInsensitive(text, "fat16")) {
        out = FsKind::kFat16;
        return true;
    }
    if (StrEqCaseInsensitive(text, "fat32")) {
        out = FsKind::kFat32;
        return true;
    }
    if (StrEqCaseInsensitive(text, "exfat")) {
        out = FsKind::kExFat;
        return true;
    }
    return false;
}

bool ParsePartitionType(const char* text, uint8_t& out) noexcept {
    if (text == nullptr || text[0] == '\0') {
        return false;
    }
    if (StrEqCaseInsensitive(text, "fat16")) {
        out = 0x06u;
        return true;
    }
    if (StrEqCaseInsensitive(text, "fat32")) {
        out = 0x0Cu;
        return true;
    }
    if (StrEqCaseInsensitive(text, "exfat") || StrEqCaseInsensitive(text, "ifs")) {
        out = 0x07u;
        return true;
    }
    if (StrEqCaseInsensitive(text, "linux") || StrEqCaseInsensitive(text, "ext4")) {
        out = 0x83u;
        return true;
    }
    return ParseHexByte(text, out);
}

bool ReadMbr(const BlockDevice& dev, MbrInfo& out) noexcept {
    out = {};
    if (dev.read_blocks == nullptr || dev.block_count == 0u) {
        return false;
    }
    uint8_t mbr[kSectorSize]{};
    if (!dev.read_blocks(dev.ctx, 0u, mbr, 1u)) {
        return false;
    }
    out.valid_sig = (ReadLe16(mbr + 510u) == 0xAA55u);
    out.disk_sig = ReadLe32(mbr + 440u);
    if (!out.valid_sig) {
        return true;
    }
    for (size_t i = 0; i < 4u; ++i) {
        const uint8_t* const e = mbr + 446u + i * 16u;
        out.parts[i].boot_flag = e[0];
        out.parts[i].type = e[4];
        out.parts[i].start_lba = ReadLe32(e + 8u);
        out.parts[i].sector_count = ReadLe32(e + 12u);
        if (out.parts[i].type == 0xEEu) {
            out.is_gpt_protective = true;
        }
    }
    return true;
}

bool PrintPartitionTable(const BlockDevice& dev, PrintFn print, void* print_ctx) noexcept {
    MbrInfo info{};
    if (!ReadMbr(dev, info)) {
        Emit(print, print_ctx, "\r\nFailed to read sector 0 of %s\r\n", dev.name);
        return false;
    }
    const uint32_t total_mib =
        static_cast<uint32_t>((uint64_t{dev.block_count} * kSectorSize) >> 20u);
    Emit(print, print_ctx,
         "\r\n%s: %lu sectors (%lu MiB), MBR sig=%s, DiskID=0x%08lX\r\n",
         dev.name,
         static_cast<unsigned long>(dev.block_count),
         static_cast<unsigned long>(total_mib),
         info.valid_sig ? "0xAA55 (valid)" : "NONE (RAW/unpartitioned)",
         static_cast<unsigned long>(info.disk_sig));

    if (!info.valid_sig) {
        return true;
    }
    if (info.is_gpt_protective) {
        Emit(print, print_ctx,
             "  NOTE: Protective MBR (0xEE) detected -> disk uses GPT.\r\n"
             "        Use 'part bbb <sd|emmc> confirm' or 'part wipe <sd|emmc> confirm' to convert to MBR.\r\n");
    }

    Emit(print, print_ctx,
         "  #  Boot Type           Start LBA    Sectors    MiB   FS       Label\r\n");
    bool any = false;
    for (size_t i = 0; i < 4u; ++i) {
        const auto& p = info.parts[i];
        if (p.type == 0u && p.sector_count == 0u) {
            continue;
        }
        any = true;
        char fs_name[12]{};
        char lab[20]{};
        ProbeVbrLabel(dev, p, fs_name, sizeof(fs_name), lab, sizeof(lab));
        const uint32_t mib = static_cast<uint32_t>((uint64_t{p.sector_count} * kSectorSize) >> 20u);
        Emit(print, print_ctx,
             "  %u   %c   0x%02X %-9s %10lu %10lu %6lu   %-8s %s\r\n",
             unsigned(i + 1u),
             (p.boot_flag == 0x80u) ? '*' : '-',
             unsigned(p.type),
             MbrTypeName(p.type),
             static_cast<unsigned long>(p.start_lba),
             static_cast<unsigned long>(p.sector_count),
             static_cast<unsigned long>(mib),
             fs_name,
             lab);
    }
    if (!any) {
        Emit(print, print_ctx, "  (no partitions in MBR)\r\n");
    }
    return true;
}

bool WipeHeaders(const BlockDevice& dev, PrintFn print, void* print_ctx) noexcept {
    if (dev.write_blocks == nullptr || dev.block_count <= kAlignSectors + kBackupGptSectors) {
        Emit(print, print_ctx, "\r\nWipe failed: device too small or unavailable\r\n");
        return false;
    }
    Emit(print, print_ctx,
         "\r\nWiping %s: LBA 0..%lu (MBR + GPT + raw ROM SPL slots) and tail GPT...\r\n",
         dev.name,
         static_cast<unsigned long>(kAlignSectors - 1u));
    if (!ZeroRange(dev, 0u, kAlignSectors)) {
        Emit(print, print_ctx, "  [ERR] failed to zero LBA 0..%lu\r\n",
             static_cast<unsigned long>(kAlignSectors - 1u));
        return false;
    }
    if (!ZeroRange(dev, dev.block_count - kBackupGptSectors, kBackupGptSectors)) {
        Emit(print, print_ctx, "  [ERR] failed to zero backup GPT tail sectors\r\n");
        return false;
    }
    if (dev.sync != nullptr && !dev.sync(dev.ctx)) {
        Emit(print, print_ctx, "  [ERR] device sync failed\r\n");
        return false;
    }
    Emit(print, print_ctx, "  Wipe complete.\r\n");
    return true;
}

bool FormatPartition(const BlockDevice& dev,
                     uint8_t part_num,
                     FsKind fs,
                     const char* label,
                     uint32_t explicit_au_bytes,
                     PrintFn print,
                     void* print_ctx) noexcept {
    if (part_num < 1u || part_num > 4u) {
        Emit(print, print_ctx, "\r\nInvalid partition number (expected 1..4)\r\n");
        return false;
    }
    MbrInfo info{};
    if (!ReadMbr(dev, info) || !info.valid_sig) {
        Emit(print, print_ctx, "\r\nNo valid MBR on %s (create partitions first)\r\n", dev.name);
        return false;
    }
    const auto& p = info.parts[part_num - 1u];
    if (p.type == 0u || p.sector_count < 128u || p.start_lba >= dev.block_count ||
        p.sector_count > dev.block_count - p.start_lba) {
        Emit(print, print_ctx, "\r\nPartition p%u does not exist or is invalid\r\n",
             unsigned(part_num));
        return false;
    }

    const ScopedDiskBind bind(dev);
    const uint8_t vol = VolumeIndex(dev.pdrv, part_num);
    char drv[4]{static_cast<char>('0' + vol), ':', '\0', '\0'};

    MKFS_PARM opt{};
    switch (fs) {
        case FsKind::kFat16:
            opt.fmt = FM_FAT;
            opt.n_fat = 2u;
            opt.align = 1u;
            opt.n_root = 512u;
            opt.au_size = explicit_au_bytes;
            break;
        case FsKind::kFat32: {
            opt.fmt = FM_FAT32;
            opt.n_fat = 2u;
            opt.align = 1u;
            opt.n_root = 0u;
            if (explicit_au_bytes != 0u) {
                opt.au_size = explicit_au_bytes;
            } else if (p.sector_count >= 68u * 2048u && p.sector_count <= 256u * 2048u) {
                // Match prepare_sd_card.py: 1024 B clusters for 68..256 MiB FAT32 boot volumes.
                opt.au_size = kBbbBootClusterBytes;
            } else {
                opt.au_size = 0u;
            }
            break;
        }
        case FsKind::kExFat:
            opt.fmt = FM_EXFAT;
            opt.n_fat = 1u;
            opt.align = kAlignSectors;
            opt.n_root = 0u;
            opt.au_size = explicit_au_bytes;
            break;
    }

    Emit(print, print_ctx, "  Formatting %s p%u as %s (LBA %lu, %lu blks)...\r\n",
         dev.name,
         unsigned(part_num),
         FsKindName(fs),
         static_cast<unsigned long>(p.start_lba),
         static_cast<unsigned long>(p.sector_count));

    const FRESULT fr = f_mkfs(drv, &opt, g_work_buf, sizeof(g_work_buf));
    if (fr != FR_OK) {
        Emit(print, print_ctx, "  [ERR] f_mkfs(%s) failed: %s (%u)\r\n",
             drv, FatFsErrorName(fr), unsigned(fr));
        return false;
    }

    return VerifyAndLabelVolume(dev, part_num, p.start_lba, fs, label, print, print_ctx);
}

bool FormatBbbLayout(const BlockDevice& dev, PrintFn print, void* print_ctx) noexcept {
    // Require > 130 MiB so p1 (128 MiB) + p2 (>= 2 MiB) fits cleanly.
    if (dev.block_count < kBbbDataStartLba + 4096u) {
        Emit(print, print_ctx,
             "\r\nDevice %s too small for BBB layout (need > 131 MiB, have %lu MiB)\r\n",
             dev.name,
             static_cast<unsigned long>((uint64_t{dev.block_count} * kSectorSize) >> 20u));
        return false;
    }

    Emit(print, print_ctx,
         "\r\nApplying BBB layout (prepare_sd_card.py compatible) on %s...\r\n", dev.name);
    if (!WipeHeaders(dev, print, print_ctx)) {
        return false;
    }

    MbrPartition parts[4]{};
    parts[0] = MbrPartition{0x80u, 0x0Cu, kBbbBootStartLba, kBbbBootSectors};
    parts[1] = MbrPartition{0x00u, 0x07u, kBbbDataStartLba, dev.block_count - kBbbDataStartLba};

    Emit(print, print_ctx, "  Writing MBR (p1=128 MiB Active FAT32, p2=remaining exFAT)...\r\n");
    if (!WriteMbrSector(dev, parts)) {
        Emit(print, print_ctx, "  [ERR] failed to write MBR sector 0\r\n");
        return false;
    }

    if (!FormatPartition(dev, 1u, FsKind::kFat32, "BOOT", kBbbBootClusterBytes, print, print_ctx)) {
        return false;
    }
    if (!FormatPartition(dev, 2u, FsKind::kExFat, "DATA", 0u, print, print_ctx)) {
        return false;
    }

    Emit(print, print_ctx, "BBB layout ready on %s!\r\n", dev.name);
    (void)PrintPartitionTable(dev, print, print_ctx);
    return true;
}

bool FormatSinglePartition(const BlockDevice& dev,
                           FsKind fs,
                           const char* label,
                           PrintFn print,
                           void* print_ctx) noexcept {
    if (dev.block_count < kAlignSectors + 4096u) {
        Emit(print, print_ctx, "\r\nDevice %s too small for single partition\r\n", dev.name);
        return false;
    }

    Emit(print, print_ctx, "\r\nCreating single %s MBR partition on %s...\r\n",
         FsKindName(fs), dev.name);
    if (!WipeHeaders(dev, print, print_ctx)) {
        return false;
    }

    const uint8_t mbr_type = (fs == FsKind::kExFat) ? 0x07u
                           : (fs == FsKind::kFat32) ? 0x0Cu
                                                    : 0x06u;
    const uint8_t boot_flag = (fs == FsKind::kExFat) ? 0x00u : 0x80u;
    MbrPartition parts[4]{};
    parts[0] = MbrPartition{boot_flag, mbr_type, kAlignSectors, dev.block_count - kAlignSectors};

    if (!WriteMbrSector(dev, parts)) {
        Emit(print, print_ctx, "  [ERR] failed to write MBR sector 0\r\n");
        return false;
    }

    if (!FormatPartition(dev, 1u, fs, label, 0u, print, print_ctx)) {
        return false;
    }

    Emit(print, print_ctx, "Single-partition %s ready on %s!\r\n", FsKindName(fs), dev.name);
    (void)PrintPartitionTable(dev, print, print_ctx);
    return true;
}

bool WriteCustomPartitions(const BlockDevice& dev,
                           const uint32_t* sizes_mib,
                           size_t count,
                           PrintFn print,
                           void* print_ctx) noexcept {
    if (sizes_mib == nullptr || count == 0u || count > 4u) {
        Emit(print, print_ctx, "\r\nExpected 1..4 partition sizes in MiB\r\n");
        return false;
    }

    MbrPartition parts[4]{};
    uint32_t cursor = kAlignSectors;
    for (size_t i = 0; i < count; ++i) {
        if (cursor >= dev.block_count) {
            Emit(print, print_ctx, "\r\nOut of space at partition p%u\r\n", unsigned(i + 1u));
            return false;
        }
        uint32_t sectors = 0;
        if (sizes_mib[i] == 0u) {
            if (i + 1u != count) {
                Emit(print, print_ctx,
                     "\r\nRemaining-space wildcard (0 / *) is only allowed on the last partition\r\n");
                return false;
            }
            sectors = dev.block_count - cursor;
        } else {
            const uint64_t req_sectors = uint64_t{sizes_mib[i]} * kAlignSectors;
            if (req_sectors > uint64_t{dev.block_count - cursor}) {
                Emit(print, print_ctx,
                     "\r\nPartition p%u (%lu MiB) exceeds remaining disk space (%lu MiB)\r\n",
                     unsigned(i + 1u),
                     static_cast<unsigned long>(sizes_mib[i]),
                     static_cast<unsigned long>((uint64_t{dev.block_count - cursor} * kSectorSize) >> 20u));
                return false;
            }
            sectors = static_cast<uint32_t>(req_sectors);
        }
        if (sectors < 2048u) {
            Emit(print, print_ctx, "\r\nPartition p%u is smaller than 1 MiB\r\n", unsigned(i + 1u));
            return false;
        }
        parts[i] = MbrPartition{
            (i == 0u) ? static_cast<uint8_t>(0x80u) : static_cast<uint8_t>(0x00u),
            (i == 0u) ? static_cast<uint8_t>(0x0Cu) : static_cast<uint8_t>(0x07u),
            cursor,
            sectors,
        };
        cursor += sectors;
    }

    if (!WipeHeaders(dev, print, print_ctx)) {
        return false;
    }
    if (!WriteMbrSector(dev, parts)) {
        Emit(print, print_ctx, "  [ERR] failed to write MBR sector 0\r\n");
        return false;
    }

    Emit(print, print_ctx,
         "Custom MBR written on %s. Format slots with 'mkfs <sd|emmc> <1..4> <fat16|fat32|exfat> [label] confirm'.\r\n",
         dev.name);
    (void)PrintPartitionTable(dev, print, print_ctx);
    return true;
}

bool SetPartitionType(const BlockDevice& dev,
                      uint8_t part_num,
                      uint8_t mbr_type,
                      int8_t bootable_override,
                      PrintFn print,
                      void* print_ctx) noexcept {
    if (part_num < 1u || part_num > 4u || mbr_type == 0u) {
        Emit(print, print_ctx, "\r\nInvalid partition slot (1..4) or type\r\n");
        return false;
    }
    uint8_t mbr[kSectorSize]{};
    if (!dev.read_blocks(dev.ctx, 0u, mbr, 1u) || ReadLe16(mbr + 510u) != 0xAA55u) {
        Emit(print, print_ctx, "\r\nNo valid MBR on %s\r\n", dev.name);
        return false;
    }
    uint8_t* const entry = mbr + 446u + static_cast<size_t>(part_num - 1u) * 16u;
    if (ReadLe32(entry + 12u) == 0u) {
        Emit(print, print_ctx, "\r\nPartition p%u is empty\r\n", unsigned(part_num));
        return false;
    }
    entry[4] = mbr_type;
    if (bootable_override == 0) {
        entry[0] = 0x00u;
    } else if (bootable_override > 0) {
        entry[0] = 0x80u;
    }
    if (!dev.write_blocks(dev.ctx, 0u, mbr, 1u)) {
        Emit(print, print_ctx, "\r\nFailed to write updated MBR\r\n");
        return false;
    }
    if (dev.sync != nullptr && !dev.sync(dev.ctx)) {
        Emit(print, print_ctx, "\r\nDevice sync failed\r\n");
        return false;
    }
    Emit(print, print_ctx, "\r\nUpdated %s p%u -> type 0x%02X (%s), boot=%s\r\n",
         dev.name,
         unsigned(part_num),
         unsigned(mbr_type),
         MbrTypeName(mbr_type),
         (entry[0] == 0x80u) ? "ACTIVE" : "inactive");
    (void)PrintPartitionTable(dev, print, print_ctx);
    return true;
}

}  // namespace DiskTools
