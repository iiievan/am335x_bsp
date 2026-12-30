
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

#include <cstring>

#include "BoardInit.hpp"
#include "FreeRTOS.h"
#include "RepliClayBoard.hpp"
#include "StepGen.hpp"
#include "Bench.hpp"
#if XYZ_THERMAL
#include "Thermal.hpp"
#include "drivers/pmic/Tps65217.hpp"
#endif
#include "regs/GPIO.hpp"
#include "regs/CONTROL_MODULE.hpp"
#include "hal/boards/repliclay_iref.hpp"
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
#if XYZ_THERMAL
constexpr char profile[]="XYZ THERMAL";
constexpr char commands[]="arm xyz | hold | run | slow | up | down | stop";
#elif X8_MOTOR
constexpr char profile[]="MOTOR X8 ONLY";
constexpr char commands[]="arm x8 | hold | up (+50 to 300) | fwd | rev | turn";
#else
constexpr char profile[]="LOGIC NO MOTORS";
constexpr char commands[]="probe | ref 150 | ref 200 | ref 250 | ref 300";
#endif
namespace Iref = HAL::BOARD::REPLICLAY::Iref;
// TinyUSB callbacks run on the device task. Remember even short link losses.
uint32_t link_epoch=0;
uint32_t accepted_epoch=0;
void LinkLost(){ __atomic_fetch_add(&link_epoch,1u,__ATOMIC_RELAXED); }
uint32_t Epoch(){ return __atomic_load_n(&link_epoch,__ATOMIC_RELAXED); }
#if XYZ_THERMAL
// One DMTimer4 ISR, three direct GPIO writes. No serial scheduling of axes.
constexpr Axis motors[]={Axis::X,Axis::Y,Axis::Z};
void GroupStep(Axis, bool high) noexcept {
    for(auto a:motors) RepliClayBoard::SetStepPin(a,high);
}
void GroupDir(Axis, bool positive) noexcept {
    for(auto a:motors) RepliClayBoard::SetDirPin(a,positive);
}
struct GroupHardware {
    bool external=false;
    bool healthy() {
        return external && Epoch()==accepted_epoch && g_board.InitStatus().ready &&
               tud_cdc_connected() && !tud_suspended() && ReadDiag().valid() && !g_board.FaultActive();
    }
    bool settled() {return g_board.Settled();}
    bool enable() {
        for(auto a:motors) if(g_board.GetAxisCurrentMa(a)) return false;
        return healthy() && g_board.SetXyzEnabled(true)==HAL::SPI::Status::Ok;
    }
    bool disable() {
        return g_board.InitStatus().ready && g_board.SetAllSteppersEnabled(false)==HAL::SPI::Status::Ok;
    }
    bool write(unsigned ma) {
        for(auto a:motors) {
            if(ma && !healthy()) return false;
            if(g_board.SetAxisCurrentMa(a,uint16_t(ma))!=HAL::I2C::Status::Ok) return false;
        }
        return true;
    }
    bool start(unsigned hz) {return healthy() && g_stepgen.StartStream(hz);}
    bool busy() {return g_stepgen.IsBusy();}
    unsigned done() {return g_stepgen.StepsDone();}
    void halt() {g_stepgen.Stop();GroupDir(Axis::X,false);}
} hw;
Thermal::Bench<GroupHardware> bench{hw};

void PrintStatus() {
    const auto d=ReadDiag();
    uint16_t n[3]{};
    for(unsigned i=0;i<3;++i) (void)Iref::Ticks(i,bench.requested,n[i]);
    const unsigned sec=bench.running?(HAL::USB::NowMs()-bench.runStart)/1000u:0;
    const unsigned hz=hw.busy()?g_stepgen.ActiveFreqHz():0;
    CdcPrintf("\r\n%s %s init=%u ACPWR=%u GPIO_OK=%u FAULT_N=%02X Settled=%u"
              "\r\nXYZ_cmd=%u EH_cmd=0 requested_mA=%u target_mA=%u N=%u/%u/%u"
              "\r\nC43/C58/C73_est_uV=%u/%u/%u run_s=%u Hz=%u pulses_last_per_axis=%u\r\n> ",
              profile,Thermal::Name(bench.state),unsigned(g_board.InitStatus().ready),unsigned(hw.external),
              unsigned(d.valid()),unsigned(d.data&kFaultMask),unsigned(hw.settled()),unsigned(bench.enabled),
              bench.requested,bench.target,unsigned(n[0]),unsigned(n[1]),unsigned(n[2]),
              unsigned(Iref::Voltage(0,n[0])),unsigned(Iref::Voltage(1,n[1])),
              unsigned(Iref::Voltage(2,n[2])),sec,hz,hw.done());
}
#else
struct Hardware {
    bool healthy() {
        return Epoch()==accepted_epoch && g_board.InitStatus().ready && tud_cdc_connected() && !tud_suspended()
            && ReadDiag().valid() && !g_board.FaultActive();
    }
    bool settled(){return g_board.Settled();}
    bool enable(){return healthy() && !g_board.GetAxisCurrentMa(Axis::X) &&
        g_board.SetXyzEnabled(true)==HAL::SPI::Status::Ok;}
    bool disable(){return g_board.InitStatus().ready &&
        g_board.SetAllSteppersEnabled(false)==HAL::SPI::Status::Ok;}
    bool write(unsigned ma){return (!ma || healthy()) &&
        g_board.SetAxisCurrentMa(Axis::X,uint16_t(ma))==HAL::I2C::Status::Ok;}
    bool move(int steps,unsigned hz){return healthy() && g_stepgen.Start(Axis::X,steps,hz);}
    bool busy(){return g_stepgen.IsBusy();}
    unsigned done(){return g_stepgen.StepsDone();}
    void halt(){g_stepgen.Stop();RepliClayBoard::SetDirPin(Axis::X,false);}
} hw;
X8::Bench<X8_MOTOR!=0,Hardware> bench{hw};

void PrintStatus() {
    const auto d=ReadDiag();
    uint16_t n=0;
    (void)Iref::Ticks(0,bench.requested,n);
    const auto uv=Iref::Voltage(0,n);
    CdcPrintf("\r\n%s %s init=%u GPIO_OK=%u FAULT_N=%02X (want 3E) Settled=%u"
              "\r\nXYZ_cmd=%u EH_cmd=0 N=%u C43_est=%u uV nominal_if_enabled=%u mA target=%u pulses_last=%u\r\n> ",
              profile,X8::Name(bench.state),unsigned(g_board.InitStatus().ready),unsigned(d.valid()),
              unsigned(d.data&kFaultMask),unsigned(hw.settled()),unsigned(bench.enabled),
              unsigned(n),unsigned(uv),unsigned(Iref::NominalMa(uv)),bench.target,hw.done());
}
#endif
void HandleCommand(char* cmd) {
    if(!std::strcmp(cmd,"help")) CdcPrintf("\r\n%s | status | off | !",commands);
    else if(std::strcmp(cmd,"status") && !bench.command(cmd,HAL::USB::NowMs()))
        CdcWriteStr("\r\nRejected. Check profile, state, power, settling and FAULT. Type help.");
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
    LOG_I(kTag, "%s DD27=3300 mV", profile);
    const auto st = g_board.Init();
#if XYZ_THERMAL
    g_stepgen.Init(GroupStep,GroupDir);
    using DRIVERS::PMIC::Tps65217;
    HAL::I2C::Master bus(REGS::I2C::AM335x_I2C_0_BASE);
    Tps65217 pmic(bus,HAL::USB::NowMs);
    bool busReady=false;
    unsigned goodPower=0;
    uint32_t lastPower=HAL::USB::NowMs()-50u;
#else
    g_stepgen.Init(&RepliClayBoard::SetStepPin, &RepliClayBoard::SetDirPin);
#endif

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
#if XYZ_THERMAL
        const auto time=HAL::USB::NowMs();
        if(time-lastPower>=50) {
            lastPower=time;
            if(!busReady) busReady=bus.init(HAL::I2C::Speed::Standard)==HAL::I2C::Status::Ok;
            uint8_t status=0;
            if(busReady) busReady=pmic.ReadReg(Tps65217::Reg::kStatus,status,10u)==HAL::I2C::Status::Ok;
            if(!busReady || !(status & 8u)) goodPower=0;
            else if(goodPower<5) ++goodPower;
            hw.external=goodPower>=5;
        }
#endif
        const bool connected = tud_cdc_connected();
        const auto epoch=Epoch();
        bench.poll(HAL::USB::NowMs());
        if(epoch!=accepted_epoch) {
            accepted_epoch=epoch;
            line_len=0;
            overflow=false;
            tud_cdc_read_flush();
        }
        if(bench.event) {
#if XYZ_THERMAL
            LOG_I(kTag,"%s %s %s run_s=%u mA_cmd=%u Hz=%u pulses=%u",profile,bench.event,
                  Thermal::Name(bench.state),unsigned(bench.running?(HAL::USB::NowMs()-bench.runStart)/1000:0),
                  bench.requested,hw.busy()?unsigned(g_stepgen.ActiveFreqHz()):0u,hw.done());
#else
            LOG_I(kTag,"%s %s",profile,bench.event);
#endif
            if(connected && was_connected) {
                CdcPrintf("\r\n%s",bench.event);
                PrintStatus();
            }
            bench.event=nullptr;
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
                if(c=='!') {
                    bench.stop("emergency",true);
                    line_len=0; overflow=false;
                    tud_cdc_read_flush();
                    break;
                }
                if (c == '\r' || c == '\n') {
                    line[line_len] = '\0';
                    if (overflow) CdcWriteStr("\r\nInvalid control byte or line too long\r\n> ");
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
                } else {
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

void tud_cdc_line_state_cb(uint8_t, bool dtr, bool) { if(!dtr) LinkLost(); }
void tud_umount_cb(void) { LinkLost(); LOG_I(kTag, "USB0 unmounted"); }
void tud_suspend_cb(bool remote_wakeup_en) { LinkLost(); (void)remote_wakeup_en; }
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
