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
constexpr uint16_t kLogStripBg = Rgb565(16, 21, 30);
constexpr uint16_t kBorderMuted = Rgb565(64, 76, 98);
constexpr uint16_t kBorderHover = Rgb565(250, 230, 90);
constexpr uint16_t kBorderPressed = Rgb565(255, 255, 255);
constexpr uint16_t kTextLight = Rgb565(238, 242, 248);
constexpr uint16_t kTextMuted = Rgb565(150, 165, 190);
constexpr uint16_t kTextDark = Rgb565(12, 16, 22);

constexpr uint16_t kLogInfoBright = Rgb565(150, 224, 245);
constexpr uint16_t kLogInfoDim = Rgb565(108, 134, 158);
constexpr uint16_t kLogWarnBright = Rgb565(250, 200, 72);
constexpr uint16_t kLogWarnDim = Rgb565(170, 136, 56);
constexpr uint16_t kLogErrBright = Rgb565(252, 108, 108);
constexpr uint16_t kLogErrDim = Rgb565(178, 78, 78);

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
constexpr int kWheelThumbHalf = 4;
constexpr int kMinBrushRadius = 1;
constexpr int kMaxBrushRadius = 5;
constexpr int kCanvasTitleH = 18;
constexpr int kCanvasLogStripH = 24;
constexpr int kCanvasHeaderTotalH = kCanvasTitleH + 1 + kCanvasLogStripH + 1;
constexpr char kCanvasHeaderPrefix[] = "DRAW PAD  L:CYAN  R:YELLOW  M:CENTER  WHEEL:BRUSH=";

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
    {';', {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x08}},
    {'+', {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'_', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F}},
    {'#', {0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A}},
    {'/', {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10}},
    {'(', {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}},
    {')', {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}},
    {'[', {0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E}},
    {']', {0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E}},
    {'<', {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02}},
    {'>', {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}},
    {',', {0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x08}},
    {'=', {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00}},
    {'!', {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04}},
    {'?', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04}},
    {'%', {0x19, 0x19, 0x02, 0x04, 0x08, 0x13, 0x13}},
    {'*', {0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00}},
    {'|', {0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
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

uint16_t LogLevelColor(log_level_t level, bool newest) noexcept {
    switch (level) {
        case LOG_LEVEL_ERROR:
            return newest ? kLogErrBright : kLogErrDim;
        case LOG_LEVEL_WARN:
            return newest ? kLogWarnBright : kLogWarnDim;
        default:
            return newest ? kLogInfoBright : kLogInfoDim;
    }
}

}  // namespace

MouseUi::MouseUi(volatile uint16_t* pixels,
                 int width,
                 int height,
                 const char* build_badge) noexcept
    : pixels_(pixels),
      width_(width),
      height_(height),
      build_badge_(build_badge != nullptr ? build_badge : ""),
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

    status_pill_ = {margin,
                    pill_y,
                    std::max(180, width_ - 2 * margin - right_block_w - 14),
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
    wheel_label_box_ = {wheel_panel_.x + 10, wheel_panel_.y + 4, 210, wheel_panel_.h - 8};
    const int track_x = wheel_panel_.x + label_w;
    const int track_w = std::max(120, wheel_panel_.w - label_w - 16);
    const int track_h = 20;
    wheel_track_ = {track_x, wheel_panel_.y + (wheel_panel_.h - track_h) / 2, track_w, track_h};
    wheel_track_inner_ = {wheel_track_.x + 1,
                          wheel_track_.y + 1,
                          wheel_track_.w - 2,
                          wheel_track_.h - 2};

    const int canvas_y = btn_y + btn_h + margin;
    const int canvas_h = std::max(100, wheel_panel_.y - margin - canvas_y);
    canvas_ = {margin, canvas_y, width_ - 2 * margin, canvas_h};
    log_strip_ = {canvas_.x + 2, canvas_.y + kCanvasTitleH + 1, canvas_.w - 4, kCanvasLogStripH};
    canvas_inner_ = {canvas_.x + 3,
                     canvas_.y + kCanvasHeaderTotalH + 1,
                     canvas_.w - 6,
                     std::max(20, canvas_.h - kCanvasHeaderTotalH - 4)};

    const int prefix_len = int(sizeof(kCanvasHeaderPrefix) - 1);
    canvas_brush_digit_x_ = canvas_.x + 10 + prefix_len * 6;
    canvas_brush_digit_y_ = canvas_.y + 6;

    const int usable_log_w = std::max(0, log_strip_.w - 16);
    log_max_chars_ = std::min(kMaxLogCols, size_t(usable_log_w / 6));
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
    if (scale <= 0) return;
    const uint8_t* rows = LookupGlyph(c);
    for (int ry = 0; ry < 7; ++ry) {
        const uint8_t bits = rows[ry];
        for (int sy = 0; sy < scale; ++sy) {
            const int py = y + ry * scale + sy;
            if (py < 0 || py >= height_) continue;
            volatile uint16_t* row = pixels_ + size_t(py) * size_t(width_);
            for (int rx = 0; rx < 5; ++rx) {
                const uint16_t color = (bits & (1u << (4 - rx))) ? fg : bg;
                const int px0 = x + rx * scale;
                for (int sx = 0; sx < scale; ++sx) {
                    const int px = px0 + sx;
                    if (px >= 0 && px < width_) row[px] = color;
                }
            }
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

void MouseUi::DrawTextDiff(int x,
                           int y,
                           const char* text,
                           char* cached,
                           size_t cached_capacity,
                           int scale,
                           uint16_t fg,
                           uint16_t bg,
                           bool force_redraw) noexcept {
    size_t i = 0;
    for (; text[i] != '\0' && i + 1 < cached_capacity; ++i) {
        if (force_redraw || cached[i] != text[i]) {
            DrawChar(x + int(i) * 6 * scale, y, text[i], scale, fg, bg);
            cached[i] = text[i];
        }
    }
    for (size_t j = i; cached[j] != '\0' && j + 1 < cached_capacity; ++j) {
        DrawChar(x + int(j) * 6 * scale, y, ' ', scale, fg, bg);
        cached[j] = '\0';
    }
    if (i < cached_capacity) {
        cached[i] = '\0';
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
    last_coord_text_[0] = '\0';
    last_wheel_text_[0] = '\0';
    last_wheel_thumb_x_ = -1;
    drawn_hud_mask_ = 0xFFu;
    for (size_t i = 0; i < kLogLineCount; ++i) {
        last_log_text_[i][0] = '\0';
        last_log_color_[i] = 0;
    }

    FillRect(0, 0, width_, height_, kBgColor);
    DrawTopBar();
    for (unsigned i = 0; i < kButtonCount; ++i) {
        DrawButton(i, false, false);
    }
    DrawCanvasFrame(true, true);
    DrawWheelPanelFrame();
    UpdateWheelReadout(true);
    UpdateWheelTrack(true);
}

void MouseUi::DrawTopBar() noexcept {
    FillRect(top_bar_.x, top_bar_.y, top_bar_.w, top_bar_.h, kTopBarBg);
    FillRect(0, top_bar_.h - 2, width_, 2, kBorderMuted);
    DrawStatusPill();
    DrawHudIndicators(true);
    DrawCoordReadout(true);
}

void MouseUi::DrawStatusPill() noexcept {
    HideCursorIfIntersects(status_pill_);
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

void MouseUi::DrawHudBadge(int index) noexcept {
    constexpr char kNames[3] = {'L', 'M', 'R'};
    constexpr uint8_t kMasks[3] = {0x01u, 0x04u, 0x02u};
    constexpr uint16_t kColors[3] = {kBadgeLeftBg, kBadgeMidBg, kBadgeRightBg};

    HideCursorIfIntersects(lrm_badges_[index]);
    const bool active = usb_online_ && ((mouse_buttons_ & kMasks[index]) != 0);
    const uint16_t bg = active ? kColors[index] : kBadgeIdleBg;
    const uint16_t fg = active ? kTextDark : kTextMuted;
    FillRect(lrm_badges_[index].x, lrm_badges_[index].y, lrm_badges_[index].w,
             lrm_badges_[index].h, bg);
    DrawRectBorder(lrm_badges_[index], 1, active ? kTextLight : kBorderMuted);
    const char label[2] = {kNames[index], '\0'};
    DrawTextCentered(lrm_badges_[index], label, 2, fg, bg);
}

void MouseUi::DrawHudIndicators(bool force_all) noexcept {
    constexpr uint8_t kMasks[3] = {0x01u, 0x04u, 0x02u};
    const uint8_t current_mask = usb_online_ ? static_cast<uint8_t>(mouse_buttons_ & 0x07u) : 0u;
    for (int i = 0; i < 3; ++i) {
        if (force_all || ((drawn_hud_mask_ ^ current_mask) & kMasks[i]) != 0) {
            DrawHudBadge(i);
        }
    }
    drawn_hud_mask_ = current_mask;
}

void MouseUi::DrawCoordReadout(bool force_frame) noexcept {
    HideCursorIfIntersects(coord_box_);
    if (force_frame) {
        FillRect(coord_box_.x, coord_box_.y, coord_box_.w, coord_box_.h, kBadgeIdleBg);
        DrawRectBorder(coord_box_, 1, kBorderMuted);
        last_coord_text_[0] = '\0';
    }

    char text[24]{};
    std::snprintf(text, sizeof(text), "X:%04d Y:%04d", cursor_x_, cursor_y_);
    constexpr int kScale = 2;
    const int tw = TextWidthPx(text, kScale);
    const int th = 7 * kScale;
    const int tx = coord_box_.x + (coord_box_.w - tw) / 2;
    const int ty = coord_box_.y + (coord_box_.h - th) / 2;
    DrawTextDiff(tx, ty, text, last_coord_text_, sizeof(last_coord_text_), kScale, kTextLight,
                 kBadgeIdleBg);
}

void MouseUi::DrawButton(unsigned index, bool hovered, bool pressed) noexcept {
    const auto& btn = buttons_[index];
    HideCursorIfIntersects(btn.rect);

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
    HideCursorIfIntersects(btn.rect);
    const uint16_t border = pressed ? kBorderPressed : (hovered ? kBorderHover : kBorderMuted);
    DrawRectBorder(btn.rect, 3, border);
}

void MouseUi::DrawCanvasFrame(bool clear_interior, bool clear_log_strip) noexcept {
    if (clear_interior) {
        HideCursorIfIntersects(canvas_inner_);
        FillRect(canvas_inner_.x - 1,
                 canvas_inner_.y - 1,
                 canvas_inner_.w + 2,
                 canvas_inner_.h + 2,
                 kCanvasBg);
    }

    const Rect title_rect{canvas_.x, canvas_.y, canvas_.w, kCanvasTitleH + 1};
    HideCursorIfIntersects(title_rect);
    FillRect(canvas_.x, canvas_.y, canvas_.w, kCanvasTitleH, kTopBarBg);
    FillRect(canvas_.x + 2, canvas_.y + kCanvasTitleH, canvas_.w - 4, 1, kBorderMuted);

    char header[64]{};
    std::snprintf(header, sizeof(header), "%s%d", kCanvasHeaderPrefix, brush_radius_);
    DrawText(canvas_.x + 10, canvas_.y + 6, header, 1, kTextMuted, kTopBarBg);

    if (build_badge_[0] != '\0') {
        const int badge_w = TextWidthPx(build_badge_, 1);
        const int badge_x = canvas_.x + canvas_.w - 10 - badge_w;
        if (badge_x > canvas_brush_digit_x_ + 16) {
            DrawText(badge_x, canvas_.y + 6, build_badge_, 1, kLogInfoBright, kTopBarBg);
        }
    }

    if (clear_log_strip) {
        HideCursorIfIntersects(log_strip_);
        FillRect(log_strip_.x, log_strip_.y, log_strip_.w, log_strip_.h, kLogStripBg);
        FillRect(canvas_.x + 2,
                 log_strip_.y + log_strip_.h,
                 canvas_.w - 4,
                 1,
                 kBorderMuted);
        for (size_t i = 0; i < kLogLineCount; ++i) {
            last_log_text_[i][0] = '\0';
            last_log_color_[i] = 0;
        }
    }

    DrawRectBorder(canvas_, 2, kBorderMuted);
}

void MouseUi::UpdateCanvasBrushDigit() noexcept {
    const Rect digit_rect{canvas_brush_digit_x_, canvas_brush_digit_y_, 6, 7};
    HideCursorIfIntersects(digit_rect);
    const char digit = static_cast<char>('0' + Clamp(brush_radius_, 0, 9));
    DrawChar(canvas_brush_digit_x_, canvas_brush_digit_y_, digit, 1, kTextMuted, kTopBarBg);
}

void MouseUi::UpdateLogLines(const ScreenLogLine (&lines)[kLogLineCount]) noexcept {
    if (log_max_chars_ == 0) return;

    const bool had_cursor = cursor_visible_;
    const int text_x = log_strip_.x + 8;
    const int row_y[kLogLineCount] = {log_strip_.y + 3, log_strip_.y + 14};

    bool any_drawn = false;
    for (size_t row = 0; row < kLogLineCount; ++row) {
        char clipped[kMaxLogCols + 1]{};
        size_t len = 0;
        while (len < log_max_chars_ && lines[row].text[len] != '\0') {
            clipped[len] = lines[row].text[len];
            ++len;
        }
        clipped[len] = '\0';

        const uint16_t color = LogLevelColor(lines[row].level, row + 1 == kLogLineCount);
        const bool color_changed = (last_log_color_[row] != color);

        bool text_changed = false;
        for (size_t i = 0; i <= len; ++i) {
            if (last_log_text_[row][i] != clipped[i]) {
                text_changed = true;
                break;
            }
        }
        if (!color_changed && !text_changed) continue;

        if (!any_drawn) {
            HideCursorIfIntersects(log_strip_);
            any_drawn = true;
        }
        DrawTextDiff(text_x,
                     row_y[row],
                     clipped,
                     last_log_text_[row],
                     sizeof(last_log_text_[row]),
                     1,
                     color,
                     kLogStripBg,
                     color_changed);
        last_log_color_[row] = color;
    }

    if (had_cursor && !cursor_visible_) {
        ShowCursor();
    }
}

void MouseUi::DrawWheelPanelFrame() noexcept {
    HideCursorIfIntersects(wheel_panel_);
    FillRect(wheel_panel_.x, wheel_panel_.y, wheel_panel_.w, wheel_panel_.h, kTopBarBg);
    DrawRectBorder(wheel_panel_, 2, kBorderMuted);
    DrawRectBorder(wheel_track_, 1, kBorderMuted);

    // Static center tick marks just above and below the track border.
    const int center_x = wheel_track_.x + wheel_track_.w / 2;
    FillRect(center_x - 1, wheel_track_.y - 3, 2, 3, kTextMuted);
    FillRect(center_x - 1, wheel_track_.y + wheel_track_.h, 2, 3, kTextMuted);
}

void MouseUi::UpdateWheelReadout(bool force_all) noexcept {
    HideCursorIfIntersects(wheel_label_box_);
    if (force_all) {
        last_wheel_text_[0] = '\0';
    }

    char label[28]{};
    std::snprintf(label, sizeof(label), "WHEEL:%+5ld", static_cast<long>(wheel_total_));
    constexpr int kScale = 2;
    const int th = 7 * kScale;
    const int tx = wheel_label_box_.x + 8;
    const int ty = wheel_label_box_.y + (wheel_label_box_.h - th) / 2;
    DrawTextDiff(tx, ty, label, last_wheel_text_, sizeof(last_wheel_text_), kScale, kTextLight,
                 kTopBarBg);
}

uint16_t MouseUi::WheelTrackColumnColor(int px, int py, int thumb_x) const noexcept {
    if (px >= (thumb_x - kWheelThumbHalf) && px < (thumb_x + kWheelThumbHalf)) {
        return kTrackThumb;
    }
    const int center_x = wheel_track_.x + wheel_track_.w / 2;
    if (px == center_x - 1 || px == center_x) {
        return kTextMuted;
    }
    const int fill_y0 = wheel_track_.y + 3;
    const int fill_y1 = wheel_track_.y + wheel_track_.h - 3;
    if (py >= fill_y0 && py < fill_y1) {
        const int fill_x0 = std::min(center_x, thumb_x);
        const int fill_x1 = std::max(center_x, thumb_x);
        if (px >= fill_x0 && px < fill_x1) {
            return kTrackFill;
        }
    }
    return kTrackBg;
}

void MouseUi::UpdateWheelTrack(bool force_all) noexcept {
    const int clamped = Clamp(int(wheel_total_), -kWheelVisualLimit, kWheelVisualLimit);
    const int center_x = wheel_track_.x + wheel_track_.w / 2;
    const int usable_half = (wheel_track_.w - 12) / 2;
    const int thumb_x = center_x + (clamped * usable_half) / kWheelVisualLimit;

    if (!force_all && last_wheel_thumb_x_ == thumb_x) {
        return;
    }

    const int inner_x0 = wheel_track_inner_.x;
    const int inner_x1 = wheel_track_inner_.x + wheel_track_inner_.w;
    const int inner_y0 = wheel_track_inner_.y;
    const int inner_y1 = wheel_track_inner_.y + wheel_track_inner_.h;

    int dirty_x0 = inner_x0;
    int dirty_x1 = inner_x1;
    if (!force_all && last_wheel_thumb_x_ >= 0) {
        const int lo = std::min(last_wheel_thumb_x_, thumb_x) - kWheelThumbHalf;
        const int hi = std::max(last_wheel_thumb_x_, thumb_x) + kWheelThumbHalf;
        dirty_x0 = std::max(inner_x0, lo);
        dirty_x1 = std::min(inner_x1, hi);
    }

    const Rect dirty_rect{dirty_x0, inner_y0, dirty_x1 - dirty_x0, inner_y1 - inner_y0};
    HideCursorIfIntersects(dirty_rect);

    // Single-pass pixel write: each pixel receives its final color directly without erase flicker.
    for (int py = inner_y0; py < inner_y1; ++py) {
        volatile uint16_t* row = pixels_ + size_t(py) * size_t(width_);
        for (int px = dirty_x0; px < dirty_x1; ++px) {
            row[px] = WheelTrackColumnColor(px, py, thumb_x);
        }
    }

    last_wheel_thumb_x_ = thumb_x;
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
    const int min_x = std::max(canvas_inner_.x, std::min(x0, x1) - radius);
    const int min_y = std::max(canvas_inner_.y, std::min(y0, y1) - radius);
    const int max_x = std::min(canvas_inner_.x + canvas_inner_.w, std::max(x0, x1) + radius + 1);
    const int max_y = std::min(canvas_inner_.y + canvas_inner_.h, std::max(y0, y1) + radius + 1);
    if (min_x >= max_x || min_y >= max_y) return;

    HideCursorIfIntersects(Rect{min_x, min_y, max_x - min_x, max_y - min_y});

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

bool MouseUi::CursorIntersects(const Rect& r) const noexcept {
    if (!cursor_visible_) return false;
    const Rect cursor_rect{saved_x_, saved_y_, saved_w_, saved_h_};
    return cursor_rect.Intersects(r);
}

void MouseUi::HideCursorIfIntersects(const Rect& r) noexcept {
    if (CursorIntersects(r)) {
        HideCursor();
    }
}

void MouseUi::HideCursor() noexcept {
    if (!cursor_visible_) return;
    for (int ry = 0; ry < saved_h_; ++ry) {
        volatile uint16_t* row = pixels_ + size_t(saved_y_ + ry) * size_t(width_) + saved_x_;
        const uint16_t* src = saved_bg_ + ry * kCursorW;
        for (int rx = 0; rx < saved_w_; ++rx) {
            if (kCursorSprite[ry][rx] != 0) {
                row[rx] = src[rx];
            }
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
    cursor_fill_ = CursorFillColor();

    for (int ry = 0; ry < saved_h_; ++ry) {
        volatile uint16_t* row = pixels_ + size_t(saved_y_ + ry) * size_t(width_) + saved_x_;
        uint16_t* dst = saved_bg_ + ry * kCursorW;
        for (int rx = 0; rx < saved_w_; ++rx) {
            dst[rx] = row[rx];
            const uint8_t px = kCursorSprite[ry][rx];
            if (px == 1) {
                row[rx] = 0x0000;
            } else if (px == 2) {
                row[rx] = cursor_fill_;
            }
        }
    }
    cursor_visible_ = true;
}

void MouseUi::UpdateCursor(int new_x, int new_y, uint16_t new_fill) noexcept {
    if (!usb_online_) return;
    if (!cursor_visible_) {
        ShowCursor();
        return;
    }

    const int nx = Clamp(new_x, 0, width_ - 1);
    const int ny = Clamp(new_y, 0, height_ - 1);
    if (nx == saved_x_ && ny == saved_y_ && new_fill == cursor_fill_) {
        return;
    }

    const int nw = std::min(kCursorW, width_ - nx);
    const int nh = std::min(kCursorH, height_ - ny);

    // 1. Capture clean background under the new cursor position (sourcing overlapped pixels
    //    from the previous save-under buffer instead of the old cursor pixels).
    uint16_t new_saved[kCursorW * kCursorH]{};
    for (int ry = 0; ry < nh; ++ry) {
        const int py = ny + ry;
        volatile uint16_t* row = pixels_ + size_t(py) * size_t(width_);
        uint16_t* dst = new_saved + ry * kCursorW;
        const bool y_in_old = (py >= saved_y_ && py < (saved_y_ + saved_h_));
        for (int rx = 0; rx < nw; ++rx) {
            const int px = nx + rx;
            if (y_in_old && px >= saved_x_ && px < (saved_x_ + saved_w_)) {
                dst[rx] = saved_bg_[(py - saved_y_) * kCursorW + (px - saved_x_)];
            } else {
                dst[rx] = row[px];
            }
        }
    }

    // 2. Draw the new cursor first so it is never absent from the scanout framebuffer.
    for (int ry = 0; ry < nh; ++ry) {
        volatile uint16_t* row = pixels_ + size_t(ny + ry) * size_t(width_) + nx;
        for (int rx = 0; rx < nw; ++rx) {
            const uint8_t px = kCursorSprite[ry][rx];
            if (px == 1) {
                row[rx] = 0x0000;
            } else if (px == 2) {
                row[rx] = new_fill;
            }
        }
    }

    // 3. Restore only the old cursor pixels not covered by the new cursor sprite.
    for (int ry = 0; ry < saved_h_; ++ry) {
        const int py = saved_y_ + ry;
        volatile uint16_t* row = pixels_ + size_t(py) * size_t(width_);
        const uint16_t* src = saved_bg_ + ry * kCursorW;
        const bool y_in_new = (py >= ny && py < (ny + nh));
        for (int rx = 0; rx < saved_w_; ++rx) {
            if (kCursorSprite[ry][rx] == 0) continue;
            const int px = saved_x_ + rx;
            if (y_in_new && px >= nx && px < (nx + nw) &&
                kCursorSprite[py - ny][px - nx] != 0) {
                continue;
            }
            row[px] = src[rx];
        }
    }

    saved_x_ = nx;
    saved_y_ = ny;
    saved_w_ = nw;
    saved_h_ = nh;
    cursor_fill_ = new_fill;
    for (int i = 0; i < kCursorW * kCursorH; ++i) {
        saved_bg_[i] = new_saved[i];
    }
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
    DrawHudIndicators(true);
    if (online) {
        hovered_button_ = HitTestButton(cursor_x_, cursor_y_);
        if (hovered_button_ >= 0) {
            DrawButtonBorder(unsigned(hovered_button_), true, false);
        }
        DrawCoordReadout(false);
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
            DrawCanvasFrame(true, false);
            UpdateWheelReadout(false);
            UpdateWheelTrack(false);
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
            UpdateCanvasBrushDigit();
        }
        UpdateWheelReadout(false);
        UpdateWheelTrack(false);
    }

    // Draw on canvas when LMB or RMB is held inside the interior pad.
    if (canvas_inner_.Contains(cursor_x_, cursor_y_) && (buttons & 0x03u) != 0) {
        const uint16_t ink = (buttons & 0x01u) ? kDrawLeftColor : kDrawRightColor;
        if (moved && canvas_inner_.Contains(prev_x, prev_y) && (prev_buttons & 0x03u) != 0) {
            PaintBrushStroke(prev_x, prev_y, cursor_x_, cursor_y_, brush_radius_, ink);
        } else {
            PaintBrushStroke(cursor_x_, cursor_y_, cursor_x_, cursor_y_, brush_radius_, ink);
        }
    }

    if (changed != 0) {
        DrawHudIndicators(false);
    }
    if (moved || action.kind == ActionKind::kCentered) {
        DrawCoordReadout(false);
    }

    UpdateCursor(cursor_x_, cursor_y_, CursorFillColor());
    return action;
}

}  // namespace hdmi_mouse
