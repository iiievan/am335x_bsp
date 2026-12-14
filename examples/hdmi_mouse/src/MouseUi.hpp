#ifndef AM335X_EXAMPLE_HDMI_MOUSE_UI_HPP_
#define AM335X_EXAMPLE_HDMI_MOUSE_UI_HPP_

#include <cstddef>
#include <cstdint>

namespace hdmi_mouse {

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    [[nodiscard]] bool Contains(int px, int py) const noexcept {
        return px >= x && px < (x + w) && py >= y && py < (y + h);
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

    MouseUi(volatile uint16_t* pixels, int width, int height) noexcept;

    // Draws the complete initial UI (called once before LCDC starts).
    void DrawInitialScene() noexcept;

    // Updates USB status pill and shows/hides the mouse cursor cleanly.
    void SetUsbOnline(bool online,
                      unsigned session_number,
                      uint16_t vid = 0,
                      uint16_t pid = 0) noexcept;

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
    void DrawTextCentered(const Rect& r,
                          const char* text,
                          int scale,
                          uint16_t fg,
                          uint16_t bg) noexcept;

    void DrawTopBar() noexcept;
    void DrawStatusPill() noexcept;
    void DrawHudIndicators() noexcept;
    void DrawCoordReadout() noexcept;
    void DrawButton(unsigned index, bool hovered, bool pressed) noexcept;
    void DrawButtonBorder(unsigned index, bool hovered, bool pressed) noexcept;
    void DrawCanvasFrame(bool clear_interior) noexcept;
    void DrawWheelBar() noexcept;

    void PaintBrushDot(int cx, int cy, int radius, uint16_t color) noexcept;
    void PaintBrushStroke(int x0, int y0, int x1, int y1, int radius, uint16_t color) noexcept;

    void HideCursor() noexcept;
    void ShowCursor() noexcept;

    [[nodiscard]] int HitTestButton(int px, int py) const noexcept;
    [[nodiscard]] uint16_t CursorFillColor() const noexcept;

    volatile uint16_t* pixels_;
    int width_;
    int height_;

    Rect top_bar_{};
    Rect status_pill_{};
    Rect lrm_badges_[3]{};
    Rect coord_box_{};
    Rect canvas_{};
    Rect canvas_inner_{};
    Rect wheel_panel_{};
    Rect wheel_track_{};
    ButtonState buttons_[kButtonCount]{};

    bool usb_online_ = false;
    unsigned session_number_ = 0;
    uint16_t device_vid_ = 0;
    uint16_t device_pid_ = 0;

    int cursor_x_ = 0;
    int cursor_y_ = 0;
    uint8_t mouse_buttons_ = 0;
    int hovered_button_ = -1;
    int32_t wheel_total_ = 0;
    int brush_radius_ = 2;

    bool cursor_visible_ = false;
    int saved_x_ = 0;
    int saved_y_ = 0;
    int saved_w_ = 0;
    int saved_h_ = 0;
    uint16_t saved_bg_[kCursorW * kCursorH]{};
};

}  // namespace hdmi_mouse

#endif  // AM335X_EXAMPLE_HDMI_MOUSE_UI_HPP_
