#ifndef AM335X_EXAMPLE_HDMI_TOUCH_CURSOR_HPP_
#define AM335X_EXAMPLE_HDMI_TOUCH_CURSOR_HPP_

#include <cstdint>

namespace hdmi_touch {

struct ScreenPoint {
    int x;
    int y;
};

[[nodiscard]] ScreenPoint ToScreen(uint16_t x, uint16_t y, int width, int height) noexcept;
[[nodiscard]] ScreenPoint TargetPoint(unsigned index, int width, int height) noexcept;
inline constexpr unsigned kTargetCount = 5;

class TouchCursor {
   public:
    TouchCursor(volatile uint16_t* pixels,
                int width,
                int height,
                int image_width_mm,
                int image_height_mm) noexcept
        : pixels_(pixels),
          width_(width),
          height_(height),
          image_width_mm_(image_width_mm),
          image_height_mm_(image_height_mm) {}

    void Show(ScreenPoint point, uint8_t pressure) noexcept;
    void Hide() noexcept;
    static void DrawTargets(volatile uint16_t* pixels, int width, int height) noexcept;

   private:
    struct Rect {
        int left{}, top{}, right{}, bottom{};  // Right and bottom are exclusive.
    };

    void PaintSpan(int y, int left, int right, uint16_t color) noexcept;

    volatile uint16_t* pixels_;
    int width_;
    int height_;
    int image_width_mm_;
    int image_height_mm_;
    Rect previous_{};
};

}  // namespace hdmi_touch

#endif  // AM335X_EXAMPLE_HDMI_TOUCH_CURSOR_HPP_
