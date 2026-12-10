#pragma once

namespace Boot {
// Jumps to the application on success. Returns to the bootloader on failure.
void start_from_sd() noexcept;
}  // namespace Boot
