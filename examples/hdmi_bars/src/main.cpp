#include "BoardInit.hpp"
#include "HdmiDisplay.hpp"
#include "log/log.h"

namespace {
using namespace HAL::VIDEO;

constexpr char tag[] = "hdmi_bars";
alignas(64) uint16_t framebuffer[size_t(max_width) * max_height]
    __attribute__((section(".framebuffer")));

void draw_bars(const Mode& mode, uint16_t* framebuffer) noexcept {
    constexpr uint16_t bars[]{0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000};
    for (unsigned x = 0; x < mode.width; ++x)
        framebuffer[x] = bars[x * 8u / mode.width];
    for (unsigned y = 1; y < mode.height; ++y) {
        auto* line = framebuffer + size_t(y) * mode.width;
        for (unsigned x = 0; x < mode.width; ++x)
            line[x] = framebuffer[x];
    }
}
}  // namespace

int main() {
    if (!EXAMPLES::InitPioBoard(EXAMPLES::PioMemory::kFlatUncached)) return 1;
    LOG_I(tag, "BeagleBone Black HDMI color bars (DDR)");
    Mode mode{};
    if (!EXAMPLES::StartHdmiDisplay(tag,
                                    framebuffer,
                                    sizeof(framebuffer) / sizeof(framebuffer[0]),
                                    draw_bars,
                                    mode,
                                    AM335X_HDMI_EDID_HEX != 0)) {
        return 1;
    }
    LOG_I(tag, "HDMI video configured; check the panel for eight color bars");
    return 0;  // Shared runtime leaves DMA scanout running in its WFI loop.
}
