#include <array>
#include <cstddef>
#include <cstdint>

#include "BoardInit.hpp"
#include "DeviceEnumerator.hpp"
#include "Time.hpp"
#include "Usb1HostPort.hpp"
#include "UsbSpec.hpp"
#include "log/log.h"

namespace {

using usb1_example::ConfigurationHeader;
using usb1_example::DescriptorType;
using usb1_example::DeviceDescriptor;
using usb1_example::DeviceEnumerator;
using usb1_example::ReadLe16;
using usb1_example::ScopedHostSession;
using usb1_example::SpeedName;
using usb1_example::Usb1HostPort;

constexpr char kTag[] = "hdmi_mouse";
constexpr uint8_t kAssignedDeviceAddress = 1;
constexpr uint8_t kDefaultConfigurationIndex = 0;
constexpr uint8_t kDescriptorHid = 0x21;
constexpr uint8_t kHidHeaderSize = 6;
constexpr uint8_t kHidEntrySize = 3;
constexpr uint8_t kHidClass = 0x03;
constexpr uint8_t kHidBootSubclass = 0x01;
constexpr uint8_t kHidMouseProtocol = 0x02;
constexpr uint32_t kDisconnectSettleMs = 50;
constexpr uint32_t kFaultRestartDelayMs = 200;
constexpr unsigned kMaxConsecutiveBusFaults = 3;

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

bool InspectConfiguration(DeviceEnumerator& enumerator, uint8_t max_packet) noexcept {
    ConfigurationHeader header{};
    if (!enumerator.ReadDescriptor(DescriptorType::kConfiguration,
                                   kDefaultConfigurationIndex,
                                   header.raw.data(),
                                   static_cast<uint16_t>(header.raw.size()),
                                   max_packet)) {
        return false;
    }
    if (!header.IsValid()) {
        LOG_W(kTag,
              "Invalid Configuration header (bLength=%u type=%02X wTotalLength=%u)",
              unsigned(header.length()),
              unsigned(header.descriptor_type()),
              unsigned(header.total_length()));
        return false;
    }

    const uint16_t total = header.total_length();
    std::array<uint8_t, ConfigurationHeader::kMaxTotalLength> config{};
    if (!enumerator.ReadDescriptor(DescriptorType::kConfiguration,
                                   kDefaultConfigurationIndex,
                                   config.data(),
                                   total,
                                   max_packet)) {
        return false;
    }

    LOG_I(kTag,
          "Configuration: wTotalLength=%u bNumInterfaces=%u bConfigurationValue=%u "
          "bmAttributes=0x%02X bMaxPower=%u mA",
          unsigned(total),
          unsigned(header.num_interfaces()),
          unsigned(header.configuration_value()),
          unsigned(config[7]),
          unsigned(config[8]) * 2u);

    bool found_boot_mouse = false;
    for (size_t offset = ConfigurationHeader::kSize; offset < total;) {
        const uint8_t* desc = config.data() + offset;
        const size_t remaining = total - offset;
        const size_t length = desc[0];
        if (length < 2 || length > remaining) {
            LOG_W(kTag, "Truncated descriptor at offset %u", unsigned(offset));
            break;
        }
        offset += length;

        const uint8_t type = desc[1];
        if (type == static_cast<uint8_t>(DescriptorType::kInterface) && length >= 9) {
            const bool is_boot_mouse = (desc[5] == kHidClass && desc[6] == kHidBootSubclass &&
                                        desc[7] == kHidMouseProtocol);
            if (is_boot_mouse) found_boot_mouse = true;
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

    if (!found_boot_mouse) {
        LOG_W(kTag, "No HID Boot Mouse interface (03/01/02) advertised; still tracking hot-plug");
    }
    return true;
}

bool EnumerateAttachedDevice(Usb1HostPort& port,
                             [[maybe_unused]] unsigned session,
                             DeviceDescriptor& device) noexcept {
    DeviceEnumerator enumerator(port);
    if (!enumerator.EnumerateDevice(kAssignedDeviceAddress, &device)) {
        return false;
    }

    LOG_I(kTag,
          "Session #%u attached: %s VID:PID=%04X:%04X bcdUSB=%04X EP0=%u cfg=%u",
          session,
          SpeedName(port.speed()),
          unsigned(device.vendor_id()),
          unsigned(device.product_id()),
          unsigned(device.bcd_usb()),
          unsigned(device.max_packet_size0()),
          unsigned(device.num_configurations()));

    if (device.num_configurations() != 0) {
        if (!InspectConfiguration(enumerator, device.max_packet_size0())) {
            LOG_W(kTag, "Session #%u configuration read failed", session);
            return false;
        }
    }
    return true;
}

}  // namespace

int main() {
    if (!EXAMPLES::InitPioBoard(EXAMPLES::PioMemory::kFlatUncached)) {
        return 1;
    }

    LOG_I(kTag, "BBB USB1 Mouse Hot-Plug Monitor (Host PIO, RTT)");
    LOG_I(kTag, "Connect or disconnect USB mouse on USB1 Type-A at any time");

    Usb1HostPort port;
    unsigned session_number = 0;
    unsigned consecutive_bus_faults = 0;

    for (;;) {
        if (!port.Start()) {
            LOG_E(kTag, "Failed to start USB1 host session");
            return 1;
        }

        ScopedHostSession session_guard(port);
        for (;;) {
            if (!port.Connect(Usb1HostPort::AttachWait::kUntilAttached)) {
                LOG_E(kTag, "USB1 Connect failed");
                break;
            }

            ++session_number;
            const uint32_t attached_at_ms = usb1_example::NowMs();
            DeviceDescriptor device{};
            if (EnumerateAttachedDevice(port, session_number, device)) {
                consecutive_bus_faults = 0;
                LOG_I(kTag,
                      "Session #%u online (VID:PID=%04X:%04X) - unplug to test hot-disconnect",
                      session_number,
                      unsigned(device.vendor_id()),
                      unsigned(device.product_id()));

                const auto reason = port.WaitForDisconnect();
                [[maybe_unused]] const uint32_t online_ms = usb1_example::NowMs() - attached_at_ms;
                LOG_I(kTag,
                      "Session #%u ended after %lu ms (%s)",
                      session_number,
                      static_cast<unsigned long>(online_ms),
                      Usb1HostPort::DisconnectReasonName(reason));

                if (reason != Usb1HostPort::DisconnectReason::kDisconnected ||
                    !port.CanRetrySession()) {
                    LOG_W(kTag, "Bus/VBUS fault detected; restarting USB1 host session");
                    break;
                }

                // Keep VBUS active for fast, clean hot-replug detection.
                port.ResetDeviceState();
                usb1_example::DelayMs(kDisconnectSettleMs);
                LOG_I(kTag, "USB1 ready for next hot-plug (VBUS remains ON)");
                continue;
            }

            // Enumeration failed (e.g. device unplugged mid-EP0 or bus error).
            if (!port.CanRetrySession()) {
                LOG_W(kTag,
                      "Session #%u aborted by bus/VBUS fault; restarting USB1 session",
                      session_number);
                break;
            }

            LOG_W(kTag,
                  "Session #%u enumeration interrupted; keeping VBUS ON and waiting again",
                  session_number);
            port.ResetDeviceState();
            usb1_example::DelayMs(kDisconnectSettleMs);
        }

        // Session loop exited due to VBUS/babble fault: ScopedHostSession stops VBUS here.
        ++consecutive_bus_faults;
        if (consecutive_bus_faults >= kMaxConsecutiveBusFaults) {
            LOG_E(kTag, "USB1 bus fault limit reached (%u); stopping", consecutive_bus_faults);
            return 1;
        }
        usb1_example::DelayMs(kFaultRestartDelayMs);
    }
}
