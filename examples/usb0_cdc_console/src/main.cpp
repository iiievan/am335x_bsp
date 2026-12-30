#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "BoardInit.hpp"
#include "hal/BootControl.hpp"
#include "GarlandHardware.hpp"
#include "GarlandStore.hpp"
#include "hal/I2C/I2C.hpp"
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

struct Event { uint32_t time; const char* name; unsigned value; };
Event events[32]{};
unsigned head = 0;
volatile unsigned session = 0;
void record(const char* name, unsigned value = 0) {
    taskENTER_CRITICAL();
    events[head++ % 32] = {HAL::USB::NowMs(), name, value};
    taskEXIT_CRITICAL();
}

Garland::Panel panel;
Garland::Store store;
bool pwmOk = false, buttonOk = false, shieldOk = false, stopping = false, loaded = false;
unsigned pressedKeys = 0;

// Sole owner is CdcConsoleTask, including when DTR is low. Never do I2C in LightsTask.
struct Eeprom {
    HAL::I2C::Master bus{REGS::I2C::AM335x_I2C_0_BASE};
    bool read(uint16_t addr, uint8_t* out, unsigned n) {
        const uint8_t tx[] = {uint8_t(addr >> 8), uint8_t(addr)};
        const auto r = bus.transfer(0x50,tx,2,out,n,HAL::USB::NowMs);
        return r.status == HAL::I2C::Status::Ok && r.rx_bytes == n;
    }
    bool write(uint16_t addr, const uint8_t* data) {
        if (addr != 0xfc0 && addr != 0xfe0) return false;
        uint8_t tx[18] = {uint8_t(addr >> 8), uint8_t(addr)};
        std::memcpy(tx+2,data,16);
        const auto r = bus.transfer(0x50,tx,sizeof tx,nullptr,0,HAL::USB::NowMs);
        vTaskDelay(pdMS_TO_TICKS(10));
        return r.status == HAL::I2C::Status::Ok && r.tx_bytes == sizeof tx;
    }
};
void persist(Eeprom& ee, bool force = false, bool reboot = false) {
    taskENTER_CRITICAL();
    const auto copy = panel.s;
    const auto elapsed = HAL::USB::NowMs() - panel.changed;
    taskEXIT_CRITICAL();
    if (force || (!(copy == store.saved) && (reboot || elapsed >= 2000u)))
        store.flush(ee,copy,force);
}
void selectMode(unsigned n) {
    taskENTER_CRITICAL();
    panel.select(n ? n : panel.s.mode % 9 + 1, HAL::USB::NowMs());
    taskEXIT_CRITICAL();
}
void LightsTask(void*) {
    Garland::Button button;
    Garland::Controls controls;
    for (;;) {
        taskENTER_CRITICAL();
        const auto now = HAL::USB::NowMs();
        const unsigned keys = shieldOk ? Garland::shieldKeys() : 0;
        const auto action = controls.sample(keys & 1u, keys & 2u, now);
        const bool next = buttonOk && button.sample(Garland::pressed());
        pressedKeys = unsigned(controls.a.stable) | (unsigned(controls.b.stable) << 1);
        const bool run = loaded && !stopping && tud_ready();
        if (run) {
            if (next) panel.apply(Garland::Action::Next,now);
            panel.apply(action,now);
        }
        const auto frame = run ? Garland::widths(panel.s.mode,now-panel.epoch,panel.s.brightness)
                               : Garland::Frame{0,0};
        if (pwmOk) Garland::output(frame);
        if (frame.a) Board::USR2.set(); else Board::USR2.clear();
        if (frame.b) Board::USR3.set(); else Board::USR3.clear();
        taskEXIT_CRITICAL();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void CdcWriteStr(const char* text) noexcept {
    if (!tud_cdc_connected() || text == nullptr) {
        return;
    }
    const size_t len = std::strlen(text);
    size_t sent = 0;
    const auto start = HAL::USB::NowMs();
    const unsigned initial = session;
    while (sent < len && tud_cdc_connected() && initial == session &&
           HAL::USB::NowMs() - start < 250u) {
        const uint32_t chunk = tud_cdc_write(text + sent, static_cast<uint32_t>(len - sent));
        sent += chunk;
        if (sent < len) {
            tud_cdc_write_flush();
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }
    tud_cdc_write_flush();
    record("TX", unsigned(sent));
}

void HandleCommand(char* raw_cmd, Eeprom& ee) noexcept {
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

    if (std::strcmp(cmd, "help") == 0 || std::strcmp(cmd, "list") == 0) {
        CdcWriteStr("\r\n1 Combination   2 In wave   3 Sequential\r\n"
                    "4 Slo glo       5 Chasing/Flash   6 Slow fade\r\n"
                    "7 Twinkle/Flash 8 Steady on       9 Off\r\n"
                    "1..9 | mode N | next | prev | off | bright 0..100 | status | save\r\n"
                    "BUT1 next/hold prev | BUT2 +10/hold fade | both toggle/hold 2s reset\r\n"
                    "stats | uptime | led | trace (UART/RTT) | debug | jtag | reboot [cold|debug]\r\n> ");
        return;
    }
    if (std::strcmp(cmd, "trace") == 0) {
        Event copy[32];
        taskENTER_CRITICAL();
        const unsigned end = head;
        std::memcpy(copy, events, sizeof(copy));
        taskEXIT_CRITICAL();
        for (unsigned i = end > 32 ? end - 32 : 0; i < end; ++i) {
            const auto& e = copy[i % 32];
            LOG_I(kTag, "%lu ms %s %u", static_cast<unsigned long>(e.time), e.name, e.value);
        }
        CdcWriteStr("\r\nTrace sent to UART/RTT\r\n> ");
        return;
    }
    const bool debug = !std::strcmp(cmd, "debug") || !std::strcmp(cmd, "jtag") ||
                       !std::strcmp(cmd, "reboot debug");
    const bool cold = !std::strcmp(cmd, "reboot cold");
    if (debug || cold || !std::strcmp(cmd, "reboot")) {
        if (debug && !HAL::BootControl::RequestJtagDebugOnNextBoot()) {
            CdcWriteStr("\r\nRTC scratch verify failed, reset cancelled\r\n> ");
            return;
        }
        taskENTER_CRITICAL();
        stopping = true;
        if (pwmOk) Garland::output({0,0});
        taskEXIT_CRITICAL();
        persist(ee,false,true);
        CdcWriteStr("\r\nDisconnecting USB0 and resetting...\r\n");
        vTaskDelay(pdMS_TO_TICKS(150));
        tud_disconnect();
        vTaskDelay(pdMS_TO_TICKS(150));
        if (cold) HAL::BootControl::TriggerColdReset();
        else HAL::BootControl::TriggerWarmReset();
        return;
    }
    const char* arg = std::strncmp(cmd, "mode ", 5) == 0 ? cmd + 5 : cmd;
    if (arg[0] >= '1' && arg[0] <= '9' && !arg[1]) selectMode(unsigned(arg[0] - '0'));
    else if (!std::strcmp(cmd, "next")) selectMode(0);
    else if (!std::strcmp(cmd, "save")) persist(ee,true);
    else if (!std::strcmp(cmd, "prev")) {
        taskENTER_CRITICAL();
        panel.apply(Garland::Action::Previous,HAL::USB::NowMs());
        taskEXIT_CRITICAL();
    }
    else if (!std::strcmp(cmd, "off")) selectMode(9);
    else if (!std::strncmp(cmd, "bright ", 7)) {
        unsigned n = 0;
        for (const char* p = cmd + 7; *p; ++p) {
            if (*p < '0' || *p > '9' || (n = n * 10 + unsigned(*p - '0')) > 100) {
                CdcWriteStr("\r\nUse bright 0..100\r\n> ");
                return;
            }
        }
        taskENTER_CRITICAL();
        panel.level(n, HAL::USB::NowMs());
        taskEXIT_CRITICAL();
    } else if (std::strcmp(cmd, "status") != 0) {
        std::snprintf(reply, sizeof(reply), "\r\nEcho: %s\r\n> ", cmd);
        CdcWriteStr(reply);
        return;
    }
    taskENTER_CRITICAL();
    const auto cur = panel.s;
    const auto keys = pressedKeys;
    taskEXIT_CRITICAL();
    const auto memory = store.ready && !store.blocked && !(store.saved == cur)
        ? "pending" : store.state;
    std::snprintf(reply, sizeof(reply),
                  "\r\n%u %s | bright %u%% | PWM1 %s | S2 %s | BUT1 %s | BUT2 %s | EEPROM %s\r\n> ",
                  cur.mode, Garland::names[cur.mode], cur.brightness, pwmOk ? "OK" : "FAIL",
                  buttonOk ? "OK" : "FAIL", !shieldOk ? "FAIL" : keys & 1 ? "down" : "up",
                  !shieldOk ? "FAIL" : keys & 2 ? "down" : "up", memory);
    CdcWriteStr(reply);
}

void UsbDeviceTask(void* param) {
    (void)param;

    const tusb_rhport_init_t dev_init = {
        TUSB_ROLE_DEVICE,
        (AM335X_USB0_HIGH_SPEED != 0) ? TUSB_SPEED_HIGH : TUSB_SPEED_FULL,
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
    Eeprom ee;
    Board::configure_i2c0_pins();
    if (ee.bus.init() == HAL::I2C::Status::Ok) store.load(ee);
    taskENTER_CRITICAL();
    panel.s = store.saved;
    panel.epoch = panel.changed = HAL::USB::NowMs();
    loaded = true;
    taskEXIT_CRITICAL();
    LOG_I(kTag, "Garland EEPROM %s", store.state);
    char line[128]{};
    size_t line_len = 0;
    bool was_connected = false;
    bool prev_was_cr = false;
    uint32_t cli_session = session;

    for (;;) {
        persist(ee);
        if (cli_session != session) {
            cli_session = session;
            line_len = 0;
            prev_was_cr = false;
            was_connected = false;
        }
        const bool connected = tud_cdc_connected();
        if (connected && !was_connected) {
            was_connected = true;
            line_len = 0;
            prev_was_cr = false;
            const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
            LOG_I(kTag,
                  "CDC host terminal opened (%s, addr=%u, IRQs=%lu, FIFO=%luB)",
                  SpeedName(s.speed),
                  unsigned(s.address),
                  static_cast<unsigned long>(s.irq_count),
                  static_cast<unsigned long>(s.fifo_used_bytes));
            CdcWriteStr("\r\nBBB Garland | help for modes | S2 next | status\r\n> ");
        } else if (!connected && was_connected) {
            was_connected = false;
            LOG_I(kTag, "CDC host terminal closed");
        }

        while (cli_session == session && tud_cdc_connected() && tud_cdc_available() > 0u) {
            uint8_t buf[64]{};
            const uint32_t rx_session = session;
            const uint32_t n = tud_cdc_read(buf, sizeof(buf));
            if (!n) break;
            persist(ee);
            record("RX", unsigned(n));
            for (uint32_t i = 0; i < n && rx_session == session; ++i) {
                const char c = static_cast<char>(buf[i]);
                if (c == '\n' && prev_was_cr) {
                    prev_was_cr = false;
                    continue;
                }
                prev_was_cr = (c == '\r');
                if (c == '\r' || c == '\n') {
                    line[line_len] = '\0';
                    HandleCommand(line,ee);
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

void tud_cdc_line_state_cb(uint8_t, bool dtr, bool rts) {
    if (!dtr) session = session + 1u;
    record("DTR/RTS", unsigned(dtr) | (unsigned(rts) << 1));
}
void tud_cdc_line_coding_cb(uint8_t, cdc_line_coding_t const* line) {
    record("BAUD", line ? unsigned(line->bit_rate) : 0u);
}
void tud_mount_cb(void) {
    session = session + 1u;
    record("MOUNT");
    const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
    LOG_I(kTag,
          "USB0 mounted (%s, addr=%u, IRQs=%lu, FIFO=%luB)",
          SpeedName(s.speed),
          unsigned(s.address),
          static_cast<unsigned long>(s.irq_count),
          static_cast<unsigned long>(s.fifo_used_bytes));
}

void tud_umount_cb(void) {
    record("UMOUNT");
    session = session + 1u;
    if (pwmOk) Garland::output({0,0});
    LOG_I(kTag, "USB0 unmounted");
}

void tud_suspend_cb(bool remote_wakeup_en) {
    record("SUSPEND");
    session = session + 1u;
    if (pwmOk) Garland::output({0,0});
    (void)remote_wakeup_en;
    LOG_I(kTag, "USB0 suspended");
}

void tud_resume_cb(void) {
    record("RESUME");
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

    shieldOk = Garland::initShield();
    buttonOk = Garland::initButton();
    pwmOk = Garland::initPwm();
    LOG_I(kTag, "Garland PWM1=%u S2=%u", unsigned(pwmOk), unsigned(buttonOk));
    const BaseType_t ok_lights = xTaskCreate(LightsTask, "Lights", 1024, nullptr, 3, nullptr);
    const BaseType_t ok_usb = xTaskCreate(UsbDeviceTask, "UsbDev", 4096, nullptr, 3, nullptr);
    const BaseType_t ok_cdc = xTaskCreate(CdcConsoleTask, "CdcCli", 2048, nullptr, 2, nullptr);
    const BaseType_t ok_hb = xTaskCreate(HeartbeatTask, "Heartbeat", 1024, nullptr, 1, nullptr);

    if (ok_lights != pdPASS || ok_usb != pdPASS || ok_cdc != pdPASS || ok_hb != pdPASS) {
        LOG_E(kTag, "FreeRTOS task creation failed");
        for (;;) {}
    }

    vTaskStartScheduler();
    for (;;) {}
}
