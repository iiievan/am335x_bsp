#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "BoardInit.hpp"
#include "DiskTools.hpp"
#include "FreeRTOS.h"
#include "hal/BootControl.hpp"
#include "hal/MMCSD/Card.hpp"
#include "hal/MMCSD/MMCSD.hpp"
#include "hal/USB/UsbTypes.hpp"
#include "hal/USB/tusb_dcd_am335x.hpp"
#include "hal/boards/beaglebone_black.hpp"
#include "log/log.h"
#include "logging.hpp"
#include "semphr.h"
#include "task.h"
#if defined(AM335X_FREERTOS_LOG_RTT) && AM335X_FREERTOS_LOG_RTT
#include "SEGGER_RTT.h"
#endif

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "tusb.h"
#if AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER
#include "device/dcd.h"
#include "drivers/pmic/Tps65217.hpp"
#include "UsbPowerGate.hpp"
#endif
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
using HAL::MMCSD::mmcsd1_t;
using HAL::MMCSD::Status;
using HAL::MMCSD::TRANSFER_FREQ_HZ;
using HAL::USB::PortId;
using HAL::USB::SpeedName;
using HAL::USB::TinyUsbDevice;

constexpr char kTag[] = "usb0_cm";
constexpr uint8_t kUsb0Rhport = static_cast<uint8_t>(PortId::kUsb0);
constexpr uint32_t kSafeFallbackFreqHz = 12'000'000u;

constexpr uint8_t kLunSd = 0u;
constexpr uint8_t kLunEmmc = 1u;
constexpr uint8_t kLunCount = 2u;



// LUN 0: microSD on MMC0 (auto-probed at boot, attached if present).
mmcsd0_t g_mmc0;
Card g_sd_card{g_mmc0};
SemaphoreHandle_t g_sd_mutex = nullptr;

volatile bool g_sd_ready = false;
volatile bool g_sd_ejected = false;
volatile bool g_sd_unit_attention = false;
volatile bool g_sd_read_only = (AM335X_USB0_MSC_READ_ONLY != 0);
uint32_t g_sd_bus_bits = 0;
uint32_t g_sd_freq_hz = 0;

volatile uint32_t g_sd_read_blocks = 0;
volatile uint32_t g_sd_write_blocks = 0;
volatile uint32_t g_sd_io_errors = 0;
volatile uint32_t g_sd_write_calls = 0;
volatile uint32_t g_sd_max_write_ms = 0;

// LUN 1: onboard eMMC on MMC1.
// Strictly console-controlled: untouched and EJECTED at boot, ALWAYS attaches in READ-ONLY mode,
// requires explicit 'emmc rw confirm' to unlock writes, and auto-relocks to RO on eject/unmount.
mmcsd1_t g_mmc1;
Card g_emmc_card{g_mmc1};
SemaphoreHandle_t g_emmc_mutex = nullptr;

volatile bool g_emmc_ready = false;
volatile bool g_emmc_ejected = true;
volatile bool g_emmc_unit_attention = false;
volatile bool g_emmc_read_only = true;
uint32_t g_emmc_bus_bits = 0;
uint32_t g_emmc_freq_hz = 0;
uint8_t g_emmc_ext_csd_rev = 0;

volatile uint32_t g_emmc_read_blocks = 0;
volatile uint32_t g_emmc_write_blocks = 0;
volatile uint32_t g_emmc_io_errors = 0;
volatile uint32_t g_emmc_write_calls = 0;
volatile uint32_t g_emmc_max_write_ms = 0;

// Active block-write diagnostic state (shared by LUN0/LUN1 since TinyUSB calls MSC sequentially).
volatile bool g_write_in_progress = false;
volatile uint8_t g_write_lun = 0;
volatile uint32_t g_write_started_ms = 0;
volatile bool g_cdc_ever_opened = false;
// Invalidates delayed CLI media operations across an unplug or a new configuration.
volatile uint32_t g_session = 0;
#if AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER
volatile bool g_usb_allowed = false;
volatile bool g_reset_requested = false;
#else
constexpr bool g_usb_allowed = true;
#endif

// Zero-overhead in-memory flight recorder (no UART/RTT I/O in USB hot path).
enum class EventKind : uint8_t {
    kNone = 0,
    kMount,
    kUmount,
    kSuspend,
    kResume,
    kCdcLineState,
    kCdcLineCoding,
    kCdcRx,
    kCdcTx,
    kMscMaxLun,
    kMscInquiry,
    kMscTur,
    kMscCapacity,
    kMscWritable,
    kMscStartStop,
    kMscScsi,
    kMscRead10,
    kMscWrite10,
};

struct FlightEvent {
    uint32_t ms;
    EventKind kind;
    uint8_t lun_or_arg;
    uint16_t flags;
    uint32_t val;
};

constexpr size_t kFlightCap = 32u;
FlightEvent g_flight[kFlightCap]{};
volatile uint32_t g_flight_head = 0;

const char* EventName(EventKind k) noexcept {
    switch (k) {
        case EventKind::kMount: return "MOUNT";
        case EventKind::kUmount: return "UMOUNT";
        case EventKind::kSuspend: return "SUSPEND";
        case EventKind::kResume: return "RESUME";
        case EventKind::kCdcLineState: return "CDC_LINE";
        case EventKind::kCdcLineCoding: return "CDC_CODE";
        case EventKind::kCdcRx: return "CDC_RX";
        case EventKind::kCdcTx: return "CDC_TX";
        case EventKind::kMscMaxLun: return "MSC_MAXLUN";
        case EventKind::kMscInquiry: return "MSC_INQ";
        case EventKind::kMscTur: return "MSC_TUR";
        case EventKind::kMscCapacity: return "MSC_CAP";
        case EventKind::kMscWritable: return "MSC_WR?";
        case EventKind::kMscStartStop: return "MSC_SSU";
        case EventKind::kMscScsi: return "MSC_SCSI";
        case EventKind::kMscRead10: return "MSC_RD10";
        case EventKind::kMscWrite10: return "MSC_WR10";
        default: return "-";
    }
}

void RecordEvent(EventKind kind, uint8_t a = 0u, uint16_t flags = 0u, uint32_t val = 0u) noexcept {
    const uint32_t idx = g_flight_head;
    g_flight[idx % kFlightCap] = FlightEvent{HAL::USB::NowMs(), kind, a, flags, val};
    g_flight_head = idx + 1u;
}

void DumpFlightLog(const char* reason) noexcept {
    const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
    const auto ep2 = TinyUsbDevice::GetEpDebug(PortId::kUsb0, 2u);
    const auto ep3 = TinyUsbDevice::GetEpDebug(PortId::kUsb0, 3u);
    LOG_W(kTag,
          "=== Flight dump (%s): %s addr=%u rst=%lu susp=%lu irqs=%lu xfers=%lu err=%lu ===",
          reason,
          SpeedName(s.speed),
          unsigned(s.address),
          static_cast<unsigned long>(s.bus_resets),
          static_cast<unsigned long>(s.bus_suspends),
          static_cast<unsigned long>(s.irq_count),
          static_cast<unsigned long>(s.xfer_completed),
          static_cast<unsigned long>(s.xfer_errors));
    LOG_W(kTag,
          "  EP2(CDC): TX=%04X RX=%04X CNT=%u IN(%u:%u/%u) OUT(%u:%u/%u) pkts=%lu hold=%lu",
          unsigned(ep2.txcsr), unsigned(ep2.rxcsr), unsigned(ep2.rxcount),
          unsigned(ep2.in_active), unsigned(ep2.in_xferred), unsigned(ep2.in_total),
          unsigned(ep2.out_active), unsigned(ep2.out_xferred), unsigned(ep2.out_total),
          static_cast<unsigned long>(ep2.rx_packets),
          static_cast<unsigned long>(ep2.rx_deferred_holds));
    LOG_W(kTag,
          "  EP3(MSC): TX=%04X RX=%04X CNT=%u IN(%u:%u/%u) OUT(%u:%u/%u) pkts=%lu hold=%lu",
          unsigned(ep3.txcsr), unsigned(ep3.rxcsr), unsigned(ep3.rxcount),
          unsigned(ep3.in_active), unsigned(ep3.in_xferred), unsigned(ep3.in_total),
          unsigned(ep3.out_active), unsigned(ep3.out_xferred), unsigned(ep3.out_total),
          static_cast<unsigned long>(ep3.rx_packets),
          static_cast<unsigned long>(ep3.rx_deferred_holds));
    const uint32_t head = g_flight_head;
    const uint32_t count = head < kFlightCap ? head : kFlightCap;
    const uint32_t start = head - count;
    for (uint32_t i = 0; i < count; ++i) {
        const auto e = g_flight[(start + i) % kFlightCap];
        LOG_W(kTag,
              "  ev[%02lu] t=%lu %-10s a=%u f=%04X v=%lu",
              static_cast<unsigned long>(i),
              static_cast<unsigned long>(e.ms),
              EventName(e.kind),
              unsigned(e.lun_or_arg),
              unsigned(e.flags),
              static_cast<unsigned long>(e.val));
    }
    LOG_W(kTag, "=== End flight dump ===");
}

const char* CardTypeName(CardType t) noexcept {
    switch (t) {
        case CardType::SD_V1: return "SD 1.x";
        case CardType::SD_V2: return "SD 2.0 SDSC";
        case CardType::SD_HC: return "SDHC/SDXC";
        case CardType::MMC: return "eMMC";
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

class ScopedMutex final {
   public:
    explicit ScopedMutex(SemaphoreHandle_t mutex, TickType_t timeout = pdMS_TO_TICKS(2000)) noexcept
        : mutex_(mutex) {
        if (mutex_ != nullptr) {
            locked_ = (xSemaphoreTake(mutex_, timeout) == pdTRUE);
        }
    }
    ~ScopedMutex() noexcept {
        if (locked_ && mutex_ != nullptr) {
            xSemaphoreGive(mutex_);
        }
    }
    [[nodiscard]] bool locked() const noexcept { return locked_; }

    ScopedMutex(const ScopedMutex&) = delete;
    ScopedMutex& operator=(const ScopedMutex&) = delete;

   private:
    SemaphoreHandle_t mutex_ = nullptr;
    bool locked_ = false;
};

bool InitMicroSdLocked() noexcept {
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
            g_sd_bus_bits = 0;
            g_sd_freq_hz = 0;
            return false;
        }
        bus_bits = 1u;
        freq_hz = kSafeFallbackFreqHz;
    }

    g_sd_bus_bits = bus_bits;
    g_sd_freq_hz = freq_hz;

    char prod[6]{};
    g_sd_card.product_name(prod);
    const uint32_t mib = static_cast<uint32_t>(g_sd_card.capacity_bytes() / (1024ull * 1024ull));
    LOG_I(kTag,
          "LUN0 microSD ready: %s '%s', %lu blocks (%lu MiB), %lu-bit @ %lu MHz, mode=%s",
          CardTypeName(g_sd_card.type()),
          prod,
          static_cast<unsigned long>(g_sd_card.block_count()),
          static_cast<unsigned long>(mib),
          static_cast<unsigned long>(bus_bits),
          static_cast<unsigned long>(freq_hz / 1'000'000u),
          g_sd_read_only ? "READ-ONLY" : "READ/WRITE");
    return true;
}

bool InitEmmcLocked() noexcept {
    constexpr REGS::MMCHS::e_BUS_WIDTH kWidths[] = {
        REGS::MMCHS::WIDTH_8BIT,
        REGS::MMCHS::WIDTH_4BIT,
        REGS::MMCHS::WIDTH_1BIT,
    };

    for (const auto width : kWidths) {
        if (!g_mmc1.init()) {
            LOG_E(kTag, "MMC1 controller init failed");
            g_emmc_bus_bits = 0;
            g_emmc_freq_hz = 0;
            g_emmc_ext_csd_rev = 0;
            return false;
        }
        if (g_emmc_card.init_emmc(width, TRANSFER_FREQ_HZ) && g_emmc_card.block_count() >= 2u) {
            g_emmc_bus_bits = static_cast<uint32_t>(width);
            // 96 MHz functional clock / divider ceil(96 / 25) = 4 -> 24 MHz legacy SDR.
            g_emmc_freq_hz = 24'000'000u;
            g_emmc_ext_csd_rev = g_emmc_card.ext_csd_revision();

            const uint32_t mib =
                static_cast<uint32_t>(g_emmc_card.capacity_bytes() / (1024ull * 1024ull));
            LOG_I(kTag,
                  "LUN1 eMMC ready: EXT_CSD rev=%u, %lu blocks (%lu MiB), %lu-bit @ %lu MHz "
                  "(state=%s, mode=%s)",
                  unsigned(g_emmc_ext_csd_rev),
                  static_cast<unsigned long>(g_emmc_card.block_count()),
                  static_cast<unsigned long>(mib),
                  static_cast<unsigned long>(g_emmc_bus_bits),
                  static_cast<unsigned long>(g_emmc_freq_hz / 1'000'000u),
                  g_emmc_ejected ? "EJECTED" : "ATTACHED",
                  g_emmc_read_only ? "READ-ONLY" : "READ/WRITE");
            return true;
        }
        LOG_W(kTag, "MMC1 %u-bit SDR eMMC init failed; trying narrower width", unsigned(width));
    }

    const auto& regs = g_mmc1.regs();
    LOG_E(kTag,
          "eMMC init failed on MMC1 (CMD%u STAT=%08lX PSTATE=%08lX)",
          unsigned(regs.CMD.b.INDX),
          static_cast<unsigned long>(regs.STAT.reg),
          static_cast<unsigned long>(regs.PSTATE.reg));
    g_emmc_bus_bits = 0;
    g_emmc_freq_hz = 0;
    g_emmc_ext_csd_rev = 0;
    return false;
}

void CdcWriteStr(const char* text) noexcept {
    if (!g_usb_allowed || !tud_cdc_connected() || text == nullptr) {
        return;
    }
    const size_t len = std::strlen(text);
    size_t sent = 0;
    while (g_usb_allowed && sent < len && tud_cdc_connected()) {
        const uint32_t chunk = tud_cdc_write(text + sent, static_cast<uint32_t>(len - sent));
        sent += chunk;
        if (sent < len) {
            tud_cdc_write_flush();
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }
    tud_cdc_write_flush();
    RecordEvent(EventKind::kCdcTx, 0u, static_cast<uint16_t>(len), static_cast<uint32_t>(sent));
}

void DetachAllForReset() noexcept {
#if AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER
    g_reset_requested = true;
#endif
    // Gracefully detach both media and re-lock eMMC to RO before disconnecting USB0.
    {
        const ScopedMutex lock_sd(g_sd_mutex);
        g_sd_ejected = true;
        g_sd_unit_attention = false;
    }
    {
        const ScopedMutex lock_emmc(g_emmc_mutex);
        g_emmc_ejected = true;
        g_emmc_unit_attention = false;
        g_emmc_read_only = true;
    }
    vTaskDelay(pdMS_TO_TICKS(150));
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(150));
}

void TriggerBoardReset(bool cold) noexcept {
    CdcWriteStr(cold ? "\r\nDetaching LUN0/LUN1 + USB0 and issuing AM335x COLD reset...\r\n"
                     : "\r\nDetaching LUN0/LUN1 + USB0 and issuing AM335x WARM reset...\r\n");
    LOG_I(kTag, "CDC CLI requested %s reset", cold ? "COLD" : "WARM");
    DetachAllForReset();
    if (cold) {
        HAL::BootControl::TriggerColdReset();
    } else {
        HAL::BootControl::TriggerWarmReset();
    }
}

void TriggerJtagDebugBoot() noexcept {
    if (!HAL::BootControl::RequestJtagDebugOnNextBoot()) {
        LOG_E(kTag, "Failed to arm RTC_SCRATCH0/1 for JTAG debug mode");
        CdcWriteStr(
            "\r\nError: failed to write/verify RTC_SCRATCH0/1 (aborting reset).\r\n> ");
        return;
    }
    LOG_I(kTag, "CDC CLI armed RTC_SCRATCH0/1 -> issuing WARM reset into MLO JTAG debug mode");
    CdcWriteStr(
        "\r\nRTC_SCRATCH0/1 armed for MLO JTAG debug mode ('CCCC' on UART0, WDT1 OFF, DDR untouched).\r\n"
        "Detaching LUN0/LUN1 + USB0 and issuing AM335x WARM reset...\r\n");
    DetachAllForReset();
    HAL::BootControl::TriggerWarmReset();
}

void PrintSdInfo() noexcept {
    char reply[256]{};
    const ScopedMutex lock(g_sd_mutex);
    if (!lock.locked()) {
        CdcWriteStr("\r\nSD mutex timeout\r\n> ");
        return;
    }
    if (!g_sd_ready) {
        CdcWriteStr("\r\nLUN0 microSD (MMC0): NOT DETECTED (run 'attach' after inserting card)\r\n> ");
        return;
    }

    char prod[6]{};
    g_sd_card.product_name(prod);
    const uint32_t mib = static_cast<uint32_t>(g_sd_card.capacity_bytes() / (1024ull * 1024ull));
    std::snprintf(reply,
                  sizeof(reply),
                  "\r\nLUN0 microSD (MMC0): %s '%s' %lu blks (%lu MiB) %lu-bit @ %lu MHz\r\n"
                  "  state=%s | mode=%s | rd=%lu blks | wr=%lu blks | err=%lu\r\n> ",
                  CardTypeName(g_sd_card.type()),
                  prod,
                  static_cast<unsigned long>(g_sd_card.block_count()),
                  static_cast<unsigned long>(mib),
                  static_cast<unsigned long>(g_sd_bus_bits),
                  static_cast<unsigned long>(g_sd_freq_hz / 1'000'000u),
                  g_sd_ejected ? "EJECTED" : "ATTACHED",
                  g_sd_read_only ? "READ-ONLY" : "READ/WRITE",
                  static_cast<unsigned long>(g_sd_read_blocks),
                  static_cast<unsigned long>(g_sd_write_blocks),
                  static_cast<unsigned long>(g_sd_io_errors));
    CdcWriteStr(reply);
}

void PrintEmmcInfo() noexcept {
    char reply[320]{};
    const ScopedMutex lock(g_emmc_mutex);
    if (!lock.locked()) {
        CdcWriteStr("\r\neMMC mutex timeout\r\n> ");
        return;
    }
    if (!g_emmc_ready) {
        std::snprintf(reply,
                      sizeof(reply),
                      "\r\nLUN1 eMMC (MMC1): NOT PROBED (protected by default)\r\n"
                      "  state=%s | mode=%s | run 'emmc probe' or 'emmc attach' (mounts READ-ONLY)\r\n> ",
                      g_emmc_ejected ? "EJECTED" : "ATTACHED",
                      g_emmc_read_only ? "READ-ONLY" : "READ/WRITE");
        CdcWriteStr(reply);
        return;
    }

    const uint32_t mib = static_cast<uint32_t>(g_emmc_card.capacity_bytes() / (1024ull * 1024ull));
    std::snprintf(reply,
                  sizeof(reply),
                  "\r\nLUN1 eMMC (MMC1): EXT_CSD rev=%u, %lu blks (%lu MiB) %lu-bit @ %lu MHz\r\n"
                  "  state=%s | mode=%s | rd=%lu blks | wr=%lu blks | err=%lu\r\n> ",
                  unsigned(g_emmc_ext_csd_rev),
                  static_cast<unsigned long>(g_emmc_card.block_count()),
                  static_cast<unsigned long>(mib),
                  static_cast<unsigned long>(g_emmc_bus_bits),
                  static_cast<unsigned long>(g_emmc_freq_hz / 1'000'000u),
                  g_emmc_ejected ? "EJECTED" : "ATTACHED",
                  g_emmc_read_only ? "READ-ONLY" : "READ/WRITE",
                  static_cast<unsigned long>(g_emmc_read_blocks),
                  static_cast<unsigned long>(g_emmc_write_blocks),
                  static_cast<unsigned long>(g_emmc_io_errors));
    CdcWriteStr(reply);
}

void HandleSdSwitchMode(bool want_ro) noexcept {
    const uint32_t session = g_session;
    bool was_attached = false;
    {
        const ScopedMutex lock(g_sd_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\nSD mutex timeout\r\n> ");
            return;
        }
        was_attached = !g_sd_ejected && g_sd_ready;
        g_sd_read_only = want_ro;
        if (was_attached) {
            // Briefly report medium removed so Windows re-queries MODE_SENSE write-protect.
            g_sd_ejected = true;
            g_sd_unit_attention = false;
        }
    }
    if (was_attached) {
        CdcWriteStr(want_ro ? "\r\nSwitching LUN0 microSD to READ-ONLY (re-mounting)..."
                            : "\r\nSwitching LUN0 microSD to READ/WRITE (re-mounting)...");
        vTaskDelay(pdMS_TO_TICKS(1200));
        const ScopedMutex lock(g_sd_mutex);
        if (session != g_session || !g_usb_allowed || !lock.locked()) return;
        if (lock.locked() && g_sd_ready) {
            g_sd_unit_attention = true;
            g_sd_ejected = false;
        }
    }
    LOG_I(kTag, "CLI switched LUN0 microSD mode -> %s", want_ro ? "READ-ONLY" : "READ/WRITE");
    CdcWriteStr(want_ro ? "\r\nLUN0 microSD mode: READ-ONLY\r\n> "
                        : "\r\nLUN0 microSD mode: READ/WRITE\r\n> ");
}

void HandleEmmcAttach() noexcept {
    const uint32_t session = g_session;
    bool ok = false;
    bool already_attached = false;
    bool switched_to_ro = false;
    {
        const ScopedMutex lock(g_emmc_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\neMMC mutex timeout\r\n> ");
            return;
        }
        if (!g_emmc_ready) {
            g_emmc_ready = InitEmmcLocked();
        }
        ok = g_emmc_ready;
        if (ok) {
            already_attached = !g_emmc_ejected;
            switched_to_ro = !g_emmc_read_only;
            // Safety policy: 'emmc attach' ALWAYS exposes LUN1 in READ-ONLY mode first.
            g_emmc_read_only = true;
            if (already_attached && switched_to_ro) {
                g_emmc_ejected = true;
                g_emmc_unit_attention = false;
            } else if (!already_attached) {
                g_emmc_unit_attention = true;
                g_emmc_ejected = false;
            }
        }
    }
    if (!ok) {
        CdcWriteStr("\r\neMMC attach failed: MMC1 initialization error\r\n> ");
        return;
    }
    if (already_attached && switched_to_ro) {
        CdcWriteStr("\r\nRe-mounting LUN1 eMMC in READ-ONLY mode...");
        vTaskDelay(pdMS_TO_TICKS(1200));
        const ScopedMutex lock(g_emmc_mutex);
        if (session != g_session || !g_usb_allowed || !lock.locked()) return;
        if (lock.locked() && g_emmc_ready) {
            g_emmc_read_only = true;
            g_emmc_unit_attention = true;
            g_emmc_ejected = false;
        }
    }
    LOG_I(kTag, "CLI attached LUN1 eMMC to host (mode=READ-ONLY)");
    CdcWriteStr(
        "\r\nLUN1 eMMC attached in READ-ONLY mode.\r\n"
        "To unlock write access, run 'emmc rw confirm'.\r\n> ");
}

void HandleEmmcEject() noexcept {
    {
        const ScopedMutex lock(g_emmc_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\neMMC mutex timeout\r\n> ");
            return;
        }
        g_emmc_ejected = true;
        g_emmc_unit_attention = false;
        g_emmc_read_only = true;
    }
    LOG_I(kTag, "CLI ejected LUN1 eMMC from host (re-locked to READ-ONLY)");
    CdcWriteStr("\r\nLUN1 eMMC detached from host (mode reset to READ-ONLY)\r\n> ");
}

void HandleEmmcRo() noexcept {
    const uint32_t session = g_session;
    bool was_attached = false;
    {
        const ScopedMutex lock(g_emmc_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\neMMC mutex timeout\r\n> ");
            return;
        }
        was_attached = g_emmc_ready && !g_emmc_ejected;
        g_emmc_read_only = true;
        if (was_attached) {
            g_emmc_ejected = true;
            g_emmc_unit_attention = false;
        }
    }
    if (was_attached) {
        CdcWriteStr("\r\nSwitching LUN1 eMMC to READ-ONLY (re-mounting)...");
        vTaskDelay(pdMS_TO_TICKS(1200));
        const ScopedMutex lock(g_emmc_mutex);
        if (session != g_session || !g_usb_allowed || !lock.locked()) return;
        if (lock.locked() && g_emmc_ready) {
            g_emmc_read_only = true;
            g_emmc_unit_attention = true;
            g_emmc_ejected = false;
        }
    }
    LOG_I(kTag, "CLI switched LUN1 eMMC mode -> READ-ONLY");
    CdcWriteStr("\r\nLUN1 eMMC mode: READ-ONLY\r\n> ");
}

void HandleEmmcRwConfirm() noexcept {
    const uint32_t session = g_session;
    bool attached = false;
    bool already_rw = false;
    {
        const ScopedMutex lock(g_emmc_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\neMMC mutex timeout\r\n> ");
            return;
        }
        attached = g_emmc_ready && !g_emmc_ejected;
        if (!attached) {
            g_emmc_read_only = true;
        } else {
            already_rw = !g_emmc_read_only;
            if (!already_rw) {
                // Keep write protection until the delay and session checks complete.
                // Re-cycle LUN1 so Windows clears its cached write-protect flag.
                g_emmc_ejected = true;
                g_emmc_unit_attention = false;
            }
        }
    }

    if (!attached) {
        CdcWriteStr(
            "\r\nRefused: LUN1 eMMC is EJECTED.\r\n"
            "Run 'emmc attach' first (mounts READ-ONLY), then 'emmc rw confirm'.\r\n> ");
        return;
    }

    if (!already_rw) {
        CdcWriteStr("\r\nUnlocking LUN1 eMMC for READ/WRITE (re-mounting)...");
        vTaskDelay(pdMS_TO_TICKS(1200));
        const ScopedMutex lock(g_emmc_mutex);
        if (session != g_session || !g_usb_allowed || !lock.locked()) return;
        if (!g_emmc_ready || !g_emmc_ejected) return;
        g_emmc_read_only = false;
        g_emmc_unit_attention = true;
        g_emmc_ejected = false;
    }

    LOG_W(kTag, "CLI unlocked LUN1 eMMC mode -> READ/WRITE");
    CdcWriteStr(
        "\r\nLUN1 eMMC mode: READ/WRITE (CAUTION: onboard eMMC is now writable!)\r\n"
        "Run 'emmc ro' or 'emmc eject' when done.\r\n> ");
}

void CdcPrintBridge(void*, const char* text) noexcept {
    CdcWriteStr(text);
}

bool CardReadBridge(void* ctx, uint32_t lba, uint8_t* buf, uint32_t count) noexcept {
    auto* const card = static_cast<Card*>(ctx);
    return card != nullptr && card->read_blocks(lba, buf, count) == Status::OK;
}

bool CardWriteBridge(void* ctx, uint32_t lba, const uint8_t* buf, uint32_t count) noexcept {
    auto* const card = static_cast<Card*>(ctx);
    return card != nullptr && card->write_blocks(lba, buf, count) == Status::OK;
}

bool CardSyncBridge(void* ctx) noexcept {
    auto* const card = static_cast<Card*>(ctx);
    return card != nullptr && card->wait_ready() == Status::OK;
}

size_t Tokenize(char* text, char* argv[], size_t max_args) noexcept {
    size_t argc = 0;
    char* p = text;
    while (*p != '\0' && argc < max_args) {
        while (*p == ' ' || *p == '\t') {
            ++p;
        }
        if (*p == '\0') {
            break;
        }
        argv[argc++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            ++p;
        }
        if (*p != '\0') {
            *p++ = '\0';
        }
    }
    return argc;
}

bool ParseTargetDrive(const char* tok, bool& is_emmc) noexcept {
    if (std::strcmp(tok, "sd") == 0 || std::strcmp(tok, "mmc0") == 0) {
        is_emmc = false;
        return true;
    }
    if (std::strcmp(tok, "emmc") == 0 || std::strcmp(tok, "mmc1") == 0) {
        is_emmc = true;
        return true;
    }
    return false;
}

bool ParseUint32(const char* tok, uint32_t& out) noexcept {
    if (tok == nullptr || tok[0] == '\0') {
        return false;
    }
    uint64_t val = 0;
    for (const char* p = tok; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        val = val * 10u + static_cast<uint64_t>(*p - '0');
        if (val > 0xFFFFFFFFull) {
            return false;
        }
    }
    out = static_cast<uint32_t>(val);
    return true;
}

// Acquires drive mutex, auto-probes card if needed, enforces EJECTED policy on destructive ops,
// and fills out a DiskTools::BlockDevice descriptor.
bool PrepareDiskAccessLocked(bool is_emmc,
                             bool require_ejected,
                             DiskTools::BlockDevice& dev_out) noexcept {
    if (is_emmc) {
        if (require_ejected && !g_emmc_ejected) {
            CdcWriteStr(
                "\r\nRefused: LUN1 eMMC is ATTACHED to host.\r\n"
                "Safely eject in OS and run 'emmc eject' before modifying partitions/FS.\r\n");
            return false;
        }
        if (!g_emmc_ready) {
            g_emmc_ready = InitEmmcLocked();
        }
        if (!g_emmc_ready) {
            CdcWriteStr("\r\neMMC (MMC1) is not ready.\r\n");
            return false;
        }
        dev_out = DiskTools::BlockDevice{
            1u, "LUN1 eMMC (MMC1)", g_emmc_card.block_count(), &g_emmc_card,
            CardReadBridge, CardWriteBridge, CardSyncBridge};
        return true;
    }

    if (require_ejected && !g_sd_ejected) {
        CdcWriteStr(
            "\r\nRefused: LUN0 microSD is ATTACHED to host.\r\n"
            "Safely eject in OS and run 'sd eject' before modifying partitions/FS.\r\n");
        return false;
    }
    if (!g_sd_ready) {
        g_sd_ready = InitMicroSdLocked();
    }
    if (!g_sd_ready) {
        CdcWriteStr("\r\nmicroSD (MMC0) card not detected.\r\n");
        return false;
    }
    dev_out = DiskTools::BlockDevice{
        0u, "LUN0 microSD (MMC0)", g_sd_card.block_count(), &g_sd_card,
        CardReadBridge, CardWriteBridge, CardSyncBridge};
    return true;
}

void PrintPartUsage() noexcept {
    CdcWriteStr(
        "\r\nPartition / format commands (all destructive ops require EJECTED LUN + 'confirm'):\r\n"
        "  part list <sd|emmc>                               - inspect MBR / GPT table\r\n"
        "  part bbb <sd|emmc> confirm                        - BBB layout (prepare_sd_card.py):\r\n"
        "                                                      p1=128MiB Active FAT32 'BOOT' (1KB clst)\r\n"
        "                                                      p2=rest exFAT 'DATA'\r\n"
        "  part single <sd|emmc> <fat16|fat32|exfat> [label] confirm\r\n"
        "                                                    - 1 partition spanning disk + format\r\n"
        "  part custom <sd|emmc> <mb1> [mb2] [mb3] [mb4|*] confirm\r\n"
        "                                                    - write 1..4 MBR slots ('*' = rest)\r\n"
        "  part type <sd|emmc> <1..4> <fat16|fat32|exfat|linux|hex> [boot|noboot] confirm\r\n"
        "                                                    - set MBR partition type / active flag\r\n"
        "  part wipe <sd|emmc> confirm                       - zero LBA 0..2047 + tail backup GPT\r\n"
        "  mkfs <sd|emmc> <1..4> <fat16|fat32|exfat> [label] confirm\r\n"
        "                                                    - format one existing MBR partition\r\n"
        "  Tip: omit 'confirm' on any destructive command for a dry-run preview.\r\n> ");
}

void HandlePartCommand(char* args[], size_t argc) noexcept {
    if (argc < 2u || std::strcmp(args[1], "help") == 0) {
        PrintPartUsage();
        return;
    }

    const char* sub = args[1];

    // Shorthand: 'part sd' / 'part emmc' -> 'part list sd|emmc'
    bool is_emmc = false;
    if (argc == 2u && ParseTargetDrive(sub, is_emmc)) {
        const ScopedMutex lock(is_emmc ? g_emmc_mutex : g_sd_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\nDrive mutex timeout\r\n> ");
            return;
        }
        DiskTools::BlockDevice dev{};
        if (PrepareDiskAccessLocked(is_emmc, false, dev)) {
            (void)DiskTools::PrintPartitionTable(dev, CdcPrintBridge, nullptr);
        }
        CdcWriteStr("> ");
        return;
    }

    if (std::strcmp(sub, "list") == 0 || std::strcmp(sub, "show") == 0) {
        if (argc != 3u || !ParseTargetDrive(args[2], is_emmc)) {
            CdcWriteStr("\r\nUsage: part list <sd|emmc>\r\n> ");
            return;
        }
        const ScopedMutex lock(is_emmc ? g_emmc_mutex : g_sd_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\nDrive mutex timeout\r\n> ");
            return;
        }
        DiskTools::BlockDevice dev{};
        if (PrepareDiskAccessLocked(is_emmc, false, dev)) {
            (void)DiskTools::PrintPartitionTable(dev, CdcPrintBridge, nullptr);
        }
        CdcWriteStr("> ");
        return;
    }

    if (std::strcmp(sub, "bbb") == 0 || std::strcmp(sub, "prepare") == 0) {
        if (argc < 3u || argc > 4u || !ParseTargetDrive(args[2], is_emmc)) {
            CdcWriteStr("\r\nUsage: part bbb <sd|emmc> confirm\r\n> ");
            return;
        }
        const bool confirmed = (argc == 4u && std::strcmp(args[3], "confirm") == 0);
        if (argc == 4u && !confirmed) {
            CdcWriteStr("\r\nUsage: part bbb <sd|emmc> confirm\r\n> ");
            return;
        }

        const ScopedMutex lock(is_emmc ? g_emmc_mutex : g_sd_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\nDrive mutex timeout\r\n> ");
            return;
        }
        DiskTools::BlockDevice dev{};
        if (!PrepareDiskAccessLocked(is_emmc, confirmed, dev)) {
            CdcWriteStr("> ");
            return;
        }
        if (!confirmed) {
            char msg[320]{};
            const uint32_t total_mib =
                static_cast<uint32_t>((uint64_t{dev.block_count} * BLOCK_SIZE) >> 20u);
            const uint32_t data_mib = (total_mib > 129u) ? (total_mib - 129u) : 0u;
            std::snprintf(msg,
                          sizeof(msg),
                          "\r\n[DRY-RUN] Plan for %s (%lu MiB):\r\n"
                          "  1) Wipe LBA 0..2047 (MBR/GPT/raw ROM SPL) + tail backup GPT\r\n"
                          "  2) p1: Active FAT32 'BOOT' @ LBA 2048, 128 MiB (1024 B cluster)\r\n"
                          "  3) p2: exFAT 'DATA' @ LBA 264192, ~%lu MiB (remaining space)\r\n"
                          "ALL DATA WILL BE ERASED. Run 'part bbb %s confirm' to execute.\r\n> ",
                          dev.name,
                          static_cast<unsigned long>(total_mib),
                          static_cast<unsigned long>(data_mib),
                          is_emmc ? "emmc" : "sd");
            CdcWriteStr(msg);
            return;
        }

        LOG_W(kTag, "CLI running 'part bbb' on %s", dev.name);
        if (DiskTools::FormatBbbLayout(dev, CdcPrintBridge, nullptr)) {
            CdcWriteStr(is_emmc ? "Next: run 'emmc attach' (RO) then 'emmc rw confirm' to copy files.\r\n> "
                                : "Next: run 'sd attach' to mount BOOT & DATA on host.\r\n> ");
        } else {
            CdcWriteStr("> ");
        }
        return;
    }

    if (std::strcmp(sub, "wipe") == 0) {
        if (argc < 3u || argc > 4u || !ParseTargetDrive(args[2], is_emmc)) {
            CdcWriteStr("\r\nUsage: part wipe <sd|emmc> confirm\r\n> ");
            return;
        }
        const bool confirmed = (argc == 4u && std::strcmp(args[3], "confirm") == 0);
        if (argc == 4u && !confirmed) {
            CdcWriteStr("\r\nUsage: part wipe <sd|emmc> confirm\r\n> ");
            return;
        }

        const ScopedMutex lock(is_emmc ? g_emmc_mutex : g_sd_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\nDrive mutex timeout\r\n> ");
            return;
        }
        DiskTools::BlockDevice dev{};
        if (!PrepareDiskAccessLocked(is_emmc, confirmed, dev)) {
            CdcWriteStr("> ");
            return;
        }
        if (!confirmed) {
            char msg[256]{};
            std::snprintf(msg,
                          sizeof(msg),
                          "\r\n[DRY-RUN] Will zero LBA 0..2047 (1 MiB) and last 33 sectors on %s.\r\n"
                          "Run 'part wipe %s confirm' to execute.\r\n> ",
                          dev.name,
                          is_emmc ? "emmc" : "sd");
            CdcWriteStr(msg);
            return;
        }

        LOG_W(kTag, "CLI running 'part wipe' on %s", dev.name);
        (void)DiskTools::WipeHeaders(dev, CdcPrintBridge, nullptr);
        CdcWriteStr("> ");
        return;
    }

    if (std::strcmp(sub, "single") == 0) {
        if (argc < 4u || argc > 6u || !ParseTargetDrive(args[2], is_emmc)) {
            CdcWriteStr("\r\nUsage: part single <sd|emmc> <fat16|fat32|exfat> [label] confirm\r\n> ");
            return;
        }
        DiskTools::FsKind fs{};
        if (!DiskTools::ParseFsKind(args[3], fs)) {
            CdcWriteStr("\r\nUnknown FS (expected fat16, fat32, or exfat)\r\n> ");
            return;
        }
        bool confirmed = false;
        const char* label = is_emmc ? "EMMC" : "SD";
        if (argc == 5u) {
            if (std::strcmp(args[4], "confirm") == 0) {
                confirmed = true;
            } else {
                label = args[4];
            }
        } else if (argc == 6u) {
            label = args[4];
            if (std::strcmp(args[5], "confirm") != 0) {
                CdcWriteStr("\r\nUsage: part single <sd|emmc> <fat16|fat32|exfat> [label] confirm\r\n> ");
                return;
            }
            confirmed = true;
        }

        const ScopedMutex lock(is_emmc ? g_emmc_mutex : g_sd_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\nDrive mutex timeout\r\n> ");
            return;
        }
        DiskTools::BlockDevice dev{};
        if (!PrepareDiskAccessLocked(is_emmc, confirmed, dev)) {
            CdcWriteStr("> ");
            return;
        }
        if (!confirmed) {
            char msg[256]{};
            std::snprintf(msg,
                          sizeof(msg),
                          "\r\n[DRY-RUN] Single %s partition '%s' across all of %s.\r\n"
                          "Run 'part single %s %s %s confirm' to execute.\r\n> ",
                          DiskTools::FsKindName(fs),
                          label,
                          dev.name,
                          is_emmc ? "emmc" : "sd",
                          args[3],
                          label);
            CdcWriteStr(msg);
            return;
        }

        LOG_W(kTag, "CLI running 'part single %s %s' on %s", args[3], label, dev.name);
        if (DiskTools::FormatSinglePartition(dev, fs, label, CdcPrintBridge, nullptr)) {
            CdcWriteStr(is_emmc ? "Next: run 'emmc attach' to expose volume on host.\r\n> "
                                : "Next: run 'sd attach' to expose volume on host.\r\n> ");
        } else {
            CdcWriteStr("> ");
        }
        return;
    }

    if (std::strcmp(sub, "custom") == 0) {
        if (argc < 4u || !ParseTargetDrive(args[2], is_emmc)) {
            CdcWriteStr("\r\nUsage: part custom <sd|emmc> <mb1> [mb2] [mb3] [mb4|*] confirm\r\n> ");
            return;
        }
        bool confirmed = false;
        size_t size_end = argc;
        if (std::strcmp(args[argc - 1u], "confirm") == 0) {
            confirmed = true;
            --size_end;
        }
        const size_t nparts = size_end - 3u;
        if (nparts == 0u || nparts > 4u) {
            CdcWriteStr("\r\nExpected 1..4 partition sizes in MiB (use '*' or 0 for remaining)\r\n> ");
            return;
        }
        uint32_t sizes_mib[4]{};
        for (size_t i = 0; i < nparts; ++i) {
            const char* tok = args[3u + i];
            if (std::strcmp(tok, "*") == 0 || std::strcmp(tok, "rest") == 0 ||
                std::strcmp(tok, "0") == 0) {
                sizes_mib[i] = 0u;
            } else if (!ParseUint32(tok, sizes_mib[i]) || sizes_mib[i] == 0u) {
                CdcWriteStr("\r\nInvalid partition size in MiB (positive integer or '*')\r\n> ");
                return;
            }
        }

        const ScopedMutex lock(is_emmc ? g_emmc_mutex : g_sd_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\nDrive mutex timeout\r\n> ");
            return;
        }
        DiskTools::BlockDevice dev{};
        if (!PrepareDiskAccessLocked(is_emmc, confirmed, dev)) {
            CdcWriteStr("> ");
            return;
        }
        if (!confirmed) {
            CdcWriteStr("\r\n[DRY-RUN] Custom MBR table (unformatted slots):\r\n");
            for (size_t i = 0; i < nparts; ++i) {
                char line_buf[96]{};
                if (sizes_mib[i] == 0u) {
                    std::snprintf(line_buf, sizeof(line_buf), "  p%u: remaining space\r\n",
                                  unsigned(i + 1u));
                } else {
                    std::snprintf(line_buf, sizeof(line_buf), "  p%u: %lu MiB\r\n",
                                  unsigned(i + 1u), static_cast<unsigned long>(sizes_mib[i]));
                }
                CdcWriteStr(line_buf);
            }
            CdcWriteStr("Append 'confirm' to write MBR, then format slots with 'mkfs'.\r\n> ");
            return;
        }

        LOG_W(kTag, "CLI running 'part custom' (%u parts) on %s", unsigned(nparts), dev.name);
        (void)DiskTools::WriteCustomPartitions(dev, sizes_mib, nparts, CdcPrintBridge, nullptr);
        CdcWriteStr("> ");
        return;
    }

    if (std::strcmp(sub, "type") == 0) {
        if (argc < 5u || argc > 7u || !ParseTargetDrive(args[2], is_emmc)) {
            CdcWriteStr(
                "\r\nUsage: part type <sd|emmc> <1..4> <fat16|fat32|exfat|linux|hex> [boot|noboot] confirm\r\n> ");
            return;
        }
        uint32_t pnum = 0;
        uint8_t mbr_type = 0;
        if (!ParseUint32(args[3], pnum) || pnum < 1u || pnum > 4u ||
            !DiskTools::ParsePartitionType(args[4], mbr_type)) {
            CdcWriteStr("\r\nInvalid slot (1..4) or partition type\r\n> ");
            return;
        }
        int8_t boot_ovr = -1;
        bool confirmed = false;
        for (size_t i = 5u; i < argc; ++i) {
            if (std::strcmp(args[i], "boot") == 0 || std::strcmp(args[i], "active") == 0) {
                boot_ovr = 1;
            } else if (std::strcmp(args[i], "noboot") == 0 ||
                       std::strcmp(args[i], "inactive") == 0) {
                boot_ovr = 0;
            } else if (std::strcmp(args[i], "confirm") == 0) {
                confirmed = true;
            } else {
                CdcWriteStr("\r\nUnexpected option (expected boot|noboot|confirm)\r\n> ");
                return;
            }
        }

        const ScopedMutex lock(is_emmc ? g_emmc_mutex : g_sd_mutex);
        if (!lock.locked()) {
            CdcWriteStr("\r\nDrive mutex timeout\r\n> ");
            return;
        }
        DiskTools::BlockDevice dev{};
        if (!PrepareDiskAccessLocked(is_emmc, confirmed, dev)) {
            CdcWriteStr("> ");
            return;
        }
        if (!confirmed) {
            char msg[192]{};
            std::snprintf(msg,
                          sizeof(msg),
                          "\r\n[DRY-RUN] Set %s p%lu type -> 0x%02X (%s). Append 'confirm' to apply.\r\n> ",
                          dev.name,
                          static_cast<unsigned long>(pnum),
                          unsigned(mbr_type),
                          DiskTools::MbrTypeName(mbr_type));
            CdcWriteStr(msg);
            return;
        }

        LOG_W(kTag, "CLI running 'part type' p%lu -> 0x%02X on %s",
              static_cast<unsigned long>(pnum), unsigned(mbr_type), dev.name);
        (void)DiskTools::SetPartitionType(dev, static_cast<uint8_t>(pnum), mbr_type, boot_ovr,
                                          CdcPrintBridge, nullptr);
        CdcWriteStr("> ");
        return;
    }

    PrintPartUsage();
}

void HandleMkfsCommand(char* args[], size_t argc) noexcept {
    bool is_emmc = false;
    if (argc < 4u || argc > 6u || !ParseTargetDrive(args[1], is_emmc)) {
        CdcWriteStr("\r\nUsage: mkfs <sd|emmc> <1..4> <fat16|fat32|exfat> [label] confirm\r\n> ");
        return;
    }
    uint32_t pnum = 0;
    DiskTools::FsKind fs{};
    if (!ParseUint32(args[2], pnum) || pnum < 1u || pnum > 4u ||
        !DiskTools::ParseFsKind(args[3], fs)) {
        CdcWriteStr("\r\nInvalid partition slot (1..4) or FS (fat16|fat32|exfat)\r\n> ");
        return;
    }

    bool confirmed = false;
    const char* label = "";
    if (argc == 5u) {
        if (std::strcmp(args[4], "confirm") == 0) {
            confirmed = true;
        } else {
            label = args[4];
        }
    } else if (argc == 6u) {
        label = args[4];
        if (std::strcmp(args[5], "confirm") != 0) {
            CdcWriteStr("\r\nUsage: mkfs <sd|emmc> <1..4> <fat16|fat32|exfat> [label] confirm\r\n> ");
            return;
        }
        confirmed = true;
    }

    const ScopedMutex lock(is_emmc ? g_emmc_mutex : g_sd_mutex);
    if (!lock.locked()) {
        CdcWriteStr("\r\nDrive mutex timeout\r\n> ");
        return;
    }
    DiskTools::BlockDevice dev{};
    if (!PrepareDiskAccessLocked(is_emmc, confirmed, dev)) {
        CdcWriteStr("> ");
        return;
    }
    if (!confirmed) {
        char msg[224]{};
        std::snprintf(msg,
                      sizeof(msg),
                      "\r\n[DRY-RUN] Format %s p%lu as %s (label='%s').\r\n"
                      "Append 'confirm' to execute.\r\n> ",
                      dev.name,
                      static_cast<unsigned long>(pnum),
                      DiskTools::FsKindName(fs),
                      label[0] != '\0' ? label : "-");
        CdcWriteStr(msg);
        return;
    }

    LOG_W(kTag, "CLI running 'mkfs' p%lu %s label='%s' on %s",
          static_cast<unsigned long>(pnum), DiskTools::FsKindName(fs), label, dev.name);
    CdcWriteStr("\r\n");
    (void)DiskTools::FormatPartition(dev, static_cast<uint8_t>(pnum), fs, label, 0u,
                                     CdcPrintBridge, nullptr);
    CdcWriteStr("> ");
}

void HandleCommand(char* raw_cmd) noexcept {
    // Trim leading/trailing ASCII spaces.
    while (*raw_cmd == ' ') {
        ++raw_cmd;
    }
    size_t len = std::strlen(raw_cmd);
    while (len > 0u && raw_cmd[len - 1u] == ' ') {
        raw_cmd[--len] = '\0';
    }

    const char* cmd = raw_cmd;
    char reply[384]{};
    if (cmd[0] == '\0') {
        CdcWriteStr("\r\n> ");
        return;
    }

    if (std::strcmp(cmd, "help") == 0) {
        CdcWriteStr(
            "\r\nCommands:\r\n"
            "  help            - show this help\r\n"
            "  stats           - USB0 DCD + LUN0 (microSD) + LUN1 (eMMC) stats\r\n"
            "  sd              - LUN0 microSD (MMC0) info and state\r\n"
            "  eject / attach  - detach/attach LUN0 microSD (aliases: 'sd eject', 'sd attach')\r\n"
            "  ro / rw         - switch LUN0 microSD mode (aliases: 'sd ro', 'sd rw')\r\n"
            "  emmc            - LUN1 onboard eMMC (MMC1) status (alias: 'emmc status')\r\n"
            "  emmc probe      - probe MMC1 without attaching LUN1 to host\r\n"
            "  emmc attach     - attach LUN1 eMMC to host in READ-ONLY mode\r\n"
            "  emmc ro         - lock LUN1 eMMC back to READ-ONLY\r\n"
            "  emmc rw confirm - unlock READ/WRITE on attached LUN1 eMMC\r\n"
            "  emmc eject      - detach LUN1 eMMC and reset mode to READ-ONLY\r\n"
            "  part            - MBR partition tool (type 'part help' for subcommands)\r\n"
            "  part bbb <sd|emmc> confirm - BBB layout (128MiB FAT32 BOOT + exFAT DATA)\r\n"
            "  mkfs <sd|emmc> <1..4> <fat16|fat32|exfat> [label] confirm - format slot\r\n"
            "  trace           - dump recent CDC/MSC USB event trace to RTT/UART0\r\n"
            "  led             - toggle USR0\r\n"
            "  uptime          - system uptime in ms\r\n"
            "  debug / jtag    - arm RTC_SCRATCH0 and warm-reset into MLO JTAG debug ('CCCC')\r\n"
            "  reboot          - warm SoC reset ('reboot cold' or 'reboot debug')\r\n> ");
        return;
    }

    if (std::strcmp(cmd, "stats") == 0) {
        const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
        std::snprintf(reply,
                      sizeof(reply),
                      "\r\nUSB0 DCD : %s addr=%u resets=%lu setups=%lu xfers=%lu errs=%lu "
                      "IRQs=%lu FIFO=%luB\r\n"
                      "LUN0 SD  : %s (%s) rd=%lu blks wr=%lu blks io_err=%lu\r\n"
                      "LUN1 eMMC: %s (%s) rd=%lu blks wr=%lu blks io_err=%lu\r\n> ",
                      SpeedName(s.speed),
                      unsigned(s.address),
                      static_cast<unsigned long>(s.bus_resets),
                      static_cast<unsigned long>(s.setup_packets),
                      static_cast<unsigned long>(s.xfer_completed),
                      static_cast<unsigned long>(s.xfer_errors),
                      static_cast<unsigned long>(s.irq_count),
                      static_cast<unsigned long>(s.fifo_used_bytes),
                      g_sd_ejected ? "EJECTED" : "ATTACHED",
                      g_sd_read_only ? "RO" : "RW",
                      static_cast<unsigned long>(g_sd_read_blocks),
                      static_cast<unsigned long>(g_sd_write_blocks),
                      static_cast<unsigned long>(g_sd_io_errors),
                      g_emmc_ejected ? "EJECTED" : "ATTACHED",
                      g_emmc_read_only ? "RO" : "RW",
                      static_cast<unsigned long>(g_emmc_read_blocks),
                      static_cast<unsigned long>(g_emmc_write_blocks),
                      static_cast<unsigned long>(g_emmc_io_errors));
        CdcWriteStr(reply);
        return;
    }

    if (std::strcmp(cmd, "sd") == 0 || std::strcmp(cmd, "sd status") == 0) {
        PrintSdInfo();
        return;
    }

    if (std::strcmp(cmd, "eject") == 0 || std::strcmp(cmd, "sd eject") == 0) {
        {
            const ScopedMutex lock(g_sd_mutex);
            g_sd_ejected = true;
            g_sd_unit_attention = false;
        }
        LOG_I(kTag, "CLI ejected microSD LUN0 from host");
        CdcWriteStr("\r\nLUN0 microSD detached from host\r\n> ");
        return;
    }

    if (std::strcmp(cmd, "attach") == 0 || std::strcmp(cmd, "sd attach") == 0) {
        bool ok = false;
        {
            const ScopedMutex lock(g_sd_mutex);
            if (lock.locked()) {
                if (!g_sd_ready) {
                    g_sd_ready = InitMicroSdLocked();
                }
                ok = g_sd_ready;
                if (ok) {
                    g_sd_unit_attention = true;
                    g_sd_ejected = false;
                }
            }
        }
        if (ok) {
            LOG_I(kTag, "CLI attached microSD LUN0 to host (mode=%s)",
                  g_sd_read_only ? "RO" : "RW");
            CdcWriteStr("\r\nLUN0 microSD attached to host\r\n> ");
        } else {
            CdcWriteStr("\r\nAttach failed: microSD card not detected on MMC0\r\n> ");
        }
        return;
    }

    if (std::strcmp(cmd, "ro") == 0 || std::strcmp(cmd, "sd ro") == 0) {
        HandleSdSwitchMode(true);
        return;
    }

    if (std::strcmp(cmd, "rw") == 0 || std::strcmp(cmd, "sd rw") == 0) {
        HandleSdSwitchMode(false);
        return;
    }

    if (std::strcmp(cmd, "emmc") == 0 || std::strcmp(cmd, "emmc status") == 0) {
        PrintEmmcInfo();
        return;
    }

    if (std::strcmp(cmd, "emmc probe") == 0) {
        bool ok = false;
        {
            const ScopedMutex lock(g_emmc_mutex);
            if (lock.locked()) {
                if (!g_emmc_ready) {
                    g_emmc_ready = InitEmmcLocked();
                }
                ok = g_emmc_ready;
            }
        }
        if (ok) {
            PrintEmmcInfo();
        } else {
            CdcWriteStr("\r\neMMC probe failed on MMC1\r\n> ");
        }
        return;
    }

    if (std::strcmp(cmd, "emmc attach") == 0) {
        HandleEmmcAttach();
        return;
    }

    if (std::strcmp(cmd, "emmc eject") == 0) {
        HandleEmmcEject();
        return;
    }

    if (std::strcmp(cmd, "emmc ro") == 0) {
        HandleEmmcRo();
        return;
    }

    if (std::strcmp(cmd, "emmc rw") == 0) {
        CdcWriteStr(
            "\r\nWrite protection guard active for LUN1 eMMC.\r\n"
            "1) Run 'emmc attach' (mounts READ-ONLY)\r\n"
            "2) Run 'emmc rw confirm' to explicitly enable writes\r\n> ");
        return;
    }

    if (std::strcmp(cmd, "emmc rw confirm") == 0) {
        HandleEmmcRwConfirm();
        return;
    }

    if (std::strcmp(cmd, "trace") == 0) {
        DumpFlightLog("cli");
        CdcWriteStr("\r\nFlight trace dumped to RTT/UART0\r\n> ");
        return;
    }

    if (std::strcmp(cmd, "uptime") == 0) {
        std::snprintf(reply,
                      sizeof(reply),
                      "\r\nUptime: %lu ms\r\n> ",
                      static_cast<unsigned long>(HAL::USB::NowMs()));
        CdcWriteStr(reply);
        return;
    }

    if (std::strcmp(cmd, "led") == 0) {
        Board::USR0.toggle();
        CdcWriteStr("\r\nUSR0 toggled\r\n> ");
        return;
    }

    if (std::strcmp(cmd, "debug") == 0 || std::strcmp(cmd, "jtag") == 0 ||
        std::strcmp(cmd, "reboot debug") == 0) {
        TriggerJtagDebugBoot();
        return;
    }

    if (std::strcmp(cmd, "reboot") == 0) {
        TriggerBoardReset(false);
        return;
    }

    if (std::strcmp(cmd, "reboot cold") == 0) {
        TriggerBoardReset(true);
        return;
    }

    if (std::strcmp(cmd, "part") == 0 || std::strncmp(cmd, "part ", 5u) == 0 ||
        std::strcmp(cmd, "mkfs") == 0 || std::strncmp(cmd, "mkfs ", 5u) == 0) {
        char cmd_copy[128]{};
        std::snprintf(cmd_copy, sizeof(cmd_copy), "%s", cmd);
        char* argv[10]{};
        const size_t argc = Tokenize(cmd_copy, argv, 10u);
        if (argc > 0u) {
            if (std::strcmp(argv[0], "part") == 0) {
                HandlePartCommand(argv, argc);
                return;
            }
            if (std::strcmp(argv[0], "mkfs") == 0) {
                HandleMkfsCommand(argv, argc);
                return;
            }
        }
    }

    std::snprintf(reply, sizeof(reply), "\r\nUnknown command '%s' (type 'help')\r\n> ", cmd);
    CdcWriteStr(reply);
}

void UsbDeviceTask(void* param) {
    (void)param;

    {
        const ScopedMutex lock(g_sd_mutex);
        g_sd_ready = InitMicroSdLocked();
        g_sd_ejected = !g_sd_ready;
        g_sd_unit_attention = false;
    }
    // LUN1 eMMC intentionally remains unprobed, EJECTED, and READ-ONLY until CDC CLI 'emmc attach'.
    {
        const ScopedMutex lock(g_emmc_mutex);
        g_emmc_ready = false;
        g_emmc_ejected = true;
        g_emmc_unit_attention = false;
        g_emmc_read_only = true;
    }

    const tusb_rhport_init_t dev_init = {
        TUSB_ROLE_DEVICE,
        (AM335X_USB0_HIGH_SPEED != 0) ? TUSB_SPEED_HIGH : TUSB_SPEED_FULL,
    };
    if (!tusb_rhport_init(kUsb0Rhport, &dev_init)) {
        LOG_E(kTag, "TinyUSB tusb_rhport_init(USB0, DEVICE) failed");
        vTaskDelete(nullptr);
        return;
    }
    LOG_I(kTag,
          "TinyUSB Composite task running on USB0 (IRQ 18, CDC + Dual-LUN MSC, HS allowed=%u, "
          "MSC buf=%uB; LUN1 eMMC EJECTED/RO)",
          unsigned(AM335X_USB0_HIGH_SPEED),
          unsigned(CFG_TUD_MSC_EP_BUFSIZE));

#if AM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER
    using DRIVERS::PMIC::Tps65217;
    // The pre-scheduler PMIC owner has released I2C0. Only this task uses it here.
    HAL::I2C::Master bus(REGS::I2C::AM335x_I2C_0_BASE);
    Tps65217 pmic(bus, HAL::USB::NowMs);
    UsbPower::Gate gate;
    bool bus_ready = false;
    bool read_failed = false;
    bool unplug_pending = false;
    uint32_t last = HAL::USB::NowMs() - UsbPower::kPollMs;
    LOG_I(kTag, "USB0 disconnected - waiting for stable external 5V (ACPWR)");
    for (;;) {
        // Software detach does not guarantee a hardware unplug interrupt.
        // Drain queued events first: the FreeRTOS queue send can block if full.
        if (unplug_pending && !tud_task_event_ready()) {
            dcd_event_bus_signal(kUsb0Rhport, DCD_EVENT_UNPLUGGED, false);
            tud_task_ext(0, false);
            unplug_pending = false;
        }
        const uint32_t now = HAL::USB::NowMs();
        if (!unplug_pending && !g_reset_requested && now - last >= UsbPower::kPollMs) {
            last = now;
            if (!bus_ready) bus_ready = bus.init(HAL::I2C::Speed::Standard) == HAL::I2C::Status::Ok;
            uint8_t status = 0;
            const bool ok = bus_ready && pmic.ReadReg(Tps65217::Reg::kStatus, status, 10u)
                                           == HAL::I2C::Status::Ok;
            if (!ok) {
                bus_ready = false;
                if (!read_failed) LOG_W(kTag, "USB0 disconnected - TPS65217 STATUS unavailable");
            }
            read_failed = !ok;
            const auto action = gate.sample(now, ok, status);
            if (action == UsbPower::Action::Disconnect) {
                g_session = g_session + 1u;
                g_usb_allowed = false;
                tud_disconnect();
                unplug_pending = true;
                LOG_W(kTag, "USB0 disconnected - %s (STATUS=%02X)",
                      ok ? "external 5V lost" : "PMIC read failed", unsigned(status));
            } else if (action == UsbPower::Action::Connect) {
                // Never inherit an eMMC write unlock from a previous power session.
                {
                    const ScopedMutex lock(g_emmc_mutex, portMAX_DELAY);
                    g_emmc_ejected = true;
                    g_emmc_read_only = true;
                    g_emmc_unit_attention = false;
                }
                if (!g_reset_requested) {
                    g_usb_allowed = true;
                    tud_connect();
                    LOG_I(kTag, "USB0 connect enabled - external 5V stable (STATUS=%02X)", unsigned(status));
                }
            }
        }
        // Bound idle sleep even if the USB cable is absent; poll in task context.
        tud_task_ext(10, false);
    }
#else
    for (;;) {
        tud_task();
    }
#endif
}

void CdcConsoleTask(void* param) {
    (void)param;
    char line[128]{};
    size_t line_len = 0;
    bool was_connected = false;
    bool prev_was_cr = false;
    uint32_t cli_session = g_session;

    for (;;) {
        if (cli_session != g_session) {
            cli_session = g_session;
            line_len = 0;
            prev_was_cr = false;
            was_connected = false;
        }
        const bool connected = g_usb_allowed && tud_cdc_connected();
        if (connected && !was_connected) {
            was_connected = true;
            g_cdc_ever_opened = true;
            line_len = 0;
            prev_was_cr = false;
            const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
            LOG_I(kTag,
                  "CDC host terminal opened (%s, addr=%u, IRQs=%lu, FIFO=%luB)",
                  SpeedName(s.speed),
                  unsigned(s.address),
                  static_cast<unsigned long>(s.irq_count),
                  static_cast<unsigned long>(s.fifo_used_bytes));
            CdcWriteStr(
                "\r\nAM335x BBB TinyUSB 0.21.0 Composite (CDC + LUN0 microSD + LUN1 eMMC)\r\n"
                "LUN1 eMMC is EJECTED & READ-ONLY by default ('emmc attach' -> 'emmc rw confirm').\r\n"
                "Type 'help' + Enter\r\n> ");
        } else if (!connected && was_connected) {
            was_connected = false;
            LOG_I(kTag, "CDC host terminal closed");
        }

        while (g_usb_allowed && tud_cdc_available() > 0u) {
            uint8_t buf[64]{};
            const uint32_t rx_session = g_session;
            const uint32_t n = tud_cdc_read(buf, sizeof(buf));
            if (n > 0u) {
                RecordEvent(EventKind::kCdcRx, buf[0], static_cast<uint16_t>(n), n);
            }
            for (uint32_t i = 0; i < n && g_usb_allowed && rx_session == g_session; ++i) {
                const char c = static_cast<char>(buf[i]);
                if (c == '\n' && prev_was_cr) {
                    prev_was_cr = false;
                    continue;
                }
                prev_was_cr = (c == '\r');
                if (c == '\r' || c == '\n') {
                    line[line_len] = '\0';
                    HandleCommand(line);
                    line_len = 0;
                } else if ((c == '\b' || c == 0x7Fu) && line_len > 0u) {
                    --line_len;
                    CdcWriteStr("\b \b");
                } else if (c >= 0x20 && c <= 0x7E && line_len + 1u < sizeof(line)) {
                    line[line_len++] = c;
                    tud_cdc_write_char(c);
                    tud_cdc_write_flush();
                }
            }
            Board::USR0.toggle();
        }

        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void MonitorTask(void* param) {
    (void)param;
    uint32_t last_sd_rd = 0;
    uint32_t last_sd_wr = 0;
    uint32_t last_sd_err = 0;
    uint32_t last_emmc_rd = 0;
    uint32_t last_emmc_wr = 0;
    uint32_t last_emmc_err = 0;
    TinyUsbDevice::EpDebug last_ep3{};
    uint32_t last_ep3_reset = 0;
    uint32_t last_resets = 0;
    uint32_t last_disconnects = 0;
    uint32_t last_suspends = 0;
    uint32_t last_resumes = 0;
    uint32_t stall_ticks = 0;
    bool stall_dumped = false;
    uint32_t flight_dumped_resets = 0;
    bool flight_dumped_cdc_susp = false;
    uint32_t ticks = 0;

    for (;;) {
        Board::USR1.toggle();
        vTaskDelay(pdMS_TO_TICKS(500));
        if (++ticks >= 4u) {
            ticks = 0;
            const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
            const auto ep3 = TinyUsbDevice::GetEpDebug(PortId::kUsb0, 3u);
            if (s.bus_resets != last_resets || s.bus_disconnects != last_disconnects ||
                s.bus_suspends != last_suspends || s.bus_resumes != last_resumes) {
                last_resets = s.bus_resets;
                last_disconnects = s.bus_disconnects;
                last_suspends = s.bus_suspends;
                last_resumes = s.bus_resumes;
                LOG_I(kTag, "USB0 bus counters: reset=%lu disconnect=%lu suspend=%lu resume=%lu",
                      static_cast<unsigned long>(last_resets),
                      static_cast<unsigned long>(last_disconnects),
                      static_cast<unsigned long>(last_suspends),
                      static_cast<unsigned long>(last_resumes));
                if (last_resets >= 3u && flight_dumped_resets == 0u) {
                    flight_dumped_resets = last_resets;
                    DumpFlightLog("multi-reset");
                } else if (g_cdc_ever_opened && last_suspends > 1u && !flight_dumped_cdc_susp) {
                    flight_dumped_cdc_susp = true;
                    DumpFlightLog("cdc-suspend");
                }
            }

            const uint32_t sr = g_sd_read_blocks;
            const uint32_t sw = g_sd_write_blocks;
            const uint32_t se = g_sd_io_errors;
            if (sr != last_sd_rd || sw != last_sd_wr || se != last_sd_err) {
                last_sd_rd = sr;
                last_sd_wr = sw;
                last_sd_err = se;
                LOG_I(kTag,
                      "LUN0 SD stats: rd=%lu blks wr=%lu blks err=%lu (IRQs=%lu xfers=%lu) "
                      "writes=%lu max_write=%lu ms",
                      static_cast<unsigned long>(sr),
                      static_cast<unsigned long>(sw),
                      static_cast<unsigned long>(se),
                      static_cast<unsigned long>(s.irq_count),
                      static_cast<unsigned long>(s.xfer_completed),
                      static_cast<unsigned long>(g_sd_write_calls),
                      static_cast<unsigned long>(g_sd_max_write_ms));
            }

            const uint32_t er = g_emmc_read_blocks;
            const uint32_t ew = g_emmc_write_blocks;
            const uint32_t ee = g_emmc_io_errors;
            if (er != last_emmc_rd || ew != last_emmc_wr || ee != last_emmc_err) {
                last_emmc_rd = er;
                last_emmc_wr = ew;
                last_emmc_err = ee;
                LOG_I(kTag,
                      "LUN1 eMMC stats: rd=%lu blks wr=%lu blks err=%lu (IRQs=%lu xfers=%lu) "
                      "writes=%lu max_write=%lu ms",
                      static_cast<unsigned long>(er),
                      static_cast<unsigned long>(ew),
                      static_cast<unsigned long>(ee),
                      static_cast<unsigned long>(s.irq_count),
                      static_cast<unsigned long>(s.xfer_completed),
                      static_cast<unsigned long>(g_emmc_write_calls),
                      static_cast<unsigned long>(g_emmc_max_write_ms));
            }

            if (g_write_in_progress && HAL::USB::NowMs() - g_write_started_ms >= 2000u) {
                LOG_W(kTag,
                      "%s WRITE10 still busy after %lu ms",
                      (g_write_lun == kLunEmmc) ? "MMC1 eMMC" : "MMC0 SD",
                      static_cast<unsigned long>(HAL::USB::NowMs() - g_write_started_ms));
            }

            // Detect lack of progress on EP3, independently of unrelated CDC interrupts.
            const bool mid_xfer =
                ep3.in_active || (ep3.out_active && ep3.out_total > 31u);
            const bool no_progress = ep3.rx_packets == last_ep3.rx_packets &&
                                     ep3.in_xferred == last_ep3.in_xferred &&
                                     ep3.in_total == last_ep3.in_total &&
                                     ep3.in_active == last_ep3.in_active &&
                                     ep3.out_xferred == last_ep3.out_xferred &&
                                     ep3.out_total == last_ep3.out_total &&
                                     ep3.out_active == last_ep3.out_active &&
                                     s.bus_resets == last_ep3_reset;
            if (mid_xfer && no_progress) {
                if (++stall_ticks >= 2u && !stall_dumped) {
                    stall_dumped = true;
                    LOG_W(kTag,
                          "EP3 stall diag: TXCSR=%04X RXCSR=%04X RXCNT=%u TXE=%04X RXE=%04X "
                          "EN0=%08lX RAW0=%08lX IN(%u:%u/%u) OUT(%u:%u/%u)",
                          unsigned(ep3.txcsr),
                          unsigned(ep3.rxcsr),
                          unsigned(ep3.rxcount),
                          unsigned(ep3.intrtxe),
                          unsigned(ep3.intrrxe),
                          static_cast<unsigned long>(ep3.irq_en0),
                          static_cast<unsigned long>(ep3.irq_raw0),
                          unsigned(ep3.in_active),
                          unsigned(ep3.in_xferred),
                          unsigned(ep3.in_total),
                          unsigned(ep3.out_active),
                          unsigned(ep3.out_xferred),
                          unsigned(ep3.out_total));
                    LOG_W(kTag,
                          "EP3 RX: ready=%u packets=%lu acked=%lu held=%lu overflow=%lu "
                          "frame=%u DEVCTL=%02X POWER=%02X DPBDIS=%04X RAW1=%08lX "
                          "DCDerr=%lu IO_busy=%u",
                          unsigned((ep3.rxcsr & HAL::USB::DevRxCsr::kPacketReady) != 0u),
                          static_cast<unsigned long>(ep3.rx_packets),
                          static_cast<unsigned long>(ep3.rx_acked),
                          static_cast<unsigned long>(ep3.rx_deferred_holds),
                          static_cast<unsigned long>(ep3.rx_overflows),
                          unsigned(ep3.frame), unsigned(ep3.devctl), unsigned(ep3.power),
                          unsigned(ep3.rx_dpb_disable), static_cast<unsigned long>(ep3.irq_raw1),
                          static_cast<unsigned long>(s.xfer_errors), unsigned(g_write_in_progress));
                    TinyUsbDevice::TraceEntry tr[TinyUsbDevice::kTraceCapacity]{};
                    const size_t ntr = TinyUsbDevice::CopyRecentTrace(
                        PortId::kUsb0, tr, TinyUsbDevice::kTraceCapacity);
                    for (size_t i = 0; i < ntr; ++i) {
                        LOG_W(kTag,
                              "  tr[%02u] t=%lu %s csr=%04X cnt=%u xfer=%u/%u",
                              unsigned(i),
                              static_cast<unsigned long>(tr[i].time_ms),
                              TinyUsbDevice::TraceKindName(tr[i].kind),
                              unsigned(tr[i].csr),
                              unsigned(tr[i].count),
                              unsigned(tr[i].xferred),
                              unsigned(tr[i].total));
                    }
                }
            } else {
                stall_ticks = 0;
                stall_dumped = false;
            }
            last_ep3 = ep3;
            last_ep3_reset = s.bus_resets;
        }
    }
}

int32_t HandleRead10(uint8_t lun,
                     Card& card,
                     SemaphoreHandle_t mutex,
                     volatile bool& ready,
                     volatile bool& ejected,
                     volatile uint32_t& read_blocks,
                     volatile uint32_t& io_errors,
                     uint32_t lba,
                     uint32_t offset,
                     void* buffer,
                     uint32_t bufsize) noexcept {
    const ScopedMutex lock(mutex);
    if (!lock.locked() || !ready || ejected) {
        tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3Au, 0x00u);
        return TUD_MSC_RET_ERROR;
    }
    if (offset != 0u || (bufsize % BLOCK_SIZE) != 0u) {
        LOG_W(kTag, "LUN%u unaligned READ10 lba=%lu off=%lu len=%lu",
              unsigned(lun),
              static_cast<unsigned long>(lba),
              static_cast<unsigned long>(offset),
              static_cast<unsigned long>(bufsize));
        return TUD_MSC_RET_ERROR;
    }

    const uint32_t nblocks = bufsize / BLOCK_SIZE;
    if (lba >= card.block_count() || nblocks > (card.block_count() - lba)) {
        return TUD_MSC_RET_ERROR;
    }

    const Status st = card.read_blocks(lba, static_cast<uint8_t*>(buffer), nblocks);
    if (st != Status::OK) {
        io_errors = io_errors + 1u;
        LOG_E(kTag, "LUN%u READ10 failed lba=%lu n=%lu (%s)",
              unsigned(lun),
              static_cast<unsigned long>(lba),
              static_cast<unsigned long>(nblocks),
              SdStatusName(st));
        return TUD_MSC_RET_ERROR;
    }

    read_blocks += nblocks;
    Board::USR0.toggle();
    return static_cast<int32_t>(bufsize);
}

int32_t HandleWrite10(uint8_t lun,
                      Card& card,
                      SemaphoreHandle_t mutex,
                      volatile bool& ready,
                      volatile bool& ejected,
                      volatile bool& read_only,
                      volatile uint32_t& write_blocks,
                      volatile uint32_t& io_errors,
                      volatile uint32_t& write_calls,
                      volatile uint32_t& max_write_ms,
                      uint32_t lba,
                      uint32_t offset,
                      uint8_t* buffer,
                      uint32_t bufsize) noexcept {
    const ScopedMutex lock(mutex);
    if (!lock.locked() || !ready || ejected || read_only) {
        if (read_only) {
            tud_msc_set_sense(lun, SCSI_SENSE_DATA_PROTECT, 0x27u, 0x00u);
        } else {
            tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3Au, 0x00u);
        }
        LOG_W(kTag,
              "LUN%u WRITE10 rejected (lock=%u ready=%u ej=%u ro=%u)",
              unsigned(lun),
              unsigned(lock.locked()),
              unsigned(ready),
              unsigned(ejected),
              unsigned(read_only));
        return TUD_MSC_RET_ERROR;
    }
    if (bufsize == 0u || offset != 0u || (bufsize % BLOCK_SIZE) != 0u) {
        LOG_W(kTag, "LUN%u unaligned WRITE10 lba=%lu off=%lu len=%lu",
              unsigned(lun),
              static_cast<unsigned long>(lba),
              static_cast<unsigned long>(offset),
              static_cast<unsigned long>(bufsize));
        return TUD_MSC_RET_ERROR;
    }

    const uint32_t nblocks = bufsize / BLOCK_SIZE;
    if (lba >= card.block_count() || nblocks > (card.block_count() - lba)) {
        return TUD_MSC_RET_ERROR;
    }

    g_write_lun = lun;
    g_write_started_ms = HAL::USB::NowMs();
    g_write_in_progress = true;
    write_calls = write_calls + 1u;
    const Status st = card.write_blocks(lba, buffer, nblocks);
    const uint32_t elapsed = HAL::USB::NowMs() - g_write_started_ms;
    g_write_in_progress = false;
    if (elapsed > max_write_ms) {
        max_write_ms = elapsed;
    }
    if (st != Status::OK) {
        io_errors = io_errors + 1u;
        LOG_E(kTag, "LUN%u WRITE10 failed lba=%lu n=%lu (%s)",
              unsigned(lun),
              static_cast<unsigned long>(lba),
              static_cast<unsigned long>(nblocks),
              SdStatusName(st));
        return TUD_MSC_RET_ERROR;
    }

    write_blocks += nblocks;
    Board::USR0.toggle();
    return static_cast<int32_t>(bufsize);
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
#if defined(AM335X_FREERTOS_LOG_RTT) && AM335X_FREERTOS_LOG_RTT
                // Non-blocking RTT-only output: polling UART0 (~5-6 ms/line) breaks USB timing.
                char rtt_buf[200]{};
                const int m = std::snprintf(rtt_buf, sizeof(rtt_buf), "[tusb %lu] %s\r\n",
                                            static_cast<unsigned long>(HAL::USB::NowMs()), s_line);
                if (m > 0) {
                    const size_t wr = static_cast<size_t>(m) < sizeof(rtt_buf)
                                          ? static_cast<size_t>(m)
                                          : (sizeof(rtt_buf) - 1u);
                    SEGGER_RTT_Write(0u, rtt_buf, static_cast<unsigned int>(wr));
                }
#else
                LOG_D("tusb", "%s", s_line);
#endif
                s_len = 0;
            }
        } else if (s_len + 1 < sizeof(s_line)) {
            s_line[s_len++] = c;
        }
    }
    return n;
}

void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts) {
    RecordEvent(EventKind::kCdcLineState, itf,
                static_cast<uint16_t>((dtr ? 1u : 0u) | (rts ? 2u : 0u)), 0u);
}

void tud_cdc_line_coding_cb(uint8_t itf, cdc_line_coding_t const* p_line_coding) {
    RecordEvent(EventKind::kCdcLineCoding, itf,
                p_line_coding ? static_cast<uint16_t>(p_line_coding->data_bits) : 0u,
                p_line_coding ? p_line_coding->bit_rate : 0u);
}

void tud_mount_cb(void) {
    g_session = g_session + 1u;
    const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
    RecordEvent(EventKind::kMount, s.address, static_cast<uint16_t>(s.speed), s.irq_count);
    if (g_sd_ready) {
        g_sd_ejected = false;
    }
    // Never auto-attach LUN1 eMMC on USB mount; enforce RO if it is currently ejected.
    if (g_emmc_ejected) {
        g_emmc_read_only = true;
    }
    LOG_I(kTag,
          "USB0 CDC+MSC mounted (%s, addr=%u, IRQs=%lu, FIFO=%luB; LUN0=%s LUN1=%s/%s)",
          SpeedName(s.speed),
          unsigned(s.address),
          static_cast<unsigned long>(s.irq_count),
          static_cast<unsigned long>(s.fifo_used_bytes),
          g_sd_ejected ? "EJECTED" : "ATTACHED",
          g_emmc_ejected ? "EJECTED" : "ATTACHED",
          g_emmc_read_only ? "RO" : "RW");
}

void tud_umount_cb(void) {
    g_session = g_session + 1u;
    RecordEvent(EventKind::kUmount, 0u, 0u, 0u);
    // Re-lock and detach eMMC whenever USB host disconnects.
    {
        const ScopedMutex lock(g_emmc_mutex);
        g_emmc_ejected = true;
        g_emmc_unit_attention = false;
        g_emmc_read_only = true;
    }
    LOG_I(kTag, "USB0 CDC+MSC unmounted (LUN1 eMMC detached & locked RO)");
}

void tud_suspend_cb(bool remote_wakeup_en) {
    RecordEvent(EventKind::kSuspend, static_cast<uint8_t>(remote_wakeup_en), 0u,
                TinyUsbDevice::GetStats(PortId::kUsb0).irq_count);
    LOG_I(kTag, "USB0 CDC+MSC suspended");
}

void tud_resume_cb(void) {
    RecordEvent(EventKind::kResume, 0u, 0u, TinyUsbDevice::GetStats(PortId::kUsb0).irq_count);
    LOG_I(kTag, "USB0 CDC+MSC resumed");
}

// =============================================================================
// TinyUSB MSC SCSI Callbacks (LUN 0 -> MMC0 microSD, LUN 1 -> MMC1 eMMC)
// =============================================================================

uint8_t tud_msc_get_maxlun_cb(void) {
    RecordEvent(EventKind::kMscMaxLun, kLunCount, 0u, 0u);
    return kLunCount;
}

void tud_msc_inquiry_cb(uint8_t lun,
                        uint8_t vendor_id[8],
                        uint8_t product_id[16],
                        uint8_t product_rev[4]) {
    static constexpr char kVid[] = "AM335x  ";
    static constexpr char kPidSd[] = "BBB microSD MSC ";
    static constexpr char kPidEmmc[] = "BBB eMMC MSC    ";
    static constexpr char kRev[] = "1.0 ";
    std::memcpy(vendor_id, kVid, 8u);
    std::memcpy(product_id, (lun == kLunEmmc) ? kPidEmmc : kPidSd, 16u);
    std::memcpy(product_rev, kRev, 4u);
    RecordEvent(EventKind::kMscInquiry, lun, 0u, 0u);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    if (lun == kLunSd) {
        if (!g_sd_ready || g_sd_ejected) {
            tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3Au, 0x00u);
            RecordEvent(EventKind::kMscTur, lun, 0x003Au, 0u);
            return false;
        }
        if (g_sd_unit_attention) {
            g_sd_unit_attention = false;
            tud_msc_set_sense(lun, SCSI_SENSE_UNIT_ATTENTION, 0x28u, 0x00u);
            RecordEvent(EventKind::kMscTur, lun, 0x0028u, 0u);
            return false;
        }
        return true;
    }
    if (lun == kLunEmmc) {
        if (!g_emmc_ready || g_emmc_ejected) {
            tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3Au, 0x00u);
            RecordEvent(EventKind::kMscTur, lun, 0x003Au, 0u);
            return false;
        }
        if (g_emmc_unit_attention) {
            g_emmc_unit_attention = false;
            tud_msc_set_sense(lun, SCSI_SENSE_UNIT_ATTENTION, 0x28u, 0x00u);
            RecordEvent(EventKind::kMscTur, lun, 0x0028u, 0u);
            return false;
        }
        return true;
    }
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x25u, 0x00u);
    RecordEvent(EventKind::kMscTur, lun, 0x0025u, 0u);
    return false;
}

void tud_msc_capacity_cb(uint8_t lun, uint32_t* block_count, uint16_t* block_size) {
    *block_size = static_cast<uint16_t>(BLOCK_SIZE);
    if (lun == kLunSd) {
        *block_count = (g_sd_ready && !g_sd_ejected) ? g_sd_card.block_count() : 0u;
    } else if (lun == kLunEmmc) {
        *block_count = (g_emmc_ready && !g_emmc_ejected) ? g_emmc_card.block_count() : 0u;
    } else {
        *block_count = 0u;
    }
    RecordEvent(EventKind::kMscCapacity, lun, *block_size, *block_count);
}

bool tud_msc_is_writable_cb(uint8_t lun) {
    if (lun == kLunSd) {
        return g_sd_ready && !g_sd_ejected && !g_sd_read_only;
    }
    if (lun == kLunEmmc) {
        return g_emmc_ready && !g_emmc_ejected && !g_emmc_read_only;
    }
    return false;
}

bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power_condition, bool start, bool load_eject) {
    (void)power_condition;
    if (!load_eject) {
        return true;
    }

    if (lun == kLunSd) {
        const ScopedMutex lock(g_sd_mutex);
        if (start) {
            if (!g_sd_ready) {
                g_sd_ready = InitMicroSdLocked();
            }
            if (g_sd_ready) {
                g_sd_unit_attention = true;
                g_sd_ejected = false;
                LOG_I(kTag, "Host loaded LUN0 microSD medium");
            }
        } else {
            g_sd_ejected = true;
            g_sd_unit_attention = false;
            LOG_I(kTag,
                  "Host safely ejected LUN0 microSD (rd=%lu blks, wr=%lu blks, err=%lu)",
                  static_cast<unsigned long>(g_sd_read_blocks),
                  static_cast<unsigned long>(g_sd_write_blocks),
                  static_cast<unsigned long>(g_sd_io_errors));
        }
        return true;
    }

    if (lun == kLunEmmc) {
        if (start) {
            // Console-only attach policy: reject host attempts to load LUN1 eMMC.
            LOG_W(kTag, "Host START_STOP load on LUN1 eMMC rejected (use CDC CLI 'emmc attach')");
            tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3Au, 0x00u);
            return false;
        }
        const ScopedMutex lock(g_emmc_mutex);
        g_emmc_ejected = true;
        g_emmc_unit_attention = false;
        g_emmc_read_only = true;
        LOG_I(kTag,
              "Host safely ejected LUN1 eMMC (rd=%lu blks, wr=%lu blks, err=%lu; locked RO)",
              static_cast<unsigned long>(g_emmc_read_blocks),
              static_cast<unsigned long>(g_emmc_write_blocks),
              static_cast<unsigned long>(g_emmc_io_errors));
        return true;
    }

    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x25u, 0x00u);
    return false;
}

int32_t tud_msc_read10_cb(uint8_t lun,
                          uint32_t lba,
                          uint32_t offset,
                          void* buffer,
                          uint32_t bufsize) {
    if (lun == kLunSd) {
        return HandleRead10(lun, g_sd_card, g_sd_mutex, g_sd_ready, g_sd_ejected,
                            g_sd_read_blocks, g_sd_io_errors, lba, offset, buffer, bufsize);
    }
    if (lun == kLunEmmc) {
        return HandleRead10(lun, g_emmc_card, g_emmc_mutex, g_emmc_ready, g_emmc_ejected,
                            g_emmc_read_blocks, g_emmc_io_errors, lba, offset, buffer, bufsize);
    }
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x25u, 0x00u);
    return TUD_MSC_RET_ERROR;
}

int32_t tud_msc_write10_cb(uint8_t lun,
                           uint32_t lba,
                           uint32_t offset,
                           uint8_t* buffer,
                           uint32_t bufsize) {
    if (!g_usb_allowed) return -1;
    if (lun == kLunSd) {
        return HandleWrite10(lun, g_sd_card, g_sd_mutex, g_sd_ready, g_sd_ejected, g_sd_read_only,
                             g_sd_write_blocks, g_sd_io_errors, g_sd_write_calls,
                             g_sd_max_write_ms, lba, offset, buffer, bufsize);
    }
    if (lun == kLunEmmc) {
        return HandleWrite10(lun, g_emmc_card, g_emmc_mutex, g_emmc_ready, g_emmc_ejected,
                             g_emmc_read_only, g_emmc_write_blocks, g_emmc_io_errors,
                             g_emmc_write_calls, g_emmc_max_write_ms, lba, offset, buffer,
                             bufsize);
    }
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x25u, 0x00u);
    return TUD_MSC_RET_ERROR;
}

int32_t tud_msc_scsi_cb(uint8_t lun,
                        uint8_t const scsi_cmd[16],
                        void* buffer,
                        uint16_t bufsize) {
    (void)buffer;
    (void)bufsize;

    RecordEvent(EventKind::kMscScsi, lun, scsi_cmd[0], bufsize);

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

    LOG_I(kTag,
          "AM335x FreeRTOS + TinyUSB 0.21.0 Composite (USB0 CDC ACM + LUN0 microSD + LUN1 eMMC)");

    if (!App::Logging::prepare_scheduler()) {
        LOG_E(kTag, "Logging mutex allocation failed");
        for (;;) {}
    }

    g_sd_mutex = xSemaphoreCreateMutex();
    g_emmc_mutex = xSemaphoreCreateMutex();
    if (g_sd_mutex == nullptr || g_emmc_mutex == nullptr) {
        LOG_E(kTag, "Storage arbitration mutex allocation failed");
        for (;;) {}
    }

    const BaseType_t ok_usb = xTaskCreate(UsbDeviceTask, "UsbComp", 4096, nullptr, 3, nullptr);
    const BaseType_t ok_cdc = xTaskCreate(CdcConsoleTask, "CdcCli", 3072, nullptr, 2, nullptr);
    const BaseType_t ok_mon = xTaskCreate(MonitorTask, "Monitor", 1024, nullptr, 1, nullptr);

    if (ok_usb != pdPASS || ok_cdc != pdPASS || ok_mon != pdPASS) {
        LOG_E(kTag, "FreeRTOS task creation failed");
        for (;;) {}
    }

    vTaskStartScheduler();
    for (;;) {}
}
