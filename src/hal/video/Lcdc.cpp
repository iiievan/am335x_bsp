#include "Lcdc.hpp"
#include "regs/REGS.hpp"
#include "startup/cp15.h"

namespace HAL::VIDEO
{
    namespace
    {
        using namespace REGS::LCDC;
        using namespace REGS::PRCM;

        auto& lcdc() noexcept { return *reinterpret_cast<Registers*>(AM335x_LCDC_BASE); }

        constexpr unsigned pixel_divider = 2;
        constexpr uint32_t reference_hz = 1'000'000; // BBB OSC0: 24 MHz divided by 24.
        constexpr uint32_t interrupts = 0x36Fu; // All defined status/enable bits, excluding 4 and 7.

        struct ClockPlan
        {
            uint32_t pixel_hz = 0;
            unsigned multiplier = 0;
            unsigned divider = 0;
        };

        ClockPlan plan_clock(uint32_t target_hz) noexcept
        {
            ClockPlan best{};
            uint32_t best_error = target_hz;
            for (unsigned m2 = 1; m2 <= 8; ++m2)
            {
                const unsigned divisor = m2 * pixel_divider;
                const unsigned m = (target_hz * divisor + reference_hz / 2) / reference_hz;
                // Keep the pre-M2 frequency in the middle of the ADPLLS range.
                if (m < 150 || m > 400)
                    continue;
                const uint32_t actual = reference_hz * m / divisor;
                const uint32_t error = actual > target_hz ? actual - target_hz : target_hz - actual;
                if (error < best_error)
                {
                    best = {actual, m, m2};
                    best_error = error;
                }
            }
            return best;
        }

        template <typename Condition>
        bool wait_for(Lcdc::Clock now_ms, uint32_t limit_ms, Condition ready) noexcept
        {
            const auto before = now_ms();
            do
            {
                if (ready())
                    return true;
            } while (now_ms() - before < limit_ms);
            return false;
        }

        bool enable_lcd_clock(const ClockPlan& plan, Lcdc::Clock now_ms) noexcept
        {
            auto& wkup = *AM335x_CM_WKUP;
            auto& per = *AM335x_CM_PER;
            wkup.CLKMODE_DPLL_DISP.b.DPLL_EN = DPLL_MNBYPASS;
            if (!wait_for(now_ms, 10, [&] { return wkup.IDLEST_DPLL_DISP.b.ST_MN_BYPASS != 0; }))
                return false;

            wkup.CLKSEL_DPLL_DISP.reg = (plan.multiplier << 8) | 23u;
            wkup.DIV_M2_DPLL_DISP.b.DPLL_CLKOUT_DIV = plan.divider;
            wkup.CLKMODE_DPLL_DISP.b.DPLL_EN = DPLL_LOCKMODE;
            if (!wait_for(now_ms, 20, [&] { return wkup.IDLEST_DPLL_DISP.b.ST_DPLL_CLK != 0; }))
                return false;

            AM335x_CM_DPLL->LCDC_PIXEL_CLK.b.CLKSEL = LCD_DISP_PLL_CLKOUTM2;
            per.LCDC_CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
            per.LCDC_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
            return wait_for(now_ms, 10, [&] { return per.LCDC_CLKCTRL.b.IDLEST == IDLEST_FUNC; });
        }

        void set_timing(Registers& regs, const Mode& mode) noexcept
        {
            const unsigned h_sync = mode.h_sync - 1u;
            const unsigned h_front = mode.h_front - 1u;
            const unsigned h_back = mode.h_back - 1u;
            const unsigned width = mode.width / 16u - 1u;
            const unsigned height = mode.height - 1u;

            Timing0 horizontal{};
            horizontal.b.PPL_LSB = width & 0x3Fu;
            horizontal.b.PPL_MSB = width >> 6;
            horizontal.b.HSW = h_sync & 0x3Fu;
            horizontal.b.HFP = h_front & 0xFFu;
            horizontal.b.HBP = h_back & 0xFFu;

            Timing1 vertical{};
            vertical.b.LPP = height & 0x3FFu;
            vertical.b.VSW = mode.v_sync - 1u;
            vertical.b.VFP = mode.v_front;
            vertical.b.VBP = mode.v_back;

            Timing2 signals{};
            signals.b.HSW_MSB = h_sync >> 6;
            signals.b.HFP_MSB = h_front >> 8;
            signals.b.HBP_MSB = h_back >> 8;
            signals.b.LPP_MSB = height >> 10;
            signals.b.IHS = !mode.h_positive;
            signals.b.IVS = !mode.v_positive;
            signals.b.IPC = 1;
            signals.b.SYNC_EDGE_EN = 1;
            signals.b.SYNC_FALL = 1;
            signals.b.ACB = 255;

            regs.RASTER_TIMING_0.reg = horizontal.reg;
            regs.RASTER_TIMING_1.reg = vertical.reg;
            regs.RASTER_TIMING_2.reg = signals.reg;
        }
    }

    Lcdc::Status Lcdc::start(const Mode& mode, const uint16_t* pixels,
                             size_t count, Clock now_ms) noexcept
    {
        if (!supported(mode) || now_ms == nullptr)
            return Status::InvalidMode;
        const size_t frame_pixels = size_t(mode.width) * mode.height;
        const auto address = reinterpret_cast<uintptr_t>(pixels);
        if (count < frame_pixels || (address & 3u) || address < 0x80000000u ||
            address > 0x90000000u - frame_pixels * sizeof(*pixels))
            return Status::InvalidBuffer;

        stop();
        const auto plan = plan_clock(mode.clock_khz * 1000u);
        if (!plan.pixel_hz || !enable_lcd_clock(plan, now_ms))
            return Status::ClockTimeout;

        auto& regs = lcdc();
        m_powered = true;
        m_pixel_hz = plan.pixel_hz;
        regs.RASTER_CTRL.reg = 0;
        regs.CLKC_ENABLE = 0x07u;
        regs.CLKC_RESET = 1u << 3; // Assert main reset before programming the raster.
        const auto reset_at = now_ms();
        while (now_ms() == reset_at)
            __asm__ volatile("nop");
        regs.CLKC_RESET = 0;
        regs.CLKC_ENABLE = 0x07u;
        regs.IRQENABLE_CLEAR = interrupts;
        regs.IRQSTATUS = interrupts;
        regs.CTRL = (pixel_divider << 8) | 0x03u; // Raster mode, auto-restart after underflow.
        regs.LCDDMA_CTRL = 4u << 4; // Single framebuffer and bursts of 16 words.
        set_timing(regs, mode);

        // A 32-byte palette header selects true color; pixel DMA then
        // operates in data-only mode. Example keeps both buffers uncached.
        alignas(32) static uint16_t palette[16]{0x4000};
        const auto palette_address = reinterpret_cast<uintptr_t>(palette);
        regs.LCDDMA_FB0_BASE = palette_address;
        regs.LCDDMA_FB0_CEILING = palette_address + sizeof(palette) - 1u;
        RasterControl control{};
        control.b.LCDTFT = 1;
        control.b.REQDLY = 128;
        control.b.PALMODE = 1;
        control.b.LCDEN = 1;
        cp15_DSB_barrier();
        regs.RASTER_CTRL.reg = control.reg;

        const bool ready = wait_for(now_ms, 60, [&] { return regs.IRQSTATUS_RAW & palette_loaded; });
        control.b.LCDEN = 0;
        regs.RASTER_CTRL.reg = control.reg;
        if (!ready)
            return Status::PaletteTimeout;

        regs.IRQSTATUS = interrupts;
        regs.LCDDMA_FB0_BASE = address;
        regs.LCDDMA_FB0_CEILING = address + frame_pixels * sizeof(*pixels); // Rev 2 exclusive ceiling.
        control.b.PALMODE = 2;
        control.b.LCDEN = 1;
        cp15_DSB_barrier();
        regs.RASTER_CTRL.reg = control.reg;
        if (!wait_for(now_ms, 120, [&] { return regs.IRQSTATUS_RAW & eof0; }))
        {
            stop();
            return Status::FrameTimeout;
        }
        return Status::Ok;
    }

    void Lcdc::stop() noexcept
    {
        if (m_powered)
            lcdc().RASTER_CTRL.reg = 0;
    }

    uint32_t Lcdc::raw_status() const noexcept
    {
        return m_powered ? lcdc().IRQSTATUS_RAW : 0;
    }

    const char* status_name(Lcdc::Status status) noexcept
    {
        switch (status)
        {
            case Lcdc::Status::Ok: return "OK";
            case Lcdc::Status::InvalidBuffer: return "INVALID_FRAMEBUFFER";
            case Lcdc::Status::InvalidMode: return "UNSUPPORTED_MODE";
            case Lcdc::Status::ClockTimeout: return "CLOCK_TIMEOUT";
            case Lcdc::Status::PaletteTimeout: return "PALETTE_TIMEOUT";
            case Lcdc::Status::FrameTimeout: return "FRAME_TIMEOUT";
        }
        return "UNKNOWN";
    }
}
