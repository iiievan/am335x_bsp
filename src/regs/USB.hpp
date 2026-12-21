#ifndef AM335X_REGS_USB_HPP
#define AM335X_REGS_USB_HPP

#include <cstddef>
#include <cstdint>

namespace REGS::USB
{
    // AM335x TRM (SPRUH73Q), Table 2-2 and sections 16.2.3-16.2.8, 16.4.1-16.4.4.
    // Core fields: Mentor MUSBMHDRC Product Specification and Programmer's Guide,
    // document 40161.003-FC, sections 3.2-3.5 and 3.10 (both Host and Peripheral CSR views).
    // The PHY power controls are Control Module usb_ctrl0/1, and clocks use CM_PER.USB0_CLKCTRL.
    // IRQ 17 is USBSS DMA, IRQ 18 is USB0 wrapper, IRQ 19 is USB1 wrapper.
    // CPPI 4.1 DMA, DMA Scheduler, Queue Manager and USBSS DMA IRQ registers live in USB_CPPI.hpp.

    inline constexpr uintptr_t AM335x_USBSS_BASE      = 0x47400000u;
    inline constexpr uintptr_t AM335x_USB0_CTRL_BASE  = 0x47401000u;
    inline constexpr uintptr_t AM335x_USB0_PHY_BASE   = 0x47401300u;
    inline constexpr uintptr_t AM335x_USB0_CORE_BASE  = 0x47401400u;
    inline constexpr uintptr_t AM335x_USB1_CTRL_BASE  = 0x47401800u;
    inline constexpr uintptr_t AM335x_USB1_PHY_BASE   = 0x47401B00u;
    inline constexpr uintptr_t AM335x_USB1_CORE_BASE  = 0x47401C00u;

    // Core controls use byte/halfword accesses. Wrapper and PHY registers use 32-bit accesses.
    // For side-effecting status or command fields, prepare the value and access .reg once.

    /// USBSS or USB port wrapper revision. Reset 0x4EA20800 (TI TRM Tables 16-30, 16-73, 16-109).
    union USB_REV_reg_t
    {
        struct
        {
            uint32_t Y_MINOR                :  6; ///< [5:0] (R) Minor revision of the module.
            uint32_t CUSTOM                 :  2; ///< [7:6] (R) Custom revision identifying the IP variant.
            uint32_t X_MAJOR                :  3; ///< [10:8] (R) Major revision of the module.
            uint32_t R_RTL                  :  5; ///< [15:11] (R) RTL revision. The value can differ among RTL releases.
            uint32_t FUNC                   : 12; ///< [27:16] (R) Function code identifying the software-compatible module family.
            uint32_t                        :  2; // [29:28] Reserved.
            uint32_t SCHEME                 :  2; ///< [31:30] (R) Revision-register scheme. 0 legacy, 1 current.
        } b;
        uint32_t reg;
    };

    /// USBSS reset, interconnect idle policy and port clocks. Reset 0x28 (TI TRM Table 16-31).
    union USBSS_SYSCONFIG_reg_t
    {
        struct
        {
            uint32_t SOFT_RESET             :  1; ///< [0] (RW) Write 1 to reset USBSS and both USB ports. Reads 1 while ongoing.
            uint32_t FREEEMU                :  1; ///< [1] (RW) 0 sensitive to debug suspend, 1 ignores debug suspend.
            uint32_t IDLEMODE               :  2; ///< [3:2] (RW) Target idle policy: 0 force, 1 no-idle, 2 smart, 3 smart+wakeup.
            uint32_t STANDBY_MODE           :  2; ///< [5:4] (RW) Initiator standby policy: 0 force, 1 no-standby, 2 smart, 3 rsvd.
            uint32_t                        :  2; // [7:6] Reserved.
            uint32_t PHY1_UTMI_EN_N         :  1; ///< [8] (RW) Active-low USB1 PHY UTMI clock enable (0 enable, 1 disable).
            uint32_t USB1_OCP_EN_N          :  1; ///< [9] (RW) Active-low USB1 OCP interface clock enable (0 enable, 1 disable).
            uint32_t PHY0_UTMI_EN_N         :  1; ///< [10] (RW) Active-low USB0 PHY UTMI clock enable (0 enable, 1 disable).
            uint32_t USB0_OCP_EN_N          :  1; ///< [11] (RW) Active-low USB0 OCP interface clock enable (0 enable, 1 disable).
            uint32_t                        : 20; // [31:12] Reserved.
        } b;
        uint32_t reg;
    };

    /// USB port wrapper reset and interrupt routing. Reset 0 (TI TRM Tables 16-74 and 16-110).
    union USB_WRAP_CTRL_reg_t
    {
        struct
        {
            uint32_t SOFT_RESET             :  1; ///< [0] (RW) Assert with SOFT_RESET_ISOLATION in one write to reset port.
            uint32_t CLKFACK                :  1; ///< [1] (RW) Enables fast acknowledgement of a USB clock-stop request.
            uint32_t                        :  1; // [2] Reserved.
            uint32_t UINT                   :  1; ///< [3] (RW) 0 current routing (USB_0..USB_7), 1 legacy routing (USB_9).
            uint32_t RNDIS                  :  1; ///< [4] (RW) Global RNDIS mode enable for all endpoints.
            uint32_t SOFT_RESET_ISOLATION   :  1; ///< [5] (RW) Isolates port outputs during soft reset; set together with bit 0.
            uint32_t                        : 24; // [29:6] Reserved.
            uint32_t DIS_SRP                :  1; ///< [30] (RW) 1 bypasses OTG SRP AVALID fix, 0 enables SRPFIXTIME window.
            uint32_t DIS_DEB                :  1; ///< [31] (RW) 1 disables the VBUS debouncer circuit fix, 0 keeps enabled.
        } b;
        uint32_t reg;
    };

    /// Port wrapper status. Reset 0 (TI TRM Tables 16-75 and 16-111).
    union USB_WRAP_STAT_reg_t
    {
        struct
        {
            uint32_t DRVVBUS                :  1; ///< [0] (R) Current level of the DRVVBUS output signal.
            uint32_t                        : 31; // [31:1] Reserved.
        } b;
        uint32_t reg;
    };

    /// Merged port wrapper interrupt status. Reset 0 (TI TRM Tables 16-76 and 16-112).
    union USB_WRAP_IRQMSTAT_reg_t
    {
        struct
        {
            uint32_t BANK0                  :  1; ///< [0] (R) 1 when at least one IRQSTAT0 event is pending.
            uint32_t BANK1                  :  1; ///< [1] (R) 1 when at least one IRQSTAT1 event is pending.
            uint32_t                        : 30; // [31:2] Reserved.
        } b;
        uint32_t reg;
    };

    /// Endpoint interrupt bank. RAW0 reads unmasked state. STAT0 is W1C.
    /// ENABLESET0/ENABLECLR0 use 1 to enable/disable the source. Reset 0 (TI TRM 16.4.2-16.4.3).
    union USB_WRAP_IRQ0_reg_t
    {
        struct
        {
            uint32_t TX_EP_0                :  1; ///< [0] Endpoint 0 control-transfer interrupt (both directions).
            uint32_t TX_EP_1                :  1; ///< [1] Local endpoint 1 TX interrupt (Host OUT / Device IN).
            uint32_t TX_EP_2                :  1; ///< [2] Local endpoint 2 TX interrupt.
            uint32_t TX_EP_3                :  1; ///< [3] Local endpoint 3 TX interrupt.
            uint32_t TX_EP_4                :  1; ///< [4] Local endpoint 4 TX interrupt.
            uint32_t TX_EP_5                :  1; ///< [5] Local endpoint 5 TX interrupt.
            uint32_t TX_EP_6                :  1; ///< [6] Local endpoint 6 TX interrupt.
            uint32_t TX_EP_7                :  1; ///< [7] Local endpoint 7 TX interrupt.
            uint32_t TX_EP_8                :  1; ///< [8] Local endpoint 8 TX interrupt.
            uint32_t TX_EP_9                :  1; ///< [9] Local endpoint 9 TX interrupt.
            uint32_t TX_EP_10               :  1; ///< [10] Local endpoint 10 TX interrupt.
            uint32_t TX_EP_11               :  1; ///< [11] Local endpoint 11 TX interrupt.
            uint32_t TX_EP_12               :  1; ///< [12] Local endpoint 12 TX interrupt.
            uint32_t TX_EP_13               :  1; ///< [13] Local endpoint 13 TX interrupt.
            uint32_t TX_EP_14               :  1; ///< [14] Local endpoint 14 TX interrupt.
            uint32_t TX_EP_15               :  1; ///< [15] Local endpoint 15 TX interrupt.
            uint32_t                        :  1; // [16] Reserved.
            uint32_t RX_EP_1                :  1; ///< [17] Local endpoint 1 RX interrupt (Host IN / Device OUT).
            uint32_t RX_EP_2                :  1; ///< [18] Local endpoint 2 RX interrupt.
            uint32_t RX_EP_3                :  1; ///< [19] Local endpoint 3 RX interrupt.
            uint32_t RX_EP_4                :  1; ///< [20] Local endpoint 4 RX interrupt.
            uint32_t RX_EP_5                :  1; ///< [21] Local endpoint 5 RX interrupt.
            uint32_t RX_EP_6                :  1; ///< [22] Local endpoint 6 RX interrupt.
            uint32_t RX_EP_7                :  1; ///< [23] Local endpoint 7 RX interrupt.
            uint32_t RX_EP_8                :  1; ///< [24] Local endpoint 8 RX interrupt.
            uint32_t RX_EP_9                :  1; ///< [25] Local endpoint 9 RX interrupt.
            uint32_t RX_EP_10               :  1; ///< [26] Local endpoint 10 RX interrupt.
            uint32_t RX_EP_11               :  1; ///< [27] Local endpoint 11 RX interrupt.
            uint32_t RX_EP_12               :  1; ///< [28] Local endpoint 12 RX interrupt.
            uint32_t RX_EP_13               :  1; ///< [29] Local endpoint 13 RX interrupt.
            uint32_t RX_EP_14               :  1; ///< [30] Local endpoint 14 RX interrupt.
            uint32_t RX_EP_15               :  1; ///< [31] Local endpoint 15 RX interrupt.
        } b;
        uint32_t reg;
    };

    /// USB bus, DRVVBUS and DMA FIFO events. RAW1 reads unmasked state. STAT1 is W1C.
    /// ENABLESET1/ENABLECLR1 use 1 to enable/disable a source. Reset 0 (TI TRM 16.4.2-16.4.3).
    /// Note: bit 16 is documented as TX_FIFO_0 on USB0 (Table 16-78) and RESERVED on USB1 (Table 16-114).
    union USB_WRAP_IRQ1_reg_t
    {
        struct
        {
            uint32_t USB_0                  :  1; ///< [0] SUSPEND signaling detected.
            uint32_t USB_1                  :  1; ///< [1] RESUME signaling detected.
            uint32_t USB_2                  :  1; ///< [2] RESET (Peripheral) or BABBLE (Host).
            uint32_t USB_3                  :  1; ///< [3] SOF started.
            uint32_t USB_4                  :  1; ///< [4] Device connected (Host mode).
            uint32_t USB_5                  :  1; ///< [5] Device disconnected (Host mode).
            uint32_t USB_6                  :  1; ///< [6] SRP detected.
            uint32_t USB_7                  :  1; ///< [7] VBUS < VBUS valid threshold.
            uint32_t USB_8                  :  1; ///< [8] DRVVBUS level change.
            uint32_t USB_9                  :  1; ///< [9] Generic Mentor interrupt in legacy routing (CTRL.UINT = 1).
            uint32_t                        :  6; // [15:10] Reserved.
            uint32_t TX_FIFO_0              :  1; ///< [16] TX FIFO interrupt for EP0 (USB0 only; reserved on USB1).
            uint32_t TX_FIFO_1              :  1; ///< [17] TX FIFO interrupt for local endpoint 1.
            uint32_t TX_FIFO_2              :  1; ///< [18] TX FIFO interrupt for local endpoint 2.
            uint32_t TX_FIFO_3              :  1; ///< [19] TX FIFO interrupt for local endpoint 3.
            uint32_t TX_FIFO_4              :  1; ///< [20] TX FIFO interrupt for local endpoint 4.
            uint32_t TX_FIFO_5              :  1; ///< [21] TX FIFO interrupt for local endpoint 5.
            uint32_t TX_FIFO_6              :  1; ///< [22] TX FIFO interrupt for local endpoint 6.
            uint32_t TX_FIFO_7              :  1; ///< [23] TX FIFO interrupt for local endpoint 7.
            uint32_t TX_FIFO_8              :  1; ///< [24] TX FIFO interrupt for local endpoint 8.
            uint32_t TX_FIFO_9              :  1; ///< [25] TX FIFO interrupt for local endpoint 9.
            uint32_t TX_FIFO_10             :  1; ///< [26] TX FIFO interrupt for local endpoint 10.
            uint32_t TX_FIFO_11             :  1; ///< [27] TX FIFO interrupt for local endpoint 11.
            uint32_t TX_FIFO_12             :  1; ///< [28] TX FIFO interrupt for local endpoint 12.
            uint32_t TX_FIFO_13             :  1; ///< [29] TX FIFO interrupt for local endpoint 13.
            uint32_t TX_FIFO_14             :  1; ///< [30] TX FIFO interrupt for local endpoint 14.
            uint32_t TX_FIFO_15             :  1; ///< [31] TX FIFO interrupt for local endpoint 15.
        } b;
        uint32_t reg;
    };

    /// Packet termination mode per endpoint for TXMODE/RXMODE (TI TRM Tables 16-85, 16-86, 16-121, 16-122).
    /// Encoding per 2-bit field: 00 Transparent, 01 RNDIS, 10 Linux CDC, 11 Generic RNDIS (or Infinite on RX).
    union USB_WRAP_EP_MODE_reg_t
    {
        struct
        {
            uint32_t EP1_MODE               :  2; ///< [1:0] (RW) Mode for local endpoint 1.
            uint32_t EP2_MODE               :  2; ///< [3:2] (RW) Mode for local endpoint 2.
            uint32_t EP3_MODE               :  2; ///< [5:4] (RW) Mode for local endpoint 3.
            uint32_t EP4_MODE               :  2; ///< [7:6] (RW) Mode for local endpoint 4.
            uint32_t EP5_MODE               :  2; ///< [9:8] (RW) Mode for local endpoint 5.
            uint32_t EP6_MODE               :  2; ///< [11:10] (RW) Mode for local endpoint 6.
            uint32_t EP7_MODE               :  2; ///< [13:12] (RW) Mode for local endpoint 7.
            uint32_t EP8_MODE               :  2; ///< [15:14] (RW) Mode for local endpoint 8.
            uint32_t EP9_MODE               :  2; ///< [17:16] (RW) Mode for local endpoint 9.
            uint32_t EP10_MODE              :  2; ///< [19:18] (RW) Mode for local endpoint 10.
            uint32_t EP11_MODE              :  2; ///< [21:20] (RW) Mode for local endpoint 11.
            uint32_t EP12_MODE              :  2; ///< [23:22] (RW) Mode for local endpoint 12.
            uint32_t EP13_MODE              :  2; ///< [25:24] (RW) Mode for local endpoint 13.
            uint32_t EP14_MODE              :  2; ///< [27:26] (RW) Mode for local endpoint 14.
            uint32_t EP15_MODE              :  2; ///< [29:28] (RW) Mode for local endpoint 15.
            uint32_t                        :  2; // [31:30] Reserved.
        } b;
        uint32_t reg;
    };

    /// Generic RNDIS packet size for one RX endpoint (TI TRM Tables 16-87..16-101, 16-123..16-137).
    union USB_WRAP_GENRNDISEP_reg_t
    {
        struct
        {
            uint32_t SIZE                   : 17; ///< [16:0] (RW) Generic RNDIS packet size in bytes (multiple of RXMAXP; 0 selects Infinite mode).
            uint32_t                        : 15; // [31:17] Reserved.
        } b;
        uint32_t reg;
    };

    /// RX AutoReq control per endpoint for CPPI DMA (TI TRM Tables 16-102 and 16-138).
    /// Encoding per 2-bit field: 00 no auto req, 01 auto req on all but EOP, 10 reserved, 11 auto req always.
    union USB_WRAP_AUTOREQ_reg_t
    {
        struct
        {
            uint32_t RX1_AUTOREQ            :  2; ///< [1:0] (RW) AutoReq mode for RX endpoint 1.
            uint32_t RX2_AUTOREQ            :  2; ///< [3:2] (RW) AutoReq mode for RX endpoint 2.
            uint32_t RX3_AUTOREQ            :  2; ///< [5:4] (RW) AutoReq mode for RX endpoint 3.
            uint32_t RX4_AUTOREQ            :  2; ///< [7:6] (RW) AutoReq mode for RX endpoint 4.
            uint32_t RX5_AUTOREQ            :  2; ///< [9:8] (RW) AutoReq mode for RX endpoint 5.
            uint32_t RX6_AUTOREQ            :  2; ///< [11:10] (RW) AutoReq mode for RX endpoint 6.
            uint32_t RX7_AUTOREQ            :  2; ///< [13:12] (RW) AutoReq mode for RX endpoint 7.
            uint32_t RX8_AUTOREQ            :  2; ///< [15:14] (RW) AutoReq mode for RX endpoint 8.
            uint32_t RX9_AUTOREQ            :  2; ///< [17:16] (RW) AutoReq mode for RX endpoint 9.
            uint32_t RX10_AUTOREQ           :  2; ///< [19:18] (RW) AutoReq mode for RX endpoint 10.
            uint32_t RX11_AUTOREQ           :  2; ///< [21:20] (RW) AutoReq mode for RX endpoint 11.
            uint32_t RX12_AUTOREQ           :  2; ///< [23:22] (RW) AutoReq mode for RX endpoint 12.
            uint32_t RX13_AUTOREQ           :  2; ///< [25:24] (RW) AutoReq mode for RX endpoint 13.
            uint32_t RX14_AUTOREQ           :  2; ///< [27:26] (RW) AutoReq mode for RX endpoint 14.
            uint32_t RX15_AUTOREQ           :  2; ///< [29:28] (RW) AutoReq mode for RX endpoint 15.
            uint32_t                        :  2; // [31:30] Reserved.
        } b;
        uint32_t reg;
    };

    /// Timing for the active-high AVALID fix path. Reset 0x0280DE80 (TI TRM Tables 16-103 and 16-139).
    union USB_WRAP_SRPFIXTIME_reg_t
    {
        struct
        {
            uint32_t SRPFIXTIME             : 32; ///< [31:0] (RW) Maximum SRP fix window in 60 MHz cycles (default 700 ms).
        } b;
        uint32_t reg;
    };

    /// USB endpoint DMA teardown request register. Reset 0 (TI TRM Tables 16-104 and 16-140).
    union USB_WRAP_TDOWN_reg_t
    {
        struct
        {
            uint32_t                        :  1; // [0] Reserved.
            uint32_t RX_TDOWN               : 15; ///< [15:1] (RW) RX endpoint teardown (bit 1 = EP1 .. bit 15 = EP15). Write 1, reads 0.
            uint32_t                        :  1; // [16] Reserved.
            uint32_t TX_TDOWN               : 15; ///< [31:17] (RW) TX endpoint teardown (bit 17 = EP1 .. bit 31 = EP15). Write 1, reads 0.
        } b;
        uint32_t reg;
    };

    /// Port UTMI signal controls and overrides. Reset 0x00200002 (TI TRM Tables 16-105 and 16-141).
    union USB_WRAP_UTMI_reg_t
    {
        struct
        {
            uint32_t FSSE0EXT               :  1; ///< [0] (RW) External full-speed SE0 input to PHY.
            uint32_t FSDATAEXT              :  1; ///< [1] (RW) External full-speed data input to PHY.
            uint32_t WORDINTERFACE          :  1; ///< [2] (RW) UTMI word-interface select input to PHY.
            uint32_t                        :  5; // [7:3] Reserved.
            uint32_t DATAINH                :  8; ///< [15:8] (RW) Upper transmit byte on UTMI word interface.
            uint32_t TXVALIDH               :  1; ///< [16] (RW) Qualifies high transmit byte on UTMI word interface.
            uint32_t FSXCVROWNER            :  1; ///< [17] (RW) Full-speed transceiver ownership input to PHY.
            uint32_t TXENABLEN              :  1; ///< [18] (RW) Active-low transmit-enable input to PHY.
            uint32_t VBUSVLDEXT             :  1; ///< [19] (RW) External VBUS-valid input to PHY.
            uint32_t VBUSVLDEXTSEL          :  1; ///< [20] (RW) Selects external VBUS-valid input in VBUSVLDEXT.
            uint32_t OTGDISABLE             :  1; ///< [21] (RW) OTG-disable input to PHY.
            uint32_t TXBITSTUFFENH          :  1; ///< [22] (RW) Transmit bit-stuff enable for high byte on word interface.
            uint32_t TXBITSTUFFEN           :  1; ///< [23] (RW) Transmit bit-stuff enable input to PHY.
            uint32_t                        :  8; // [31:24] Reserved.
        } b;
        uint32_t reg;
    };

    /// UTMI loopback test control/observe register. Reset 0x82 (TI TRM Tables 16-106 and 16-142).
    union USB_WRAP_UTMILB_reg_t
    {
        struct
        {
            uint32_t                        :  2; // [1:0] Reserved (reset 0x2).
            uint32_t LINESTATE              :  2; ///< [3:2] (RW) Loopback test value for linestate.
            uint32_t                        :  2; // [5:4] Reserved.
            uint32_t RXERROR                :  1; ///< [6] (RW) Loopback test value for rxerror.
            uint32_t VBUSVALID              :  1; ///< [7] (RW) Loopback test value for vbusvalid (reset 1).
            uint32_t AVALID                 :  1; ///< [8] (RW) Loopback test value for avalid.
            uint32_t SESSEND                :  1; ///< [9] (RW) Loopback test value for sessend.
            uint32_t HOSTDISCON             :  1; ///< [10] (RW) Loopback test value for hostdiscon.
            uint32_t IDDIG                  :  1; ///< [11] (RW) Loopback test value for iddig.
            uint32_t                        :  4; // [15:12] Reserved.
            uint32_t IDPULLUP               :  1; ///< [16] (R) Observed value for idpullup.
            uint32_t DMPULLDOWN             :  1; ///< [17] (R) Observed value for dmpulldown.
            uint32_t DPPULLDOWN             :  1; ///< [18] (R) Observed value for dppulldown.
            uint32_t DISCHRGVBUS            :  1; ///< [19] (R) Observed value for dischrgvbus.
            uint32_t CHRGVBUS               :  1; ///< [20] (R) Observed value for chrgvbus.
            uint32_t DRVVBUS                :  1; ///< [21] (R) Observed value for drvvbus.
            uint32_t TERMSEL                :  1; ///< [22] (R) Observed value for termsel.
            uint32_t XCVRSEL                :  2; ///< [24:23] (R) Observed value for xcvrsel.
            uint32_t TXVALID                :  1; ///< [25] (R) Observed value for txvalid.
            uint32_t OPMODE                 :  2; ///< [27:26] (R) Observed value for opmode.
            uint32_t SUSPENDM               :  1; ///< [28] (R) Observed value for suspendm.
            uint32_t                        :  3; // [31:29] Reserved.
        } b;
        uint32_t reg;
    };

    /// Host/Peripheral role override and test selection. Reset 0x100 (TI TRM Tables 16-107 and 16-143).
    union USB_WRAP_MODE_reg_t
    {
        struct
        {
            uint32_t LOOPBACK               :  1; ///< [0] (RW) 0 normal mode, 1 loopback test mode.
            uint32_t PHY_TEST               :  1; ///< [1] (RW) 0 normal mode, 1 PHY test mode.
            uint32_t                        :  5; // [6:2] Reserved.
            uint32_t IDDIG_MUX              :  1; ///< [7] (RW) 0 takes IDDIG from PHY, 1 takes IDDIG from bit 8.
            uint32_t IDDIG                  :  1; ///< [8] (RW) Override value when IDDIG_MUX = 1: 0 = A-type (Host), 1 = B-type (Device).
            uint32_t                        : 23; // [31:9] Reserved.
        } b;
        uint32_t reg;
    };

    // =========================================================================
    // USB2PHY Registers (TI TRM section 16.4.4, Table 16-144)
    // =========================================================================

    /// USB2PHY termination control. Offset 0x00, reset 0x01000800 (TI TRM Table 16-145).
    union USB2PHY_TERM_CTRL_reg_t
    {
        struct
        {
            uint32_t RTERM_CAL              :  7; ///< [6:0] (RW) Current/override Rterm calibration code.
            uint32_t USE_RTERM_CAL_REG      :  1; ///< [7] (RW) 1 overrides Rterm cal code with RTERM_CAL.
            uint32_t DISABLE_TEMP_TRACK     :  1; ///< [8] (RW) Disables temperature tracking of termination calibration.
            uint32_t RESTART_RTERM_CAL      :  1; ///< [9] (RW) Any toggle (0->1 or 1->0) restarts Rterm calibration.
            uint32_t RTERM_COMP_OUT         :  1; ///< [10] (R) Master loop comparator output.
            uint32_t HS_CODE_SEL            :  3; ///< [13:11] (RW) HS termination impedance code (000b..011b).
            uint32_t RTERM_RMX              :  7; ///< [20:14] (RW) Current/override termination resistor trim code.
            uint32_t USE_RTERM_RMX_REG      :  1; ///< [21] (RW) 1 overrides trim code with RTERM_RMX.
            uint32_t                        :  2; // [23:22] Reserved.
            uint32_t FS_CODE_SEL            :  4; ///< [27:24] (RW) FS code selection control.
            uint32_t RTERM_CAL_DONE         :  1; ///< [28] (R) Rterm calibration complete flag.
            uint32_t ALWAYS_UPDATE          :  1; ///< [29] (RW) 1 updates calibration code immediately without waiting for idle.
            uint32_t                        :  2; // [31:30] Reserved.
        } b;
        uint32_t reg;
    };

    /// USB2PHY RX calibration. Offset 0x04, reset 0 (TI TRM Table 16-146).
    union USB2PHY_RX_CALIB_reg_t
    {
        struct
        {
            uint32_t RESTART_SQ_CAL         :  1; ///< [0] (RW) Continuous squelch calibration restart cycles when 1.
            uint32_t SQ_CAL_DONE            :  1; ///< [1] (R) Squelch calibration done flag.
            uint32_t SQ_COMP_OUT            :  1; ///< [2] (R) Squelch comparator output.
            uint32_t SQ_OFF_CODE_DAC3       :  5; ///< [7:3] (RW) Squelch offset code for DAC3.
            uint32_t USE_SQ_OFF_DAC3        :  1; ///< [8] (RW) Override squelch offset DAC3 code when 1.
            uint32_t SQ_OFF_CODE_DAC2       :  5; ///< [13:9] (RW) Squelch offset code for DAC2.
            uint32_t USE_SQ_OFF_DAC2        :  1; ///< [14] (RW) Override squelch offset DAC2 code when 1.
            uint32_t SQ_OFF_CODE_DAC1       :  6; ///< [20:15] (RW) Squelch offset code for DAC1.
            uint32_t USE_SQ_OFF_DAC1        :  1; ///< [21] (RW) Override squelch offset DAC1 code when 1.
            uint32_t HSRX_CAL_DONE          :  1; ///< [22] (R) HSRX calibration done flag.
            uint32_t HSRX_COMP_OUT          :  1; ///< [23] (R) HSRX comparator output.
            uint32_t HS_OFF_CODE            :  6; ///< [29:24] (RW) HS offset code.
            uint32_t USE_HS_OFF_REG         :  1; ///< [30] (RW) Override HS offset correction with HS_OFF_CODE when 1.
            uint32_t RESTART_HSRX_CAL       :  1; ///< [31] (RW) 0->1 restarts HSRX calibration state machine.
        } b;
        uint32_t reg;
    };

    /// USB2PHY DLLHS_2 control and linestate debounce. Offset 0x08, reset 0x1F (TI TRM Table 16-147).
    union USB2PHY_DLLHS_2_reg_t
    {
        struct
        {
            uint32_t LINESTATE_DEBOUNCE_CNTL :  4; ///< [3:0] (RW) Linestate debounce filter control.
            uint32_t LINESTATE_DEBOUNCE_EN   :  1; ///< [4] (RW) Enables the linestate debounce filter.
            uint32_t                         : 11; // [15:5] Reserved.
            uint32_t DLLHS_STATUS_LDO        :  8; ///< [23:16] (R) DLLHS LDO status (DFT).
            uint32_t DLLHS_CNTRL_LDO         :  8; ///< [31:24] (RW) DLLHS LDO control (DFT).
        } b;
        uint32_t reg;
    };

    /// USB2PHY receiver test register 2. Offset 0x0C, reset 0 (TI TRM Table 16-148).
    union USB2PHY_RX_TEST_2_reg_t
    {
        struct
        {
            uint32_t CDR_TESTOUT            :  8; ///< [7:0] (R) CDR debug output bits.
            uint32_t                        :  3; // [10:8] Reserved.
            uint32_t INTDATAOUTREG          : 16; ///< [26:11] (RW) Bypass receive data when USEINTDATAOUT = 1.
            uint32_t USEINTDATAOUT          :  1; ///< [27] (RW) Bypass analog RX path using INTDATAOUTREG.
            uint32_t RXPIDERR               :  1; ///< [28] (R) RX data packet PID error flag.
            uint32_t PHYCLKOUTINVERSION     :  1; ///< [29] (RW) Inverts phase of PHYCLKOUT.
            uint32_t HSOSBITINVERSION       :  1; ///< [30] (RW) Inverts HSOS bits.
            uint32_t HSOSREVERSAL           :  1; ///< [31] (RW) Swaps dataout from HSOS.
        } b;
        uint32_t reg;
    };

    /// USB2PHY charger detect control. Offset 0x14, reset 0 (TI TRM Table 16-149).
    union USB2PHY_CHRG_DET_reg_t
    {
        struct
        {
            uint32_t FOR_CE                 :  1; ///< [0] (RW) Force CE = 1 when set.
            uint32_t CHG_DET_VCTRL          :  2; ///< [2:1] (RW) Charger detect voltage buffer control.
            uint32_t CHG_DET_ICTRL          :  2; ///< [4:3] (RW) Charger detect current control.
            uint32_t                        :  2; // [6:5] Reserved.
            uint32_t CHG_DET_TIMER          :  6; ///< [12:7] (RW) Charger detect timer control.
            uint32_t CHG_DET_OSC_CNTRL      :  2; ///< [14:13] (RW) Charger detect oscillator control.
            uint32_t COMP_DM                :  1; ///< [15] (R) Comparator value on DM line.
            uint32_t COMP_DP                :  1; ///< [16] (R) Comparator value on DP line.
            uint32_t CHG_VSRC_EN            :  1; ///< [17] (RW) Charger voltage source enable / observe.
            uint32_t CHG_ISINK_EN           :  1; ///< [18] (RW) Charger current sink enable / observe.
            uint32_t                        :  2; // [20:19] Reserved.
            uint32_t DATA_DET               :  1; ///< [21] (R) Output of data-detect comparator.
            uint32_t CHG_DETECTED           :  1; ///< [22] (R) Same signal as CE.
            uint32_t CHG_DET_DONE           :  1; ///< [23] (R) Charger detect protocol completed.
            uint32_t RESTART_CHG_DET        :  1; ///< [24] (RW) 0->1 restarts charger detection protocol.
            uint32_t CHG_DET_EXT_CTL        :  1; ///< [25] (RW) External control override / observe.
            uint32_t SINK_ON_DP             :  1; ///< [26] (RW) Sink on DP override / observe.
            uint32_t SRC_ON_DM              :  1; ///< [27] (RW) Source on DM override / observe.
            uint32_t DIS_CHG_DET            :  1; ///< [28] (RW) Disable charger detect override / observe.
            uint32_t USE_CHG_DET_REG        :  1; ///< [29] (RW) Use bits 28:24 and 18:17 from this register.
            uint32_t                        :  2; // [31:30] Reserved.
        } b;
        uint32_t reg;
    };

    /// USB2PHY power and PLL control. Offset 0x18, reset 0x00400000 (TI TRM Table 16-150).
    union USB2PHY_PWR_CNTL_reg_t
    {
        struct
        {
            uint32_t                        :  1; // [0] Reserved.
            uint32_t PD                     :  1; ///< [1] (RW) Override value for power-down (PD).
            uint32_t USE_PD_REG             :  1; ///< [2] (RW) Use bit 1 as PD override when set.
            uint32_t DATAPOLARITYN          :  1; ///< [3] (RW) Override value for datapolarityn.
            uint32_t USE_DATAPOLARITYN_REG  :  1; ///< [4] (RW) Use bit 3 as datapolarityn override when set.
            uint32_t USEPLLLOCK             :  1; ///< [5] (RW) 1 gates PHY clock activity until PLLLOCK = 1.
            uint32_t PLLLOCK                :  1; ///< [6] (R) Lock signal from PHY PLL.
            uint32_t                        :  2; // [8:7] Reserved.
            uint32_t FORCEPLLON             :  1; ///< [9] (RW) Forces PHY PLL ON.
            uint32_t FORCELDOON             :  1; ///< [10] (RW) Forces PHY LDO ON.
            uint32_t FORCEPLLSLOWCLK        :  1; ///< [11] (RW) Forces PHY PLL into slow-clock mode.
            uint32_t LDOPWRCOUNTER          : 15; ///< [26:12] (RW) LDO power-up counter value (reset 0x400).
            uint32_t RESETDONE_CHGDET       :  1; ///< [27] (R) Reset synced to charger-detect oscillator domain.
            uint32_t RESETDONEMCLK          :  1; ///< [28] (R) Reset synced to MCLK.
            uint32_t VMAIN_GLOBAL_RESET_DONE : 1; ///< [29] (R) LDO up and PLL LOCK available.
            uint32_t RESET_DONE_VMAIN       :  1; ///< [30] (R) LDO up, PLL LOCK available and utmi_reset de-asserted.
            uint32_t RESETDONETCLK          :  1; ///< [31] (R) Reset synced to TCLK.
        } b;
        uint32_t reg;
    };

    /// USB2PHY UTMI override register 1. Offset 0x1C, reset 0 (TI TRM Table 16-151).
    union USB2PHY_UTMI_CNTL_1_reg_t
    {
        struct
        {
            uint32_t TXVALIDH               :  1; ///< [0] (RW) Override value for UTMI TXVALIDH.
            uint32_t TXVALID                :  1; ///< [1] (RW) Override value for UTMI TXVALID.
            uint32_t USETXVALIDREG          :  1; ///< [2] (RW) Use bits 1:0 instead of UTMI interface.
            uint32_t XCVRSEL                :  2; ///< [4:3] (RW) Override value for UTMI XCVRSEL[1:0].
            uint32_t OVERRIDEXCVRSEL        :  1; ///< [5] (RW) Use bits 4:3 instead of UTMI interface.
            uint32_t UTMIRESET              :  1; ///< [6] (RW) Override value for UTMI UTMIRESET.
            uint32_t SUSPENDM               :  1; ///< [7] (RW) Override value for UTMI SUSPENDM.
            uint32_t OVERRIDESUSRESET       :  1; ///< [8] (RW) Override suspend and reset using bits 7:6.
            uint32_t OPMODE                 :  2; ///< [10:9] (RW) Override value for UTMI OPMODE[1:0].
            uint32_t USEOPMODEREG           :  1; ///< [11] (RW) Use bits 10:9 instead of UTMI interface.
            uint32_t DATABUS16OR8           :  1; ///< [12] (RW) Override value for UTMI DATABUS16OR8.
            uint32_t USEDATABUSREG          :  1; ///< [13] (RW) Use bit 12 instead of UTMI interface.
            uint32_t                        :  1; // [14] Reserved.
            uint32_t UTMIDATAIN             : 16; ///< [30:15] (RW) Override value for UTMI DATAIN.
            uint32_t USEUTMIDATAREG         :  1; ///< [31] (RW) Use UTMIDATAIN from this register.
        } b;
        uint32_t reg;
    };

    /// USB2PHY UTMI override and observe register 2. Offset 0x20, reset 0 (TI TRM Table 16-152).
    union USB2PHY_UTMI_CNTL_2_reg_t
    {
        struct
        {
            uint32_t BYPASS_SUSPENDM_EXT    :  1; ///< [0] (RW) Bypass short-suspend pulse extension.
            uint32_t                        :  4; // [4:1] Reserved.
            uint32_t TXENABLEN              :  1; ///< [5] (RW) Override value for TXENABLEN.
            uint32_t FSLSSERIALMODE         :  1; ///< [6] (RW) Override value for FSLSSERIALMODE.
            uint32_t TXDAT                  :  1; ///< [7] (RW) Override value for TXDAT.
            uint32_t TXSE0                  :  1; ///< [8] (RW) Override value for TXSE0.
            uint32_t USEREGSERIALMODE       :  1; ///< [9] (RW) Use bits 8:5 instead of UTMI interface.
            uint32_t                        :  3; // [12:10] Reserved.
            uint32_t DMPULLDOWN             :  1; ///< [13] (RW) Override value for DMPULLDOWN.
            uint32_t DPPULLDOWN             :  1; ///< [14] (RW) Override value for DPPULLDOWN.
            uint32_t TERMSEL                :  1; ///< [15] (RW) Override value for TERMSEL.
            uint32_t USETERMCONTROLREG      :  1; ///< [16] (RW) Use bits 15:13 instead of UTMI interface.
            uint32_t TXBITSTUFFENABLEH      :  1; ///< [17] (RW) Override value for TXBITSTUFFENABLEH.
            uint32_t TXBITSTUFFENABLE       :  1; ///< [18] (RW) Override value for TXBITSTUFFENABLE.
            uint32_t USEBITSTUFFREG         :  1; ///< [19] (RW) Use bits 18:17 instead of UTMI interface.
            uint32_t UTMIRESETDONE          :  1; ///< [20] (R) Observed UTMIRESETDONE signal.
            uint32_t TXREADY                :  1; ///< [21] (R) Observed UTMI TXREADY.
            uint32_t RXERROR                :  1; ///< [22] (R) Observed UTMI RXERROR.
            uint32_t RXACTIVE               :  1; ///< [23] (R) Observed UTMI RXACTIVE.
            uint32_t RXVALIDH               :  1; ///< [24] (R) Observed UTMI RXVALIDH.
            uint32_t RXVALID                :  1; ///< [25] (R) Observed UTMI RXVALID.
            uint32_t LINESTATE              :  2; ///< [27:26] (R) Observed UTMI LINESTATE.
            uint32_t HOSTDISCONNECT         :  1; ///< [28] (R) Observed UTMI HOSTDISCONNECT.
            uint32_t RXDM                   :  1; ///< [29] (R) Observed UTMI RXDM.
            uint32_t RXDP                   :  1; ///< [30] (R) Observed UTMI RXDP.
            uint32_t RXRCV                  :  1; ///< [31] (R) Observed UTMI RXRCV.
        } b;
        uint32_t reg;
    };

    /// USB2PHY built-in self test register. Offset 0x24, reset 0 (TI TRM Table 16-153).
    union USB2PHY_BIST_reg_t
    {
        struct
        {
            uint32_t USE_BIST_TX_PHASES     :  1; ///< [0] (RW) Enable bits 18:16 for TX phase selection.
            uint32_t HS_ALL_ONES_TEST       :  1; ///< [1] (RW) HS all-ones test (DFT).
            uint32_t INTER_PKT_DELAY_TEST   :  1; ///< [2] (RW) Inter-packet delay test (DFT).
            uint32_t                        :  1; // [3] Reserved.
            uint32_t RX_TEST_MODE           :  1; ///< [4] (RW) RX test mode (DFT).
            uint32_t OP_CODE                :  2; ///< [6:5] (RW) BIST op-code (DFT).
            uint32_t                        :  3; // [9:7] Reserved.
            uint32_t BIST_BUSY              :  1; ///< [10] (R) BIST currently running.
            uint32_t BIST_PASS              :  1; ///< [11] (R) BIST passed.
            uint32_t SWEEP_MODE             :  3; ///< [14:12] (RW) CDR frequency sweep mode (DFT).
            uint32_t SWEEP_EN               :  1; ///< [15] (RW) Enable frequency sweep on CDR.
            uint32_t BIST_OP_PHASE_SEL      :  3; ///< [18:16] (RW) Transmit phase during BIST.
            uint32_t LOOPBACK_EN            :  1; ///< [19] (RW) Enable PHY BIST loopback.
            uint32_t BIST_PKT_LENGTH        :  9; ///< [28:20] (RW) BIST packet length / address select.
            uint32_t BIST_CRC_CALC_EN       :  1; ///< [29] (RW) Enable CRC calculation during BIST.
            uint32_t REDUCED_SWING          :  1; ///< [30] (RW) Reduced TX swing in BIST mode.
            uint32_t BIST_START             :  1; ///< [31] (RW) Start BIST when set to 1.
        } b;
        uint32_t reg;
    };

    /// USB2PHY BIST CRC value. Offset 0x28, reset 0 (TI TRM Table 16-154).
    union USB2PHY_BIST_CRC_reg_t
    {
        struct
        {
            uint32_t BIST_CRC               : 32; ///< [31:0] (RW) CRC value from BIST.
        } b;
        uint32_t reg;
    };

    /// USB2PHY CDR and BIST register 2. Offset 0x2C, reset 0 (TI TRM Table 16-155).
    union USB2PHY_CDR_BIST2_reg_t
    {
        struct
        {
            uint32_t BIST_END_ADDR          :  6; ///< [5:0] (RW) BIST end address (DFT).
            uint32_t BIST_START_ADDR        :  6; ///< [11:6] (RW) BIST start address (DFT).
            uint32_t FORCE_CDR_PHASE_EN     :  1; ///< [12] (R) Force CDR phase using bits 21:19.
            uint32_t CDR_CONFIGURE          :  5; ///< [17:13] (R) CDR configuration bits.
            uint32_t DISABLE_CDR_FREQ_TRACK :  1; ///< [18] (R) Disable CDR frequency tracking.
            uint32_t FORCE_CDR_PHASE        :  3; ///< [21:19] (R) Forced CDR phase.
            uint32_t CDR_CHOSEN_PHASE       :  3; ///< [24:22] (R) CDR chosen phase.
            uint32_t NUM_DECISIONS          :  3; ///< [27:25] (RW) CDR debug bits.
            uint32_t CDR_EXE_MODE           :  3; ///< [30:28] (RW) CDR debug bits.
            uint32_t CDR_EXE_EN             :  1; ///< [31] (RW) CDR debug enable.
        } b;
        uint32_t reg;
    };

    /// USB2PHY GPIO mode register. Offset 0x30, reset 0 (TI TRM Table 16-156).
    union USB2PHY_GPIO_reg_t
    {
        struct
        {
            uint32_t                        : 18; // [17:0] Reserved.
            uint32_t DPGPIOPIPD             :  1; ///< [18] (RW) GPIO mode DP pull-down enable override.
            uint32_t DMGPIOPIPD             :  1; ///< [19] (RW) GPIO mode DM pull-down enable override.
            uint32_t GPIOCONFIG             :  3; ///< [22:20] (RW) GPIO configuration.
            uint32_t GPIO1P8VCONFIG         :  1; ///< [23] (RW) 1.8 V GPIO configuration override.
            uint32_t DMGPIOY                :  1; ///< [24] (R) DM GPIO Y output readback.
            uint32_t DPGPIOY                :  1; ///< [25] (R) DP GPIO Y output readback.
            uint32_t DMGPIOA                :  1; ///< [26] (RW) DM GPIO A override.
            uint32_t DPGPIOA                :  1; ///< [27] (RW) DP GPIO A override.
            uint32_t DMGPIOGZ               :  1; ///< [28] (RW) DM GPIO GZ override.
            uint32_t DPGPIOGZ               :  1; ///< [29] (RW) DP GPIO GZ override.
            uint32_t GPIOMODE               :  1; ///< [30] (RW) GPIO mode override.
            uint32_t USEGPIOMODEREG         :  1; ///< [31] (RW) Use bits 30:24 from this register.
        } b;
        uint32_t reg;
    };

    /// USB2PHY DLLHS control/debug register. Offset 0x34, reset 0x8000 (TI TRM Table 16-157).
    union USB2PHY_DLLHS_reg_t
    {
        struct
        {
            uint32_t                        :  1; // [0] Reserved.
            uint32_t DLL_FREEZE             :  1; ///< [1] (RW) DLLHS_TEST_LDO[13].
            uint32_t DLL_IDLE               :  1; ///< [2] (RW) DLLHS_TEST_LDO[12].
            uint32_t DLL_CDR_MODE           :  1; ///< [3] (RW) DLL CDR mode.
            uint32_t DLL_FILT               :  2; ///< [5:4] (RW) DLLHS_TEST_LDO[10:9].
            uint32_t DLL_RATE               :  2; ///< [7:6] (RW) DLLHS_TEST_LDO[8:7].
            uint32_t FORCE_DLL_CODE         :  1; ///< [8] (RW) DLLHS_TEST_LDO[11].
            uint32_t DLL_FORCED_CODE        :  6; ///< [14:9] (RW) Forced DLL code.
            uint32_t DLL_PHS0_8             :  1; ///< [15] (RW) DLLHS_TEST_LDO[6] (reset 1).
            uint32_t DLL_SEL_COD            :  3; ///< [18:16] (RW) DLLHS_TEST_LDO[5:3].
            uint32_t DLL_LOCKCHK            :  2; ///< [20:19] (RW) DLLHS_TEST_LDO[2:1].
            uint32_t DLL_SEL_CODE_PHS       :  1; ///< [21] (RW) DLLHS_TEST_LDO[0].
            uint32_t DLLHS_GENERATED_CODE   :  6; ///< [27:22] (R) AFE generated DLLHS code.
            uint32_t DLLHS_LOCK             :  1; ///< [28] (R) AFE DLLHS lock output.
            uint32_t                        :  3; // [31:29] Reserved.
        } b;
        uint32_t reg;
    };

    /// USB2PHYCM and LDO config/status. Offset 0x3C, reset 0 (TI TRM Table 16-158).
    union USB2PHY_CM_CONFIG_reg_t
    {
        struct
        {
            uint32_t LDOSTATUS              :  2; ///< [1:0] (R) LDO status bits.
            uint32_t LDOCONFIG              : 16; ///< [17:2] (RW) LDO configuration bits.
            uint32_t CMSTATUS               :  6; ///< [23:18] (R) Common-mode status bits.
            uint32_t CONFIGURECM            :  8; ///< [31:24] (RW) Common-mode configuration bits.
        } b;
        uint32_t reg;
    };

    /// USB2PHY analog-digital interface register 1. Offset 0x44, reset 0 (TI TRM Table 16-159).
    union USB2PHY_AD_IF_REG1_reg_t
    {
        struct
        {
            uint32_t SQUELCH                :  1; ///< [0] (R) Squelch status.
            uint32_t LSFS_RX_DATA           :  1; ///< [1] (R) LS/FS RX data.
            uint32_t LSHOSTMODE             :  1; ///< [2] (RW) Low-speed host mode bypass.
            uint32_t USE_LSHOST_REG         :  1; ///< [3] (RW) Use bit 2 override.
            uint32_t DISCON_DETECT          :  1; ///< [4] (R) Disconnect detect status.
            uint32_t DLL_RX_DATA            :  1; ///< [5] (R) DLL RX data.
            uint32_t RTERM_CAL_EN           :  1; ///< [6] (RW) Rterm calibration enable.
            uint32_t TEST_RTERM_CAL_CONTROL :  1; ///< [7] (RW) Override for bit 6.
            uint32_t SQ_CAL_EN2             :  1; ///< [8] (RW) Squelch cal enable 2 (bit 8 per Table 16-159).
            uint32_t SQ_CAL_EN1             :  1; ///< [9] (RW) Squelch cal enable 1 (bit 9 per Table 16-159).
            uint32_t SQ_CAL_EN3             :  1; ///< [10] (RW) Squelch cal enable 3 (bit 10 per Table 16-159).
            uint32_t TEST_SQ_CAL_CONTROL    :  1; ///< [11] (RW) Override for bits 10:8.
            uint32_t                        :  1; // [12] Reserved.
            uint32_t FSTX_PRE_EN            :  1; ///< [13] (RW) FS TX pre-enable.
            uint32_t FSTX_GZ                :  1; ///< [14] (RW) FS TX GZ.
            uint32_t TEST_FS_MODE           :  1; ///< [15] (RW) Override for bits 14:12.
            uint32_t HS_CHIRP               :  1; ///< [16] (RW) HS chirp control.
            uint32_t HS_HV_SW               :  1; ///< [17] (RW) HS HV switch.
            uint32_t TEST_HS_MODE           :  1; ///< [18] (RW) Override for bits 17:16.
            uint32_t HS_RX_EN               :  1; ///< [19] (RW) HS RX enable.
            uint32_t SQ_EN                  :  1; ///< [20] (RW) Squelch enable.
            uint32_t                        :  1; // [21] Reserved.
            uint32_t FS_RX_EN               :  1; ///< [22] (RW) FS RX enable.
            uint32_t HS_TX_EN               :  1; ///< [23] (RW) HS TX enable.
            uint32_t TEST_EN_CNTRL          :  1; ///< [24] (RW) Override for bits 23:19.
            uint32_t HS_RX_PRE_EN           :  1; ///< [25] (RW) HS RX pre-enable.
            uint32_t HS_TX_PRE_EN           :  1; ///< [26] (RW) HS TX pre-enable.
            uint32_t SQ_PRE_EN              :  1; ///< [27] (RW) Squelch pre-enable.
            uint32_t TEST_PRE_EN_CNTRL      :  1; ///< [28] (RW) Override for bits 27:25.
            uint32_t FS_TX_DATA             :  1; ///< [29] (RW) FS TX data.
            uint32_t HS_TX_DATA             :  1; ///< [30] (RW) HS TX data.
            uint32_t USE_AD_DATA_REG        :  1; ///< [31] (RW) Override for bits 30:29.
        } b;
        uint32_t reg;
    };

    /// USB2PHY analog-digital interface register 2. Offset 0x48, reset 0 (TI TRM Table 16-160).
    union USB2PHY_AD_IF_REG2_reg_t
    {
        struct
        {
            uint32_t PORZ                   :  1; ///< [0] (R) Digital PORZ on A-D interface.
            uint32_t SPARE_IN_CORE          :  5; ///< [5:1] (RW) Spare input to core.
            uint32_t DP_DM_5V_SHORT         :  1; ///< [6] (R) DP/DM 5 V short flag.
            uint32_t DM_PULLDOWN_EN_CORE    :  1; ///< [7] (RW) DM pull-down enable.
            uint32_t DP_PULLDOWN_EN_CORE    :  1; ///< [8] (RW) DP pull-down enable.
            uint32_t RPU_DM_SW2_EN_CORE     :  1; ///< [9] (RW) DM pull-up switch 2 enable.
            uint32_t RPU_DM_SW1_EN_CORE     :  1; ///< [10] (RW) DM pull-up switch 1 enable.
            uint32_t RPU_DP_SW2_EN_CORE     :  1; ///< [11] (RW) DP pull-up switch 2 enable.
            uint32_t RPU_DP_SW1_EN_CORE     :  1; ///< [12] (RW) DP pull-up switch 1 enable.
            uint32_t USE_RPU_RPD_REG        :  1; ///< [13] (RW) Override for bits 12:7.
            uint32_t HSRX_CAL_EN            :  1; ///< [14] (RW) HSRX calibration enable.
            uint32_t USE_HSRX_CAL_EN_REG    :  1; ///< [15] (RW) Override for bit 14.
            uint32_t SERX_DM_CORE           :  1; ///< [16] (R) Single-ended RX DM.
            uint32_t SERX_DP_CORE           :  1; ///< [17] (R) Single-ended RX DP.
            uint32_t SPARE_OUT_CORE         :  5; ///< [22:18] (R) Spare output from core.
            uint32_t                        :  1; // [23] Reserved.
            uint32_t DISCON_PRE_EN          :  1; ///< [24] (RW) Disconnect pre-enable.
            uint32_t DISCON_EN              :  1; ///< [25] (RW) Disconnect enable.
            uint32_t USE_DISCON_REG         :  1; ///< [26] (RW) Override for bits 25:24.
            uint32_t SUS_DRV_DM_EN          :  1; ///< [27] (RW) Suspend drive DM enable.
            uint32_t SUS_DRV_DM_DATA        :  1; ///< [28] (RW) Suspend drive DM data.
            uint32_t SUS_DRV_DP_EN          :  1; ///< [29] (RW) Suspend drive DP enable.
            uint32_t SUS_DRV_DP_DATA        :  1; ///< [30] (RW) Suspend drive DP data.
            uint32_t USE_SUSP_DRV_REG       :  1; ///< [31] (RW) Override for bits 30:27.
        } b;
        uint32_t reg;
    };

    /// USB2PHY analog-digital interface register 3. Offset 0x4C, reset 0 (TI TRM Table 16-161).
    union USB2PHY_AD_IF_REG3_reg_t
    {
        struct
        {
            uint32_t FARCORE                :  1; ///< [0] (RW) Far-core bypass bit.
            uint32_t USE_FARCORE_REG        :  1; ///< [1] (RW) Override for bit 0.
            uint32_t SPARE_OUT_LDO          :  8; ///< [9:2] (R) Spare output from LDO domain.
            uint32_t SPARE_IN_LDO           :  8; ///< [17:10] (RW) Spare input to LDO domain.
            uint32_t HS_TERM_RES            :  1; ///< [18] (RW) HS termination resistor override.
            uint32_t USE_HS_TERM_RES_REG    :  1; ///< [19] (RW) Override for bit 18.
            uint32_t FSTX_SE0               :  1; ///< [20] (RW) FS TX SE0 bypass.
            uint32_t FSTX_MODE              :  1; ///< [21] (RW) FS TX mode bypass.
            uint32_t USE_FS_REG3            :  1; ///< [22] (RW) Override for bits 21:20.
            uint32_t HSOS_DATA              :  8; ///< [30:23] (RW) HSOS data bypass.
            uint32_t USE_HSOS_DATA_REG      :  1; ///< [31] (RW) Override for bits 30:23.
        } b;
        uint32_t reg;
    };

    /// USB2PHY analog tuning register 2. Offset 0x54, reset 0 (TI TRM Table 16-162).
    union USB2PHY_ANA_CONFIG2_reg_t
    {
        struct
        {
            uint32_t                        : 15; // [14:0] Reserved.
            uint32_t RTERM_TEST             :  3; ///< [17:15] (RW) 000b typical termination; 011b reduces impedance by 2-3%.
            uint32_t                        :  2; // [19:18] Reserved.
            uint32_t REF_GEN_TEST           :  7; ///< [26:20] (RW) Vertical eye amplitude: 0000000b typ, 1100000b +15 mV, 1010000b -15 mV.
            uint32_t                        :  5; // [31:27] Reserved.
        } b;
        uint32_t reg;
    };

    // =========================================================================
    // Mentor MUSBMHDRC Core Registers (Host + Peripheral views)
    // =========================================================================

    /// Peripheral function address. Core offset 0x00 (Mentor 3.2.1).
    /// Write after the Status stage of SET_ADDRESS completes.
    union MUSB_FADDR_reg_t
    {
        struct
        {
            uint8_t  FUNCADDR               :  7; ///< [6:0] (RW, Peripheral) 7-bit USB device address assigned by host.
            uint8_t                         :  1; // [7] Reserved.
        } b;
        uint8_t reg;
    };

    /// Bus reset, suspend, resume and speed control. Core offset 0x01 (Mentor 3.2.2).
    union MUSB_POWER_reg_t
    {
        struct
        {
            uint8_t  ENSUSPEND              :  1; ///< [0] (RW) Enables core SUSPENDM output to PHY (StarterWare: PWRDNPHY).
            uint8_t  SUSPENDM               :  1; ///< [1] (RW in Host) Enter/report suspend state.
            uint8_t  RESUME                 :  1; ///< [2] (RW) Drives resume signaling (Host: 20 ms; Peripheral: 10..15 ms).
            uint8_t  RESET                  :  1; ///< [3] (RW in Host, R in Peripheral) Assert/detect USB bus reset.
            uint8_t  HSMODE                 :  1; ///< [4] (R) High-speed negotiated during bus reset.
            uint8_t  HSENABLE               :  1; ///< [5] (RW) Allow high-speed chirp negotiation during reset.
            uint8_t  SOFTCONN               :  1; ///< [6] (RW, Peripheral) 1 connects internal D+ pull-up, 0 disconnects.
            uint8_t  ISOUPDATE              :  1; ///< [7] (RW, Peripheral) Defer isochronous IN TXPKTRDY until next SOF.
        } b;
        uint8_t reg;
    };

    /// Core TX interrupt bitmap (Mentor 3.2.3/3.2.5). INTRTX is read-to-clear. INTRTXE enables sources.
    union MUSB_INTRTX_reg_t
    {
        struct
        {
            uint16_t EP0                    :  1; ///< [0] Control endpoint 0 interrupt (both IN and OUT stages).
            uint16_t TX_EP                  : 15; ///< [15:1] Transmit endpoint 1-15 flags (bit n -> local EP n).
        } b;
        uint16_t reg;
    };

    /// Core RX interrupt bitmap (Mentor 3.2.4/3.2.6). INTRRX is read-to-clear. INTRRXE enables sources.
    union MUSB_INTRRX_reg_t
    {
        struct
        {
            uint16_t                        :  1; // [0] Reserved.
            uint16_t RX_EP                  : 15; ///< [15:1] Receive endpoint 1-15 flags (bit n -> local EP n).
        } b;
        uint16_t reg;
    };

    /// Core USB common interrupt flags (Mentor 3.2.7-3.2.8). INTRUSB is read-to-clear.
    union MUSB_INTRUSB_reg_t
    {
        struct
        {
            uint8_t  SUSPEND                :  1; ///< [0] Peripheral: suspend detected.
            uint8_t  RESUME                 :  1; ///< [1] Resume detected while suspended.
            uint8_t  RESET_BABBLE           :  1; ///< [2] Peripheral: bus reset; Host: babble after first SOF.
            uint8_t  SOF                    :  1; ///< [3] Start of frame.
            uint8_t  CONNECT                :  1; ///< [4] Host: device connected.
            uint8_t  DISCONNECT             :  1; ///< [5] Host: device detached; Peripheral: session ended.
            uint8_t  SESSION_REQ            :  1; ///< [6] A-device: OTG SRP detected.
            uint8_t  VBUS_ERROR             :  1; ///< [7] A-device: VBUS dropped below valid threshold.
        } b;
        uint8_t reg;
    };

    /// USB frame counter. Core offset 0x0C (Mentor 3.2.9).
    union MUSB_FRAME_reg_t
    {
        struct
        {
            uint16_t NUMBER                 : 11; ///< [10:0] (R) 11-bit USB frame number.
            uint16_t                        :  5; // [15:11] Reserved.
        } b;
        uint16_t reg;
    };

    /// Endpoint selector for indexed bank 0x10-0x1F and dynamic FIFO regs 0x62-0x67 (Mentor 3.2.10).
    union MUSB_INDEX_reg_t
    {
        struct
        {
            uint8_t  EP                     :  4; ///< [3:0] (RW) Local endpoint index 0-15.
            uint8_t                         :  4; // [7:4] Reserved.
        } b;
        uint8_t reg;
    };

    /// USB 2.0 test mode control. Core offset 0x0F (Mentor 3.2.11).
    union MUSB_TESTMODE_reg_t
    {
        struct
        {
            uint8_t  TEST_SE0_NAK           :  1; ///< [0] (RW) Enter USB 2.0 Test_SE0_NAK mode.
            uint8_t  TEST_J                 :  1; ///< [1] (RW) Enter USB 2.0 Test_J mode.
            uint8_t  TEST_K                 :  1; ///< [2] (RW) Enter USB 2.0 Test_K mode.
            uint8_t  TEST_PACKET            :  1; ///< [3] (RW) Enter USB 2.0 Test_Packet mode.
            uint8_t  FORCE_HS               :  1; ///< [4] (RW) Force High-Speed mode for test.
            uint8_t  FORCE_FS               :  1; ///< [5] (RW) Force Full-Speed mode for test.
            uint8_t  FIFO_ACCESS            :  1; ///< [6] (W1) Transfer EP0 TX FIFO packet to EP0 RX FIFO.
            uint8_t  FORCE_HOST             :  1; ///< [7] (RW) Force Host mode for test.
        } b;
        uint8_t reg;
    };

    /// Session control and connected-device state. Core offset 0x60 (Mentor 3.2.12).
    union MUSB_DEVCTL_reg_t
    {
        struct
        {
            uint8_t  SESSION                :  1; ///< [0] (RW) Start/end OTG session (Host: drives VBUS).
            uint8_t  HOSTREQ                :  1; ///< [1] (RW) Request Host role (OTG HNP).
            uint8_t  HOSTMODE               :  1; ///< [2] (R) 1 Host mode, 0 Peripheral mode.
            uint8_t  VBUS                   :  2; ///< [4:3] (R) 0 <SessionEnd, 1 <AValid, 2 <VBUSValid, 3 >=VBUSValid.
            uint8_t  LSDEV                  :  1; ///< [5] (R, Host) Low-speed device detected.
            uint8_t  FSDEV                  :  1; ///< [6] (R, Host) Full-speed (or pre-reset HS) device detected.
            uint8_t  BDEVICE                :  1; ///< [7] (R) 1 B-device (ID high), 0 A-device (ID low).
        } b;
        uint8_t reg;
    };

    /// FIFO data port for one local endpoint (Mentor 3.4).
    /// Access width (32/16/8 bit) advances the FIFO by that many bytes.
    union MUSB_FIFO_reg_t
    {
        struct
        {
            uint32_t DATA                   : 32; ///< [31:0] (RW) Little-endian payload bytes.
        } b;
        uint32_t reg;
        uint8_t reg8;
        uint16_t reg16;
    };

    /// Dynamic TX or RX FIFO size for INDEX-selected endpoint (Mentor 3.10.1-3.10.2).
    /// AM335x provides 32 KiB FIFO RAM per controller; bytes 0-63 are fixed for EP0.
    union MUSB_FIFOSZ_reg_t
    {
        struct
        {
            uint8_t  SZ                     :  4; ///< [3:0] (RW) Packet buffer size is 8 << SZ bytes (0..9 -> 8..4096 bytes).
            uint8_t  DPB                    :  1; ///< [4] (RW) 0 single buffer, 1 double-packet buffering (2x size).
            uint8_t                         :  3; // [7:5] Reserved.
        } b;
        uint8_t reg;
    };

    /// Dynamic TX or RX FIFO start address for INDEX-selected endpoint (Mentor 3.10.3-3.10.4).
    /// Byte offset divided by 8. On AM335x (32 KiB FIFO), valid range is 0x0008..0x0FFF.
    union MUSB_FIFOADD_reg_t
    {
        struct
        {
            uint16_t ADDR                   : 13; ///< [12:0] (RW) Start address in 8-byte units (AM335x uses bits 11:0).
            uint16_t                        :  3; // [15:13] Reserved.
        } b;
        uint16_t reg;
    };

    /// Implemented endpoint counts. Core offset 0x78 (Mentor 3.10.7).
    union MUSB_EPINFO_reg_t
    {
        struct
        {
            uint8_t  TXENDPOINTS            :  4; ///< [3:0] (R) Number of TX endpoints (excluding EP0).
            uint8_t  RXENDPOINTS            :  4; ///< [7:4] (R) Number of RX endpoints (excluding EP0).
        } b;
        uint8_t reg;
    };

    /// Implemented FIFO RAM width and DMA channel count. Core offset 0x79 (Mentor 3.10.8).
    union MUSB_RAMINFO_reg_t
    {
        struct
        {
            uint8_t  RAMBITS                :  4; ///< [3:0] (R) Address width of FIFO RAM (AM335x: 32 KiB).
            uint8_t  DMACHANS               :  4; ///< [7:4] (R) Number of integrated Mentor DMA channels.
        } b;
        uint8_t reg;
    };

    /// Target function address for local endpoint in Host mode (Mentor 3.5.1).
    union MUSB_FUNCADDR_reg_t
    {
        struct
        {
            uint8_t  ADDR                   :  7; ///< [6:0] (RW) 7-bit target USB device address.
            uint8_t                         :  1; // [7] Reserved.
        } b;
        uint8_t reg;
    };

    /// Target hub routing for split transactions in Host mode (Mentor 3.5.2).
    union MUSB_HUBADDR_reg_t
    {
        struct
        {
            uint8_t  ADDR                   :  7; ///< [6:0] (RW) High-speed hub address (0 for direct connection).
            uint8_t  MULTI_TT               :  1; ///< [7] (RW) 1 multi-TT hub, 0 single-TT hub.
        } b;
        uint8_t reg;
    };

    /// Target hub port for split transactions in Host mode (Mentor 3.5.3).
    union MUSB_HUBPORT_reg_t
    {
        struct
        {
            uint8_t  PORT                   :  7; ///< [6:0] (RW) Downstream hub port number (0 for direct connection).
            uint8_t                         :  1; // [7] Reserved.
        } b;
        uint8_t reg;
    };

    /// Endpoint 0 control/status, Host interpretation (Mentor 3.3.1-3.3.2).
    union MUSB_CSR0_HOST_reg_t
    {
        struct
        {
            uint16_t RXPKTRDY               :  1; ///< [0] (W0C) IN packet received in FIFO0.
            uint16_t TXPKTRDY               :  1; ///< [1] (RW) Set after loading FIFO0; hardware clears after TX.
            uint16_t RXSTALL                :  1; ///< [2] (W0C) Target returned STALL handshake.
            uint16_t SETUPPKT               :  1; ///< [3] (RW) Send SETUP token with TXPKTRDY (resets toggle to DATA0).
            uint16_t ERROR                  :  1; ///< [4] (W0C) Three attempts received no response.
            uint16_t REQPKT                 :  1; ///< [5] (RW) Request IN transaction; clears when RXPKTRDY sets.
            uint16_t STATUSPKT              :  1; ///< [6] (RW) Qualifies TXPKTRDY or REQPKT as Status stage (DATA1).
            uint16_t NAKTIMEOUT             :  1; ///< [7] (W0C) NAKs exceeded NAKLIMIT0.
            uint16_t FLUSHFIFO              :  1; ///< [8] (W1) Flush FIFO0 (only when RXPKTRDY or TXPKTRDY is set).
            uint16_t DATATOGGLE             :  1; ///< [9] (RW) Current EP0 data toggle (write with WR_DATATOGGLE).
            uint16_t WR_DATATOGGLE          :  1; ///< [10] (W1) Commit DATATOGGLE bit in the same write.
            uint16_t DISPING                :  1; ///< [11] (RW) Disable HS PING tokens on EP0 Data/Status stages.
            uint16_t                        :  4; // [15:12] Reserved.
        } b;
        uint16_t reg;
    };

    /// Endpoint 0 control/status, Peripheral interpretation (Mentor 3.3.1-3.3.2).
    union MUSB_CSR0_DEV_reg_t
    {
        struct
        {
            uint16_t RXPKTRDY               :  1; ///< [0] (R) Data or SETUP packet received in FIFO0. Clear via SERVICED_RXPKTRDY.
            uint16_t TXPKTRDY               :  1; ///< [1] (RW) Set after loading FIFO0; hardware clears after TX.
            uint16_t SENTSTALL              :  1; ///< [2] (W0C) STALL handshake was transmitted. Software clears it.
            uint16_t DATAEND                :  1; ///< [3] (W1) Set on last data packet or zero-length data stage.
            uint16_t SETUPEND               :  1; ///< [4] (R) Control transfer ended before DATAEND. Clear via SERVICED_SETUPEND.
            uint16_t SENDSTALL              :  1; ///< [5] (W1) Terminate current control transaction with STALL.
            uint16_t SERVICED_RXPKTRDY      :  1; ///< [6] (W1) Write 1 to clear RXPKTRDY after draining FIFO0.
            uint16_t SERVICED_SETUPEND      :  1; ///< [7] (W1) Write 1 to clear SETUPEND.
            uint16_t FLUSHFIFO              :  1; ///< [8] (W1) Flush FIFO0 (only when RXPKTRDY or TXPKTRDY is set).
            uint16_t                        :  7; // [15:9] Reserved.
        } b;
        uint16_t reg;
    };

    /// EP0 receive count (Mentor 3.3.3).
    union MUSB_COUNT0_reg_t
    {
        struct
        {
            uint8_t  COUNT                  :  7; ///< [6:0] (R) Received byte count in FIFO0 while CSR0.RXPKTRDY is set.
            uint8_t                         :  1; // [7] Reserved.
        } b;
        uint8_t reg;
    };

    /// EP0 target speed in Host mode (Mentor 3.3.4).
    union MUSB_TYPE0_reg_t
    {
        struct
        {
            uint8_t                         :  6; // [5:0] Reserved.
            uint8_t  SPEED                  :  2; ///< [7:6] (RW) 0 default, 1 High Speed, 2 Full Speed, 3 Low Speed.
        } b;
        uint8_t reg;
    };

    /// Host EP0 NAK retry limit (Mentor 3.3.6).
    union MUSB_NAKLIMIT0_reg_t
    {
        struct
        {
            uint8_t  LIMIT                  :  5; ///< [4:0] (RW) 2..16 -> 2^(LIMIT-1) frames/uframes; 0 or 1 disables timeout.
            uint8_t                         :  3; // [7:5] Reserved.
        } b;
        uint8_t reg;
    };

    /// Read-only core build configuration in EP0 window (Mentor 3.3.5).
    union MUSB_CONFIGDATA_reg_t
    {
        struct
        {
            uint8_t  UTMIDW                 :  1; ///< [0] (R) UTMI data width: 0 = 8-bit, 1 = 16-bit.
            uint8_t  SOFTCONE               :  1; ///< [1] (R) POWER.SOFTCONN supported.
            uint8_t  DYNFIFO                :  1; ///< [2] (R) Dynamic FIFO sizing supported.
            uint8_t  HBTXE                  :  1; ///< [3] (R) High-bandwidth ISO TX supported.
            uint8_t  HBRXE                  :  1; ///< [4] (R) High-bandwidth ISO RX supported.
            uint8_t  BIGENDIAN              :  1; ///< [5] (R) 1 big-endian, 0 little-endian.
            uint8_t  MPTXE                  :  1; ///< [6] (R) Automatic TX bulk packet splitting supported.
            uint8_t  MPRXE                  :  1; ///< [7] (R) Automatic RX bulk packet combining supported.
        } b;
        uint8_t reg;
    };

    /// TXMAXP/RXMAXP for local endpoint 1-15 (Mentor 3.3.7 and 3.3.10).
    union MUSB_MAXP_reg_t
    {
        struct
        {
            uint16_t MAXPAYLOAD             : 11; ///< [10:0] (RW) Maximum payload per USB transaction in bytes.
            uint16_t MULT                   :  5; ///< [15:11] (RW) High-bandwidth transaction multiplier / bulk split factor.
        } b;
        uint16_t reg;
    };

    /// Local transmit endpoint control/status in Host mode (Mentor 3.3.8-3.3.9).
    union MUSB_TXCSR_HOST_reg_t
    {
        struct
        {
            uint16_t TXPKTRDY               :  1; ///< [0] (RW) Set after loading TX FIFO; cleared after transmission.
            uint16_t FIFONOTEMPTY           :  1; ///< [1] (R) TX FIFO contains at least one packet.
            uint16_t ERROR                  :  1; ///< [2] (W0C) Bulk/Int: 3 attempts received no handshake.
            uint16_t FLUSHFIFO              :  1; ///< [3] (W1) Discard TX packet and clear TXPKTRDY.
            uint16_t SETUPPKT               :  1; ///< [4] (RW) Send SETUP token with TXPKTRDY.
            uint16_t RXSTALL                :  1; ///< [5] (W0C) STALL handshake received.
            uint16_t CLRDATATOG             :  1; ///< [6] (W1) Reset TX data toggle to DATA0.
            uint16_t NAKTIMEOUT             :  1; ///< [7] (W0C) NAKs exceeded TXINTERVAL limit.
            uint16_t DATATOGGLE             :  1; ///< [8] (RW) Current TX data toggle (write with WR_DATATOGGLE).
            uint16_t WR_DATATOGGLE          :  1; ///< [9] (W1) Commit DATATOGGLE in the same write.
            uint16_t DMAREQMODE             :  1; ///< [10] (RW) 0 DMA request mode 0, 1 DMA request mode 1.
            uint16_t FRCDATATOG             :  1; ///< [11] (RW) Force data toggle advance even without ACK.
            uint16_t DMAREQENAB             :  1; ///< [12] (RW) Enable DMA requests for TX endpoint.
            uint16_t MODE                   :  1; ///< [13] (RW) Shared FIFO direction: 1 TX, 0 RX.
            uint16_t                        :  1; // [14] Reserved.
            uint16_t AUTOSET                :  1; ///< [15] (RW) Auto-set TXPKTRDY on max-size FIFO load.
        } b;
        uint16_t reg;
    };

    /// Local transmit endpoint control/status in Peripheral mode (Mentor 3.3.8-3.3.9).
    union MUSB_TXCSR_DEV_reg_t
    {
        struct
        {
            uint16_t TXPKTRDY               :  1; ///< [0] (RW) Set after loading TX FIFO; cleared after host reads packet.
            uint16_t FIFONOTEMPTY           :  1; ///< [1] (R) TX FIFO contains at least one packet.
            uint16_t UNDERRUN               :  1; ///< [2] (W0C) IN token received when TXPKTRDY = 0 (or ISO underrun).
            uint16_t FLUSHFIFO              :  1; ///< [3] (W1) Flush next TX packet from FIFO (valid when TXPKTRDY = 1).
            uint16_t SENDSTALL              :  1; ///< [4] (RW) Issue STALL handshake to IN tokens until cleared.
            uint16_t SENTSTALL              :  1; ///< [5] (W0C) STALL handshake was transmitted. Software clears it.
            uint16_t CLRDATATOG             :  1; ///< [6] (W1) Reset TX data toggle to DATA0.
            uint16_t INCOMPTX               :  1; ///< [7] (W0C) High-bandwidth ISO TX packet split/incomplete.
            uint16_t                        :  2; // [9:8] Reserved in Peripheral mode.
            uint16_t DMAREQMODE             :  1; ///< [10] (RW) 0 DMA request mode 0, 1 DMA request mode 1.
            uint16_t FRCDATATOG             :  1; ///< [11] (RW) Force TX data toggle advance even without ACK.
            uint16_t DMAREQENAB             :  1; ///< [12] (RW) Enable DMA requests for TX endpoint.
            uint16_t MODE                   :  1; ///< [13] (RW) Shared FIFO direction: 1 TX, 0 RX.
            uint16_t ISO                    :  1; ///< [14] (RW) 1 Isochronous endpoint, 0 Bulk/Interrupt.
            uint16_t AUTOSET                :  1; ///< [15] (RW) Auto-set TXPKTRDY on max-size FIFO load.
        } b;
        uint16_t reg;
    };

    /// Local receive endpoint control/status in Host mode (Mentor 3.3.11-3.3.12).
    union MUSB_RXCSR_HOST_reg_t
    {
        struct
        {
            uint16_t RXPKTRDY               :  1; ///< [0] (W0C) IN packet available in RX FIFO.
            uint16_t FIFOFULL               :  1; ///< [1] (R) RX FIFO full.
            uint16_t ERROR                  :  1; ///< [2] (W0C) Bulk/Int: 3 attempts received no data packet.
            uint16_t DATAERROR              :  1; ///< [3] (W0C) Bulk: NAK timeout; ISO: CRC/bit-stuff error.
            uint16_t FLUSHFIFO              :  1; ///< [4] (W1) Flush RX FIFO packet and clear RXPKTRDY.
            uint16_t REQPKT                 :  1; ///< [5] (RW) Request IN transaction; clears when RXPKTRDY sets.
            uint16_t RXSTALL                :  1; ///< [6] (W0C) Target returned STALL handshake.
            uint16_t CLRDATATOG             :  1; ///< [7] (W1) Reset RX data toggle to DATA0.
            uint16_t INCOMPRX               :  1; ///< [8] (R) High-bandwidth ISO RX packet incomplete.
            uint16_t DATATOGGLE             :  1; ///< [9] (RW) Current RX data toggle (write with WR_DATATOGGLE).
            uint16_t WR_DATATOGGLE          :  1; ///< [10] (W1) Commit DATATOGGLE in the same write.
            uint16_t DMAREQMODE             :  1; ///< [11] (RW) 0 DMA request mode 0, 1 DMA request mode 1.
            uint16_t PIDERROR               :  1; ///< [12] (R, ISO) PID error in received ISO packet.
            uint16_t DMAREQENAB             :  1; ///< [13] (RW) Enable DMA requests for RX endpoint.
            uint16_t AUTOREQ                :  1; ///< [14] (RW) Auto-assert REQPKT when RXPKTRDY clears.
            uint16_t AUTOCLEAR              :  1; ///< [15] (RW) Auto-clear RXPKTRDY on full-size packet drain.
        } b;
        uint16_t reg;
    };

    /// Local receive endpoint control/status in Peripheral mode (Mentor 3.3.11-3.3.12).
    union MUSB_RXCSR_DEV_reg_t
    {
        struct
        {
            uint16_t RXPKTRDY               :  1; ///< [0] (W0C) OUT packet available in RX FIFO. Drain then clear.
            uint16_t FIFOFULL               :  1; ///< [1] (R) RX FIFO cannot accept another packet.
            uint16_t OVERRUN                :  1; ///< [2] (W0C) ISO packet dropped because RX FIFO was full.
            uint16_t DATAERROR              :  1; ///< [3] (R, ISO) CRC or bit-stuff error in received ISO packet.
            uint16_t FLUSHFIFO              :  1; ///< [4] (W1) Discard packet at head of RX FIFO and clear RXPKTRDY.
            uint16_t SENDSTALL              :  1; ///< [5] (RW) Issue STALL handshake to OUT/PING tokens until cleared.
            uint16_t SENTSTALL              :  1; ///< [6] (W0C) STALL handshake was transmitted. Software clears it.
            uint16_t CLRDATATOG             :  1; ///< [7] (W1) Reset RX data toggle to DATA0.
            uint16_t INCOMPRX               :  1; ///< [8] (R) High-bandwidth ISO RX packet incomplete.
            uint16_t                        :  2; // [10:9] Reserved in Peripheral mode.
            uint16_t DMAREQMODE             :  1; ///< [11] (RW) 0 DMA request mode 0, 1 DMA request mode 1.
            uint16_t DISNYET                :  1; ///< [12] (RW) Bulk/Int: disable NYET handshakes (ISO: PID_ERROR).
            uint16_t DMAREQENAB             :  1; ///< [13] (RW) Enable DMA requests for RX endpoint.
            uint16_t ISO                    :  1; ///< [14] (RW) 1 Isochronous endpoint, 0 Bulk/Interrupt.
            uint16_t AUTOCLEAR              :  1; ///< [15] (RW) Auto-clear RXPKTRDY on full-size packet drain.
        } b;
        uint16_t reg;
    };

    /// Local receive endpoint FIFO byte count (Mentor 3.3.13).
    union MUSB_RXCOUNT_reg_t
    {
        struct
        {
            uint16_t COUNT                  : 13; ///< [12:0] (R) Byte count of received packet while RXPKTRDY is set.
            uint16_t                        :  3; // [15:13] Reserved.
        } b;
        uint16_t reg;
    };

    /// Target endpoint, transfer type and link speed for Host TXTYPE/RXTYPE (Mentor 3.3.14, 3.3.16).
    union MUSB_TYPE_reg_t
    {
        struct
        {
            uint8_t  TARGET_EP              :  4; ///< [3:0] (RW) Target USB endpoint number.
            uint8_t  PROTOCOL               :  2; ///< [5:4] (RW) 0 Control, 1 Isochronous, 2 Bulk, 3 Interrupt.
            uint8_t  SPEED                  :  2; ///< [7:6] (RW) 0 default, 1 High Speed, 2 Full Speed, 3 Low Speed.
        } b;
        uint8_t reg;
    };

    /// Transfer interval or NAK timeout for Host TX/RX (Mentor 3.3.15, 3.3.17).
    union MUSB_INTERVAL_reg_t
    {
        struct
        {
            uint8_t  INTERVAL               :  8; ///< [7:0] (RW) Polling interval (Int/ISO) or NAK limit (Bulk).
        } b;
        uint8_t reg;
    };

    /// Host RX packet count for automatic multi-packet IN transfers (Core offset 0x304 + 4*(ep-1)).
    union MUSB_RQPKTCOUNT_reg_t
    {
        struct
        {
            uint32_t COUNT                  : 16; ///< [15:0] (RW) Number of packets to request with AUTOREQ.
            uint32_t                        : 16; // [31:16] Reserved.
        } b;
        uint32_t reg;
    };

    /// Double-packet buffer disable bitmap for RXDPKTBUFDIS (0x340) / TXDPKTBUFDIS (0x342).
    union MUSB_DPKTBUFDIS_reg_t
    {
        struct
        {
            uint16_t                        :  1; // [0] Reserved.
            uint16_t EP_DIS                 : 15; ///< [15:1] (RW) Bit n disables double-packet buffering on local EP n (1..15).
        } b;
        uint16_t reg;
    };

    // =========================================================================
    // Peripheral / Module Structures
    // =========================================================================

    /// USBSS common initialization window. Offsets are relative to 0x47400000.
    /// DMA IRQ and threshold registers at +0x024..+0x244 are modeled in USB_CPPI.hpp.
    struct AM335x_USBSS_Type
    {
        volatile const USB_REV_reg_t              REVREG;        // 0x000
        uint8_t reserved_004[0xC];
        volatile       USBSS_SYSCONFIG_reg_t      SYSCONFIG;     // 0x010
    };

    /// Shared USB0/USB1 wrapper layout (TI TRM Tables 16-72 and 16-108).
    /// Add 0x1000 (USB0) or 0x1800 (USB1) to match USBSS-relative TI table offsets.
    struct AM335x_USB_WRAP_Type
    {
        volatile const USB_REV_reg_t              REV;           // 0x000
        uint8_t reserved_004[0x10];
        volatile       USB_WRAP_CTRL_reg_t        CTRL;          // 0x014
        volatile const USB_WRAP_STAT_reg_t        STAT;          // 0x018
        uint8_t reserved_01c[0x4];
        volatile const USB_WRAP_IRQMSTAT_reg_t    IRQMSTAT;      // 0x020
        uint8_t reserved_024[0x4];                               // Legacy EOI omitted in SPRUH73Q.
        volatile       USB_WRAP_IRQ0_reg_t        IRQSTATRAW0;   // 0x028
        volatile       USB_WRAP_IRQ1_reg_t        IRQSTATRAW1;   // 0x02C
        volatile       USB_WRAP_IRQ0_reg_t        IRQSTAT0;      // 0x030
        volatile       USB_WRAP_IRQ1_reg_t        IRQSTAT1;      // 0x034
        volatile       USB_WRAP_IRQ0_reg_t        IRQENABLESET0; // 0x038
        volatile       USB_WRAP_IRQ1_reg_t        IRQENABLESET1; // 0x03C
        volatile       USB_WRAP_IRQ0_reg_t        IRQENABLECLR0; // 0x040
        volatile       USB_WRAP_IRQ1_reg_t        IRQENABLECLR1; // 0x044
        uint8_t reserved_048[0x28];
        volatile       USB_WRAP_EP_MODE_reg_t     TXMODE;        // 0x070
        volatile       USB_WRAP_EP_MODE_reg_t     RXMODE;        // 0x074
        uint8_t reserved_078[0x8];
        volatile       USB_WRAP_GENRNDISEP_reg_t  GENRNDISEP[15];// 0x080..0x0B8 (EP1..EP15)
        uint8_t reserved_0bc[0x14];
        volatile       USB_WRAP_AUTOREQ_reg_t     AUTOREQ;       // 0x0D0
        volatile       USB_WRAP_SRPFIXTIME_reg_t  SRPFIXTIME;    // 0x0D4
        volatile       USB_WRAP_TDOWN_reg_t       TDOWN;         // 0x0D8
        uint8_t reserved_0dc[0x4];
        volatile       USB_WRAP_UTMI_reg_t        UTMI;          // 0x0E0
        volatile       USB_WRAP_UTMILB_reg_t      UTMILB;        // 0x0E4
        volatile       USB_WRAP_MODE_reg_t        MODE;          // 0x0E8
    };

    /// USB2PHY register map (TI TRM Table 16-144). Base 0x47401300 (PHY0) / 0x47401B00 (PHY1).
    struct AM335x_USB2PHY_Type
    {
        volatile       USB2PHY_TERM_CTRL_reg_t    TERMINATION_CONTROL;   // 0x00
        volatile       USB2PHY_RX_CALIB_reg_t     RX_CALIB;              // 0x04
        volatile       USB2PHY_DLLHS_2_reg_t      DLLHS_2;               // 0x08
        volatile       USB2PHY_RX_TEST_2_reg_t    RX_TEST_2;             // 0x0C
        uint8_t reserved_010[0x4];
        volatile       USB2PHY_CHRG_DET_reg_t     CHRG_DET;              // 0x14
        volatile       USB2PHY_PWR_CNTL_reg_t     PWR_CNTL;              // 0x18
        volatile       USB2PHY_UTMI_CNTL_1_reg_t  UTMI_INTERFACE_CNTL_1; // 0x1C
        volatile       USB2PHY_UTMI_CNTL_2_reg_t  UTMI_INTERFACE_CNTL_2; // 0x20
        volatile       USB2PHY_BIST_reg_t         BIST;                  // 0x24
        volatile       USB2PHY_BIST_CRC_reg_t     BIST_CRC;              // 0x28
        volatile       USB2PHY_CDR_BIST2_reg_t    CDR_BIST2;             // 0x2C
        volatile       USB2PHY_GPIO_reg_t         GPIO;                  // 0x30
        volatile       USB2PHY_DLLHS_reg_t        DLLHS;                 // 0x34
        uint8_t reserved_038[0x4];
        volatile       USB2PHY_CM_CONFIG_reg_t    USB2PHYCM_CONFIG;      // 0x3C
        uint8_t reserved_040[0x4];
        volatile       USB2PHY_AD_IF_REG1_reg_t   AD_INTERFACE_REG1;     // 0x44
        volatile       USB2PHY_AD_IF_REG2_reg_t   AD_INTERFACE_REG2;     // 0x48
        volatile       USB2PHY_AD_IF_REG3_reg_t   AD_INTERFACE_REG3;     // 0x4C
        uint8_t reserved_050[0x4];
        volatile       USB2PHY_ANA_CONFIG2_reg_t  ANA_CONFIG2;           // 0x54
    };

    /// Host control endpoint view (INDEX = 0 or flat +0x100).
    struct MUSB_EP0_HOST_Type
    {
        uint8_t reserved_000[0x2];
        volatile       MUSB_CSR0_HOST_reg_t       CSR0;          // 0x002
        uint8_t reserved_004[0x4];
        volatile const MUSB_COUNT0_reg_t          COUNT0;        // 0x008
        uint8_t reserved_009[0x1];
        volatile       MUSB_TYPE0_reg_t           TYPE0;         // 0x00A
        volatile       MUSB_NAKLIMIT0_reg_t       NAKLIMIT0;     // 0x00B
        uint8_t reserved_00c[0x3];
        volatile const MUSB_CONFIGDATA_reg_t      CONFIGDATA;    // 0x00F
    };

    /// Peripheral control endpoint view (INDEX = 0 or flat +0x100).
    struct MUSB_EP0_DEV_Type
    {
        uint8_t reserved_000[0x2];
        volatile       MUSB_CSR0_DEV_reg_t        CSR0;          // 0x002
        uint8_t reserved_004[0x4];
        volatile const MUSB_COUNT0_reg_t          COUNT0;        // 0x008
        uint8_t reserved_009[0x6];
        volatile const MUSB_CONFIGDATA_reg_t      CONFIGDATA;    // 0x00F
    };

    /// Host endpoint view for local endpoint 1-15.
    struct MUSB_EP_HOST_Type
    {
        volatile       MUSB_MAXP_reg_t            TXMAXP;        // 0x000
        volatile       MUSB_TXCSR_HOST_reg_t      TXCSR;         // 0x002
        volatile       MUSB_MAXP_reg_t            RXMAXP;        // 0x004
        volatile       MUSB_RXCSR_HOST_reg_t      RXCSR;         // 0x006
        volatile const MUSB_RXCOUNT_reg_t         RXCOUNT;       // 0x008
        volatile       MUSB_TYPE_reg_t            TXTYPE;        // 0x00A
        volatile       MUSB_INTERVAL_reg_t        TXINTERVAL;    // 0x00B
        volatile       MUSB_TYPE_reg_t            RXTYPE;        // 0x00C
        volatile       MUSB_INTERVAL_reg_t        RXINTERVAL;    // 0x00D
        uint8_t reserved_00e[0x2];
    };

    /// Peripheral endpoint view for local endpoint 1-15.
    struct MUSB_EP_DEV_Type
    {
        volatile       MUSB_MAXP_reg_t            TXMAXP;        // 0x000
        volatile       MUSB_TXCSR_DEV_reg_t       TXCSR;         // 0x002
        volatile       MUSB_MAXP_reg_t            RXMAXP;        // 0x004
        volatile       MUSB_RXCSR_DEV_reg_t       RXCSR;         // 0x006
        volatile const MUSB_RXCOUNT_reg_t         RXCOUNT;       // 0x008
        uint8_t reserved_00a[0x6];
    };

    /// Target address and hub routing for EP0 in Host mode.
    struct MUSB_TARGET_EP0_HOST_Type
    {
        volatile       MUSB_FUNCADDR_reg_t        TXFUNCADDR;    // 0x000
        uint8_t reserved_001[0x1];
        volatile       MUSB_HUBADDR_reg_t         TXHUBADDR;     // 0x002
        volatile       MUSB_HUBPORT_reg_t         TXHUBPORT;     // 0x003
        uint8_t reserved_004[0x4];
    };

    /// Target address and optional hub routing for local Host endpoint 1-15.
    struct MUSB_TARGET_HOST_Type
    {
        volatile       MUSB_FUNCADDR_reg_t        TXFUNCADDR;    // 0x000
        uint8_t reserved_001[0x1];
        volatile       MUSB_HUBADDR_reg_t         TXHUBADDR;     // 0x002
        volatile       MUSB_HUBPORT_reg_t         TXHUBPORT;     // 0x003
        volatile       MUSB_FUNCADDR_reg_t        RXFUNCADDR;    // 0x004
        uint8_t reserved_005[0x1];
        volatile       MUSB_HUBADDR_reg_t         RXHUBADDR;     // 0x006
        volatile       MUSB_HUBPORT_reg_t         RXHUBPORT;     // 0x007
    };

    /// Indexed endpoint window (+0x010) in Host mode.
    union MUSB_INDEXED_HOST_Type
    {
        MUSB_EP0_HOST_Type EP0;
        MUSB_EP_HOST_Type  EP;
    };

    /// Indexed endpoint window (+0x010) in Peripheral mode.
    union MUSB_INDEXED_DEV_Type
    {
        MUSB_EP0_DEV_Type  EP0;
        MUSB_EP_DEV_Type   EP;
    };

    /// MUSB core register layout (Host view). Flat EP0/EP[0..14] cover local endpoints 0 and 1-15.
    struct AM335x_MUSB_HOST_Type
    {
        volatile       MUSB_FADDR_reg_t           FADDR;         // 0x000
        volatile       MUSB_POWER_reg_t           POWER;         // 0x001
        volatile const MUSB_INTRTX_reg_t          INTRTX;        // 0x002
        volatile const MUSB_INTRRX_reg_t          INTRRX;        // 0x004
        volatile       MUSB_INTRTX_reg_t          INTRTXE;       // 0x006
        volatile       MUSB_INTRRX_reg_t          INTRRXE;       // 0x008
        volatile const MUSB_INTRUSB_reg_t         INTRUSB;       // 0x00A
        volatile       MUSB_INTRUSB_reg_t         INTRUSBE;      // 0x00B
        volatile const MUSB_FRAME_reg_t           FRAME;         // 0x00C
        volatile       MUSB_INDEX_reg_t           INDEX;         // 0x00E
        volatile       MUSB_TESTMODE_reg_t        TESTMODE;      // 0x00F
        volatile       MUSB_INDEXED_HOST_Type     INDEXED;       // 0x010
        volatile       MUSB_FIFO_reg_t            FIFO[16];      // 0x020
        volatile       MUSB_DEVCTL_reg_t          DEVCTL;        // 0x060
        uint8_t reserved_061[0x1];
        volatile       MUSB_FIFOSZ_reg_t          TXFIFOSZ;      // 0x062
        volatile       MUSB_FIFOSZ_reg_t          RXFIFOSZ;      // 0x063
        volatile       MUSB_FIFOADD_reg_t         TXFIFOADD;     // 0x064
        volatile       MUSB_FIFOADD_reg_t         RXFIFOADD;     // 0x066
        uint8_t reserved_068[0x10];
        volatile const MUSB_EPINFO_reg_t          EPINFO;        // 0x078
        volatile const MUSB_RAMINFO_reg_t         RAMINFO;       // 0x079
        volatile       uint8_t                    LINKINFO;      // 0x07A
        volatile       uint8_t                    VPLEN;         // 0x07B
        volatile       uint8_t                    HSEOF1;        // 0x07C
        volatile       uint8_t                    FSEOF1;        // 0x07D
        volatile       uint8_t                    LSEOF1;        // 0x07E
        uint8_t reserved_07f[0x1];
        volatile       MUSB_TARGET_EP0_HOST_Type  TARGET0;       // 0x080
        volatile       MUSB_TARGET_HOST_Type      TARGET[15];    // 0x088
        volatile       MUSB_EP0_HOST_Type         EP0;           // 0x100
        volatile       MUSB_EP_HOST_Type          EP[15];        // 0x110
        uint8_t reserved_200[0x104];
        volatile       MUSB_RQPKTCOUNT_reg_t      RQPKTCOUNT[15];// 0x304..0x33C (EP1..EP15)
        volatile       MUSB_DPKTBUFDIS_reg_t      RXDPKTBUFDIS;  // 0x340
        volatile       MUSB_DPKTBUFDIS_reg_t      TXDPKTBUFDIS;  // 0x342
    };

    /// MUSB core register layout (Peripheral / Device view).
    struct AM335x_MUSB_DEV_Type
    {
        volatile       MUSB_FADDR_reg_t           FADDR;         // 0x000
        volatile       MUSB_POWER_reg_t           POWER;         // 0x001
        volatile const MUSB_INTRTX_reg_t          INTRTX;        // 0x002
        volatile const MUSB_INTRRX_reg_t          INTRRX;        // 0x004
        volatile       MUSB_INTRTX_reg_t          INTRTXE;       // 0x006
        volatile       MUSB_INTRRX_reg_t          INTRRXE;       // 0x008
        volatile const MUSB_INTRUSB_reg_t         INTRUSB;       // 0x00A
        volatile       MUSB_INTRUSB_reg_t         INTRUSBE;      // 0x00B
        volatile const MUSB_FRAME_reg_t           FRAME;         // 0x00C
        volatile       MUSB_INDEX_reg_t           INDEX;         // 0x00E
        volatile       MUSB_TESTMODE_reg_t        TESTMODE;      // 0x00F
        volatile       MUSB_INDEXED_DEV_Type      INDEXED;       // 0x010
        volatile       MUSB_FIFO_reg_t            FIFO[16];      // 0x020
        volatile       MUSB_DEVCTL_reg_t          DEVCTL;        // 0x060
        uint8_t reserved_061[0x1];
        volatile       MUSB_FIFOSZ_reg_t          TXFIFOSZ;      // 0x062
        volatile       MUSB_FIFOSZ_reg_t          RXFIFOSZ;      // 0x063
        volatile       MUSB_FIFOADD_reg_t         TXFIFOADD;     // 0x064
        volatile       MUSB_FIFOADD_reg_t         RXFIFOADD;     // 0x066
        uint8_t reserved_068[0x10];
        volatile const MUSB_EPINFO_reg_t          EPINFO;        // 0x078
        volatile const MUSB_RAMINFO_reg_t         RAMINFO;       // 0x079
        volatile       uint8_t                    LINKINFO;      // 0x07A
        volatile       uint8_t                    VPLEN;         // 0x07B
        volatile       uint8_t                    HSEOF1;        // 0x07C
        volatile       uint8_t                    FSEOF1;        // 0x07D
        volatile       uint8_t                    LSEOF1;        // 0x07E
        uint8_t reserved_07f[0x81];
        volatile       MUSB_EP0_DEV_Type          EP0;           // 0x100
        volatile       MUSB_EP_DEV_Type           EP[15];        // 0x110
        uint8_t reserved_200[0x140];
        volatile       MUSB_DPKTBUFDIS_reg_t      RXDPKTBUFDIS;  // 0x340
        volatile       MUSB_DPKTBUFDIS_reg_t      TXDPKTBUFDIS;  // 0x342
    };

    // =========================================================================
    // Compile-time layout verification
    // =========================================================================

    static_assert(sizeof(USB_REV_reg_t) == 4);
    static_assert(sizeof(USBSS_SYSCONFIG_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_CTRL_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_STAT_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_IRQMSTAT_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_IRQ0_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_IRQ1_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_EP_MODE_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_GENRNDISEP_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_AUTOREQ_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_SRPFIXTIME_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_TDOWN_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_UTMI_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_UTMILB_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_MODE_reg_t) == 4);

    static_assert(sizeof(USB2PHY_TERM_CTRL_reg_t) == 4);
    static_assert(sizeof(USB2PHY_RX_CALIB_reg_t) == 4);
    static_assert(sizeof(USB2PHY_DLLHS_2_reg_t) == 4);
    static_assert(sizeof(USB2PHY_RX_TEST_2_reg_t) == 4);
    static_assert(sizeof(USB2PHY_CHRG_DET_reg_t) == 4);
    static_assert(sizeof(USB2PHY_PWR_CNTL_reg_t) == 4);
    static_assert(sizeof(USB2PHY_UTMI_CNTL_1_reg_t) == 4);
    static_assert(sizeof(USB2PHY_UTMI_CNTL_2_reg_t) == 4);
    static_assert(sizeof(USB2PHY_BIST_reg_t) == 4);
    static_assert(sizeof(USB2PHY_BIST_CRC_reg_t) == 4);
    static_assert(sizeof(USB2PHY_CDR_BIST2_reg_t) == 4);
    static_assert(sizeof(USB2PHY_GPIO_reg_t) == 4);
    static_assert(sizeof(USB2PHY_DLLHS_reg_t) == 4);
    static_assert(sizeof(USB2PHY_CM_CONFIG_reg_t) == 4);
    static_assert(sizeof(USB2PHY_AD_IF_REG1_reg_t) == 4);
    static_assert(sizeof(USB2PHY_AD_IF_REG2_reg_t) == 4);
    static_assert(sizeof(USB2PHY_AD_IF_REG3_reg_t) == 4);
    static_assert(sizeof(USB2PHY_ANA_CONFIG2_reg_t) == 4);

    static_assert(sizeof(MUSB_FADDR_reg_t) == 1);
    static_assert(sizeof(MUSB_POWER_reg_t) == 1);
    static_assert(sizeof(MUSB_INTRTX_reg_t) == 2);
    static_assert(sizeof(MUSB_INTRRX_reg_t) == 2);
    static_assert(sizeof(MUSB_INTRUSB_reg_t) == 1);
    static_assert(sizeof(MUSB_FRAME_reg_t) == 2);
    static_assert(sizeof(MUSB_INDEX_reg_t) == 1);
    static_assert(sizeof(MUSB_TESTMODE_reg_t) == 1);
    static_assert(sizeof(MUSB_DEVCTL_reg_t) == 1);
    static_assert(sizeof(MUSB_FIFO_reg_t) == 4);
    static_assert(sizeof(MUSB_FIFOSZ_reg_t) == 1);
    static_assert(sizeof(MUSB_FIFOADD_reg_t) == 2);
    static_assert(sizeof(MUSB_EPINFO_reg_t) == 1);
    static_assert(sizeof(MUSB_RAMINFO_reg_t) == 1);
    static_assert(sizeof(MUSB_FUNCADDR_reg_t) == 1);
    static_assert(sizeof(MUSB_HUBADDR_reg_t) == 1);
    static_assert(sizeof(MUSB_HUBPORT_reg_t) == 1);
    static_assert(sizeof(MUSB_CSR0_HOST_reg_t) == 2);
    static_assert(sizeof(MUSB_CSR0_DEV_reg_t) == 2);
    static_assert(sizeof(MUSB_COUNT0_reg_t) == 1);
    static_assert(sizeof(MUSB_TYPE0_reg_t) == 1);
    static_assert(sizeof(MUSB_NAKLIMIT0_reg_t) == 1);
    static_assert(sizeof(MUSB_CONFIGDATA_reg_t) == 1);
    static_assert(sizeof(MUSB_MAXP_reg_t) == 2);
    static_assert(sizeof(MUSB_TXCSR_HOST_reg_t) == 2);
    static_assert(sizeof(MUSB_TXCSR_DEV_reg_t) == 2);
    static_assert(sizeof(MUSB_RXCSR_HOST_reg_t) == 2);
    static_assert(sizeof(MUSB_RXCSR_DEV_reg_t) == 2);
    static_assert(sizeof(MUSB_RXCOUNT_reg_t) == 2);
    static_assert(sizeof(MUSB_TYPE_reg_t) == 1);
    static_assert(sizeof(MUSB_INTERVAL_reg_t) == 1);
    static_assert(sizeof(MUSB_RQPKTCOUNT_reg_t) == 4);
    static_assert(sizeof(MUSB_DPKTBUFDIS_reg_t) == 2);
    static_assert(sizeof(MUSB_INDEXED_HOST_Type) == 16);
    static_assert(sizeof(MUSB_INDEXED_DEV_Type) == 16);

    static_assert(offsetof(AM335x_USBSS_Type, REVREG) == 0x000);
    static_assert(offsetof(AM335x_USBSS_Type, SYSCONFIG) == 0x010);
    static_assert(sizeof(AM335x_USBSS_Type) == 0x14);

    static_assert(offsetof(AM335x_USB_WRAP_Type, REV) == 0x000);
    static_assert(offsetof(AM335x_USB_WRAP_Type, CTRL) == 0x014);
    static_assert(offsetof(AM335x_USB_WRAP_Type, STAT) == 0x018);
    static_assert(offsetof(AM335x_USB_WRAP_Type, IRQMSTAT) == 0x020);
    static_assert(offsetof(AM335x_USB_WRAP_Type, IRQSTATRAW0) == 0x028);
    static_assert(offsetof(AM335x_USB_WRAP_Type, IRQSTATRAW1) == 0x02C);
    static_assert(offsetof(AM335x_USB_WRAP_Type, IRQSTAT0) == 0x030);
    static_assert(offsetof(AM335x_USB_WRAP_Type, IRQSTAT1) == 0x034);
    static_assert(offsetof(AM335x_USB_WRAP_Type, IRQENABLESET0) == 0x038);
    static_assert(offsetof(AM335x_USB_WRAP_Type, IRQENABLESET1) == 0x03C);
    static_assert(offsetof(AM335x_USB_WRAP_Type, IRQENABLECLR0) == 0x040);
    static_assert(offsetof(AM335x_USB_WRAP_Type, IRQENABLECLR1) == 0x044);
    static_assert(offsetof(AM335x_USB_WRAP_Type, TXMODE) == 0x070);
    static_assert(offsetof(AM335x_USB_WRAP_Type, RXMODE) == 0x074);
    static_assert(offsetof(AM335x_USB_WRAP_Type, GENRNDISEP) == 0x080);
    static_assert(offsetof(AM335x_USB_WRAP_Type, AUTOREQ) == 0x0D0);
    static_assert(offsetof(AM335x_USB_WRAP_Type, SRPFIXTIME) == 0x0D4);
    static_assert(offsetof(AM335x_USB_WRAP_Type, TDOWN) == 0x0D8);
    static_assert(offsetof(AM335x_USB_WRAP_Type, UTMI) == 0x0E0);
    static_assert(offsetof(AM335x_USB_WRAP_Type, UTMILB) == 0x0E4);
    static_assert(offsetof(AM335x_USB_WRAP_Type, MODE) == 0x0E8);
    static_assert(sizeof(AM335x_USB_WRAP_Type) == 0xEC);

    static_assert(offsetof(AM335x_USB2PHY_Type, TERMINATION_CONTROL) == 0x00);
    static_assert(offsetof(AM335x_USB2PHY_Type, RX_CALIB) == 0x04);
    static_assert(offsetof(AM335x_USB2PHY_Type, DLLHS_2) == 0x08);
    static_assert(offsetof(AM335x_USB2PHY_Type, RX_TEST_2) == 0x0C);
    static_assert(offsetof(AM335x_USB2PHY_Type, CHRG_DET) == 0x14);
    static_assert(offsetof(AM335x_USB2PHY_Type, PWR_CNTL) == 0x18);
    static_assert(offsetof(AM335x_USB2PHY_Type, UTMI_INTERFACE_CNTL_1) == 0x1C);
    static_assert(offsetof(AM335x_USB2PHY_Type, UTMI_INTERFACE_CNTL_2) == 0x20);
    static_assert(offsetof(AM335x_USB2PHY_Type, BIST) == 0x24);
    static_assert(offsetof(AM335x_USB2PHY_Type, BIST_CRC) == 0x28);
    static_assert(offsetof(AM335x_USB2PHY_Type, CDR_BIST2) == 0x2C);
    static_assert(offsetof(AM335x_USB2PHY_Type, GPIO) == 0x30);
    static_assert(offsetof(AM335x_USB2PHY_Type, DLLHS) == 0x34);
    static_assert(offsetof(AM335x_USB2PHY_Type, USB2PHYCM_CONFIG) == 0x3C);
    static_assert(offsetof(AM335x_USB2PHY_Type, AD_INTERFACE_REG1) == 0x44);
    static_assert(offsetof(AM335x_USB2PHY_Type, AD_INTERFACE_REG2) == 0x48);
    static_assert(offsetof(AM335x_USB2PHY_Type, AD_INTERFACE_REG3) == 0x4C);
    static_assert(offsetof(AM335x_USB2PHY_Type, ANA_CONFIG2) == 0x54);
    static_assert(sizeof(AM335x_USB2PHY_Type) == 0x58);

    static_assert(offsetof(MUSB_EP0_HOST_Type, CSR0) == 0x002);
    static_assert(offsetof(MUSB_EP0_HOST_Type, COUNT0) == 0x008);
    static_assert(offsetof(MUSB_EP0_HOST_Type, TYPE0) == 0x00A);
    static_assert(offsetof(MUSB_EP0_HOST_Type, NAKLIMIT0) == 0x00B);
    static_assert(offsetof(MUSB_EP0_HOST_Type, CONFIGDATA) == 0x00F);
    static_assert(sizeof(MUSB_EP0_HOST_Type) == 0x10);

    static_assert(offsetof(MUSB_EP0_DEV_Type, CSR0) == 0x002);
    static_assert(offsetof(MUSB_EP0_DEV_Type, COUNT0) == 0x008);
    static_assert(offsetof(MUSB_EP0_DEV_Type, CONFIGDATA) == 0x00F);
    static_assert(sizeof(MUSB_EP0_DEV_Type) == 0x10);

    static_assert(offsetof(MUSB_EP_HOST_Type, TXMAXP) == 0x000);
    static_assert(offsetof(MUSB_EP_HOST_Type, TXCSR) == 0x002);
    static_assert(offsetof(MUSB_EP_HOST_Type, RXMAXP) == 0x004);
    static_assert(offsetof(MUSB_EP_HOST_Type, RXCSR) == 0x006);
    static_assert(offsetof(MUSB_EP_HOST_Type, RXCOUNT) == 0x008);
    static_assert(offsetof(MUSB_EP_HOST_Type, TXTYPE) == 0x00A);
    static_assert(offsetof(MUSB_EP_HOST_Type, TXINTERVAL) == 0x00B);
    static_assert(offsetof(MUSB_EP_HOST_Type, RXTYPE) == 0x00C);
    static_assert(offsetof(MUSB_EP_HOST_Type, RXINTERVAL) == 0x00D);
    static_assert(sizeof(MUSB_EP_HOST_Type) == 0x10);

    static_assert(offsetof(MUSB_EP_DEV_Type, TXMAXP) == 0x000);
    static_assert(offsetof(MUSB_EP_DEV_Type, TXCSR) == 0x002);
    static_assert(offsetof(MUSB_EP_DEV_Type, RXMAXP) == 0x004);
    static_assert(offsetof(MUSB_EP_DEV_Type, RXCSR) == 0x006);
    static_assert(offsetof(MUSB_EP_DEV_Type, RXCOUNT) == 0x008);
    static_assert(sizeof(MUSB_EP_DEV_Type) == 0x10);

    static_assert(offsetof(MUSB_TARGET_EP0_HOST_Type, TXFUNCADDR) == 0x000);
    static_assert(offsetof(MUSB_TARGET_EP0_HOST_Type, TXHUBADDR) == 0x002);
    static_assert(offsetof(MUSB_TARGET_EP0_HOST_Type, TXHUBPORT) == 0x003);
    static_assert(sizeof(MUSB_TARGET_EP0_HOST_Type) == 0x8);

    static_assert(offsetof(MUSB_TARGET_HOST_Type, TXFUNCADDR) == 0x000);
    static_assert(offsetof(MUSB_TARGET_HOST_Type, TXHUBADDR) == 0x002);
    static_assert(offsetof(MUSB_TARGET_HOST_Type, TXHUBPORT) == 0x003);
    static_assert(offsetof(MUSB_TARGET_HOST_Type, RXFUNCADDR) == 0x004);
    static_assert(offsetof(MUSB_TARGET_HOST_Type, RXHUBADDR) == 0x006);
    static_assert(offsetof(MUSB_TARGET_HOST_Type, RXHUBPORT) == 0x007);
    static_assert(sizeof(MUSB_TARGET_HOST_Type) == 0x8);

    static_assert(offsetof(AM335x_MUSB_HOST_Type, FADDR) == 0x000);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, POWER) == 0x001);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRTX) == 0x002);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRRX) == 0x004);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRTXE) == 0x006);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRRXE) == 0x008);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRUSB) == 0x00A);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRUSBE) == 0x00B);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, FRAME) == 0x00C);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INDEX) == 0x00E);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, TESTMODE) == 0x00F);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INDEXED) == 0x010);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, FIFO) == 0x020);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, DEVCTL) == 0x060);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, TXFIFOSZ) == 0x062);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, RXFIFOSZ) == 0x063);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, TXFIFOADD) == 0x064);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, RXFIFOADD) == 0x066);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, EPINFO) == 0x078);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, RAMINFO) == 0x079);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, TARGET0) == 0x080);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, TARGET) == 0x088);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, EP0) == 0x100);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, EP) == 0x110);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, RQPKTCOUNT) == 0x304);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, RXDPKTBUFDIS) == 0x340);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, TXDPKTBUFDIS) == 0x342);
    static_assert(sizeof(AM335x_MUSB_HOST_Type) == 0x344);

    static_assert(offsetof(AM335x_MUSB_DEV_Type, FADDR) == 0x000);
    static_assert(offsetof(AM335x_MUSB_DEV_Type, POWER) == 0x001);
    static_assert(offsetof(AM335x_MUSB_DEV_Type, INDEXED) == 0x010);
    static_assert(offsetof(AM335x_MUSB_DEV_Type, FIFO) == 0x020);
    static_assert(offsetof(AM335x_MUSB_DEV_Type, DEVCTL) == 0x060);
    static_assert(offsetof(AM335x_MUSB_DEV_Type, EPINFO) == 0x078);
    static_assert(offsetof(AM335x_MUSB_DEV_Type, EP0) == 0x100);
    static_assert(offsetof(AM335x_MUSB_DEV_Type, EP) == 0x110);
    static_assert(offsetof(AM335x_MUSB_DEV_Type, RXDPKTBUFDIS) == 0x340);
    static_assert(offsetof(AM335x_MUSB_DEV_Type, TXDPKTBUFDIS) == 0x342);
    static_assert(sizeof(AM335x_MUSB_DEV_Type) == 0x344);

    inline auto* const AM335x_USBSS     = reinterpret_cast<AM335x_USBSS_Type*>(AM335x_USBSS_BASE);
    inline auto* const AM335x_USB0_CTRL = reinterpret_cast<AM335x_USB_WRAP_Type*>(AM335x_USB0_CTRL_BASE);
    inline auto* const AM335x_USB0_PHY  = reinterpret_cast<AM335x_USB2PHY_Type*>(AM335x_USB0_PHY_BASE);
    inline auto* const AM335x_USB0_CORE = reinterpret_cast<AM335x_MUSB_HOST_Type*>(AM335x_USB0_CORE_BASE);
    inline auto* const AM335x_USB0_DEV  = reinterpret_cast<AM335x_MUSB_DEV_Type*>(AM335x_USB0_CORE_BASE);
    inline auto* const AM335x_USB1_CTRL = reinterpret_cast<AM335x_USB_WRAP_Type*>(AM335x_USB1_CTRL_BASE);
    inline auto* const AM335x_USB1_PHY  = reinterpret_cast<AM335x_USB2PHY_Type*>(AM335x_USB1_PHY_BASE);
    inline auto* const AM335x_USB1_CORE = reinterpret_cast<AM335x_MUSB_HOST_Type*>(AM335x_USB1_CORE_BASE);
    inline auto* const AM335x_USB1_DEV  = reinterpret_cast<AM335x_MUSB_DEV_Type*>(AM335x_USB1_CORE_BASE);
} // namespace REGS::USB

#endif // AM335X_REGS_USB_HPP
