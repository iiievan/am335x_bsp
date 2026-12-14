#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "BoardInit.hpp"
#include "FreeRTOS.h"
#include "HdmiDisplay.hpp"
#include "MouseUi.hpp"
#include "ScreenLog.hpp"
#include "drivers/hid/HidMouse.hpp"
#include "drivers/touch_sensors/Mpi7002.hpp"
#include "hal/USB/UsbTypes.hpp"
#include "hal/USB/tusb_hcd_am335x.hpp"
#include "hal/boards/beaglebone_black.hpp"
#include "log/log.h"
#include "logging.hpp"
#include "queue.h"
#include "semphr.h"
#include "startup/cp15.h"
#include "task.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "tusb.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

extern "C" volatile uint32_t ulPortInterruptNesting;

namespace {

using DRIVERS::HID::HidMouse;
using DRIVERS::TOUCH_SENSORS::Mpi7002;
using HAL::USB::PortId;
using HAL::USB::TinyUsbHost;
using HAL::VIDEO::Mode;
using hdmi_mouse::ActionKind;
using hdmi_mouse::MouseUi;
using hdmi_mouse::ScreenLogLine;
using hdmi_mouse::ScreenLogSink;
using hdmi_mouse::UiAction;

constexpr char kTag[] = "fr_usb";
constexpr uint8_t kUsb1Rhport = static_cast<uint8_t>(PortId::kUsb1);
constexpr size_t kMaxPixels = size_t(HAL::VIDEO::max_width) * HAL::VIDEO::max_height;

alignas(64) uint16_t g_framebuffer[kMaxPixels] __attribute__((section(".framebuffer")));

// =============================================================================
// Inter-task input event queue (UsbHostTask -> UiTask)
// =============================================================================

enum class UiEventKind : uint8_t {
    kUsbMounted,
    kUsbUnmounted,
    kMouseReport,
    kTouchReport,
};

struct UiEvent {
    UiEventKind kind = UiEventKind::kMouseReport;
    uint16_t vid = 0;
    uint16_t pid = 0;
    uint32_t session = 0;
    HidMouse::Report mouse{};
    uint16_t touch_x = 0;
    uint16_t touch_y = 0;
    bool touch_tip = false;
};

constexpr UBaseType_t kUiQueueDepth = 64;
QueueHandle_t g_ui_queue = nullptr;
SemaphoreHandle_t g_hdmi_ready_sem = nullptr;

// Per-mounted HID slot metadata owned by UsbHostTask (TinyUSB callbacks run in UsbHostTask).
enum class HidKind : uint8_t {
    kNone,
    kMouse,
    kMpi7002Touch,
};

struct HidDeviceSlot {
    bool active = false;
    uint8_t dev_addr = 0;
    uint8_t instance = 0;
    HidKind kind = HidKind::kNone;
    uint16_t vid = 0;
    uint16_t pid = 0;
    Mpi7002::TouchReport last_touch{};
    bool have_last_touch = false;
};

constexpr size_t kMaxHidSlots = 4;
HidDeviceSlot g_hid_slots[kMaxHidSlots]{};
uint32_t g_session_counter = 0;

const char* BuildLogBadge() noexcept {
#if defined(DEBUG)
    return "FR+TUSB DBG";
#elif AM335X_FREERTOS_LOG_RTT
    return "FR+TUSB RWDI";
#else
    return "FR+TUSB REL";
#endif
}

void CleanFramebufferCache(const Mode& mode) noexcept {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(g_framebuffer);
    const size_t bytes = size_t(mode.width) * mode.height * sizeof(uint16_t);
    cp15_D_cache_clean_buff(static_cast<unsigned int>(addr), static_cast<unsigned int>(bytes));
}

void PaintInitialFrame(const Mode& mode, uint16_t* pixels) noexcept {
    MouseUi initial_ui(pixels, mode.width, mode.height, BuildLogBadge());
    initial_ui.DrawInitialScene();
    const uintptr_t addr = reinterpret_cast<uintptr_t>(pixels);
    const size_t bytes = size_t(mode.width) * mode.height * sizeof(uint16_t);
    cp15_D_cache_clean_buff(static_cast<unsigned int>(addr), static_cast<unsigned int>(bytes));
}

void LogUiAction(const UiAction& action, const MouseUi& ui) noexcept {
    switch (action.kind) {
        case ActionKind::kNone:
            break;
        case ActionKind::kButtonToggled:
            LOG_I(kTag,
                  "UI BTN %u -> %s (color=%s clicks=%lu)",
                  action.button_index + 1u,
                  action.button_on ? "ON" : "OFF",
                  action.color_name,
                  static_cast<unsigned long>(action.clicks));
            break;
        case ActionKind::kButtonColorCycled:
            LOG_I(kTag, "UI BTN %u color -> %s", action.button_index + 1u, action.color_name);
            break;
        case ActionKind::kResetAll:
            LOG_I(kTag, "UI RESET: buttons, canvas & wheel cleared");
            break;
        case ActionKind::kCentered:
            LOG_I(kTag, "UI cursor centered at (%d,%d)", ui.cursor_x(), ui.cursor_y());
            break;
    }
}

// Moves MouseUi cursor to an absolute screen position (used for MPI7002 touch input).
void ApplyTouchToMouseUi(MouseUi& ui, int target_x, int target_y, bool tip) noexcept {
    int rem_x = target_x - ui.cursor_x();
    int rem_y = target_y - ui.cursor_y();
    const uint8_t btn = tip ? 0x01u : 0x00u;

    do {
        const int step_x = rem_x > 120 ? 120 : (rem_x < -120 ? -120 : rem_x);
        const int step_y = rem_y > 120 ? 120 : (rem_y < -120 ? -120 : rem_y);
        rem_x -= step_x;
        rem_y -= step_y;
        const UiAction action =
            ui.OnMouseInput(static_cast<int8_t>(step_x), static_cast<int8_t>(step_y), 0, btn);
        if (action.kind != ActionKind::kNone) {
            LogUiAction(action, ui);
        }
    } while (rem_x != 0 || rem_y != 0);
}

HidDeviceSlot* FindHidSlot(uint8_t dev_addr, uint8_t instance) noexcept {
    for (auto& slot : g_hid_slots) {
        if (slot.active && slot.dev_addr == dev_addr && slot.instance == instance) {
            return &slot;
        }
    }
    return nullptr;
}

HidDeviceSlot* AllocHidSlot() noexcept {
    for (auto& slot : g_hid_slots) {
        if (!slot.active) {
            slot = {};
            slot.active = true;
            return &slot;
        }
    }
    return nullptr;
}

void PostUiEvent(const UiEvent& ev) noexcept {
    if (g_ui_queue != nullptr) {
        (void)xQueueSend(g_ui_queue, &ev, 0);
    }
}

// =============================================================================
// FreeRTOS Tasks
// =============================================================================

void UsbHostTask(void* param) {
    (void)param;

    // Wait briefly so HDMI UI & ScreenLog are ready to display initial USB mount logs.
    if (g_hdmi_ready_sem != nullptr) {
        (void)xSemaphoreTake(g_hdmi_ready_sem, pdMS_TO_TICKS(5000));
    }

    // Request HID Report Protocol so Logitech B100 delivers 4-byte wheel reports
    // and touch/generic HID devices deliver their native report layouts.
    tuh_hid_set_default_protocol(HID_PROTOCOL_REPORT);

    const tusb_rhport_init_t host_init = {
        TUSB_ROLE_HOST,
        (AM335X_USB1_HS_NEGOTIATION != 0) ? TUSB_SPEED_HIGH : TUSB_SPEED_FULL,
    };
    if (!tusb_rhport_init(kUsb1Rhport, &host_init)) {
        LOG_E(kTag, "TinyUSB tusb_rhport_init(USB1) failed");
        vTaskDelete(nullptr);
        return;
    }
    LOG_I(kTag, "TinyUSB Host task running on USB1 (IRQ 19, HUB+HID enabled)");

    for (;;) {
        tuh_task_ext(20u, false);
        TinyUsbHost::ServicePort(PortId::kUsb1);
    }
}

void UiTask(void* param) {
    (void)param;

    ScreenLogSink screen_log;
    Mode mode{};
    const bool hdmi_ok = EXAMPLES::StartHdmiDisplay(kTag,
                                                    g_framebuffer,
                                                    kMaxPixels,
                                                    PaintInitialFrame,
                                                    mode,
                                                    false,
                                                    EXAMPLES::HdmiAttachWait::kFiveSeconds);
    if (g_hdmi_ready_sem != nullptr) {
        (void)xSemaphoreGive(g_hdmi_ready_sem);
    }

    if (!hdmi_ok) {
        LOG_W(kTag, "HDMI panel unavailable; continuing in headless RTT/UART mode");
        UiEvent ev{};
        for (;;) {
            if (xQueueReceive(g_ui_queue, &ev, pdMS_TO_TICKS(250)) == pdTRUE) {
                Board::USR0.toggle();
            }
        }
    }

    MouseUi ui(g_framebuffer, mode.width, mode.height, BuildLogBadge());
    ui.DrawInitialScene();
    CleanFramebufferCache(mode);
    LOG_I(kTag, "FreeRTOS HDMI UI active at %ux%u", unsigned(mode.width), unsigned(mode.height));

    uint32_t last_log_seq = 0;
    uint8_t prev_buttons = 0;
    ScreenLogLine log_snapshot[ScreenLogSink::kVisibleLines]{};

    for (;;) {
        UiEvent ev{};
        bool dirty = false;

        // Block until an input event arrives or a 50 ms screen-log refresh tick elapses.
        if (xQueueReceive(g_ui_queue, &ev, pdMS_TO_TICKS(50)) == pdTRUE) {
            do {
                switch (ev.kind) {
                    case UiEventKind::kUsbMounted:
                        prev_buttons = 0;
                        ui.SetUsbOnline(true, ev.session, ev.vid, ev.pid);
                        dirty = true;
                        break;

                    case UiEventKind::kUsbUnmounted:
                        prev_buttons = 0;
                        ui.SetUsbOnline(false, ev.session);
                        dirty = true;
                        break;

                    case UiEventKind::kMouseReport: {
                        const auto& rep = ev.mouse;
                        const UiAction action =
                            ui.OnMouseInput(rep.dx(), rep.dy(), rep.wheel(), rep.buttons());
                        if (action.kind != ActionKind::kNone) {
                            LogUiAction(action, ui);
                        }
                        if (rep.buttons() != prev_buttons || rep.wheel() != 0) {
                            rep.Log(prev_buttons, ui.cursor_x(), ui.cursor_y(), ui.wheel_total(),
                                    true);
                        }
                        prev_buttons = rep.buttons();
                        dirty = true;
                        break;
                    }

                    case UiEventKind::kTouchReport: {
                        const int px = (int(ev.touch_x) * mode.width) / 1024;
                        const int py = (int(ev.touch_y) * mode.height) / 600;
                        ApplyTouchToMouseUi(ui, px, py, ev.touch_tip);
                        dirty = true;
                        break;
                    }
                }
            } while (xQueueReceive(g_ui_queue, &ev, 0) == pdTRUE);
            Board::USR0.toggle();
        }

        const uint32_t seq = screen_log.sequence();
        if (seq != last_log_seq) {
            last_log_seq = screen_log.Snapshot(log_snapshot);
            ui.UpdateLogLines(log_snapshot);
            dirty = true;
        }

        if (dirty) {
            CleanFramebufferCache(mode);
        }
    }
}

void HeartbeatTask(void* param) {
    (void)param;
    for (;;) {
        Board::USR1.toggle();
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

}  // namespace

// =============================================================================
// TinyUSB debug printf bridge + HID Host callbacks (extern "C")
// =============================================================================

extern "C" {

int am335x_tusb_printf(const char* format, ...) {
    if (ulPortInterruptNesting != 0u) {
        return 0;
    }
    static char s_line[160]{};
    static size_t s_len = 0;

    char chunk[128]{};
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(chunk, sizeof(chunk), format, args);
    va_end(args);
    if (n <= 0) {
        return 0;
    }

    const size_t count = static_cast<size_t>(n) < sizeof(chunk) ? static_cast<size_t>(n)
                                                                : (sizeof(chunk) - 1u);
    for (size_t i = 0; i < count; ++i) {
        const char c = chunk[i];
        if (c == '\r') continue;
        if (c == '\n') {
            if (s_len > 0) {
                s_line[s_len] = '\0';
                LOG_D("tusb", "%s", s_line);
                s_len = 0;
            }
        } else if (s_len + 1 < sizeof(s_line)) {
            s_line[s_len++] = c;
        }
    }
    return n;
}

void tuh_mount_cb(uint8_t daddr) {
    uint16_t vid = 0;
    uint16_t pid = 0;
    (void)tuh_vid_pid_get(daddr, &vid, &pid);
    const auto stats = TinyUsbHost::GetStats(PortId::kUsb1);
    LOG_I(kTag,
          "TinyUSB device mounted: daddr=%u VID:PID=%04X:%04X speed=%u (IRQs=%lu FIFO=%luB)",
          unsigned(daddr),
          unsigned(vid),
          unsigned(pid),
          unsigned(tuh_speed_get(daddr)),
          static_cast<unsigned long>(stats.irq_count),
          static_cast<unsigned long>(stats.fifo_used_bytes));
}

void tuh_umount_cb(uint8_t daddr) {
    const auto stats = TinyUsbHost::GetStats(PortId::kUsb1);
    LOG_I(kTag,
          "TinyUSB device unmounted: daddr=%u (IRQs=%lu xfers=%lu errs=%lu)",
          unsigned(daddr),
          static_cast<unsigned long>(stats.irq_count),
          static_cast<unsigned long>(stats.xfer_completed),
          static_cast<unsigned long>(stats.xfer_errors));
}

void tuh_hid_mount_cb(uint8_t dev_addr,
                      uint8_t idx,
                      uint8_t const* desc_report,
                      uint16_t desc_len) {
    uint16_t vid = 0;
    uint16_t pid = 0;
    (void)tuh_vid_pid_get(dev_addr, &vid, &pid);

    const uint8_t itf_protocol = tuh_hid_interface_protocol(dev_addr, idx);
    const uint8_t proto_mode = tuh_hid_get_protocol(dev_addr, idx);

    HidDeviceSlot* slot = AllocHidSlot();
    if (slot == nullptr) {
        LOG_W(kTag, "No free HID slot for daddr=%u idx=%u", unsigned(dev_addr), unsigned(idx));
        return;
    }

    slot->dev_addr = dev_addr;
    slot->instance = idx;
    slot->vid = vid;
    slot->pid = pid;

    if (vid == Mpi7002::vendor_id && pid == Mpi7002::product_id && desc_report != nullptr &&
        Mpi7002::MatchesReportDescriptor(desc_report, desc_len)) {
        slot->kind = HidKind::kMpi7002Touch;
        LOG_I(kTag,
              "HID[%u:%u] MPI7002 Touch mounted (VID:PID=%04X:%04X desc=%uB)",
              unsigned(dev_addr),
              unsigned(idx),
              unsigned(vid),
              unsigned(pid),
              unsigned(desc_len));
    } else if (itf_protocol == HID_ITF_PROTOCOL_MOUSE) {
        slot->kind = HidKind::kMouse;
        LOG_I(kTag,
              "HID[%u:%u] Mouse mounted (VID:PID=%04X:%04X mode=%s desc=%uB)",
              unsigned(dev_addr),
              unsigned(idx),
              unsigned(vid),
              unsigned(pid),
              proto_mode == HID_PROTOCOL_BOOT ? "BOOT" : "REPORT",
              unsigned(desc_len));
    } else {
        LOG_I(kTag,
              "HID[%u:%u] generic device (VID:PID=%04X:%04X itf_proto=%u desc=%uB)",
              unsigned(dev_addr),
              unsigned(idx),
              unsigned(vid),
              unsigned(pid),
              unsigned(itf_protocol),
              unsigned(desc_len));
    }

    ++g_session_counter;
    UiEvent mount_ev{};
    mount_ev.kind = UiEventKind::kUsbMounted;
    mount_ev.vid = vid;
    mount_ev.pid = pid;
    mount_ev.session = g_session_counter;
    PostUiEvent(mount_ev);

    if (!tuh_hid_receive_report(dev_addr, idx)) {
        LOG_E(kTag, "tuh_hid_receive_report failed for HID[%u:%u]", unsigned(dev_addr),
              unsigned(idx));
    }
}

void tuh_hid_umount_cb(uint8_t dev_addr, uint8_t idx) {
    HidDeviceSlot* slot = FindHidSlot(dev_addr, idx);
    if (slot != nullptr) {
        slot->active = false;
    }

    UiEvent umount_ev{};
    umount_ev.kind = UiEventKind::kUsbUnmounted;
    umount_ev.session = g_session_counter;
    PostUiEvent(umount_ev);
}

void tuh_hid_report_received_cb(uint8_t dev_addr,
                                uint8_t idx,
                                uint8_t const* report,
                                uint16_t len) {
    HidDeviceSlot* slot = FindHidSlot(dev_addr, idx);
    if (slot != nullptr && report != nullptr && len > 0) {
        if (slot->kind == HidKind::kMouse) {
            HidMouse::Report decoded{};
            if (decoded.Parse(report, len)) {
                UiEvent ev{};
                ev.kind = UiEventKind::kMouseReport;
                ev.mouse = decoded;
                PostUiEvent(ev);
            }
        } else if (slot->kind == HidKind::kMpi7002Touch) {
            Mpi7002::TouchReport touch{};
            if (touch.Parse(report, len)) {
                if (!slot->have_last_touch || !touch.SameTouchState(slot->last_touch)) {
                    UiEvent ev{};
                    ev.kind = UiEventKind::kTouchReport;
                    ev.touch_x = touch.x();
                    ev.touch_y = touch.y();
                    ev.touch_tip = touch.tip();
                    PostUiEvent(ev);
                    slot->last_touch = touch;
                    slot->have_last_touch = true;
                }
            }
        }
    }

    (void)tuh_hid_receive_report(dev_addr, idx);
}

}  // extern "C"

// =============================================================================
// Application entry point
// =============================================================================

int main() {
    if (!EXAMPLES::InitFreeRtosBoard()) {
        for (;;) {}
    }

    LOG_I(kTag, "AM335x FreeRTOS + TinyUSB 0.21.0 Host + HDMI UI (%s)", BuildLogBadge());

    if (!App::Logging::prepare_scheduler()) {
        LOG_E(kTag, "Logging mutex allocation failed");
        for (;;) {}
    }

    g_ui_queue = xQueueCreate(kUiQueueDepth, sizeof(UiEvent));
    g_hdmi_ready_sem = xSemaphoreCreateBinary();
    if (g_ui_queue == nullptr || g_hdmi_ready_sem == nullptr) {
        LOG_E(kTag, "FreeRTOS queue/semaphore creation failed");
        for (;;) {}
    }

    const BaseType_t ok_usb = xTaskCreate(UsbHostTask, "UsbHost", 4096, nullptr, 3, nullptr);
    const BaseType_t ok_ui = xTaskCreate(UiTask, "HdmiUi", 4096, nullptr, 2, nullptr);
    const BaseType_t ok_hb = xTaskCreate(HeartbeatTask, "Heartbeat", 1024, nullptr, 1, nullptr);

    if (ok_usb != pdPASS || ok_ui != pdPASS || ok_hb != pdPASS) {
        LOG_E(kTag, "FreeRTOS task creation failed");
        for (;;) {}
    }

    vTaskStartScheduler();
    LOG_E(kTag, "Scheduler returned unexpectedly");
    for (;;) {}
}
