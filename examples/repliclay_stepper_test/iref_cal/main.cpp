
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

#include <cstring>

#include "BoardInit.hpp"
#include "Linear.hpp"
#include "regs/GPIO.hpp"
#include "regs/CONTROL_MODULE.hpp"
#include "FreeRTOS.h"
#include "RepliClayBoard.hpp"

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

using Axis = RepliClayBoard::Axis;
using StepperMode = RepliClayBoard::StepperMode;

constexpr char kTag[] = "repliclay";
constexpr uint8_t kUsb0Rhport = static_cast<uint8_t>(PortId::kUsb0);

RepliClayBoard g_board{};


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

// Eight raw calibration points. No STEP generator, motor enable or fan commands.
static_assert(HAL::BOARD::REPLICLAY::Pwm::kPcaVddMv == 3300);
bool report_settled = false;
// All five TMC2100 ERROR outputs share GPIO2. Read the bank once per report.
constexpr uint32_t kFaultMask = 0x3Eu;
struct Diag {
    uint32_t data, oe;
    uint32_t pad[5]; // X Y Z E H
    bool valid() const noexcept {
        if ((oe & kFaultMask) != kFaultMask) return false;
        for (auto v : pad) if ((v & 0x27u) != 0x27u) return false; // mode 7, RXACTIVE
        return true;
    }
    unsigned level(unsigned bit) const noexcept { return (data >> bit) & 1u; }
};
Diag ReadDiag() noexcept {
    const auto& bank = *REGS::GPIO::AM335x_GPIO_2;
    const auto& c = *REGS::CONTROL_MODULE::AM335x_CONTROL_MODULE;
    return {bank.DATAIN.reg, bank.OE.reg,
            {c.conf_gpmc_wen.reg, c.conf_gpmc_ben0_cle.reg, c.conf_gpmc_advn_ale.reg,
             c.conf_gpmc_clk.reg, c.conf_gpmc_oen_ren.reg}};
}
constexpr char axes[]="XYZEH";
constexpr unsigned caps[]={43,58,73,12,27};
unsigned indexNow() {return unsigned(g_board.CalAxis());}
IrefCal::Series series[5]{};
bool armed=false;
void Report() {
    const unsigned a=indexNow();
    const auto& v=series[a];
    CdcPrintf("\r\n%c C%u | manual temp ", axes[a], caps[a]);
    if(v.temp_mc<0) CdcWriteStr("unset");
    else CdcPrintf("%d.%03d C",v.temp_mc/1000,v.temp_mc%1000);
    if(v.ready()) {
        const int k=(v.span()*1000+512)/1024;
        CdcPrintf("\r\nb=%d uV, k=%d.%03d uV/tick",v.uv[0],k/1000,k%1000);
    } else CdcWriteStr("\r\nNeed cal 0 and 1024 with rising voltage.");
    unsigned checks=0;
    int peak=0;
    for(unsigned i=0;i<IrefCal::count;i++) if(v.has(i)) {
        const auto n=IrefCal::points[i];
        CdcPrintf("\r\nN=%u measured=%d uV",unsigned(n),v.uv[i]);
        if(v.ready() && n && n<1024) {
            const int e=v.uv[i]-v.predict(n);
            CdcPrintf(" residual=%d uV",e);
            ++checks;
            if(e>peak) peak=e;
            if(-e>peak) peak=-e;
        }
    }
    if(checks) CdcPrintf("\r\nChecks=%u max_abs=%d uV",checks,peak);
    else CdcWriteStr("\r\nNo independent checks yet.");
    CdcWriteStr("\r\n> ");
}
void PrintStatus() noexcept {
    if (!g_board.InitStatus().ready) {
        CdcWriteStr("\r\nBLOCKED, check UART0 and restart.\r\n> ");
        return;
    }
    const auto d = ReadDiag();
    CdcPrintf("\r\nIREF CAL | XYZ=OFF EH=OFF (commanded) | %c=%u/4096 | Settled=%u | Fault=%u\r\n"
              "FAULT_N (0=active): X=%u Y=%u Z=%u E=%u H=%u | GPIO_OK=%u\r\n"
              "GPIO2 DATAIN&3E=%02X OE&3E=%02X | PAD X/Y/Z/E/H=%02X/%02X/%02X/%02X/%02X\r\n> ",
              axes[indexNow()], unsigned(g_board.CalTicks()), unsigned(g_board.Settled()),
              unsigned((d.data & kFaultMask) != kFaultMask),
              d.level(4), d.level(5), d.level(2), d.level(1), d.level(3), unsigned(d.valid()),
              unsigned(d.data & kFaultMask), unsigned(d.oe & kFaultMask),
              unsigned(d.pad[0]), unsigned(d.pad[1]), unsigned(d.pad[2]),
              unsigned(d.pad[3]), unsigned(d.pad[4]));
}

void HandleCommand(char* line) noexcept {
    if (!std::strcmp(line, "status") || !std::strcmp(line, "faults")) return PrintStatus();
    if (!g_board.InitStatus().ready) return PrintStatus();
    auto& v=series[indexNow()];
    if(!std::strcmp(line,"report")) return Report();
    if(!std::strcmp(line,"clear")) {
        v={};
        armed=false;
        return Report();
    }
    if(!std::strncmp(line,"axis ",5)) {
        armed=false;
        for(unsigned i=0;i<5;i++) {
            if(line[5] && !line[6] && std::toupper(unsigned(line[5]))==axes[i] &&
               g_board.SelectCalAxis(static_cast<Axis>(i))) {
                armed=false;
                CdcPrintf("\r\n%c LED%u measure C%u (mV)",axes[i],11+i,caps[i]);
                return PrintStatus();
            }
        }
        CdcWriteStr("\r\nRejected. Use cal 0 first, then axis X/Y/Z/E/H.");
        return PrintStatus();
    }
    if(!std::strncmp(line,"temp ",5)) {
        unsigned mc=0;
        if(v.mask || !IrefCal::Decimal(line+5,125,mc)) {
            CdcWriteStr("\r\nManual temp 0..125 C only before first reading.\r\n> ");
            return;
        }
        v.temp_mc=int(mc);
        return Report();
    }
    if(!std::strncmp(line,"mv ",3)) {
        unsigned uv=0;
        if(!armed || !g_board.Settled() || !ReadDiag().valid() ||
           g_board.FaultActive() || !tud_cdc_connected() ||
           !IrefCal::Decimal(line+3,1500,uv)) {
            CdcWriteStr("\r\nRejected. Check cal, settled, fault, units (mV).");
            return PrintStatus();
        }
        v.put(g_board.CalTicks(),int(uv));
        return Report();
    }
    if (!std::strcmp(line, "spi")) {
        auto result = g_board.SetAllSteppersEnabled(false);
        CdcPrintf("\r\nSPI OFF frame 81 81 80 80 81: %s", HAL::SPI::status_name(result));
    } else {
        uint16_t ticks = 0;
        if(!std::strncmp(line,"cal",3)) armed=false;
        if (!IrefCal::Parse(line, ticks)) {
            if (std::strcmp(line, "help") != 0 && std::strcmp(line, "points") != 0)
                CdcWriteStr("\r\nRejected. Setpoint unchanged.");
            CdcWriteStr("\r\nCommands: status | faults | points | spi (OFF only) | cal N"
                        "\r\naxis X/Y/Z/E/H | mv 150.0 | report | clear | temp 25.3 (manual)\r\nN (ticks): 0 64 128 165 256 332 512 1024");
            return PrintStatus();
        }
        if (ticks) {
            const char* reason = !ReadDiag().valid() ? "GPIO configuration invalid"
                               : g_board.FaultActive() ? "FAULT_N low"
                               : !g_board.Settled() ? "wait for Settled=1"
                               : !tud_cdc_connected() ? "DTR lost" : nullptr;
            if (reason) {
                CdcPrintf("\r\ncal %u refused: %s", unsigned(ticks), reason);
                return PrintStatus();
            }
        }
        const auto st = g_board.SetCalTicks(ticks);
        report_settled = st == HAL::I2C::Status::Ok;
        armed=report_settled;
        CdcPrintf("\r\nLED%u set/readback %s, measure C%u in mV",11+indexNow(), HAL::I2C::status_name(st),caps[indexNow()]);
    }
    PrintStatus();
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
    LOG_I(kTag, "TinyUSB Device task running on USB0 (CDC ACM VCP)");

    for (;;) {
        tud_task();
    }
}

void CdcConsoleTask(void* param) {
    (void)param;

    // Initialize RepliClay hardware inside a FreeRTOS task so I2C/SPI timeouts & IRQs are live.
    LOG_I(kTag, "IREF CAL | NO MOTORS | DD27 3300 mV");
    const auto st = g_board.Init();
    LOG_I(kTag,
          "RepliClay init: I2C2=%u PCA9685=%u (%lu Hz) SPI1=%u (%lu Hz) 5x595=%u",
          unsigned(st.i2c_ok),
          unsigned(st.pca_ok),
          static_cast<unsigned long>(st.pca_report.actual_freq_hz),
          unsigned(st.spi_ok),
          static_cast<unsigned long>(st.spi_actual_hz),
          unsigned(st.sr_ok));

    if (st.ready) {
        const auto d = ReadDiag();
        LOG_I(kTag, "FAULT_N X=%u Y=%u Z=%u E=%u H=%u GPIO_OK=%u",
              d.level(4), d.level(5), d.level(2), d.level(1), d.level(3), unsigned(d.valid()));
    }
    char line[128]{};
    size_t line_len = 0;

    bool was_connected = false;
    bool overflow = false;

    for (;;) {
        const bool connected = tud_cdc_connected();
        if (g_board.InitStatus().ready && g_board.CalTicks() &&
            (!connected || g_board.FaultActive() || !ReadDiag().valid())) {
            report_settled = false;
            armed=false;
            const auto off = g_board.SetCalTicks(0);
            LOG_W(kTag, "IREF interlock: IREF FULL OFF %s", HAL::I2C::status_name(off));
            if (connected) {
                CdcWriteStr("\r\nInterlock: requested cal 0");
                PrintStatus();
            }
        }
        if (report_settled && connected && g_board.InitStatus().ready && g_board.Settled()) {
            report_settled = false;
            if (line_len == 0) PrintStatus();
        }
        if (connected && !was_connected) {
            overflow = false;
            was_connected = true;
            line_len = 0;
            CdcWriteStr("\r\n=== IREF CAL 5AXIS - NO MOTORS ===\r\nType 'help' + Enter\r\n");
            PrintStatus();
        } else if (!connected && was_connected) {
            report_settled = false;
            armed=false;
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

    LOG_I(kTag, "IREF CAL 5AXIS - NO MOTORS (FreeRTOS + TinyUSB CDC)");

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
