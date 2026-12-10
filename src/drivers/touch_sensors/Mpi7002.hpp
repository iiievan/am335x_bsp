#ifndef AM335X_DRIVERS_TOUCH_SENSORS_MPI7002_HPP
#define AM335X_DRIVERS_TOUCH_SENSORS_MPI7002_HPP

#include <stddef.h>
#include <stdint.h>

namespace DRIVERS::TOUCH_SENSORS
{
    class Mpi7002
    {
    public:
        static constexpr uint16_t vendor_id = 0x0483;
        static constexpr uint16_t product_id = 0x5750;

        struct HidInterruptIn
        {
            uint8_t interface_number{};
            uint8_t alternate_setting{};
            uint8_t subclass{};
            uint8_t protocol{};
            uint16_t report_descriptor_length{};
            uint8_t endpoint_address{};
            uint16_t max_packet_size{};
            uint8_t interval{};
        };

        enum class ConfigurationStatus { Found, NoHidInterruptIn, Malformed };
        using EndpointVisitor = void(const HidInterruptIn&) noexcept;

        // Reports each advertised candidate, including alternate settings. The Report
        // Descriptor is needed to identify the digitizer if there are multiple candidates.
        static ConfigurationStatus scan_configuration(const uint8_t* data, size_t size,
                                                       EndpointVisitor& visit) noexcept;
    };
}

#endif
