#ifndef AM335X_HAL_VIDEO_EDID_REPORT_HPP
#define AM335X_HAL_VIDEO_EDID_REPORT_HPP

#include "Edid.hpp"

namespace HAL::VIDEO
{
    // Each line is NUL-terminated and valid only during the callback.
    class EdidReport
    {
    public:
        using WriteLine = void (*)(void*, const char*) noexcept;

        EdidReport(WriteLine write, void* context = nullptr) noexcept : m_write(write), m_context(context) {}
        void display(const Edid::DisplayInfo& info) const noexcept;
        void extension(unsigned number, const Edid::Extension& view) const noexcept;

    private:
        void line(const char* format, ...) const noexcept __attribute__((format(printf, 2, 3)));
        void timing(const Edid::DetailedTiming& detail) const noexcept;
        void data_block(const Edid::CtaDataBlock& data) const noexcept;
        void audio(const Edid::AudioCode& code) const noexcept;
        void extended(const Edid::CtaDataBlock& data) const noexcept;
        void payload(const Edid::CtaDataBlock& data) const noexcept;
        WriteLine m_write;
        void* m_context;
    };
}

#endif
