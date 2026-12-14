#include "MouseUi.hpp"

#include <algorithm>
#include <cstdio>

namespace hdmi_mouse {
namespace {

constexpr uint16_t Rgb565(uint8_t r, uint8_t g, uint8_t b) noexcept {
    return static_cast<uint16_t>(((uint16_t(r & 0xF8u)) << 8) | ((uint16_t(g & 0xFCu)) << 3) |
                                 (uint16_t(b) >> 3));
}

constexpr uint16_t kBgColor = Rgb565(18, 22, 30);
constexpr uint16_t kTopBarBg = Rgb565(28, 34, 46);
constexpr uint16_t kBorderMuted = Rgb565(64, 76, 98);
constexpr uint16_t kBorderHover = Rgb565(250, 230, 90);
constexpr uint16_t kBorderPressed = Rgb565(255, 255, 255);
constexpr uint16_t kTextLight = Rgb565(238, 242, 248);
constexpr uint16_t kTextMuted = Rgb565(150, 165, 190);
constexpr uint16_t kTextDark = Rgb565(12, 16, 22);

constexpr uint16_t kStatusWaitBg = Rgb565(130, 74, 18);
constexpr uint16_t kStatusOkBg = Rgb565(24, 122, 66);
constexpr uint16_t kBadgeIdleBg = Rgb565(42, 50, 66);
constexpr uint16_t kBadgeLeftBg = Rgb565(0, 175, 215);
constexpr uint16_t kBadgeMidBg = Rgb565(200, 80, 210);
constexpr uint16_t kBadgeRightBg = Rgb565(225, 130, 20);

constexpr uint16_t kBtnOffBg = Rgb565(36, 44, 60);
constexpr uint16_t kResetBg = Rgb565(138, 42, 46);
constexpr uint16_t kCanvasBg = Rgb565(10, 13, 18);
constexpr uint16_t kTrackBg = Rgb565(30, 38, 52);
constexpr uint16_t kTrackFill = Rgb565(40, 170, 235);
constexpr uint16_t kTrackThumb = Rgb565(245, 248, 255);
constexpr uint16_t kDrawLeftColor = Rgb565(56, 224, 245);
constexpr uint16_t kDrawRightColor = Rgb565(255, 210, 56);

struct AccentPalette {
    uint16_t fill;
    const char* name;
};

constexpr AccentPalette kAccents[] = {
    {Rgb565(36, 128, 225), "BLUE"},
    {Rgb565(34, 166, 92), "GREEN"},
    {Rgb565(224, 128, 24), "AMBER"},
    {Rgb565(168, 72, 210), "VIOLET"},
    {Rgb565(22, 176, 182), "CYAN"},
};
constexpr unsigned kAccentCount = sizeof(kAccents) / sizeof(kAccents[0]);

constexpr int kWheelVisualLimit = 20;
constexpr int kMinBrushRadius = 1;
constexpr int kMaxBrushRadius = 5;

// 12x16 arrow cursor mask: 0 = transparent, 1 = black outline, 2 = dynamic fill.
constexpr uint8_t kCursorSprite[MouseUi::kCursorH][MouseUi::kCursorW] = {
    {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, 2, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, 2, 2, 2, 1, 0, 0, 0, 0, 0, 0, 0},
    {1, 2, 2, 2, 2, 1, 0, 0, 0, 0, 0, 0},
    {1, 2, 2, 2, 2, 2, 1, 0, 0, 0, 0, 0},
    {1, 2, 2, 2, 2, 2, 2, 1, 0, 0, 0, 0},
    {1, 2, 2, 2, 2, 2, 2, 2, 1, 0, 0, 0},
    {1, 2, 2, 2, 2, 2, 2, 2, 2, 1, 0, 0},
    {1, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 0},
    {1, 2, 2, 1, 2, 2, 1, 0, 0, 0, 0, 0},
    {1, 2, 1, 0, 1, 2, 2, 1, 0, 0, 0, 0},
    {1, 1, 0, 0, 1, 2, 2, 1, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 1, 2, 2, 1, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0},
};

struct Glyph5x7 {
    char ch;
    uint8_t rows[7];  // Lower 5 bits, bit 4 is leftmost pixel.
};

constexpr Glyph5x7 kFont[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F}},
    {'3', {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
    {'D', {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'J', {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
    {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}},
    {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}},
    {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}},
    {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
    {':', {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00}},
    {'+', {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'#', {0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A}},
    {'/', {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10}},
    {'(', {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}},
    {')', {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}},
    {',', {0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x08}},
    {'=', {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00}},
};

const uint8_t* LookupGlyph(char c) noexcept {
    if (c >= 'a' && c <= 'z') {
        c = static_cast<char>(c - 'a' + 'A');
    }
    for (const auto& entry : kFont) {
        if (entry.ch == c) return entry.rows;
    }
    return kFont[0].rows;
}

int TextWidthPx(const char* text, int scale) noexcept {
    int count = 0;
    while (text[count] != '\0') ++count;
    if (count == 0) return 0;
    return (count * 6 - 1) * scale;
}

int Clamp(int value, int lo, int hi) noexcept {
    return std::max(lo, std::min(value, hi));
}

}  // namespace

MouseUi::MouseUi(volatile uint16_t* pixels, int width, int height) noexcept
    : pixels_(pixels),
      width_(width),
      height_(height),
      cursor_x_(width / 2),
      cursor_y_(height / 2) {
    ComputeLayout();
}

void MouseUi::ComputeLayout() noexcept {
    const int margin = std::max(12, width_ / 40);
    const int top_h = std::max(46, height_ / 11);
    top_bar_ = {0, 0, width_, top_h};

    const int pill_h = top_h - 14;
    const int pill_y = 7;
    const int badge_w = 34;
    const int badge_gap = 6;
    const int coord_w = 190;
    const int right_block_w = coord_w + 12 + 3 * badge_w + 2 * badge_gap;

    status_pill_ = {margin, pill_y, std::max(180, width_ - 2 * margin - right_block_w - 14),
                    pill_h};

    int rx = width_ - margin - coord_w;
    coord_box_ = {rx, pill_y, coord_w, pill_h};
    rx -= 12 + 3 * badge_w + 2 * badge_gap;
    for (int i = 0; i < 3; ++i) {
        lrm_badges_[i] = {rx + i * (badge_w + badge_gap), pill_y, badge_w, pill_h};
    }

    const int btn_y = top_h + margin;
    const int btn_h = std::max(64, height_ / 7);
    const int btn_gap = margin;
    const int btn_w = (width_ - 2 * margin - int(kButtonCount - 1) * btn_gap) / int(kButtonCount);

    constexpr const char* kLabels[kButtonCount] = {"BTN 1", "BTN 2", "BTN 3", "RESET"};
    for (unsigned i = 0; i < kButtonCount; ++i) {
        buttons_[i] = {};
        buttons_[i].rect = {margin + int(i) * (btn_w + btn_gap), btn_y, btn_w, btn_h};
        buttons_[i].label = kLabels[i];
        buttons_[i].toggleable = (i != kResetButtonIndex);
        buttons_[i].color_index = static_cast<uint8_t>(i % kAccentCount);
    }

    const int wheel_h = std::max(54, height_ / 10);
    wheel_panel_ = {margin, height_ - margin - wheel_h, width_ - 2 * margin, wheel_h};

    const int label_w = 240;
    const int track_x = wheel_panel_.x + label_w;
    const int track_w = std::max(120, wheel_panel_.w - label_w - 16);
    const int track_h = 20;
    wheel_track_ = {track_x, wheel_panel_.y + (wheel_panel_.h - track_h) / 2, track_w, track_h};

    const int canvas_y = btn_y + btn_h + margin;
    const int canvas_h = std::max(80, wheel_panel_.y - margin - canvas_y);
    canvas_ = {margin, canvas_y, width_ - 2 * margin, canvas_h};
    canvas_inner_ = {canvas_.x + 3, canvas_.y + 24, canvas_.w - 6, std::max(20, canvas_.h - 27)};
}

void MouseUi::FillRect(int x, int y, int w, int h, uint16_t color) noexcept {
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(width_, x + w);
    const int y1 = std::min(height_, y + h);
    if (x0 >= x1 || y0 >= y1) return;

    const uint32_t pair = uint32_t(color) | (uint32_t(color) << 16);
    for (int py = y0; py < y1; ++py) {
        volatile uint16_t* row = pixels_ + size_t(py) * size_t(width_);
        int px = x0;
        if ((reinterpret_cast<uintptr_t>(row + px) & 3u) != 0 && px < x1) {
            row[px++] = color;
        }
        auto* row32 = reinterpret_cast<volatile uint32_t*>(row + px);
        const int pairs = (x1 - px) / 2;
        for (int i = 0; i < pairs; ++i) {
            row32[i] = pair;
        }
        px += pairs * 2;
        if (px < x1) {
            row[px] = color;
        }
    }
}

void MouseUi::DrawRectBorder(const Rect& r, int thickness, uint16_t color) noexcept {
    if (thickness <= 0 || r.w <= 0 || r.h <= 0) return;
    FillRect(r.x, r.y, r.w, thickness, color);
    FillRect(r.x, r.y + r.h - thickness, r.w, thickness, color);
    FillRect(r.x, r.y + thickness, thickness, r.h - 2 * thickness, color);
    FillRect(r.x + r.w - thickness, r.y + thickness, thickness, r.h - 2 * thickness, color);
}

void MouseUi::DrawChar(int x, int y, char c, int scale, uint16_t fg, uint16_t bg) noexcept {
    const uint8_t* rows = LookupGlyph(c);
    for (int ry = 0; ry < 7; ++ry) {
        const uint8_t bits = rows[ry];
        for (int rx = 0; rx < 5; ++rx) {
            const uint16_t color = (bits & (1u << (4 - rx))) ? fg : bg;
            FillRect(x + rx * scale, y + ry * scale, scale, scale, color);
        }
    }
}

void MouseUi::DrawText(int x,
                       int y,
                       const char* text,
                       int scale,
                       uint16_t fg,
                       uint16_t bg) noexcept {
    int cx = x;
    while (*text != '\0') {
        DrawChar(cx, y, *text, scale, fg, bg);
        if (text[1] != '\0') {
            FillRect(cx + 5 * scale, y, scale, 7 * scale, bg);
        }
        cx += 6 * scale;
        ++text;
    }
}

void MouseUi::DrawTextCentered(const Rect& r,
                               const char* text,
                               int scale,
                               uint16_t fg,
                               uint16_t bg) noexcept {
    const int tw = TextWidthPx(text, scale);
    const int th = 7 * scale;
    const int tx = r.x + (r.w - tw) / 2;
    const int ty = r.y + (r.h - th) / 2;
    DrawText(tx, ty, text, scale, fg, bg);
}

void MouseUi::DrawInitialScene() noexcept {
    cursor_visible_ = false;
    FillRect(0, 0, width_, height_, kBgColor);
    DrawTopBar();
    for (unsigned i = 0; i < kButtonCount; ++i) {
        DrawButton(i, false, false);
    }
    DrawCanvasFrame(true);
    DrawWheelBar();
}

void MouseUi::DrawTopBar() noexcept {
    FillRect(top_bar_.x, top_bar_.y, top_bar_.w, top_bar_.h, kTopBarBg);
    FillRect(0, top_bar_.h - 2, width_, 2, kBorderMuted);
    DrawStatusPill();
    DrawHudIndicators();
    DrawCoordReadout();
}

void MouseUi::DrawStatusPill() noexcept {
    const uint16_t bg = usb_online_ ? kStatusOkBg : kStatusWaitBg;
    FillRect(status_pill_.x, status_pill_.y, status_pill_.w, status_pill_.h, bg);
    DrawRectBorder(status_pill_, 1, kTextLight);

    char msg[48]{};
    if (usb_online_) {
        std::snprintf(msg,
                      sizeof(msg),
                      "USB OK #%u %04X:%04X",
                      session_number_,
                      unsigned(device_vid_),
                      unsigned(device_pid_));
    } else {
        std::snprintf(msg, sizeof(msg), "WAITING USB MOUSE");
    }
    const int scale = (status_pill_.w >= 260) ? 2 : 1;
    DrawTextCentered(status_pill_, msg, scale, kTextLight, bg);
}

void MouseUi::DrawHudIndicators() noexcept {
    constexpr char kNames[3] = {'L', 'M', 'R'};
    constexpr uint8_t kMasks[3] = {0x01u, 0x04u, 0x02u};
    constexpr uint16_t kColors[3] = {kBadgeLeftBg, kBadgeMidBg, kBadgeRightBg};

    for (int i = 0; i < 3; ++i) {
        const bool active = usb_online_ && ((mouse_buttons_ & kMasks[i]) != 0);
        const uint16_t bg = active ? kColors[i] : kBadgeIdleBg;
        const uint16_t fg = active ? kTextDark : kTextMuted;
        FillRect(lrm_badges_[i].x, lrm_badges_[i].y, lrm_badges_[i].w, lrm_badges_[i].h, bg);
        DrawRectBorder(lrm_badges_[i], 1, active ? kTextLight : kBorderMuted);
        const char label[2] = {kNames[i], '\0'};
        DrawTextCentered(lrm_badges_[i], label, 2, fg, bg);
    }
}

void MouseUi::DrawCoordReadout() noexcept {
    FillRect(coord_box_.x, coord_box_.y, coord_box_.w, coord_box_.h, kBadgeIdleBg);
    DrawRectBorder(coord_box_, 1, kBorderMuted);
    char text[24]{};
    std::snprintf(text, sizeof(text), "X:%04d Y:%04d", cursor_x_, cursor_y_);
    DrawTextCentered(coord_box_, text, 2, kTextLight, kBadgeIdleBg);
}

void MouseUi::DrawButton(unsigned index, bool hovered, bool pressed) noexcept {
    const auto& btn = buttons_[index];
    uint16_t bg = kBtnOffBg;
    if (!btn.toggleable) {
        bg = kResetBg;
    } else if (btn.active) {
        bg = kAccents[btn.color_index % kAccentCount].fill;
    }

    FillRect(btn.rect.x, btn.rect.y, btn.rect.w, btn.rect.h, bg);
    DrawButtonBorder(index, hovered, pressed);

    const Rect top_half{btn.rect.x, btn.rect.y + 6, btn.rect.w, btn.rect.h / 2 - 4};
    const Rect bot_half{btn.rect.x, btn.rect.y + btn.rect.h / 2, btn.rect.w, btn.rect.h / 2 - 6};
    DrawTextCentered(top_half, btn.label, 2, kTextLight, bg);

    char sub[24]{};
    if (!btn.toggleable) {
        std::snprintf(sub, sizeof(sub), "CLEAR ALL");
    } else {
        std::snprintf(sub,
                      sizeof(sub),
                      "%s #%lu",
                      btn.active ? "ON" : "OFF",
                      static_cast<unsigned long>(btn.clicks));
    }
    DrawTextCentered(bot_half, sub, 2, btn.active ? kTextDark : kTextMuted, bg);
}

void MouseUi::DrawButtonBorder(unsigned index, bool hovered, bool pressed) noexcept {
    const auto& btn = buttons_[index];
    const uint16_t border = pressed ? kBorderPressed : (hovered ? kBorderHover : kBorderMuted);
    DrawRectBorder(btn.rect, 3, border);
}

void MouseUi::DrawCanvasFrame(bool clear_interior) noexcept {
    if (clear_interior) {
        FillRect(canvas_.x, canvas_.y, canvas_.w, canvas_.h, kCanvasBg);
    }
    FillRect(canvas_.x, canvas_.y, canvas_.w, 22, kTopBarBg);
    DrawRectBorder(canvas_, 2, kBorderMuted);

    char header[64]{};
    std::snprintf(header,
                  sizeof(header),
                  "DRAW PAD  L:CYAN  R:YELLOW  M:CENTER  WHEEL:BRUSH=%d",
                  brush_radius_);
    DrawText(canvas_.x + 10, canvas_.y + 7, header, 1, kTextMuted, kTopBarBg);
}

void MouseUi::DrawWheelBar() noexcept {
    FillRect(wheel_panel_.x, wheel_panel_.y, wheel_panel_.w, wheel_panel_.h, kTopBarBg);
    DrawRectBorder(wheel_panel_, 2, kBorderMuted);

    char label[28]{};
    std::snprintf(label, sizeof(label), "WHEEL:%+4ld", static_cast<long>(wheel_total_));
    const Rect label_box{wheel_panel_.x + 10, wheel_panel_.y, 210, wheel_panel_.h};
    DrawTextCentered(label_box, label, 2, kTextLight, kTopBarBg);

    FillRect(wheel_track_.x, wheel_track_.y, wheel_track_.w, wheel_track_.h, kTrackBg);
    DrawRectBorder(wheel_track_, 1, kBorderMuted);

    const int clamped = Clamp(int(wheel_total_), -kWheelVisualLimit, kWheelVisualLimit);
    const int center_x = wheel_track_.x + wheel_track_.w / 2;
    const int usable_half = (wheel_track_.w - 12) / 2;
    const int thumb_x = center_x + (clamped * usable_half) / kWheelVisualLimit;

    // Fill from center to thumb.
    if (thumb_x > center_x) {
        FillRect(center_x, wheel_track_.y + 3, thumb_x - center_x, wheel_track_.h - 6, kTrackFill);
    } else if (thumb_x < center_x) {
        FillRect(thumb_x, wheel_track_.y + 3, center_x - thumb_x, wheel_track_.h - 6, kTrackFill);
    }
    // Center tick and thumb.
    FillRect(center_x - 1, wheel_track_.y - 3, 2, wheel_track_.h + 6, kTextMuted);
    FillRect(thumb_x - 4, wheel_track_.y + 1, 8, wheel_track_.h - 2, kTrackThumb);
}

void MouseUi::PaintBrushDot(int cx, int cy, int radius, uint16_t color) noexcept {
    const int x0 = std::max(canvas_inner_.x, cx - radius);
    const int y0 = std::max(canvas_inner_.y, cy - radius);
    const int x1 = std::min(canvas_inner_.x + canvas_inner_.w, cx + radius + 1);
    const int y1 = std::min(canvas_inner_.y + canvas_inner_.h, cy + radius + 1);
    if (x0 >= x1 || y0 >= y1) return;
    FillRect(x0, y0, x1 - x0, y1 - y0, color);
}

void MouseUi::PaintBrushStroke(int x0,
                               int y0,
                               int x1,
                               int y1,
                               int radius,
                               uint16_t color) noexcept {
    int dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1);
    int dy = (y1 >= y0) ? (y1 - y0) : (y0 - y1);
    const int sx = (x0 < x1) ? 1 : -1;
    const int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;

    for (;;) {
        PaintBrushDot(x0, y0, radius, color);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 > -dy) {
            err -= dy;
            x0 += sx;
        }
        if (e2 < dx) {
            err += dx;
            y0 += sy;
        }
    }
}

uint16_t MouseUi::CursorFillColor() const noexcept {
    if (mouse_buttons_ & 0x01u) return kBadgeLeftBg;
    if (mouse_buttons_ & 0x02u) return kBadgeRightBg;
    if (mouse_buttons_ & 0x04u) return kBadgeMidBg;
    return kTextLight;
}

void MouseUi::HideCursor() noexcept {
    if (!cursor_visible_) return;
    for (int ry = 0; ry < saved_h_; ++ry) {
        volatile uint16_t* row = pixels_ + size_t(saved_y_ + ry) * size_t(width_) + saved_x_;
        const uint16_t* src = saved_bg_ + ry * kCursorW;
        for (int rx = 0; rx < saved_w_; ++rx) {
            row[rx] = src[rx];
        }
    }
    cursor_visible_ = false;
}

void MouseUi::ShowCursor() noexcept {
    if (!usb_online_) return;
    if (cursor_visible_) HideCursor();

    saved_x_ = Clamp(cursor_x_, 0, width_ - 1);
    saved_y_ = Clamp(cursor_y_, 0, height_ - 1);
    saved_w_ = std::min(kCursorW, width_ - saved_x_);
    saved_h_ = std::min(kCursorH, height_ - saved_y_);

    const uint16_t fill = CursorFillColor();
    for (int ry = 0; ry < saved_h_; ++ry) {
        volatile uint16_t* row = pixels_ + size_t(saved_y_ + ry) * size_t(width_) + saved_x_;
        uint16_t* dst = saved_bg_ + ry * kCursorW;
        for (int rx = 0; rx < saved_w_; ++rx) {
            dst[rx] = row[rx];
            const uint8_t px = kCursorSprite[ry][rx];
            if (px == 1) {
                row[rx] = 0x0000;
            } else if (px == 2) {
                row[rx] = fill;
            }
        }
    }
    cursor_visible_ = true;
}

int MouseUi::HitTestButton(int px, int py) const noexcept {
    for (unsigned i = 0; i < kButtonCount; ++i) {
        if (buttons_[i].rect.Contains(px, py)) return int(i);
    }
    return -1;
}

void MouseUi::SetUsbOnline(bool online,
                           unsigned session_number,
                           uint16_t vid,
                           uint16_t pid) noexcept {
    HideCursor();
    usb_online_ = online;
    session_number_ = session_number;
    device_vid_ = vid;
    device_pid_ = pid;
    mouse_buttons_ = 0;

    if (!online && hovered_button_ >= 0) {
        DrawButtonBorder(unsigned(hovered_button_), false, false);
        hovered_button_ = -1;
    }

    DrawStatusPill();
    DrawHudIndicators();
    if (online) {
        hovered_button_ = HitTestButton(cursor_x_, cursor_y_);
        if (hovered_button_ >= 0) {
            DrawButtonBorder(unsigned(hovered_button_), true, false);
        }
        DrawCoordReadout();
        ShowCursor();
    }
}

UiAction MouseUi::OnMouseInput(int8_t dx, int8_t dy, int8_t wheel, uint8_t buttons) noexcept {
    UiAction action{};
    if (!usb_online_) return action;

    const int prev_x = cursor_x_;
    const int prev_y = cursor_y_;
    const uint8_t prev_buttons = mouse_buttons_;

    cursor_x_ = Clamp(cursor_x_ + int(dx), 0, width_ - 1);
    cursor_y_ = Clamp(cursor_y_ + int(dy), 0, height_ - 1);
    mouse_buttons_ = buttons;

    const bool moved = (cursor_x_ != prev_x) || (cursor_y_ != prev_y);
    const uint8_t changed = static_cast<uint8_t>(prev_buttons ^ buttons);
    const uint8_t pressed = static_cast<uint8_t>(changed & buttons);

    HideCursor();

    if (pressed & 0x04u) {
        cursor_x_ = width_ / 2;
        cursor_y_ = height_ / 2;
        action.kind = ActionKind::kCentered;
    }

    const int new_hover = HitTestButton(cursor_x_, cursor_y_);
    const bool left_held = (buttons & 0x01u) != 0;
    if (new_hover != hovered_button_) {
        if (hovered_button_ >= 0) {
            DrawButtonBorder(unsigned(hovered_button_), false, false);
        }
        hovered_button_ = new_hover;
        if (hovered_button_ >= 0) {
            DrawButtonBorder(unsigned(hovered_button_), true, left_held);
        }
    } else if (hovered_button_ >= 0 && (changed & 0x01u)) {
        DrawButtonBorder(unsigned(hovered_button_), true, left_held);
    }

    if (hovered_button_ >= 0 && (pressed & 0x01u)) {
        const unsigned idx = unsigned(hovered_button_);
        if (!buttons_[idx].toggleable) {
            for (unsigned i = 0; i < kButtonCount; ++i) {
                if (buttons_[i].toggleable) {
                    buttons_[i].active = false;
                    buttons_[i].clicks = 0;
                    DrawButton(i, false, false);
                }
            }
            wheel_total_ = 0;
            brush_radius_ = 2;
            DrawCanvasFrame(true);
            DrawWheelBar();
            DrawButton(idx, true, true);
            action.kind = ActionKind::kResetAll;
            action.button_index = idx;
        } else {
            buttons_[idx].active = !buttons_[idx].active;
            ++buttons_[idx].clicks;
            DrawButton(idx, true, true);
            action.kind = ActionKind::kButtonToggled;
            action.button_index = idx;
            action.button_on = buttons_[idx].active;
            action.clicks = buttons_[idx].clicks;
            action.color_name = kAccents[buttons_[idx].color_index % kAccentCount].name;
        }
    } else if (hovered_button_ >= 0 && (pressed & 0x02u)) {
        const unsigned idx = unsigned(hovered_button_);
        if (buttons_[idx].toggleable) {
            buttons_[idx].color_index =
                static_cast<uint8_t>((buttons_[idx].color_index + 1u) % kAccentCount);
            buttons_[idx].active = true;
            DrawButton(idx, true, false);
            action.kind = ActionKind::kButtonColorCycled;
            action.button_index = idx;
            action.button_on = true;
            action.clicks = buttons_[idx].clicks;
            action.color_name = kAccents[buttons_[idx].color_index].name;
        }
    }

    if (wheel != 0) {
        wheel_total_ += wheel;
        const int next_brush = Clamp(brush_radius_ + (wheel > 0 ? 1 : -1),
                                     kMinBrushRadius,
                                     kMaxBrushRadius);
        if (next_brush != brush_radius_) {
            brush_radius_ = next_brush;
            DrawCanvasFrame(false);
        }
        DrawWheelBar();
    }

    // Draw on canvas when LMB or RMB is held inside the interior pad.
    if (canvas_inner_.Contains(cursor_x_, cursor_y_) && (buttons & 0x03u) != 0) {
        const uint16_t ink = (buttons & 0x01u) ? kDrawLeftColor : kDrawRightColor;
        if (moved && canvas_inner_.Contains(prev_x, prev_y) && (prev_buttons & 0x03u) != 0) {
            PaintBrushStroke(prev_x, prev_y, cursor_x_, cursor_y_, brush_radius_, ink);
        } else {
            PaintBrushDot(cursor_x_, cursor_y_, brush_radius_, ink);
        }
    }

    if (changed != 0) {
        DrawHudIndicators();
    }
    if (moved || action.kind == ActionKind::kCentered) {
        DrawCoordReadout();
    }

    ShowCursor();
    return action;
}

}  // namespace hdmi_mouse
