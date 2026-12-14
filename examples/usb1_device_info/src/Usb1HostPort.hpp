#ifndef USB1_DEVICE_INFO_USB1_HOST_PORT_HPP_
#define USB1_DEVICE_INFO_USB1_HOST_PORT_HPP_

#include <cstddef>
#include <cstdint>

#include "UsbSpec.hpp"
#include "regs/REGS.hpp"

namespace usb1_example {

class Usb1HostPort {
   public:
    Usb1HostPort() noexcept = default;
    Usb1HostPort(const Usb1HostPort&) = delete;
    Usb1HostPort& operator=(const Usb1HostPort&) = delete;

    [[nodiscard]] bool Start() noexcept;
    void Stop() noexcept;
    // Check before Stop(). Power faults are handled by Connect's bounded recovery.
    [[nodiscard]] bool CanRetrySession() const noexcept;
    enum class AttachWait { kFifteenSeconds, kUntilAttached };
    enum class DisconnectReason {
        kDisconnected,
        kVbusFault,
        kBabble,
    };

    [[nodiscard]] static const char* DisconnectReasonName(DisconnectReason reason) noexcept;

    using IdleCallback = void (*)() noexcept;
    [[nodiscard]] bool Connect(AttachWait wait = AttachWait::kFifteenSeconds,
                               IdleCallback on_idle = nullptr) noexcept;
    // Blocks until the attached device disconnects or a bus fault occurs.
    [[nodiscard]] DisconnectReason WaitForDisconnect() noexcept;
    // Clears endpoint and address state after disconnect while keeping VBUS active.
    void ResetDeviceState() noexcept;

    [[nodiscard]] Speed speed() const noexcept { return speed_; }
    [[nodiscard]] bool IsValidEp0MaxPacket(uint8_t size) const noexcept {
        return IsValidEp0MaxPacketSize(speed_, size);
    }

    [[nodiscard]] bool ControlIn(const SetupPacket& setup,
                                 uint8_t* buffer,
                                 size_t length,
                                 uint8_t max_packet,
                                 size_t* bytes_received) noexcept;
    [[nodiscard]] bool ControlNoData(const SetupPacket& setup) noexcept;
    [[nodiscard]] bool SetDeviceAddress(uint8_t address) noexcept;

    enum class InterruptInResult { kPending, kPacket, kFailed };
    [[nodiscard]] bool ConfigureInterruptIn(uint8_t device_address,
                                            uint8_t endpoint_address,
                                            uint16_t max_packet,
                                            uint8_t interval) noexcept;
    [[nodiscard]] InterruptInResult PollInterruptIn(uint8_t* buffer,
                                                    size_t capacity,
                                                    size_t& received) noexcept;

   private:
    enum class Ep0Phase {
        kSetup,
        kDataIn,
        kStatusIn,
        kStatusOut,
    };

    enum class ConnectOutcome {
        kReady,
        kDisconnected,
        kVbusFault,
        kHostModeTimeout,
        kFailed,
    };

    struct StartupTrace;

    [[nodiscard]] static const char* PhaseName(Ep0Phase phase) noexcept;
    [[nodiscard]] static const char* PortErrorReason(uint32_t events) noexcept;

    [[nodiscard]] bool EnableClocksAndPhy() noexcept;
    [[nodiscard]] bool ResetAndStartSession() noexcept;
    [[nodiscard]] bool RestartSession(const char* reason,
                                      unsigned attempt,
                                      unsigned limit) noexcept;

    [[nodiscard]] ConnectOutcome WaitForConnection(ConnectOutcome restart_cause,
                                                   AttachWait wait,
                                                   StartupTrace& trace,
                                                   IdleCallback on_idle) noexcept;
    [[nodiscard]] ConnectOutcome WaitForAttach(ConnectOutcome restart_cause,
                                               uint32_t vbus_valid_at_ms,
                                               AttachWait wait,
                                               IdleCallback on_idle) noexcept;
    [[nodiscard]] ConnectOutcome ResetBus(StartupTrace& trace) noexcept;

    [[nodiscard]] bool IsBusStable(uint32_t duration_ms) const noexcept;
    [[nodiscard]] bool IsVbusValid(const REGS::USB::MUSB_DEVCTL_reg_t& devctl) const noexcept;
    [[nodiscard]] bool IsVbusOff() const noexcept;
    [[nodiscard]] ConnectOutcome ClassifyStartupEvents(uint32_t events) noexcept;

    [[nodiscard]] bool SendSetup(const SetupPacket& setup) noexcept;
    [[nodiscard]] bool WaitEp0Phase(Ep0Phase phase, uint16_t command) noexcept;

    bool LogPortFailure(const char* reason) const noexcept;
    bool LogEp0Failure(Ep0Phase phase, const char* reason) const noexcept;

    REGS::USB::AM335x_USB_WRAP_Type& wrapper_ = *REGS::USB::AM335x_USB1_CTRL;
    REGS::USB::AM335x_MUSB_HOST_Type& core_ = *REGS::USB::AM335x_USB1_CORE;
    Speed speed_ = Speed::kUnknown;
    uint16_t interrupt_in_max_packet_ = 0;
};

// RAII session guard: powers down VBUS on scope exit unless explicitly released.
class ScopedHostSession {
   public:
    explicit ScopedHostSession(Usb1HostPort& port) noexcept : port_(&port) {}
    ~ScopedHostSession() noexcept {
        if (port_ != nullptr) {
            port_->Stop();
        }
    }

    ScopedHostSession(const ScopedHostSession&) = delete;
    ScopedHostSession& operator=(const ScopedHostSession&) = delete;

    void Release() noexcept { port_ = nullptr; }

   private:
    Usb1HostPort* port_;
};

}  // namespace usb1_example

#endif  // USB1_DEVICE_INFO_USB1_HOST_PORT_HPP_
