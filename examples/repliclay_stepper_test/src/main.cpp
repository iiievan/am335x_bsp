
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

#include <cstring>

#include "BoardInit.hpp"
#include "FreeRTOS.h"
#include "RepliClayBoard.hpp"
#include "StepGen.hpp"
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
using REPLICLAY_BENCH::RepliClayBoard;
using REPLICLAY_BENCH::StepGen;
using Axis = RepliClayBoard::Axis;
using StepperMode = RepliClayBoard::StepperMode;

constexpr char kTag[] = "repliclay";
constexpr uint8_t kUsb0Rhport = static_cast<uint8_t>(PortId::kUsb0);

RepliClayBoard g_board{};
StepGen g_stepgen{};

void CdcWriteStr(const char* text) noexcept {
    if (!tud_cdc_connected() || text == nullptr) {
        return;
    }
    const size_t len = std::strlen(text);
    size_t sent = 0;
    const auto start = HAL::USB::NowMs();
    while (sent < len && tud_cdc_connected() && HAL::USB::NowMs() - start < 15u) {
        const uint32_t chunk = tud_cdc_write(text + sent, static_cast<uint32_t>(len - sent));
        sent += chunk;
        if (sent < len) {
            tud_cdc_write_flush();
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }
    tud_cdc_write_flush();
}

void CdcPrintf(const char* fmt, ...) noexcept {
    char buf[512]{};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    CdcWriteStr(buf);
}

bool ParseAxis(const char* token, Axis& out) noexcept {
    if (token == nullptr || token[0] == '\0' || token[1] != '\0') {
        return false;
    }
    switch (static_cast<char>(std::tolower(static_cast<unsigned char>(token[0])))) {
        case 'x': out = Axis::X; return true;
        case 'y': out = Axis::Y; return true;
        case 'z': out = Axis::Z; return true;
        case 'e': out = Axis::E; return true;
        case 'h': out = Axis::H; return true;
        default: return false;
    }
}

const char* AxisName(Axis axis) noexcept {
    switch (axis) {
        case Axis::X: return "X";
        case Axis::Y: return "Y";
        case Axis::Z: return "Z";
        case Axis::E: return "E";
        case Axis::H: return "H";
    }
    return "?";
}

bool ParseMode(const char* token, StepperMode& out) noexcept {
    if (token == nullptr) {
        return false;
    }
    if (std::strcmp(token, "spread16") == 0) {
        out = StepperMode::SixteenthStepInterpSpreadCycle;
        return true;
    }
    if (std::strcmp(token, "stealth16") == 0) {
        out = StepperMode::SixteenthStepStealthChop;
        return true;
    }
    if (std::strcmp(token, "spread4") == 0) {
        out = StepperMode::QuarterStepInterpSpreadCycle;
        return true;
    }
    if (std::strcmp(token, "stealth4") == 0) {
        out = StepperMode::QuarterStepStealthChop;
        return true;
    }
    if (std::strcmp(token, "full") == 0) {
        out = StepperMode::FullStepSpreadCycle;
        return true;
    }
    return false;
}

size_t SplitArgs(char* line, char* argv[], size_t max_args) noexcept {
    size_t argc = 0;
    char* p = line;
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

void PrintHelp() noexcept {
    CdcWriteStr(
        "\r\nRepliClay v1.0 Stepper Bench Commands:\r\n"
        "  help\r\n"
        "  status\r\n"
        "  endstops\r\n"
        "  motor enable <xyz|eh|all>\r\n"
        "  motor disable [xyz|eh|all]\r\n"
        "  motor current <x|y|z|e|h|all> <mA>     (0..1200 mA RMS)\r\n"
        "  motor mode <x|y|z|e|h|all> <spread16|stealth16|spread4|stealth4|full>\r\n"
        "  motor move <x|y|z|e|h> <steps> <hz>    (steps<0 reverses DIR, hz=1..50000)\r\n"
        "  motor stop\r\n"
        "  fan <0..3> <0..100>\r\n"
        "  uptime\r\n> ");
}

void PrintStatus() noexcept {
    const auto& st = g_board.InitStatus();
    CdcPrintf("\r\nReady=%u I2C=%s Fault=%u Settled=%u (frame is software state)",
              unsigned(st.ready), HAL::I2C::status_name(st.pca_report.i2c_status),
              unsigned(g_board.FaultActive()), unsigned(g_board.Settled()));
    const auto frame = g_board.ShiftReg().BuildFrame();
    CdcPrintf(
        "\r\nPCA9685 @0x7F: %s (freq=%lu Hz, pre=%u)\r\n"
        "SPI1 5x595:    %s (%lu Hz, frame=%02X %02X %02X %02X %02X)\r\n"
        "Steppers EN:   XYZ=%s  EH=%s\r\n"
        "Currents (mA): X=%u Y=%u Z=%u E=%u H=%u\r\n"
        "StepGen:       %s (axis=%s rem=%lu done=%lu @ %lu Hz)\r\n> ",
        st.pca_ok ? "OK" : "ERR",
        static_cast<unsigned long>(st.pca_report.actual_freq_hz),
        static_cast<unsigned>(st.pca_report.prescale_readback),
        (st.spi_ok && st.sr_ok) ? "OK" : "ERR",
        static_cast<unsigned long>(st.spi_actual_hz),
        frame[0], frame[1], frame[2], frame[3], frame[4],
        g_board.ShiftReg().IsXyzEnabled() ? "ON" : "OFF",
        g_board.ShiftReg().IsEhEnabled() ? "ON" : "OFF",
        static_cast<unsigned>(g_board.GetAxisCurrentMa(Axis::X)),
        static_cast<unsigned>(g_board.GetAxisCurrentMa(Axis::Y)),
        static_cast<unsigned>(g_board.GetAxisCurrentMa(Axis::Z)),
        static_cast<unsigned>(g_board.GetAxisCurrentMa(Axis::E)),
        static_cast<unsigned>(g_board.GetAxisCurrentMa(Axis::H)),
        g_stepgen.IsBusy() ? "BUSY" : "IDLE",
        AxisName(g_stepgen.ActiveAxis()),
        static_cast<unsigned long>(g_stepgen.StepsRemaining()),
        static_cast<unsigned long>(g_stepgen.StepsDone()),
        static_cast<unsigned long>(g_stepgen.ActiveFreqHz()));
}

void PrintEndstopsAndFaults() noexcept {
    const auto es = g_board.ReadEndstops();
    const auto fl = g_board.ReadFaults();
    CdcPrintf(
        "\r\nENDSTOPS: X1=%u X2=%u  Y1=%u Y2=%u  Z1=%u Z2=%u\r\n"
        "FAULT_N:   X=%u  Y=%u  Z=%u  E=%u  H=%u\r\n> ",
        unsigned(es.x1), unsigned(es.x2),
        unsigned(es.y1), unsigned(es.y2),
        unsigned(es.z1), unsigned(es.z2),
        unsigned(fl.x), unsigned(fl.y), unsigned(fl.z),
        unsigned(fl.e), unsigned(fl.h));
}

// Freestanding build. Reject suffixes, missing digits and overflows (including wrap to zero).
long ParseNumber(const char* s) noexcept {
    constexpr long invalid = -2147483647L - 1L;
    bool neg = *s == '-';
    if (neg || *s == '+') ++s;
    if (!*s) return invalid;
    long value = 0;
    for (; *s; ++s) {
        const int d = *s - '0';
        if (d < 0 || d > 9 || value > (2147483647L - d) / 10L) return invalid;
        value = value * 10L + d;
    }
    return neg ? -value : value;
}

void HandleMotorCommand(size_t argc, char* argv[]) noexcept {
    if (argc < 2u) {
        CdcWriteStr("\r\nUsage: motor <enable|disable|current|mode|move|stop> ...\r\n> ");
        return;
    }

    const char* sub = argv[1];
    const bool disable = std::strcmp(sub, "disable") == 0;
    const bool stop = std::strcmp(sub, "stop") == 0;
    const bool enable = std::strcmp(sub, "enable") == 0;
    const bool move = std::strcmp(sub, "move") == 0;
    if (disable || stop) g_stepgen.Stop();
    if (!stop && !g_board.InitStatus().spi_ok) {
        CdcWriteStr("\r\nSPI unavailable. Check hardware.\r\n> ");
        return;
    }
    if (!disable && !stop) {
        const auto& sr = g_board.ShiftReg();
        if (!g_board.InitStatus().ready || g_board.FaultActive() || g_stepgen.IsBusy() ||
            ((enable || move) && !g_board.Settled()) ||
            (!enable && !move && (sr.IsXyzEnabled() || sr.IsEhEnabled()))) {
            CdcWriteStr("\r\nBlocked. Check status, disable before changes, wait 700 ms.\r\n> ");
            return;
        }
    }
    if (enable && (argc != 3u || !*argv[2])) {
        CdcWriteStr("\r\nSpecify group: xyz, eh or all.\r\n> ");
        return;
    }
    if (std::strcmp(sub, "enable") == 0 || std::strcmp(sub, "disable") == 0) {
        const bool en = (std::strcmp(sub, "enable") == 0);
        const char* group = (argc >= 3u) ? argv[2] : "all";
        HAL::SPI::Status st = HAL::SPI::Status::InvalidArgument;
        if (std::strcmp(group, "all") == 0) {
            st = g_board.SetAllSteppersEnabled(en);
        } else if (std::strcmp(group, "xyz") == 0) {
            st = g_board.SetXyzEnabled(en);
        } else if (std::strcmp(group, "eh") == 0) {
            st = g_board.SetEhEnabled(en);
        } else {
            CdcWriteStr("\r\nUnknown group (use xyz, eh, or all)\r\n> ");
            return;
        }

        CdcPrintf("\r\nmotor %s %s -> %s\r\n> ", sub, group, HAL::SPI::status_name(st));
        return;
    }

    if (std::strcmp(sub, "stop") == 0) {
        g_stepgen.Stop();
        CdcWriteStr("\r\nStepGen stopped\r\n> ");
        return;
    }

    if (std::strcmp(sub, "current") == 0) {
        if (argc < 4u) {
            CdcWriteStr("\r\nUsage: motor current <x|y|z|e|h|all> <mA>\r\n> ");
            return;
        }
        const long ma_raw = ParseNumber(argv[3]);
        if (ma_raw < 0 || ma_raw > 1200) {
            CdcWriteStr("\r\nCurrent out of range (0..1200 mA RMS)\r\n> ");
            return;
        }
        const auto ma = static_cast<uint16_t>(ma_raw);
        if (std::strcmp(argv[2], "all") == 0) {
            const auto st = g_board.SetAllAxesCurrentMa(ma);
            CdcPrintf("\r\nIREF all = %u mA -> %s\r\n> ",
                      unsigned(ma), HAL::I2C::status_name(st));
            return;
        }
        Axis axis{};
        if (!ParseAxis(argv[2], axis)) {
            CdcWriteStr("\r\nUnknown axis (use x, y, z, e, h, or all)\r\n> ");
            return;
        }
        const auto st = g_board.SetAxisCurrentMa(axis, ma);
        CdcPrintf("\r\nIREF %s = %u mA -> %s\r\n> ",
                  AxisName(axis), unsigned(ma), HAL::I2C::status_name(st));
        return;
    }

    if (std::strcmp(sub, "mode") == 0) {
        if (argc < 4u) {
            CdcWriteStr("\r\nUsage: motor mode <x|y|z|e|h|all> <spread16|stealth16|spread4|stealth4|full>\r\n> ");
            return;
        }
        StepperMode mode{};
        if (!ParseMode(argv[3], mode)) {
            CdcWriteStr("\r\nUnknown mode (use spread16, stealth16, spread4, stealth4, full)\r\n> ");
            return;
        }
        if (std::strcmp(argv[2], "all") == 0) {
            const auto st = g_board.SetAllAxesMode(mode);
            CdcPrintf("\r\nmode all = %s -> %s\r\n> ", argv[3], HAL::SPI::status_name(st));
            return;
        }
        Axis axis{};
        if (!ParseAxis(argv[2], axis)) {
            CdcWriteStr("\r\nUnknown axis (use x, y, z, e, h, or all)\r\n> ");
            return;
        }
        const auto st = g_board.SetAxisMode(axis, mode);
        CdcPrintf("\r\nmode %s = %s -> %s\r\n> ", AxisName(axis), argv[3], HAL::SPI::status_name(st));
        return;
    }

    if (std::strcmp(sub, "move") == 0) {
        if (argc < 5u) {
            CdcWriteStr("\r\nUsage: motor move <x|y|z|e|h> <steps> <hz>\r\n> ");
            return;
        }
        Axis axis{};
        if (!ParseAxis(argv[2], axis)) {
            CdcWriteStr("\r\nUnknown axis (use x, y, z, e, or h)\r\n> ");
            return;
        }
        const long steps = ParseNumber(argv[3]);
        const long hz = ParseNumber(argv[4]);
        if (steps < -100000 || steps > 100000 || steps == 0 || hz < static_cast<long>(StepGen::kMinStepHz) ||
            hz > static_cast<long>(StepGen::kMaxStepHz)) {
            CdcWriteStr("\r\nInvalid steps (1..100000, signed) or hz (1..50000)\r\n> ");
            return;
        }
        if (g_stepgen.IsBusy()) {
            CdcWriteStr("\r\nStepGen busy (run 'motor stop' or wait)\r\n> ");
            return;
        }
        if (!g_board.Enabled(axis) || !g_board.GetAxisCurrentMa(axis)) {
            CdcWriteStr("\r\nAxis disabled or zero setpoint.\r\n> ");
            return;
        }
        const bool ok = g_stepgen.Start(axis, static_cast<int32_t>(steps), static_cast<uint32_t>(hz));
        CdcPrintf("\r\nmove %s steps=%ld @ %ld Hz -> %s\r\n> ",
                  AxisName(axis), steps, hz, ok ? "STARTED" : "FAILED");
        return;
    }

    CdcWriteStr("\r\nUnknown motor subcommand (type 'help')\r\n> ");
}

void HandleCommand(char* cmd) noexcept {
    char* argv[8]{};
    const size_t argc = SplitArgs(cmd, argv, 8u);
    if (argc == 0u) {
        CdcWriteStr("\r\n> ");
        return;
    }

    if (std::strcmp(argv[0], "help") == 0) {
        PrintHelp();
        return;
    }
    if (std::strcmp(argv[0], "status") == 0) {
        PrintStatus();
        return;
    }
    if (std::strcmp(argv[0], "endstops") == 0) {
        PrintEndstopsAndFaults();
        return;
    }
    if (std::strcmp(argv[0], "motor") == 0) {
        HandleMotorCommand(argc, argv);
        return;
    }
    if (std::strcmp(argv[0], "fan") == 0) {
        if (!g_board.InitStatus().ready || g_stepgen.IsBusy() ||
            g_board.ShiftReg().IsXyzEnabled() || g_board.ShiftReg().IsEhEnabled()) {
            CdcWriteStr("\r\nFan locked. Check status and disable motors.\r\n> ");
            return;
        }
        if (argc < 3u) {
            CdcWriteStr("\r\nUsage: fan <0..3> <0..100>\r\n> ");
            return;
        }
        const long idx = ParseNumber(argv[1]);
        const long pct = ParseNumber(argv[2]);
        if ((idx == 0 && pct != 100) || idx < 0 || idx > 3 || pct < 0 || pct > 100) {
            CdcWriteStr("\r\nFAN0 fixed at 100%, FAN1..3 allow 0..100\r\n> ");
            return;
        }
        const auto st = g_board.SetFanPercent(static_cast<uint8_t>(idx), static_cast<uint8_t>(pct));
        CdcPrintf("\r\nFAN%ld = %ld%% -> %s\r\n> ", idx, pct, HAL::I2C::status_name(st));
        return;
    }
    if (std::strcmp(argv[0], "uptime") == 0) {
        CdcPrintf("\r\nUptime: %lu ms\r\n> ", static_cast<unsigned long>(HAL::USB::NowMs()));
        return;
    }

    CdcPrintf("\r\nUnknown command '%s' (type 'help')\r\n> ", argv[0]);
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
    LOG_I(kTag, "TinyUSB Device task running on USB0 (CDC ACM VCP)");

    for (;;) {
        tud_task();
    }
}

void CdcConsoleTask(void* param) {
    (void)param;

    // Initialize RepliClay hardware inside a FreeRTOS task so I2C/SPI timeouts & IRQs are live.
    const auto st = g_board.Init();
    g_stepgen.Init(&RepliClayBoard::SetStepPin, &RepliClayBoard::SetDirPin);

    LOG_I(kTag,
          "RepliClay init: I2C2=%u PCA9685=%u (%lu Hz) SPI1=%u (%lu Hz) 5x595=%u",
          unsigned(st.i2c_ok),
          unsigned(st.pca_ok),
          static_cast<unsigned long>(st.pca_report.actual_freq_hz),
          unsigned(st.spi_ok),
          static_cast<unsigned long>(st.spi_actual_hz),
          unsigned(st.sr_ok));

    char line[128]{};
    size_t line_len = 0;
    bool was_connected = false;
    bool overflow = false;

    for (;;) {
        const bool connected = tud_cdc_connected();
        const auto& sr = g_board.ShiftReg();
        if ((!connected || g_board.FaultActive()) &&
            (sr.IsXyzEnabled() || sr.IsEhEnabled() || g_stepgen.IsBusy())) {
            g_stepgen.Stop();
            (void)g_board.SetAllSteppersEnabled(false);
        }
        if (connected && !was_connected) {
            overflow = false;
            was_connected = true;
            line_len = 0;
            CdcWriteStr("\r\n=== Glinomes RepliClay v1.0 Stepper Bench ===\r\nType 'help' + Enter\r\n");
            PrintStatus();
        } else if (!connected && was_connected) {
            was_connected = false;
            tud_cdc_read_flush();
        }

        if (connected && tud_cdc_available() > 0u) {
            uint8_t buf[64]{};
            const uint32_t n = tud_cdc_read(buf, sizeof(buf));
            for (uint32_t i = 0; i < n; ++i) {
                const char c = static_cast<char>(buf[i]);
                if (c == '\r' || c == '\n') {
                    line[line_len] = '\0';
                    if (overflow) CdcWriteStr("\r\nLine too long\r\n> ");
                    else if (line_len && tud_cdc_connected()) HandleCommand(line);
                    overflow = false;
                    line_len = 0;
                } else if ((c == '\b' || c == 0x7Fu) && line_len > 0u) {
                    --line_len;
                    CdcWriteStr("\b \b");
                } else if (c >= 0x20 && c <= 0x7E && line_len + 1u < sizeof(line)) {
                    line[line_len++] = c;
                    tud_cdc_write_char(c);
                    tud_cdc_write_flush();
                } else if (c >= 0x20 && c <= 0x7E) {
                    overflow = true;
                }
            }
            Board::USR0.toggle();
        }

        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void HeartbeatTask(void* param) {
    (void)param;
    for (;;) {
        Board::USR1.toggle();
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

}  // namespace

extern "C" {

int am335x_tusb_printf(const char* format, ...) {
    if (ulPortInterruptNesting != 0u) {
        return 0;
    }
    char chunk[128]{};
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(chunk, sizeof(chunk), format, args);
    va_end(args);
    return n > 0 ? n : 0;
}

void tud_mount_cb(void) {
    const auto s = TinyUsbDevice::GetStats(PortId::kUsb0);
    LOG_I(kTag, "USB0 mounted (%s, addr=%u)", SpeedName(s.speed), unsigned(s.address));
}

void tud_umount_cb(void) { LOG_I(kTag, "USB0 unmounted"); }
void tud_suspend_cb(bool remote_wakeup_en) { (void)remote_wakeup_en; }
void tud_resume_cb(void) {}

}  // extern "C"

int main() {
    if (!EXAMPLES::InitFreeRtosBoard()) {
        for (;;) {}
    }

    LOG_I(kTag, "Glinomes RepliClay v1.0 Stepper Bench (FreeRTOS + TinyUSB CDC + DMTimer4)");

    if (!App::Logging::prepare_scheduler()) {
        LOG_E(kTag, "Logging mutex allocation failed");
        for (;;) {}
    }

    const BaseType_t ok_usb = xTaskCreate(UsbDeviceTask, "UsbDev", 4096, nullptr, 3, nullptr);
    const BaseType_t ok_cdc = xTaskCreate(CdcConsoleTask, "CdcCli", 3072, nullptr, 2, nullptr);
    const BaseType_t ok_hb = xTaskCreate(HeartbeatTask, "Heartbeat", 1024, nullptr, 1, nullptr);

    if (ok_usb != pdPASS || ok_cdc != pdPASS || ok_hb != pdPASS) {
        LOG_E(kTag, "FreeRTOS task creation failed");
        for (;;) {}
    }

    vTaskStartScheduler();
    for (;;) {}
}
