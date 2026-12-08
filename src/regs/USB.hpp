#ifndef AM335X_REGS_USB_HPP
#define AM335X_REGS_USB_HPP

#include <cstddef>
#include <cstdint>

namespace REGS::USB
{
    // AM335x TRM (SPRUH73Q), Table 2-1 and sections 16.2.3–16.2.8, 16.4.1, 16.4.3.
    // Core fields: Mentor MUSBMHDRC Product Specification and Programmer's Guide,
    // document 40161.003-FC, sections 3.2–3.5 and 3.10. The CSR views below are for Host mode.
    // The PHY power controls are Control Module usb_ctrl0/1, and clocks use CM_PER.USB0_CLKCTRL.
    // On BBB USB1_DRVVBUS controls the board's 5 V switch. IRQ 19 is the USB1 wrapper IRQ.
    // PIO uses the core FIFOs. The USBSS DMA interrupts, CPPI scheduler and queues are separate.

    inline constexpr uintptr_t AM335x_USBSS_BASE = 0x47400000u;
    inline constexpr uintptr_t AM335x_USB0_CTRL_BASE = 0x47401000u;
    inline constexpr uintptr_t AM335x_USB1_CTRL_BASE = 0x47401800u;
    inline constexpr uintptr_t AM335x_USB1_CORE_BASE = 0x47401C00u;

    // Core controls use byte/halfword accesses. Wrapper registers use 32-bit accesses.
    // For side-effecting status or command fields, prepare the value and access .reg once.
    // Padding also covers registers outside the modeled PIO views.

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
            uint32_t SCHEME                 :  2; ///< [31:30] (R) Revision-register scheme. 0 selects the legacy format and 1 the current format.
        } b;
        uint32_t reg;
    };

    /// USBSS reset, interconnect idle policy and port clocks. Reset 0x28 (TI TRM Table 16-31).
    union USBSS_SYSCONFIG_reg_t
    {
        struct
        {
            uint32_t SOFT_RESET             :  1; ///< [0] (RW) Write 1 to start a reset of USBSS and both USB ports. Writing 0 has no effect. Reads return 1
                                                  ///  during reset and 0 after completion.
            uint32_t FREEEMU                :  1; ///< [1] (RW) 0 allows a debug/emulation suspend to suspend the subsystem. 1 makes the subsystem ignore that
                                                  ///  input.
            uint32_t IDLEMODE               :  2; ///< [3:2] (RW) Local target idle policy. 0 force idle, 1 no idle, 2 smart idle, 3 smart idle with wakeup.
            uint32_t STANDBY_MODE           :  2; ///< [5:4] (RW) Local initiator standby policy. 0 force standby, 1 no standby, 2 smart standby, 3 reserved.
            uint32_t                        :  2; // [7:6] Reserved.
            uint32_t PHY1_UTMI_EN_N         :  1; ///< [8] (RW) USB1 PHY UTMI clock gate. 0 enables the clock and 1 disables it.
            uint32_t USB1_OCP_EN_N          :  1; ///< [9] (RW) USB1 OCP interface clock gate. 0 enables the clock and 1 disables it.
            uint32_t PHY0_UTMI_EN_N         :  1; ///< [10] (RW) USB0 PHY UTMI clock gate. 0 enables the clock and 1 disables it.
            uint32_t USB0_OCP_EN_N          :  1; ///< [11] (RW) USB0 OCP interface clock gate. 0 enables the clock and 1 disables it.
            uint32_t                        : 20; // [31:12] Reserved.
        } b;
        uint32_t reg;
    };

    /// USB port wrapper reset and interrupt routing. Reset 0 (TI TRM Tables 16-74 and 16-110).
    union USB_WRAP_CTRL_reg_t
    {
        struct
        {
            uint32_t SOFT_RESET             :  1; ///< [0] (RW) With SOFT_RESET_ISOLATION also set, write 1 to start the port reset. Writing 0 has no effect. A
                                                  ///  read gives 1 during reset and 0 after reset. Outputs are isolated, registers reset, then reset and
                                                  ///  isolation are released and both control bits clear.
            uint32_t CLKFACK                :  1; ///< [1] (RW) Enables the fast acknowledgement of a USB clock-stop request.
            uint32_t                        :  1; // [2] Reserved.
            uint32_t UINT                   :  1; ///< [3] (RW) 0 selects current routing: the wrapper reads the core and presents USB_0 through USB_7. 1
                                                  ///  selects legacy routing: enabled generic core events are reported through USB_9 and software reads the
                                                  ///  core to find the cause.
            uint32_t RNDIS                  :  1; ///< [4] (RW) Global RNDIS mode enable for all endpoints.
            uint32_t SOFT_RESET_ISOLATION   :  1; ///< [5] (RW) Drives port outputs to fixed values during reset. Assert together with SOFT_RESET in one write.
                                                  ///  Isolation alone can block further port accesses until USBSS is reset.
            uint32_t                        : 24; // [29:6] Reserved.
            uint32_t DIS_SRP                :  1; ///< [30] (RW) 1 bypasses the OTG SRP AVALID fix. 0 allows up to SRPFIXTIME cycles to compare VBUS with its
                                                  ///  thresholds.
            uint32_t DIS_DEB                :  1; ///< [31] (RW) 1 disables the VBUS debouncer circuit fix. 0 leaves it enabled.
        } b;
        uint32_t reg;
    };

    /// Port wrapper status. Reset 0 (TI TRM Tables 16-75 and 16-111).
    union USB_WRAP_STAT_reg_t
    {
        struct
        {
            uint32_t DRVVBUS                :  1; ///< [0] (R) Current level of the DRVVBUS output. This reports the drive signal rather than the sensed VBUS
                                                  ///  voltage.
            uint32_t                        : 31; // [31:1] Reserved.
        } b;
        uint32_t reg;
    };

    /// Merged port wrapper interrupt status. Reset 0 (TI TRM Tables 16-76 and 16-112).
    union USB_WRAP_IRQMSTAT_reg_t
    {
        struct
        {
            uint32_t BANK0                  :  1; ///< [0] (R) 1 when at least one IRQSTAT0 event is pending, otherwise 0.
            uint32_t BANK1                  :  1; ///< [1] (R) 1 when at least one IRQSTAT1 event is pending, otherwise 0.
            uint32_t                        : 30; // [31:2] Reserved.
        } b;
        uint32_t reg;
    };

    /// Endpoint interrupt bank. RAW0 reads unmasked state. STAT0 reads enabled pending events and acknowledges
    /// them by writing 1. ENABLESET0/ENABLECLR0 use 1 to enable/disable the corresponding source. Reset 0 (TI
    /// TRM section 16.4.3).
    union USB_WRAP_IRQ0_reg_t
    {
        struct
        {
            uint32_t TX_EP_0                :  1; ///< [0] Endpoint 0 control-transfer interrupt (both directions).
            uint32_t TX_EP_1                :  1; ///< [1] Local endpoint 1 transmit interrupt (Host OUT).
            uint32_t TX_EP_2                :  1; ///< [2] Local endpoint 2 transmit interrupt (Host OUT).
            uint32_t TX_EP_3                :  1; ///< [3] Local endpoint 3 transmit interrupt (Host OUT).
            uint32_t TX_EP_4                :  1; ///< [4] Local endpoint 4 transmit interrupt (Host OUT).
            uint32_t TX_EP_5                :  1; ///< [5] Local endpoint 5 transmit interrupt (Host OUT).
            uint32_t TX_EP_6                :  1; ///< [6] Local endpoint 6 transmit interrupt (Host OUT).
            uint32_t TX_EP_7                :  1; ///< [7] Local endpoint 7 transmit interrupt (Host OUT).
            uint32_t TX_EP_8                :  1; ///< [8] Local endpoint 8 transmit interrupt (Host OUT).
            uint32_t TX_EP_9                :  1; ///< [9] Local endpoint 9 transmit interrupt (Host OUT).
            uint32_t TX_EP_10               :  1; ///< [10] Local endpoint 10 transmit interrupt (Host OUT).
            uint32_t TX_EP_11               :  1; ///< [11] Local endpoint 11 transmit interrupt (Host OUT).
            uint32_t TX_EP_12               :  1; ///< [12] Local endpoint 12 transmit interrupt (Host OUT).
            uint32_t TX_EP_13               :  1; ///< [13] Local endpoint 13 transmit interrupt (Host OUT).
            uint32_t TX_EP_14               :  1; ///< [14] Local endpoint 14 transmit interrupt (Host OUT).
            uint32_t TX_EP_15               :  1; ///< [15] Local endpoint 15 transmit interrupt (Host OUT).
            uint32_t                        :  1; // [16] Reserved.
            uint32_t RX_EP_1                :  1; ///< [17] Local endpoint 1 receive interrupt (Host IN).
            uint32_t RX_EP_2                :  1; ///< [18] Local endpoint 2 receive interrupt (Host IN).
            uint32_t RX_EP_3                :  1; ///< [19] Local endpoint 3 receive interrupt (Host IN).
            uint32_t RX_EP_4                :  1; ///< [20] Local endpoint 4 receive interrupt (Host IN).
            uint32_t RX_EP_5                :  1; ///< [21] Local endpoint 5 receive interrupt (Host IN).
            uint32_t RX_EP_6                :  1; ///< [22] Local endpoint 6 receive interrupt (Host IN).
            uint32_t RX_EP_7                :  1; ///< [23] Local endpoint 7 receive interrupt (Host IN).
            uint32_t RX_EP_8                :  1; ///< [24] Local endpoint 8 receive interrupt (Host IN).
            uint32_t RX_EP_9                :  1; ///< [25] Local endpoint 9 receive interrupt (Host IN).
            uint32_t RX_EP_10               :  1; ///< [26] Local endpoint 10 receive interrupt (Host IN).
            uint32_t RX_EP_11               :  1; ///< [27] Local endpoint 11 receive interrupt (Host IN).
            uint32_t RX_EP_12               :  1; ///< [28] Local endpoint 12 receive interrupt (Host IN).
            uint32_t RX_EP_13               :  1; ///< [29] Local endpoint 13 receive interrupt (Host IN).
            uint32_t RX_EP_14               :  1; ///< [30] Local endpoint 14 receive interrupt (Host IN).
            uint32_t RX_EP_15               :  1; ///< [31] Local endpoint 15 receive interrupt (Host IN).
        } b;
        uint32_t reg;
    };

    /// USB bus, DRVVBUS and DMA FIFO events. RAW1 reads unmasked state. STAT1 is write-one-to-clear.
    /// ENABLESET1/ENABLECLR1 use 1 to enable/disable a source. Reset 0 (TI TRM section 16.4.3).
    union USB_WRAP_IRQ1_reg_t
    {
        struct
        {
            uint32_t USB_0                  :  1; ///< [0] SUSPEND. Suspend signaling was detected.
            uint32_t USB_1                  :  1; ///< [1] RESUME. Resume signaling was detected.
            uint32_t USB_2                  :  1; ///< [2] RESET_BABBLE. Bus reset in Peripheral mode or babble in Host mode.
            uint32_t USB_3                  :  1; ///< [3] SOF. Start of frame.
            uint32_t USB_4                  :  1; ///< [4] CONNECT. Device connection detected in Host mode.
            uint32_t USB_5                  :  1; ///< [5] DISCONNECT. Device disconnection detected in Host mode.
            uint32_t USB_6                  :  1; ///< [6] SESSION_REQ. OTG session request (SRP) detected.
            uint32_t USB_7                  :  1; ///< [7] VBUS_ERROR. In an active Host session VBUS fell below the valid threshold.
            uint32_t USB_8                  :  1; ///< [8] DRVVBUS output changed. Read STAT.DRVVBUS for the current level.
            uint32_t USB_9                  :  1; ///< [9] Generic Mentor interrupt in legacy routing (CTRL.UINT = 1).
            uint32_t                        :  7; // [16:10] Reserved.
            uint32_t TX_FIFO_1              :  1; ///< [17] TX FIFO interrupt for local endpoint 1, separate from TX_EP_1 in bank 0.
            uint32_t TX_FIFO_2              :  1; ///< [18] TX FIFO interrupt for local endpoint 2, separate from TX_EP_2 in bank 0.
            uint32_t TX_FIFO_3              :  1; ///< [19] TX FIFO interrupt for local endpoint 3, separate from TX_EP_3 in bank 0.
            uint32_t TX_FIFO_4              :  1; ///< [20] TX FIFO interrupt for local endpoint 4, separate from TX_EP_4 in bank 0.
            uint32_t TX_FIFO_5              :  1; ///< [21] TX FIFO interrupt for local endpoint 5, separate from TX_EP_5 in bank 0.
            uint32_t TX_FIFO_6              :  1; ///< [22] TX FIFO interrupt for local endpoint 6, separate from TX_EP_6 in bank 0.
            uint32_t TX_FIFO_7              :  1; ///< [23] TX FIFO interrupt for local endpoint 7, separate from TX_EP_7 in bank 0.
            uint32_t TX_FIFO_8              :  1; ///< [24] TX FIFO interrupt for local endpoint 8, separate from TX_EP_8 in bank 0.
            uint32_t TX_FIFO_9              :  1; ///< [25] TX FIFO interrupt for local endpoint 9, separate from TX_EP_9 in bank 0.
            uint32_t TX_FIFO_10             :  1; ///< [26] TX FIFO interrupt for local endpoint 10, separate from TX_EP_10 in bank 0.
            uint32_t TX_FIFO_11             :  1; ///< [27] TX FIFO interrupt for local endpoint 11, separate from TX_EP_11 in bank 0.
            uint32_t TX_FIFO_12             :  1; ///< [28] TX FIFO interrupt for local endpoint 12, separate from TX_EP_12 in bank 0.
            uint32_t TX_FIFO_13             :  1; ///< [29] TX FIFO interrupt for local endpoint 13, separate from TX_EP_13 in bank 0.
            uint32_t TX_FIFO_14             :  1; ///< [30] TX FIFO interrupt for local endpoint 14, separate from TX_EP_14 in bank 0.
            uint32_t TX_FIFO_15             :  1; ///< [31] TX FIFO interrupt for local endpoint 15, separate from TX_EP_15 in bank 0.
        } b;
        uint32_t reg;
    };

    /// Timing for the active-high AVALID fix path. Reset 0x0280DE80 (TI TRM Tables 16-103 and 16-139).
    union USB_WRAP_SRPFIXTIME_reg_t
    {
        struct
        {
            uint32_t SRPFIXTIME             : 32; ///< [31:0] (RW) Maximum window for the SRP fix, measured in cycles of the 60 MHz clock. The reset value is
                                                  ///  700 ms.
        } b;
        uint32_t reg;
    };

    /// Port UTMI signal controls and overrides. Reset 0x00200002 (TI TRM Tables 16-105 and 16-141).
    union USB_WRAP_UTMI_reg_t
    {
        struct
        {
            uint32_t FSSE0EXT               :  1; ///< [0] (RW) External full-speed single-ended-zero input to the PHY.
            uint32_t FSDATAEXT              :  1; ///< [1] (RW) External full-speed data input to the PHY.
            uint32_t WORDINTERFACE          :  1; ///< [2] (RW) UTMI word-interface select signal to the PHY.
            uint32_t                        :  5; // [7:3] Reserved.
            uint32_t DATAINH                :  8; ///< [15:8] (RW) Upper byte of transmit data forwarded to the PHY for the UTMI word interface.
            uint32_t TXVALIDH               :  1; ///< [16] (RW) Qualifies the high transmit byte on the UTMI word interface.
            uint32_t FSXCVROWNER            :  1; ///< [17] (RW) Full-speed transceiver ownership input to the PHY.
            uint32_t TXENABLEN              :  1; ///< [18] (RW) Active-low transmit-enable input to the PHY.
            uint32_t VBUSVLDEXT             :  1; ///< [19] (RW) Value of the external VBUS-valid input to the PHY.
            uint32_t VBUSVLDEXTSEL          :  1; ///< [20] (RW) Selects the external VBUS-valid input in VBUSVLDEXT.
            uint32_t OTGDISABLE             :  1; ///< [21] (RW) OTG-disable input to the PHY.
            uint32_t TXBITSTUFFENH          :  1; ///< [22] (RW) Transmit bit-stuff enable input for the high byte on the word interface.
            uint32_t TXBITSTUFFEN           :  1; ///< [23] (RW) Transmit bit-stuff enable input to the PHY.
            uint32_t                        :  8; // [31:24] Reserved.
        } b;
        uint32_t reg;
    };

    /// Host/Peripheral role override and test selection. Reset 0x100 (TI TRM Tables 16-107 and 16-143). Program
    /// the role before starting a session.
    union USB_WRAP_MODE_reg_t
    {
        struct
        {
            uint32_t LOOPBACK               :  1; ///< [0] (RW) 0 for normal operation, 1 for loopback test.
            uint32_t PHY_TEST               :  1; ///< [1] (RW) 0 for normal operation, 1 for PHY test.
            uint32_t                        :  5; // [6:2] Reserved.
            uint32_t IDDIG_MUX              :  1; ///< [7] (RW) 0 takes the ID signal from the port PHY, 1 takes it from IDDIG in this register.
            uint32_t IDDIG                  :  1; ///< [8] (RW) Override supplied to the core when IDDIG_MUX is 1. 0 selects the A role and 1 the B role.
            uint32_t                        : 23; // [31:9] Reserved.
        } b;
        uint32_t reg;
    };

    /// Bus reset, suspend, resume and speed control. Core offset 0x01 (Mentor 3.2.2).
    union MUSB_POWER_reg_t
    {
        struct
        {
            uint8_t  ENSUSPEND              :  1; ///< [0] (RW) Enables the core SUSPENDM output to the PHY. StarterWare names this bit PWRDNPHY.
            uint8_t  SUSPENDM               :  1; ///< [1] (RW in Host) Write 1 to enter suspend. Peripheral hardware sets it on suspend entry. The flag clears
                                                  ///  on an interrupt status read or when RESUME is set.
            uint8_t  RESUME                 :  1; ///< [2] (RW) Drives resume signaling for a suspended bus. Host software clears it after 20 ms. A resuming
                                                  ///  peripheral clears it after 10 ms, within 15 ms.
            uint8_t  RESET                  :  1; ///< [3] (RW in Host) Assert or release bus reset. In Peripheral mode this bit only reports the detected reset
                                                  ///  state.
            uint8_t  HSMODE                 :  1; ///< [4] (R) High speed was negotiated at bus reset. In Host mode it becomes valid after RESET is released and
                                                  ///  remains valid for the session.
            uint8_t  HSENABLE               :  1; ///< [5] (RW) Allows high-speed negotiation during reset. Clear to limit the connection to full/low speed as
                                                  ///  applicable.
            uint8_t  SOFTCONN               :  1; ///< [6] (RW, Peripheral) Controls the internal D+ pull-up. 1 signals attach, 0 simulates disconnect.
            uint8_t  ISOUPDATE              :  1; ///< [7] (RW, Peripheral) Defers isochronous IN updates to the next SOF, preventing a packet from being sent
                                                  ///  in the wrong frame.
        } b;
        uint8_t reg;
    };

    /// Core TX interrupt bitmap (Mentor 3.2.3/3.2.5). INTRTX is read-to-clear. INTRTXE uses 1 to enable a
    /// source. With current TI wrapper routing, read and acknowledge the wrapper instead.
    union MUSB_INTRTX_reg_t
    {
        struct
        {
            uint16_t EP0                    :  1; ///< [0] Control endpoint 0 interrupt, including both IN and OUT stages.
            uint16_t TX_EP                  : 15; ///< [15:1] One flag for each transmit endpoint 1–15. Bit n of the register corresponds to local endpoint n.
        } b;
        uint16_t reg;
    };

    /// Core RX interrupt bitmap (Mentor 3.2.4/3.2.6). INTRRX is read-to-clear. INTRRXE uses 1 to enable a
    /// source. With current TI wrapper routing, read and acknowledge the wrapper instead.
    union MUSB_INTRRX_reg_t
    {
        struct
        {
            uint16_t                        :  1; // [0] Reserved.
            uint16_t RX_EP                  : 15; ///< [15:1] One flag for each receive endpoint 1–15. Bit n of the register corresponds to local endpoint n.
                                                  ///  Endpoint 0 is reported in INTRTX.
        } b;
        uint16_t reg;
    };

    /// Core USB common interrupt flags (Mentor 3.2.7–3.2.8). INTRUSB is read-to-clear. INTRUSBE uses 1 to enable
    /// a source. The TI wrapper also exposes these events.
    union MUSB_INTRUSB_reg_t
    {
        struct
        {
            uint8_t  SUSPEND                :  1; ///< [0] Peripheral mode: suspend signaling was detected on the bus.
            uint8_t  RESUME                 :  1; ///< [1] Resume signaling was detected while the controller was suspended.
            uint8_t  RESET_BABBLE           :  1; ///< [2] Bus reset in Peripheral mode, or babble in Host mode after the first SOF.
            uint8_t  SOF                    :  1; ///< [3] Start of frame.
            uint8_t  CONNECT                :  1; ///< [4] Device connection detected in Host mode.
            uint8_t  DISCONNECT             :  1; ///< [5] Host mode: the target detached. Peripheral mode: the session ended.
            uint8_t  SESSION_REQ            :  1; ///< [6] An OTG session request was detected while acting as the A-device.
            uint8_t  VBUS_ERROR             :  1; ///< [7] While acting as the A-device in an active session, VBUS fell below the valid threshold.
        } b;
        uint8_t reg;
    };

    /// USB frame counter. Core offset 0x0C (Mentor 3.2.9).
    union MUSB_FRAME_reg_t
    {
        struct
        {
            uint16_t NUMBER                 : 11; ///< [10:0] (R) Frame number carried by SOF. In High Speed mode it advances once per eight microframes. In
                                                  ///  Host mode it is generated by the core.
            uint16_t                        :  5; // [15:11] Reserved.
        } b;
        uint16_t reg;
    };

    /// Endpoint selector for the bank at offsets 0x10–0x1F and the dynamic FIFO controls at 0x62–0x67 (Mentor
    /// 3.2.10).
    union MUSB_INDEX_reg_t
    {
        struct
        {
            uint8_t  EP                     :  4; ///< [3:0] (RW) Selects local endpoint 0–15. Changes to this field do not change the address of the flat
                                                  ///  endpoint registers at 0x100 and above.
            uint8_t                         :  4; // [7:4] Reserved.
        } b;
        uint8_t reg;
    };

    /// Session control and connected-device state. Core offset 0x60 (Mentor 3.2.12).
    union MUSB_DEVCTL_reg_t
    {
        struct
        {
            uint8_t  SESSION                :  1; ///< [0] (RW) Start or maintain an OTG session when set, end it when cleared. On fixed A-role USB1, starting a
                                                  ///  session initiates the Host VBUS drive and detection sequence.
            uint8_t  HOSTREQ                :  1; ///< [1] (RW) Requests the Host role when acting as an OTG peripheral. The core clears it when the role
                                                  ///  transition completes.
            uint8_t  HOSTMODE               :  1; ///< [2] (R) 1 means Host mode, 0 Peripheral mode. This is the current role, as distinct from the A/B
                                                  ///  selection.
            uint8_t  VBUS                   :  2; ///< [4:3] (R) VBUS comparator state. 0 below SessionEnd, 1 between SessionEnd and AValid, 2 between AValid
                                                  ///  and VBUSValid, 3 at or above VBUSValid.
            uint8_t  LSDEV                  :  1; ///< [5] (R, Host) A low-speed attachment is detected.
            uint8_t  FSDEV                  :  1; ///< [6] (R, Host) A full-speed attachment is detected before reset. Check POWER.HSMODE after reset to
                                                  ///  distinguish a negotiated high-speed attachment.
            uint8_t  BDEVICE                :  1; ///< [7] (R) 1 for an OTG B-device (ID high), 0 for an A-device (ID low), including the role override if
                                                  ///  selected.
        } b;
        uint8_t reg;
    };

    /// FIFO data port for one local endpoint (Mentor 3.4). Every access transfers that many bytes and advances
    /// the FIFO. Use reg8/reg16 for tails without consuming extra bytes.
    union MUSB_FIFO_reg_t
    {
        struct
        {
            uint32_t DATA                   : 32; ///< [31:0] (RW) Four successive payload bytes in little-endian order. Writes feed the TX side and reads drain
                                                  ///  the RX side.
        } b;
        uint32_t reg;
        uint8_t reg8;
        uint16_t reg16;
    };

    /// Dynamic TX or RX FIFO size for the endpoint selected in INDEX (Mentor 3.10.1–3.10.2). AM335x has 32 KiB
    /// of FIFO RAM per controller. Bytes 0–63 are fixed for EP0.
    union MUSB_FIFOSZ_reg_t
    {
        struct
        {
            uint8_t  SZ                     :  4; ///< [3:0] (RW) One packet buffer is 8 << SZ bytes. Encodings 0–9 select 8–4096 bytes. StarterWare
                                                  ///  lists constants through 2048 bytes. The allocation must fit in FIFO RAM.
            uint8_t  DPB                    :  1; ///< [4] (RW) 0 selects one buffer. 1 allocates two buffers of the selected size for double-packet buffering.
            uint8_t                         :  3; // [7:5] Reserved.
        } b;
        uint8_t reg;
    };

    /// Dynamic TX or RX FIFO start address for the endpoint selected in INDEX (Mentor 3.10.3–3.10.4).
    /// StarterWare's 0x01FF mask covers 4 KiB. AM335x has 32 KiB per controller (SPRUH73Q 16.2.6).
    union MUSB_FIFOADD_reg_t
    {
        struct
        {
            uint16_t ADDR                   : 13; ///< [12:0] (RW) Byte offset divided by 8 in the generic MUSB format. On AM335x bit 12 stays zero and
                                                  ///  the start field is at most 0x0FFF. EP1–15 start at byte 64 or later. The entire allocation,
                                                  ///  including both packet buffers if DPB is set, must lie below byte 0x8000.
            uint16_t                        :  3; // [15:13] Reserved.
        } b;
        uint16_t reg;
    };

    /// Target function address for the local endpoint and direction in Host mode (Mentor 3.5.1). EP0 uses
    /// TXFUNCADDR for both directions.
    union MUSB_FUNCADDR_reg_t
    {
        struct
        {
            uint8_t  ADDR                   :  7; ///< [6:0] (RW) USB device address placed in the token. Use 0 for the default address, then the address
                                                  ///  assigned by SET_ADDRESS.
            uint8_t                         :  1; // [7] Reserved.
        } b;
        uint8_t reg;
    };

    /// Target routing for split transactions in Host mode (Mentor 3.5.2).
    union MUSB_HUBADDR_reg_t
    {
        struct
        {
            uint8_t  ADDR                   :  7; ///< [6:0] (RW) Address of the high-speed hub providing the transaction translator. Use 0 for a directly
                                                  ///  connected device.
            uint8_t  MULTI_TT               :  1; ///< [7] (RW) 1 indicates the target hub uses a separate transaction translator per port, 0 a shared
                                                  ///  translator.
        } b;
        uint8_t reg;
    };

    /// Target hub port for split transactions in Host mode (Mentor 3.5.3).
    union MUSB_HUBPORT_reg_t
    {
        struct
        {
            uint8_t  PORT                   :  7; ///< [6:0] (RW) Downstream hub port number used for this endpoint. Use 0 for a directly connected device.
            uint8_t                         :  1; // [7] Reserved.
        } b;
        uint8_t reg;
    };

    /// Endpoint 0 control/status, Host interpretation (Mentor 3.3.1–3.3.2). StarterWare names the low and high
    /// byte lanes CSRL0 and CSRH0. This halfword view contains commands and write-zero-to-clear status bits.
    /// Preserve unrelated pending status when issuing commands.
    union MUSB_CSR0_HOST_reg_t
    {
        struct
        {
            uint16_t RXPKTRDY               :  1; ///< [0] (W0C) An IN packet has arrived. Read COUNT0 and drain FIFO0, then clear this flag. An enabled EP0
                                                  ///  interrupt is raised on reception.
            uint16_t TXPKTRDY               :  1; ///< [1] (RW) Set after writing a packet into FIFO0, including zero-length packets. Hardware clears it after
                                                  ///  successful transmission and can signal EP0.
            uint16_t RXSTALL                :  1; ///< [2] (W0C) The target answered with STALL. Software clears the latched result.
            uint16_t SETUPPKT               :  1; ///< [3] (RW) Set with TXPKTRDY to transmit a SETUP token instead of OUT. This starts the control transfer at
                                                  ///  data toggle DATA0.
            uint16_t ERROR                  :  1; ///< [4] (W0C) Three attempts received no response. Hardware signals an EP0 error, which software clears after
                                                  ///  handling.
            uint16_t REQPKT                 :  1; ///< [5] (RW) Request an IN transaction. Hardware clears it when RXPKTRDY is set.
            uint16_t STATUSPKT              :  1; ///< [6] (RW) Qualifies TXPKTRDY or REQPKT as a control Status-stage transaction, using DATA1.
            uint16_t NAKTIMEOUT             :  1; ///< [7] (W0C) Transaction halted after NAKs exceeded NAKLIMIT0. Clear to release that condition.
            uint16_t FLUSHFIFO              :  1; ///< [8] (W1) Discards the packet and resets the FIFO pointer and ready flags. Use only while RXPKTRDY or
                                                  ///  TXPKTRDY is set.
            uint16_t DATATOGGLE             :  1; ///< [9] (RW) Current EP0 data toggle, 0 DATA0, 1 DATA1. Writes take effect only with WR_DATATOGGLE.
            uint16_t WR_DATATOGGLE          :  1; ///< [10] (W1) Makes the DATATOGGLE value in the same write take effect, then clears itself.
            uint16_t DISPING                :  1; ///< [11] (RW) Suppresses high-speed PING tokens in control Data and Status stages for a target that does not
                                                  ///  respond to PING.
            uint16_t                        :  4; // [15:12] Reserved.
        } b;
        uint16_t reg;
    };

    /// EP0 receive count (Mentor 3.3.3).
    union MUSB_COUNT0_reg_t
    {
        struct
        {
            uint8_t  COUNT                  :  7; ///< [6:0] (R) Number of received bytes in FIFO0. Valid while CSR0.RXPKTRDY is set and can change as FIFO0 is
                                                  ///  drained.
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
            uint8_t  SPEED                  :  2; ///< [7:6] (RW) 0 defaults to the core connection speed, 1 selects High Speed, 2 Full Speed, 3 Low Speed.
        } b;
        uint8_t reg;
    };

    /// Host EP0 retry timing (Mentor 3.3.6).
    union MUSB_NAKLIMIT0_reg_t
    {
        struct
        {
            uint8_t  LIMIT                  :  5; ///< [4:0] (RW) Encodings 2–16 mean 2^(LIMIT-1) frames or high-speed microframes. 0 and 1 disable NAK timeout.
                                                  ///  NAKs beyond the limit halt EP0 and set CSR0.NAKTIMEOUT.
            uint8_t                         :  3; // [7:5] Reserved.
        } b;
        uint8_t reg;
    };

    /// Read-only core build configuration, exposed in the endpoint-0 window (Mentor 3.3.5).
    union MUSB_CONFIGDATA_reg_t
    {
        struct
        {
            uint8_t  UTMIDW                 :  1; ///< [0] (R) UTMI data path width, 0 for 8 bits and 1 for 16 bits.
            uint8_t  SOFTCONE               :  1; ///< [1] (R) POWER.SOFTCONN support is present.
            uint8_t  DYNFIFO                :  1; ///< [2] (R) Dynamic FIFO allocation is implemented.
            uint8_t  HBTXE                  :  1; ///< [3] (R) High-bandwidth isochronous TX support is present.
            uint8_t  HBRXE                  :  1; ///< [4] (R) High-bandwidth isochronous RX support is present.
            uint8_t  BIGENDIAN              :  1; ///< [5] (R) 1 for big-endian core configuration, 0 for little-endian.
            uint8_t  MPTXE                  :  1; ///< [6] (R) TX FIFO can automatically split a bulk payload into USB packets.
            uint8_t  MPRXE                  :  1; ///< [7] (R) RX FIFO can automatically combine received bulk packets.
        } b;
        uint8_t reg;
    };

    /// TXMAXP/RXMAXP for a local endpoint other than EP0 (Mentor 3.3.7 and 3.3.10). Change only while its FIFO
    /// is empty.
    union MUSB_MAXP_reg_t
    {
        struct
        {
            uint16_t MAXPAYLOAD             : 11; ///< [10:0] (RW) Maximum payload per USB transaction in bytes, subject to the transfer type, speed and
                                                  ///  allocated FIFO capacity.
            uint16_t MULT                   :  5; ///< [15:11] (RW) Adds to the packet count for the configured MAXPAYLOAD. High-bandwidth HS Interrupt/ISO uses
                                                  ///  0–2 for one to three transactions per microframe. Bits 15:13 apply only to bulk FIFO splitting/combining
                                                  ///  on implementations that support it. Clear the field for ordinary single packets.
        } b;
        uint16_t reg;
    };

    /// Local transmit endpoint status and commands in Host mode (Mentor 3.3.8–3.3.9). Contains command and
    /// write-zero-to-clear fields.
    union MUSB_TXCSR_HOST_reg_t
    {
        struct
        {
            uint16_t TXPKTRDY               :  1; ///< [0] (RW) Set after filling the TX FIFO. Hardware clears after transmission and can signal a TX interrupt.
                                                  ///  In double-buffered mode it can clear when the FIFO accepts the next packet.
            uint16_t FIFONOTEMPTY           :  1; ///< [1] (R) The TX FIFO contains at least one packet.
            uint16_t ERROR                  :  1; ///< [2] (W0C) In Bulk/Interrupt, three transmissions produced no handshake. Signals a TX interrupt, clears
                                                  ///  TXPKTRDY and empties the FIFO.
            uint16_t FLUSHFIFO              :  1; ///< [3] (W1) Discards a TX packet and clears TXPKTRDY. Use with TXPKTRDY set or set both to abort a packet
                                                  ///  being loaded. Flush twice if both buffers hold data.
            uint16_t SETUPPKT               :  1; ///< [4] (RW) Selects a SETUP token when set with TXPKTRDY, resetting the data toggle. Use CSR0.SETUPPKT for
                                                  ///  standard Host control enumeration on EP0.
            uint16_t RXSTALL                :  1; ///< [5] (W0C) A STALL handshake was received. The core stops the DMA request, flushes the FIFO and clears
                                                  ///  TXPKTRDY.
            uint16_t CLRDATATOG             :  1; ///< [6] (W1) Resets the local TX data toggle to DATA0.
            uint16_t NAKTIMEOUT             :  1; ///< [7] (W0C) The target kept returning NAKs beyond the limit configured in TXINTERVAL. Clear after handling
                                                  ///  the halted transfer.
            uint16_t DATATOGGLE             :  1; ///< [8] (RW) Current TX data toggle. To change it, write this value with WR_DATATOGGLE set.
            uint16_t WR_DATATOGGLE          :  1; ///< [9] (W1) Enables the accompanying write to DATATOGGLE and clears itself.
            uint16_t DMAREQMODE             :  1; ///< [10] (RW) 0 selects DMA request mode 0. 1 selects DMA request mode 1.
            uint16_t FRCDATATOG             :  1; ///< [11] (RW) Forces the TX data toggle to advance and the packet to be removed from the FIFO even without an
                                                  ///  ACK. Can be useful for Interrupt endpoints carrying isochronous rate feedback.
            uint16_t DMAREQENAB             :  1; ///< [12] (RW) Enables DMA requests for the TX endpoint. Leave clear for PIO.
            uint16_t MODE                   :  1; ///< [13] (RW) Selects direction when a FIFO is shared by TX and RX. 1 configures it for TX and 0 for RX.
            uint16_t                        :  1; // [14] Reserved.
            uint16_t AUTOSET                :  1; ///< [15] (RW) Sets TXPKTRDY automatically on a maximum-sized FIFO load. Set TXPKTRDY explicitly for short
                                                  ///  packets. Leave clear for high-bandwidth ISO or Interrupt transmit.
        } b;
        uint16_t reg;
    };

    /// Local receive endpoint status and commands in Host mode (Mentor 3.3.11–3.3.12). Contains command and
    /// write-zero-to-clear fields.
    union MUSB_RXCSR_HOST_reg_t
    {
        struct
        {
            uint16_t RXPKTRDY               :  1; ///< [0] (W0C) An IN packet is available. Read RXCOUNT and drain the RX FIFO, then clear this flag. Hardware
                                                  ///  can signal an RX interrupt when it sets the flag.
            uint16_t FIFOFULL               :  1; ///< [1] (R) The RX FIFO cannot accept another packet.
            uint16_t ERROR                  :  1; ///< [2] (W0C) In Bulk/Interrupt, three attempts produced no data packet. It signals an RX interrupt. In ISO
                                                  ///  this bit reads zero.
            uint16_t DATAERROR              :  1; ///< [3] (W0C, Bulk) NAK retry limit in RXINTERVAL expired. In ISO, indicates a CRC or bit-stuff error in the
                                                  ///  received packet, and clears with RXPKTRDY.
            uint16_t FLUSHFIFO              :  1; ///< [4] (W1) Discards the received packet and clears RXPKTRDY. Use while RXPKTRDY is set. A double-buffered
                                                  ///  FIFO may need two flush commands.
            uint16_t REQPKT                 :  1; ///< [5] (RW) Write 1 to request an IN transaction. Clears when RXPKTRDY sets. In Interrupt mode the core
                                                  ///  schedules the transaction according to RXINTERVAL.
            uint16_t RXSTALL                :  1; ///< [6] (W0C) The target answered with STALL. Hardware raises an RX interrupt. Software clears the latched
                                                  ///  flag after handling.
            uint16_t CLRDATATOG             :  1; ///< [7] (W1) Resets the local RX data toggle to DATA0.
            uint16_t INCOMPRX               :  1; ///< [8] (R) A high-bandwidth ISO RX packet was incomplete. It clears when RXPKTRDY clears.
            uint16_t DATATOGGLE             :  1; ///< [9] (RW) Current RX data toggle. Writes take effect only with WR_DATATOGGLE.
            uint16_t WR_DATATOGGLE          :  1; ///< [10] (W1) Applies the accompanying DATATOGGLE write and clears itself.
            uint16_t DMAREQMODE             :  1; ///< [11] (RW) 0 selects DMA request mode 0. 1 selects DMA request mode 1.
            uint16_t PIDERROR               :  1; ///< [12] (R, ISO) A received packet had a PID error. Ignored for Bulk/Interrupt.
            uint16_t DMAREQENAB             :  1; ///< [13] (RW) Enables DMA requests for the RX endpoint. Leave clear for PIO.
            uint16_t AUTOREQ                :  1; ///< [14] (RW) Requests another IN automatically when RXPKTRDY clears. The core disables AUTOREQ if a short
                                                  ///  packet arrives.
            uint16_t AUTOCLEAR              :  1; ///< [15] (RW) Clears RXPKTRDY automatically when software drains a maximum-sized packet. Short packets still
                                                  ///  require a software acknowledge. Avoid for high-bandwidth ISO.
        } b;
        uint16_t reg;
    };

    /// Local receive endpoint FIFO byte count (Mentor 3.3.13).
    union MUSB_RXCOUNT_reg_t
    {
        struct
        {
            uint16_t COUNT                  : 13; ///< [12:0] (R) Number of bytes available for the received packet. Valid with RXCSR.RXPKTRDY set. This value
                                                  ///  can change as the FIFO is drained.
            uint16_t                        :  3; // [15:13] Reserved.
        } b;
        uint16_t reg;
    };

    /// Target endpoint, transfer type and link speed for Host TXTYPE/RXTYPE (Mentor 3.3.14 and 3.3.16).
    union MUSB_TYPE_reg_t
    {
        struct
        {
            uint8_t  TARGET_EP              :  4; ///< [3:0] (RW) Endpoint number on the target, from the endpoint descriptor. The controller FIFO number can
                                                  ///  differ from the target endpoint number.
            uint8_t  PROTOCOL               :  2; ///< [5:4] (RW) 0 Control, 1 Isochronous, 2 Bulk, 3 Interrupt. EP0 uses TYPE0 instead.
            uint8_t  SPEED                  :  2; ///< [7:6] (RW) 0 defaults to the core connection speed, 1 High Speed, 2 Full Speed, 3 Low Speed.
        } b;
        uint8_t reg;
    };

    /// Transfer interval or NAK timeout for Host TX or RX (Mentor 3.3.15 and 3.3.17).
    union MUSB_INTERVAL_reg_t
    {
        struct
        {
            uint8_t  INTERVAL               :  8; ///< [7:0] (RW) With Interrupt at LS/FS, 1–255 gives the number of frames. Interrupt at HS and Isochronous at
                                                  ///  FS/HS use 1–16 for 2^(n-1) frames or HS microframes. For Bulk, 2–16 sets the NAK retry limit to 2^(n-1)
                                                  ///  frames or HS microframes, while 0 and 1 disable that limit.
        } b;
        uint8_t reg;
    };

    /// USBSS common initialization window. Offsets are relative to 0x47400000.
    /// The legacy StarterWare USBSS_IRQ_EOI at +0x20 is reserved in SPRUH73Q Table 16-29.
    struct AM335x_USBSS_Type
    {
        volatile const USB_REV_reg_t              REVREG; // 0x000
        uint8_t reserved_004[0xC];
        volatile       USBSS_SYSCONFIG_reg_t      SYSCONFIG; // 0x010
    };

    /// Shared USB0/USB1 wrapper layout for PIO. Add 0x1000/0x1800 to these offsets to match USBSS-relative TI
    /// table entries.
    struct AM335x_USB_WRAP_Type
    {
        volatile const USB_REV_reg_t              REV; // 0x000
        uint8_t reserved_004[0x10];
        volatile       USB_WRAP_CTRL_reg_t        CTRL; // 0x014
        volatile const USB_WRAP_STAT_reg_t        STAT; // 0x018
        uint8_t reserved_01c[0x4];
        volatile const USB_WRAP_IRQMSTAT_reg_t    IRQMSTAT; // 0x020
        uint8_t reserved_024[0x4]; // SPRUH73Q Tables 16-72/16-108 omit the legacy USB_0_IRQ_EOI.
        volatile       USB_WRAP_IRQ0_reg_t        IRQSTATRAW0; // 0x028
        volatile       USB_WRAP_IRQ1_reg_t        IRQSTATRAW1; // 0x02C
        volatile       USB_WRAP_IRQ0_reg_t        IRQSTAT0; // 0x030
        volatile       USB_WRAP_IRQ1_reg_t        IRQSTAT1; // 0x034
        volatile       USB_WRAP_IRQ0_reg_t        IRQENABLESET0; // 0x038
        volatile       USB_WRAP_IRQ1_reg_t        IRQENABLESET1; // 0x03C
        volatile       USB_WRAP_IRQ0_reg_t        IRQENABLECLR0; // 0x040
        volatile       USB_WRAP_IRQ1_reg_t        IRQENABLECLR1; // 0x044
        uint8_t reserved_048[0x8C];
        volatile       USB_WRAP_SRPFIXTIME_reg_t  SRPFIXTIME; // 0x0D4
        uint8_t reserved_0d8[0x8];
        volatile       USB_WRAP_UTMI_reg_t        UTMI; // 0x0E0
        uint8_t reserved_0e4[0x4];
        volatile       USB_WRAP_MODE_reg_t        MODE; // 0x0E8
    };

    /// Host control endpoint view. The same fields appear at the indexed window with INDEX = 0.
    struct MUSB_EP0_HOST_Type
    {
        uint8_t reserved_000[0x2];
        volatile       MUSB_CSR0_HOST_reg_t       CSR0; // 0x002
        uint8_t reserved_004[0x4];
        volatile const MUSB_COUNT0_reg_t          COUNT0; // 0x008
        uint8_t reserved_009[0x1];
        volatile       MUSB_TYPE0_reg_t           TYPE0; // 0x00A
        volatile       MUSB_NAKLIMIT0_reg_t       NAKLIMIT0; // 0x00B
        uint8_t reserved_00c[0x3];
        volatile const MUSB_CONFIGDATA_reg_t      CONFIGDATA; // 0x00F
    };

    /// Host endpoint view for local endpoint 1–15. An indexed view of the same registers is available when INDEX
    /// selects the endpoint.
    struct MUSB_EP_HOST_Type
    {
        volatile       MUSB_MAXP_reg_t            TXMAXP; // 0x000
        volatile       MUSB_TXCSR_HOST_reg_t      TXCSR; // 0x002
        volatile       MUSB_MAXP_reg_t            RXMAXP; // 0x004
        volatile       MUSB_RXCSR_HOST_reg_t      RXCSR; // 0x006
        volatile const MUSB_RXCOUNT_reg_t         RXCOUNT; // 0x008
        volatile       MUSB_TYPE_reg_t            TXTYPE; // 0x00A
        volatile       MUSB_INTERVAL_reg_t        TXINTERVAL; // 0x00B
        volatile       MUSB_TYPE_reg_t            RXTYPE; // 0x00C
        volatile       MUSB_INTERVAL_reg_t        RXINTERVAL; // 0x00D
        uint8_t reserved_00e[0x2];
    };

    /// Target address and routing for EP0. These TX-named registers are used for both directions.
    struct MUSB_TARGET_EP0_HOST_Type
    {
        volatile       MUSB_FUNCADDR_reg_t        TXFUNCADDR; // 0x000
        uint8_t reserved_001[0x1];
        volatile       MUSB_HUBADDR_reg_t         TXHUBADDR; // 0x002
        volatile       MUSB_HUBPORT_reg_t         TXHUBPORT; // 0x003
        uint8_t reserved_004[0x4];
    };

    /// Address and optional hub routing for one local Host endpoint. For endpoint 0 use the TX fields.
    struct MUSB_TARGET_HOST_Type
    {
        volatile       MUSB_FUNCADDR_reg_t        TXFUNCADDR; // 0x000
        uint8_t reserved_001[0x1];
        volatile       MUSB_HUBADDR_reg_t         TXHUBADDR; // 0x002
        volatile       MUSB_HUBPORT_reg_t         TXHUBPORT; // 0x003
        volatile       MUSB_FUNCADDR_reg_t        RXFUNCADDR; // 0x004
        uint8_t reserved_005[0x1];
        volatile       MUSB_HUBADDR_reg_t         RXHUBADDR; // 0x006
        volatile       MUSB_HUBPORT_reg_t         RXHUBPORT; // 0x007
    };

    /// The meaning of this bank changes with INDEX. Use the matching endpoint view.
    union MUSB_INDEXED_HOST_Type
    {
        MUSB_EP0_HOST_Type EP0;
        MUSB_EP_HOST_Type EP;
    };

    /// MUSB core Host PIO registers. EP0 and EP[0..14] are flat register banks for local endpoints 0 and 1–15.
    /// TARGET0 and TARGET[0..14] follow the same numbering.
    struct AM335x_MUSB_HOST_Type
    {
        uint8_t reserved_000[0x1];
        volatile       MUSB_POWER_reg_t           POWER; // 0x001
        volatile const MUSB_INTRTX_reg_t          INTRTX; // 0x002
        volatile const MUSB_INTRRX_reg_t          INTRRX; // 0x004
        volatile       MUSB_INTRTX_reg_t          INTRTXE; // 0x006
        volatile       MUSB_INTRRX_reg_t          INTRRXE; // 0x008
        volatile const MUSB_INTRUSB_reg_t         INTRUSB; // 0x00A
        volatile       MUSB_INTRUSB_reg_t         INTRUSBE; // 0x00B
        volatile const MUSB_FRAME_reg_t           FRAME; // 0x00C
        volatile       MUSB_INDEX_reg_t           INDEX; // 0x00E
        uint8_t reserved_00f[0x1];
        volatile       MUSB_INDEXED_HOST_Type     INDEXED; // 0x010
        volatile       MUSB_FIFO_reg_t            FIFO[16]; // 0x020
        volatile       MUSB_DEVCTL_reg_t          DEVCTL; // 0x060
        uint8_t reserved_061[0x1];
        volatile       MUSB_FIFOSZ_reg_t          TXFIFOSZ; // 0x062
        volatile       MUSB_FIFOSZ_reg_t          RXFIFOSZ; // 0x063
        volatile       MUSB_FIFOADD_reg_t         TXFIFOADD; // 0x064
        volatile       MUSB_FIFOADD_reg_t         RXFIFOADD; // 0x066
        uint8_t reserved_068[0x18];
        volatile       MUSB_TARGET_EP0_HOST_Type  TARGET0; // 0x080
        volatile       MUSB_TARGET_HOST_Type      TARGET[15]; // 0x088
        volatile       MUSB_EP0_HOST_Type         EP0; // 0x100
        volatile       MUSB_EP_HOST_Type          EP[15]; // 0x110
    };

    static_assert(sizeof(USB_REV_reg_t) == 4);
    static_assert(sizeof(USBSS_SYSCONFIG_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_CTRL_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_STAT_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_IRQMSTAT_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_IRQ0_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_IRQ1_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_SRPFIXTIME_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_UTMI_reg_t) == 4);
    static_assert(sizeof(USB_WRAP_MODE_reg_t) == 4);
    static_assert(sizeof(MUSB_POWER_reg_t) == 1);
    static_assert(sizeof(MUSB_INTRTX_reg_t) == 2);
    static_assert(sizeof(MUSB_INTRRX_reg_t) == 2);
    static_assert(sizeof(MUSB_INTRUSB_reg_t) == 1);
    static_assert(sizeof(MUSB_FRAME_reg_t) == 2);
    static_assert(sizeof(MUSB_INDEX_reg_t) == 1);
    static_assert(sizeof(MUSB_DEVCTL_reg_t) == 1);
    static_assert(sizeof(MUSB_FIFO_reg_t) == 4);
    static_assert(sizeof(MUSB_FIFOSZ_reg_t) == 1);
    static_assert(sizeof(MUSB_FIFOADD_reg_t) == 2);
    static_assert(sizeof(MUSB_FUNCADDR_reg_t) == 1);
    static_assert(sizeof(MUSB_HUBADDR_reg_t) == 1);
    static_assert(sizeof(MUSB_HUBPORT_reg_t) == 1);
    static_assert(sizeof(MUSB_CSR0_HOST_reg_t) == 2);
    static_assert(sizeof(MUSB_COUNT0_reg_t) == 1);
    static_assert(sizeof(MUSB_TYPE0_reg_t) == 1);
    static_assert(sizeof(MUSB_NAKLIMIT0_reg_t) == 1);
    static_assert(sizeof(MUSB_CONFIGDATA_reg_t) == 1);
    static_assert(sizeof(MUSB_MAXP_reg_t) == 2);
    static_assert(sizeof(MUSB_TXCSR_HOST_reg_t) == 2);
    static_assert(sizeof(MUSB_RXCSR_HOST_reg_t) == 2);
    static_assert(sizeof(MUSB_RXCOUNT_reg_t) == 2);
    static_assert(sizeof(MUSB_TYPE_reg_t) == 1);
    static_assert(sizeof(MUSB_INTERVAL_reg_t) == 1);
    static_assert(sizeof(MUSB_INDEXED_HOST_Type) == 16);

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
    static_assert(offsetof(AM335x_USB_WRAP_Type, SRPFIXTIME) == 0x0D4);
    static_assert(offsetof(AM335x_USB_WRAP_Type, UTMI) == 0x0E0);
    static_assert(offsetof(AM335x_USB_WRAP_Type, MODE) == 0x0E8);
    static_assert(sizeof(AM335x_USB_WRAP_Type) == 0xEC);

    static_assert(offsetof(MUSB_EP0_HOST_Type, CSR0) == 0x002);
    static_assert(offsetof(MUSB_EP0_HOST_Type, COUNT0) == 0x008);
    static_assert(offsetof(MUSB_EP0_HOST_Type, TYPE0) == 0x00A);
    static_assert(offsetof(MUSB_EP0_HOST_Type, NAKLIMIT0) == 0x00B);
    static_assert(offsetof(MUSB_EP0_HOST_Type, CONFIGDATA) == 0x00F);
    static_assert(sizeof(MUSB_EP0_HOST_Type) == 0x10);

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

    static_assert(offsetof(AM335x_MUSB_HOST_Type, POWER) == 0x001);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRTX) == 0x002);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRRX) == 0x004);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRTXE) == 0x006);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRRXE) == 0x008);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRUSB) == 0x00A);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INTRUSBE) == 0x00B);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, FRAME) == 0x00C);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INDEX) == 0x00E);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, INDEXED) == 0x010);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, FIFO) == 0x020);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, DEVCTL) == 0x060);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, TXFIFOSZ) == 0x062);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, RXFIFOSZ) == 0x063);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, TXFIFOADD) == 0x064);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, RXFIFOADD) == 0x066);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, TARGET0) == 0x080);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, TARGET) == 0x088);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, EP0) == 0x100);
    static_assert(offsetof(AM335x_MUSB_HOST_Type, EP) == 0x110);
    static_assert(sizeof(AM335x_MUSB_HOST_Type) == 0x200);

    inline auto* const AM335x_USBSS = reinterpret_cast<AM335x_USBSS_Type*>(AM335x_USBSS_BASE);
    inline auto* const AM335x_USB0_CTRL = reinterpret_cast<AM335x_USB_WRAP_Type*>(AM335x_USB0_CTRL_BASE);
    inline auto* const AM335x_USB1_CTRL = reinterpret_cast<AM335x_USB_WRAP_Type*>(AM335x_USB1_CTRL_BASE);
    inline auto* const AM335x_USB1_CORE = reinterpret_cast<AM335x_MUSB_HOST_Type*>(AM335x_USB1_CORE_BASE);
} // namespace REGS::USB

#endif
