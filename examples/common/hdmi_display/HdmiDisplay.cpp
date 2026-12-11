#include "HdmiDisplay.hpp"

#include "hal/boards/beaglebone_black.hpp"
#include "hal/sysTimer.hpp"
#include "hal/video/EdidReport.hpp"
#include "hal/video/Lcdc.hpp"
#include "hal/video/Tda19988.hpp"
#include "log/log.h"
#include "startup/cp15.h"

namespace {
using namespace HAL::VIDEO;

uint32_t now_ms() noexcept {
    return static_cast<uint32_t>(HAL::TIMERS::sys_time.get_ms());
}

void wait_ms(uint32_t ms) noexcept {
    const auto start = now_ms();
    while (now_ms() - start < ms)
        __asm__ volatile("nop");
}

void report(const char* tag, const char* stage, Tda19988& chip, Tda19988::Status status) noexcept {
    using HAL::I2C::status_name;
    if (status == Tda19988::Status::BusError) {
        const auto error = chip.last_bus_result();
        LOG_E(tag,
              "%s: I2C @%02X reg %04X: %s (IRQ_RAW=%04lX)",
              stage,
              unsigned(chip.last_address()),
              unsigned(chip.last_register()),
              status_name(error.status),
              static_cast<unsigned long>(error.irq_status));
        return;
    }
    LOG_E(tag,
          "%s: %s (chip ID %04X)",
          stage,
          HAL::VIDEO::status_name(status),
          unsigned(chip.revision()));
}

bool wait_for_panel(const char* tag, Tda19988& chip, EXAMPLES::HdmiAttachWait wait) noexcept {
    constexpr uint32_t notice_period_ms = 5000;
    auto notice_at = now_ms();
    bool announced = false;
    for (;;) {
        bool hpd = false, rx_sense = false;
        auto result = chip.connection(hpd, rx_sense);
        if (result != Tda19988::Status::Ok) {
            report(tag, "HPD", chip, result);
            return false;
        }
        if (hpd) {
            wait_ms(110);  // Allow the sink to make DDC available after HPD.
            result = chip.connection(hpd, rx_sense);
            if (result != Tda19988::Status::Ok) {
                report(tag, "HPD", chip, result);
                return false;
            }
            if (hpd) {
                LOG_I(tag, "HPD=1 RX_SENSE=%u", unsigned(rx_sense));
                return true;
            }
        }
        const auto now = now_ms();
        if (wait == EXAMPLES::HdmiAttachWait::kFiveSeconds) {
            if (now - notice_at >= notice_period_ms) {
                LOG_W(tag, "HPD=0 after 5 seconds; connect and power the HMI panel, then restart");
                return false;
            }
        } else if (!announced || now - notice_at >= notice_period_ms) {
            LOG_W(tag, "HPD=0 RX_SENSE=%u; waiting for a powered HDMI panel", unsigned(rx_sense));
            notice_at = now;
            announced = true;
        }
        wait_ms(50);
    }
}

void dump_edid(const char* tag, unsigned block, const uint8_t (&data)[Edid::block_size]) noexcept {
    constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned offset = 0; offset < Edid::block_size; offset += 16) {
        char line[49]{};
        for (unsigned index = 0; index < 16; ++index) {
            const auto byte = data[offset + index];
            line[3 * index] = hex[byte >> 4];
            line[3 * index + 1] = hex[byte & 0x0F];
            line[3 * index + 2] = ' ';
        }
        LOG_I(tag, "EDID[%u] %02X %s", block, offset, line);
    }
}

void log_edid_line(void*, const char* line) noexcept {
    LOG_I("edid", "%s", line);
}

bool probe_edid(const char* tag, Tda19988& chip, Edid& edid, bool dump_edid_hex) noexcept {
    uint8_t buffer[Edid::block_size]{};
    auto result = chip.read_edid(0, buffer);
    if (result != Tda19988::Status::Ok) {
        report(tag, "EDID base block", chip, result);
        return false;
    }
    if (!edid.accept_base(buffer)) {
        LOG_E(tag, "EDID base header, revision or checksum invalid");
        dump_edid(tag, 0, buffer);
        return false;
    }

    const unsigned extensions = edid.extension_count();
    LOG_I(tag, "EDID base OK; extensions=%u", extensions);
    const EdidReport decoded{log_edid_line};
    decoded.display(edid.display());
    if (dump_edid_hex) dump_edid(tag, 0, buffer);

    unsigned valid_extensions = 0;
    for (unsigned block = 1; block <= extensions; ++block) {
        result = chip.read_edid(static_cast<uint8_t>(block), buffer);
        if (result != Tda19988::Status::Ok) {
            LOG_W(tag, "EDID extension %u could not be read", block);
            report(tag, "EDID extension", chip, result);
            continue;
        }

        Edid::Extension view{};
        if (!edid.accept_extension(buffer, &view)) {
            LOG_W(tag, "EDID extension %u has an invalid checksum or block length", block);
            dump_edid(tag, block, buffer);
            continue;
        }
        ++valid_extensions;
        decoded.extension(block, view);
        if (dump_edid_hex || view.tag != 0x02) dump_edid(tag, block, buffer);
    }
    LOG_I(tag, "EDID: extensions accepted %u/%u", valid_extensions, extensions);
    return true;
}

}  // namespace

bool EXAMPLES::StartHdmiDisplay(const char* tag,
                                uint16_t* framebuffer,
                                size_t capacity,
                                PaintFrame& paint,
                                HAL::VIDEO::Mode& active_mode,
                                bool dump_edid_hex,
                                HdmiAttachWait wait) noexcept {
    Board::configure_i2c0_pins();
    HAL::I2C::Master bus{REGS::I2C::AM335x_I2C_0_BASE};
    const auto i2c = bus.init();
    if (i2c != HAL::I2C::Status::Ok) {
        LOG_E(tag, "I2C0 init: %s", HAL::I2C::status_name(i2c));
        return false;
    }

    Tda19988 chip{bus, now_ms};
    auto hdmi_status = chip.init();
    if (hdmi_status != Tda19988::Status::Ok) {
        report(tag, "TDA19988 wake/ID", chip, hdmi_status);
        return false;
    }
    LOG_I(tag,
          "TDA19988 ID=0x%04X, initial CEC ENAMODS=0x%02X",
          unsigned(chip.revision()),
          unsigned(chip.initial_enable()));

    Edid edid;
    if (!wait_for_panel(tag, chip, wait) || !probe_edid(tag, chip, edid, dump_edid_hex))
        return false;
    const auto mode = edid.best_mode();
    if (!supported(mode)) {
        LOG_E(tag, "No supported progressive timing advertised by the panel");
        return false;
    }

    LOG_I(tag,
          "Mode %ux%u, pixel clock requested %lu kHz, H/V total %u/%u, %s",
          unsigned(mode.width),
          unsigned(mode.height),
          static_cast<unsigned long>(mode.clock_khz),
          unsigned(mode.h_total()),
          unsigned(mode.v_total()),
          edid.is_hdmi() ? "HDMI" : "DVI-compatible");

    if (size_t(mode.width) * mode.height > capacity) {
        LOG_E(tag, "Framebuffer is too small for the selected mode");
        return false;
    }
    paint(mode, framebuffer);
    cp15_DSB_barrier();
    Board::configure_hdmi_video_pins();
    Lcdc lcd;
    const auto raster_status = lcd.start(mode, framebuffer, capacity, now_ms);
    if (raster_status != Lcdc::Status::Ok) {
        LOG_E(tag,
              "LCDC: %s (IRQ_RAW=%04lX)",
              HAL::VIDEO::status_name(raster_status),
              static_cast<unsigned long>(lcd.raw_status()));
        lcd.stop();
        return false;
    }
    LOG_I(tag, "LCDC EOF0, pixel clock %lu Hz", static_cast<unsigned long>(lcd.pixel_hz()));

    hdmi_status = chip.start_video(mode, edid.is_hdmi());
    if (hdmi_status != Tda19988::Status::Ok) {
        report(tag, "HDMI video", chip, hdmi_status);
        lcd.stop();
        return false;
    }

    wait_ms(200);
    const REGS::LCDC::LCDC_IRQ_reg_t irq{lcd.raw_status()};
    if (irq.b.FIFO_UNDERFLOW || irq.b.SYNC_LOST)
        LOG_W(tag,
              "LCDC underflow or sync lost (IRQ_RAW=%04lX)",
              static_cast<unsigned long>(irq.reg));
    active_mode = mode;
    return true;
}
