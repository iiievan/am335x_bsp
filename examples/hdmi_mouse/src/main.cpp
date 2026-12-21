#include <array>
#include <cstddef>
#include <cstdint>

#include "BoardInit.hpp"
#include "DeviceEnumerator.hpp"
#include "HdmiDisplay.hpp"
#include "MouseUi.hpp"
#include "ScreenLog.hpp"
#include "drivers/hid/HidMouse.hpp"
#include "hal/USB/UsbHostPort.hpp"
#include "hal/USB/UsbTypes.hpp"
#include "log/log.h"
#include "regs/REGS.hpp"
#include "startup/cp15.h"

namespace {

using DRIVERS::HID::HidMouse;
using HAL::VIDEO::Mode;
using hdmi_mouse::ActionKind;
using hdmi_mouse::MouseUi;
using hdmi_mouse::ScreenLogLine;
using hdmi_mouse::ScreenLogSink;
using hdmi_mouse::UiAction;
using HAL::USB::AttachWait;
using HAL::USB::ConfigurationHeader;
using HAL::USB::DescriptorType;
using HAL::USB::DeviceDescriptor;
using HAL::USB::DisconnectReason;
using HAL::USB::InterruptInResult;
using HAL::USB::PortId;
using HAL::USB::ReadLe16;
using HAL::USB::ScopedHostSession;
using HAL::USB::SetupPacket;
using HAL::USB::SpeedName;
using HAL::USB::UsbHostPort;
using usb1_example::DeviceEnumerator;

constexpr char kTag[] = "hdmi_mouse";
constexpr size_t kPixels = size_t(HAL::VIDEO::max_width) * HAL::VIDEO::max_height;
alignas(64) uint16_t framebuffer[kPixels] __attribute__((section(".framebuffer")));

constexpr uint8_t kAssignedDeviceAddress = 1;
constexpr uint8_t kDefaultConfigurationIndex = 0;
constexpr uint8_t kDescriptorHid = 0x21;
constexpr uint8_t kHidHeaderSize = 6;
constexpr uint8_t kHidEntrySize = 3;
constexpr size_t kMaxHidReportDescriptorLength = 1024;
constexpr size_t kDumpBytesPerLine = 16;
constexpr uint32_t kDisconnectSettleMs = 50;
constexpr uint32_t kFaultRestartDelayMs = 200;
constexpr unsigned kMaxConsecutiveBusFaults = 3;
constexpr uint32_t kLogFlushIdleDelayMs = 25;
constexpr uint32_t kLogFlushMaxLatencyMs = 120;

const char* BuildLogBadge() noexcept {
#if defined(DEBUG)
    constexpr const char* kCfg = "DBG";
#elif defined(AM335X_BAREMETAL_LOG_RTT) && AM335X_BAREMETAL_LOG_RTT
    constexpr const char* kCfg = "RWDI";
#else
    constexpr const char* kCfg = "REL";
#endif

#if AM335X_BAREMETAL_LOG_RTT && AM335X_BAREMETAL_LOG_UART
    (void)kCfg;
#if defined(DEBUG)
    return "DBG RTT+UART0+LCD";
#else
    return "RWDI RTT+UART0+LCD";
#endif
#elif AM335X_BAREMETAL_LOG_RTT
    (void)kCfg;
#if defined(DEBUG)
    return "DBG RTT+LCD";
#else
    return "RWDI RTT+LCD";
#endif
#else
    (void)kCfg;
#if defined(DEBUG)
    return "DBG UART0+LCD";
#elif defined(NDEBUG)
    return "REL UART0+LCD";
#else
    return "UART0+LCD";
#endif
#endif
}

struct ScreenLogPresenter {
    ScreenLogSink* sink = nullptr;
    MouseUi* ui = nullptr;
    uint32_t drawn_sequence = 0;
    uint32_t last_flush_ms = 0;
    uint32_t last_ui_activity_ms = 0;

    void MarkUiActivity() noexcept { last_ui_activity_ms = HAL::USB::NowMs(); }

    void Flush(bool force) noexcept {
        if (sink == nullptr || ui == nullptr) return;
        const uint32_t pending_seq = sink->sequence();
        if (pending_seq == drawn_sequence) return;

        const uint32_t now = HAL::USB::NowMs();
        if (!force) {
            const bool ui_idle = (now - last_ui_activity_ms) >= kLogFlushIdleDelayMs;
            const bool overdue = (now - last_flush_ms) >= kLogFlushMaxLatencyMs;
            if (!ui_idle && !overdue) return;
        }

        ScreenLogLine snapshot[ScreenLogSink::kVisibleLines]{};
        drawn_sequence = sink->Snapshot(snapshot);
        ui->UpdateLogLines(snapshot);
        cp15_DSB_barrier();
        last_flush_ms = now;
    }
};

ScreenLogPresenter g_screen_log{};

void OnUsbWaitIdle() noexcept {
    g_screen_log.Flush(true);
}

struct MouseProbe {
    DeviceDescriptor device{};
    uint8_t configuration_value = 0;
    bool has_boot_mouse = false;
    HidMouse::BootMouseEndpoint endpoint{};
};

void PaintInitialFrame(const Mode& mode, uint16_t* pixels) noexcept {
    MouseUi initial_ui(pixels, mode.width, mode.height, BuildLogBadge());
    initial_ui.DrawInitialScene();
}

void CheckLcdcHealth([[maybe_unused]] const char* stage) noexcept {
    const REGS::LCDC::LCDC_IRQ_reg_t irq{REGS::LCDC::AM335X_LCDC->IRQSTATUS_RAW.reg};
    if (irq.b.FIFO_UNDERFLOW || irq.b.SYNC_LOST) {
        LOG_W(kTag,
              "LCDC alert at %s (IRQ_RAW=%08lX RASTER_CTRL=%08lX)",
              stage,
              static_cast<unsigned long>(irq.reg),
              static_cast<unsigned long>(REGS::LCDC::AM335X_LCDC->RASTER_CTRL.reg));
    }
}

void FormatHexDump(const uint8_t* bytes, size_t length, char* out) noexcept {
    constexpr char kHex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < length; ++i) {
        const uint8_t value = bytes[i];
        out[i * 3] = kHex[value >> 4];
        out[i * 3 + 1] = kHex[value & 0x0Fu];
        out[i * 3 + 2] = (i + 1 < length) ? ' ' : '\0';
    }
}

[[maybe_unused]] const char* TransferTypeName(uint8_t attributes) noexcept {
    switch (attributes & 0x03u) {
        case 0:
            return "Control";
        case 1:
            return "Isochronous";
        case 2:
            return "Bulk";
        case 3:
            return "Interrupt";
    }
    return "?";
}

void LogConfigurationDescriptors(const uint8_t* config, uint16_t total) noexcept {
    LOG_I(kTag,
          "Configuration: wTotalLength=%u bNumInterfaces=%u bConfigurationValue=%u "
          "bmAttributes=0x%02X bMaxPower=%u mA",
          unsigned(total),
          unsigned(config[4]),
          unsigned(config[5]),
          unsigned(config[7]),
          unsigned(config[8]) * 2u);

    for (size_t offset = ConfigurationHeader::kSize; offset < total;) {
        const uint8_t* desc = config + offset;
        const size_t remaining = total - offset;
        const size_t length = desc[0];
        if (length < 2 || length > remaining) {
            LOG_W(kTag, "Truncated descriptor at offset %u", unsigned(offset));
            break;
        }
        offset += length;

        const uint8_t type = desc[1];
        if (type == static_cast<uint8_t>(DescriptorType::kInterface) && length >= 9) {
            [[maybe_unused]] const bool is_boot_mouse =
                (desc[5] == HidMouse::kHidClass && desc[6] == HidMouse::kBootSubclass &&
                 desc[7] == HidMouse::kMouseProtocol);
            LOG_I(kTag,
                  "  Interface %u alt=%u class=%02X/%02X/%02X eps=%u%s",
                  unsigned(desc[2]),
                  unsigned(desc[3]),
                  unsigned(desc[5]),
                  unsigned(desc[6]),
                  unsigned(desc[7]),
                  unsigned(desc[4]),
                  is_boot_mouse ? " [HID Boot Mouse]" : "");
        } else if (type == kDescriptorHid && length >= kHidHeaderSize) {
            [[maybe_unused]] uint16_t report_len = 0;
            const size_t max_entries = (length - kHidHeaderSize) / kHidEntrySize;
            const size_t count = desc[5] < max_entries ? desc[5] : max_entries;
            for (size_t i = 0; i < count; ++i) {
                const uint8_t* entry = desc + kHidHeaderSize + i * kHidEntrySize;
                if (entry[0] == static_cast<uint8_t>(DescriptorType::kHidReport)) {
                    report_len = ReadLe16(entry + 1);
                    break;
                }
            }
            LOG_I(kTag,
                  "  HID bcdHID=%04X numDesc=%u reportDescLen=%u",
                  unsigned(ReadLe16(desc + 2)),
                  unsigned(desc[5]),
                  unsigned(report_len));
        } else if (type == static_cast<uint8_t>(DescriptorType::kEndpoint) && length >= 7) {
            const uint8_t ep_addr = desc[2];
            [[maybe_unused]] const bool is_in = (ep_addr & 0x80u) != 0;
            LOG_I(kTag,
                  "  Endpoint 0x%02X (%s %s) maxPacket=%u bInterval=%u",
                  unsigned(ep_addr),
                  TransferTypeName(desc[3]),
                  is_in ? "IN" : "OUT",
                  unsigned(ReadLe16(desc + 4) & 0x07FFu),
                  unsigned(desc[6]));
        }
    }
}

bool DumpHidReportDescriptor(DeviceEnumerator& enumerator,
                             uint8_t interface_number,
                             uint16_t length,
                             uint8_t max_packet) noexcept {
    if (length == 0 || length > kMaxHidReportDescriptorLength) {
        LOG_W(kTag,
              "Skipping HID Report Descriptor (interface=%u length=%u)",
              unsigned(interface_number),
              unsigned(length));
        return true;
    }

    std::array<uint8_t, kMaxHidReportDescriptorLength> report{};
    LOG_I(kTag,
          "GET_DESCRIPTOR(Report) interface=%u length=%u",
          unsigned(interface_number),
          unsigned(length));
    if (!enumerator.ReadDescriptor(SetupPacket::GetHidReportDescriptor(interface_number, length),
                                   report.data(),
                                   max_packet)) {
        return false;
    }

    char dump[3 * kDumpBytesPerLine]{};
    for (size_t offset = 0; offset < length; offset += kDumpBytesPerLine) {
        const size_t remaining = length - offset;
        const size_t count = remaining < kDumpBytesPerLine ? remaining : kDumpBytesPerLine;
        FormatHexDump(report.data() + offset, count, dump);
        LOG_I(kTag, "HID Report Descriptor [%04X]: %s", unsigned(offset), dump);
    }
    return true;
}

bool ProbeAttachedDevice(UsbHostPort& port,
                         [[maybe_unused]] unsigned session,
                         MouseProbe& probe) noexcept {
    probe = {};
    DeviceEnumerator enumerator(port);
    if (!enumerator.EnumerateDevice(kAssignedDeviceAddress, &probe.device)) {
        return false;
    }

    LOG_I(kTag,
          "Session #%u attached: %s VID:PID=%04X:%04X bcdUSB=%04X EP0=%u cfg=%u",
          session,
          SpeedName(port.speed()),
          unsigned(probe.device.vendor_id()),
          unsigned(probe.device.product_id()),
          unsigned(probe.device.bcd_usb()),
          unsigned(probe.device.max_packet_size0()),
          unsigned(probe.device.num_configurations()));

    if (probe.device.num_configurations() == 0) {
        LOG_W(kTag, "Device advertises no configurations");
        return true;
    }

    const uint8_t ep0_max = probe.device.max_packet_size0();
    ConfigurationHeader header{};
    if (!enumerator.ReadDescriptor(DescriptorType::kConfiguration,
                                   kDefaultConfigurationIndex,
                                   header.raw.data(),
                                   static_cast<uint16_t>(header.raw.size()),
                                   ep0_max) ||
        !header.IsValid()) {
        LOG_W(kTag, "Session #%u invalid Configuration header", session);
        return false;
    }

    const uint16_t total = header.total_length();
    std::array<uint8_t, ConfigurationHeader::kMaxTotalLength> config{};
    if (!enumerator.ReadDescriptor(DescriptorType::kConfiguration,
                                   kDefaultConfigurationIndex,
                                   config.data(),
                                   total,
                                   ep0_max)) {
        return false;
    }

    LogConfigurationDescriptors(config.data(), total);
    probe.configuration_value = header.configuration_value();

    const auto scan = HidMouse::scan_configuration(config.data(), total, probe.endpoint);
    if (scan == HidMouse::ConfigurationStatus::Malformed) {
        LOG_W(kTag, "Configuration Descriptor is malformed");
        return false;
    }
    if (scan == HidMouse::ConfigurationStatus::NoBootMouse) {
        LOG_W(kTag, "No HID Boot Mouse interface (03/01/02) found; tracking hot-plug only");
        return true;
    }

    LOG_I(kTag, "SET_CONFIGURATION(%u)", unsigned(probe.configuration_value));
    if (!port.ControlNoData(SetupPacket::SetConfiguration(probe.configuration_value))) {
        return false;
    }

    if (!DumpHidReportDescriptor(enumerator,
                                 probe.endpoint.interface_number,
                                 probe.endpoint.report_descriptor_length,
                                 ep0_max)) {
        LOG_W(kTag, "HID Report Descriptor read failed");
        return false;
    }

    if (port.ControlNoData(SetupPacket::SetHidIdle(probe.endpoint.interface_number, 0))) {
        LOG_I(kTag, "SET_IDLE(interface=%u, 0) OK", unsigned(probe.endpoint.interface_number));
    } else {
        if (!port.CanRetrySession()) return false;
        LOG_W(kTag, "SET_IDLE rejected; continuing with device default idle rate");
    }

#if AM335X_HDMI_MOUSE_BOOT_PROTOCOL
    const auto boot_proto =
        SetupPacket::SetHidProtocol(probe.endpoint.interface_number, HidMouse::kProtocolBoot);
    if (port.ControlNoData(boot_proto)) {
        LOG_I(kTag, "SET_PROTOCOL(Boot) OK");
    } else {
        if (!port.CanRetrySession()) return false;
        LOG_W(kTag, "SET_PROTOCOL(Boot) rejected; continuing with default protocol");
    }
#endif

    if (probe.endpoint.max_packet_size < HidMouse::Report::kMinSize) {
        LOG_E(kTag,
              "Mouse Interrupt IN maxPacket=%u is too small",
              unsigned(probe.endpoint.max_packet_size));
        return false;
    }
    if (!port.ConfigureInterruptIn(kAssignedDeviceAddress,
                                   probe.endpoint.endpoint_address,
                                   probe.endpoint.max_packet_size,
                                   probe.endpoint.interval)) {
        return false;
    }

    probe.has_boot_mouse = true;
    return true;
}

void LogUiAction([[maybe_unused]] const UiAction& action,
                 [[maybe_unused]] const MouseUi& ui) noexcept {
    switch (action.kind) {
        case ActionKind::kNone:
            break;
        case ActionKind::kButtonToggled:
            LOG_I(kTag,
                  "UI BTN %u -> %s (color=%s clicks=%lu)",
                  action.button_index + 1,
                  action.button_on ? "ON" : "OFF",
                  action.color_name,
                  static_cast<unsigned long>(action.clicks));
            break;
        case ActionKind::kButtonColorCycled:
            LOG_I(kTag, "UI BTN %u color -> %s", action.button_index + 1, action.color_name);
            break;
        case ActionKind::kResetAll:
            LOG_I(kTag, "UI RESET: cleared buttons, wheel, and draw pad");
            break;
        case ActionKind::kCentered:
            LOG_I(kTag, "UI cursor centered at (%d,%d)", ui.cursor_x(), ui.cursor_y());
            break;
    }
}

uint32_t PollMouseWithUi(UsbHostPort& port, MouseUi& ui) noexcept {
    uint8_t packet[HidMouse::Report::kMaxSize]{};
    HidMouse::Report report;
    uint8_t previous_buttons = 0;
    uint32_t packet_count = 0;
    bool bad_report = false;

    for (;;) {
        size_t received = 0;
        const auto result = port.PollInterruptIn(packet, sizeof(packet), received);
        if (result == InterruptInResult::kFailed) {
            return packet_count;
        }
        if (result == InterruptInResult::kPending) {
            // Render buffered log lines only during idle gaps between USB mouse reports.
            g_screen_log.Flush(false);
            continue;
        }

        ++packet_count;
        if (report.Parse(packet, received)) {
            bad_report = false;
            if (report.HasActivity(previous_buttons)) {
                const auto action =
                    ui.OnMouseInput(report.dx(), report.dy(), report.wheel(), report.buttons());
                cp15_DSB_barrier();
                g_screen_log.MarkUiActivity();
                LogUiAction(action, ui);

                const bool button_or_wheel =
                    (report.buttons() != previous_buttons) || (report.wheel() != 0);
                if (button_or_wheel || (AM335X_HDMI_MOUSE_LOG_MOVES != 0)) {
                    report.Log(previous_buttons,
                               ui.cursor_x(),
                               ui.cursor_y(),
                               ui.wheel_total(),
                               AM335X_HDMI_MOUSE_RAW != 0);
                }
            }
            previous_buttons = report.buttons();
        } else if (!bad_report) {
            bad_report = true;
            LOG_W(kTag, "Unexpected mouse report length: %u bytes", unsigned(received));
        }
    }
}

}  // namespace

int main() {
    if (!EXAMPLES::InitPioBoard(EXAMPLES::PioMemory::kFlatUncached)) {
        return 1;
    }

    ScreenLogSink screen_log;
    LOG_I(kTag, "BBB HDMI + USB1 Mouse Interactive Demo (%s)", BuildLogBadge());

    Mode mode{};
    if (!EXAMPLES::StartHdmiDisplay(kTag,
                                    framebuffer,
                                    kPixels,
                                    PaintInitialFrame,
                                    mode,
                                    false,
                                    EXAMPLES::HdmiAttachWait::kUntilConnected)) {
        return 1;
    }
    LOG_I(kTag, "HDMI UI active at %ux%u", unsigned(mode.width), unsigned(mode.height));

    MouseUi ui(framebuffer, mode.width, mode.height, BuildLogBadge());
    g_screen_log.sink = &screen_log;
    g_screen_log.ui = &ui;
    g_screen_log.Flush(true);

    UsbHostPort port(PortId::kUsb1,
                     AM335X_USB1_HS_NEGOTIATION != 0,
                     AM335X_USB1_USE_IRQ != 0);
    unsigned session_number = 0;
    unsigned consecutive_bus_faults = 0;

    for (;;) {
        if (!port.Start()) {
            LOG_E(kTag, "Failed to start USB1 host session");
            g_screen_log.Flush(true);
            return 1;
        }
        CheckLcdcHealth("after USB1 Start");
        g_screen_log.Flush(true);

        ScopedHostSession session_guard(port);
        for (;;) {
            if (!port.Connect(AttachWait::kUntilAttached, OnUsbWaitIdle)) {
                LOG_E(kTag, "USB1 Connect failed");
                g_screen_log.Flush(true);
                break;
            }

            ++session_number;
            const uint32_t attached_at_ms = HAL::USB::NowMs();
            MouseProbe probe{};
            if (ProbeAttachedDevice(port, session_number, probe)) {
                consecutive_bus_faults = 0;
                if (probe.has_boot_mouse) {
                    ui.SetUsbOnline(true,
                                    session_number,
                                    probe.device.vendor_id(),
                                    probe.device.product_id());
                    cp15_DSB_barrier();
                    CheckLcdcHealth("after USB1 enumerate");

                    LOG_I(kTag,
                          "Session #%u GUI cursor ready (VID:PID=%04X:%04X IRQs=%lu)",
                          session_number,
                          unsigned(probe.device.vendor_id()),
                          unsigned(probe.device.product_id()),
                          static_cast<unsigned long>(port.irq_count()));
                    g_screen_log.Flush(true);

                    [[maybe_unused]] const uint32_t packets = PollMouseWithUi(port, ui);
                    [[maybe_unused]] const uint32_t online_ms =
                        HAL::USB::NowMs() - attached_at_ms;

                    ui.SetUsbOnline(false, session_number);
                    cp15_DSB_barrier();
                    CheckLcdcHealth("after USB1 disconnect");

                    LOG_I(kTag,
                          "Session #%u ended after %lu ms (%lu reports, IRQs=%lu)",
                          session_number,
                          static_cast<unsigned long>(online_ms),
                          static_cast<unsigned long>(packets),
                          static_cast<unsigned long>(port.irq_count()));
                    g_screen_log.Flush(true);
                    if (!port.CanRetrySession()) {
                        LOG_W(kTag, "Bus/VBUS fault detected; restarting USB1 host session");
                        g_screen_log.Flush(true);
                        break;
                    }
                } else {
                    LOG_I(kTag,
                          "Session #%u online (non-mouse VID:PID=%04X:%04X) - unplug to continue",
                          session_number,
                          unsigned(probe.device.vendor_id()),
                          unsigned(probe.device.product_id()));
                    g_screen_log.Flush(true);
                    const auto reason = port.WaitForDisconnect();
                    [[maybe_unused]] const uint32_t online_ms =
                        HAL::USB::NowMs() - attached_at_ms;
                    LOG_I(kTag,
                          "Session #%u ended after %lu ms (%s)",
                          session_number,
                          static_cast<unsigned long>(online_ms),
                          UsbHostPort::DisconnectReasonName(reason));
                    g_screen_log.Flush(true);
                    if (reason != DisconnectReason::kDisconnected ||
                        !port.CanRetrySession()) {
                        LOG_W(kTag, "Bus/VBUS fault detected; restarting USB1 host session");
                        g_screen_log.Flush(true);
                        break;
                    }
                }

                // Keep VBUS active for fast, clean hot-replug detection.
                port.ResetDeviceState();
                HAL::USB::DelayMs(kDisconnectSettleMs);
                LOG_I(kTag, "USB1 ready for next hot-plug (VBUS remains ON)");
                g_screen_log.Flush(true);
                continue;
            }

            if (!port.CanRetrySession()) {
                LOG_W(kTag,
                      "Session #%u aborted by bus/VBUS fault; restarting USB1 session",
                      session_number);
                g_screen_log.Flush(true);
                break;
            }

            LOG_W(kTag,
                  "Session #%u setup interrupted; keeping VBUS ON and waiting again",
                  session_number);
            g_screen_log.Flush(true);
            port.ResetDeviceState();
            HAL::USB::DelayMs(kDisconnectSettleMs);
        }

        // Session loop exited due to VBUS/babble fault: ScopedHostSession stops VBUS here.
        ++consecutive_bus_faults;
        if (consecutive_bus_faults >= kMaxConsecutiveBusFaults) {
            LOG_E(kTag, "USB1 bus fault limit reached (%u); stopping", consecutive_bus_faults);
            g_screen_log.Flush(true);
            return 1;
        }
        HAL::USB::DelayMs(kFaultRestartDelayMs);
    }
}
