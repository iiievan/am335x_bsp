#ifndef AM335X_REGS_I2C_HPP
#define AM335X_REGS_I2C_HPP

#include <cstddef>
#include <cstdint>

namespace REGS::I2C
{
    inline constexpr uintptr_t AM335x_I2C_0_BASE = 0x44E0B000u;
    inline constexpr uintptr_t AM335x_I2C_1_BASE = 0x4802A000u;
    inline constexpr uintptr_t AM335x_I2C_2_BASE = 0x4819C000u;

    // AM335x TRM (SPRUH73Q), sections 21.4.1.1–21.4.1.31.

    /// Low revision word. Identifies the controller implementation (TRM table 21-9).
    union I2C_REVNB_LO_reg_t
    {
        struct
        {
            uint32_t MINOR                :  6; ///< [0..5] Minor Revision. This field changes when features are scaled up or down.
            uint32_t CUSTOM               :  2; ///< [6..7] Indicates a special version for a particular device. [0 if non-custom.]
            uint32_t MAJOR                :  3; ///< [8..10] Major Revision. This field changes when there is a major feature change.
            uint32_t RTL                  :  5; ///< [11..15] RTL Version.
            uint32_t                      : 16; // [16..31] Reserved
        } b;
        uint32_t reg;
    };

    /// High revision word. Identifies the register scheme and controller family.
    union I2C_REVNB_HI_reg_t
    {
        struct
        {
            uint32_t FUNC                 : 12; ///< [0..11] Function: Indicates a software compatible module family.
            uint32_t                      :  2; // [12..13] Reserved.
            uint32_t SCHEME               :  2; ///< [14..15] Used to distinguish between old Scheme and current. Spare bit to encode future schemes.
            uint32_t                      : 16; // [16..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Peripheral reset, internal auto-idle, wakeup and idle clock policy.
    union I2C_SYSC_reg_t
    {
        struct
        {
            uint32_t AUTOIDLE             :  1; ///< [0] Allow the controller to gate its internal clock when idle.
            uint32_t SRST                 :  1; ///< [1] Write 1 for module soft reset. Reads as 0. Completion is reported by SYSS.RDONE.
            uint32_t ENAWAKEUP            :  1; ///< [2] Global enable for module wakeup. Source enables are in WE and DMA wake registers.
            uint32_t IDLEMODE             :  2; ///< [3..4] 0 force idle, 1 no idle, 2 smart idle, 3 smart idle with wakeup (I2C0 only).
            uint32_t                      :  3; // [5..7] Reserved
            uint32_t CLKACTIVITY          :  2; ///< [8..9] In idle: 0 allow both clocks to gate, 1 keep OCP, 2 keep functional, 3 keep both.
            uint32_t                      : 22; // [10..31] Reserved
        } b;
        uint32_t reg;
    };

    enum e_SYSC_IDLEMODE : uint32_t
    {
        SYSC_FORCEIDLE      = 0x0,
        SYSC_IDLE_NOIDLE    = 0x1,
        SYSC_SMARTIDLE      = 0x2,
        SYSC_SMARTIDLE_WKUP = 0x3,  // Available only on I2C0.
    };

    enum e_SYSC_CLKACTIVITY : uint32_t
    {
        SYSC_BOTH_CUTOFF      = 0x0,
        SYSC_INTOCPCLK_ACTIVE = 0x1,
        SYSC_SYSTEMCLK_ACTIVE = 0x2,
        SYSC_BOTH_ACTIVE      = 0x3
    };

    /// Pending events before interrupt masking. Use this view for status reads.
    /// The section overview and field table disagree on RAW writes. Use IRQSTATUS.reg to acknowledge events.
    union I2C_IRQSTATUS_RAW_reg_t
    {
        struct
        {
            uint32_t AL                   :  1; ///< [0] Arbitration lost in master mode. The controller relinquishes master control.
            uint32_t NACK                 :  1; ///< [1] No ACK from the receiver. In master mode the controller ends the transfer and relinquishes master control.
            uint32_t ARDY                 :  1; ///< [2] The current command has completed and the next phase can be configured.
            uint32_t RRDY                 :  1; ///< [3] The RX FIFO has reached its receive threshold.
            uint32_t XRDY                 :  1; ///< [4] The TX FIFO can accept data and additional bytes are required.
            uint32_t GC                   :  1; ///< [5] General call IRQ status. [0x0 = No general call detected; 0x1 = General call address detected]
            uint32_t STC                  :  1; ///< [6] Start Condition IRQ status. [0x0 = No action; 0x1 = Start Condition detected]
            uint32_t AERR                 :  1; ///< [7] CPU access to a full TX FIFO or an empty RX FIFO.
            uint32_t BF                   :  1; ///< [8] Set to 1 when BUS FREE. [0x0 = No action; 0x1 = Bus Free]
            uint32_t AAS                  :  1; ///< [9] Address recognized as slave IRQ status. [0x0 = No action; 0x1 = Address recognized]
            uint32_t XUDF                 :  1; ///< [10] TX underflow. Cleared by a DATA write or by disabling the controller.
            uint32_t ROVR                 :  1; ///< [11] RX overrun. Cleared by a DATA read or by disabling the controller.
            uint32_t BB                   :  1; ///< [12] Read-only bus state: 0 free, 1 busy. Hardware tracks START and STOP.
            uint32_t RDR                  :  1; ///< [13] Bytes below RX threshold remain at transfer end. Read their count in BUFSTAT.RXSTAT.
            uint32_t XDR                  :  1; ///< [14] Fewer than one threshold of bytes remain to queue. Read their count in BUFSTAT.TXSTAT.
            uint32_t                      : 17; // [15..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Interrupt status after masking. Clear latched events with a write-one mask in reg.
    /// BB is the live bus state. ROVR and XUDF clear on FIFO access or controller reset.
    union I2C_IRQSTATUS_reg_t
    {
        struct
        {
            uint32_t AL                   :  1; ///< [0] Arbitration lost in master mode. The controller relinquishes master control.
            uint32_t NACK                 :  1; ///< [1] No ACK from the receiver. In master mode the controller ends the transfer and relinquishes master control.
            uint32_t ARDY                 :  1; ///< [2] The current command has completed and the next phase can be configured.
            uint32_t RRDY                 :  1; ///< [3] The RX FIFO has reached its receive threshold.
            uint32_t XRDY                 :  1; ///< [4] The TX FIFO can accept data and additional bytes are required.
            uint32_t GC                   :  1; ///< [5] General call IRQ enabled status. [0h = No general call detected. 1h = General call address detected.]
            uint32_t STC                  :  1; ///< [6] Start Condition IRQ enabled status. [0h = No action. 1h = Start condition detected.]
            uint32_t AERR                 :  1; ///< [7] CPU access to a full TX FIFO or an empty RX FIFO.
            uint32_t BF                   :  1; ///< [8] Bus Free IRQ enabled status. [0h = No action. 1h = Bus free.]
            uint32_t AAS                  :  1; ///< [9] Address recognized as slave IRQ enabled status.[ 0h = No action. 1h = Address recognized.]
            uint32_t XUDF                 :  1; ///< [10] TX underflow. Cleared by a DATA write or by disabling the controller.
            uint32_t ROVR                 :  1; ///< [11] RX overrun. Cleared by a DATA read or by disabling the controller.
            uint32_t BB                   :  1; ///< [12] Read-only bus state: 0 free, 1 busy. Hardware tracks START and STOP.
            uint32_t RDR                  :  1; ///< [13] Bytes below RX threshold remain at transfer end. Read their count in BUFSTAT.RXSTAT.
            uint32_t XDR                  :  1; ///< [14] Fewer than one threshold of bytes remain to queue. Read their count in BUFSTAT.TXSTAT.
            uint32_t                      : 17; // [15..31] Reserved
        } b;
        uint32_t reg;
    };

    enum e_IRQSTATUS_flags: uint32_t
    {
        F_IRQSTATUS_NONE     = 0u,
        F_IRQSTATUS_AL       = (1u << 0),
        F_IRQSTATUS_NACK     = (1u << 1),
        F_IRQSTATUS_ARDY     = (1u << 2),
        F_IRQSTATUS_RRDY     = (1u << 3),
        F_IRQSTATUS_XRDY     = (1u << 4),
        F_IRQSTATUS_GC       = (1u << 5),
        F_IRQSTATUS_STC      = (1u << 6),
        F_IRQSTATUS_AERR     = (1u << 7),
        F_IRQSTATUS_BF       = (1u << 8),
        F_IRQSTATUS_AAS      = (1u << 9),
        F_IRQSTATUS_XUDF     = (1u << 10),
        F_IRQSTATUS_ROVR     = (1u << 11),
        F_IRQSTATUS_BB       = (1u << 12),
        F_IRQSTATUS_RDR      = (1u << 13),
        F_IRQSTATUS_XDR      = (1u << 14),
        F_IRQSTATUS_ALL      = 0x7FFF
    };

    /// Write one in reg to enable the selected IRQ sources. Zero leaves an enable unchanged.
    union I2C_IRQENABLE_SET_reg_t
    {
        struct
        {
            uint32_t AL_IE                :  1; ///< [0] Arbitration lost interrupt enable set. [write 1 to enable; write 0 for no change]
            uint32_t NACK_IE              :  1; ///< [1] No acknowledgment interrupt enable set. [write 1 to enable; write 0 for no change]
            uint32_t ARDY_IE              :  1; ///< [2] Register access ready interrupt enable set.  [write 1 to enable; write 0 for no change]
            uint32_t RRDY_IE              :  1; ///< [3] Receive data ready interrupt enable set.[write 1 to enable; write 0 for no change]
            uint32_t XRDY_IE              :  1; ///< [4] Transmit data ready interrupt enable set.  [0h = disabled. 1h =enabled.]
            uint32_t GC_IE                :  1; ///< [5] General call interrupt enable set.  [write 1 to enable; write 0 for no change]
            uint32_t STC_IE               :  1; ///< [6] Start condition interrupt enable set. [write 1 to enable; write 0 for no change]
            uint32_t AERR_IE              :  1; ///< [7] Access error interrupt enable set.  [write 1 to enable; write 0 for no change]
            uint32_t BF_IE                :  1; ///< [8] Bus free interrupt enable set. [0h =disabled. 1h = enabled.]
            uint32_t AAS_IE               :  1; ///< [9] Addressed as slave interrupt enable set. [write 1 to enable; write 0 for no change]
            uint32_t XUDF                 :  1; ///< [10] Transmit underflow enable set. [write 1 to enable; write 0 for no change]
            uint32_t ROVR                 :  1; ///< [11] Receive overrun enable set.[write 1 to enable; write 0 for no change]
            uint32_t                      :  1; // [12] Reserved
            uint32_t RDR_IE               :  1; ///< [13] Receive draining interrupt enable set.  [write 1 to enable; write 0 for no change]
            uint32_t XDR_IE               :  1; ///< [14] Transmit draining interrupt enable set. [write 1 to enable; write 0 for no change]
            uint32_t                      : 17; // [15..31] Reserved
        } b;
        uint32_t reg;
    };

    enum e_IRQENABLE_flags: uint32_t
    {
        F_IRQENABLE_NONE        = 0u,
        F_IRQENABLE_AL_IE       = (1u << 0),
        F_IRQENABLE_NACK_IE     = (1u << 1),
        F_IRQENABLE_ARDY_IE     = (1u << 2),
        F_IRQENABLE_RRDY_IE     = (1u << 3),
        F_IRQENABLE_XRDY_IE     = (1u << 4),
        F_IRQENABLE_GC_IE       = (1u << 5),
        F_IRQENABLE_STC_IE      = (1u << 6),
        F_IRQENABLE_AERR_IE     = (1u << 7),
        F_IRQENABLE_BF_IE       = (1u << 8),
        F_IRQENABLE_AAS_IE      = (1u << 9),
        F_IRQENABLE_XUDF_IE     = (1u << 10),
        F_IRQENABLE_ROVR_IE     = (1u << 11),
        F_IRQENABLE_RDR_IE      = (1u << 13),
        F_IRQENABLE_XDR_IE      = (1u << 14),
        F_IRQENABLE_ALL         = 0x6FFF
    };

    /// Write one in reg to disable the selected IRQ sources. Zero leaves an enable unchanged.
    union I2C_IRQENABLE_CLR_reg_t
    {
        struct
        {
            uint32_t AL_IE                :  1; ///< [0] Arbitration lost interrupt enable clear.  [write 1 to disable; write 0 for no change]
            uint32_t NACK_IE              :  1; ///< [1] No acknowledgment interrupt enable clear.  [write 1 to disable; write 0 for no change]
            uint32_t ARDY_IE              :  1; ///< [2] Register access ready interrupt enable clear. [write 1 to disable; write 0 for no change]
            uint32_t RRDY_IE              :  1; ///< [3] Receive data ready interrupt enable clear.   [write 1 to disable; write 0 for no change]
            uint32_t XRDY_IE              :  1; ///< [4] Transmit data ready interrupt enable clear.   [write 1 to disable; write 0 for no change]
            uint32_t GC_IE                :  1; ///< [5] General call interrupt enable clear.   [write 1 to disable; write 0 for no change]
            uint32_t STC_IE               :  1; ///< [6] Start condition interrupt enable clear.  [write 1 to disable; write 0 for no change]
            uint32_t AERR_IE              :  1; ///< [7] Access error interrupt enable clear.   [write 1 to disable; write 0 for no change]
            uint32_t BF_IE                :  1; ///< [8] Bus free interrupt enable clear.   [write 1 to disable; write 0 for no change]
            uint32_t AAS_IE               :  1; ///< [9] Addressed as slave interrupt enable clear.   [write 1 to disable; write 0 for no change]
            uint32_t XUDF                 :  1; ///< [10] Transmit underflow enable clear.  [write 1 to disable; write 0 for no change]
            uint32_t ROVR                 :  1; ///< [11] Receive overrun enable clear.  [write 1 to disable; write 0 for no change]
            uint32_t                      :  1; // [12] Reserved
            uint32_t RDR_IE               :  1; ///< [13] Receive draining interrupt enable clear.  [write 1 to disable; write 0 for no change]
            uint32_t XDR_IE               :  1; ///< [14] Transmit draining interrupt enable clear. [write 1 to disable; write 0 for no change]
            uint32_t                      : 17; // [15..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Select which IRQ events can wake the module. SYSC.ENAWAKEUP is the global enable.
    /// START can wake asynchronously with the functional clock off. Other sources need that clock.
    union I2C_WE_reg_t
    {
        struct
        {
            uint32_t AL_WE                :  1; ///< [0] Arbitration lost IRQ wakeup enable. [0h = disabled. 1h = enabled.]
            uint32_t NACK_WE              :  1; ///< [1] No acknowledgment IRQ wakeup enable. [0h = disabled. 1h = enabled.]
            uint32_t ARDY_WE              :  1; ///< [2] Register access ready IRQ wakeup enable. [0h = disabled. 1h = enabled.]
            uint32_t DRDY_WE              :  1; ///< [3] Wake on receive/transmit data ready when set.
            uint32_t                      :  1; // [4] Reserved
            uint32_t GC_WE                :  1; ///< [5] General call IRQ wakeup enable. [0h = disabled. 1h = enabled.]
            uint32_t STC_WE               :  1; ///< [6] Start condition IRQ wakeup set. [0h = disabled. 1h = enabled.]
            uint32_t                      :  1; // [7] Reserved
            uint32_t BF_WE                :  1; ///< [8] Bus free IRQ wakeup enable. [0h = disabled. 1h = enabled.]
            uint32_t AAS_WE               :  1; ///< [9] Address as slave IRQ wakeup enable. [0h = disabled. 1h = enabled.]
            uint32_t XUDF_WE              :  1; ///< [10] Transmit underflow wakeup enable. [0h = disabled. 1h = enabled.]
            uint32_t ROVR_WE              :  1; ///< [11] Receive overrun wakeup enable. [0h = disabled. 1h = enabled.]
            uint32_t                      :  1; // [12] Reserved
            uint32_t RDR_WE               :  1; ///< [13] Receive draining wakeup enable. [0h = disabled. 1h = enabled.]
            uint32_t XDR_WE               :  1; ///< [14] Transmit draining wakeup enable. [0h = disabled. 1h = enabled.]
            uint32_t                      : 17; // [15..31] Reserved
        } b;
        uint32_t reg;
    };

    enum e_WE_flags: uint32_t
    {
        F_WE_NONE        = 0u,
        F_WE_AL_WE       = (1u << 0),
        F_WE_NACK_WE     = (1u << 1),
        F_WE_ARDY_WE     = (1u << 2),
        F_WE_DRDY_WE     = (1u << 3),
        F_WE_GC_WE       = (1u << 5),
        F_WE_STC_WE      = (1u << 6),
        F_WE_BF_WE       = (1u << 8),
        F_WE_AAS_WE      = (1u << 9),
        F_WE_XUDF_WE     = (1u << 10),
        F_WE_ROVR_WE     = (1u << 11),
        F_WE_RDR_WE      = (1u << 13),
        F_WE_XDR_WE      = (1u << 14),
        F_WE_ALL         = 0x6F6F
    };

    /// Write one to enable RX DMA requests. BUF.RDMA_EN also has to be set.
    union I2C_DMARXENABLE_SET_reg_t
    {
        struct
        {
            uint32_t DMARX_ENABLE_SET     :  1; ///< [0] Receive DMA channel enable set.
            uint32_t                      : 31; // [1..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Write one to enable TX DMA requests. BUF.XDMA_EN also has to be set.
    union I2C_DMATXENABLE_SET_reg_t
    {
        struct
        {
            uint32_t DMATX_TRANSMIT_SET   :  1; ///< [0] Transmit DMA channel enable set.
            uint32_t                      : 31; // [1..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Write one to disable RX DMA and reset the RX request and wakeup lines.
    union I2C_DMARXENABLE_CLR_reg_t
    {
        struct
        {
            uint32_t DMARX_ENABLE_CLEAR   :  1; ///< [0] Receive DMA channel enable clear.
            uint32_t                      : 31; // [1..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Write one to disable TX DMA and reset the TX request and wakeup lines.
    /// TRM table 21-20 repeats the RX label. The register description identifies TX.
    union I2C_DMATXENABLE_CLR_reg_t
    {
        struct
        {
            uint32_t DMATX_ENABLE_CLEAR   :  1; ///< [0] Write 1 to disable transmit DMA requests.
            uint32_t                      : 31; // [1..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Select events that can drive the RX DMA wakeup line. Requires SYSC.ENAWAKEUP.
    union I2C_DMARXWAKE_EN_reg_t
    {
        struct
        {
            uint32_t AL                   :  1; ///< [0] Arbitration lost IRQ wakeup set. 0h = Arbitration lost wakeup disabled. 1h = Arbitration lost wakeup enabled.
            uint32_t NACK                 :  1; ///< [1] No acknowledgment IRQ wakeup set. [0h = disabled. 1h = enabled.]
            uint32_t ARDY                 :  1; ///< [2] Register access ready IRQ wakeup set. [0h = disabled. 1h = enabled.]
            uint32_t DRDY                 :  1; ///< [3] Wake on receive/transmit data ready when set.
            uint32_t                      :  1; // [4] Reserved
            uint32_t GC                   :  1; ///< [5] General call IRQ wakeup set. [0h = disabled. 1h = enabled.]
            uint32_t STC                  :  1; ///< [6] Start condition IRQ wakeup set. [0h = disabled. 1h = enabled.]
            uint32_t                      :  1; // [7] Reserved
            uint32_t BF                   :  1; ///< [8] Bus free IRQ wakeup set. [0h = disabled. 1h = enabled.]
            uint32_t AAS                  :  1; ///< [9] Address as slave IRQ wakeup set. [0h = disabled. 1h = enabled.]
            uint32_t XUDF                 :  1; ///< [10] Transmit underflow wakeup set. [0h = disabled. 1h = enabled.]
            uint32_t ROVR                 :  1; ///< [11] Wake on receive overrun when set.
            uint32_t                      :  1; // [12] Reserved
            uint32_t RDR                  :  1; ///< [13] Receive draining wakeup set. [0h = disabled. 1h = enabled.]
            uint32_t XDR                  :  1; ///< [14] Transmit draining wakeup set. [0h = disabled. 1h = enabled.]
            uint32_t                      : 17; // [15..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Select events that can drive the TX DMA wakeup line. Requires SYSC.ENAWAKEUP.
    union I2C_DMATXWAKE_EN_reg_t
    {
        struct
        {
            uint32_t AL                   :  1; ///< [0] Arbitration lost IRQ wakeup set. 0h = Arbitration lost wakeup disabled. 1h = Arbitration lost wakeup enabled.
            uint32_t NACK                 :  1; ///< [1] No acknowledgment IRQ wakeup set. 0h = Not Acknowledge wakeup disabled. 1h = Not Acknowledge wakeup enabled.
            uint32_t ARDY                 :  1; ///< [2] Register access ready IRQ wakeup set. 0h = Register access ready wakeup disabled. 1h = Register access ready wakeup enabled.
            uint32_t DRDY                 :  1; ///< [3] Wake on receive/transmit data ready when set.
            uint32_t                      :  1; // [4] Reserved
            uint32_t GC                   :  1; ///< [5] General call IRQ wakeup set. 0h = General call wakeup disabled. 1h = General call wakeup enabled.
            uint32_t STC                  :  1; ///< [6] Start condition IRQ wakeup set. 0h = Start condition wakeup disabled. 1h = Start condition wakeup enabled.
            uint32_t                      :  1; // [7] Reserved
            uint32_t BF                   :  1; ///< [8] Bus free IRQ wakeup set. 0h = Bus free wakeup disabled. 1h = Bus free wakeup enabled.
            uint32_t AAS                  :  1; ///< [9] Address as slave IRQ wakeup set. 0h = Addressed as slave wakeup disabled. 1h = Addressed as slave wakeup enabled.
            uint32_t XUDF                 :  1; ///< [10] Transmit underflow wakeup set. 0h = Transmit underflow wakeup disabled. 1h = Transmit underflow wakeup enabled.
            uint32_t ROVR                 :  1; ///< [11] Wake on receive overrun when set.
            uint32_t                      :  1; // [12] Reserved
            uint32_t RDR                  :  1; ///< [13] Receive draining wakeup set. 0h = Receive draining wakeup disabled. 1h = Receive draining wakeup enabled.
            uint32_t XDR                  :  1; ///< [14] Transmit draining wakeup set. 0h = Transmit draining wakeup disabled. 1h = Transmit draining wakeup enabled.
            uint32_t                      : 17; // [15..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Reset completion status. RDONE is read-only as described in table 21-23.
    union I2C_SYSS_reg_t
    {
        struct
        {
            uint32_t RDONE                :  1; ///< [0] Read-only reset state: 0 reset in progress, 1 reset complete.
            uint32_t                      : 31; // [1..31] Reserved
        } b;
        uint32_t reg;
    };

    /// FIFO thresholds and DMA controls. A programmed threshold is the byte count minus one.
    /// Keep each threshold within FIFO depth and change it between transfer phases.
    union I2C_BUF_reg_t
    {
        struct
        {
            uint32_t TXTRSH               :  6; ///< [0..5] TX FIFO threshold in bytes minus one.
            uint32_t TXFIFO_CLR           :  1; ///< [6] Write 1 to clear the TX FIFO. Self-clearing, reads as 0.
            uint32_t XDMA_EN              :  1; ///< [7] Transmit DMA channel enable. [0h = disabled. 1h = enabled.]
            uint32_t RXTRSH               :  6; ///< [8..13] RX FIFO threshold in bytes minus one.
            uint32_t RXFIFO_CLR           :  1; ///< [14] Write 1 to clear the RX FIFO. Self-clearing, reads as 0.
            uint32_t RDMA_EN              :  1; ///< [15] Receive DMA channel enable. [0h = disabled. 1h = enabled.]
            uint32_t                      : 16; // [16..31] Reserved
        } b;
        uint32_t reg;
    };

    enum e_BUF_TRSH_flags : uint32_t
    {
        BUF_TRSH_1  = 0x0,
        BUF_TRSH_2  = 0x1,
        BUF_TRSH_64 = 0x3F
    };

    /// Master TX/RX byte countdown. Write before START or once ARDY reports phase completion.
    /// When the count expires, STP requests STOP. With STP clear, the controller holds SCL low
    /// and permits the next phase to start with a repeated START.
    union I2C_CNT_reg_t
    {
        struct
        {
            uint32_t DCOUNT               : 16; ///< [0..15] Bytes remaining. When programming length, 0 encodes 65,536 bytes.
            uint32_t                      : 16; // [16..31] Reserved
        } b;
        uint32_t reg;
    };

    /// FIFO port. Reading consumes a received byte. Writing queues a transmit byte.
    /// Use reg for TX to avoid reading the RX FIFO before writing via a bit-field.
    /// Empty RX or full TX access sets AERR. Also used in system-test loopback.
    union I2C_DATA_reg_t
    {
        struct
        {
            uint32_t DATA                 :  8; ///< [0..7] RX byte on read, TX byte on write. Reset value is unspecified.
            uint32_t                      : 24; // [8..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Mode and bus commands. Between STT and ARDY, only a STOP may be requested.
    /// In master mode, use STT for START or repeated START, STP for STOP, or both to
    /// start a counted transfer with an automatic STOP at its end.
    union I2C_CON_reg_t
    {
        struct
        {
            uint32_t STT                  :  1; ///< [0] Request START (or repeated START while bus is busy). Self-clearing.
            uint32_t STP                  :  1; ///< [1] Request STOP in master mode. Cleared by hardware after STOP.
            uint32_t                      :  2; // [2..3] Reserved
            uint32_t XOA3                 :  1; ///< [4] (RW) Expand own address 3. [0h = 7-bit address mode. 1h = 10-bit address mode]
            uint32_t XOA2                 :  1; ///< [5] (RW) Expand own address 2.(I2C mode only). [0h = 7-bit address mode (I2C mode only). 1h = 10-bit address mode]
            uint32_t XOA1                 :  1; ///< [6] (RW) Expand own address 1.(I2C mode only). [0h = 7-bit address mode. 1h = 10-bit address mode]
            uint32_t XOA0                 :  1; ///< [7] (RW) Expand own address 0.(I2C mode only). [0h = 7-bit address mode. 1h = 10-bit address mode]
            uint32_t XSA                  :  1; ///< [8] (RW) Expand slave address.(I2C mode only). [0h = 7-bit address mode. 1h = 10-bit address mode]
            uint32_t TRX                  :  1; ///< [9] (RW) Transmitter/receiver mode (i2C master mode only). [0h = Receiver mode. 1h = Transmitter mode]
            uint32_t MST                  :  1; ///< [10] (RW) Master/slave mode (I2C mode only). [0h = Slave mode. 1h = Master mode]
            uint32_t STB                  :  1; ///< [11] (RW) Start byte mode (I2C master mode only). [0h = Normal mode. 1h = Start byte mode]
            uint32_t OPMODE               :  2; ///< [12..13] (RW) Operation mode selection. [0h = I2C Fast/Standard mode 1h,2h,3h = Reserved]
            uint32_t                      :  1; // [14] Reserved
            uint32_t I2C_EN               :  1; ///< [15] 1 enables operation. 0 resets FIFOs and status while retaining configuration.
            uint32_t                      : 16; // [16..31] Reserved
        } b;
        uint32_t reg;
    };

    enum e_CON_flags: uint32_t
    {
        F_CON_NONE      =   0,
        F_CON_STT       =   (1u << 0),
        F_CON_STP       =   (1u << 1),
        F_CON_XOA3      =   (1u << 4),
        F_CON_XOA2      =   (1u << 5),
        F_CON_XOA1      =   (1u << 6),
        F_CON_XOA0      =   (1u << 7),
        F_CON_XSA       =   (1u << 8),
        F_CON_TRX       =   (1u << 9),
        F_CON_MST       =   (1u << 10),
        F_CON_STB       =   (1u << 11),
        F_CON_OPMODE    =   (3u << 12),
        F_CON_I2C_EN    =   (1u << 15),
        F_CON_ALL       =   0xBFF3 // Field mask, including OPMODE.
    };

    /// Primary own address for slave operation. Program before START or after ARDY.
    union I2C_OA_reg_t
    {
        struct
        {
            uint32_t OA                   : 10; ///< [0..9] Primary address. CON.XOA0 selects 10 bits; otherwise clear [9:7].
            uint32_t                      : 22; // [10..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Target address for master operation. Program before START or after ARDY.
    union I2C_SA_reg_t
    {
        struct
        {
            uint32_t SA                   : 10; ///< [0..9] Target address. CON.XSA selects 10 bits; otherwise clear [9:7].
            uint32_t                      : 22; // [10..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Sampling clock prescaler. Program with CON.I2C_EN cleared.
    union I2C_PSC_reg_t
    {
        struct
        {
            uint32_t PSC                  :  8; ///< [0..7] ICLK = functional clock / (PSC + 1).
            uint32_t                      : 24; // [8..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Master SCL low time in Standard/Fast mode. Program with CON.I2C_EN cleared.
    union I2C_SCLL_reg_t
    {
        struct
        {
            uint32_t SCLL                 :  8; ///< [0..7] tLOW = (SCLL + 7) sampling clock periods.
            uint32_t                      : 24; // [8..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Master SCL high time in Standard/Fast mode. Program with CON.I2C_EN cleared.
    union I2C_SCLH_reg_t
    {
        struct
        {
            uint32_t SCLH                 :  8; ///< [0..7] tHIGH = (SCLH + 5) sampling clock periods.
            uint32_t                      : 24; // [8..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Pin observation, emulation suspend behavior, and controller test modes.
    /// Leave ST_EN clear for ordinary I2C operation. Functional pin inputs remain readable.
    union I2C_SYSTEST_reg_t
    {
        struct
        {
            uint32_t SDA_O                :  1; ///< [0] Test drive: 0 pulls SDA low, 1 releases it. Valid with ST_EN=1, TMODE=3.
            uint32_t SDA_I                :  1; ///< [1] Read SDA in test mode (ST_EN=1, TMODE=3). Reads 0 in normal mode.
            uint32_t SCL_O                :  1; ///< [2] Test drive: 0 pulls SCL low, 1 releases it. Valid with ST_EN=1, TMODE=3.
            uint32_t SCL_I                :  1; ///< [3] Read SCL in test mode (ST_EN=1, TMODE=3). Reads 0 in normal mode.
            uint32_t                      :  1; // [4] Reserved
            uint32_t SDA_O_FUNC           :  1; ///< [5] Functional SDA drive state. Use SDA_I_FUNC to read the bus.
            uint32_t SDA_I_FUNC           :  1; ///< [6] Read the SDA pin level in functional or test mode.
            uint32_t SCL_O_FUNC           :  1; ///< [7] Functional SCL drive state. Use SCL_I_FUNC to read the bus.
            uint32_t SCL_I_FUNC           :  1; ///< [8] Read the SCL pin level in functional or test mode.
            uint32_t                      :  2; // [9..10] Reserved
            uint32_t SSB                  :  1; ///< [11] Force RAW status bits [5:0]. Clear SSB before acknowledging those IRQs.
            uint32_t TMODE                :  2; ///< [12..13] With ST_EN=1: 0 functional, 1 reserved, 2 SCL counter test, 3 loopback and pin control.
            uint32_t FREE                 :  1; ///< [14] 0 suspends at a breakpoint, 1 lets the controller run. Independent of ST_EN.
            uint32_t ST_EN                :  1; ///< [15] 0 functional mode, 1 enables system-test controls.
            uint32_t                      : 16; // [16..31] Reserved

        } b;
        uint32_t reg;
    };

    enum e_SYSTEST_TMODE : uint32_t
    {
        FUNCTIONAL_MODE = 0x0,
        RESERVED        = 0x1,
        TEST_OF_SCL     = 0x2,
        LOOP_BACK_MODE  = 0x3 // Master TX loopback and SDA/SCL test IO.
    };

    /// FIFO count and depth status. In a tail interrupt, use the matching count to service the FIFO.
    union I2C_BUFSTAT_reg_t
    {
        struct
        {
            uint32_t TXSTAT               :  6; ///< [0..5] Bytes still to be written to the TX FIFO. Used in XDR.
            uint32_t                      :  2; // [6..7] Reserved
            uint32_t RXSTAT               :  6; ///< [8..13] RX FIFO fill count in bytes. Used in RDR.
            uint32_t FIFODEPTH            :  2; ///< [14..15] 0/1/2/3 encode 8/16/32/64 bytes per FIFO. AM335x uses 32 bytes.
            uint32_t                      : 16; // [16..31] Reserved
        } b;
        uint32_t reg;
    };

    enum e_I2C_buffer_status : uint32_t
    {
        BUFSTAT_TXSTAT    = 0x0,
        BUFSTAT_RXSTAT    = 0x1,
        BUFSTAT_FIFODEPTH = 0x2
    };

    enum e_BUFSTAT_FIFODEPTH : uint32_t
    {
        FIFO_8  = 0x0,
        FIFO_16 = 0x1,
        FIFO_32 = 0x2,
        FIFO_64 = 0x3
    };

    /// First alternate own address. Program before START or after ARDY.
    union I2C_OA1_reg_t
    {
        struct
        {
            uint32_t OA1                  : 10; ///< [0..9] Own address 1. CON.XOA1 selects 10 bits; otherwise clear [9:7].
            uint32_t                      : 22; // [10..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Second alternate own address. Program before START or after ARDY.
    union I2C_OA2_reg_t
    {
        struct
        {
            uint32_t OA2                  : 10; ///< [0..9] Own address 2. CON.XOA2 selects 10 bits; otherwise clear [9:7].
            uint32_t                      : 22; // [10..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Third alternate own address. Program before START or after ARDY.
    union I2C_OA3_reg_t
    {
        struct
        {
            uint32_t OA3                  : 10; ///< [0..9] Own address 3. CON.XOA3 selects 10 bits; otherwise clear [9:7].
            uint32_t                      : 22; // [10..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Own-address match bitmap in slave mode. Read when AAS is set. Cleared at transfer end.
    union I2C_ACTOA_reg_t
    {
        struct
        {
            uint32_t OA0_ACT              :  1; ///< [0] (R) Own address 0 active. [0h = inactive. 1h = active.]
            uint32_t OA1_ACT              :  1; ///< [1] (R) Own address 1 active. [0h = inactive. 1h = active.]
            uint32_t OA2_ACT              :  1; ///< [2] (R) Own address 2 active. [0h = inactive. 1h = active.]
            uint32_t OA3_ACT              :  1; ///< [3] (R) Own address 3 active. [0h = inactive. 1h = active.]
            uint32_t                      : 28; // [4..31] Reserved
        } b;
        uint32_t reg;
    };

    /// Configure clock stretching immediately after an own address matches in slave mode.
    union I2C_SBLOCK_reg_t
    {
        struct
        {
            uint32_t OA0_EN               :  1; ///< [0] (RW) Enable I2C clock blocking for own address 0. [0h = I2C clock released. 1h = I2C clock blocked.]
            uint32_t OA1_EN               :  1; ///< [1] (RW) Enable I2C clock blocking for own address 1. [0h = I2C clock released. 1h = I2C clock blocked.]
            uint32_t OA2_EN               :  1; ///< [2] (RW) Enable I2C clock blocking for own address 2. [0h = I2C clock released. 1h = I2C clock blocked.]
            uint32_t OA3_EN               :  1; ///< [3] (RW) Enable I2C clock blocking for own address 3. [0h = I2C clock released. 1h = I2C clock blocked.]
            uint32_t                      : 28; // [4..31] Reserved
        } b;
        uint32_t reg;
    };

    enum e_OWN_ADDRESS_flags : uint32_t
    {
        F_OA0 = (1u << 0),
        F_OA1 = (1u << 1),
        F_OA2 = (1u << 2),
        F_OA3 = (1u << 3)
    };

    struct AM335x_I2C_Type
    {
        const volatile I2C_REVNB_LO_reg_t          I2C_REVNB_LO;            ///< (0x00)  Module Revision Register (low bytes)
        const volatile I2C_REVNB_HI_reg_t          I2C_REVNB_HI;            ///< (0x04)  Module Revision Register (high bytes)
        const volatile uint32_t                    RESERVED1[2];
        volatile I2C_SYSC_reg_t                    I2C_SYSC;                ///< (0x10)  System Configuration Register
        const volatile uint32_t                    RESERVED2[4];
        volatile I2C_IRQSTATUS_RAW_reg_t           I2C_IRQSTATUS_RAW;       ///< (0x24)  I2C Status Raw Register
        volatile I2C_IRQSTATUS_reg_t               I2C_IRQSTATUS;           ///< (0x28)  I2C Status Register
        volatile I2C_IRQENABLE_SET_reg_t           I2C_IRQENABLE_SET;       ///< (0x2C)  I2C Interrupt Enable Set Register
        volatile I2C_IRQENABLE_CLR_reg_t           I2C_IRQENABLE_CLR;       ///< (0x30)  I2C Interrupt Enable Clear Register
        volatile I2C_WE_reg_t                      I2C_WE;                  ///< (0x34)  I2C Wakeup Enable Register
        volatile I2C_DMARXENABLE_SET_reg_t         I2C_DMARXENABLE_SET;     ///< (0x38)  Receive DMA Enable Set Register
        volatile I2C_DMATXENABLE_SET_reg_t         I2C_DMATXENABLE_SET;     ///< (0x3C)  Transmit DMA Enable Set Register
        volatile I2C_DMARXENABLE_CLR_reg_t         I2C_DMARXENABLE_CLR;     ///< (0x40)  Receive DMA Enable Clear Register
        volatile I2C_DMATXENABLE_CLR_reg_t         I2C_DMATXENABLE_CLR;     ///< (0x44)  Transmit DMA Enable Clear Register
        volatile I2C_DMARXWAKE_EN_reg_t            I2C_DMARXWAKE_EN;        ///< (0x48)  Receive DMA Wakeup Register
        volatile I2C_DMATXWAKE_EN_reg_t            I2C_DMATXWAKE_EN;        ///< (0x4C)  Transmit DMA Wakeup Register
        const volatile uint32_t                    RESERVED3[16];
        const volatile I2C_SYSS_reg_t              I2C_SYSS;                ///< (0x90)  System Status Register
        volatile I2C_BUF_reg_t                     I2C_BUF;                 ///< (0x94)  Buffer Configuration Register
        volatile I2C_CNT_reg_t                     I2C_CNT;                 ///< (0x98)  Data Counter Register
        volatile I2C_DATA_reg_t                    I2C_DATA;                ///< (0x9C)  Data Access Register
        const volatile uint32_t                    RESERVED4[1];
        volatile I2C_CON_reg_t                     I2C_CON;                 ///< (0xA4)  I2C Configuration Register
        volatile I2C_OA_reg_t                      I2C_OA;                  ///< (0xA8)  I2C Own Address Register
        volatile I2C_SA_reg_t                      I2C_SA;                  ///< (0xAC)  I2C Slave Address Register
        volatile I2C_PSC_reg_t                     I2C_PSC;                 ///< (0xB0)  I2C Clock Prescaler Register
        volatile I2C_SCLL_reg_t                    I2C_SCLL;                ///< (0xB4)  I2C SCL Low Time Register
        volatile I2C_SCLH_reg_t                    I2C_SCLH;                ///< (0xB8)  I2C SCL High Time Register
        volatile I2C_SYSTEST_reg_t                 I2C_SYSTEST;             ///< (0xBC)  System Test Register
        const volatile I2C_BUFSTAT_reg_t           I2C_BUFSTAT;             ///< (0xC0)  I2C Buffer Status Register
        volatile I2C_OA1_reg_t                     I2C_OA1;                 ///< (0xC4)  I2C Own Address 1 Register
        volatile I2C_OA2_reg_t                     I2C_OA2;                 ///< (0xC8)  I2C Own Address 2 Register
        volatile I2C_OA3_reg_t                     I2C_OA3;                 ///< (0xCC)  I2C Own Address 3 Register
        const volatile I2C_ACTOA_reg_t             I2C_ACTOA;               ///< (0xD0)  Active Own Address Register
        volatile I2C_SBLOCK_reg_t                  I2C_SBLOCK;              ///< (0xD4)  I2C Clock Blocking Enable Register
    };

    inline AM335x_I2C_Type* const AM335X_I2C_0 = reinterpret_cast<AM335x_I2C_Type*>(AM335x_I2C_0_BASE);
    inline AM335x_I2C_Type* const AM335X_I2C_1 = reinterpret_cast<AM335x_I2C_Type*>(AM335x_I2C_1_BASE);
    inline AM335x_I2C_Type* const AM335X_I2C_2 = reinterpret_cast<AM335x_I2C_Type*>(AM335x_I2C_2_BASE);

    static_assert(sizeof(I2C_REVNB_LO_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_REVNB_HI_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_SYSC_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_IRQSTATUS_RAW_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_IRQSTATUS_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_IRQENABLE_SET_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_IRQENABLE_CLR_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_WE_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_DMARXENABLE_SET_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_DMATXENABLE_SET_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_DMARXENABLE_CLR_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_DMATXENABLE_CLR_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_DMARXWAKE_EN_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_DMATXWAKE_EN_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_SYSS_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_BUF_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_CNT_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_DATA_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_CON_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_OA_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_SA_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_PSC_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_SCLL_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_SCLH_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_SYSTEST_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_BUFSTAT_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_OA1_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_OA2_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_OA3_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_ACTOA_reg_t) == sizeof(uint32_t));
    static_assert(sizeof(I2C_SBLOCK_reg_t) == sizeof(uint32_t));

    static_assert(offsetof(AM335x_I2C_Type, I2C_REVNB_LO) == 0x00u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_REVNB_HI) == 0x04u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_SYSC) == 0x10u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_IRQSTATUS_RAW) == 0x24u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_IRQSTATUS) == 0x28u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_IRQENABLE_SET) == 0x2Cu);
    static_assert(offsetof(AM335x_I2C_Type, I2C_IRQENABLE_CLR) == 0x30u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_WE) == 0x34u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_DMARXENABLE_SET) == 0x38u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_DMATXENABLE_SET) == 0x3Cu);
    static_assert(offsetof(AM335x_I2C_Type, I2C_DMARXENABLE_CLR) == 0x40u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_DMATXENABLE_CLR) == 0x44u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_DMARXWAKE_EN) == 0x48u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_DMATXWAKE_EN) == 0x4Cu);
    static_assert(offsetof(AM335x_I2C_Type, I2C_SYSS) == 0x90u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_BUF) == 0x94u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_CNT) == 0x98u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_DATA) == 0x9Cu);
    static_assert(offsetof(AM335x_I2C_Type, I2C_CON) == 0xA4u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_OA) == 0xA8u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_SA) == 0xACu);
    static_assert(offsetof(AM335x_I2C_Type, I2C_PSC) == 0xB0u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_SCLL) == 0xB4u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_SCLH) == 0xB8u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_SYSTEST) == 0xBCu);
    static_assert(offsetof(AM335x_I2C_Type, I2C_BUFSTAT) == 0xC0u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_OA1) == 0xC4u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_OA2) == 0xC8u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_OA3) == 0xCCu);
    static_assert(offsetof(AM335x_I2C_Type, I2C_ACTOA) == 0xD0u);
    static_assert(offsetof(AM335x_I2C_Type, I2C_SBLOCK) == 0xD4u);
    static_assert(sizeof(AM335x_I2C_Type) == 0xD8u);

    namespace irq
    {
        inline constexpr uint32_t AL = F_IRQSTATUS_AL;
        inline constexpr uint32_t NACK = F_IRQSTATUS_NACK;
        inline constexpr uint32_t ARDY = F_IRQSTATUS_ARDY;
        inline constexpr uint32_t RRDY = F_IRQSTATUS_RRDY;
        inline constexpr uint32_t XRDY = F_IRQSTATUS_XRDY;
        inline constexpr uint32_t GC = F_IRQSTATUS_GC;
        inline constexpr uint32_t STC = F_IRQSTATUS_STC;
        inline constexpr uint32_t AERR = F_IRQSTATUS_AERR;
        inline constexpr uint32_t BF = F_IRQSTATUS_BF;
        inline constexpr uint32_t AAS = F_IRQSTATUS_AAS;
        inline constexpr uint32_t XUDF = F_IRQSTATUS_XUDF;
        inline constexpr uint32_t ROVR = F_IRQSTATUS_ROVR;
        inline constexpr uint32_t BB = F_IRQSTATUS_BB; // Read-only in IRQSTATUS_RAW.
        inline constexpr uint32_t RDR = F_IRQSTATUS_RDR;
        inline constexpr uint32_t XDR = F_IRQSTATUS_XDR;
        inline constexpr uint32_t EVENTS = F_IRQENABLE_ALL; // Valid IRQ enable bits.
        inline constexpr uint32_t W1C = EVENTS & ~(XUDF | ROVR); // IRQSTATUS acknowledge bits.
    }

    namespace con
    {
        inline constexpr uint32_t STT = F_CON_STT;
        inline constexpr uint32_t STP = F_CON_STP;
        inline constexpr uint32_t TRX = F_CON_TRX;
        inline constexpr uint32_t MST = F_CON_MST;
        inline constexpr uint32_t EN = F_CON_I2C_EN;
    }

    inline constexpr uint32_t SYSC_SRST = 1u << 1;
    inline constexpr uint32_t SYSC_NOIDLE = SYSC_IDLE_NOIDLE << 3;
    inline constexpr uint32_t SYSS_RDONE = 1u << 0;
    inline constexpr uint32_t BUF_TXFIFO_CLR = 1u << 6;
    inline constexpr uint32_t BUF_RXFIFO_CLR = 1u << 14;
    inline constexpr uint32_t SYSTEST_SDA_I_FUNC = 1u << 6;
    inline constexpr uint32_t SYSTEST_SCL_I_FUNC = 1u << 8;
}

#endif
