#include "TouchCursor.hpp"

#include <algorithm>
#include <cstddef>

namespace hdmi_touch {
namespace {

constexpr int kRawMaxX = 1024;
constexpr int kRawMaxY = 600;
constexpr int kCrossHalf = 9;
constexpr uint16_t kGreen = 0x07E0;
constexpr int kTargetHalf = 4;
constexpr uint16_t kTargetGray = 0x632C;

int MapAxis(uint16_t value, int extent, int input_max) noexcept {
    return (std::min(int(value), input_max) * (extent - 1) + input_max / 2) / input_max;
}

int RadiusInPixels(int diameter_tenths_mm, int pixels, int active_mm) noexcept {
    return std::max(1, (diameter_tenths_mm * pixels + 10 * active_mm) / (20 * active_mm));
}

struct Ellipse {
    Ellipse(int rx, int ry) noexcept
        : radius_x(rx),
          rx_sq(int64_t(rx) * rx),
          ry_sq(int64_t(ry) * ry),
          limit(rx_sq * ry_sq) {}

    // Find the last inside pixel on this scanline. -1 denotes an empty span.
    [[nodiscard]] int HalfSpan(int y) const noexcept {
        const auto remaining = limit - int64_t(y) * y * rx_sq;
        if (limit == 0 || remaining < 0) return -1;

        int left = 0;
        int right = radius_x;
        while (left < right) {
            const int mid = (left + right + 1) / 2;
            if (int64_t(mid) * mid * ry_sq <= remaining) {
                left = mid;
            } else {
                right = mid - 1;
            }
        }
        return left;
    }

    int radius_x;
    int64_t rx_sq;
    int64_t ry_sq;
    int64_t limit;
};

}  // namespace

ScreenPoint ToScreen(uint16_t x, uint16_t y, int width, int height) noexcept {
    return {MapAxis(x, width, kRawMaxX), MapAxis(y, height, kRawMaxY)};
}

ScreenPoint TargetPoint(unsigned index, int width, int height) noexcept {
    const int left = width / 10;
    const int right = width - 1 - left;
    const int top = height / 10;
    const int bottom = height - 1 - top;
    const ScreenPoint targets[]{{left, top},
                                {right, top},
                                {right, bottom},
                                {left, bottom},
                                {width / 2, height / 2}};
    return targets[index];
}

void TouchCursor::DrawTargets(volatile uint16_t* pixels, int width, int height) noexcept {
    for (unsigned i = 0; i < kTargetCount; ++i) {
        const auto target = TargetPoint(i, width, height);
        for (int offset = -kTargetHalf; offset <= kTargetHalf; ++offset) {
            const int x = target.x + offset;
            const int y = target.y + offset;
            if (x >= 0 && x < width) pixels[size_t(target.y) * width + x] = kTargetGray;
            if (y >= 0 && y < height) pixels[size_t(y) * width + target.x] = kTargetGray;
        }
    }
}

void TouchCursor::Hide() noexcept {
    if (previous_.right == previous_.left) return;
    for (int y = previous_.top; y < previous_.bottom; ++y) {
        for (int x = previous_.left; x < previous_.right; ++x) {
            pixels_[size_t(y) * width_ + x] = 0;
        }
    }
    previous_ = {};
    DrawTargets(pixels_, width_, height_);
}

void TouchCursor::PaintSpan(int y, int left, int right, uint16_t color) noexcept {
    auto* row = pixels_ + size_t(y) * width_;
    right = std::min(right, width_ - 1);
    for (int x = std::max(left, 0); x <= right; ++x)
        row[x] = color;
}

void TouchCursor::Show(ScreenPoint point, uint8_t pressure) noexcept {
    Hide();

    // The live sensor range is 1..255. Blend the diameter in tenths of a millimetre.
    const int level = std::max(1, int(pressure)) - 1;
    const int diameter = 100 + (100 * level + 127) / 254;
    const int rx = RadiusInPixels(diameter, width_, image_width_mm_);
    const int ry = RadiusInPixels(diameter, height_, image_height_mm_);
    const unsigned red = (31u * level + 127u) / 254u;
    const unsigned blue = 31u - red;
    const uint16_t color = uint16_t((red << 11) | blue);
    const uint16_t edge_color = uint16_t(((red / 2) << 11) | (blue / 2));

    const Ellipse outside{rx, ry};
    const Ellipse solid_outside{std::max(1, rx - 1), std::max(1, ry - 1)};
    const Ellipse solid_inside{std::max(0, rx - 3), std::max(0, ry - 3)};
    const Ellipse inside{std::max(0, rx - 4), std::max(0, ry - 4)};
    const int bounds_x = std::max(rx, kCrossHalf);
    const int bounds_y = std::max(ry, kCrossHalf);
    previous_ = {std::max(0, point.x - bounds_x),
                 std::max(0, point.y - bounds_y),
                 std::min(width_, point.x + bounds_x + 1),
                 std::min(height_, point.y + bounds_y + 1)};

    const auto draw_band = [&](int y, const Ellipse& outer, const Ellipse& inner, uint16_t ink) {
        const int dy = y - point.y;
        const int radius = outer.HalfSpan(dy);
        if (radius < 0) return;
        const int hole = inner.HalfSpan(dy);
        if (hole < 0) {
            PaintSpan(y, point.x - radius, point.x + radius, ink);
        } else {
            PaintSpan(y, point.x - radius, point.x - hole - 1, ink);
            PaintSpan(y, point.x + hole + 1, point.x + radius, ink);
        }
    };
    for (int y = previous_.top; y < previous_.bottom; ++y) {
        draw_band(y, outside, inside, edge_color);
        draw_band(y, solid_outside, solid_inside, color);
    }

    for (int y = std::max(0, point.y - kCrossHalf); y < height_ && y <= point.y + kCrossHalf; ++y) {
        pixels_[size_t(y) * width_ + point.x] = kGreen;
    }
    PaintSpan(point.y, point.x - kCrossHalf, point.x + kCrossHalf, kGreen);
}

}  // namespace hdmi_touch
