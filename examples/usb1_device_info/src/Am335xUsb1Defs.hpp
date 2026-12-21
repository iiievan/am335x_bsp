#ifndef USB1_DEVICE_INFO_AM335X_USB1_DEFS_HPP_
#define USB1_DEVICE_INFO_AM335X_USB1_DEFS_HPP_

#include <cstdint>

#include "regs/REGS.hpp"

namespace usb1_example::hw {

// USB1 wrapper interrupt bank 0 (write-1-to-clear).
struct WrapperIrq0 {
    static constexpr uint32_t kEp0 = BIT(0);
    static constexpr uint32_t kAllSources = 0xFFFEFFFFu;
};

// USB1 wrapper interrupt bank 1 (write-1-to-clear).
struct WrapperIrq1 {
    static constexpr uint32_t kBabble = BIT(2);
    static constexpr uint32_t kConnect = BIT(4);
    static constexpr uint32_t kDisconnect = BIT(5);
    static constexpr uint32_t kVbusError = BIT(7);

    static constexpr uint32_t kAttachEvents = kConnect | kDisconnect;
    static constexpr uint32_t kBusErrors = kBabble | kVbusError;
    static constexpr uint32_t kPortEvents = kAttachEvents | kBusErrors;
    static constexpr uint32_t kFailureEvents = kBusErrors | kDisconnect;
    static constexpr uint32_t kAllSources = 0xFFFE03FFu;
};

// MUSB HOST_CSR0 bits (mixed write-0-to-clear status and write-1 command bits).
struct HostCsr0 {
    static constexpr uint16_t kRxReady = BIT(0);
    static constexpr uint16_t kTxReady = BIT(1);
    static constexpr uint16_t kRxStall = BIT(2);
    static constexpr uint16_t kSetupPacket = BIT(3);
    static constexpr uint16_t kEp0Error = BIT(4);
    static constexpr uint16_t kRequestPacket = BIT(5);
    static constexpr uint16_t kStatusPacket = BIT(6);
    static constexpr uint16_t kNakTimeout = BIT(7);
    static constexpr uint16_t kDisablePing = BIT(11);

    static constexpr uint16_t kErrorMask = kRxStall | kEp0Error | kNakTimeout;
};

// MUSB DEVCTL.VBUS threshold encodings.
struct VbusThreshold {
    static constexpr uint8_t kAValid = 2;
    static constexpr uint8_t kValid = 3;
};

// AM335x TRM 9.3.1.22 requires 0x3C in the top byte on every USB_CTRL1 write.
struct ControlModuleUsb1 {
    static constexpr uint32_t kWriteKey = 0x3C000000u;
    static constexpr uint32_t kPreserveMask = 0x00FFFFFFu;
};

struct PortConfig {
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

    static constexpr uint32_t kResetHoldMs = 50;
    static constexpr uint32_t kResetRecoveryMs = 20;
    static constexpr uint32_t kSetAddressRecoveryMs = 3;
    static constexpr uint32_t kEp0TimeoutMs = 500;
};

}  // namespace usb1_example::hw

#endif  // USB1_DEVICE_INFO_AM335X_USB1_DEFS_HPP_
