#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "BoardInit.hpp"
#include "FreeRTOS.h"
#include "hal/MMCSD/Card.hpp"
#include "hal/MMCSD/MMCSD.hpp"
#include "hal/USB/UsbTypes.hpp"
#include "hal/USB/tusb_dcd_am335x.hpp"
#include "hal/boards/beaglebone_black.hpp"
#include "log/log.h"
#include "logging.hpp"
#include "msc_trace.h"
#include "task.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "tusb.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

extern "C" volatile uint32_t ulPortInterruptNesting;

#ifndef AM335X_USB0_MSC_READ_ONLY
#define AM335X_USB0_MSC_READ_ONLY 0
#endif

namespace {

using HAL::MMCSD::BLOCK_SIZE;
using HAL::MMCSD::Card;
using HAL::MMCSD::CardType;
using HAL::MMCSD::Config;
using HAL::MMCSD::INIT_FREQ_HZ;
using HAL::MMCSD::mmcsd0_t;
using HAL::MMCSD::Status;
using HAL::MMCSD::TRANSFER_FREQ_HZ;
using HAL::USB::PortId;
using HAL::USB::SpeedName;
using HAL::USB::TinyUsbDevice;

constexpr char kTag[] = "usb0_msc";
constexpr uint8_t kUsb0Rhport = static_cast<uint8_t>(PortId::kUsb0);
constexpr uint32_t kSafeFallbackFreqHz = 12'000'000u;

mmcsd0_t g_mmc0;
Card g_sd_card{g_mmc0};

volatile bool g_sd_ready = false;
volatile bool g_ejected = false;
volatile uint32_t g_read_blocks = 0;
volatile uint32_t g_write_blocks = 0;
volatile uint32_t g_io_errors = 0;

const char* CardTypeName(CardType t) noexcept {
    switch (t) {
        case CardType::SD_V1: return "SD 1.x";
        case CardType::SD_V2: return "SD 2.0 SDSC";
        case CardType::SD_HC: return "SDHC/SDXC";
        case CardType::MMC: return "MMC";
        default: return "unknown";
    }
}

const char* SdStatusName(Status st) noexcept {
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

bool InitMicroSd() noexcept {
    Config cfg{};
    cfg.bus_voltage = REGS::MMCHS::VS_3_0V;
    cfg.bus_width = REGS::MMCHS::WIDTH_1BIT;
    cfg.bus_freq_hz = INIT_FREQ_HZ;
    cfg.data_timeout = REGS::MMCHS::DTO_TCF_2_27;

    if (!g_mmc0.init(cfg)) {
        LOG_E(kTag, "MMC0 controller init failed");
        return false;
    }
    if (!g_mmc0.send_init_stream()) {
        LOG_E(kTag, "MMC0 80-clock init stream failed");
        return false;
    }

    // Try 4-bit 25 MHz first; fall back to conservative 1-bit 12 MHz for older SDSC cards.
    bool wide_ok = g_sd_card.init(/* wide */ true, TRANSFER_FREQ_HZ);
    uint32_t bus_bits = 4u;
    uint32_t freq_hz = TRANSFER_FREQ_HZ;
    if (!wide_ok) {
        LOG_W(kTag, "4-bit 25 MHz SD init failed; retrying 1-bit 12 MHz");
        if (!g_mmc0.init(cfg) || !g_mmc0.send_init_stream() ||
            !g_sd_card.init(/* wide */ false, kSafeFallbackFreqHz)) {
            LOG_E(kTag, "No microSD card detected on MMC0");
            return false;
        }
        bus_bits = 1u;
        freq_hz = kSafeFallbackFreqHz;
    }

    char prod[6]{};
    g_sd_card.product_name(prod);
    const uint32_t mib = static_cast<uint32_t>(g_sd_card.capacity_bytes() / (1024ull * 1024ull));
    LOG_I(kTag,
          "microSD ready: %s '%s', %lu blocks (%lu MiB), %lu-bit @ %lu MHz, mode=%s",
          CardTypeName(g_sd_card.type()),
          prod,
          static_cast<unsigned long>(g_sd_card.block_count()),
          static_cast<unsigned long>(mib),
          static_cast<unsigned long>(bus_bits),
          static_cast<unsigned long>(freq_hz / 1'000'000u),
          (AM335X_USB0_MSC_READ_ONLY != 0) ? "READ-ONLY" : "READ/WRITE");
    return true;
}

void UsbDeviceTask(void* param) {
    (void)param;

    g_sd_ready = InitMicroSd();
    g_ejected = false;

    const tusb_rhport_init_t dev_init = {
        TUSB_ROLE_DEVICE,
        (AM335X_USB0_HIGH_SPEED != 0) ? TUSB_SPEED_HIGH : TUSB_SPEED_FULL,
    };
    if (!tusb_rhport_init(kUsb0Rhport, &dev_init)) {
        LOG_E(kTag, "TinyUSB tusb_rhport_init(USB0, DEVICE) failed");
        vTaskDelete(nullptr);
        return;
    }
    for (;;) {
        tud_task();
    }
}

void MonitorTask(void* param) {
    (void)param;
    uint32_t last_resets = 0;
    uint32_t last_disconnects = 0;
#if AM335X_MSC_TRACE
    uint32_t last_reads = 0;
    uint32_t last_writes = 0;
    uint32_t last_errs = 0;
    uint32_t ticks = 0;
#endif

    for (;;) {
        Board::USR1.toggle();
        vTaskDelay(pdMS_TO_TICKS(500));
        const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
        if (s.bus_resets != last_resets || s.bus_disconnects != last_disconnects) {
            // The first reset is expected. Keep subsequent resets visible even
            // without the recorder, including a reconnect between monitor polls.
            if (s.bus_resets > 1u || s.bus_disconnects != last_disconnects) {
                LOG_I(kTag, "USB0 resets=%lu disconnects=%lu setups=%lu",
                      static_cast<unsigned long>(s.bus_resets),
                      static_cast<unsigned long>(s.bus_disconnects),
                      static_cast<unsigned long>(s.setup_packets));
            }
            last_resets = s.bus_resets;
            last_disconnects = s.bus_disconnects;
        }
#if AM335X_MSC_TRACE
        am335x_msc_trace_monitor();
        if (++ticks >= 4u) {
            ticks = 0;
            const uint32_t r = g_read_blocks;
            const uint32_t w = g_write_blocks;
            const uint32_t e = g_io_errors;
            if (r != last_reads || w != last_writes || e != last_errs) {
                last_reads = r;
                last_writes = w;
                last_errs = e;
                LOG_I(kTag,
                      "MSC stats: rd=%lu blks wr=%lu blks err=%lu (IRQs=%lu xfers=%lu)",
                      static_cast<unsigned long>(r),
                      static_cast<unsigned long>(w),
                      static_cast<unsigned long>(e),
                      static_cast<unsigned long>(s.irq_count),
                      static_cast<unsigned long>(s.xfer_completed));
            }
        }
#endif
    }
}

}  // namespace

extern "C" {

int am335x_tusb_printf(const char* format, ...) {
    if (ulPortInterruptNesting != 0u) {
        return 0;
    }
    static char s_line[160]{};
    static size_t s_len = 0;

    char chunk[128]{};
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(chunk, sizeof(chunk), format, args);
    va_end(args);
    if (n <= 0) {
        return 0;
    }

    const size_t count = static_cast<size_t>(n) < sizeof(chunk) ? static_cast<size_t>(n)
                                                                : (sizeof(chunk) - 1u);
    for (size_t i = 0; i < count; ++i) {
        const char c = chunk[i];
        if (c == '\r') continue;
        if (c == '\n') {
            if (s_len > 0) {
                s_line[s_len] = '\0';
                LOG_D("tusb", "%s", s_line);
                s_len = 0;
            }
        } else if (s_len + 1 < sizeof(s_line)) {
            s_line[s_len++] = c;
        }
    }
    return n;
}

void tud_mount_cb(void) {
    const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
    g_ejected = false;
    LOG_I(kTag,
          "USB0 MSC mounted (%s, addr=%u, IRQs=%lu, FIFO=%luB)",
          SpeedName(s.speed),
          unsigned(s.address),
          static_cast<unsigned long>(s.irq_count),
          static_cast<unsigned long>(s.fifo_used_bytes));
}

void tud_umount_cb(void) {
    LOG_I(kTag, "USB0 MSC unmounted");
}

void tud_suspend_cb(bool remote_wakeup_en) {
    (void)remote_wakeup_en;
    LOG_I(kTag, "USB0 MSC suspended");
}

void tud_resume_cb(void) {
    LOG_I(kTag, "USB0 MSC resumed");
}

// =============================================================================
// TinyUSB MSC SCSI Callbacks (LUN 0 -> MMC0 microSD)
// =============================================================================

void tud_msc_inquiry_cb(uint8_t lun,
                        uint8_t vendor_id[8],
                        uint8_t product_id[16],
                        uint8_t product_rev[4]) {
    (void)lun;
    static constexpr char kVid[] = "AM335x  ";
    static constexpr char kPid[] = "BBB microSD MSC ";
    static constexpr char kRev[] = "1.0 ";
    std::memcpy(vendor_id, kVid, 8u);
    std::memcpy(product_id, kPid, 16u);
    std::memcpy(product_rev, kRev, 4u);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    if (!g_sd_ready || g_ejected) {
        // Medium not present (0x3A / 0x00)
        tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3Au, 0x00u);
        return false;
    }
    return true;
}

void tud_msc_capacity_cb(uint8_t lun, uint32_t* block_count, uint16_t* block_size) {
    (void)lun;
    *block_count = g_sd_ready ? g_sd_card.block_count() : 0u;
    *block_size = static_cast<uint16_t>(BLOCK_SIZE);
}

bool tud_msc_is_writable_cb(uint8_t lun) {
    (void)lun;
#if AM335X_USB0_MSC_READ_ONLY
    return false;
#else
    return g_sd_ready && !g_ejected;
#endif
}

bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power_condition, bool start, bool load_eject) {
    (void)lun;
    (void)power_condition;
    if (load_eject) {
        if (start) {
            g_ejected = false;
            LOG_I(kTag, "Host loaded microSD medium");
        } else {
            g_ejected = true;
            LOG_I(kTag,
                  "Host safely ejected microSD (rd=%lu blks, wr=%lu blks, err=%lu)",
                  static_cast<unsigned long>(g_read_blocks),
                  static_cast<unsigned long>(g_write_blocks),
                  static_cast<unsigned long>(g_io_errors));
        }
    }
    return true;
}

int32_t tud_msc_read10_cb(uint8_t lun,
                          uint32_t lba,
                          uint32_t offset,
                          void* buffer,
                          uint32_t bufsize) {
    (void)lun;
    if (!g_sd_ready || g_ejected) {
        return TUD_MSC_RET_ERROR;
    }
    if (offset != 0u || (bufsize % BLOCK_SIZE) != 0u) {
        LOG_W(kTag, "Unaligned READ10 lba=%lu off=%lu len=%lu",
              static_cast<unsigned long>(lba),
              static_cast<unsigned long>(offset),
              static_cast<unsigned long>(bufsize));
        return TUD_MSC_RET_ERROR;
    }

    const uint32_t nblocks = bufsize / BLOCK_SIZE;
    if (lba >= g_sd_card.block_count() || nblocks > (g_sd_card.block_count() - lba)) {
        return TUD_MSC_RET_ERROR;
    }

    const Status st = g_sd_card.read_blocks(lba, static_cast<uint8_t*>(buffer), nblocks);
    if (st != Status::OK) {
        g_io_errors = g_io_errors + 1u;
        LOG_E(kTag, "SD READ10 failed lba=%lu n=%lu (%s)",
              static_cast<unsigned long>(lba),
              static_cast<unsigned long>(nblocks),
              SdStatusName(st));
        return TUD_MSC_RET_ERROR;
    }

    g_read_blocks += nblocks;
    Board::USR0.toggle();
    return static_cast<int32_t>(bufsize);
}

int32_t tud_msc_write10_cb(uint8_t lun,
                           uint32_t lba,
                           uint32_t offset,
                           uint8_t* buffer,
                           uint32_t bufsize) {
    (void)lun;
#if AM335X_USB0_MSC_READ_ONLY
    (void)lba;
    (void)offset;
    (void)buffer;
    (void)bufsize;
    return TUD_MSC_RET_ERROR;
#else
    if (!g_sd_ready || g_ejected) {
        return TUD_MSC_RET_ERROR;
    }
    if (offset != 0u || (bufsize % BLOCK_SIZE) != 0u) {
        LOG_W(kTag, "Unaligned WRITE10 lba=%lu off=%lu len=%lu",
              static_cast<unsigned long>(lba),
              static_cast<unsigned long>(offset),
              static_cast<unsigned long>(bufsize));
        return TUD_MSC_RET_ERROR;
    }

    const uint32_t nblocks = bufsize / BLOCK_SIZE;
    if (lba >= g_sd_card.block_count() || nblocks > (g_sd_card.block_count() - lba)) {
        return TUD_MSC_RET_ERROR;
    }

    const Status st = g_sd_card.write_blocks(lba, buffer, nblocks);
    if (st != Status::OK) {
        g_io_errors = g_io_errors + 1u;
        LOG_E(kTag, "SD WRITE10 failed lba=%lu n=%lu (%s)",
              static_cast<unsigned long>(lba),
              static_cast<unsigned long>(nblocks),
              SdStatusName(st));
        return TUD_MSC_RET_ERROR;
    }

    g_write_blocks += nblocks;
    Board::USR0.toggle();
    return static_cast<int32_t>(bufsize);
#endif
}

int32_t tud_msc_scsi_cb(uint8_t lun,
                        uint8_t const scsi_cmd[16],
                        void* buffer,
                        uint16_t bufsize) {
    (void)buffer;
    (void)bufsize;

    // Handle SYNCHRONIZE_CACHE(10) cleanly (all writes are synchronous through Card::write_blocks)
    if (scsi_cmd[0] == 0x35u) {
        return 0;
    }

    // All other non-builtin SCSI commands -> Illegal Request / Invalid Command Operation Code
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20u, 0x00u);
    return TUD_MSC_RET_ERROR;
}

}  // extern "C"

int main() {
    if (!EXAMPLES::InitFreeRtosBoard()) {
        for (;;) {}
    }

    LOG_I(kTag, "USB0 MSC microSD: HS allowed=%u buf=%u trace=%u",
          unsigned(AM335X_USB0_HIGH_SPEED), unsigned(CFG_TUD_MSC_EP_BUFSIZE),
          unsigned(AM335X_MSC_TRACE));

    if (!App::Logging::prepare_scheduler()) {
        LOG_E(kTag, "Logging mutex allocation failed");
        for (;;) {}
    }

    const BaseType_t ok_usb = xTaskCreate(UsbDeviceTask, "UsbMsc", 4096, nullptr, 3, nullptr);
    const BaseType_t ok_mon = xTaskCreate(MonitorTask, "Monitor", 1024, nullptr, 1, nullptr);

    if (ok_usb != pdPASS || ok_mon != pdPASS) {
        LOG_E(kTag, "FreeRTOS task creation failed");
        for (;;) {}
    }

    vTaskStartScheduler();
    for (;;) {}
}
