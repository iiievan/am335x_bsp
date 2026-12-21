#include "HidMouse.hpp"

#include "log/log.h"

namespace DRIVERS::HID {
namespace {

constexpr uint8_t kConfigurationType = 0x02;
constexpr uint8_t kInterfaceType = 0x04;
constexpr uint8_t kEndpointType = 0x05;
constexpr uint8_t kHidType = 0x21;
constexpr uint8_t kReportType = 0x22;
constexpr uint8_t kConfigurationHeaderSize = 9;
constexpr uint8_t kHidHeaderSize = 6;
constexpr uint8_t kHidEntrySize = 3;

uint16_t ReadLe16(const uint8_t* data) noexcept {
    return static_cast<uint16_t>(unsigned(data[0]) | (unsigned(data[1]) << 8));
}

size_t AppendText(char* dst, size_t capacity, size_t offset, const char* text) noexcept {
    while (*text != '\0' && offset + 1 < capacity) {
        dst[offset++] = *text++;
    }
    dst[offset] = '\0';
    return offset;
}

void FormatButtonEvents(uint8_t previous, uint8_t current, char* out, size_t capacity) noexcept {
    if (capacity == 0) return;
    out[0] = '\0';
    const uint8_t changed = static_cast<uint8_t>(previous ^ current);
    if (changed == 0) return;

    constexpr const char* kNames[] = {"L", "R", "M", "B4", "B5"};
    size_t pos = AppendText(out, capacity, 0, " [");
    bool first = true;
    for (unsigned bit = 0; bit < sizeof(kNames) / sizeof(kNames[0]); ++bit) {
        const uint8_t mask = static_cast<uint8_t>(1u << bit);
        if ((changed & mask) == 0) continue;
        if (!first) pos = AppendText(out, capacity, pos, " ");
        first = false;
        pos = AppendText(out, capacity, pos, kNames[bit]);
        pos = AppendText(out, capacity, pos, (current & mask) ? ":DOWN" : ":UP");
    }
    (void)AppendText(out, capacity, pos, "]");
}

}  // namespace

HidMouse::ConfigurationStatus HidMouse::scan_configuration(const uint8_t* data,
                                                           size_t size,
                                                           BootMouseEndpoint& out) noexcept {
    out = {};
    if (data == nullptr || size < kConfigurationHeaderSize ||
        data[0] != kConfigurationHeaderSize || data[1] != kConfigurationType ||
        ReadLe16(data + 2) != size || data[5] == 0) {
        return ConfigurationStatus::Malformed;
    }

    bool in_boot_mouse = false;
    BootMouseEndpoint candidate{};
    for (size_t offset = kConfigurationHeaderSize; offset < size;) {
        const uint8_t* desc = data + offset;
        const size_t remaining = size - offset;
        const size_t length = desc[0];
        if (length < 2 || length > remaining) return ConfigurationStatus::Malformed;
        offset += length;

        switch (desc[1]) {
            case kInterfaceType:
                if (length < 9) return ConfigurationStatus::Malformed;
                in_boot_mouse = (desc[3] == 0 && desc[5] == kHidClass &&
                                 desc[6] == kBootSubclass && desc[7] == kMouseProtocol);
                if (in_boot_mouse) {
                    candidate = {};
                    candidate.interface_number = desc[2];
                    candidate.alternate_setting = desc[3];
                    candidate.subclass = desc[6];
                    candidate.protocol = desc[7];
                }
                break;

            case kHidType:
                if (!in_boot_mouse) break;
                if (length < kHidHeaderSize ||
                    desc[5] > (length - kHidHeaderSize) / kHidEntrySize) {
                    return ConfigurationStatus::Malformed;
                }
                for (unsigned i = 0; i < desc[5]; ++i) {
                    const uint8_t* entry = desc + kHidHeaderSize + i * kHidEntrySize;
                    if (entry[0] == kReportType) {
                        candidate.report_descriptor_length = ReadLe16(entry + 1);
                        break;
                    }
                }
                break;

            case kEndpointType:
                if (length < 7) return ConfigurationStatus::Malformed;
                if (in_boot_mouse && (desc[2] & 0x80u) != 0 && (desc[3] & 0x03u) == 0x03u) {
                    const uint8_t ep_addr = desc[2];
                    const uint16_t max_packet = static_cast<uint16_t>(ReadLe16(desc + 4) & 0x07FFu);
                    const uint8_t interval = desc[6];
                    if ((ep_addr & 0x70u) != 0 || (ep_addr & 0x0Fu) == 0 || max_packet == 0 ||
                        interval == 0) {
                        return ConfigurationStatus::Malformed;
                    }
                    candidate.endpoint_address = ep_addr;
                    candidate.max_packet_size = max_packet;
                    candidate.interval = interval;
                    out = candidate;
                    return ConfigurationStatus::Found;
                }
                break;

            default:
                break;
        }
    }

    return ConfigurationStatus::NoBootMouse;
}

bool HidMouse::Report::Parse(const uint8_t* data, size_t size) noexcept {
    if (data == nullptr || size < kMinSize || size > kMaxSize) return false;
    for (size_t i = 0; i < size; ++i) {
        raw_[i] = data[i];
    }
    raw_size_ = size;
    buttons_ = data[0];
    dx_ = static_cast<int8_t>(data[1]);
    dy_ = static_cast<int8_t>(data[2]);
    wheel_ = (size >= 4) ? static_cast<int8_t>(data[3]) : int8_t{0};
    return true;
}

void HidMouse::Report::Log([[maybe_unused]] uint8_t previous_buttons,
                           [[maybe_unused]] int32_t pos_x,
                           [[maybe_unused]] int32_t pos_y,
                           [[maybe_unused]] int32_t wheel_total,
                           [[maybe_unused]] bool include_raw) const noexcept {
    [[maybe_unused]] char events[48]{};
    FormatButtonEvents(previous_buttons, buttons_, events, sizeof(events));

    [[maybe_unused]] char hex[3 * kMaxSize]{};
    if (include_raw) {
        constexpr char kHex[] = "0123456789ABCDEF";
        for (size_t i = 0; i < raw_size_; ++i) {
            hex[i * 3] = kHex[raw_[i] >> 4];
            hex[i * 3 + 1] = kHex[raw_[i] & 0x0Fu];
            hex[i * 3 + 2] = (i + 1 < raw_size_) ? ' ' : '\0';
        }
    }

    LOG_I("mouse",
          "btn=%c%c%c%s dx=%+d dy=%+d wh=%+d pos=(%ld,%ld) wh_tot=%ld%s%s",
          left() ? 'L' : '-',
          right() ? 'R' : '-',
          middle() ? 'M' : '-',
          events,
          int(dx_),
          int(dy_),
          int(wheel_),
          static_cast<long>(pos_x),
          static_cast<long>(pos_y),
          static_cast<long>(wheel_total),
          include_raw ? " raw=" : "",
          hex);
}

}  // namespace DRIVERS::HID
