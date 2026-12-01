#include "Lcdc.hpp"
#include "regs/REGS.hpp"
#include "startup/cp15.h"

namespace HAL::VIDEO
{
    namespace
    {
        using namespace REGS::LCDC;
        using namespace REGS::PRCM;

        constexpr unsigned pixel_divider = 2;
        constexpr uint32_t reference_hz = 1'000'000; // BBB OSC0: 24 MHz divided by 24.
        constexpr uint32_t all_irq_sources = 0x36Fu; // Write-one command for all defined IRQ sources.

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

            CLKSEL_DPLL_DISP_reg_t clock_select{};
            clock_select.b.DPLL_MULT = plan.multiplier;
            clock_select.b.DPLL_DIV = 23; // Divide the 24 MHz reference by 24.
            wkup.CLKSEL_DPLL_DISP.reg = clock_select.reg;
            wkup.DIV_M2_DPLL_DISP.b.DPLL_CLKOUT_DIV = plan.divider;
            wkup.CLKMODE_DPLL_DISP.b.DPLL_EN = DPLL_LOCKMODE;
            if (!wait_for(now_ms, 20, [&] { return wkup.IDLEST_DPLL_DISP.b.ST_DPLL_CLK != 0; }))
                return false;

            AM335x_CM_DPLL->LCDC_PIXEL_CLK.b.CLKSEL = LCD_DISP_PLL_CLKOUTM2;
            per.LCDC_CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
            per.LCDC_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
            return wait_for(now_ms, 10, [&] { return per.LCDC_CLKCTRL.b.IDLEST == IDLEST_FUNC; });
        }

        void set_timing(AM335x_LCDC_Type& regs, const Mode& mode) noexcept
        {
            const unsigned h_sync = mode.h_sync - 1u;
            const unsigned h_front = mode.h_front - 1u;
            const unsigned h_back = mode.h_back - 1u;
            const unsigned width = mode.width / 16u - 1u;
            const unsigned height = mode.height - 1u;

            LCDC_RASTER_TIMING_0_reg_t horizontal{};
            horizontal.b.PPLLSB = width & 0x3Fu;
            horizontal.b.PPLMSB = width >> 6;
            horizontal.b.HSW = h_sync & 0x3Fu;
            horizontal.b.HFP = h_front & 0xFFu;
            horizontal.b.HBP = h_back & 0xFFu;

            LCDC_RASTER_TIMING_1_reg_t vertical{};
            vertical.b.LPP = height & 0x3FFu;
            vertical.b.VSW = mode.v_sync - 1u;
            vertical.b.VFP = mode.v_front;
            vertical.b.VBP = mode.v_back;

            LCDC_RASTER_TIMING_2_reg_t signals{};
            signals.b.HSW_HIGHBITS = h_sync >> 6;
            signals.b.HFP_HIGHBITS = h_front >> 8;
            signals.b.HBP_HIGHBITS = h_back >> 8;
            signals.b.LPP_B10 = height >> 10;
            signals.b.IHS = !mode.h_positive;
            signals.b.IVS = !mode.v_positive;
            signals.b.IPC = LCDC_CLOCK_FALLING;
            signals.b.PHSVS_ON_OFF = 1;
            signals.b.PHSVS_RF = LCDC_CLOCK_FALLING;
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

        auto& regs = *AM335X_LCDC;
        m_powered = true;
        m_pixel_hz = plan.pixel_hz;
        regs.RASTER_CTRL.reg = 0;
        LCDC_CLKC_ENABLE_reg_t clocks{};
        clocks.b.CORE_CLK_EN = 1;
        clocks.b.LIDD_CLK_EN = 1;
        clocks.b.DMA_CLK_EN = 1;
        regs.CLKC_ENABLE.reg = clocks.reg;

        LCDC_CLKC_RESET_reg_t reset{};
        reset.b.MAIN_RST = 1;
        regs.CLKC_RESET.reg = reset.reg;
        const auto reset_at = now_ms();
        while (now_ms() == reset_at)
            __asm__ volatile("nop");
        regs.CLKC_RESET.reg = 0;
        regs.CLKC_ENABLE.reg = clocks.reg;
        regs.IRQENABLE_CLEAR.reg = all_irq_sources;
        regs.IRQSTATUS.reg = all_irq_sources;

        LCDC_CTRL_reg_t controller{};
        controller.b.CLKDIV = pixel_divider;
        controller.b.MODESEL = LCDC_MODE_RASTER;
        controller.b.AUTO_UFLOW_RESTART = 1;
        regs.CTRL.reg = controller.reg;

        LCDC_LCDDMA_CTRL_reg_t dma{};
        dma.b.FRAME_MODE = LCDC_DMA_SINGLE_FRAME;
        dma.b.BURST_SIZE = LCDC_DMA_BURST_16_WORDS;
        regs.LCDDMA_CTRL.reg = dma.reg;
        set_timing(regs, mode);

        // A 32-byte palette header selects true color; pixel DMA then
        // operates in data-only mode. Example keeps both buffers uncached.
        alignas(32) static uint16_t palette[16]{0x4000};
        const auto palette_address = reinterpret_cast<uintptr_t>(palette);
        regs.LCDDMA_FB0_BASE.reg = static_cast<uint32_t>(palette_address);
        // Only bits [31:2] are implemented. Use the word containing the last palette byte.
        regs.LCDDMA_FB0_CEILING.reg = static_cast<uint32_t>(palette_address + sizeof(palette) - sizeof(uint32_t));
        LCDC_RASTER_CTRL_reg_t control{};
        control.b.LCDTFT = LCDC_PANEL_TFT;
        control.b.REQDLY = 128;
        control.b.PALMODE = LCDC_LOAD_PALETTE_ONLY;
        control.b.LCDEN = 1;
        cp15_DSB_barrier();
        regs.RASTER_CTRL.reg = control.reg;

        const bool ready = wait_for(now_ms, 60, [&] {
            return LCDC_IRQ_reg_t{regs.IRQSTATUS_RAW.reg}.b.PALETTE_LOADED != 0;
        });
        control.b.LCDEN = 0;
        regs.RASTER_CTRL.reg = control.reg;
        if (!ready)
            return Status::PaletteTimeout;

        regs.IRQSTATUS.reg = all_irq_sources;
        regs.LCDDMA_FB0_BASE.reg = static_cast<uint32_t>(address);
        // Rev 2 data-only scanout uses the aligned byte address past the frame.
        regs.LCDDMA_FB0_CEILING.reg = static_cast<uint32_t>(address + frame_pixels * sizeof(*pixels));
        control.b.PALMODE = LCDC_LOAD_DATA_ONLY;
        control.b.LCDEN = 1;
        cp15_DSB_barrier();
        regs.RASTER_CTRL.reg = control.reg;
        if (!wait_for(now_ms, 120, [&] {
            return LCDC_IRQ_reg_t{regs.IRQSTATUS_RAW.reg}.b.EOF0 != 0;
        }))
        {
            stop();
            return Status::FrameTimeout;
        }
        return Status::Ok;
    }

    void Lcdc::stop() noexcept
    {
        if (m_powered)
            AM335X_LCDC->RASTER_CTRL.reg = 0;
    }

    uint32_t Lcdc::raw_status() const noexcept
    {
        return m_powered ? AM335X_LCDC->IRQSTATUS_RAW.reg : 0;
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
