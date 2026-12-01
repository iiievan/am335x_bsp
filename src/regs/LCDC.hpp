#ifndef AM335X_REGS_LCDC_HPP
#define AM335X_REGS_LCDC_HPP

#include <cstddef>
#include <cstdint>

namespace REGS::LCDC
{
    inline constexpr uintptr_t AM335x_LCDC_BASE = 0x4830E000u;

    // AM335x TRM (SPRUH73Q), section 13.5.1, tables 13-13 to 13-40.
    // Build complete configuration words locally and write through reg.
    // This is required for write-one IRQ registers and LIDD bus accesses.

    /// Peripheral identification and revision (table 13-14).
    union LCDC_PID_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t MINOR                  :  6; ///< [5:0] Minor revision.
            uint32_t CUSTOM                 :  2; ///< [7:6] Custom IP variant.
            uint32_t MAJOR                  :  3; ///< [10:8] Major revision.
            uint32_t RTL                    :  5; ///< [15:11] RTL release.
            uint32_t FUNC                   : 12; ///< [27:16] Module function identifier.
            uint32_t                        :  2; // [29:28] Reserved.
            uint32_t SCHEME                 :  2; ///< [31:30] Register identification scheme.
        } b;
    };

    /// Controller mode and output clock (table 13-15).
    union LCDC_CTRL_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t MODESEL                :  1; ///< [0] LCD interface mode, see e_LCDC_MODE.
            uint32_t AUTO_UFLOW_RESTART     :  1; ///< [1] 1 restarts on the next frame after underflow, 0 requires software restart.
            uint32_t                        :  6; // [7:2] Reserved.
            uint32_t CLKDIV                 :  8; ///< [15:8] lcd_clk divisor. Raster: 2..255. LIDD: 0 and 1 both divide by 1.
            uint32_t                        : 16; // [31:16] Reserved.
        } b;
    };

    enum e_LCDC_MODE : uint32_t
    {
        LCDC_MODE_LIDD   = 0,
        LCDC_MODE_RASTER = 1
    };

    /// CPU-style LCD interface and DMA destination (table 13-16).
    union LCDC_LIDD_CTRL_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t LIDD_MODE_SEL          :  3; ///< [2:0] MCU bus protocol, see e_LCDC_LIDD_MODE.
            uint32_t ALEPOL                 :  1; ///< [3] Invert address-latch enable (active low by default).
            uint32_t RS_EN_POL              :  1; ///< [4] Invert read strobe or enable.
            uint32_t WS_DIR_POL             :  1; ///< [5] Invert write strobe or direction.
            uint32_t CS0_E0_POL             :  1; ///< [6] Invert CS0 or E0. CS is normally active low, E active high.
            uint32_t CS1_E1_POL             :  1; ///< [7] Invert CS1 or E1. CS is normally active low, E active high.
            uint32_t LIDD_DMA_EN            :  1; ///< [8] Route writes through DMA. CPU access resumes after frame done when cleared.
            uint32_t DMA_CS0_CS1            :  1; ///< [9] DMA writes to CS0 (0) or CS1 (1).
            uint32_t                        : 22; // [31:10] Reserved.
        } b;
    };

    enum e_LCDC_LIDD_MODE : uint32_t
    {
        LCDC_LIDD_SYNC_MPU68  = 0,
        LCDC_LIDD_ASYNC_MPU68 = 1,
        LCDC_LIDD_SYNC_MPU80  = 2,
        LCDC_LIDD_ASYNC_MPU80 = 3,
        LCDC_LIDD_HITACHI     = 4
    };

    /// Per-chip-select timing in memclk cycles (tables 13-17 and 13-20).
    union LCDC_LIDD_CS_CONF_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t TA                     :  2; ///< [1:0] Turnaround is TA + 1 cycles. Consecutive reads omit the delay.
            uint32_t R_HOLD                 :  4; ///< [5:2] Hold after the read strobe (minimum 1).
            uint32_t R_STROBE               :  6; ///< [11:6] Read strobe duration (minimum 1).
            uint32_t R_SU                   :  5; ///< [16:12] Setup before the read strobe.
            uint32_t W_HOLD                 :  4; ///< [20:17] Hold after the write strobe (minimum 1).
            uint32_t W_STROBE               :  6; ///< [26:21] Write strobe duration (minimum 1).
            uint32_t W_SU                   :  5; ///< [31:27] Setup before the write strobe.
        } b;
    };

    /// Address latch or panel command access (tables 13-18 and 13-21).
    /// Each read/write initiates a bus access. CPU access requires LIDD_DMA_EN = 0.
    union LCDC_LIDD_CS_ADDR_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t ADR_INDX               : 16; ///< [15:0] External address latch value or panel command.
            uint32_t                        : 16; // [31:16] Reserved.
        } b;
    };

    /// Panel data access (tables 13-19 and 13-22).
    /// Each read/write initiates a bus access. CPU access requires LIDD_DMA_EN = 0.
    union LCDC_LIDD_CS_DATA_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t DATA                   : 16; ///< [15:0] Word transferred on the shared external address/data bus.
            uint32_t                        : 16; // [31:16] Reserved.
        } b;
    };

    /// Raster enable, color format and palette loading (table 13-23).
    union LCDC_RASTER_CTRL_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t LCDEN                  :  1; ///< [0] Enable the raster. Clearing stops it at the end of the frame.
            uint32_t LCDBW                  :  1; ///< [1] STN only: 0 color, 1 monochrome.
            uint32_t                        :  5; // [6:2] Reserved.
            uint32_t LCDTFT                 :  1; ///< [7] Select passive STN or active TFT, see e_LCDC_PANEL_MODE.
            uint32_t RDORDER                :  1; ///< [8] Indexed pixels scan low to high bits (0) or high to low (1).
            uint32_t MONO8B                 :  1; ///< [9] Monochrome STN emits 4 (0) or 8 (1) pixels per clock transition.
            uint32_t                        :  2; // [11:10] Reserved.
            uint32_t REQDLY                 :  8; ///< [19:12] lcd_clk cycles between 16-word bursts into palette RAM. 0 disables the delay.
            uint32_t PALMODE                :  2; ///< [21:20] DMA palette/data loading, see e_LCDC_PALETTE_MODE.
            uint32_t NIBMODE                :  1; ///< [22] Enable nibble mode for palette indexing, in combination with RDORDER.
            uint32_t TFTMAP                 :  1; ///< [23] Indexed TFT only: 0 output RGB444 on low pins, 1 expand to RGB565.
            uint32_t STN565                 :  1; ///< [24] Raw STN input is RGB444 (0) or RGB565 (1). The gray scaler receives RGB444.
            uint32_t TFT24                  :  1; ///< [25] Raw TFT input is 16 bpp (0) or 24 bpp (1).
            uint32_t TFT24UNPACKED          :  1; ///< [26] TFT24 only: 0 pack four pixels in three words, 1 use one word per pixel.
            uint32_t                        :  5; // [31:27] Reserved.
        } b;
    };

    enum e_LCDC_PANEL_MODE : uint32_t
    {
        LCDC_PANEL_STN = 0,
        LCDC_PANEL_TFT = 1
    };

    enum e_LCDC_PALETTE_MODE : uint32_t
    {
        LCDC_LOAD_PALETTE_AND_DATA = 0,
        LCDC_LOAD_PALETTE_ONLY     = 1,
        LCDC_LOAD_DATA_ONLY        = 2
    };

    /// Low bits of horizontal raster timing (table 13-24).
    union LCDC_RASTER_TIMING_0_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t                        :  3; // [2:0] Reserved.
            uint32_t PPLMSB                 :  1; ///< [3] Bit 6 of (pixels per line / 16 - 1), equivalent to bit 10 of (pixels per line - 1).
            uint32_t PPLLSB                 :  6; ///< [9:4] Low six bits of (pixels per line / 16 - 1).
            uint32_t HSW                    :  6; ///< [15:10] Low bits of (HSYNC width - 1). High bits are in RASTER_TIMING_2.
            uint32_t HFP                    :  8; ///< [23:16] Low bits of (front porch - 1). High bits are in RASTER_TIMING_2.
            uint32_t HBP                    :  8; ///< [31:24] Low bits of (back porch - 1). High bits are in RASTER_TIMING_2.
        } b;
    };

    /// Vertical raster timing in lines (table 13-25).
    union LCDC_RASTER_TIMING_1_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t LPP                    : 10; ///< [9:0] Low ten bits of (lines per panel - 1). Bit 10 is in RASTER_TIMING_2.
            uint32_t VSW                    :  6; ///< [15:10] TFT: VSYNC width minus one. STN: additional wait after VFP, minus one.
            uint32_t VFP                    :  8; ///< [23:16] Vertical front porch, 0..255 lines.
            uint32_t VBP                    :  8; ///< [31:24] Vertical back porch, 0..255 lines.
        } b;
    };

    /// High timing bits, signal polarity and output clock edges (table 13-26).
    union LCDC_RASTER_TIMING_2_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t HFP_HIGHBITS           :  2; ///< [1:0] Bits [9:8] of (horizontal front porch - 1).
            uint32_t                        :  2; // [3:2] Reserved.
            uint32_t HBP_HIGHBITS           :  2; ///< [5:4] Bits [9:8] of (horizontal back porch - 1).
            uint32_t                        :  2; // [7:6] Reserved.
            uint32_t ACB                    :  8; ///< [15:8] STN line clocks between AC-bias transitions.
            uint32_t ACBI                   :  4; ///< [19:16] STN AC-bias transitions per interrupt. 0 disables the counter.
            uint32_t IVS                    :  1; ///< [20] VSYNC/frame-clock output active high (0) or active low (1).
            uint32_t IHS                    :  1; ///< [21] HSYNC/line-clock output active high (0) or active low (1).
            uint32_t IPC                    :  1; ///< [22] Drive pixel data on the rising (0) or falling (1) pixel-clock edge.
            uint32_t IEO                    :  1; ///< [23] TFT data enable active high (0) or active low (1). Ignored in STN.
            uint32_t PHSVS_RF               :  1; ///< [24] Sync output edge when PHSVS_ON_OFF is set, see e_LCDC_CLOCK_EDGE.
            uint32_t PHSVS_ON_OFF           :  1; ///< [25] 0 drives sync opposite IPC, 1 uses PHSVS_RF. Keep 0 for STN.
            uint32_t LPP_B10                :  1; ///< [26] Bit 10 of (lines per panel - 1).
            uint32_t HSW_HIGHBITS           :  4; ///< [30:27] Bits [9:6] of (horizontal sync width - 1).
            uint32_t                        :  1; // [31] Reserved.
        } b;
    };

    enum e_LCDC_CLOCK_EDGE : uint32_t
    {
        LCDC_CLOCK_RISING  = 0,
        LCDC_CLOCK_FALLING = 1
    };

    /// Split-panel raster position and constant pixel value (table 13-27).
    union LCDC_RASTER_SUBPANEL_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t DPDLSB                 : 16; ///< [15:0] Low bits of the default pixel data.
            uint32_t LPPT                   : 10; ///< [25:16] Low ten bits of (bottom part line count - 1).
            uint32_t                        :  3; // [28:26] Reserved.
            uint32_t HOLS                   :  1; ///< [29] Default pixel data above active video (0) or below it (1).
            uint32_t                        :  1; // [30] Reserved.
            uint32_t SPEN                   :  1; ///< [31] Enable sub-panel output.
        } b;
    };

    /// Remaining split-panel threshold and default pixel bits (table 13-28).
    union LCDC_RASTER_SUBPANEL2_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t DPDMSB                 :  8; ///< [7:0] Default pixel data bits [23:16].
            uint32_t LPPT_B10               :  1; ///< [8] Bit 10 of (bottom part line count - 1).
            uint32_t                        : 23; // [31:9] Reserved.
        } b;
    };

    /// LCDC's own DMA master configuration (table 13-29).
    union LCDC_LCDDMA_CTRL_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t FRAME_MODE             :  1; ///< [0] Select single or alternating frame buffers, see e_LCDC_DMA_FRAME_MODE.
            uint32_t BIGENDIAN              :  1; ///< [1] Enable byte-lane reordering for a big-endian CPU using sub-word writes.
            uint32_t                        :  1; // [2] Reserved.
            uint32_t BYTE_SWAP              :  1; ///< [3] Select DMA output byte ordering together with BIGENDIAN.
            uint32_t BURST_SIZE             :  3; ///< [6:4] 32-bit words per burst, see e_LCDC_DMA_BURST. Change only when DMA has stopped.
            uint32_t                        :  1; // [7] Reserved.
            uint32_t TH_FIFO_READY          :  3; ///< [10:8] Words needed for FIFO ready, see e_LCDC_DMA_FIFO_READY.
            uint32_t                        :  5; // [15:11] Reserved.
            uint32_t DMA_MASTER_PRIO        :  3; ///< [18:16] L3 OCP initiator priority, 0 highest and 7 lowest.
            uint32_t                        : 13; // [31:19] Reserved.
        } b;
    };

    enum e_LCDC_DMA_FRAME_MODE : uint32_t
    {
        LCDC_DMA_SINGLE_FRAME = 0,
        LCDC_DMA_DUAL_FRAME   = 1
    };

    enum e_LCDC_DMA_BURST : uint32_t
    {
        LCDC_DMA_BURST_1_WORD   = 0,
        LCDC_DMA_BURST_2_WORDS  = 1,
        LCDC_DMA_BURST_4_WORDS  = 2,
        LCDC_DMA_BURST_8_WORDS  = 3,
        LCDC_DMA_BURST_16_WORDS = 4
    };

    enum e_LCDC_DMA_FIFO_READY : uint32_t
    {
        LCDC_DMA_FIFO_8_WORDS   = 0,
        LCDC_DMA_FIFO_16_WORDS  = 1,
        LCDC_DMA_FIFO_32_WORDS  = 2,
        LCDC_DMA_FIFO_64_WORDS  = 3,
        LCDC_DMA_FIFO_128_WORDS = 4,
        LCDC_DMA_FIFO_256_WORDS = 5,
        LCDC_DMA_FIFO_512_WORDS = 6
    };

    /// Frame buffer start/end pointers share the same layout (tables 13-30 to 13-33).
    union LCDC_LCDDMA_FB_ADDR_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t                        :  2; // [1:0] Reserved. The DMA byte address is word-aligned.
            uint32_t ADDR                   : 30; ///< [31:2] High bits of the DMA byte address. Use reg for an aligned full address.
        } b;
    };

    /// OCP target idle and initiator standby policy (table 13-34).
    union LCDC_SYSCONFIG_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t                        :  2; // [1:0] Reserved.
            uint32_t IDLEMODE               :  2; ///< [3:2] Target-side idle policy, see e_LCDC_IDLE_MODE.
            uint32_t STANDBYMODE            :  2; ///< [5:4] DMA initiator standby policy, see e_LCDC_STANDBY_MODE.
            uint32_t                        : 26; // [31:6] Reserved.
        } b;
    };

    enum e_LCDC_IDLE_MODE : uint32_t
    {
        LCDC_IDLE_FORCE = 0, ///< Follow idle requests immediately. Intended for debug.
        LCDC_IDLE_NEVER = 1, ///< Stay out of idle. Intended for debug.
        LCDC_IDLE_SMART = 2  ///< Enter idle when local activity permits. No idle wakeup signaling.
    };

    enum e_LCDC_STANDBY_MODE : uint32_t
    {
        LCDC_STANDBY_FORCE = 0, ///< Put the initiator in standby. Intended for debug.
        LCDC_STANDBY_NEVER = 1, ///< Keep the initiator out of standby. Intended for debug.
        LCDC_STANDBY_SMART = 2  ///< Let local initiator activity determine standby. No initiator wakeup signaling.
    };

    /// Interrupt sources have the same bit positions in all four registers (tables 13-35 to 13-38).
    /// Their read/write semantics are documented on the individual register members below.
    union LCDC_IRQ_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t DONE                   :  1; ///< [0] Raster finished after LCDEN clear, or LIDD DMA frame finished.
            uint32_t RECURRENT_RASTER_DONE  :  1; ///< [1] A complete raster frame reached the output pins.
            uint32_t SYNC_LOST              :  1; ///< [2] Raster frame boundaries and DMA frame markers disagree.
            uint32_t AC_BIAS_COUNT          :  1; ///< [3] STN AC-bias transition counter expired. Clearing permits counting again.
            uint32_t                        :  1; // [4] Reserved.
            uint32_t FIFO_UNDERFLOW         :  1; ///< [5] Pixel output needed data while the DMA FIFO was empty.
            uint32_t PALETTE_LOADED         :  1; ///< [6] DMA finished loading the palette into internal RAM.
            uint32_t                        :  1; // [7] Reserved.
            uint32_t EOF0                   :  1; ///< [8] DMA finished transferring frame buffer 0 to the FIFO.
            uint32_t EOF1                   :  1; ///< [9] DMA finished transferring frame buffer 1 to the FIFO.
            uint32_t                        : 22; // [31:10] Reserved.
        } b;
    };

    /// Enable the LCDC submodule clocks (table 13-39).
    union LCDC_CLKC_ENABLE_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t CORE_CLK_EN            :  1; ///< [0] Enable raster core clock (lcd_clk).
            uint32_t LIDD_CLK_EN            :  1; ///< [1] Enable LIDD submodule clock (lcd_clk).
            uint32_t DMA_CLK_EN             :  1; ///< [2] Enable the DMA submodule clock (L3 domain).
            uint32_t                        : 29; // [31:3] Reserved.
        } b;
    };

    /// Assert software resets by writing 1 and release them by writing 0 (table 13-40).
    union LCDC_CLKC_RESET_reg_t
    {
        uint32_t reg;
        struct
        {
            uint32_t CORE_RST               :  1; ///< [0] Reset the raster core.
            uint32_t LIDD_RST               :  1; ///< [1] Reset the LIDD submodule.
            uint32_t DMA_RST                :  1; ///< [2] Reset the DMA submodule.
            uint32_t MAIN_RST               :  1; ///< [3] Reset the entire LCDC.
            uint32_t                        : 28; // [31:4] Reserved.
        } b;
    };

    struct AM335x_LCDC_Type
    {
        const volatile LCDC_PID_reg_t           PID;                 ///< 0x00 Peripheral ID and revision.
        volatile LCDC_CTRL_reg_t                CTRL;                ///< 0x04 Mode and clock divider.
        const volatile uint32_t                 RESERVED_08;         //  0x08 Reserved.
        volatile LCDC_LIDD_CTRL_reg_t           LIDD_CTRL;           ///< 0x0C LIDD mode, polarity and DMA control.
        volatile LCDC_LIDD_CS_CONF_reg_t        LIDD_CS0_CONF;       ///< 0x10 CS0 bus timing.
        volatile LCDC_LIDD_CS_ADDR_reg_t        LIDD_CS0_ADDR;       ///< 0x14 CS0 address or command bus access.
        volatile LCDC_LIDD_CS_DATA_reg_t        LIDD_CS0_DATA;       ///< 0x18 CS0 data bus access.
        volatile LCDC_LIDD_CS_CONF_reg_t        LIDD_CS1_CONF;       ///< 0x1C CS1 bus timing.
        volatile LCDC_LIDD_CS_ADDR_reg_t        LIDD_CS1_ADDR;       ///< 0x20 CS1 address or command bus access.
        volatile LCDC_LIDD_CS_DATA_reg_t        LIDD_CS1_DATA;       ///< 0x24 CS1 data bus access.
        volatile LCDC_RASTER_CTRL_reg_t         RASTER_CTRL;         ///< 0x28 Raster format and enable.
        volatile LCDC_RASTER_TIMING_0_reg_t     RASTER_TIMING_0;     ///< 0x2C Horizontal timing.
        volatile LCDC_RASTER_TIMING_1_reg_t     RASTER_TIMING_1;     ///< 0x30 Vertical timing.
        volatile LCDC_RASTER_TIMING_2_reg_t     RASTER_TIMING_2;     ///< 0x34 High timing bits, clock edges and polarity.
        volatile LCDC_RASTER_SUBPANEL_reg_t     RASTER_SUBPANEL;     ///< 0x38 Sub-panel control and low default pixel bits.
        volatile LCDC_RASTER_SUBPANEL2_reg_t    RASTER_SUBPANEL2;    ///< 0x3C High threshold and default pixel bits.
        volatile LCDC_LCDDMA_CTRL_reg_t         LCDDMA_CTRL;         ///< 0x40 Built-in DMA control.
        volatile LCDC_LCDDMA_FB_ADDR_reg_t      LCDDMA_FB0_BASE;     ///< 0x44 Buffer 0 start byte address.
        volatile LCDC_LCDDMA_FB_ADDR_reg_t      LCDDMA_FB0_CEILING;  ///< 0x48 Buffer 0 end boundary.
        volatile LCDC_LCDDMA_FB_ADDR_reg_t      LCDDMA_FB1_BASE;     ///< 0x4C Buffer 1 start byte address.
        volatile LCDC_LCDDMA_FB_ADDR_reg_t      LCDDMA_FB1_CEILING;  ///< 0x50 Buffer 1 end boundary.
        volatile LCDC_SYSCONFIG_reg_t           SYSCONFIG;           ///< 0x54 Idle and standby policy.
        volatile LCDC_IRQ_reg_t                 IRQSTATUS_RAW;       ///< 0x58 Read unmasked events. Write 1 to set pending status.
        volatile LCDC_IRQ_reg_t                 IRQSTATUS;           ///< 0x5C Read masked events. Write 1 to acknowledge pending status.
        volatile LCDC_IRQ_reg_t                 IRQENABLE_SET;       ///< 0x60 Read enabled sources. Write 1 to enable.
        volatile LCDC_IRQ_reg_t                 IRQENABLE_CLEAR;     ///< 0x64 Read enabled sources. Write 1 to disable.
        const volatile uint32_t                 RESERVED_68;         //  0x68 Reserved.
        volatile LCDC_CLKC_ENABLE_reg_t         CLKC_ENABLE;         ///< 0x6C Submodule clock gates.
        volatile LCDC_CLKC_RESET_reg_t          CLKC_RESET;          ///< 0x70 Submodule software resets.
    };

    inline AM335x_LCDC_Type* const AM335X_LCDC = reinterpret_cast<AM335x_LCDC_Type*>(AM335x_LCDC_BASE);

    static_assert(offsetof(AM335x_LCDC_Type, PID)              == 0x00);
    static_assert(offsetof(AM335x_LCDC_Type, CTRL)             == 0x04);
    static_assert(offsetof(AM335x_LCDC_Type, RESERVED_08)      == 0x08);
    static_assert(offsetof(AM335x_LCDC_Type, LIDD_CTRL)        == 0x0C);
    static_assert(offsetof(AM335x_LCDC_Type, LIDD_CS0_CONF)    == 0x10);
    static_assert(offsetof(AM335x_LCDC_Type, LIDD_CS0_ADDR)    == 0x14);
    static_assert(offsetof(AM335x_LCDC_Type, LIDD_CS0_DATA)    == 0x18);
    static_assert(offsetof(AM335x_LCDC_Type, LIDD_CS1_CONF)    == 0x1C);
    static_assert(offsetof(AM335x_LCDC_Type, LIDD_CS1_ADDR)    == 0x20);
    static_assert(offsetof(AM335x_LCDC_Type, LIDD_CS1_DATA)    == 0x24);
    static_assert(offsetof(AM335x_LCDC_Type, RASTER_CTRL)      == 0x28);
    static_assert(offsetof(AM335x_LCDC_Type, RASTER_TIMING_0)  == 0x2C);
    static_assert(offsetof(AM335x_LCDC_Type, RASTER_TIMING_1)  == 0x30);
    static_assert(offsetof(AM335x_LCDC_Type, RASTER_TIMING_2)  == 0x34);
    static_assert(offsetof(AM335x_LCDC_Type, RASTER_SUBPANEL)  == 0x38);
    static_assert(offsetof(AM335x_LCDC_Type, RASTER_SUBPANEL2) == 0x3C);
    static_assert(offsetof(AM335x_LCDC_Type, LCDDMA_CTRL)      == 0x40);
    static_assert(offsetof(AM335x_LCDC_Type, LCDDMA_FB0_BASE)  == 0x44);
    static_assert(offsetof(AM335x_LCDC_Type, LCDDMA_FB0_CEILING) == 0x48);
    static_assert(offsetof(AM335x_LCDC_Type, LCDDMA_FB1_BASE)  == 0x4C);
    static_assert(offsetof(AM335x_LCDC_Type, LCDDMA_FB1_CEILING) == 0x50);
    static_assert(offsetof(AM335x_LCDC_Type, SYSCONFIG)        == 0x54);
    static_assert(offsetof(AM335x_LCDC_Type, IRQSTATUS_RAW)    == 0x58);
    static_assert(offsetof(AM335x_LCDC_Type, IRQSTATUS)        == 0x5C);
    static_assert(offsetof(AM335x_LCDC_Type, IRQENABLE_SET)    == 0x60);
    static_assert(offsetof(AM335x_LCDC_Type, IRQENABLE_CLEAR)  == 0x64);
    static_assert(offsetof(AM335x_LCDC_Type, RESERVED_68)      == 0x68);
    static_assert(offsetof(AM335x_LCDC_Type, CLKC_ENABLE)      == 0x6C);
    static_assert(offsetof(AM335x_LCDC_Type, CLKC_RESET)       == 0x70);
    static_assert(sizeof(AM335x_LCDC_Type) == 0x74);
    static_assert(alignof(AM335x_LCDC_Type) == alignof(uint32_t));
}

#endif
