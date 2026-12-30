#ifndef AM335X_REGS_MCSPI_HPP
#define AM335X_REGS_MCSPI_HPP

#include <cstddef>
#include <cstdint>

#ifndef __R
#define __R volatile const
#endif
#ifndef __W
#define __W volatile
#endif
#ifndef __RW
#define __RW volatile
#endif

namespace REGS::MCSPI {

// AM335x TRM (SPRUH73Q), Chapter 24 (McSPI), Section 24.4.
inline constexpr uintptr_t AM335x_MCSPI0_BASE = 0x48030000u;
inline constexpr uintptr_t AM335x_MCSPI1_BASE = 0x481A0000u;
inline constexpr uint32_t kFunctionalClockHz = 48'000'000u;
inline constexpr unsigned kChannelCount = 4u;

/// MCSPI_REVISION. SPRUH73Q, table 24-11.
union MCSPI_REVISION_reg_t {
    struct {
        uint32_t Y_MINOR               :  6; ///< [0..5] R/W, reset 0h. Y_MINOR bit.
        uint32_t CUSTOM                :  2; ///< [6..7] R/W, reset 0h. CUSTOM bit.
        uint32_t X_MAJOR               :  3; ///< [8..10] R, reset 0h. X_MAJOR bit.
        uint32_t R_RTL                 :  5; ///< [11..15] R, reset 0h. R_RTL bit.
        uint32_t FUNC                  : 12; ///< [16..27] R, reset 30h. Function indicates a software compatible module family. If there
                                             ///< is no level of software compatibility a new Func number (and hence REVISION) should be
                                             ///< assigned.
        uint32_t                       :  2; ///< [28..29] R, reset 0h. Reserved.
        uint32_t SCHEME                :  2; ///< [30..31] R, reset 0h. Used to distinguish between old scheme and current.
                                             ///< 0h = Legacy scheme.
                                             ///< 1h = Revision 0.8 scheme.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_REVISION_reg_t) == 4u);

/// MCSPI_SYSCONFIG. SPRUH73Q, table 24-12.
union MCSPI_SYSCONFIG_reg_t {
    struct {
        uint32_t AUTOIDLE              :  1; ///< [0] R/W, reset 0h. Internal OCP Clock gating strategy.
                                             ///< 0h = OCP clock is free-running.
                                             ///< 1h = Automatic OCP clock gating strategy is applied, based on the OCP interface activity.
        uint32_t SOFTRESET             :  1; ///< [1] R/W, reset 0h. Software reset. During reads it always returns 0.
                                             ///< 0h = (write) Normal mode.
                                             ///< 1h = (write) Set this bit to 1 to trigger a module reset. The bit is automatically reset
                                             ///< by the hardware.
        uint32_t                       :  1; ///< [2] R, reset 0h. Reserved.
        uint32_t SIDLEMODE             :  2; ///< [3..4] R/W, reset 0h. Power management.
                                             ///< 0h = If an idle request is detected, the McSPI acknowledges it unconditionally and goes
                                             ///< in Inactive mode. Interrupt, DMA requests are unconditionally de-asserted.
                                             ///< 1h = If an idle request is detected, the request is ignored and keeps on behaving
                                             ///< normally.
                                             ///< 2h = Smart-idle mode: local target's idle state eventually follows (acknowledges) the
                                             ///< system's idle requests, depending on the IP module's internal requirements.
                                             ///< 3h = Reserved.
        uint32_t                       :  3; ///< [5..7] R, reset 0h. Reserved.
        uint32_t CLOCKACTIVITY         :  2; ///< [8..9] R/W, reset 0h. Clocks activity during wake-up mode period.
                                             ///< 0h = OCP and Functional clocks may be switched off.
                                             ///< 1h = OCP clock is maintained. Functional clock may be switched-off.
                                             ///< 2h = Functional clock is maintained. OCP clock may be switched-off.
                                             ///< 3h = OCP and Functional clocks are maintained.
        uint32_t                       : 22; ///< [10..31] R, reset 0h. Reserved.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_SYSCONFIG_reg_t) == 4u);

/// MCSPI_SYSSTATUS. SPRUH73Q, table 24-13.
union MCSPI_SYSSTATUS_reg_t {
    struct {
        uint32_t RESETDONE             :  1; ///< [0] R, reset 0h. Internal Reset Monitoring.
                                             ///< 0h = Internal module reset is on-going
                                             ///< 1h = Reset completed
        uint32_t                       : 31; ///< [1..31] R, reset 0h. Reserved.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_SYSSTATUS_reg_t) == 4u);

/// MCSPI_IRQSTATUS. SPRUH73Q, table 24-14.
/// Write a mask to .reg to acknowledge events (W1C). Avoid bit-field read-modify-write.
union MCSPI_IRQSTATUS_reg_t {
    struct {
        uint32_t TX0_EMPTY             :  1; ///< [0] R/W, reset 0h. Transmitter register empty or almost empty. Channel 0. This bit
                                             ///< indicate FIFO almost full status when built-in FIFO is use for transmit register
                                             ///< (MCSPI_CH0CONF[FFEW] is set).
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t TX0_UNDERFLOW         :  1; ///< [1] R/W, reset 0h. Transmitter register underflow. Channel 0.
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t RX0_FULL              :  1; ///< [2] R/W, reset 0h. Receiver register full or almost full. Channel 0. Receiver register
                                             ///< full or almost full. Channel 0
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t RX0_OVERFLOW          :  1; ///< [3] R/W, reset 0h. Receiver register overflow (slave mode only). Channel 0.
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t TX1_EMPTY             :  1; ///< [4] R/W, reset 0h. Transmitter register empty or almost empty. Channel 1. This bit
                                             ///< indicate FIFO almost full status when built-in FIFO is use for transmit register
                                             ///< (MCSPI_CH1CONF[FFEW] is set).
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t TX1_UNDERFLOW         :  1; ///< [5] R/W, reset 0h. Transmitter register underflow. Channel 1.
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t RX1_FULL              :  1; ///< [6] R/W, reset 0h. Receiver register full or almost full. Channel 1. This bit indicate
                                             ///< FIFO almost full status when built-in FIFO is use for receive register
                                             ///< (MCSPI_CH1CONF[FFER] is set).
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t                       :  1; ///< [7] R, reset 0h. Reserved.
        uint32_t TX2_EMPTY             :  1; ///< [8] R/W, reset 0h. Transmitter register empty or almost empty. Channel 2. This bit
                                             ///< indicate FIFO almost empty status when built-in FIFO is used for transmit register
                                             ///< (MCSPI_CH2CONF[FFEW] is set).
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t TX2_UNDERFLOW         :  1; ///< [9] R/W, reset 0h. Transmitter register underflow. Channel 2
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t RX2_FULL              :  1; ///< [10] R/W, reset 0h. Receiver register full or almost full. Channel 2 This bit indicate
                                             ///< FIFO almost full status when built-in FIFO is used for receive register
                                             ///< (MCSPI_CH2CONF[FFER] is set).
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t                       :  1; ///< [11] R, reset 0h. Reserved.
        uint32_t TX3_EMPTY             :  1; ///< [12] R/W, reset 0h. Transmitter register is empty or almost empty. This bit indicate FIFO
                                             ///< almost empty status when built-in FIFO is used for transmit register (MCSPI_CH3CONF[FFEW]
                                             ///< is set). Note: Enabling the channel automatically raises this event.
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t TX3_UNDERFLOW         :  1; ///< [13] R/W, reset 0h. Transmitter register underflow. Only when Channel 3 is enabled. The
                                             ///< transmitter register is empty (not updated by Host or DMA with new data) before its time
                                             ///< slot assignment. Exception: No TX_underflow event when no data has been loaded into the
                                             ///< transmitter register since channel has been enabled.
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t RX3_FULL              :  1; ///< [14] R/W, reset 0h. Receiver register is full or almost full. Only when Channel 3 is
                                             ///< enabled. This bit indicate FIFO almost full status when built-in FIFO is used for receive
                                             ///< register (MCSPI_CH3CONF[FFER] is set).
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t                       :  1; ///< [15] R, reset 0h. Reserved.
        uint32_t                       :  1; ///< [16] R, reset 0h. Reserved.
        uint32_t EOW                   :  1; ///< [17] R/W, reset 0h. End of word (EOW) count event when a channel is enabled using the
                                             ///< FIFO buffer and the channel has sent the number of McSPI words defined by the
                                             ///< MCSPI_XFERLEVEL[WCNT].
                                             ///< 0h (W) = Event status bit is unchanged.
                                             ///< 0h (R) = Event false.
                                             ///< 1h (W) = Event status bit is reset.
                                             ///< 1h (R) = Event is pending.
        uint32_t                       : 14; ///< [18..31] R, reset 0h. Reserved.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_IRQSTATUS_reg_t) == 4u);

/// MCSPI_IRQENABLE. SPRUH73Q, table 24-15.
union MCSPI_IRQENABLE_reg_t {
    struct {
        uint32_t TX0_EMPTY_ENABLE      :  1; ///< [0] R/W, reset 0h. MCSPI_TX0 transmitter register empty or almost empty interrupt enable
                                             ///< (channel 0).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t TX0_UNDERFLOW_ENABLE  :  1; ///< [1] R/W, reset 0h. MCSPI_TX0 transmitter register underflow interrupt enable (channel 0).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t RX0_FULL_ENABLE       :  1; ///< [2] R/W, reset 0h. MCSPI_RX0 receiver register full or almost full interrupt enable
                                             ///< (channel 0).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t RX0_OVERFLOW_ENABLE   :  1; ///< [3] R/W, reset 0h. MCSPI_RX0 receiver register overflow interrupt enable (channel 0).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t TX1_EMPTY_ENABLE      :  1; ///< [4] R/W, reset 0h. MCSPI_TX1 transmitter register empty or almost empty interrupt enable
                                             ///< (channel 1).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t TX1_UNDERFLOW_ENABLE  :  1; ///< [5] R/W, reset 0h. MCSPI_TX1 transmitter register underflow interrupt enable (channel 1).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t RX1_FULL_ENABLE       :  1; ///< [6] R/W, reset 0h. MCSPI_RX1 receiver register full or almost full interrupt enable
                                             ///< (channel 1)
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t                       :  1; ///< [7] R, reset 0h. Reserved.
        uint32_t TX2_EMPTY_ENABLE      :  1; ///< [8] R/W, reset 0h. MCSPI_TX2 transmitter register empty or almost empty interrupt enable
                                             ///< (channel 2).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t TX2_UNDERFLOW_ENABLE  :  1; ///< [9] R/W, reset 0h. MCSPI_TX2 transmitter register underflow interrupt enable (channel 2).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t RX2_FULL_ENABLE       :  1; ///< [10] R/W, reset 0h. MCSPI_RX2 receiver register full or almost full interrupt enable
                                             ///< (channel 2).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t                       :  1; ///< [11] R, reset 0h. Reserved.
        uint32_t TX3_EMPTY_ENABLE      :  1; ///< [12] R/W, reset 0h. MCSPI_TX3 transmitter register empty or almost empty interrupt enable
                                             ///< (channel 3).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t TX3_UNDERFLOW_ENABLE  :  1; ///< [13] R/W, reset 0h. MCSPI_TX3 transmitter register underflow interrupt enable (channel
                                             ///< 3).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t RX3_FULL_ENABLE       :  1; ///< [14] R/W, reset 0h. MCSPI_RX3 receiver register full or almost full interrupt enable
                                             ///< (channel 3).
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t                       :  1; ///< [15] R, reset 0h. Reserved.
        uint32_t                       :  1; ///< [16] R, reset 0h. Reserved.
        uint32_t EOWKE                 :  1; ///< [17] R/W, reset 0h. End of word count interrupt enable.
                                             ///< 0h = Interrupt is disabled.
                                             ///< 1h = Interrupt is enabled.
        uint32_t                       : 14; ///< [18..31] R, reset 0h. Reserved.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_IRQENABLE_reg_t) == 4u);

/// MCSPI_SYST. SPRUH73Q, table 24-16.
union MCSPI_SYST_reg_t {
    struct {
        uint32_t SPIEN_0               :  1; ///< [0] R/W, reset 0h. SPIEN[0] line (signal data value)
                                             ///< 0h = If MCSPI_SYST[SPIENDIR] = 0 (output mode direction), the SPIENT[0] line is driven
                                             ///< high or low according to the value written into this register.
                                             ///< 1h = If MCSPI_SYST[SPIENDIR] = 1 (input mode direction), this bit returns the value on
                                             ///< the SPIEN[0] line (high or low), and a write into this bit has no effect.
        uint32_t SPIEN_1               :  1; ///< [1] R/W, reset 0h. SPIEN[1] line (signal data value)
                                             ///< 0h = If MCSPI_SYST[SPIENDIR] = 0 (output mode direction), the SPIENT[1] line is driven
                                             ///< high or low according to the value written into this register.
                                             ///< 1h = If MCSPI_SYST[SPIENDIR] = 1 (input mode direction), this bit returns the value on
                                             ///< the SPIEN[1] line (high or low), and a write into this bit has no effect.
        uint32_t SPIEN_2               :  1; ///< [2] R/W, reset 0h. SPIEN[2] line (signal data value)
                                             ///< 0h = If MCSPI_SYST[SPIENDIR] = 0 (output mode direction), the SPIENT[2] line is driven
                                             ///< high or low according to the value written into this register.
                                             ///< 1h = If MCSPI_SYST[SPIENDIR] = 1 (input mode direction), this bit returns the value on
                                             ///< the SPIEN[2] line (high or low), and a write into this bit has no effect.
        uint32_t SPIEN_3               :  1; ///< [3] R/W, reset 0h. SPIEN[3] line (signal data value)
                                             ///< 0h = If MCSPI_SYST[SPIENDIR] = 0 (output mode direction), the SPIENT[3] line is driven
                                             ///< high or low according to the value written into this register.
                                             ///< 1h = If MCSPI_SYST[SPIENDIR] = 1 (input mode direction), this bit returns the value on
                                             ///< the SPIEN[3] line (high or low), and a write into this bit has no effect.
        uint32_t SPIDAT_0              :  1; ///< [4] R/W, reset 0h. SPIDAT[0] line (signal data value)
                                             ///< 0h = If MCSPI_SYST[SPIDATDIR0] = 0 (output mode direction), the SPIDAT[0] line is driven
                                             ///< high or low according to the value written into this register.
                                             ///< 1h = If MCSPI_SYST[SPIDATDIR0] = 1 (input mode direction), this bit returns the value on
                                             ///< the SPIDAT[0] line (high or low), and a write into this bit has no effect.
        uint32_t SPIDAT_1              :  1; ///< [5] R/W, reset 0h. SPIDAT[1] line (signal data value)
                                             ///< 0h = If MCSPI_SYST[SPIDATDIR1] = 0 (output mode direction), the SPIDAT[1] line is driven
                                             ///< high or low according to the value written into this register.
                                             ///< 1h = If MCSPI_SYST[SPIDATDIR1] = 1 (input mode direction), this bit returns the value on
                                             ///< the SPIDAT[1] line (high or low), and a write into this bit has no effect.
        uint32_t SPICLK                :  1; ///< [6] R/W, reset 0h. SPICLK line (signal data value)
                                             ///< 0h = If MCSPI_SYST[SPIENDIR] = 1 (input mode direction), this bit returns the value on
                                             ///< the CLKSPI line (high or low), and a write into this bit has no effect.
                                             ///< 1h = If MCSPI_SYST[SPIENDIR] = 0 (output mode direction), the CLKSPI line is driven high
                                             ///< or low according to the value written into this register.
        uint32_t                       :  1; ///< [7] R, reset 0h. Reserved.
        uint32_t SPIDATDIR0            :  1; ///< [8] R/W, reset 0h. Sets the direction of the SPIDAT[0].
                                             ///< 0h = Output
                                             ///< 1h = Input
        uint32_t SPIDATDIR1            :  1; ///< [9] R/W, reset 0h. Sets the direction of the SPIDAT[1].
                                             ///< 0h = Output
                                             ///< 1h = Input
        uint32_t SPIENDIR              :  1; ///< [10] R/W, reset 0h. Sets the direction of the SPIEN [3:0] lines and SPICLK line.
                                             ///< 0h = Output (as in master mode).
                                             ///< 1h = Input (as in slave mode).
        uint32_t SSB                   :  1; ///< [11] R/W, reset 0h. Set status bit. This bit must be cleared prior attempting to clear a
                                             ///< status bit of the MCSPI_ IRQSTATUS register.
                                             ///< 0h = No action. Writing 0 does not clear already set status bits. This bit must be
                                             ///< cleared prior attempting to clear a status bit of the MCSPI_IRQSTATUS register.
                                             ///< 1h = Writing 1 sets to 1 all status bits contained in the MCSPI_IRQSTATUS register.
                                             ///< Writing 1 into this bit sets to 1 all status bits contained in the MCSPI_IRQSTATUS
                                             ///< register.
        uint32_t                       : 20; ///< [12..31] R, reset 0h. Reserved.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_SYST_reg_t) == 4u);

/// MCSPI_MODULCTRL. SPRUH73Q, table 24-17.
union MCSPI_MODULCTRL_reg_t {
    struct {
        uint32_t SINGLE                :  1; ///< [0] R/W, reset 0h. Single channel / Multi Channel (master mode only).
                                             ///< 0h = More than one channel will be used in master mode.
                                             ///< 1h = Only one channel will be used in master mode. This bit must be set in Force SPIEN
                                             ///< mode. For slave mode, set this bit to 0
        uint32_t PIN34                 :  1; ///< [1] R/W, reset 0h. Pin mode selection. This register is used to configure the SPI pin
                                             ///< mode, in master or slave mode. If asserted the controller only use SIMO,SOMI and SPICLK
                                             ///< clock pin for SPI transfers.
                                             ///< 0h = SPIEN is used as a chip select.
                                             ///< 1h = SPIEN is not used. In this mode all related option to chip select have no meaning.
        uint32_t MS                    :  1; ///< [2] R/W, reset 1h. Master/ Slave
                                             ///< 0h = Master - The module generates the SPICLK and SPIEN[3:0]
                                             ///< 1h = Slave - The module receives the SPICLK and SPIEN[3:0]
        uint32_t SYSTEM_TEST           :  1; ///< [3] R/W, reset 0h. Enables the system test mode
                                             ///< 0h = Functional mode
                                             ///< 1h = System test mode (SYSTEST)
        uint32_t INITDLY               :  3; ///< [4..6] R/W, reset 0h. Initial SPI delay for first transfer. This register is an option
                                             ///< only available in SINGLE master mode, The controller waits for a delay to transmit the
                                             ///< first SPI word after channel enabled and corresponding TX register filled. This delay is
                                             ///< based on SPI output frequency clock, No clock output provided to the boundary and chip
                                             ///< select is not active in 4 pin mode within this period.
                                             ///< 0h = No delay for first SPI transfer
                                             ///< 1h = The controller wait 4 SPI bus clock
                                             ///< 2h = The controller wait 8 SPI bus clock
                                             ///< 3h = The controller wait 16 SPI bus clock
                                             ///< 4h = The controller wait 32 SPI bus clock
                                             ///< 5h..7h = Reserved (3-bit field, table 24-17 prints Fh).
        uint32_t MOA                   :  1; ///< [7] R/W, reset 0h. Multiple word ocp access. This register can only be used when a
                                             ///< channel is enabled using a FIFO. It allows the system to perform multiple SPI word access
                                             ///< for a single 32 bit OCP word access. This is possible for WL less than 16.
                                             ///< 0h = Multiple word access disabled
                                             ///< 1h = Multiple word access enabled with FIFO
        uint32_t FDAA                  :  1; ///< [8] R/W, reset 0h. FIFO DMA Address 256 bit aligned. This register is used when a FIFO is
                                             ///< managed by the module and DMA connected to the controller provides only 256 bit aligned
                                             ///< address. If this bit is set the enabled channel which uses the FIFO has its datas managed
                                             ///< through MCSPI_DAFTX and MCSPI_DAFRX registers instead of MCSPI_TX(i) and MCSPI_RX(i)
                                             ///< registers.
                                             ///< 0h = FIFO data managed by MCSPI_TX(i) and MCSPI_RX(i) registers.
                                             ///< 1h = FIFO data managed by MCSPI_DAFTX and MCSPI_DAFRX registers.
        uint32_t                       : 23; ///< [9..31] R, reset 0h. Reserved.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_MODULCTRL_reg_t) == 4u);

/// MCSPI_CHCONF. SPRUH73Q, table 24-18 (channels 1..3 use corresponding tables +5, +10 and +15).
union MCSPI_CHCONF_reg_t {
    struct {
        uint32_t PHA                   :  1; ///< [0] R/W, reset 0h. SPICLK phase
                                             ///< 0h = Data are latched on odd numbered edges of SPICLK
                                             ///< 1h = Data are latched on even numbered edges of SPICLK
        uint32_t POL                   :  1; ///< [1] R/W, reset 0h. SPICLK polarity
                                             ///< 0h = SPICLK is held high during the active state
                                             ///< 1h = SPICLK is held low during the active state
        uint32_t CLKD                  :  4; ///< [2..5] R/W, reset 0h. Frequency divider for SPICLK (only when the module is a Master SPI
                                             ///< device). A programmable clock divider divides the SPI reference clock (CLKSPIREF) with a
                                             ///< 4 bit value, and results in a new clock SPICLK available to shift-in and shift-out data.
                                             ///< By default the clock divider ratio has a power of two granularity when MCSPI_CHCONF[CLKG]
                                             ///< is cleared, Otherwise this register is the 4 LSB bit of a 12 bit register concatenated
                                             ///< with clock divider extension MCSPI_CHCTRL[EXTCLK] register. The value description below
                                             ///< defines the clock ratio when MCSPI_CHCONF[CLKG] is cleared to 0.
                                             ///< 0h = Divide by 1.
                                             ///< 1h = Divide by 2.
                                             ///< 2h = Divide by 4.
                                             ///< 3h = Divide by 8.
                                             ///< 4h = Divide by 16.
                                             ///< 5h = Divide by 32.
                                             ///< 6h = Divide by 64.
                                             ///< 7h = Divide by 128.
                                             ///< 8h = Divide by 256.
                                             ///< 9h = Divide by 512.
                                             ///< Ah = Divide by 1024.
                                             ///< Bh = Divide by 2048.
                                             ///< Ch = Divide by 4096.
                                             ///< Dh = Divide by 8192.
                                             ///< Eh = Divide by 16384.
                                             ///< Fh = Divide by 32768.
        uint32_t EPOL                  :  1; ///< [6] R/W, reset 0h. SPIEN polarity
                                             ///< 0h = SPIEN is held high during the active state.
                                             ///< 1h = SPIEN is held low during the active state.
        uint32_t WL                    :  5; ///< [7..11] R/W, reset 0h. SPI word length.
                                             ///< 0h = Reserved
                                             ///< 1h = Reserved
                                             ///< 2h = Reserved
                                             ///< 3h = The SPI word is 4-bits long.
                                             ///< 4h = The SPI word is 5-bits long
                                             ///< 5h = The SPI word is 6-bits long
                                             ///< 6h = The SPI word is 7-bits long
                                             ///< 7h = The SPI word is 8-bits long
                                             ///< 8h = The SPI word is 9-bits long
                                             ///< 9h = The SPI word is 10-bits long
                                             ///< Ah = The SPI word is 11-bits long
                                             ///< Bh = The SPI word is 12-bits long
                                             ///< Ch = The SPI word is 13-bits long
                                             ///< Dh = The SPI word is 14-bits long
                                             ///< Eh = The SPI word is 15-bits long
                                             ///< Fh = The SPI word is 16-bits long
                                             ///< 10h = The SPI word is 17-bits long
                                             ///< 11h = The SPI word is 18-bits long
                                             ///< 12h = The SPI word is 19-bits long
                                             ///< 13h = The SPI word is 20-bits long
                                             ///< 14h = The SPI word is 21-bits long
                                             ///< 15h = The SPI word is 22-bits long
                                             ///< 16h = The SPI word is 23-bits long
                                             ///< 17h = The SPI word is 24-bits long
                                             ///< 18h = The SPI word is 25-bits long
                                             ///< 19h = The SPI word is 26-bits long
                                             ///< 1Ah = The SPI word is 27-bits long
                                             ///< 1Bh = The SPI word is 28-bits long
                                             ///< 1Ch = The SPI word is 29-bits long
                                             ///< 1Dh = The SPI word is 30-bits long
                                             ///< 1Eh = The SPI word is 31-bits long
                                             ///< 1Fh = The SPI word is 32-bits long
        uint32_t TRM                   :  2; ///< [12..13] R/W, reset 0h. Transmit/receive modes.
                                             ///< 0h = Transmit and receive mode
                                             ///< 1h = Receive-only mode
                                             ///< 2h = Transmit-only mode
                                             ///< 3h = Reserved
        uint32_t DMAW                  :  1; ///< [14] R/W, reset 0h. DMA write request. The DMA write request line is asserted when the
                                             ///< channel is enabled and the MCSPI_TX0 register of the channel is empty. The DMA write
                                             ///< request line is deasserted on load completion of the MCSPI_TX0 register of the channel.
                                             ///< 0h = DMA write request is disabled.
                                             ///< 1h = DMA write request is enabled.
        uint32_t DMAR                  :  1; ///< [15] R/W, reset 0h. DMA read request. The DMA read request line is asserted when the
                                             ///< channel is enabled and new data is available in the receive register of the channel. The
                                             ///< DMA read request line is deasserted on read completion of the receive register of the
                                             ///< channel.
                                             ///< 0h = DMA read request is disabled.
                                             ///< 1h = DMA read request is enabled.
        uint32_t DPE0                  :  1; ///< [16] R/W, reset 0h. Transmission enable for data line 0 (SPIDATAGZEN[0])
                                             ///< 0h = Data line 0 (SPIDAT[0]) selected for transmission
                                             ///< 1h = No transmission on data line 0 (SPIDAT[0])
        uint32_t DPE1                  :  1; ///< [17] R/W, reset 1h. Transmission enable for data line 1 (SPIDATAGZEN[1])
                                             ///< 0h = Data line 1 (SPIDAT[1]) selected for transmission
                                             ///< 1h = No transmission on data line 1 (SPIDAT[1])
        uint32_t IS                    :  1; ///< [18] R/W, reset 1h. Input select
                                             ///< 0h = Data line 0 (SPIDAT[0]) selected for reception.
                                             ///< 1h = Data line 1 (SPIDAT[1]) selected for reception.
        uint32_t TURBO                 :  1; ///< [19] R/W, reset 0h. Turbo mode.
                                             ///< 0h = Turbo is deactivated (recommended for single SPI word transfer).
                                             ///< 1h = Turbo is activated to maximize the throughput for multi-SPI word transfers.
        uint32_t FORCE                 :  1; ///< [20] R/W, reset 0h. Manual SPIEN assertion to keep SPIEN active between SPI words (single
                                             ///< channel master mode only).
                                             ///< 0h = Writing 0 into this bit drives low the SPIEN line when MCSPI_CHCONF0[EPOL]=0, and
                                             ///< drives it high when MCSPI_CHCONF0[EPOL]=1.
                                             ///< 1h = Writing 1 into this bit drives high the SPIEN line when MCSPI_CHCONF0[EPOL]=0, and
                                             ///< drives it low when MCSPI_CHCONF0[EPOL]=1
        uint32_t SPIENSLV              :  2; ///< [21..22] R/W, reset 0h. Channel 0 only and slave mode only: SPI slave select signal
                                             ///< detection. Reserved bits (read returns 0) for other cases.
                                             ///< 0h = Detection enabled only on SPIEN[0]
                                             ///< 1h = Detection enabled only on SPIEN[1]
                                             ///< 2h = Detection enabled only on SPIEN[2]
                                             ///< 3h = Detection enabled only on SPIEN[3]
        uint32_t SBE                   :  1; ///< [23] R/W, reset 0h. Start bit enable for SPI transfer.
                                             ///< 0h = Default SPI transfer length as specified by WL bit field.
                                             ///< 1h = Start bit D/CX added before SPI transfer. Polarity is defined by
                                             ///< MCSPI_CH0CONF[SBPOL].
        uint32_t SBPOL                 :  1; ///< [24] R/W, reset 0h. Start bit polarity.
                                             ///< 0h = Start bit polarity is held to 0 during SPI transfer.
                                             ///< 1h = Start bit polarity is held to 1 during SPI transfer.
        uint32_t TCS0                  :  2; ///< [25..26] R/W, reset 0h. Chip select time control. These two bits define the number of
                                             ///< interface clock cycles between CS toggling and first or last edge of SPI clock.
                                             ///< 0h = 0.5 clock cycles
                                             ///< 1h = 1.5 clock cycles
                                             ///< 2h = 2.5 clock cycles
                                             ///< 3h = 3.5 clock cycles
        uint32_t FFEW                  :  1; ///< [27] R/W, reset 0h. FIFO enabled for transmit. Only one channel can have this bit set.
                                             ///< 0h = The buffer is not used to transmit data.
                                             ///< 1h = The buffer is used to transmit data.
        uint32_t FFER                  :  1; ///< [28] R/W, reset 0h. FIFO enabled for receive. Only one channel can have this bit set.
                                             ///< 0h = The buffer is not used to receive data.
                                             ///< 1h = The buffer is used to receive data.
        uint32_t CLKG                  :  1; ///< [29] R/W, reset 0h. Clock divider granularity. This register defines the granularity of
                                             ///< channel clock divider: power of two or one clock cycle granularity. When this bit is set
                                             ///< the register MCSPI_CHCTRL[EXTCLK] must be configured to reach a maximum of 4096 clock
                                             ///< divider ratio. Then The clock divider ratio is a concatenation of MCSPI_CHCONF[CLKD] and
                                             ///< MCSPI_CHCTRL[EXTCLK] values.
                                             ///< 0h = Clock granularity of power of 2
                                             ///< 1h = 1 clock cycle granularity
        uint32_t                       :  2; ///< [30..31] R, reset 0h. Reserved.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_CHCONF_reg_t) == 4u);

/// MCSPI_CHSTAT. SPRUH73Q, table 24-19 (channels 1..3 use corresponding tables +5, +10 and +15).
union MCSPI_CHSTAT_reg_t {
    struct {
        uint32_t RXS                   :  1; ///< [0] R, reset 0h. Channel 0 receiver register status. The bit is cleared when enabling the
                                             ///< channel i, and also when the host reads the most significant byte of the received SPI
                                             ///< word from the MCSPI_RX0 register. The bit is set when the received SPI word is
                                             ///< transferred from the shift register to the MCSPI_RX0 register.
                                             ///< 0h = Register is empty.
                                             ///< 1h = Register is full.
        uint32_t TXS                   :  1; ///< [1] R, reset 0h. Channel 0 transmitter register status. The bit is cleared when the host
                                             ///< writes the most significant byte of the SPI word in the MCSPI_TX0 register. The bit is
                                             ///< set when enabling the channel 0 , and also when the SPI word is transferred from the
                                             ///< MCSPI_TX0 register to the shift register.
                                             ///< 0h = Register is full.
                                             ///< 1h = Register is empty.
        uint32_t EOT                   :  1; ///< [2] R, reset 0h. Channel 0 end-of-transfer status. The definitions of beginning and end
                                             ///< of transfer vary with master versus slave and the transfer format (transmit/receive mode,
                                             ///< turbo mode).
                                             ///< 0h = This flag is automatically cleared when the shift register is loaded with the data
                                             ///< from the transmitter register (beginning of transfer).
                                             ///< 1h = This flag is automatically set to one at the end of an SPI transfer.
        uint32_t TXFFE                 :  1; ///< [3] R, reset 0h. Channel 0 FIFO transmit buffer empty status.
                                             ///< 0h = FIFO transmit buffer is not empty.
                                             ///< 1h = FIFO transmit buffer is empty.
        uint32_t TXFFF                 :  1; ///< [4] R, reset 0h. Channel 0 FIFO transmit buffer full status.
                                             ///< 0h = FIFO transmit buffer is not full.
                                             ///< 1h = FIFO transmit buffer is full.
        uint32_t RXFFE                 :  1; ///< [5] R, reset 0h. Channel 0 FIFO receive buffer empty status.
                                             ///< 0h = FIFO receive buffer is not empty.
                                             ///< 1h = FIFO receive buffer is empty.
        uint32_t RXFFF                 :  1; ///< [6] R, reset 0h. Channel 0 FIFO receive buffer full status.
                                             ///< 0h = FIFO receive buffer is not full.
                                             ///< 1h = FIFO receive buffer is full.
        uint32_t                       : 25; ///< [7..31] R, reset 0h. Reserved.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_CHSTAT_reg_t) == 4u);

/// MCSPI_CHCTRL. SPRUH73Q, table 24-20 (channels 1..3 use corresponding tables +5, +10 and +15).
union MCSPI_CHCTRL_reg_t {
    struct {
        uint32_t EN                    :  1; ///< [0] R/W, reset 0h. Channel 0 enable.
                                             ///< 0h = Channel 0 is not active.
                                             ///< 1h = Channel 0 is active.
        uint32_t                       :  7; ///< [1..7] R, reset 0h. Reserved.
        uint32_t EXTCLK                :  8; ///< [8..15] R/W, reset 0h. Clock ratio extension. Used to concatenate with the CLKD bit field
                                             ///< in MCSPI_CH0CONF for clock ratio only when granularity is 1 clock cycle (CLKG bit in
                                             ///< MCSPI_CH0CONF set to 1). Then the maximum value reached is a 4096 clock divider ratio.
                                             ///< 0h = Clock ratio is CLKD + 1
                                             ///< 1h = Clock ratio is CLKD + 1 + 16
                                             ///< FFh = Clock ratio is CLKD + 1 + 4080
        uint32_t                       : 16; ///< [16..31] R, reset 0h. Reserved.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_CHCTRL_reg_t) == 4u);

/// MCSPI_TX. SPRUH73Q, table 24-21 (channels 1..3 use corresponding tables +5, +10 and +15).
union MCSPI_TX_reg_t {
    struct {
        uint32_t TDATA                 : 32; ///< [0..31] R/W, reset 0h. Channel 0 data to transmit.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_TX_reg_t) == 4u);

/// MCSPI_RX. SPRUH73Q, table 24-22 (channels 1..3 use corresponding tables +5, +10 and +15).
union MCSPI_RX_reg_t {
    struct {
        uint32_t RDATA                 : 32; ///< [0..31] R, reset 0h. Channel 0 received data.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_RX_reg_t) == 4u);

/// MCSPI_XFERLEVEL. SPRUH73Q, table 24-38.
union MCSPI_XFERLEVEL_reg_t {
    struct {
        uint32_t AEL                   :  8; ///< [0..7] R/W, reset 0h. Buffer almost empty. Holds the programmable almost empty level
                                             ///< value used to determine almost empty buffer condition. If you want an interrupt or a DMA
                                             ///< write request to be issued during a transmit operation when the data buffer is able to
                                             ///< receive n bytes, then the buffer MCSPI_XFERLEVEL[AEL] must be set with n - 1.
                                             ///< 0h = 1 byte
                                             ///< 1h = 2 bytes
                                             ///< FFh = 256 bytes
        uint32_t AFL                   :  8; ///< [8..15] R/W, reset 0h. Buffer almost full. Holds the programmable almost full level value
                                             ///< used to determine almost full buffer condition. If you want an interrupt or a DMA read
                                             ///< request to be issued during a receive operation when the data buffer holds at least n
                                             ///< bytes, then the buffer MCSPI_XFERLEVEL[AFL] must be set with n - 1.
                                             ///< 0h = 1 byte
                                             ///< 1h = 2 bytes
                                             ///< FFh = 256 bytes
        uint32_t WCNT                  : 16; ///< [16..31] R/W, reset 0h. SPI word counter. Holds the programmable value of the number of
                                             ///< SPI words to be transferred on the channel that is using the FIFO buffer. When the
                                             ///< transfer has started, a read back of this register returns the current SPI word transfer
                                             ///< index.
                                             ///< 0h = Counter not used
                                             ///< 1h = 1 SPI word
                                             ///< FFFEh = 65534 SPI word
                                             ///< FFFFh = 65535 SPI word
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_XFERLEVEL_reg_t) == 4u);

/// MCSPI_DAFTX. SPRUH73Q, table 24-39.
union MCSPI_DAFTX_reg_t {
    struct {
        uint32_t DAFTDATA              : 32; ///< [0..31] R/W, reset 0h. FIFO Data to transmit with DMA 256 bit aligned address. This
                                             ///< register is used only when MCSPI_MODULCTRL[FDAA] is set to 1, and only one of the
                                             ///< MCSPI_CH(i)CONF[FFEW] of enabled channels is set. Without these conditions, any access to
                                             ///< this register will return a null value.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_DAFTX_reg_t) == 4u);

/// MCSPI_DAFRX. SPRUH73Q, table 24-40.
union MCSPI_DAFRX_reg_t {
    struct {
        uint32_t DAFRDATA              : 32; ///< [0..31] R, reset 0h. FIFO Received Data with DMA 256 bit aligned address. This register
                                             ///< is used only when MCSPI_MODULCTRL[FDAA] is set to 1, and only one of the
                                             ///< MCSPI_CH(i)CONF[FFER] of enabled channels is set. Without these conditions, any access to
                                             ///< this register will return a null value.
    } b;
    uint32_t reg;
};
static_assert(sizeof(MCSPI_DAFRX_reg_t) == 4u);

struct AM335x_MCSPI_Channel_Type {
    __RW MCSPI_CHCONF_reg_t CONF;             // (+0x00)
    __R MCSPI_CHSTAT_reg_t STAT;              // (+0x04)
    __RW MCSPI_CHCTRL_reg_t CTRL;             // (+0x08)
    __RW MCSPI_TX_reg_t TX;                   // (+0x0C)
    __R MCSPI_RX_reg_t RX;                    // (+0x10)
};

static_assert(sizeof(AM335x_MCSPI_Channel_Type) == 0x14u, "McSPI channel stride must be 0x14");

static_assert(offsetof(AM335x_MCSPI_Channel_Type, CONF) == 0u);
static_assert(offsetof(AM335x_MCSPI_Channel_Type, STAT) == 4u);
static_assert(offsetof(AM335x_MCSPI_Channel_Type, CTRL) == 8u);
static_assert(offsetof(AM335x_MCSPI_Channel_Type, TX) == 12u);
static_assert(offsetof(AM335x_MCSPI_Channel_Type, RX) == 16u);

struct AM335x_MCSPI_Type {
    __R MCSPI_REVISION_reg_t REVISION;        // (0x000) Table 24-10
    __R uint32_t RESERVED0[67];               // (0x004..0x10C)
    __RW MCSPI_SYSCONFIG_reg_t SYSCONFIG;     // (0x110)
    __R MCSPI_SYSSTATUS_reg_t SYSSTATUS;      // (0x114)
    __RW MCSPI_IRQSTATUS_reg_t IRQSTATUS;     // (0x118)
    __RW MCSPI_IRQENABLE_reg_t IRQENABLE;     // (0x11C)
    __R uint32_t RESERVED3;                   // (0x120)
    __RW MCSPI_SYST_reg_t SYST;               // (0x124)
    __RW MCSPI_MODULCTRL_reg_t MODULCTRL;     // (0x128)
    AM335x_MCSPI_Channel_Type CH[4];          // (0x12C..0x178)
    __RW MCSPI_XFERLEVEL_reg_t XFERLEVEL;     // (0x17C)
    __RW MCSPI_DAFTX_reg_t DAFTX;             // (0x180)
    __R uint32_t RESERVED4[7];                // (0x184..0x19C)
    __R MCSPI_DAFRX_reg_t DAFRX;              // (0x1A0)
};

static_assert(offsetof(AM335x_MCSPI_Type, REVISION) == 0x000u);
static_assert(offsetof(AM335x_MCSPI_Type, SYSCONFIG) == 0x110u);
static_assert(offsetof(AM335x_MCSPI_Type, SYSSTATUS) == 0x114u);
static_assert(offsetof(AM335x_MCSPI_Type, MODULCTRL) == 0x128u);
static_assert(offsetof(AM335x_MCSPI_Type, CH) == 0x12Cu);
static_assert(offsetof(AM335x_MCSPI_Type, XFERLEVEL) == 0x17Cu);
static_assert(offsetof(AM335x_MCSPI_Type, DAFTX) == 0x180u);
static_assert(offsetof(AM335x_MCSPI_Type, DAFRX) == 0x1A0u);

static_assert(offsetof(AM335x_MCSPI_Type, IRQSTATUS) == 0x118u);
static_assert(offsetof(AM335x_MCSPI_Type, IRQENABLE) == 0x11cu);
static_assert(offsetof(AM335x_MCSPI_Type, SYST) == 0x124u);
static_assert(sizeof(AM335x_MCSPI_Type) == 0x1A4u);

namespace trm {
inline constexpr uint32_t kTxRx = 0u;
inline constexpr uint32_t kRxOnly = 1u;
inline constexpr uint32_t kTxOnly = 2u;
}  // namespace trm

namespace sysconfig {
inline constexpr uint32_t kAutoIdle = 1u << 0;
inline constexpr uint32_t kSoftReset = 1u << 1;
inline constexpr uint32_t kNoIdle = 1u << 3;
inline constexpr uint32_t kBothClocksActive = 3u << 8;
}  // namespace sysconfig

namespace sysstatus {
inline constexpr uint32_t kResetDone = 1u << 0;
}  // namespace sysstatus

namespace chstat {
inline constexpr uint32_t kRxs = 1u << 0;
inline constexpr uint32_t kTxs = 1u << 1;
inline constexpr uint32_t kEot = 1u << 2;
}  // namespace chstat

inline AM335x_MCSPI_Type* const AM335x_MCSPI0 =
    reinterpret_cast<AM335x_MCSPI_Type*>(AM335x_MCSPI0_BASE);
inline AM335x_MCSPI_Type* const AM335x_MCSPI1 =
    reinterpret_cast<AM335x_MCSPI_Type*>(AM335x_MCSPI1_BASE);

}  // namespace REGS::MCSPI

#endif  // AM335X_REGS_MCSPI_HPP
