/*  Bootloader FatFs <-> AM335x MMC0 (microSD) & MMC1 (eMMC) glue.
 *
 *  pdrv 0 ("0:") -> MMC0 microSD slot (conservative 1-bit @ 12 MHz for SDSC/SDHC compatibility)
 *  pdrv 1 ("1:") -> MMC1 onboard eMMC (8-bit -> 4-bit -> 1-bit SDR @ 24 MHz)
 */

#include <cstdint>

#include "ff.h"
// diskio.h relies on integer typedefs (BYTE, UINT, LBA_t) declared in ff.h.
#include "diskio.h"
#include "hal/MMCSD/Card.hpp"
#include "hal/MMCSD/MMCSD.hpp"
#include "log/log.h"

#define TAG "boot_disk"

namespace {
using namespace HAL::MMCSD;

constexpr BYTE kSdDrive = 0u;
constexpr BYTE kEmmcDrive = 1u;
constexpr uint32_t kSdTransferHz = 12'000'000u;
constexpr uint32_t kSdReadyPolls = 128u;

#if AM335X_SD_BOOT_TRACE
constexpr unsigned kBootTraceLimit = 4u;
unsigned g_boot_reads_traced = 0u;
#endif

mmcsd0_t g_mmc0;
Card g_sd_card{g_mmc0};
DSTATUS g_sd_status = STA_NOINIT;

mmcsd1_t g_mmc1;
Card g_emmc_card{g_mmc1};
DSTATUS g_emmc_status = STA_NOINIT;

const char* status_name(const Status st) noexcept {
    switch (st) {
        case Status::OK: return "OK";
        case Status::NOT_INITIALIZED: return "NOT_INITIALIZED";
        case Status::BAD_ARGUMENT: return "BAD_ARGUMENT";
        case Status::TIMEOUT: return "TIMEOUT";
        case Status::CMD_TIMEOUT: return "CMD_TIMEOUT";
        case Status::CMD_ERROR: return "CMD_ERROR";
        case Status::DATA_TIMEOUT: return "DATA_TIMEOUT";
        case Status::DATA_ERROR: return "DATA_ERROR";
        case Status::CARD_ERROR: return "CARD_ERROR";
        default: return "?";
    }
}

const char* type_name(const CardType t) noexcept {
    switch (t) {
        case CardType::SD_V1: return "SD 1.x";
        case CardType::SD_V2: return "SD 2.0 SDSC";
        case CardType::SD_HC: return "SDHC/SDXC";
        case CardType::MMC: return "eMMC";
        default: return "unknown";
    }
}

DSTATUS init_sd() noexcept {
    if ((g_sd_status & STA_NOINIT) == 0u) return g_sd_status;

    Config cfg;
    cfg.bus_voltage = REGS::MMCHS::VS_3_0V;
    cfg.bus_width = REGS::MMCHS::WIDTH_1BIT;
    cfg.bus_freq_hz = INIT_FREQ_HZ;
    cfg.data_timeout = REGS::MMCHS::DTO_TCF_2_27;

    if (!g_mmc0.init(cfg)) {
        LOG_E(TAG, "MMC0 controller init failed");
        return g_sd_status;
    }
    if (!g_mmc0.send_init_stream()) {
        LOG_E(TAG, "MMC0 80-clock init stream failed");
        return g_sd_status;
    }
    if (!g_sd_card.init(/* wide */ false, kSdTransferHz)) {
        LOG_W(TAG, "MMC0: no microSD card detected");
        return g_sd_status;
    }

    char name[6]{};
    g_sd_card.product_name(name);
    LOG_I(TAG,
          "MMC0 microSD: %s '%s', %lu blocks (%lu MiB), 1-bit @ %lu MHz",
          type_name(g_sd_card.type()),
          name,
          static_cast<unsigned long>(g_sd_card.block_count()),
          static_cast<unsigned long>(g_sd_card.capacity_bytes() >> 20u),
          static_cast<unsigned long>(kSdTransferHz / 1'000'000u));
    g_sd_status = 0u;
    return g_sd_status;
}

DSTATUS init_emmc() noexcept {
    if ((g_emmc_status & STA_NOINIT) == 0u) return g_emmc_status;

    constexpr REGS::MMCHS::e_BUS_WIDTH kWidths[] = {
        REGS::MMCHS::WIDTH_8BIT,
        REGS::MMCHS::WIDTH_4BIT,
        REGS::MMCHS::WIDTH_1BIT,
    };

    for (const auto width : kWidths) {
        if (!g_mmc1.init()) {
            LOG_E(TAG, "MMC1 controller init failed");
            return g_emmc_status;
        }
        if (g_emmc_card.init_emmc(width, TRANSFER_FREQ_HZ) && g_emmc_card.block_count() >= 2u) {
            LOG_I(TAG,
                  "MMC1 eMMC: EXT_CSD rev=%u, %lu blocks (%lu MiB), %u-bit @ 24 MHz",
                  unsigned(g_emmc_card.ext_csd_revision()),
                  static_cast<unsigned long>(g_emmc_card.block_count()),
                  static_cast<unsigned long>(g_emmc_card.capacity_bytes() >> 20u),
                  unsigned(width));
            g_emmc_status = 0u;
            return g_emmc_status;
        }
    }

    LOG_W(TAG, "MMC1 eMMC init failed");
    return g_emmc_status;
}

}  // namespace

extern "C" DSTATUS disk_status(BYTE pdrv) {
    if (pdrv == kSdDrive) return g_sd_status;
    if (pdrv == kEmmcDrive) return g_emmc_status;
    return STA_NOINIT;
}

extern "C" DSTATUS disk_initialize(BYTE pdrv) {
    if (pdrv == kSdDrive) return init_sd();
    if (pdrv == kEmmcDrive) return init_emmc();
    return STA_NOINIT;
}

extern "C" DRESULT disk_read(BYTE pdrv, BYTE* buff, LBA_t sector, UINT count) {
    if (buff == nullptr || count == 0u) return RES_PARERR;

    Card* card = nullptr;
    uint32_t ready_polls = Card::READY_POLLS_DEFAULT;
    if (pdrv == kSdDrive) {
        if ((g_sd_status & STA_NOINIT) != 0u) return RES_NOTRDY;
        card = &g_sd_card;
        ready_polls = kSdReadyPolls;
    } else if (pdrv == kEmmcDrive) {
        if ((g_emmc_status & STA_NOINIT) != 0u) return RES_NOTRDY;
        card = &g_emmc_card;
    } else {
        return RES_PARERR;
    }

#if AM335X_SD_BOOT_TRACE
    const bool trace_read = g_boot_reads_traced < kBootTraceLimit;
    if (trace_read) {
        ++g_boot_reads_traced;
        LOG_I(TAG, "pdrv=%u read begin: LBA %lu, blocks %lu",
              unsigned(pdrv),
              static_cast<unsigned long>(sector),
              static_cast<unsigned long>(count));
    }
#endif

    const Status st = card->read_blocks(static_cast<uint32_t>(sector),
                                        reinterpret_cast<uint8_t*>(buff),
                                        static_cast<uint32_t>(count),
                                        ready_polls);
    if (st != Status::OK) {
        LOG_E(TAG,
              "pdrv=%u read of %lu block(s) at LBA %lu failed: %s",
              unsigned(pdrv),
              static_cast<unsigned long>(count),
              static_cast<unsigned long>(sector),
              status_name(st));
        return RES_ERROR;
    }
    return RES_OK;
}

extern "C" DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void* buff) {
    Card* card = nullptr;
    if (pdrv == kSdDrive && (g_sd_status & STA_NOINIT) == 0u) {
        card = &g_sd_card;
    } else if (pdrv == kEmmcDrive && (g_emmc_status & STA_NOINIT) == 0u) {
        card = &g_emmc_card;
    } else {
        return RES_NOTRDY;
    }

    switch (cmd) {
        case CTRL_SYNC:
            return (card->wait_ready() == Status::OK) ? RES_OK : RES_ERROR;
        case GET_SECTOR_COUNT:
            if (buff == nullptr) return RES_PARERR;
            *static_cast<LBA_t*>(buff) = static_cast<LBA_t>(card->block_count());
            return RES_OK;
        case GET_SECTOR_SIZE:
            if (buff == nullptr) return RES_PARERR;
            *static_cast<WORD*>(buff) = static_cast<WORD>(BLOCK_SIZE);
            return RES_OK;
        case GET_BLOCK_SIZE:
            if (buff == nullptr) return RES_PARERR;
            *static_cast<DWORD*>(buff) = 1u;
            return RES_OK;
        default:
            return RES_PARERR;
    }
}
