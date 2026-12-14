#include "BoardInit.hpp"
#include "UsbTouch.hpp"
#include "drivers/touch_sensors/Mpi7002.hpp"
#include "hal/USB/UsbHostPort.hpp"
#include "log/log.h"

namespace {

using DRIVERS::TOUCH_SENSORS::Mpi7002;
using HAL::USB::InterruptInResult;
using HAL::USB::PortId;
using HAL::USB::ScopedHostSession;
using HAL::USB::UsbHostPort;

constexpr char kTag[] = "usb1";

void PollTouch(UsbHostPort& port) noexcept {
    uint8_t packet[64];  // One full-speed Interrupt IN packet.
    Mpi7002::TouchReport report;
    Mpi7002::TouchReport last_logged;
    bool have_last = false;
    bool bad_report = false;
    for (;;) {
        size_t received = 0;
        const auto result = port.PollInterruptIn(packet, sizeof(packet), received);
        if (result == InterruptInResult::kFailed) return;
        if (result == InterruptInResult::kPending) continue;

        if (report.Parse(packet, received)) {
            bad_report = false;
            if (!have_last || !report.SameTouchState(last_logged)) {
                report.Log(AM335X_USB1_TOUCH_RAW != 0);
                last_logged = report;
                have_last = true;
            }
        } else if (!bad_report) {
            bad_report = true;
            LOG_W(kTag,
                  "Unexpected touch report: %u bytes, ID=0x%02X",
                  unsigned(received),
                  received != 0 ? unsigned(packet[0]) : 0u);
        }
    }
}

}  // namespace

int main() {
    constexpr auto memory =
        AM335X_USB1_DCACHE ? EXAMPLES::PioMemory::kFlatCached : EXAMPLES::PioMemory::kFlatUncached;
    if (!EXAMPLES::InitPioBoard(memory)) {
        return 1;
    }

    LOG_I(kTag, "BBB USB1 Device Info (HAL::USB Host)");

    UsbHostPort host_port(PortId::kUsb1,
                          AM335X_USB1_HS_NEGOTIATION != 0,
                          AM335X_USB1_USE_IRQ != 0);
    if (!host_port.Start()) {
        return 1;
    }

    ScopedHostSession session_guard(host_port);
    if (!EXAMPLES::ConnectMpi7002(host_port)) return 1;
    LOG_I(kTag, "Waiting for MPI7002 touch reports");
    PollTouch(host_port);
    return 1;
}
