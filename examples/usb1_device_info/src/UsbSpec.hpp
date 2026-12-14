#ifndef USB1_DEVICE_INFO_USB_SPEC_HPP_
#define USB1_DEVICE_INFO_USB_SPEC_HPP_

#include <array>
#include <cstddef>
#include <cstdint>

namespace usb1_example {

enum class Speed : uint8_t {
    kUnknown = 0,
    kHigh = 1,
    kFull = 2,
    kLow = 3,
};

[[nodiscard]] constexpr const char* SpeedName(Speed speed) noexcept {
    switch (speed) {
        case Speed::kHigh:
            return "high-speed";
        case Speed::kFull:
            return "full-speed";
        case Speed::kLow:
            return "low-speed";
        default:
            return "unknown speed";
    }
}

[[nodiscard]] constexpr bool IsValidEp0MaxPacketSize(Speed speed, uint8_t size) noexcept {
    switch (speed) {
        case Speed::kHigh:
            return size == 64;
        case Speed::kLow:
            return size == 8;
        case Speed::kFull:
            return size == 8 || size == 16 || size == 32 || size == 64;
        default:
            return false;
    }
}

[[nodiscard]] constexpr uint16_t ReadLe16(const uint8_t* data) noexcept {
    return static_cast<uint16_t>(uint16_t{data[0]} | (uint16_t{data[1]} << 8));
}

enum class DescriptorType : uint8_t {
    kDevice = 0x01,
    kConfiguration = 0x02,
    kString = 0x03,
    kInterface = 0x04,
    kEndpoint = 0x05,
    kHidReport = 0x22,
};

struct SetupPacket {
    uint8_t request_type;
    uint8_t request;
    uint16_t value;
    uint16_t index;
    uint16_t length;

    static constexpr uint8_t kDirDeviceToHost = 0x80;
    static constexpr uint8_t kDirHostToDevice = 0x00;
    static constexpr uint8_t kTypeClass = 0x20;
    static constexpr uint8_t kRecipientInterface = 0x01;
    static constexpr uint8_t kReqSetAddress = 0x05;
    static constexpr uint8_t kReqGetDescriptor = 0x06;
    static constexpr uint8_t kReqSetConfiguration = 0x09;
    static constexpr uint8_t kReqHidSetIdle = 0x0A;
    static constexpr uint8_t kReqHidSetProtocol = 0x0B;

    [[nodiscard]] static constexpr SetupPacket GetDescriptor(DescriptorType type,
                                                             uint8_t index,
                                                             uint16_t length) noexcept {
        return SetupPacket{
            kDirDeviceToHost,
            kReqGetDescriptor,
            static_cast<uint16_t>((static_cast<uint16_t>(type) << 8) | index),
            0,
            length,
        };
    }

    [[nodiscard]] static constexpr SetupPacket SetAddress(uint8_t address) noexcept {
        return SetupPacket{kDirHostToDevice, kReqSetAddress, address, 0, 0};
    }

    [[nodiscard]] static constexpr SetupPacket SetConfiguration(uint8_t value) noexcept {
        return SetupPacket{kDirHostToDevice, kReqSetConfiguration, value, 0, 0};
    }

    [[nodiscard]] static constexpr SetupPacket GetHidReportDescriptor(uint8_t interface_number,
                                                                      uint16_t length) noexcept {
        auto setup = GetDescriptor(DescriptorType::kHidReport, 0, length);
        setup.request_type |= kRecipientInterface;
        setup.index = interface_number;
        return setup;
    }

    [[nodiscard]] static constexpr SetupPacket SetHidIdle(uint8_t interface_number,
                                                          uint8_t duration = 0,
                                                          uint8_t report_id = 0) noexcept {
        return SetupPacket{
            static_cast<uint8_t>(kDirHostToDevice | kTypeClass | kRecipientInterface),
            kReqHidSetIdle,
            static_cast<uint16_t>((static_cast<uint16_t>(duration) << 8) | report_id),
            interface_number,
            0,
        };
    }

    [[nodiscard]] static constexpr SetupPacket SetHidProtocol(uint8_t interface_number,
                                                              uint8_t protocol) noexcept {
        return SetupPacket{
            static_cast<uint8_t>(kDirHostToDevice | kTypeClass | kRecipientInterface),
            kReqHidSetProtocol,
            protocol,
            interface_number,
            0,
        };
    }

    [[nodiscard]] constexpr std::array<uint8_t, 8> ToBytes() const noexcept {
        return {{
            request_type,
            request,
            static_cast<uint8_t>(value & 0xFFu),
            static_cast<uint8_t>(value >> 8),
            static_cast<uint8_t>(index & 0xFFu),
            static_cast<uint8_t>(index >> 8),
            static_cast<uint8_t>(length & 0xFFu),
            static_cast<uint8_t>(length >> 8),
        }};
    }
};

struct DeviceDescriptor {
    static constexpr size_t kSize = 18;
    static constexpr size_t kPrefixSize = 8;

    std::array<uint8_t, kSize> raw{};

    [[nodiscard]] uint8_t length() const noexcept { return raw[0]; }
    [[nodiscard]] uint8_t descriptor_type() const noexcept { return raw[1]; }
    [[nodiscard]] uint16_t bcd_usb() const noexcept { return ReadLe16(&raw[2]); }
    [[nodiscard]] uint8_t max_packet_size0() const noexcept { return raw[7]; }
    [[nodiscard]] uint16_t vendor_id() const noexcept { return ReadLe16(&raw[8]); }
    [[nodiscard]] uint16_t product_id() const noexcept { return ReadLe16(&raw[10]); }
    [[nodiscard]] uint8_t num_configurations() const noexcept { return raw[17]; }

    [[nodiscard]] bool HasValidPrefix(Speed speed) const noexcept {
        return length() == kSize &&
               descriptor_type() == static_cast<uint8_t>(DescriptorType::kDevice) &&
               IsValidEp0MaxPacketSize(speed, max_packet_size0());
    }

    [[nodiscard]] size_t FindPrefixMismatch(
        const std::array<uint8_t, kPrefixSize>& prefix) const noexcept {
        for (size_t i = 0; i < prefix.size(); ++i) {
            if (raw[i] != prefix[i]) {
                return i;
            }
        }
        return prefix.size();
    }
};

struct ConfigurationHeader {
    static constexpr size_t kSize = 9;
    static constexpr size_t kMaxTotalLength = 1024;

    std::array<uint8_t, kSize> raw{};

    [[nodiscard]] uint8_t length() const noexcept { return raw[0]; }
    [[nodiscard]] uint8_t descriptor_type() const noexcept { return raw[1]; }
    [[nodiscard]] uint16_t total_length() const noexcept { return ReadLe16(&raw[2]); }
    [[nodiscard]] uint8_t num_interfaces() const noexcept { return raw[4]; }
    [[nodiscard]] uint8_t configuration_value() const noexcept { return raw[5]; }

    [[nodiscard]] bool IsValid() const noexcept {
        return length() == kSize &&
               descriptor_type() == static_cast<uint8_t>(DescriptorType::kConfiguration) &&
               total_length() >= kSize && total_length() <= kMaxTotalLength;
    }
};

}  // namespace usb1_example

#endif  // USB1_DEVICE_INFO_USB_SPEC_HPP_
