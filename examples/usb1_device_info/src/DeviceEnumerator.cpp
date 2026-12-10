#include "DeviceEnumerator.hpp"

#include <array>
#include <cstddef>

#include "drivers/touch_sensors/Mpi7002.hpp"
#include "log/log.h"

namespace usb1_example {
namespace {

using DRIVERS::TOUCH_SENSORS::Mpi7002;

constexpr char kTag[] = "usb1";
constexpr uint8_t kDefaultConfigurationIndex = 0;

template <size_t N>
void FormatHexDump(const std::array<uint8_t, N>& bytes, char (&out)[3 * N]) noexcept {
    constexpr char kHex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < N; ++i) {
        const uint8_t value = bytes[i];
        out[i * 3] = kHex[value >> 4];
        out[i * 3 + 1] = kHex[value & 0x0Fu];
        if (i + 1 < N) {
            out[i * 3 + 2] = ' ';
        }
    }
    out[3 * N - 1] = '\0';
}

void LogHidInterruptIn(const Mpi7002::HidInterruptIn& endpoint) noexcept {
    LOG_I(kTag,
          "MPI7002 HID bInterfaceNumber=%u bAlternateSetting=%u subclass=%02X protocol=%02X "
          "reportDescriptorLength=%u",
          unsigned(endpoint.interface_number),
          unsigned(endpoint.alternate_setting),
          unsigned(endpoint.subclass),
          unsigned(endpoint.protocol),
          unsigned(endpoint.report_descriptor_length));
    LOG_I(kTag,
          "MPI7002 Interrupt IN bEndpointAddress=0x%02X wMaxPacketSize=0x%04X bInterval=%u",
          unsigned(endpoint.endpoint_address),
          unsigned(endpoint.max_packet_size),
          unsigned(endpoint.interval));
}

}  // namespace

bool DeviceEnumerator::ReadDescriptor(DescriptorType type,
                                      uint8_t index,
                                      uint8_t* data,
                                      uint16_t length,
                                      uint8_t max_packet) noexcept {
    size_t received = 0;
    if (!port_.ControlIn(SetupPacket::GetDescriptor(type, index, length),
                         data,
                         length,
                         max_packet,
                         &received)) {
        return false;
    }
    if (received != length) {
        LOG_E(kTag,
              "GET_DESCRIPTOR(type=%02X index=%u): expected %u bytes, got %u",
              unsigned(type),
              unsigned(index),
              unsigned(length),
              unsigned(received));
        return false;
    }
    return true;
}

bool DeviceEnumerator::EnumerateDevice(uint8_t assigned_address, DeviceDescriptor* out) noexcept {
    std::array<uint8_t, DeviceDescriptor::kPrefixSize> prefix{};
    LOG_I(kTag, "GET_DESCRIPTOR(Device, 8) at address 0");
    if (!ReadDescriptor(DescriptorType::kDevice,
                        0,
                        prefix.data(),
                        static_cast<uint16_t>(prefix.size()),
                        static_cast<uint8_t>(prefix.size()))) {
        return false;
    }

    DeviceDescriptor probe_desc{};
    for (size_t i = 0; i < prefix.size(); ++i) {
        probe_desc.raw[i] = prefix[i];
    }
    if (!probe_desc.HasValidPrefix(port_.speed())) {
        LOG_E(kTag,
              "Invalid device descriptor prefix (length=%u type=%u bMaxPacketSize0=%u)",
              unsigned(probe_desc.length()),
              unsigned(probe_desc.descriptor_type()),
              unsigned(probe_desc.max_packet_size0()));
        return false;
    }

    const uint8_t max_packet = probe_desc.max_packet_size0();
    LOG_I(kTag,
          "EP0 bMaxPacketSize0=%u; SET_ADDRESS(%u)",
          unsigned(max_packet),
          unsigned(assigned_address));
    if (!port_.SetDeviceAddress(assigned_address)) {
        return false;
    }

    DeviceDescriptor descriptor{};
    LOG_I(kTag, "GET_DESCRIPTOR(Device, 18) at address %u", unsigned(assigned_address));
    if (!ReadDescriptor(DescriptorType::kDevice,
                        0,
                        descriptor.raw.data(),
                        static_cast<uint16_t>(descriptor.raw.size()),
                        max_packet)) {
        return false;
    }

    const size_t mismatch = descriptor.FindPrefixMismatch(prefix);
    if (mismatch < prefix.size()) {
        LOG_E(kTag, "Device descriptor changed after SET_ADDRESS at byte %u", unsigned(mismatch));
        return false;
    }

    LOG_I(kTag,
          "Device descriptor: VID:PID=%04X:%04X bcdUSB=%04X bNumConfigurations=%u",
          unsigned(descriptor.vendor_id()),
          unsigned(descriptor.product_id()),
          unsigned(descriptor.bcd_usb()),
          unsigned(descriptor.num_configurations()));

    char dump[3 * DeviceDescriptor::kSize]{};
    FormatHexDump(descriptor.raw, dump);
    LOG_I(kTag, "Device descriptor raw: %s", dump);

    if (out != nullptr) {
        *out = descriptor;
    }
    return true;
}

bool DeviceEnumerator::ReadTouchConfiguration(uint8_t max_packet) noexcept {
    ConfigurationHeader header{};
    LOG_I(kTag,
          "GET_DESCRIPTOR(Configuration) index=%u length=%u",
          unsigned(kDefaultConfigurationIndex),
          unsigned(header.raw.size()));
    if (!ReadDescriptor(DescriptorType::kConfiguration,
                        kDefaultConfigurationIndex,
                        header.raw.data(),
                        static_cast<uint16_t>(header.raw.size()),
                        max_packet)) {
        return false;
    }

    if (!header.IsValid()) {
        LOG_E(kTag,
              "Invalid Configuration header (bLength=%u type=%02X wTotalLength=%u cap=%u)",
              unsigned(header.length()),
              unsigned(header.descriptor_type()),
              unsigned(header.total_length()),
              unsigned(ConfigurationHeader::kMaxTotalLength));
        return false;
    }

    const uint16_t total = header.total_length();
    std::array<uint8_t, ConfigurationHeader::kMaxTotalLength> configuration{};
    LOG_I(kTag,
          "GET_DESCRIPTOR(Configuration) index=%u length=%u",
          unsigned(kDefaultConfigurationIndex),
          unsigned(total));
    if (!ReadDescriptor(DescriptorType::kConfiguration,
                        kDefaultConfigurationIndex,
                        configuration.data(),
                        total,
                        max_packet)) {
        return false;
    }

    for (size_t i = 0; i < header.raw.size(); ++i) {
        if (configuration[i] != header.raw[i]) {
            LOG_E(kTag, "Configuration header changed between reads at byte %u", unsigned(i));
            return false;
        }
    }

    LOG_I(kTag,
          "Configuration Descriptor: wTotalLength=%u bNumInterfaces=%u bConfigurationValue=%u",
          unsigned(total),
          unsigned(header.num_interfaces()),
          unsigned(header.configuration_value()));

    switch (Mpi7002::scan_configuration(configuration.data(), total, LogHidInterruptIn)) {
        case Mpi7002::ConfigurationStatus::Found:
            LOG_I(kTag, "MPI7002 Configuration Descriptor OK");
            return true;
        case Mpi7002::ConfigurationStatus::NoHidInterruptIn:
            LOG_E(kTag, "MPI7002 configuration has no HID Interrupt IN with a Report Descriptor");
            return false;
        case Mpi7002::ConfigurationStatus::Malformed:
            LOG_E(kTag, "MPI7002 Configuration Descriptor is malformed");
            return false;
    }
    return false;
}

bool DeviceEnumerator::ProbeMpi7002Touch(uint8_t max_packet) noexcept {
    return ReadTouchConfiguration(max_packet);
}

}  // namespace usb1_example
