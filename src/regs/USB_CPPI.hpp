#ifndef AM335X_REGS_USB_CPPI_HPP
#define AM335X_REGS_USB_CPPI_HPP

#include <cstddef>
#include <cstdint>

#include "USB.hpp"

namespace REGS::USB
{
    // AM335x TRM (SPRUH73Q) USB CPPI 4.1 DMA register maps:
    //   - Section 16.4.1 (Table 16-29):  USBSS DMA IRQ & threshold registers (0x47400000)
    //   - Section 16.4.5 (Table 16-163): CPPI_DMA controller & 30 channels  (0x47402000)
    //   - Section 16.4.6 (Table 16-287): CPPI_DMA_SCHEDULER                 (0x47403000)
    //   - Section 16.4.7 (Table 16-290): QUEUE_MGR (8 regions, 156 queues)  (0x47404000)
    // Header-only register views: zero code/data footprint unless referenced.

    inline constexpr uintptr_t AM335x_USB_CPPI_DMA_BASE   = 0x47402000u;
    inline constexpr uintptr_t AM335x_USB_CPPI_SCHED_BASE = 0x47403000u;
    inline constexpr uintptr_t AM335x_USB_QUEUE_MGR_BASE  = 0x47404000u;

    inline constexpr size_t CPPI_DMA_CHANNEL_COUNT        = 30u;   // 0..14: USB0 EP1..15; 15..29: USB1 EP1..15
    inline constexpr size_t CPPI_SCHED_WORD_COUNT         = 64u;   // 256 entries (4 per 32-bit word)
    inline constexpr size_t QMGR_FDBSC_COUNT              = 8u;    // 32 starvation counters (4 per word)
    inline constexpr size_t QMGR_PEND_COUNT               = 5u;    // 160 pending bits (queues 0..155)
    inline constexpr size_t QMGR_MEM_REGION_COUNT         = 8u;    // Descriptor memory regions 0..7
    inline constexpr size_t QMGR_QUEUE_COUNT              = 156u;  // Queues 0..155

    // =========================================================================
    // USBSS DMA Interrupt & Threshold Registers (TI TRM Table 16-29)
    // =========================================================================

    /// USBSS DMA IRQ status/enable/clear bitmap. Reset 0 (TI TRM Tables 16-32..16-35).
    union USBSS_IRQ_reg_t
    {
        struct
        {
            uint32_t RX_SOP_STARVATION      :  1; ///< [0] Queue manager failed to allocate RX SOP buffer.
            uint32_t RX_MOP_STARVATION      :  1; ///< [1] Queue manager failed to allocate RX MOP buffer.
            uint32_t PD_CMP_FLAG            :  1; ///< [2] Packet completed and Packet Descriptor pushed to QMGR.
            uint32_t                        :  5; // [7:3] Reserved.
            uint32_t TX_PKT_CMP_0           :  1; ///< [8] USB0 TX CPPI DMA packet completion.
            uint32_t RX_PKT_CMP_0           :  1; ///< [9] USB0 RX CPPI DMA packet completion.
            uint32_t TX_PKT_CMP_1           :  1; ///< [10] USB1 TX CPPI DMA packet completion.
            uint32_t RX_PKT_CMP_1           :  1; ///< [11] USB1 RX CPPI DMA packet completion.
            uint32_t                        : 20; // [31:12] Reserved.
        } b;
        uint32_t reg;
    };

    /// Packed 4-endpoint DMA or Frame threshold word (TI TRM Tables 16-36..16-51, 16-54..16-69).
    /// In word 0 of each group, EP_0 corresponds to reserved bits [7:0] and EP_1..3 to EP1..EP3.
    union USBSS_THOLD_WORD_reg_t
    {
        struct
        {
            uint32_t EP_0                   :  8; ///< [7:0] (RW) Threshold for EP 4*k + 0 (reserved in word 0).
            uint32_t EP_1                   :  8; ///< [15:8] (RW) Threshold for EP 4*k + 1.
            uint32_t EP_2                   :  8; ///< [23:16] (RW) Threshold for EP 4*k + 2.
            uint32_t EP_3                   :  8; ///< [31:24] (RW) Threshold for EP 4*k + 3.
        } b;
        uint32_t reg;
    };

    /// Per-endpoint DMA or Frame threshold enable bitmap for one USB port
    /// (TI TRM Tables 16-52, 16-53, 16-70, 16-71).
    union USBSS_THOLD_ENABLE_reg_t
    {
        struct
        {
            uint32_t                        :  1; // [0] Reserved.
            uint32_t TX_EP                  : 15; ///< [15:1] (RW) Enable bit per TX endpoint 1..15 (bit n = EP n).
            uint32_t                        :  1; // [16] Reserved.
            uint32_t RX_EP                  : 15; ///< [31:17] (RW) Enable bit per RX endpoint 1..15 (bit 16+n = EP n).
        } b;
        uint32_t reg;
    };

    /// USBSS DMA interrupt and threshold view at AM335x_USBSS_BASE (0x47400000).
    struct AM335x_USBSS_DMA_Type
    {
        volatile const USB_REV_reg_t            REVREG;            // 0x000
        uint8_t reserved_004[0xC];
        volatile       USBSS_SYSCONFIG_reg_t    SYSCONFIG;         // 0x010
        uint8_t reserved_014[0x10];                                // Legacy +0x020 EOI reserved in SPRUH73Q.
        volatile       USBSS_IRQ_reg_t          IRQSTATRAW;        // 0x024
        volatile       USBSS_IRQ_reg_t          IRQSTAT;           // 0x028
        volatile       USBSS_IRQ_reg_t          IRQENABLER;        // 0x02C
        volatile       USBSS_IRQ_reg_t          IRQCLEARR;         // 0x030
        uint8_t reserved_034[0xCC];
        volatile       USBSS_THOLD_WORD_reg_t   IRQDMATHOLDTX0[4]; // 0x100..0x10C
        volatile       USBSS_THOLD_WORD_reg_t   IRQDMATHOLDRX0[4]; // 0x110..0x11C
        volatile       USBSS_THOLD_WORD_reg_t   IRQDMATHOLDTX1[4]; // 0x120..0x12C
        volatile       USBSS_THOLD_WORD_reg_t   IRQDMATHOLDRX1[4]; // 0x130..0x13C
        volatile       USBSS_THOLD_ENABLE_reg_t IRQDMAENABLE0;     // 0x140
        volatile       USBSS_THOLD_ENABLE_reg_t IRQDMAENABLE1;     // 0x144
        uint8_t reserved_148[0xB8];
        volatile       USBSS_THOLD_WORD_reg_t   IRQFRAMETHOLDTX0[4]; // 0x200..0x20C
        volatile       USBSS_THOLD_WORD_reg_t   IRQFRAMETHOLDRX0[4]; // 0x210..0x21C
        volatile       USBSS_THOLD_WORD_reg_t   IRQFRAMETHOLDTX1[4]; // 0x220..0x22C
        volatile       USBSS_THOLD_WORD_reg_t   IRQFRAMETHOLDRX1[4]; // 0x230..0x23C
        volatile       USBSS_THOLD_ENABLE_reg_t IRQFRAMEENABLE0;   // 0x240
        volatile       USBSS_THOLD_ENABLE_reg_t IRQFRAMEENABLE1;   // 0x244
    };

    // =========================================================================
    // CPPI_DMA Controller Registers (TI TRM section 16.4.5, Table 16-163)
    // =========================================================================

    /// CPPI DMA revision register. Offset 0x000, reset 0x00530901 (TI TRM Table 16-164).
    union CPPI_DMAREVID_reg_t
    {
        struct
        {
            uint32_t REVMIN                 :  8; ///< [7:0] (R) Minor revision.
            uint32_t REVMAJ                 :  3; ///< [10:8] (R) Major revision.
            uint32_t REVRTL                 :  5; ///< [15:11] (R) RTL revision.
            uint32_t MODID                  : 14; ///< [29:16] (R) Module ID.
            uint32_t                        :  2; // [31:30] Reserved.
        } b;
        uint32_t reg;
    };

    /// Teardown free descriptor queue control. Offset 0x004, reset 0 (TI TRM Table 16-165).
    union CPPI_TDFDQ_reg_t
    {
        struct
        {
            uint32_t TD_DESC_QNUM           : 12; ///< [11:0] (RW) Queue number for teardown descriptor allocation.
            uint32_t TD_DESC_QMGR           :  2; ///< [13:12] (RW) Queue manager index (0..3).
            uint32_t                        : 18; // [31:14] Reserved.
        } b;
        uint32_t reg;
    };

    /// CPPI DMA emulation control. Offset 0x008, reset 0 (TI TRM Table 16-166).
    union CPPI_DMAEMU_reg_t
    {
        struct
        {
            uint32_t FREE                   :  1; ///< [0] (RW) Emulation suspend enable.
            uint32_t SOFT                   :  1; ///< [1] (RW) Emulation pause request control.
            uint32_t                        : 30; // [31:2] Reserved.
        } b;
        uint32_t reg;
    };

    /// TX channel N global configuration register. Channel offset +0x00 (TI TRM Table 16-167).
    union CPPI_TXGCR_reg_t
    {
        struct
        {
            uint32_t TX_DEFAULT_QNUM        : 12; ///< [11:0] (W) Default completion queue for teardown descriptors.
            uint32_t TX_DEFAULT_QMGR        :  2; ///< [13:12] (W) Default queue manager for teardown descriptors.
            uint32_t                        : 16; // [29:14] Reserved.
            uint32_t TX_TEARDOWN            :  1; ///< [30] (RW) Set 1 to request channel teardown.
            uint32_t TX_ENABLE              :  1; ///< [31] (RW) 1 enables TX channel; cleared when teardown completes.
        } b;
        uint32_t reg;
    };

    /// RX channel N global configuration register. Channel offset +0x08 (TI TRM Table 16-168).
    union CPPI_RXGCR_reg_t
    {
        struct
        {
            uint32_t RX_DEFAULT_RQ_QNUM     : 12; ///< [11:0] (W) Default receive completion queue number.
            uint32_t RX_DEFAULT_RQ_QMGR     :  2; ///< [13:12] (W) Default receive queue manager index.
            uint32_t RX_DEFAULT_DESC_TYPE   :  2; ///< [15:14] (W) Default descriptor type (1 = Host; 0,2,3 reserved).
            uint32_t RX_SOP_OFFSET          :  8; ///< [23:16] (W) Bytes skipped at start of SOP buffer (0..255).
            uint32_t RX_ERROR_HANDLING      :  1; ///< [24] (W) Starvation mode: 0 drop/reclaim, 1 retry allocation.
            uint32_t                        :  4; // [28:25] Reserved.
            uint32_t RX_PAUSE               :  1; ///< [29] (RW) Suspend RX channel when set.
            uint32_t RX_TEARDOWN            :  1; ///< [30] (RW) Request/status of RX channel teardown.
            uint32_t RX_ENABLE              :  1; ///< [31] (RW) 1 enables RX channel; cleared when teardown completes.
        } b;
        uint32_t reg;
    };

    /// RX channel N host packet configuration register A (FDQ0 & FDQ1). Offset +0x0C (Table 16-169).
    union CPPI_RXHPCRA_reg_t
    {
        struct
        {
            uint32_t RX_HOST_FDQ0_QNUM      : 12; ///< [11:0] (W) Free descriptor queue for 1st RX buffer.
            uint32_t RX_HOST_FDQ0_QMGR      :  2; ///< [13:12] (W) Queue manager for 1st RX buffer.
            uint32_t                        :  2; // [15:14] Reserved.
            uint32_t RX_HOST_FDQ1_QNUM      : 12; ///< [27:16] (W) Free descriptor queue for 2nd RX buffer.
            uint32_t RX_HOST_FDQ1_QMGR      :  2; ///< [29:28] (W) Queue manager for 2nd RX buffer.
            uint32_t                        :  2; // [31:30] Reserved.
        } b;
        uint32_t reg;
    };

    /// RX channel N host packet configuration register B (FDQ2 & FDQ3). Offset +0x10 (Table 16-170).
    union CPPI_RXHPCRB_reg_t
    {
        struct
        {
            uint32_t RX_HOST_FDQ2_QNUM      : 12; ///< [11:0] (W) Free descriptor queue for 3rd RX buffer.
            uint32_t RX_HOST_FDQ2_QMGR      :  2; ///< [13:12] (W) Queue manager for 3rd RX buffer.
            uint32_t                        :  2; // [15:14] Reserved.
            uint32_t RX_HOST_FDQ3_QNUM      : 12; ///< [27:16] (W) Free descriptor queue for 4th+ RX buffers.
            uint32_t RX_HOST_FDQ3_QMGR      :  2; ///< [29:28] (W) Queue manager for 4th+ RX buffers.
            uint32_t                        :  2; // [31:30] Reserved.
        } b;
        uint32_t reg;
    };

    /// One CPPI 4.1 DMA channel register block (stride 0x20 bytes).
    struct CPPI_DMA_CHANNEL_Type
    {
        volatile       CPPI_TXGCR_reg_t         TXGCR;         // +0x00
        uint8_t reserved_004[0x4];
        volatile       CPPI_RXGCR_reg_t         RXGCR;         // +0x08
        volatile       CPPI_RXHPCRA_reg_t       RXHPCRA;       // +0x0C
        volatile       CPPI_RXHPCRB_reg_t       RXHPCRB;       // +0x10
        uint8_t reserved_014[0xC];
    };

    /// CPPI_DMA register map at 0x47402000 (TI TRM Table 16-163).
    struct AM335x_USB_CPPI_DMA_Type
    {
        volatile const CPPI_DMAREVID_reg_t      DMAREVID;      // 0x000
        volatile       CPPI_TDFDQ_reg_t         TDFDQ;         // 0x004
        volatile       CPPI_DMAEMU_reg_t        DMAEMU;        // 0x008
        uint8_t reserved_00c[0x7F4];
        volatile       CPPI_DMA_CHANNEL_Type    CH[CPPI_DMA_CHANNEL_COUNT]; // 0x800..0xBC0
    };

    // =========================================================================
    // CPPI_DMA_SCHEDULER Registers (TI TRM section 16.4.6, Table 16-287)
    // =========================================================================

    /// CPPI DMA scheduler control. Offset 0x000 (USBSS +0x3000), reset 0 (TI TRM Table 16-288).
    union CPPI_SCHED_CTRL_reg_t
    {
        struct
        {
            uint32_t LAST_ENTRY             :  8; ///< [7:0] (RW) Last valid table entry index (0 = 1 entry .. 255 = 256 entries).
            uint32_t                        : 23; // [30:8] Reserved.
            uint32_t ENABLE                 :  1; ///< [31] (RW) 1 enables scheduler after table is initialized.
        } b;
        uint32_t reg;
    };

    /// Four packed scheduler table entries (WORD_0..WORD_63, offset 0x800..0x8FC, Table 16-289).
    union CPPI_SCHED_WORD_reg_t
    {
        struct
        {
            uint32_t ENTRY0_CHANNEL         :  5; ///< [4:0] (RW) Channel number for slot 0.
            uint32_t                        :  2; // [6:5] Reserved.
            uint32_t ENTRY0_RXTX            :  1; ///< [7] (W) Slot 0 direction: 0 = TX, 1 = RX.
            uint32_t ENTRY1_CHANNEL         :  5; ///< [12:8] (RW) Channel number for slot 1.
            uint32_t                        :  2; // [14:13] Reserved.
            uint32_t ENTRY1_RXTX            :  1; ///< [15] (W) Slot 1 direction: 0 = TX, 1 = RX.
            uint32_t ENTRY2_CHANNEL         :  5; ///< [20:16] (RW) Channel number for slot 2.
            uint32_t                        :  2; // [22:21] Reserved.
            uint32_t ENTRY2_RXTX            :  1; ///< [23] (W) Slot 2 direction: 0 = TX, 1 = RX.
            uint32_t ENTRY3_CHANNEL         :  5; ///< [28:24] (RW) Channel number for slot 3.
            uint32_t                        :  2; // [30:29] Reserved.
            uint32_t ENTRY3_RXTX            :  1; ///< [31] (W) Slot 3 direction: 0 = TX, 1 = RX.
        } b;
        uint32_t reg;
    };

    /// CPPI_DMA_SCHEDULER register map at 0x47403000 (TI TRM Table 16-287).
    struct AM335x_USB_CPPI_SCHED_Type
    {
        volatile       CPPI_SCHED_CTRL_reg_t    DMA_SCHED_CTRL; // 0x000
        uint8_t reserved_004[0x7FC];
        volatile       CPPI_SCHED_WORD_reg_t    WORD[CPPI_SCHED_WORD_COUNT]; // 0x800..0x8FC
    };

    // =========================================================================
    // QUEUE_MGR Registers (TI TRM section 16.4.7, Table 16-290)
    // =========================================================================

    /// Queue Manager revision register. Offset 0x0000, reset 0x4E530800 (TI TRM Table 16-291).
    union QMGR_REVID_reg_t
    {
        struct
        {
            uint32_t REVMIN                 :  6; ///< [5:0] (R) Minor revision.
            uint32_t REVCUSTOM              :  2; ///< [7:6] (R) Custom revision.
            uint32_t REVMAJ                 :  3; ///< [10:8] (R) Major revision.
            uint32_t REVRTL                 :  5; ///< [15:11] (R) RTL revision.
            uint32_t FUNCTION               : 12; ///< [27:16] (R) Function code.
            uint32_t                        :  2; // [29:28] Reserved.
            uint32_t SCHEME                 :  2; ///< [31:30] (R) Revision scheme.
        } b;
        uint32_t reg;
    };

    /// Queue Manager queue diversion register (QMGRRST). Offset 0x0008, reset 0 (Table 16-292).
    union QMGR_DIVERSION_reg_t
    {
        struct
        {
            uint32_t SOURCE_QNUM            : 14; ///< [13:0] (W) Source queue number.
            uint32_t                        :  2; // [15:14] Reserved.
            uint32_t DEST_QNUM              : 14; ///< [29:16] (W) Destination queue number.
            uint32_t                        :  1; // [30] Reserved.
            uint32_t HEAD_TAIL              :  1; ///< [31] (W) Merge position: 0 = head, 1 = tail.
        } b;
        uint32_t reg;
    };

    /// Free descriptor/buffer starvation counters (4 queues per word, read-to-clear, Table 16-293).
    union QMGR_FDBSC_reg_t
    {
        struct
        {
            uint32_t Q0_STARVE_CNT          :  8; ///< [7:0] (R, clear-on-read) Starvation count for FDBQ 4*k + 0.
            uint32_t Q1_STARVE_CNT          :  8; ///< [15:8] (R, clear-on-read) Starvation count for FDBQ 4*k + 1.
            uint32_t Q2_STARVE_CNT          :  8; ///< [23:16] (R, clear-on-read) Starvation count for FDBQ 4*k + 2.
            uint32_t Q3_STARVE_CNT          :  8; ///< [31:24] (R, clear-on-read) Starvation count for FDBQ 4*k + 3.
        } b;
        uint32_t reg;
    };

    /// Linking RAM region base address (LRAM0BASE / LRAM1BASE, Tables 16-301 and 16-303).
    union QMGR_LRAM_BASE_reg_t
    {
        struct
        {
            uint32_t                        :  2; // [1:0] Reserved (32-bit word alignment).
            uint32_t BASE                   : 30; ///< [31:2] (RW) Word-aligned base address of linking RAM region.
        } b;
        uint32_t reg;
    };

    /// Linking RAM region 0 entry count (LRAM0SIZE, offset 0x0084, Table 16-302).
    union QMGR_LRAM0_SIZE_reg_t
    {
        struct
        {
            uint32_t REGION0_SIZE           : 14; ///< [13:0] (RW) Number of descriptor linking entries in region 0.
            uint32_t                        : 18; // [31:14] Reserved.
        } b;
        uint32_t reg;
    };

    /// Queue pending status bitmap (PEND0..PEND4, 32 queues per word, Tables 16-304..16-308).
    union QMGR_PEND_reg_t
    {
        struct
        {
            uint32_t QPEND                  : 32; ///< [31:0] (R) Bit i = 1 when queue (32*k + i) is non-empty.
        } b;
        uint32_t reg;
    };

    /// Descriptor memory region R base address (QMEMRBASE0..7, Table 16-309).
    union QMGR_MEMRBASE_reg_t
    {
        struct
        {
            uint32_t                        :  5; // [4:0] Reserved (32-byte alignment).
            uint32_t REG                    : 27; ///< [31:5] (RW) Base address of descriptor memory region R.
        } b;
        uint32_t reg;
    };

    /// Descriptor memory region R control (QMEMCTRL0..7, Table 16-310).
    union QMGR_MEMCTRL_reg_t
    {
        struct
        {
            uint32_t REG_SIZE               :  3; ///< [2:0] (RW) Region size = 2^(5 + REG_SIZE) descriptors.
            uint32_t                        :  5; // [7:3] Reserved.
            uint32_t DESC_SIZE              :  4; ///< [11:8] (RW) Descriptor size = 2^(5 + DESC_SIZE) bytes (0..8 valid).
            uint32_t                        :  4; // [15:12] Reserved.
            uint32_t START_INDEX            : 14; ///< [29:16] (RW) First linking RAM index for this memory region.
            uint32_t                        :  2; // [31:30] Reserved.
        } b;
        uint32_t reg;
    };

    /// Descriptor memory region R configuration block (stride 0x10 bytes).
    struct QMGR_MEMREG_Type
    {
        volatile       QMGR_MEMRBASE_reg_t      RBASE;         // +0x00
        volatile       QMGR_MEMCTRL_reg_t       CTRL;          // +0x04
        uint8_t reserved_008[0x8];
    };

    /// Queue N Register A / Status A: queued entry count (Tables 16-325, 16-949).
    union QMGR_QUEUE_A_reg_t
    {
        struct
        {
            uint32_t QUEUE_ENTRY_COUNT      : 14; ///< [13:0] (R) Number of packets currently queued.
            uint32_t                        : 18; // [31:14] Reserved.
        } b;
        uint32_t reg;
    };

    /// Queue N Register B / Status B: queued total byte count (Tables 16-326, 16-950).
    union QMGR_QUEUE_B_reg_t
    {
        struct
        {
            uint32_t QUEUE_BYTE_COUNT       : 28; ///< [27:0] (R) Total bytes across all packets in the queue.
            uint32_t                        :  4; // [31:28] Reserved.
        } b;
        uint32_t reg;
    };

    /// Queue N Register C / Status C: head/tail push control and packet size (Tables 16-327, 16-951).
    union QMGR_QUEUE_C_reg_t
    {
        struct
        {
            uint32_t PACKET_SIZE            : 14; ///< [13:0] (RW / R in status) Packet size in bytes.
            uint32_t                        : 17; // [30:14] Reserved.
            uint32_t HEAD_TAIL              :  1; ///< [31] (W, mailbox only) 0 push to tail, 1 push to head.
        } b;
        uint32_t reg;
    };

    /// Queue N Register D: descriptor push/pop mailbox (Table 16-328).
    /// Writing pushes a descriptor; reading pops the head descriptor (returns 0 if empty).
    union QMGR_QUEUE_D_reg_t
    {
        struct
        {
            uint32_t DESC_SIZE              :  5; ///< [4:0] (RW) Encoded descriptor size: 24 + 4*DESC_SIZE bytes.
            uint32_t DESC_PTR               : 27; ///< [31:5] (RW) 32-byte aligned descriptor address (0 if empty).
        } b;
        uint32_t reg;
    };

    /// One Queue Manager push/pop mailbox block (stride 0x10 bytes, queues 0..155).
    struct QMGR_QUEUE_Type
    {
        volatile const QMGR_QUEUE_A_reg_t       A;             // +0x00
        volatile const QMGR_QUEUE_B_reg_t       B;             // +0x04
        volatile       QMGR_QUEUE_C_reg_t       C;             // +0x08
        volatile       QMGR_QUEUE_D_reg_t       D;             // +0x0C
    };

    /// One Queue Manager non-destructive status block (stride 0x10 bytes, queues 0..155).
    struct QMGR_QUEUE_STATUS_Type
    {
        volatile const QMGR_QUEUE_A_reg_t       A;             // +0x00
        volatile const QMGR_QUEUE_B_reg_t       B;             // +0x04
        volatile const QMGR_QUEUE_C_reg_t       C;             // +0x08
        uint8_t reserved_00c[0x4];
    };

    /// QUEUE_MGR register map at 0x47404000 (TI TRM Table 16-290).
    struct AM335x_USB_QUEUE_MGR_Type
    {
        volatile const QMGR_REVID_reg_t         QMGRREVID;     // 0x0000
        uint8_t reserved_0004[0x4];
        volatile       QMGR_DIVERSION_reg_t     QMGRRST;       // 0x0008
        uint8_t reserved_000c[0x14];
        volatile const QMGR_FDBSC_reg_t         FDBSC[QMGR_FDBSC_COUNT]; // 0x0020..0x003C
        uint8_t reserved_0040[0x40];
        volatile       QMGR_LRAM_BASE_reg_t     LRAM0BASE;     // 0x0080
        volatile       QMGR_LRAM0_SIZE_reg_t    LRAM0SIZE;     // 0x0084
        volatile       QMGR_LRAM_BASE_reg_t     LRAM1BASE;     // 0x0088
        uint8_t reserved_008c[0x4];
        volatile const QMGR_PEND_reg_t          PEND[QMGR_PEND_COUNT]; // 0x0090..0x00A0
        uint8_t reserved_00a4[0xF5C];
        volatile       QMGR_MEMREG_Type         MEMREG[QMGR_MEM_REGION_COUNT]; // 0x1000..0x107F
        uint8_t reserved_1080[0xF80];
        volatile       QMGR_QUEUE_Type          QUEUE[QMGR_QUEUE_COUNT]; // 0x2000..0x29BF
        uint8_t reserved_29c0[0x640];
        volatile const QMGR_QUEUE_STATUS_Type   QUEUE_STATUS[QMGR_QUEUE_COUNT]; // 0x3000..0x39BF
    };

    // =========================================================================
    // Compile-time layout verification
    // =========================================================================

    static_assert(sizeof(USBSS_IRQ_reg_t) == 4);
    static_assert(sizeof(USBSS_THOLD_WORD_reg_t) == 4);
    static_assert(sizeof(USBSS_THOLD_ENABLE_reg_t) == 4);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, REVREG) == 0x000);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, SYSCONFIG) == 0x010);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQSTATRAW) == 0x024);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQSTAT) == 0x028);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQENABLER) == 0x02C);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQCLEARR) == 0x030);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQDMATHOLDTX0) == 0x100);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQDMATHOLDRX0) == 0x110);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQDMATHOLDTX1) == 0x120);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQDMATHOLDRX1) == 0x130);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQDMAENABLE0) == 0x140);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQDMAENABLE1) == 0x144);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQFRAMETHOLDTX0) == 0x200);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQFRAMETHOLDRX0) == 0x210);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQFRAMETHOLDTX1) == 0x220);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQFRAMETHOLDRX1) == 0x230);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQFRAMEENABLE0) == 0x240);
    static_assert(offsetof(AM335x_USBSS_DMA_Type, IRQFRAMEENABLE1) == 0x244);
    static_assert(sizeof(AM335x_USBSS_DMA_Type) == 0x248);

    static_assert(sizeof(CPPI_DMAREVID_reg_t) == 4);
    static_assert(sizeof(CPPI_TDFDQ_reg_t) == 4);
    static_assert(sizeof(CPPI_DMAEMU_reg_t) == 4);
    static_assert(sizeof(CPPI_TXGCR_reg_t) == 4);
    static_assert(sizeof(CPPI_RXGCR_reg_t) == 4);
    static_assert(sizeof(CPPI_RXHPCRA_reg_t) == 4);
    static_assert(sizeof(CPPI_RXHPCRB_reg_t) == 4);
    static_assert(offsetof(CPPI_DMA_CHANNEL_Type, TXGCR) == 0x00);
    static_assert(offsetof(CPPI_DMA_CHANNEL_Type, RXGCR) == 0x08);
    static_assert(offsetof(CPPI_DMA_CHANNEL_Type, RXHPCRA) == 0x0C);
    static_assert(offsetof(CPPI_DMA_CHANNEL_Type, RXHPCRB) == 0x10);
    static_assert(sizeof(CPPI_DMA_CHANNEL_Type) == 0x20);
    static_assert(offsetof(AM335x_USB_CPPI_DMA_Type, DMAREVID) == 0x000);
    static_assert(offsetof(AM335x_USB_CPPI_DMA_Type, TDFDQ) == 0x004);
    static_assert(offsetof(AM335x_USB_CPPI_DMA_Type, DMAEMU) == 0x008);
    static_assert(offsetof(AM335x_USB_CPPI_DMA_Type, CH) == 0x800);
    static_assert(sizeof(AM335x_USB_CPPI_DMA_Type) == 0xBC0);

    static_assert(sizeof(CPPI_SCHED_CTRL_reg_t) == 4);
    static_assert(sizeof(CPPI_SCHED_WORD_reg_t) == 4);
    static_assert(offsetof(AM335x_USB_CPPI_SCHED_Type, DMA_SCHED_CTRL) == 0x000);
    static_assert(offsetof(AM335x_USB_CPPI_SCHED_Type, WORD) == 0x800);
    static_assert(sizeof(AM335x_USB_CPPI_SCHED_Type) == 0x900);

    static_assert(sizeof(QMGR_REVID_reg_t) == 4);
    static_assert(sizeof(QMGR_DIVERSION_reg_t) == 4);
    static_assert(sizeof(QMGR_FDBSC_reg_t) == 4);
    static_assert(sizeof(QMGR_LRAM_BASE_reg_t) == 4);
    static_assert(sizeof(QMGR_LRAM0_SIZE_reg_t) == 4);
    static_assert(sizeof(QMGR_PEND_reg_t) == 4);
    static_assert(sizeof(QMGR_MEMRBASE_reg_t) == 4);
    static_assert(sizeof(QMGR_MEMCTRL_reg_t) == 4);
    static_assert(sizeof(QMGR_MEMREG_Type) == 0x10);
    static_assert(sizeof(QMGR_QUEUE_A_reg_t) == 4);
    static_assert(sizeof(QMGR_QUEUE_B_reg_t) == 4);
    static_assert(sizeof(QMGR_QUEUE_C_reg_t) == 4);
    static_assert(sizeof(QMGR_QUEUE_D_reg_t) == 4);
    static_assert(sizeof(QMGR_QUEUE_Type) == 0x10);
    static_assert(sizeof(QMGR_QUEUE_STATUS_Type) == 0x10);
    static_assert(offsetof(AM335x_USB_QUEUE_MGR_Type, QMGRREVID) == 0x0000);
    static_assert(offsetof(AM335x_USB_QUEUE_MGR_Type, QMGRRST) == 0x0008);
    static_assert(offsetof(AM335x_USB_QUEUE_MGR_Type, FDBSC) == 0x0020);
    static_assert(offsetof(AM335x_USB_QUEUE_MGR_Type, LRAM0BASE) == 0x0080);
    static_assert(offsetof(AM335x_USB_QUEUE_MGR_Type, LRAM0SIZE) == 0x0084);
    static_assert(offsetof(AM335x_USB_QUEUE_MGR_Type, LRAM1BASE) == 0x0088);
    static_assert(offsetof(AM335x_USB_QUEUE_MGR_Type, PEND) == 0x0090);
    static_assert(offsetof(AM335x_USB_QUEUE_MGR_Type, MEMREG) == 0x1000);
    static_assert(offsetof(AM335x_USB_QUEUE_MGR_Type, QUEUE) == 0x2000);
    static_assert(offsetof(AM335x_USB_QUEUE_MGR_Type, QUEUE_STATUS) == 0x3000);
    static_assert(sizeof(AM335x_USB_QUEUE_MGR_Type) == 0x39C0);

    inline auto* const AM335x_USBSS_DMA      = reinterpret_cast<AM335x_USBSS_DMA_Type*>(AM335x_USBSS_BASE);
    inline auto* const AM335x_USB_CPPI_DMA   = reinterpret_cast<AM335x_USB_CPPI_DMA_Type*>(AM335x_USB_CPPI_DMA_BASE);
    inline auto* const AM335x_USB_CPPI_SCHED = reinterpret_cast<AM335x_USB_CPPI_SCHED_Type*>(AM335x_USB_CPPI_SCHED_BASE);
    inline auto* const AM335x_USB_QUEUE_MGR  = reinterpret_cast<AM335x_USB_QUEUE_MGR_Type*>(AM335x_USB_QUEUE_MGR_BASE);
} // namespace REGS::USB

#endif // AM335X_REGS_USB_CPPI_HPP
