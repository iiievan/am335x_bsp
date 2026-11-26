#pragma once

#include <cstdint>

namespace Boot::Image
{
    // APP1 on disk, followed by the size and CRC-32 of the flat ARM image.
    constexpr uint32_t magic = 0x31505041u;
    constexpr uint32_t load_address = 0x80000000u;
    constexpr uint32_t max_size = 16u * 1024u * 1024u;

    struct Header
    {
        uint32_t magic;
        uint32_t size;
        uint32_t crc32;
    };

    static_assert(sizeof(Header) == 12u);

    inline bool valid_header(const Header& header, const uint32_t file_size) noexcept
    {
        return header.magic == magic && header.size >= 4u && header.size <= max_size &&
               file_size == sizeof(Header) + header.size;
    }

    inline uint32_t crc32(const volatile uint8_t* data, const uint32_t size) noexcept
    {
        uint32_t crc = 0xffffffffu;
        for (uint32_t offset = 0; offset < size; ++offset)
        {
            crc ^= data[offset];
            for (unsigned bit = 0; bit < 8u; ++bit)
                crc = (crc >> 1u) ^ ((0u - (crc & 1u)) & 0xedb88320u);
        }
        return ~crc;
    }
}
