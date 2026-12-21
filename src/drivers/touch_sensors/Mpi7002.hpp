#ifndef AM335X_DRIVERS_TOUCH_SENSORS_MPI7002_HPP
#define AM335X_DRIVERS_TOUCH_SENSORS_MPI7002_HPP

#include <stddef.h>
#include <stdint.h>

namespace DRIVERS::TOUCH_SENSORS {
class Mpi7002 {
   public:
    static constexpr uint16_t vendor_id = 0x0483;
    static constexpr uint16_t product_id = 0x5750;

    struct HidInterruptIn {
        uint8_t interface_number{};
        uint8_t alternate_setting{};
        uint8_t subclass{};
        uint8_t protocol{};
        uint16_t report_descriptor_length{};
        uint8_t endpoint_address{};
        uint16_t max_packet_size{};
        uint8_t interval{};
    };

    struct DefaultHidInterface {
        HidInterruptIn endpoint{};  // Zero address when no candidate uses alternate setting 0.
        bool ambiguous{};
    };

    class TouchReport {
       public:
        static constexpr uint8_t kReportId = 1;
        static constexpr size_t kSize = 11;  // Includes the Report ID prefix.

        [[nodiscard]] bool Parse(const uint8_t* data, size_t size) noexcept;
        [[nodiscard]] bool tip() const noexcept { return (raw_[1] & 1u) != 0; }
        [[nodiscard]] uint8_t contact_id() const noexcept { return raw_[2]; }
        [[nodiscard]] uint8_t pressure() const noexcept { return raw_[3]; }
        [[nodiscard]] uint16_t x() const noexcept;
        [[nodiscard]] uint16_t y() const noexcept;
        [[nodiscard]] uint16_t scan_time_ticks() const noexcept;  // 100 us per tick.
        [[nodiscard]] uint8_t contact_count() const noexcept { return raw_[10]; }
        // The scan timestamp is metadata and does not change the touch state.
        [[nodiscard]] bool SameTouchState(const TouchReport& other) const noexcept;

        // Uses the active BSP log sinks. Call after a successful Parse().
        void Log(bool include_raw) const noexcept;

       private:
        uint8_t raw_[kSize]{};
    };

    [[nodiscard]] static bool MatchesReportDescriptor(const uint8_t* data, size_t size) noexcept;

    enum class ConfigurationStatus { Found, NoHidInterruptIn, Malformed };
    using EndpointVisitor = void(const HidInterruptIn&) noexcept;

    // Reports each advertised candidate, including alternate settings. The Report
    // Descriptor is needed to identify the digitizer if there are multiple candidates.
    static ConfigurationStatus scan_configuration(
        const uint8_t* data,
        size_t size,
        EndpointVisitor& visit,
        DefaultHidInterface* default_hid = nullptr) noexcept;
};
}  // namespace DRIVERS::TOUCH_SENSORS

#endif
