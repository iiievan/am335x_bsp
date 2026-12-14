#include "BoardInit.hpp"
#include "HdmiDisplay.hpp"
#include "hal/USB/UsbHostPort.hpp"
#include "TouchCursor.hpp"
#include "TouchEvents.hpp"
#include "UsbTouch.hpp"
#include "log/log.h"
#include "startup/cp15.h"

namespace {

using DRIVERS::TOUCH_SENSORS::Mpi7002;
using HAL::VIDEO::Mode;
using hdmi_touch::TouchCursor;
using hdmi_touch::TouchEvent;
using hdmi_touch::TouchEvents;
using hdmi_touch::TouchKind;
using HAL::USB::AttachWait;
using HAL::USB::InterruptInResult;
using HAL::USB::PortId;
using HAL::USB::ScopedHostSession;
using HAL::USB::UsbHostPort;

constexpr char kTag[] = "hdmi_touch";
constexpr size_t kPixels = size_t(HAL::VIDEO::max_width) * HAL::VIDEO::max_height;
alignas(64) uint16_t framebuffer[kPixels] __attribute__((section(".framebuffer")));

void PaintBackground(const Mode& mode, uint16_t* pixels) noexcept {
    for (size_t i = 0; i < size_t(mode.width) * mode.height; ++i)
        pixels[i] = 0;
    TouchCursor::DrawTargets(pixels, mode.width, mode.height);
}

void PollTouch(UsbHostPort& port, const Mode& mode) noexcept {
    TouchCursor cursor(framebuffer,
                       mode.width,
                       mode.height,
                       AM335X_HDMI_TOUCH_WIDTH_MM,
                       AM335X_HDMI_TOUCH_HEIGHT_MM);
    TouchEvents events;
    Mpi7002::TouchReport report;
    uint8_t packet[64];
    for (;;) {
        size_t received = 0;
        const auto result = port.PollInterruptIn(packet, sizeof(packet), received);
        if (result == InterruptInResult::kFailed) {
            cursor.Hide();
            cp15_DSB_barrier();
            return;
        }
        if (result != InterruptInResult::kPacket || !report.Parse(packet, received)) {
            continue;
        }

        TouchEvent event{};
        if (!events.Update(report, event)) continue;

        const auto point = hdmi_touch::ToScreen(event.x, event.y, mode.width, mode.height);
        if (event.kind == TouchKind::kUp) {
            cursor.Hide();
        } else {
            cursor.Show(point, event.pressure);
        }
        cp15_DSB_barrier();
        const char* kind = event.kind == TouchKind::kDown ? "Down"
                           : event.kind == TouchKind::kUp ? "Up"
                                                          : "Move";
        LOG_I(kTag,
              "%s id=%u raw=%u,%u pixel=%d,%d pressure=%u",
              kind,
              unsigned(event.id),
              unsigned(event.x),
              unsigned(event.y),
              point.x,
              point.y,
              unsigned(event.pressure));
    }
}

}  // namespace

int main() {
    if (!EXAMPLES::InitPioBoard(EXAMPLES::PioMemory::kFlatUncached)) return 1;

    Mode mode{};
    if (!EXAMPLES::StartHdmiDisplay(kTag,
                                    framebuffer,
                                    kPixels,
                                    PaintBackground,
                                    mode,
                                    false,
                                    EXAMPLES::HdmiAttachWait::kUntilConnected)) {
        return 1;
    }
    for (unsigned i = 0; i < hdmi_touch::kTargetCount; ++i) {
        const auto target = hdmi_touch::TargetPoint(i, mode.width, mode.height);
        LOG_I(kTag, "Target %u pixel=%d,%d", i + 1, target.x, target.y);
    }

    UsbHostPort port(PortId::kUsb1,
                     AM335X_USB1_HS_NEGOTIATION != 0,
                     AM335X_USB1_USE_IRQ != 0);
    for (;;) {
        if (!port.Start()) return 1;
        {
            ScopedHostSession session(port);
            const bool ready =
                EXAMPLES::ConnectMpi7002(port, AttachWait::kUntilAttached);
            if (ready) {
                LOG_I(kTag,
                      "Cursor ready, active image %ux%u mm",
                      unsigned(AM335X_HDMI_TOUCH_WIDTH_MM),
                      unsigned(AM335X_HDMI_TOUCH_HEIGHT_MM));
                PollTouch(port, mode);
            }
            if (!port.CanRetrySession()) {
                LOG_E(kTag, "USB bus fault; stopping USB1 retries");
                return 1;
            }
            LOG_W(kTag,
                  "%s; restarting USB1 session",
                  ready ? "USB touch lost" : "USB touch setup failed");
        }
        HAL::USB::DelayMs(200);
    }
}
