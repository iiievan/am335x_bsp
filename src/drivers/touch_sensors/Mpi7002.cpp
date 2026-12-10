#include "Mpi7002.hpp"

namespace DRIVERS::TOUCH_SENSORS
{
    namespace
    {
        constexpr uint8_t configuration_type = 0x02;
        constexpr uint8_t interface_type = 0x04;
        constexpr uint8_t endpoint_type = 0x05;
        constexpr uint8_t hid_type = 0x21;
        constexpr uint8_t report_type = 0x22;
        constexpr uint8_t hid_class = 0x03;
        constexpr uint8_t configuration_header_size = 9;
        constexpr uint8_t hid_header_size = 6;
        constexpr uint8_t hid_entry_size = 3;

        uint16_t le16(const uint8_t* data) noexcept
        {
            return uint16_t(unsigned(data[0]) | (unsigned(data[1]) << 8));
        }
    }

    Mpi7002::ConfigurationStatus Mpi7002::scan_configuration(const uint8_t* data, size_t size,
                                                            EndpointVisitor& visit) noexcept
    {
        if (size < configuration_header_size || data[0] != configuration_header_size ||
            data[1] != configuration_type || le16(data + 2) != size || data[5] == 0)
            return ConfigurationStatus::Malformed;

        bool found = false;
        bool hid_interface = false;
        HidInterruptIn endpoint{};
        for (size_t offset = configuration_header_size; offset < size;)
        {
            const auto* descriptor = data + offset;
            const size_t remaining = size - offset;
            const size_t length = descriptor[0];
            if (length < 2 || length > remaining)
                return ConfigurationStatus::Malformed;
            offset += length;

            switch (descriptor[1])
            {
            case interface_type:
                if (length < 9)
                    return ConfigurationStatus::Malformed;
                hid_interface = descriptor[5] == hid_class;
                endpoint = {};
                endpoint.interface_number = descriptor[2];
                endpoint.alternate_setting = descriptor[3];
                endpoint.subclass = descriptor[6];
                endpoint.protocol = descriptor[7];
                break;

            case hid_type:
            {
                if (!hid_interface)
                    break;
                if (length < hid_header_size ||
                    descriptor[5] > (length - hid_header_size) / hid_entry_size)
                    return ConfigurationStatus::Malformed;
                // Each HID entry has its own descriptor type and 16-bit length.
                for (unsigned i = 0; i < descriptor[5]; ++i)
                {
                    const auto* entry = descriptor + hid_header_size + i * hid_entry_size;
                    if (entry[0] == report_type)
                    {
                        endpoint.report_descriptor_length = le16(entry + 1);
                        break;
                    }
                }
                break;
            }

            case endpoint_type:
                if (length < 7)
                    return ConfigurationStatus::Malformed;
                // The HID descriptor precedes the endpoints of its interface.
                if (hid_interface && endpoint.report_descriptor_length &&
                    (descriptor[2] & 0x80) && (descriptor[3] & 0x03) == 0x03)
                {
                    endpoint.endpoint_address = descriptor[2];
                    endpoint.max_packet_size = le16(descriptor + 4);
                    endpoint.interval = descriptor[6];
                    if ((endpoint.endpoint_address & 0x70) ||
                        (endpoint.endpoint_address & 0x0f) == 0 ||
                        (endpoint.max_packet_size & 0x07ff) == 0 || endpoint.interval == 0)
                        return ConfigurationStatus::Malformed;
                    visit(endpoint);
                    found = true;
                }
                break;

            default:
                break;
            }
        }
        return found ? ConfigurationStatus::Found : ConfigurationStatus::NoHidInterruptIn;
    }
}
