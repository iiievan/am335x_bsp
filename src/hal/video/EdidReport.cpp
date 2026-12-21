#include "EdidReport.hpp"

#include <cstdarg>
#include <cstdio>

namespace HAL::VIDEO {
namespace {
const char* yes(bool value) noexcept {
    return value ? "yes" : "no";
}

const char* extension_name(unsigned tag) noexcept {
    switch (tag) {
        case 0x02:
            return "CTA-861";
        case 0x10:
            return "Video Timing Block";
        case 0x40:
            return "Display Information";
        case 0x50:
            return "Localized String";
        case 0x60:
            return "Display Transfer Characteristics";
        case 0x70:
            return "DisplayID";
        case 0xF0:
            return "Block Map";
        case 0xFF:
            return "Manufacturer-defined";
        default:
            return "Unknown";
    }
}

const char* common_video(unsigned vic) noexcept {
    switch (vic) {
        case 1:
            return "640x480p60";
        case 2:
        case 3:
            return "720x480p60";
        case 4:
            return "1280x720p60";
        case 5:
            return "1920x1080i60";
        case 6:
        case 7:
            return "720x480i60 (pixel repetition)";
        case 16:
        case 76:
            return "1920x1080p60";
        case 17:
        case 18:
            return "720x576p50";
        case 19:
            return "1280x720p50";
        case 20:
            return "1920x1080i50";
        case 21:
        case 22:
            return "720x576i50 (pixel repetition)";
        case 31:
        case 75:
            return "1920x1080p50";
        case 32:
        case 72:
            return "1920x1080p24";
        case 33:
        case 73:
            return "1920x1080p25";
        case 34:
        case 74:
            return "1920x1080p30";
        case 60:
        case 65:
            return "1280x720p24";
        case 61:
        case 66:
            return "1280x720p25";
        case 62:
        case 67:
            return "1280x720p30";
        case 63:
            return "1920x1080p120";
        case 64:
            return "1920x1080p100";
        case 68:
            return "1280x720p50";
        case 69:
            return "1280x720p60";
        case 93:
        case 103:
            return "3840x2160p24";
        case 94:
        case 104:
            return "3840x2160p25";
        case 95:
        case 105:
            return "3840x2160p30";
        case 96:
        case 106:
            return "3840x2160p50";
        case 97:
        case 107:
            return "3840x2160p60";
        case 98:
            return "4096x2160p24";
        case 99:
            return "4096x2160p25";
        case 100:
            return "4096x2160p30";
        case 101:
            return "4096x2160p50";
        case 102:
            return "4096x2160p60";
        case 117:
            return "3840x2160p100";
        case 118:
            return "3840x2160p120";
        default:
            return "";
    }
}
}  // namespace

void EdidReport::line(const char* format, ...) const noexcept {
    if (!m_write) return;
    char buffer[144];
    va_list args;
    va_start(args, format);
    const int size = std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    if (size >= 0) m_write(m_context, buffer);
}

void EdidReport::timing(const Edid::DetailedTiming& detail) const noexcept {
    const auto& mode = detail.mode;
    const unsigned total =
        unsigned(mode.h_total()) *
        (mode.v_total() * (detail.interlaced() ? 2u : 1u) + (detail.interlaced() ? 1u : 0u));
    if (!mode.clock_khz || !mode.width || !mode.height || !total) {
        line("  DTD: invalid dimensions or sync/blanking");
        return;
    }

    // Hz with two decimals. Interlaced DTD carries lines per field; report the field rate.
    const auto hz100 =
        (mode.clock_khz * (detail.interlaced() ? 200000ull : 100000ull) + total / 2) / total;
    line("  DTD %ux%u%s %lu.%02lu Hz%s, %lu kHz%s, BSP=%s",
         unsigned(mode.width),
         unsigned(mode.height) * (detail.interlaced() ? 2u : 1u),
         detail.interlaced() ? "i" : "p",
         static_cast<unsigned long>(hz100 / 100),
         static_cast<unsigned long>(hz100 % 100),
         detail.interlaced() ? " field rate" : "",
         static_cast<unsigned long>(mode.clock_khz),
         detail.preferred ? " preferred/native" : "",
         yes(detail.usable()));
    if ((detail.flags & 0x18u) == 0x18u)
        line("      H front/sync/back=%u/%u/%u %c, V=%u/%u/%u %c",
             unsigned(mode.h_front),
             unsigned(mode.h_sync),
             unsigned(mode.h_back),
             mode.h_positive ? '+' : '-',
             unsigned(mode.v_front),
             unsigned(mode.v_sync),
             unsigned(mode.v_back),
             mode.v_positive ? '+' : '-');
    else
        line("      sync type=%u (0 analog composite, 1 analog bipolar, 2 digital composite)",
             unsigned((detail.flags >> 3) & 3u));
    if (detail.width_mm || detail.height_mm)
        line("      image %ux%u mm", unsigned(detail.width_mm), unsigned(detail.height_mm));
}

void EdidReport::display(const Edid::DisplayInfo& info) const noexcept {
    line("Display %s, manufacturer=%s, product=0x%04X, EDID 1.%u",
         info.name[0] ? info.name : "(unnamed)",
         info.manufacturer,
         unsigned(info.product),
         unsigned(info.revision));
    if (info.serial || info.serial_text[0])
        line("Serial: numeric=0x%08lX%s%s",
             static_cast<unsigned long>(info.serial),
             info.serial_text[0] ? ", text=" : "",
             info.serial_text);
    if (info.text[0]) line("Display text: %s", info.text);
    if (info.week && info.week <= 54)
        line("Manufactured: %u, week %u", unsigned(info.year), unsigned(info.week));
    else
        line("%s: %u",
             info.revision >= 4 && info.week == 0xFF ? "Model year" : "EDID year",
             unsigned(info.year));

    if (info.input & 0x80u) {
        if (info.revision >= 4) {
            constexpr const char* interfaces[]{"unspecified",
                                               "DVI",
                                               "HDMI-A",
                                               "HDMI-B",
                                               "MDDI",
                                               "DisplayPort"};
            const unsigned type = info.input & 15u;
            const unsigned depth = (info.input >> 4) & 7u;
            line("Input: digital %s, bit depth=%u bpc (0 unspecified)",
                 type < 6 ? interfaces[type] : "reserved",
                 depth >= 1 && depth <= 6 ? 4u + depth * 2u : 0u);
        } else
            line("Input: digital, DFP 1.x compatible=%s", yes(info.input & 1u));
    } else
        line("Input: analog, voltage code=%u, separate/composite/SOG=%s/%s/%s",
             unsigned((info.input >> 5) & 3u),
             yes(info.input & 8u),
             yes(info.input & 4u),
             yes(info.input & 2u));

    if (info.width_cm && info.height_cm)
        line("Base screen size: %ux%u cm", unsigned(info.width_cm), unsigned(info.height_cm));
    else if (info.revision >= 4 && (info.width_cm || info.height_cm)) {
        const unsigned ratio100 = 99 + (info.width_cm ? info.width_cm : info.height_cm);
        if (info.width_cm)
            line("Base aspect (W:H): %u.%02u:1", ratio100 / 100, ratio100 % 100);
        else
            line("Base aspect (W:H): 1:%u.%02u", ratio100 / 100, ratio100 % 100);
    }
    if (info.gamma != 0xFF) {
        const unsigned gamma100 = 100 + info.gamma;
        line("Gamma: %u.%02u", gamma100 / 100, gamma100 % 100);
    }
    if (info.revision >= 4 && (info.input & 0x80u))
        line("Base color: RGB, YCbCr 4:4:4=%s 4:2:2=%s",
             yes(info.features & 8u),
             yes(info.features & 16u));
    line("Features: sRGB=%s, DPMS standby/suspend/off=%s/%s/%s, flags=0x%02X",
         yes(info.features & 4u),
         yes(info.features & 0x80u),
         yes(info.features & 0x40u),
         yes(info.features & 0x20u),
         unsigned(info.features));
    line("%s: %s",
         info.revision >= 4 ? "Continuous frequency" : "Default GTF",
         yes(info.features & 1u));
    const auto& c = info.chromaticity;
    line("Chromaticity x/y (units 1/1024): R=%u/%u G=%u/%u B=%u/%u W=%u/%u",
         unsigned(c[0]),
         unsigned(c[1]),
         unsigned(c[2]),
         unsigned(c[3]),
         unsigned(c[4]),
         unsigned(c[5]),
         unsigned(c[6]),
         unsigned(c[7]));

    if (info.range.present) {
        const auto& r = info.range;
        const char* formula = "vendor/reserved";
        switch (r.formula) {
            case 0x00:
                formula = "default GTF";
                break;
            case 0x01:
                formula = "range only";
                break;
            case 0x02:
                formula = "secondary GTF";
                break;
            case 0x04:
                formula = "CVT";
                break;
        }
        line("Range: V=%u-%u Hz H=%u-%u kHz, max pixel clock=%u MHz (0 unspecified), %s",
             unsigned(r.min_v_hz),
             unsigned(r.max_v_hz),
             unsigned(r.min_h_khz),
             unsigned(r.max_h_khz),
             unsigned(r.max_clock_mhz),
             formula);
    }

    constexpr const char* established[]{"800x600p60",
                                        "800x600p56",
                                        "640x480p75",
                                        "640x480p72",
                                        "640x480p67",
                                        "640x480p60",
                                        "720x400p88",
                                        "720x400p70",
                                        "1280x1024p75",
                                        "1024x768p75",
                                        "1024x768p70",
                                        "1024x768p60",
                                        "1024x768i87",
                                        "832x624p75",
                                        "800x600p75",
                                        "800x600p72"};
    for (unsigned i = 0; i < 16; ++i)
        if (info.established[i / 8] & (1u << (i % 8))) line("  Established: %s", established[i]);
    if (info.established[2] & 0x80u) line("  Established: 1152x870p75");
    if (info.established[2] & 0x7Fu)
        line("  Manufacturer timing bits: 0x%02X", unsigned(info.established[2] & 0x7Fu));
    for (unsigned i = 0; i < info.standard_count; ++i) {
        const auto& t = info.standard[i];
        line("  Standard: %ux%u at %u Hz",
             unsigned(t.width),
             unsigned(t.height),
             unsigned(t.refresh_hz));
    }
    for (unsigned i = 0; i < info.detailed_count; ++i)
        timing(info.detailed[i]);
    for (const unsigned tag : info.descriptor_tags)
        if (tag && tag != 0xFC && tag != 0xFF && tag != 0xFE && tag != 0xFD && tag != 0xFA &&
            tag != 0x10)
            line("  Additional base descriptor 0x%02X (raw block available)", tag);
}

void EdidReport::audio(const Edid::AudioCode& code) const noexcept {
    constexpr const char* formats[]{"reserved",
                                    "LPCM",
                                    "AC-3",
                                    "MPEG-1",
                                    "MP3",
                                    "MPEG-2",
                                    "AAC LC",
                                    "DTS",
                                    "ATRAC",
                                    "One Bit Audio",
                                    "E-AC-3",
                                    "DTS-HD",
                                    "MAT/TrueHD",
                                    "DST",
                                    "WMA Pro",
                                    "extended"};
    line("  Audio: %s, up to %u channels, sample rates (kHz):%s%s%s%s%s%s%s",
         formats[code.format],
         unsigned(code.channels),
         code.rates & 1u ? " 32" : "",
         code.rates & 2u ? " 44.1" : "",
         code.rates & 4u ? " 48" : "",
         code.rates & 8u ? " 88.2" : "",
         code.rates & 16u ? " 96" : "",
         code.rates & 32u ? " 176.4" : "",
         code.rates & 64u ? " 192" : "");
    if (code.format == 1)
        line("         LPCM sample sizes:%s%s%s bits",
             code.detail & 1u ? " 16" : "",
             code.detail & 2u ? " 20" : "",
             code.detail & 4u ? " 24" : "");
    else if (code.format >= 2 && code.format <= 8)
        line("         max bit rate=%u kb/s", 8u * code.detail);
    else if (code.format == 15)
        line("         extended audio code=%u, detail=0x%02X",
             unsigned(code.detail >> 3),
             unsigned(code.detail));
    else
        line("         format-specific byte=0x%02X", unsigned(code.detail));
}

void EdidReport::payload(const Edid::CtaDataBlock& data) const noexcept {
    constexpr char hex[] = "0123456789ABCDEF";
    char text[31 * 3 + 1]{};
    for (unsigned i = 0; i < data.length; ++i) {
        text[i * 3] = ' ';
        text[i * 3 + 1] = hex[data.bytes[i] >> 4];
        text[i * 3 + 2] = hex[data.bytes[i] & 15u];
    }
    line("  CTA tag=%u, payload:%s", unsigned(data.tag), text);
}

void EdidReport::extended(const Edid::CtaDataBlock& data) const noexcept {
    const auto* x = data.bytes;
    const unsigned size = data.length;
    if (size >= 2 && x[0] == 0x00) {
        line("  Video capability: RGB/YCbCr quantization selectable=%s/%s, scan PT/IT/CE=%u/%u/%u",
             yes(x[1] & 0x40u),
             yes(x[1] & 0x80u),
             unsigned((x[1] >> 4) & 3u),
             unsigned((x[1] >> 2) & 3u),
             unsigned(x[1] & 3u));
    } else if (size >= 3 && x[0] == 0x05)
        line("  Colorimetry:%s%s%s (raw 0x%02X%02X)",
             x[1] & 0x20u ? " BT.2020 cYCC" : "",
             x[1] & 0x40u ? " BT.2020 YCC" : "",
             x[1] & 0x80u ? " BT.2020 RGB" : "",
             unsigned(x[2]),
             unsigned(x[1]));
    else if (size >= 3 && x[0] == 0x06) {
        line("  HDR static metadata: EOTFs:%s%s%s%s, metadata flags=0x%02X",
             x[1] & 1u ? " SDR" : "",
             x[1] & 2u ? " HDR" : "",
             x[1] & 4u ? " PQ" : "",
             x[1] & 8u ? " HLG" : "",
             unsigned(x[2]));
        if (size > 3)
            line("         encoded luminance: max=%u, frame avg=%u, min=%u (0 unspecified)",
                 unsigned(x[3]),
                 size > 4 ? unsigned(x[4]) : 0,
                 size > 5 ? unsigned(x[5]) : 0);
    } else if (size >= 1 && x[0] == 0x0E) {
        for (unsigned i = 1; i < size; ++i)
            line("  YCbCr 4:2:0-only VIC %u %s", unsigned(x[i]), common_video(x[i]));
    } else if (size >= 1 && x[0] == 0x0F) {
        line("  YCbCr 4:2:0 capability map (bit order follows the Video Data Blocks)");
        payload(data);
    } else if (size >= 4 && x[0] == 0x79)
        line("  HDMI Forum sink: version=%u, max TMDS=%u MHz (0 unspecified), SCDC=%s",
             unsigned(x[3]),
             size >= 5 ? 5u * x[4] : 0,
             yes(size >= 6 && (x[5] & 0x80u)));
    else
        payload(data);
}

void EdidReport::data_block(const Edid::CtaDataBlock& data) const noexcept {
    const auto* x = data.bytes;
    const unsigned size = data.length;
    if (data.tag == 1 && size && size % 3 == 0) {
        for (unsigned i = 0; i < size / 3; ++i)
            audio(data.audio(i));
    } else if (data.tag == 2) {
        for (unsigned i = 0; i < size; ++i) {
            const auto video = data.video(i);
            line("  VIC %u %s%s, BSP timing=%s",
                 unsigned(video.vic),
                 common_video(video.vic),
                 video.native ? " native" : "",
                 yes(video.mode().clock_khz != 0));
        }
    } else if (data.tag == 3 && size >= 3) {
        const auto oui = data.oui();
        if (oui == 0x000C03 && size >= 5) {
            line("  HDMI VSDB: CEC address %u.%u.%u.%u",
                 unsigned(x[3] >> 4),
                 unsigned(x[3] & 15u),
                 unsigned(x[4] >> 4),
                 unsigned(x[4] & 15u));
            if (size >= 6)
                line("         deep color RGB 30/36/48-bit=%s/%s/%s, YCbCr deep color=%s, AI=%s",
                     yes(x[5] & 0x10u),
                     yes(x[5] & 0x20u),
                     yes(x[5] & 0x40u),
                     yes(x[5] & 8u),
                     yes(x[5] & 0x80u));
            if (size >= 7 && x[6]) line("         max TMDS=%u MHz", 5u * x[6]);
        } else if (oui == 0xC45DD8 && size >= 6)
            line("  HDMI Forum VSDB: version=%u, max TMDS=%u MHz (0 unspecified), SCDC=%s",
                 unsigned(x[3]),
                 5u * x[4],
                 yes(x[5] & 0x80u));
        else {
            line("  Vendor data OUI=%06lX", static_cast<unsigned long>(oui));
            payload(data);
        }
    } else if (data.tag == 4 && size == 3) {
        line("  Speakers:%s%s%s%s%s%s%s, allocation=0x%02X%02X%02X",
             x[0] & 1u ? " FL/FR" : "",
             x[0] & 2u ? " LFE1" : "",
             x[0] & 4u ? " FC" : "",
             x[0] & 8u ? " BL/BR" : "",
             x[0] & 16u ? " BC" : "",
             x[0] & 32u ? " FLC/FRC" : "",
             x[0] & 64u ? " RLC/RRC" : "",
             unsigned(x[2]),
             unsigned(x[1]),
             unsigned(x[0]));
    } else if (data.tag == 7)
        extended(data);
    else if (data.tag || size)
        payload(data);
}

void EdidReport::extension(unsigned number, const Edid::Extension& view) const noexcept {
    if (view.tag != 0x02) {
        line("Extension %u: %s (0x%02X), checksum OK, raw decode only",
             number,
             extension_name(view.tag),
             unsigned(view.tag));
        return;
    }
    line(
        "Extension %u: CTA-861 rev %u, underscan=%s basic audio=%s YCbCr 4:4:4=%s 4:2:2=%s, native "
        "DTDs=%u",
        number,
        unsigned(view.revision),
        yes(view.flags & 0x80u),
        yes(view.flags & 0x40u),
        yes(view.flags & 0x20u),
        yes(view.flags & 0x10u),
        unsigned(view.flags & 15u));
    Edid::CtaDataBlock data{};
    for (unsigned offset = 4; view.next_cta_data(offset, data);)
        data_block(data);
    Edid::DetailedTiming detail{};
    for (unsigned offset = 0; view.next_cta_timing(offset, detail);)
        timing(detail);
}
}  // namespace HAL::VIDEO
