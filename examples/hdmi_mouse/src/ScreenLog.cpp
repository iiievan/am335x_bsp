#include "ScreenLog.hpp"

#include <cstring>

#if defined(AM335X_FREERTOS)
#include "FreeRTOS.h"
#include "task.h"
extern "C" volatile uint32_t ulPortInterruptNesting;
#endif

namespace hdmi_mouse {
namespace {

bool IsExceptionMode() noexcept {
#if defined(__arm__)
    uint32_t cpsr = 0;
    __asm__ volatile("mrs %0, cpsr" : "=r"(cpsr));
    const uint32_t mode = cpsr & 0x1Fu;
    return mode == 0x11u || mode == 0x12u || mode == 0x17u || mode == 0x1Bu;
#else
    return false;
#endif
}

// Normalizes log.c output ("[   12.345]:\t[I][tag]:\tmsg\n") into compact ASCII
// suitable for the single-line 5x7 display font.
void CompactLogLine(const char* src, size_t size, char* dst, size_t capacity) noexcept {
    if (capacity == 0) return;

    size_t out = 0;
    bool in_bracket_time = false;
    bool seen_time_digit = false;
    bool prev_space = false;

    for (size_t i = 0; i < size && out + 1 < capacity; ++i) {
        char c = src[i];
        if (c == '\r' || c == '\n') continue;
        if (c == '\t') c = ' ';
        if (static_cast<unsigned char>(c) < 0x20u || static_cast<unsigned char>(c) > 0x7Eu) {
            c = ' ';
        }

        // Trim leading padding spaces inside the opening timestamp "[    0.123]".
        if (i == 0 && c == '[') {
            in_bracket_time = true;
            dst[out++] = c;
            prev_space = false;
            continue;
        }
        if (in_bracket_time) {
            if (c == ']') {
                in_bracket_time = false;
                dst[out++] = c;
                prev_space = false;
                continue;
            }
            if (c == ' ' && !seen_time_digit) {
                continue;
            }
            seen_time_digit = true;
            dst[out++] = c;
            prev_space = false;
            continue;
        }

        if (c == ' ') {
            if (prev_space || out == 0) continue;
            prev_space = true;
            dst[out++] = ' ';
        } else {
            prev_space = false;
            dst[out++] = c;
        }
    }

    while (out > 0 && dst[out - 1] == ' ') {
        --out;
    }
    dst[out] = '\0';
}

}  // namespace

ScreenLogSink::ScreenLogSink() noexcept
    : sink_{this, Dispatch},
      registered_(log_register_sink(&sink_) != 0) {}

ScreenLogSink::~ScreenLogSink() noexcept {
    if (registered_) {
        log_unregister_sink(&sink_);
    }
}

void ScreenLogSink::Dispatch(void* context, log_level_t level, const char* data, size_t size) {
    static_cast<ScreenLogSink*>(context)->Push(level, data, size);
}

void ScreenLogSink::Push(log_level_t level, const char* data, size_t size) noexcept {
    if (IsExceptionMode() || writing_ || data == nullptr || size == 0) return;
    if (level == LOG_LEVEL_NONE || level > LOG_LEVEL_INFO) return;
#if defined(AM335X_FREERTOS)
    if (ulPortInterruptNesting != 0u) return;
    const bool use_crit = (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING);
    if (use_crit) taskENTER_CRITICAL();
#endif

    writing_ = true;
    for (size_t i = 0; i + 1 < kVisibleLines; ++i) {
        lines_[i] = lines_[i + 1];
    }
    auto& newest = lines_[kVisibleLines - 1];
    newest.level = level;
    CompactLogLine(data, size, newest.text, sizeof(newest.text));
    ++sequence_;
    writing_ = false;

#if defined(AM335X_FREERTOS)
    if (use_crit) taskEXIT_CRITICAL();
#endif
}

uint32_t ScreenLogSink::Snapshot(ScreenLogLine (&out)[kVisibleLines]) const noexcept {
#if defined(AM335X_FREERTOS)
    const bool use_crit = (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING);
    if (use_crit) taskENTER_CRITICAL();
#endif
    for (size_t i = 0; i < kVisibleLines; ++i) {
        out[i] = lines_[i];
    }
    const uint32_t seq = sequence_;
#if defined(AM335X_FREERTOS)
    if (use_crit) taskEXIT_CRITICAL();
#endif
    return seq;
}

}  // namespace hdmi_mouse
