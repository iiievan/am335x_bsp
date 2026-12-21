#include "Mpi7002.hpp"

#include "log/log.h"

namespace DRIVERS::TOUCH_SENSORS {
namespace {
constexpr uint8_t configuration_type = 0x02;
constexpr uint8_t interface_type = 0x04;
constexpr uint8_t endpoint_type = 0x05;
constexpr uint8_t hid_type = 0x21;
constexpr uint8_t report_type = 0x22;
constexpr uint8_t hid_class = 0x03;
constexpr uint8_t configuration_header_size = 9;
constexpr uint8_t hid_header_size = 6;
constexpr uint8_t hid_entry_size = 3;

// Captured on MPI7002 (0483:5750). Match the layout before using the fixed offsets below.
constexpr uint8_t kReportDescriptor[] = {
    0x05, 0x0D, 0x09, 0x04, 0xA1, 0x01, 0x85, 0x01, 0x09, 0x22, 0xA1, 0x02, 0x09, 0x42, 0x15, 0x00,
    0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02, 0x95, 0x07, 0x81, 0x03, 0x26, 0xFF, 0x00, 0x75,
    0x08, 0x95, 0x01, 0x09, 0x51, 0x81, 0x02, 0x09, 0x30, 0x81, 0x02, 0x75, 0x10, 0x95, 0x01, 0x05,
    0x01, 0x55, 0x0F, 0x65, 0x11, 0x26, 0x00, 0x04, 0x35, 0x00, 0x46, 0xFF, 0xFF, 0x09, 0x30, 0x81,
    0x02, 0x46, 0xFF, 0xFF, 0x26, 0x58, 0x02, 0x09, 0x31, 0x81, 0x02, 0xC0, 0x05, 0x0D, 0x55, 0x0C,
    0x66, 0x01, 0x10, 0x47, 0xFF, 0xFF, 0x00, 0x00, 0x27, 0xFF, 0xFF, 0x00, 0x00, 0x75, 0x10, 0x95,
    0x01, 0x09, 0x56, 0x81, 0x02, 0x05, 0x0D, 0x09, 0x54, 0x25, 0x7F, 0x95, 0x01, 0x75, 0x08, 0x81,
    0x02, 0x85, 0x02, 0x09, 0x55, 0x95, 0x01, 0x25, 0x02, 0xB1, 0x02, 0xC0,
};
static_assert(sizeof(kReportDescriptor) == 124);

uint16_t le16(const uint8_t* data) noexcept {
    return uint16_t(unsigned(data[0]) | (unsigned(data[1]) << 8));
}
}  // namespace

bool Mpi7002::MatchesReportDescriptor(const uint8_t* data, size_t size) noexcept {
    if (data == nullptr || size != sizeof(kReportDescriptor)) return false;
    for (size_t i = 0; i < size; ++i) {
        if (data[i] != kReportDescriptor[i]) return false;
    }
    return true;
}

bool Mpi7002::TouchReport::Parse(const uint8_t* data, size_t size) noexcept {
    if (data == nullptr || size != kSize || data[0] != kReportId) return false;
    for (size_t i = 0; i < kSize; ++i)
        raw_[i] = data[i];
    return true;
}

uint16_t Mpi7002::TouchReport::x() const noexcept {
    return le16(raw_ + 4);
}
uint16_t Mpi7002::TouchReport::y() const noexcept {
    return le16(raw_ + 6);
}
uint16_t Mpi7002::TouchReport::scan_time_ticks() const noexcept {
    return le16(raw_ + 8);
}

bool Mpi7002::TouchReport::SameTouchState(const TouchReport& other) const noexcept {
    return tip() == other.tip() && contact_id() == other.contact_id() &&
           pressure() == other.pressure() && x() == other.x() && y() == other.y() &&
           contact_count() == other.contact_count();
}

void Mpi7002::TouchReport::Log(bool include_raw) const noexcept {
    char hex[3 * kSize]{};
    if (include_raw) {
        constexpr char digits[] = "0123456789ABCDEF";
        for (size_t i = 0; i < kSize; ++i) {
            hex[i * 3] = digits[raw_[i] >> 4];
            hex[i * 3 + 1] = digits[raw_[i] & 0x0Fu];
            hex[i * 3 + 2] = i + 1 < kSize ? ' ' : '\0';
        }
    }
    LOG_I("touch",
          "rid=%u tip=%u id=%u x=%u y=%u pressure=%u scan_ticks=%u contacts=%u%s%s",
          unsigned(kReportId),
          unsigned(tip()),
          unsigned(contact_id()),
          unsigned(x()),
          unsigned(y()),
          unsigned(pressure()),
          unsigned(scan_time_ticks()),
          unsigned(contact_count()),
          include_raw ? " raw=" : "",
          hex);
}

Mpi7002::ConfigurationStatus Mpi7002::scan_configuration(
    const uint8_t* data,
    size_t size,
    EndpointVisitor& visit,
    DefaultHidInterface* default_hid) noexcept {
    if (default_hid) *default_hid = {};
    if (size < configuration_header_size || data[0] != configuration_header_size ||
        data[1] != configuration_type || le16(data + 2) != size || data[5] == 0)
        return ConfigurationStatus::Malformed;

    bool found = false;
    bool hid_interface = false;
    HidInterruptIn endpoint{};
    DefaultHidInterface candidate{};
    for (size_t offset = configuration_header_size; offset < size;) {
        const auto* descriptor = data + offset;
        const size_t remaining = size - offset;
        const size_t length = descriptor[0];
        if (length < 2 || length > remaining) return ConfigurationStatus::Malformed;
        offset += length;

        switch (descriptor[1]) {
            case interface_type:
                if (length < 9) return ConfigurationStatus::Malformed;
                hid_interface = descriptor[5] == hid_class;
                endpoint = {};
                endpoint.interface_number = descriptor[2];
                endpoint.alternate_setting = descriptor[3];
                endpoint.subclass = descriptor[6];
                endpoint.protocol = descriptor[7];
                break;

            case hid_type: {
                if (!hid_interface) break;
                if (length < hid_header_size ||
                    descriptor[5] > (length - hid_header_size) / hid_entry_size)
                    return ConfigurationStatus::Malformed;
                // Each HID entry has its own descriptor type and 16-bit length.
                for (unsigned i = 0; i < descriptor[5]; ++i) {
                    const auto* entry = descriptor + hid_header_size + i * hid_entry_size;
                    if (entry[0] == report_type) {
                        endpoint.report_descriptor_length = le16(entry + 1);
                        break;
                    }
                }
                break;
            }

            case endpoint_type:
                if (length < 7) return ConfigurationStatus::Malformed;
                // The HID descriptor precedes the endpoints of its interface.
                if (hid_interface && endpoint.report_descriptor_length && (descriptor[2] & 0x80) &&
                    (descriptor[3] & 0x03) == 0x03) {
                    endpoint.endpoint_address = descriptor[2];
                    endpoint.max_packet_size = le16(descriptor + 4);
                    endpoint.interval = descriptor[6];
                    if ((endpoint.endpoint_address & 0x70) ||
                        (endpoint.endpoint_address & 0x0f) == 0 ||
                        (endpoint.max_packet_size & 0x07ff) == 0 || endpoint.interval == 0)
                        return ConfigurationStatus::Malformed;
                    visit(endpoint);
                    found = true;
                    if (endpoint.alternate_setting == 0) {
                        if (candidate.endpoint.endpoint_address == 0) {
                            candidate.endpoint = endpoint;
                        } else {
                            candidate.ambiguous = true;
                        }
                    }
                }
                break;

            default:
                break;
        }
    }
    if (default_hid) *default_hid = candidate;
    return found ? ConfigurationStatus::Found : ConfigurationStatus::NoHidInterruptIn;
}
}  // namespace DRIVERS::TOUCH_SENSORS
