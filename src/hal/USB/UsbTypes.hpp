#ifndef AM335X_HAL_USB_TYPES_HPP_
#define AM335X_HAL_USB_TYPES_HPP_

#include <array>
#include <cstddef>
#include <cstdint>

#include "regs/REGS.hpp"
#include "startup/cp15.h"

namespace HAL::USB {

enum class PortId : uint8_t {
    kUsb0 = 0,  // mini-B / OTG (CTRL: 0x47401000, CORE: 0x47401400, IRQ 18)
    kUsb1 = 1,  // Type-A Host  (CTRL: 0x47401800, CORE: 0x47401C00, IRQ 19)
};

inline constexpr size_t kPortCount = 2;

enum class Role : uint8_t {
    kHost = 0,
    kDevice = 1,
};

enum class Speed : uint8_t {
    kUnknown = 0,
    kHigh = 1,
    kFull = 2,
    kLow = 3,
};

enum class TransferType : uint8_t {
    kControl = 0,
    kIsochronous = 1,
    kBulk = 2,
    kInterrupt = 3,
};

enum class Direction : uint8_t {
    kOut = 0,
    kIn = 1,
};

enum class AttachWait : uint8_t {
    kFifteenSeconds,
    kUntilAttached,
};

enum class DisconnectReason : uint8_t {
    kDisconnected,
    kVbusFault,
    kBabble,
};

enum class InterruptInResult : uint8_t {
    kPending,
    kPacket,
    kFailed,
};

struct IrqEvents {
    uint32_t ep_status = 0;   // Wrapper IRQSTAT0 snapshot (TX_EP_0..15, RX_EP_1..15)
    uint32_t usb_status = 0;  // Wrapper IRQSTAT1 snapshot (USB_0..9, TX_FIFO_*)
};

using IrqCallback = void (*)(PortId port, const IrqEvents& events, void* context) noexcept;

// Memory barrier wrappers (ARM Cortex-A8 CP15 barriers; compiler fence on host tests).
inline void DataMemoryBarrier() noexcept {
#if defined(__arm__)
    cp15_DMB_barrier();
#else
    __asm__ volatile("" ::: "memory");
#endif
}

inline void DataSyncBarrier() noexcept {
#if defined(__arm__)
    cp15_DSB_barrier();
#else
    __asm__ volatile("" ::: "memory");
#endif
}

// Port-level time helpers (implemented in UsbSubsystem.cpp using HAL::TIMERS::sys_time).
[[nodiscard]] uint32_t NowMs() noexcept;
void DelayMs(uint32_t duration_ms) noexcept;

template <typename Condition>
[[nodiscard]] inline bool WaitFor(uint32_t timeout_ms, Condition&& condition) noexcept {
    const uint32_t start = NowMs();
    do {
        if (condition()) {
            return true;
        }
    } while (NowMs() - start < timeout_ms);
    return false;
}

class ElapsedTimer {
   public:
    ElapsedTimer() noexcept : start_ms_(NowMs()) {}
    explicit ElapsedTimer(uint32_t start_ms) noexcept : start_ms_(start_ms) {}

    void Reset() noexcept { start_ms_ = NowMs(); }
    void Reset(uint32_t timestamp_ms) noexcept { start_ms_ = timestamp_ms; }

    [[nodiscard]] uint32_t ElapsedMs() const noexcept { return NowMs() - start_ms_; }
    [[nodiscard]] uint32_t ElapsedAt(uint32_t now_ms) const noexcept { return now_ms - start_ms_; }
    [[nodiscard]] bool HasElapsed(uint32_t duration_ms) const noexcept {
        return ElapsedMs() >= duration_ms;
    }

   private:
    uint32_t start_ms_;
};

[[nodiscard]] constexpr const char* PortName(PortId port) noexcept {
    return port == PortId::kUsb0 ? "USB0" : "USB1";
}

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

// =============================================================================
// USB wrapper & MUSB bit definitions
// =============================================================================

struct WrapperIrq0 {
    static constexpr uint32_t kEp0 = BIT(0);
    static constexpr uint32_t kAllSources = 0xFFFEFFFFu;

    [[nodiscard]] static constexpr uint32_t TxEp(uint8_t local_ep) noexcept {
        return (local_ep <= 15u) ? (1u << local_ep) : 0u;
    }

    [[nodiscard]] static constexpr uint32_t RxEp(uint8_t local_ep) noexcept {
        return (local_ep >= 1u && local_ep <= 15u) ? (1u << (16u + local_ep)) : 0u;
    }
};

struct WrapperIrq1 {
    static constexpr uint32_t kSuspend = BIT(0);
    static constexpr uint32_t kResume = BIT(1);
    static constexpr uint32_t kResetBabble = BIT(2);
    static constexpr uint32_t kBabble = BIT(2);
    static constexpr uint32_t kSof = BIT(3);
    static constexpr uint32_t kConnect = BIT(4);
    static constexpr uint32_t kDisconnect = BIT(5);
    static constexpr uint32_t kSessionReq = BIT(6);
    static constexpr uint32_t kVbusError = BIT(7);
    static constexpr uint32_t kDrvVbusChange = BIT(8);

    static constexpr uint32_t kAttachEvents = kConnect | kDisconnect;
    static constexpr uint32_t kBusErrors = kBabble | kVbusError;
    static constexpr uint32_t kPortEvents = kAttachEvents | kBusErrors;
    static constexpr uint32_t kFailureEvents = kBusErrors | kDisconnect;
    static constexpr uint32_t kAllSources = 0xFFFE03FFu;
};

struct HostCsr0 {
    static constexpr uint16_t kRxReady = BIT(0);
    static constexpr uint16_t kTxReady = BIT(1);
    static constexpr uint16_t kRxStall = BIT(2);
    static constexpr uint16_t kSetupPacket = BIT(3);
    static constexpr uint16_t kEp0Error = BIT(4);
    static constexpr uint16_t kRequestPacket = BIT(5);
    static constexpr uint16_t kStatusPacket = BIT(6);
    static constexpr uint16_t kNakTimeout = BIT(7);
    static constexpr uint16_t kFlushFifo = BIT(8);
    static constexpr uint16_t kDisablePing = BIT(11);

    static constexpr uint16_t kErrorMask = kRxStall | kEp0Error | kNakTimeout;
};

struct HostTxCsr {
    static constexpr uint16_t kTxReady = BIT(0);
    static constexpr uint16_t kFifoNotEmpty = BIT(1);
    static constexpr uint16_t kError = BIT(2);
    static constexpr uint16_t kFlushFifo = BIT(3);
    static constexpr uint16_t kSetupPacket = BIT(4);
    static constexpr uint16_t kRxStall = BIT(5);
    static constexpr uint16_t kClearToggle = BIT(6);
    static constexpr uint16_t kNakTimeout = BIT(7);
    static constexpr uint16_t kModeTx = BIT(13);

    static constexpr uint16_t kHardErrors = kError | kRxStall | kNakTimeout;
};

struct HostRxCsr {
    static constexpr uint16_t kPacketReady = BIT(0);
    static constexpr uint16_t kFifoFull = BIT(1);
    static constexpr uint16_t kError = BIT(2);
    static constexpr uint16_t kDataError = BIT(3);
    static constexpr uint16_t kFlushFifo = BIT(4);
    static constexpr uint16_t kRequestPacket = BIT(5);
    static constexpr uint16_t kStall = BIT(6);
    static constexpr uint16_t kClearToggle = BIT(7);

    static constexpr uint16_t kHardErrors = kError | kStall;
    static constexpr uint16_t kPreserveStatus = kPacketReady | kHardErrors | kDataError;
};


struct DevCsr0 {
    static constexpr uint16_t kRxReady = BIT(0);
    static constexpr uint16_t kTxReady = BIT(1);
    static constexpr uint16_t kSentStall = BIT(2);
    static constexpr uint16_t kDataEnd = BIT(3);
    static constexpr uint16_t kSetupEnd = BIT(4);
    static constexpr uint16_t kSendStall = BIT(5);
    static constexpr uint16_t kServicedRxReady = BIT(6);
    static constexpr uint16_t kServicedSetupEnd = BIT(7);
    static constexpr uint16_t kFlushFifo = BIT(8);
};

struct DevTxCsr {
    static constexpr uint16_t kTxReady = BIT(0);
    static constexpr uint16_t kFifoNotEmpty = BIT(1);
    static constexpr uint16_t kUnderrun = BIT(2);
    static constexpr uint16_t kFlushFifo = BIT(3);
    static constexpr uint16_t kSendStall = BIT(4);
    static constexpr uint16_t kSentStall = BIT(5);
    static constexpr uint16_t kClearToggle = BIT(6);
    static constexpr uint16_t kModeTx = BIT(13);
    static constexpr uint16_t kIso = BIT(14);
};

struct DevRxCsr {
    static constexpr uint16_t kPacketReady = BIT(0);
    static constexpr uint16_t kFifoFull = BIT(1);
    static constexpr uint16_t kOverrun = BIT(2);
    static constexpr uint16_t kDataError = BIT(3);
    static constexpr uint16_t kFlushFifo = BIT(4);
    static constexpr uint16_t kSendStall = BIT(5);
    static constexpr uint16_t kSentStall = BIT(6);
    static constexpr uint16_t kClearToggle = BIT(7);
    static constexpr uint16_t kIso = BIT(14);
};

struct VbusThreshold {
    static constexpr uint8_t kAValid = 2;
    static constexpr uint8_t kValid = 3;
};

// AM335x TRM 9.3.1.21-22 requires 0x3C in bits [31:24] on every usb_ctrl0/1 write.
struct ControlModuleUsbPhy {
    static constexpr uint32_t kWriteKey = 0x3C000000u;
    static constexpr uint32_t kPreserveMask = 0x00FFFFFFu;
};

struct PortTimings {
    static constexpr uint32_t kClockEnableTimeoutMs = 100;
    static constexpr uint32_t kWrapperResetTimeoutMs = 100;
    static constexpr uint32_t kPhyStabilizeDelayMs = 2;

    static constexpr uint32_t kConnectTimeoutMs = 15'000;
    static constexpr uint32_t kAttachDebounceMs = 250;
    static constexpr uint32_t kHostModeTimeoutMs = 1'000;

    static constexpr uint32_t kVbusRiseTimeoutMs = 150;
    static constexpr uint32_t kVbusFallTimeoutMs = 500;
    static constexpr uint32_t kVbusOffDelayMs = 100;
    static constexpr uint32_t kVbusRecoveryStableMs = 600;
    static constexpr unsigned kMaxVbusRestarts = 3;
    static constexpr unsigned kMaxHostModeRestarts = 2;

    static constexpr uint32_t kResetHoldMs = 50;
    static constexpr uint32_t kResetRecoveryMs = 20;
    static constexpr uint32_t kSetAddressRecoveryMs = 3;
    static constexpr uint32_t kEp0TimeoutMs = 500;
};

// =============================================================================
// Standard USB 2.0 protocol helpers (used by Host/Device HAL and examples)
// =============================================================================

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

}  // namespace HAL::USB

#endif  // AM335X_HAL_USB_TYPES_HPP_
