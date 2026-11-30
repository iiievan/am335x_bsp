#ifndef AM335X_REGS_LCDC_HPP
#define AM335X_REGS_LCDC_HPP

#include <cstddef>
#include <cstdint>

namespace REGS::LCDC
{
    inline constexpr uintptr_t AM335x_LCDC_BASE = 0x4830E000u;

    /// Raster control, SPRUH73Q table 13-23.
    union RasterControl
    {
        struct
        {
            uint32_t LCDEN : 1;      ///< Enable the raster controller.
            uint32_t MONO : 1;       ///< Passive-panel monochrome mode.
            uint32_t : 5;
            uint32_t LCDTFT : 1;     ///< Enable active-matrix (TFT) output.
            uint32_t RDORDER : 1;    ///< Palette pixel ordering.
            uint32_t MONO8B : 1;     ///< Passive-panel 8-bit output.
            uint32_t : 2;
            uint32_t REQDLY : 8;     ///< Palette loading delay in LCD functional clock cycles.
            uint32_t PALMODE : 2;    ///< 0 palette + pixels, 1 palette only, 2 pixels only.
            uint32_t NIBMODE : 1;    ///< Palette lookup nibble mode.
            uint32_t TFTMAP : 1;     ///< Alternate pin map for indexed TFT data.
            uint32_t STN565 : 1;     ///< RGB565 for passive-panel modes.
            uint32_t TFT24 : 1;      ///< 24-bit active-matrix pixel mode.
            uint32_t TFT24UNPACK : 1; ///< 32-bit stride for 24-bit pixels.
            uint32_t : 5;
        } b;
        uint32_t reg;
    };

    /// Horizontal timing, table 13-24. Porch and sync fields encode clocks minus one.
    union Timing0
    {
        struct
        {
            uint32_t : 3;
            uint32_t PPL_MSB : 1; ///< Bit 6 of (pixels per line / 16 - 1).
            uint32_t PPL_LSB : 6; ///< Low six bits of (pixels per line / 16 - 1).
            uint32_t HSW : 6;    ///< Low six bits of horizontal sync width.
            uint32_t HFP : 8;    ///< Low byte of horizontal front porch.
            uint32_t HBP : 8;    ///< Low byte of horizontal back porch.
        } b;
        uint32_t reg;
    };

    /// Vertical timing, table 13-25. Porches are line counts without an offset.
    union Timing1
    {
        struct
        {
            uint32_t LPP : 10; ///< Low ten bits of lines per panel minus one.
            uint32_t VSW : 6;  ///< Vertical sync pulse width minus one.
            uint32_t VFP : 8;  ///< Vertical front porch.
            uint32_t VBP : 8;  ///< Vertical back porch.
        } b;
        uint32_t reg;
    };

    /// High timing bits, clock edges and signal polarity, table 13-26.
    union Timing2
    {
        struct
        {
            uint32_t HFP_MSB : 2; ///< Bits 9:8 of encoded horizontal front porch.
            uint32_t : 2;
            uint32_t HBP_MSB : 2; ///< Bits 9:8 of encoded horizontal back porch.
            uint32_t : 2;
            uint32_t ACB : 8;    ///< AC bias clock frequency for passive display modes.
            uint32_t ACBI : 4;   ///< AC bias transitions per interrupt.
            uint32_t IVS : 1;    ///< Invert output VSYNC polarity.
            uint32_t IHS : 1;    ///< Invert output HSYNC polarity.
            uint32_t IPC : 1;    ///< Change pixel data on the falling edge when one.
            uint32_t IEO : 1;    ///< Invert output enable polarity.
            uint32_t SYNC_FALL : 1; ///< Change syncs on the falling pixel clock edge when one.
            uint32_t SYNC_EDGE_EN : 1; ///< Enable configurable edge for HSYNC and VSYNC.
            uint32_t LPP_MSB : 1; ///< Bit 10 of lines per panel minus one.
            uint32_t HSW_MSB : 4; ///< Bits 9:6 of encoded horizontal sync width.
            uint32_t : 1;
        } b;
        uint32_t reg;
    };

    /// AM335x LCDC register window, table 13-13.
    struct Registers
    {
        const volatile uint32_t PID; ///< Peripheral ID and revision.
        volatile uint32_t CTRL; ///< Functional clock divider and raster/LIDD selection.
        const volatile uint32_t reserved_08;
        volatile uint32_t LIDD[7]; ///< LIDD-only registers at 0x0C…0x24.
        volatile RasterControl RASTER_CTRL;
        volatile Timing0 RASTER_TIMING_0;
        volatile Timing1 RASTER_TIMING_1;
        volatile Timing2 RASTER_TIMING_2;
        volatile uint32_t RASTER_SUBPANEL;
        volatile uint32_t RASTER_SUBPANEL2;
        volatile uint32_t LCDDMA_CTRL;
        volatile uint32_t LCDDMA_FB0_BASE;
        volatile uint32_t LCDDMA_FB0_CEILING;
        volatile uint32_t LCDDMA_FB1_BASE;
        volatile uint32_t LCDDMA_FB1_CEILING;
        volatile uint32_t SYSCONFIG;
        volatile uint32_t IRQSTATUS_RAW; ///< Interrupt status before masking.
        volatile uint32_t IRQSTATUS; ///< IRQ acknowledge with a write-one clear mask.
        volatile uint32_t IRQENABLE_SET;
        volatile uint32_t IRQENABLE_CLEAR;
        const volatile uint32_t reserved_68;
        volatile uint32_t CLKC_ENABLE;
        volatile uint32_t CLKC_RESET;
    };

    static_assert(offsetof(Registers, RASTER_CTRL) == 0x28);
    static_assert(offsetof(Registers, RASTER_TIMING_2) == 0x34);
    static_assert(offsetof(Registers, LCDDMA_CTRL) == 0x40);
    static_assert(offsetof(Registers, LCDDMA_FB0_BASE) == 0x44);
    static_assert(offsetof(Registers, IRQSTATUS_RAW) == 0x58);
    static_assert(offsetof(Registers, IRQENABLE_CLEAR) == 0x64);
    static_assert(offsetof(Registers, CLKC_RESET) == 0x70);
    static_assert(sizeof(Registers) == 0x74);

    inline constexpr uint32_t eof0 = 1u << 8;
    inline constexpr uint32_t palette_loaded = 1u << 6;
    inline constexpr uint32_t fifo_underflow = 1u << 5;
    inline constexpr uint32_t sync_lost = 1u << 2;
}

#endif
