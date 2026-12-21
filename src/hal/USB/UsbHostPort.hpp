#ifndef AM335X_HAL_USB_HOST_PORT_HPP_
#define AM335X_HAL_USB_HOST_PORT_HPP_

#include <cstddef>
#include <cstdint>

#include "hal/USB/Endpoint.hpp"
#include "hal/USB/FifoAllocator.hpp"
#include "hal/USB/UsbIrq.hpp"
#include "hal/USB/UsbSubsystem.hpp"
#include "hal/USB/UsbTypes.hpp"

namespace HAL::USB {

class UsbHostPort {
   public:
    using IdleCallback = void (*)() noexcept;

    explicit UsbHostPort(PortId port = PortId::kUsb1,
                         bool allow_high_speed = false,
                         bool use_irq = true) noexcept;
    ~UsbHostPort() noexcept;

    UsbHostPort(const UsbHostPort&) = delete;
    UsbHostPort& operator=(const UsbHostPort&) = delete;

    [[nodiscard]] bool Start() noexcept;
    void Stop() noexcept;

    // Check before Stop(). Power faults are handled by Connect's bounded recovery.
    [[nodiscard]] bool CanRetrySession() const noexcept;

    [[nodiscard]] static const char* DisconnectReasonName(DisconnectReason reason) noexcept;

    [[nodiscard]] bool Connect(AttachWait wait = AttachWait::kFifteenSeconds,
                               IdleCallback on_idle = nullptr) noexcept;

    // Blocks until the attached device disconnects or a bus fault occurs.
    [[nodiscard]] DisconnectReason WaitForDisconnect() noexcept;

    // Clears endpoint and address state after disconnect while keeping VBUS active.
    void ResetDeviceState() noexcept;

    [[nodiscard]] PortId port() const noexcept { return port_; }
    [[nodiscard]] Speed speed() const noexcept { return speed_; }
    [[nodiscard]] bool irq_enabled() const noexcept { return use_irq_; }
    [[nodiscard]] uint32_t irq_count() const noexcept { return UsbIrq::IrqCount(port_); }
    [[nodiscard]] FifoAllocator& fifo_allocator() noexcept { return fifo_allocator_; }
    [[nodiscard]] const FifoAllocator& fifo_allocator() const noexcept { return fifo_allocator_; }
    [[nodiscard]] Endpoint& ep0() noexcept { return ep0_; }
    [[nodiscard]] Endpoint& interrupt_in_ep() noexcept { return ep_in_; }

    [[nodiscard]] bool IsValidEp0MaxPacket(uint8_t size) const noexcept {
        return IsValidEp0MaxPacketSize(speed_, size);
    }

    [[nodiscard]] bool ControlIn(const SetupPacket& setup,
                                 uint8_t* buffer,
                                 size_t length,
                                 uint8_t max_packet,
                                 size_t* bytes_received) noexcept;
    [[nodiscard]] bool ControlOut(const SetupPacket& setup,
                                  const uint8_t* data,
                                  size_t length,
                                  uint8_t max_packet) noexcept;
    [[nodiscard]] bool ControlNoData(const SetupPacket& setup) noexcept;
    [[nodiscard]] bool SetDeviceAddress(uint8_t address) noexcept;

    [[nodiscard]] bool ConfigureInterruptIn(uint8_t device_address,
                                            uint8_t endpoint_address,
                                            uint16_t max_packet,
                                            uint8_t interval) noexcept;
    [[nodiscard]] InterruptInResult PollInterruptIn(uint8_t* buffer,
                                                    size_t capacity,
                                                    size_t& received) noexcept;

   private:
    enum class Ep0Phase : uint8_t {
        kSetup,
        kDataIn,
        kDataOut,
        kStatusIn,
        kStatusOut,
    };

    enum class ConnectOutcome : uint8_t {
        kReady,
        kDisconnected,
        kVbusFault,
        kHostModeTimeout,
        kFailed,
    };

    struct StartupTrace;

    static void OnPortIrq(PortId port, const IrqEvents& events, void* context) noexcept;

    [[nodiscard]] static const char* PhaseName(Ep0Phase phase) noexcept;
    [[nodiscard]] static const char* PortErrorReason(uint32_t events) noexcept;

    [[nodiscard]] uint32_t PeekIrq0(uint32_t mask) const noexcept;
    [[nodiscard]] uint32_t TakeIrq0(uint32_t mask) noexcept;
    void ClearIrq0(uint32_t mask) noexcept;

    [[nodiscard]] uint32_t PeekIrq1(uint32_t mask) const noexcept;
    [[nodiscard]] uint32_t TakeIrq1(uint32_t mask) noexcept;
    void ClearIrq1(uint32_t mask) noexcept;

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

    PortId port_;
    bool allow_high_speed_;
    bool use_irq_;
    bool started_ = false;
    REGS::USB::AM335x_USB_WRAP_Type& wrapper_;
    REGS::USB::AM335x_MUSB_HOST_Type& core_;

    FifoAllocator fifo_allocator_{};
    Endpoint ep0_{};
    Endpoint ep_in_{};

    Speed speed_ = Speed::kUnknown;
    volatile uint32_t irq0_latched_ = 0;
    volatile uint32_t irq1_latched_ = 0;
};

// RAII session guard: powers down VBUS and disables port IRQ on scope exit unless released.
class ScopedHostSession final {
   public:
    explicit ScopedHostSession(UsbHostPort& port) noexcept : port_(&port) {}
    ~ScopedHostSession() noexcept {
        if (port_ != nullptr) {
            port_->Stop();
        }
    }

    ScopedHostSession(const ScopedHostSession&) = delete;
    ScopedHostSession& operator=(const ScopedHostSession&) = delete;

    void Release() noexcept { port_ = nullptr; }

   private:
    UsbHostPort* port_;
};

}  // namespace HAL::USB

#endif  // AM335X_HAL_USB_HOST_PORT_HPP_
