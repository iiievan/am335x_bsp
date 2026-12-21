#ifndef AM335X_EXAMPLE_HDMI_MOUSE_UI_HPP_
#define AM335X_EXAMPLE_HDMI_MOUSE_UI_HPP_

#include <cstddef>
#include <cstdint>

#include "ScreenLog.hpp"

namespace hdmi_mouse {

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    [[nodiscard]] bool Contains(int px, int py) const noexcept {
        return px >= x && px < (x + w) && py >= y && py < (y + h);
    }

    [[nodiscard]] bool Intersects(const Rect& other) const noexcept {
        return x < (other.x + other.w) && (x + w) > other.x && y < (other.y + other.h) &&
               (y + h) > other.y;
    }
};

enum class ActionKind : uint8_t {
    kNone,
    kButtonToggled,
    kButtonColorCycled,
    kResetAll,
    kCentered,
};

struct UiAction {
    ActionKind kind = ActionKind::kNone;
    unsigned button_index = 0;
    bool button_on = false;
    uint32_t clicks = 0;
    const char* color_name = "";
};

class MouseUi {
   public:
    static constexpr unsigned kButtonCount = 4;
    static constexpr unsigned kResetButtonIndex = 3;
    static constexpr int kCursorW = 12;
    static constexpr int kCursorH = 16;
    static constexpr size_t kLogLineCount = ScreenLogSink::kVisibleLines;
    static constexpr size_t kMaxLogCols = 160;

    MouseUi(volatile uint16_t* pixels,
            int width,
            int height,
            const char* build_badge = "") noexcept;

    // Draws the complete initial UI (called once before LCDC starts).
    void DrawInitialScene() noexcept;

    // Updates USB status pill and shows/hides the mouse cursor cleanly.
    void SetUsbOnline(bool online,
                      unsigned session_number,
                      uint16_t vid = 0,
                      uint16_t pid = 0) noexcept;

    // Diff-renders the buffered on-screen log lines inside the DRAW PAD header strip.
    void UpdateLogLines(const ScreenLogLine (&lines)[kLogLineCount]) noexcept;

    // Processes one HID mouse delta/button/wheel update and updates the framebuffer.
    [[nodiscard]] UiAction OnMouseInput(int8_t dx,
                                        int8_t dy,
                                        int8_t wheel,
                                        uint8_t buttons) noexcept;

    [[nodiscard]] int cursor_x() const noexcept { return cursor_x_; }
    [[nodiscard]] int cursor_y() const noexcept { return cursor_y_; }
    [[nodiscard]] int32_t wheel_total() const noexcept { return wheel_total_; }
    [[nodiscard]] int brush_radius() const noexcept { return brush_radius_; }
    [[nodiscard]] bool cursor_visible() const noexcept { return cursor_visible_; }
    [[nodiscard]] Rect button_rect(unsigned index) const noexcept { return buttons_[index].rect; }
    [[nodiscard]] Rect canvas_rect() const noexcept { return canvas_; }
    [[nodiscard]] Rect log_strip_rect() const noexcept { return log_strip_; }

   private:
    struct ButtonState {
        Rect rect{};
        const char* label = "";
        bool toggleable = true;
        bool active = false;
        uint8_t color_index = 0;
        uint32_t clicks = 0;
    };

    void ComputeLayout() noexcept;
    void FillRect(int x, int y, int w, int h, uint16_t color) noexcept;
    void DrawRectBorder(const Rect& r, int thickness, uint16_t color) noexcept;
    void DrawChar(int x, int y, char c, int scale, uint16_t fg, uint16_t bg) noexcept;
    void DrawText(int x, int y, const char* text, int scale, uint16_t fg, uint16_t bg) noexcept;
    void DrawTextDiff(int x,
                      int y,
                      const char* text,
                      char* cached,
                      size_t cached_capacity,
                      int scale,
                      uint16_t fg,
                      uint16_t bg,
                      bool force_redraw = false) noexcept;
    void DrawTextCentered(const Rect& r,
                          const char* text,
                          int scale,
                          uint16_t fg,
                          uint16_t bg) noexcept;

    void DrawTopBar() noexcept;
    void DrawStatusPill() noexcept;
    void DrawHudBadge(int index) noexcept;
    void DrawHudIndicators(bool force_all) noexcept;
    void DrawCoordReadout(bool force_frame) noexcept;
    void DrawButton(unsigned index, bool hovered, bool pressed) noexcept;
    void DrawButtonBorder(unsigned index, bool hovered, bool pressed) noexcept;
    void DrawCanvasFrame(bool clear_interior, bool clear_log_strip) noexcept;
    void UpdateCanvasBrushDigit() noexcept;
    void DrawWheelPanelFrame() noexcept;
    void UpdateWheelReadout(bool force_all) noexcept;
    void UpdateWheelTrack(bool force_all) noexcept;
    [[nodiscard]] uint16_t WheelTrackColumnColor(int px, int py, int thumb_x) const noexcept;

    void PaintBrushDot(int cx, int cy, int radius, uint16_t color) noexcept;
    void PaintBrushStroke(int x0, int y0, int x1, int y1, int radius, uint16_t color) noexcept;

    [[nodiscard]] bool CursorIntersects(const Rect& r) const noexcept;
    void HideCursorIfIntersects(const Rect& r) noexcept;
    void HideCursor() noexcept;
    void ShowCursor() noexcept;
    void UpdateCursor(int new_x, int new_y, uint16_t new_fill) noexcept;

    [[nodiscard]] int HitTestButton(int px, int py) const noexcept;
    [[nodiscard]] uint16_t CursorFillColor() const noexcept;

    volatile uint16_t* pixels_;
    int width_;
    int height_;
    const char* build_badge_;

    Rect top_bar_{};
    Rect status_pill_{};
    Rect lrm_badges_[3]{};
    Rect coord_box_{};
    Rect canvas_{};
    Rect log_strip_{};
    Rect canvas_inner_{};
    Rect wheel_panel_{};
    Rect wheel_label_box_{};
    Rect wheel_track_{};
    Rect wheel_track_inner_{};
    ButtonState buttons_[kButtonCount]{};

    bool usb_online_ = false;
    unsigned session_number_ = 0;
    uint16_t device_vid_ = 0;
    uint16_t device_pid_ = 0;

    int cursor_x_ = 0;
    int cursor_y_ = 0;
    uint8_t mouse_buttons_ = 0;
    uint8_t drawn_hud_mask_ = 0xFFu;
    int hovered_button_ = -1;
    int32_t wheel_total_ = 0;
    int brush_radius_ = 2;

    char last_coord_text_[24]{};
    char last_wheel_text_[28]{};
    int last_wheel_thumb_x_ = -1;
    int canvas_brush_digit_x_ = 0;
    int canvas_brush_digit_y_ = 0;
    size_t log_max_chars_ = 0;
    char last_log_text_[kLogLineCount][kMaxLogCols + 1]{};
    uint16_t last_log_color_[kLogLineCount]{};

    bool cursor_visible_ = false;
    uint16_t cursor_fill_ = 0;
    int saved_x_ = 0;
    int saved_y_ = 0;
    int saved_w_ = 0;
    int saved_h_ = 0;
    uint16_t saved_bg_[kCursorW * kCursorH]{};
};

}  // namespace hdmi_mouse

#endif  // AM335X_EXAMPLE_HDMI_MOUSE_UI_HPP_
