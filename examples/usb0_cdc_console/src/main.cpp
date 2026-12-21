#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "BoardInit.hpp"
#include "FreeRTOS.h"
#include "hal/USB/UsbTypes.hpp"
#include "hal/USB/tusb_dcd_am335x.hpp"
#include "hal/boards/beaglebone_black.hpp"
#include "log/log.h"
#include "logging.hpp"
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

namespace {

using HAL::USB::PortId;
using HAL::USB::SpeedName;
using HAL::USB::TinyUsbDevice;

constexpr char kTag[] = "usb0_cdc";
constexpr uint8_t kUsb0Rhport = static_cast<uint8_t>(PortId::kUsb0);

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

void HandleCommand(const char* cmd) noexcept {
    char reply[192]{};
    if (cmd[0] == '\0') {
        CdcWriteStr("\r\n> ");
        return;
    }

    if (std::strcmp(cmd, "help") == 0) {
        CdcWriteStr("\r\nCommands: help, stats, uptime, led\r\n> ");
        return;
    }
    if (std::strcmp(cmd, "stats") == 0) {
        const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
        std::snprintf(reply,
                      sizeof(reply),
                      "\r\nUSB0 DCD: %s addr=%u resets=%lu setups=%lu xfers=%lu errs=%lu "
                      "IRQs=%lu FIFO=%luB\r\n> ",
                      SpeedName(s.speed),
                      unsigned(s.address),
                      static_cast<unsigned long>(s.bus_resets),
                      static_cast<unsigned long>(s.setup_packets),
                      static_cast<unsigned long>(s.xfer_completed),
                      static_cast<unsigned long>(s.xfer_errors),
                      static_cast<unsigned long>(s.irq_count),
                      static_cast<unsigned long>(s.fifo_used_bytes));
        CdcWriteStr(reply);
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

    std::snprintf(reply, sizeof(reply), "\r\nEcho: %s\r\n> ", cmd);
    CdcWriteStr(reply);
}

void UsbDeviceTask(void* param) {
    (void)param;

    const tusb_rhport_init_t dev_init = {
        TUSB_ROLE_DEVICE,
        (AM335X_USB0_HS_NEGOTIATION != 0) ? TUSB_SPEED_HIGH : TUSB_SPEED_FULL,
    };
    if (!tusb_rhport_init(kUsb0Rhport, &dev_init)) {
        LOG_E(kTag, "TinyUSB tusb_rhport_init(USB0, DEVICE) failed");
        vTaskDelete(nullptr);
        return;
    }
    LOG_I(kTag, "TinyUSB Device task running on USB0 (IRQ 18, CDC ACM VCP)");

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
            CdcWriteStr("\r\nAM335x BBB TinyUSB 0.21.0 CDC Console\r\nType 'help' + Enter\r\n> ");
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

void HeartbeatTask(void* param) {
    (void)param;
    uint32_t last_irqs = 0;
    uint32_t last_resets = 0;
    uint32_t last_setups = 0;
    uint32_t ticks = 0;
    for (;;) {
        Board::USR1.toggle();
        vTaskDelay(pdMS_TO_TICKS(500));
        if (++ticks >= 4u) {
            ticks = 0;
            const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
            if (!tud_mounted() &&
                (s.irq_count != last_irqs || s.bus_resets != last_resets ||
                 s.setup_packets != last_setups)) {
                last_irqs = s.irq_count;
                last_resets = s.bus_resets;
                last_setups = s.setup_packets;
                LOG_I(kTag,
                      "USB0 DCD diag: %s addr=%u resets=%lu setups=%lu xfers=%lu IRQs=%lu",
                      SpeedName(s.speed),
                      unsigned(s.address),
                      static_cast<unsigned long>(s.bus_resets),
                      static_cast<unsigned long>(s.setup_packets),
                      static_cast<unsigned long>(s.xfer_completed),
                      static_cast<unsigned long>(s.irq_count));
            }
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
    LOG_I(kTag,
          "USB0 mounted (%s, addr=%u, IRQs=%lu, FIFO=%luB)",
          SpeedName(s.speed),
          unsigned(s.address),
          static_cast<unsigned long>(s.irq_count),
          static_cast<unsigned long>(s.fifo_used_bytes));
}

void tud_umount_cb(void) {
    LOG_I(kTag, "USB0 unmounted");
}

void tud_suspend_cb(bool remote_wakeup_en) {
    (void)remote_wakeup_en;
    LOG_I(kTag, "USB0 suspended");
}

void tud_resume_cb(void) {
    LOG_I(kTag, "USB0 resumed");
}

}  // extern "C"

int main() {
    if (!EXAMPLES::InitFreeRtosBoard()) {
        for (;;) {}
    }

    LOG_I(kTag, "AM335x FreeRTOS + TinyUSB 0.21.0 Device (USB0 CDC ACM Console)");

    if (!App::Logging::prepare_scheduler()) {
        LOG_E(kTag, "Logging mutex allocation failed");
        for (;;) {}
    }

    const BaseType_t ok_usb = xTaskCreate(UsbDeviceTask, "UsbDev", 4096, nullptr, 3, nullptr);
    const BaseType_t ok_cdc = xTaskCreate(CdcConsoleTask, "CdcCli", 2048, nullptr, 2, nullptr);
    const BaseType_t ok_hb = xTaskCreate(HeartbeatTask, "Heartbeat", 1024, nullptr, 1, nullptr);

    if (ok_usb != pdPASS || ok_cdc != pdPASS || ok_hb != pdPASS) {
        LOG_E(kTag, "FreeRTOS task creation failed");
        for (;;) {}
    }

    vTaskStartScheduler();
    for (;;) {}
}
