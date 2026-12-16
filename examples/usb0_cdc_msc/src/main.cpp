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
#include "semphr.h"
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

constexpr char kTag[] = "usb0_cm";
constexpr uint8_t kUsb0Rhport = static_cast<uint8_t>(PortId::kUsb0);
constexpr uint32_t kSafeFallbackFreqHz = 12'000'000u;

// AM335x TRM Table 8-193: PRM_DEVICE.PRM_RSTCTRL (base 0x44E0_0F00, mapped in Device MMU region).
constexpr uintptr_t kPrmRstCtrlAddr = 0x44E0'0F00u;
constexpr uint32_t kPrmRstGlobalWarmSw = 1u << 0;
constexpr uint32_t kPrmRstGlobalColdSw = 1u << 1;

mmcsd0_t g_mmc0;
Card g_sd_card{g_mmc0};
SemaphoreHandle_t g_sd_mutex = nullptr;

volatile bool g_sd_ready = false;
volatile bool g_ejected = false;
volatile bool g_unit_attention = false;
volatile bool g_read_only = (AM335X_USB0_MSC_READ_ONLY != 0);
uint32_t g_sd_bus_bits = 0;
uint32_t g_sd_freq_hz = 0;

volatile uint32_t g_read_blocks = 0;
volatile uint32_t g_write_blocks = 0;
volatile uint32_t g_io_errors = 0;
// Separate media latency from missing USB OUT data. Timestamps use the same
// monotonic timer as the DCD flight recorder.
volatile bool g_write_in_progress = false;
volatile uint32_t g_write_started_ms = 0;
volatile uint32_t g_max_write_ms = 0;
volatile uint32_t g_write_calls = 0;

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

class ScopedSdLock final {
   public:
    ScopedSdLock() noexcept {
        if (g_sd_mutex != nullptr) {
            locked_ = (xSemaphoreTake(g_sd_mutex, pdMS_TO_TICKS(2000)) == pdTRUE);
        }
    }
    ~ScopedSdLock() noexcept {
        if (locked_ && g_sd_mutex != nullptr) {
            xSemaphoreGive(g_sd_mutex);
        }
    }
    [[nodiscard]] bool locked() const noexcept { return locked_; }

    ScopedSdLock(const ScopedSdLock&) = delete;
    ScopedSdLock& operator=(const ScopedSdLock&) = delete;

   private:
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
          "microSD ready: %s '%s', %lu blocks (%lu MiB), %lu-bit @ %lu MHz, mode=%s",
          CardTypeName(g_sd_card.type()),
          prod,
          static_cast<unsigned long>(g_sd_card.block_count()),
          static_cast<unsigned long>(mib),
          static_cast<unsigned long>(bus_bits),
          static_cast<unsigned long>(freq_hz / 1'000'000u),
          g_read_only ? "READ-ONLY" : "READ/WRITE");
    return true;
}

void CdcWriteStr(const char* text) noexcept {
    if (!tud_cdc_connected() || text == nullptr) {
        return;
    }
    const size_t len = std::strlen(text);
    size_t sent = 0;
    while (sent < len && tud_cdc_connected()) {
        const uint32_t chunk = tud_cdc_write(text + sent, static_cast<uint32_t>(len - sent));
        sent += chunk;
        if (sent < len) {
            tud_cdc_write_flush();
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }
    tud_cdc_write_flush();
}

void TriggerBoardReset(bool cold) noexcept {
    CdcWriteStr(cold ? "\r\nDetaching USB0 and issuing AM335x COLD reset...\r\n"
                     : "\r\nDetaching USB0 and issuing AM335x WARM reset...\r\n");
    LOG_I(kTag, "CDC CLI requested %s reset", cold ? "COLD" : "WARM");

    // Gracefully detach microSD medium and disconnect USB0 pull-up before resetting SoC.
    {
        const ScopedSdLock lock;
        g_ejected = true;
    }
    vTaskDelay(pdMS_TO_TICKS(150));
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(150));

    HAL::USB::DataSyncBarrier();
    auto* const prm_rstctrl = reinterpret_cast<volatile uint32_t*>(kPrmRstCtrlAddr);
    *prm_rstctrl = cold ? kPrmRstGlobalColdSw : kPrmRstGlobalWarmSw;
    HAL::USB::DataSyncBarrier();
    for (;;) {}
}

void PrintSdInfo() noexcept {
    char reply[256]{};
    const ScopedSdLock lock;
    if (!lock.locked()) {
        CdcWriteStr("\r\nSD mutex timeout\r\n> ");
        return;
    }
    if (!g_sd_ready) {
        CdcWriteStr("\r\nmicroSD: NOT DETECTED (run 'attach' after inserting card)\r\n> ");
        return;
    }

    char prod[6]{};
    g_sd_card.product_name(prod);
    const uint32_t mib = static_cast<uint32_t>(g_sd_card.capacity_bytes() / (1024ull * 1024ull));
    std::snprintf(reply,
                  sizeof(reply),
                  "\r\nmicroSD: %s '%s' %lu blks (%lu MiB) %lu-bit @ %lu MHz\r\n"
                  "MSC LUN0: %s | mode=%s | rd=%lu blks | wr=%lu blks | err=%lu\r\n> ",
                  CardTypeName(g_sd_card.type()),
                  prod,
                  static_cast<unsigned long>(g_sd_card.block_count()),
                  static_cast<unsigned long>(mib),
                  static_cast<unsigned long>(g_sd_bus_bits),
                  static_cast<unsigned long>(g_sd_freq_hz / 1'000'000u),
                  g_ejected ? "EJECTED" : "ATTACHED",
                  g_read_only ? "READ-ONLY" : "READ/WRITE",
                  static_cast<unsigned long>(g_read_blocks),
                  static_cast<unsigned long>(g_write_blocks),
                  static_cast<unsigned long>(g_io_errors));
    CdcWriteStr(reply);
}

void HandleCommand(const char* cmd) noexcept {
    char reply[256]{};
    if (cmd[0] == '\0') {
        CdcWriteStr("\r\n> ");
        return;
    }

    if (std::strcmp(cmd, "help") == 0) {
        CdcWriteStr(
            "\r\nCommands:\r\n"
            "  help        - show this help\r\n"
            "  stats       - USB0 DCD + MSC block transfer stats\r\n"
            "  sd          - microSD card info and LUN0 state\r\n"
            "  eject       - detach microSD from USB host (safe before reset/local access)\r\n"
            "  attach      - re-attach microSD to USB host (re-inits MMC0 if needed)\r\n"
            "  ro / rw     - switch microSD write protection (re-cycles LUN0 if attached)\r\n"
            "  led         - toggle USR0\r\n"
            "  uptime      - system uptime in ms\r\n"
            "  reboot      - warm SoC reset (or 'reboot cold' for cold reset)\r\n> ");
        return;
    }

    if (std::strcmp(cmd, "stats") == 0) {
        const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
        std::snprintf(reply,
                      sizeof(reply),
                      "\r\nUSB0 DCD: %s addr=%u resets=%lu setups=%lu xfers=%lu errs=%lu "
                      "IRQs=%lu FIFO=%luB\r\n"
                      "USB0 MSC: %s (%s) rd=%lu blks wr=%lu blks io_err=%lu\r\n> ",
                      SpeedName(s.speed),
                      unsigned(s.address),
                      static_cast<unsigned long>(s.bus_resets),
                      static_cast<unsigned long>(s.setup_packets),
                      static_cast<unsigned long>(s.xfer_completed),
                      static_cast<unsigned long>(s.xfer_errors),
                      static_cast<unsigned long>(s.irq_count),
                      static_cast<unsigned long>(s.fifo_used_bytes),
                      g_ejected ? "EJECTED" : "ATTACHED",
                      g_read_only ? "RO" : "RW",
                      static_cast<unsigned long>(g_read_blocks),
                      static_cast<unsigned long>(g_write_blocks),
                      static_cast<unsigned long>(g_io_errors));
        CdcWriteStr(reply);
        return;
    }

    if (std::strcmp(cmd, "sd") == 0) {
        PrintSdInfo();
        return;
    }

    if (std::strcmp(cmd, "eject") == 0) {
        {
            const ScopedSdLock lock;
            g_ejected = true;
            g_unit_attention = false;
        }
        LOG_I(kTag, "CLI ejected microSD LUN0 from host");
        CdcWriteStr("\r\nLUN0 microSD detached from host\r\n> ");
        return;
    }

    if (std::strcmp(cmd, "attach") == 0) {
        bool ok = false;
        {
            const ScopedSdLock lock;
            if (lock.locked()) {
                if (!g_sd_ready) {
                    g_sd_ready = InitMicroSdLocked();
                }
                ok = g_sd_ready;
                if (ok) {
                    g_unit_attention = true;
                    g_ejected = false;
                }
            }
        }
        if (ok) {
            LOG_I(kTag, "CLI attached microSD LUN0 to host (mode=%s)",
                  g_read_only ? "RO" : "RW");
            CdcWriteStr("\r\nLUN0 microSD attached to host\r\n> ");
        } else {
            CdcWriteStr("\r\nAttach failed: microSD card not detected on MMC0\r\n> ");
        }
        return;
    }

    if (std::strcmp(cmd, "ro") == 0 || std::strcmp(cmd, "rw") == 0) {
        const bool want_ro = (std::strcmp(cmd, "ro") == 0);
        const bool was_attached = !g_ejected && g_sd_ready;
        {
            const ScopedSdLock lock;
            g_read_only = want_ro;
            if (was_attached) {
                // Briefly report medium removed so Windows re-queries MODE_SENSE write-protect.
                g_ejected = true;
            }
        }
        if (was_attached) {
            CdcWriteStr(want_ro ? "\r\nSwitching LUN0 to READ-ONLY (re-mounting)..."
                                : "\r\nSwitching LUN0 to READ/WRITE (re-mounting)...");
            vTaskDelay(pdMS_TO_TICKS(1200));
            const ScopedSdLock lock;
            g_unit_attention = true;
            g_ejected = false;
        }
        LOG_I(kTag, "CLI switched LUN0 mode -> %s", want_ro ? "READ-ONLY" : "READ/WRITE");
        CdcWriteStr(want_ro ? "\r\nLUN0 mode: READ-ONLY\r\n> "
                            : "\r\nLUN0 mode: READ/WRITE\r\n> ");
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

    if (std::strcmp(cmd, "reboot") == 0) {
        TriggerBoardReset(false);
        return;
    }

    if (std::strcmp(cmd, "reboot cold") == 0) {
        TriggerBoardReset(true);
        return;
    }

    std::snprintf(reply, sizeof(reply), "\r\nUnknown command '%s' (type 'help')\r\n> ", cmd);
    CdcWriteStr(reply);
}

void UsbDeviceTask(void* param) {
    (void)param;

    {
        const ScopedSdLock lock;
        g_sd_ready = InitMicroSdLocked();
        g_ejected = !g_sd_ready;
        g_unit_attention = false;
    }

    const tusb_rhport_init_t dev_init = {
        TUSB_ROLE_DEVICE,
        (AM335X_USB0_HS_NEGOTIATION != 0) ? TUSB_SPEED_HIGH : TUSB_SPEED_FULL,
    };
    if (!tusb_rhport_init(kUsb0Rhport, &dev_init)) {
        LOG_E(kTag, "TinyUSB tusb_rhport_init(USB0, DEVICE) failed");
        vTaskDelete(nullptr);
        return;
    }
    LOG_I(kTag,
          "TinyUSB Composite task running on USB0 (IRQ 18, CDC ACM + MSC, MSC buf=%uB)",
          unsigned(CFG_TUD_MSC_EP_BUFSIZE));

    for (;;) {
        tud_task();
    }
}

void CdcConsoleTask(void* param) {
    (void)param;
    char line[96]{};
    size_t line_len = 0;
    bool was_connected = false;

    for (;;) {
        const bool connected = tud_cdc_connected();
        if (connected && !was_connected) {
            was_connected = true;
            line_len = 0;
            const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
            LOG_I(kTag,
                  "CDC host terminal opened (%s, addr=%u, IRQs=%lu, FIFO=%luB)",
                  SpeedName(s.speed),
                  unsigned(s.address),
                  static_cast<unsigned long>(s.irq_count),
                  static_cast<unsigned long>(s.fifo_used_bytes));
            CdcWriteStr(
                "\r\nAM335x BBB TinyUSB 0.21.0 Composite (CDC + microSD MSC)\r\n"
                "Type 'help' + Enter\r\n> ");
        } else if (!connected && was_connected) {
            was_connected = false;
            LOG_I(kTag, "CDC host terminal closed");
        }

        while (tud_cdc_available() > 0u) {
            uint8_t buf[64]{};
            const uint32_t n = tud_cdc_read(buf, sizeof(buf));
            for (uint32_t i = 0; i < n; ++i) {
                const char c = static_cast<char>(buf[i]);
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
    uint32_t last_reads = 0;
    uint32_t last_writes = 0;
    uint32_t last_errs = 0;
    TinyUsbDevice::EpDebug last_ep3{};
    uint32_t last_ep3_reset = 0;
    uint32_t last_resets = 0;
    uint32_t last_disconnects = 0;
    uint32_t last_suspends = 0;
    uint32_t last_resumes = 0;
    uint32_t stall_ticks = 0;
    bool stall_dumped = false;
    uint32_t ticks = 0;

    for (;;) {
        Board::USR1.toggle();
        vTaskDelay(pdMS_TO_TICKS(500));
        if (++ticks >= 4u) {
            ticks = 0;
            const uint32_t r = g_read_blocks;
            const uint32_t w = g_write_blocks;
            const uint32_t e = g_io_errors;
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
            }
            if (r != last_reads || w != last_writes || e != last_errs) {
                last_reads = r;
                last_writes = w;
                last_errs = e;
                LOG_I(kTag,
                      "MSC stats: rd=%lu blks wr=%lu blks err=%lu (IRQs=%lu xfers=%lu) "
                      "writes=%lu max_write=%lu ms",
                      static_cast<unsigned long>(r),
                      static_cast<unsigned long>(w),
                      static_cast<unsigned long>(e),
                      static_cast<unsigned long>(s.irq_count),
                      static_cast<unsigned long>(s.xfer_completed),
                      static_cast<unsigned long>(g_write_calls),
                      static_cast<unsigned long>(g_max_write_ms));
                LOG_I(kTag, "MSC RX: packets=%lu acked=%lu held=%lu overflow=%lu",
                      static_cast<unsigned long>(ep3.rx_packets),
                      static_cast<unsigned long>(ep3.rx_acked),
                      static_cast<unsigned long>(ep3.rx_deferred_holds),
                      static_cast<unsigned long>(ep3.rx_overflows));
            }

            if (g_write_in_progress &&
                HAL::USB::NowMs() - g_write_started_ms >= 2000u) {
                LOG_W(kTag, "MMC0 WRITE10 still busy after %lu ms",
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
                          "DCDerr=%lu SD_busy=%u",
                          unsigned((ep3.rxcsr & HAL::USB::DevRxCsr::kPacketReady) != 0u),
                          static_cast<unsigned long>(ep3.rx_packets),
                          static_cast<unsigned long>(ep3.rx_acked),
                          static_cast<unsigned long>(ep3.rx_deferred_holds),
                          static_cast<unsigned long>(ep3.rx_overflows),
                          unsigned(ep3.frame), unsigned(ep3.devctl), unsigned(ep3.power),
                          unsigned(ep3.rx_dpb_disable), static_cast<unsigned long>(ep3.irq_raw1),
                          static_cast<unsigned long>(s.xfer_errors), unsigned(g_write_in_progress));
                    LOG_W(kTag,
                          "EP3 CBW: op=%02X dir=%02X lba=%lu blks=%u len=%lu rx_done=%lu+%u "
                          "(pkts=%lu holds=%lu drn=%lu short=%lu empty=%lu)",
                          unsigned(ep3.last_cbw_cmd),
                          unsigned(ep3.last_cbw_dir),
                          static_cast<unsigned long>(ep3.last_cbw_lba),
                          unsigned(ep3.last_cbw_blocks),
                          static_cast<unsigned long>(ep3.last_cbw_len),
                          static_cast<unsigned long>(ep3.cbw_out_bytes),
                          unsigned(ep3.out_xferred),
                          static_cast<unsigned long>(ep3.rx_packets),
                          static_cast<unsigned long>(ep3.rx_deferred_holds),
                          static_cast<unsigned long>(ep3.rx_task_drains),
                          static_cast<unsigned long>(ep3.rx_short_pkts),
                          static_cast<unsigned long>(ep3.rx_spurious_irqs));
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
    if (g_sd_ready) {
        g_ejected = false;
    }
    LOG_I(kTag,
          "USB0 CDC+MSC mounted (%s, addr=%u, IRQs=%lu, FIFO=%luB)",
          SpeedName(s.speed),
          unsigned(s.address),
          static_cast<unsigned long>(s.irq_count),
          static_cast<unsigned long>(s.fifo_used_bytes));
}

void tud_umount_cb(void) {
    LOG_I(kTag, "USB0 CDC+MSC unmounted");
}

void tud_suspend_cb(bool remote_wakeup_en) {
    (void)remote_wakeup_en;
    LOG_I(kTag, "USB0 CDC+MSC suspended");
}

void tud_resume_cb(void) {
    LOG_I(kTag, "USB0 CDC+MSC resumed");
}

// =============================================================================
// TinyUSB MSC SCSI Callbacks (LUN 0 -> MMC0 microSD, guarded by g_sd_mutex)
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
    if (g_unit_attention) {
        g_unit_attention = false;
        // Not Ready to Ready Change, Medium May Have Changed (0x28 / 0x00)
        tud_msc_set_sense(lun, SCSI_SENSE_UNIT_ATTENTION, 0x28u, 0x00u);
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
    return g_sd_ready && !g_ejected && !g_read_only;
}

bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power_condition, bool start, bool load_eject) {
    (void)lun;
    (void)power_condition;
    if (load_eject) {
        const ScopedSdLock lock;
        if (start) {
            if (!g_sd_ready) {
                g_sd_ready = InitMicroSdLocked();
            }
            if (g_sd_ready) {
                g_unit_attention = true;
                g_ejected = false;
                LOG_I(kTag, "Host loaded microSD medium");
            }
        } else {
            g_ejected = true;
            g_unit_attention = false;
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
    const ScopedSdLock lock;
    if (!lock.locked() || !g_sd_ready || g_ejected) {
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
        ++g_io_errors;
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
    const ScopedSdLock lock;
    if (!lock.locked() || !g_sd_ready || g_ejected || g_read_only) {
        LOG_W(kTag,
              "WRITE10 rejected (lock=%u ready=%u ej=%u ro=%u)",
              unsigned(lock.locked()),
              unsigned(g_sd_ready),
              unsigned(g_ejected),
              unsigned(g_read_only));
        return TUD_MSC_RET_ERROR;
    }
    if (bufsize == 0u || offset != 0u || (bufsize % BLOCK_SIZE) != 0u) {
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

    g_write_started_ms = HAL::USB::NowMs();
    g_write_in_progress = true;
    ++g_write_calls;
    const Status st = g_sd_card.write_blocks(lba, buffer, nblocks);
    const uint32_t elapsed = HAL::USB::NowMs() - g_write_started_ms;
    g_write_in_progress = false;
    if (elapsed > g_max_write_ms) {
        g_max_write_ms = elapsed;
    }
    if (st != Status::OK) {
        ++g_io_errors;
        LOG_E(kTag, "SD WRITE10 failed lba=%lu n=%lu (%s)",
              static_cast<unsigned long>(lba),
              static_cast<unsigned long>(nblocks),
              SdStatusName(st));
        return TUD_MSC_RET_ERROR;
    }

    g_write_blocks += nblocks;
    Board::USR0.toggle();
    return static_cast<int32_t>(bufsize);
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

    LOG_I(kTag, "AM335x FreeRTOS + TinyUSB 0.21.0 Composite (USB0 CDC ACM + microSD MSC)");

    if (!App::Logging::prepare_scheduler()) {
        LOG_E(kTag, "Logging mutex allocation failed");
        for (;;) {}
    }

    g_sd_mutex = xSemaphoreCreateMutex();
    if (g_sd_mutex == nullptr) {
        LOG_E(kTag, "SD arbitration mutex allocation failed");
        for (;;) {}
    }

    const BaseType_t ok_usb = xTaskCreate(UsbDeviceTask, "UsbComp", 4096, nullptr, 3, nullptr);
    const BaseType_t ok_cdc = xTaskCreate(CdcConsoleTask, "CdcCli", 2048, nullptr, 2, nullptr);
    const BaseType_t ok_mon = xTaskCreate(MonitorTask, "Monitor", 1024, nullptr, 1, nullptr);

    if (ok_usb != pdPASS || ok_cdc != pdPASS || ok_mon != pdPASS) {
        LOG_E(kTag, "FreeRTOS task creation failed");
        for (;;) {}
    }

    vTaskStartScheduler();
    for (;;) {}
}
