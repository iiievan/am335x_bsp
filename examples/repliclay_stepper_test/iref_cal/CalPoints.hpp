#pragma once

#include <cstdint>
#include <cstring>

namespace IrefCal {
inline constexpr uint16_t points[] = {0, 64, 128, 165, 256, 332, 512, 1024};
constexpr bool Allowed(uint16_t ticks) noexcept {
    for (auto v : points) if (ticks == v) return true;
    return false;
}

// Decimal counts only. Reject partial numbers, suffixes and overflow.
inline bool Parse(const char* line, uint16_t& ticks) noexcept {
    if (std::strncmp(line, "cal ", 4) != 0) return false;
    const char* p = line + 4;
    if (!*p) return false;
    unsigned n = 0;
    for (; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
        n = n * 10u + unsigned(*p - '0');
        if (n > 1024u) return false;
    }
    if (!Allowed(static_cast<uint16_t>(n))) return false;
    ticks = static_cast<uint16_t>(n);
    return true;
}
}  // namespace IrefCal
