#ifndef AM335X_EXAMPLES_HDMI_DISPLAY_HPP_
#define AM335X_EXAMPLES_HDMI_DISPLAY_HPP_

#include <cstddef>

#include "hal/video/VideoMode.hpp"

namespace EXAMPLES {

using PaintFrame = void(const HAL::VIDEO::Mode&, uint16_t*) noexcept;
enum class HdmiAttachWait { kFiveSeconds, kUntilConnected };

// The framebuffer must stay alive and DMA-visible after this returns.
[[nodiscard]] bool StartHdmiDisplay(const char* tag,
                                    uint16_t* framebuffer,
                                    size_t capacity,
                                    PaintFrame& paint,
                                    HAL::VIDEO::Mode& active_mode,
                                    bool dump_edid_hex,
                                    HdmiAttachWait wait = HdmiAttachWait::kFiveSeconds) noexcept;

}  // namespace EXAMPLES

#endif  // AM335X_EXAMPLES_HDMI_DISPLAY_HPP_
