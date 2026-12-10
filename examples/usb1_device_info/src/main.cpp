#include "drivers/touch_sensors/Mpi7002.hpp"
#include "hal/INTC.hpp"
#include "hal/sysTimer.hpp"
#include "log/log.h"
#include "regs/REGS.hpp"

bool init_board() noexcept;

namespace
{
    using namespace REGS::USB;
    using namespace REGS::CONTROL_MODULE;
    using namespace REGS::PRCM;
    using DRIVERS::TOUCH_SENSORS::Mpi7002;

    constexpr char tag[] = "usb1";
    constexpr uint32_t connect_timeout_ms = 15'000;
    constexpr uint32_t attach_debounce_ms = 100;
    constexpr uint32_t host_mode_timeout_ms = 1'000;
    constexpr uint32_t vbus_rise_timeout_ms = 150;
    constexpr uint32_t vbus_fall_timeout_ms = 500;
    constexpr uint32_t vbus_off_delay_ms = 100;
    constexpr uint32_t vbus_recovery_stable_ms = 600;
    constexpr unsigned max_vbus_restarts = 3;
    constexpr uint32_t ep0_timeout_ms = 500;
    constexpr uint8_t vbus_a_valid = 2;
    constexpr uint8_t vbus_valid = 3;
    constexpr uint8_t device_address = 1;
    constexpr uint8_t device_descriptor_size = 18;
    constexpr uint8_t device_descriptor_type = 0x01;
    constexpr uint8_t configuration_descriptor_type = 0x02;
    constexpr uint8_t configuration_header_size = 9;
    constexpr uint16_t configuration_buffer_size = 1024;

    // USB1 wrapper interrupt banks. IRQSTAT0/1 acknowledge with a write of 1.
    constexpr uint32_t irq_ep0 = BIT(0);
    constexpr uint32_t irq_babble = BIT(2);
    constexpr uint32_t irq_connect = BIT(4);
    constexpr uint32_t irq_disconnect = BIT(5);
    constexpr uint32_t irq_vbus_error = BIT(7);
    constexpr uint32_t attach_events = irq_connect | irq_disconnect;
    constexpr uint32_t bus_errors = irq_babble | irq_vbus_error;
    constexpr uint32_t port_events = attach_events | bus_errors;
    constexpr uint32_t irq0_sources = 0xFFFEFFFFu;
    constexpr uint32_t irq1_sources = 0xFFFE03FFu;

    // HOST_CSR0 uses write-zero-to-clear status and write-one command bits.
    constexpr uint16_t rx_ready = BIT(0);
    constexpr uint16_t tx_ready = BIT(1);
    constexpr uint16_t rx_stall = BIT(2);
    constexpr uint16_t setup_packet = BIT(3);
    constexpr uint16_t ep0_error = BIT(4);
    constexpr uint16_t request_packet = BIT(5);
    constexpr uint16_t status_packet = BIT(6);
    constexpr uint16_t nak_timeout = BIT(7);
    constexpr uint16_t disable_ping = BIT(11);
    constexpr uint16_t ep0_errors = rx_stall | ep0_error | nak_timeout;

    enum class Speed : uint8_t { Unknown, High, Full, Low }; // MUSB TYPE0.SPEED encodings.
    enum class Phase { Setup, DataIn, StatusIn, StatusOut };
    enum class Connection { Ready, VbusFault, HostModeTimeout, Failed };

    struct Setup
    {
        uint8_t request_type;
        uint8_t request;
        uint16_t value;
        uint16_t index;
        uint16_t length;
    };

    uint32_t now_ms() noexcept
    {
        return static_cast<uint32_t>(HAL::TIMERS::sys_time.get_ms());
    }

    template <typename Condition>
    bool wait_for(uint32_t timeout_ms, Condition condition) noexcept
    {
        const auto start = now_ms();
        do
        {
            if (condition())
                return true;
        } while (now_ms() - start < timeout_ms);
        return false;
    }

    void delay_ms(uint32_t duration_ms) noexcept
    {
        const auto start = now_ms();
        while (now_ms() - start < duration_ms)
            __asm__ volatile("nop");
    }

    const char* speed_name(Speed speed) noexcept
    {
        switch (speed)
        {
        case Speed::High: return "high-speed";
        case Speed::Full: return "full-speed";
        case Speed::Low: return "low-speed";
        default: return "unknown speed";
        }
    }

    const char* phase_name(Phase phase) noexcept
    {
        switch (phase)
        {
        case Phase::Setup: return "SETUP";
        case Phase::DataIn: return "DATA IN";
        case Phase::StatusIn: return "STATUS IN";
        case Phase::StatusOut: return "STATUS OUT";
        }
        return "?";
    }

    const char* port_error(uint32_t events) noexcept
    {
        if (events & irq_vbus_error)
            return "VBUS error";
        if (events & irq_babble)
            return "bus babble";
        if (events & irq_disconnect)
            return "device disconnected";
        return nullptr;
    }

    class HostPort
    {
        AM335x_USB_WRAP_Type& wrapper = *AM335x_USB1_CTRL;
        AM335x_MUSB_HOST_Type& core = *AM335x_USB1_CORE;

        bool fail(const char* reason) const noexcept
        {
            LOG_E(tag, "%s (IRQ0=%08lX IRQ1=%08lX DEVCTL=%02X POWER=%02X "
                  "DRVVBUS=%u CSR0=%04X MODE=%03lX UTMI=%08lX)",
                  reason, static_cast<unsigned long>(wrapper.IRQSTATRAW0.reg),
                  static_cast<unsigned long>(wrapper.IRQSTATRAW1.reg),
                  unsigned(core.DEVCTL.reg), unsigned(core.POWER.reg),
                  unsigned(wrapper.STAT.b.DRVVBUS), unsigned(core.EP0.CSR0.reg),
                  static_cast<unsigned long>(wrapper.MODE.reg),
                  static_cast<unsigned long>(wrapper.UTMI.reg));
            return false;
        }

        bool phase_error(Phase phase, const char* reason) const noexcept
        {
            LOG_E(tag, "EP0 %s: %s", phase_name(phase), reason);
            return fail("EP0 transfer failed");
        }

        bool stable_bus(uint32_t duration_ms) const noexcept
        {
            return !wait_for(duration_ms, [&] {
                return (wrapper.IRQSTAT1.reg & (bus_errors | irq_disconnect)) != 0;
            });
        }

        Connection check_startup_events(uint32_t events) const noexcept
        {
            if (events & irq_vbus_error)
                return Connection::VbusFault;
            if (const char* reason = port_error(events))
            {
                fail(reason);
                return Connection::Failed;
            }
            return Connection::Ready;
        }

        bool vbus_is_valid(const MUSB_DEVCTL_reg_t& device) const noexcept
        {
            return device.b.SESSION && device.b.VBUS == vbus_valid && wrapper.STAT.b.DRVVBUS;
        }

        Connection wait_attach(Connection restart_cause, uint32_t vbus_valid_at) noexcept
        {
            const bool scan_live_state = restart_cause != Connection::Ready;
            const bool settle_vbus = restart_cause == Connection::VbusFault;
            bool connected_by_event = false;
            bool wait_for_idle = false;
            bool power_lost = false;
            Speed line_speed = Speed::Unknown;
            uint32_t attached_at = 0;
            const bool done = wait_for(connect_timeout_ms, [&] {
                const uint32_t events = wrapper.IRQSTATRAW1.reg;
                if (events & bus_errors)
                    return true;

                MUSB_DEVCTL_reg_t device{};
                device.reg = core.DEVCTL.reg;
                if (settle_vbus && !vbus_is_valid(device))
                {
                    power_lost = true;
                    return true;
                }
                const uint32_t changes = events & attach_events;
                if (changes)
                {
                    wrapper.IRQSTAT1.reg = changes;
                    // Both edges can be latched during cable bounce. Use the live line state then.
                    connected_by_event = changes == irq_connect ||
                        (changes == attach_events && (device.b.FSDEV || device.b.LSDEV));
                    wait_for_idle = !connected_by_event;
                    line_speed = Speed::Unknown;
                    attached_at = now_ms();
                }

                if (scan_live_state && !connected_by_event)
                {
                    // A device can already be detected when the session restarts, with no
                    // CONNECT edge available. Only sample the speed flags in a powered Host session.
                    const bool valid_host = device.b.HOSTMODE && !device.b.BDEVICE &&
                        vbus_is_valid(device);
                    const auto detected = valid_host && (device.b.FSDEV != device.b.LSDEV) ?
                        (device.b.LSDEV ? Speed::Low : Speed::Full) : Speed::Unknown;
                    // Following an explicit DISCONNECT, require idle before trusting speed flags.
                    if (detected == Speed::Unknown)
                        wait_for_idle = false;
                    const auto candidate = wait_for_idle ? Speed::Unknown : detected;
                    if (candidate != line_speed)
                    {
                        line_speed = candidate;
                        attached_at = now_ms();
                    }
                }

                if (!connected_by_event && line_speed == Speed::Unknown)
                    return false;
                const auto now = now_ms();
                return now - attached_at >= attach_debounce_ms &&
                    (!settle_vbus || now - vbus_valid_at >= vbus_recovery_stable_ms);
            });
            const auto status = check_startup_events(wrapper.IRQSTATRAW1.reg & bus_errors);
            if (status != Connection::Ready)
                return status;
            if (power_lost)
                return Connection::VbusFault;
            if (!done)
            {
                fail("USB1 attach timeout (15 s)");
                return Connection::Failed;
            }
            if (!connected_by_event)
                LOG_I(tag, "USB1 attach confirmed by stable DEVCTL=%02X after session restart",
                      unsigned(core.DEVCTL.reg));
            if (settle_vbus)
                LOG_I(tag, "USB1 VBUS stable for %lu ms after recovery",
                      static_cast<unsigned long>(vbus_recovery_stable_ms));
            return Connection::Ready;
        }

        bool wait_ep0(Phase phase, uint16_t command) noexcept
        {
            wrapper.IRQSTAT0.reg = irq_ep0;
            core.EP0.CSR0.reg = static_cast<uint16_t>(command | ep0_errors);

            uint32_t bus{};
            const bool completed = wait_for(ep0_timeout_ms, [&] {
                bus = wrapper.IRQSTAT1.reg & (bus_errors | irq_disconnect);
                return bus || (core.EP0.CSR0.reg & ep0_errors) || (wrapper.IRQSTAT0.reg & irq_ep0);
            });
            // Read CSR0 after the wrapper event as well, in case it arrived after the first read.
            const uint16_t csr = core.EP0.CSR0.reg;
            if (const char* reason = port_error(bus | wrapper.IRQSTAT1.reg))
                return phase_error(phase, reason);
            if (csr & rx_stall)
                return phase_error(phase, "STALL");
            if (csr & ep0_error)
                return phase_error(phase, "controller transaction error");
            if (csr & nak_timeout)
                return phase_error(phase, "NAK limit reached");
            if (!completed)
                return phase_error(phase, "500 ms timeout");

            if ((phase == Phase::DataIn && !(csr & rx_ready)) ||
                (phase == Phase::StatusIn && !(csr & rx_ready) && (csr & request_packet)) ||
                ((phase == Phase::Setup || phase == Phase::StatusOut) && (csr & tx_ready)))
                return phase_error(phase, "unexpected CSR0 state");
            wrapper.IRQSTAT0.reg = irq_ep0;
            return true;
        }

        bool send_setup(const Setup& setup) noexcept
        {
            // Write precisely eight bytes. The address of the FIFO port stays fixed.
            const uint8_t packet[]{
                setup.request_type, setup.request,
                uint8_t(setup.value), uint8_t(setup.value >> 8),
                uint8_t(setup.index), uint8_t(setup.index >> 8),
                uint8_t(setup.length), uint8_t(setup.length >> 8)
            };
            for (auto byte : packet)
                core.FIFO[0].reg8 = byte;
            return wait_ep0(Phase::Setup, setup_packet | tx_ready);
        }

    public:
        bool start() noexcept
        {
            HAL::INTC::mask_interrupt(REGS::INTC::USB1);
            // The BSP bootloader and Ozone DDR script lock PER DPLL at 960 MHz.
            // Keep its dedicated USB PHY output running throughout the probe.
            auto& wkup = *AM335x_CM_WKUP;
            CLKDCOLDO_DPLL_PER_reg_t phy_clock{};
            phy_clock.reg = wkup.CLKDCOLDO_DPLL_PER.reg;
            phy_clock.b.DPLL_CLKDCOLDO_PWDN = 0;
            phy_clock.b.DPLL_CLKDCOLDO_GATE_CTRL = 1;
            wkup.CLKDCOLDO_DPLL_PER.reg = phy_clock.reg;
            if (!wait_for(100, [&] {
                    return wkup.IDLEST_DPLL_PER.b.ST_DPLL_CLK &&
                        wkup.CLKDCOLDO_DPLL_PER.b.ST_DPLL_CLKDCOLDO;
                }))
            {
                LOG_E(tag, "USB PHY clock timeout (DPLL=%08lX CLKDCOLDO=%08lX)",
                      static_cast<unsigned long>(wkup.IDLEST_DPLL_PER.reg),
                      static_cast<unsigned long>(wkup.CLKDCOLDO_DPLL_PER.reg));
                return false;
            }
            auto& clock = AM335x_CM_PER->USB0_CLKCTRL; // Shared USBSS clock.
            clock.b.MODULEMODE = MODULEMODE_ENABLE;
            if (!wait_for(100, [&] { return clock.b.IDLEST == IDLEST_FUNC; }))
            {
                LOG_E(tag, "USBSS clock timeout (CLKCTRL=%08lX)",
                      static_cast<unsigned long>(clock.reg));
                return false;
            }

            USBSS_SYSCONFIG_reg_t sysconfig{};
            sysconfig.reg = AM335x_USBSS->SYSCONFIG.reg;
            sysconfig.b.SOFT_RESET = 0;
            sysconfig.b.IDLEMODE = 1; // No-idle during bring-up.
            sysconfig.b.STANDBY_MODE = 1;
            sysconfig.b.PHY1_UTMI_EN_N = 0;
            sysconfig.b.USB1_OCP_EN_N = 0;
            AM335x_USBSS->SYSCONFIG.reg = sysconfig.reg;

            auto& control = *AM335x_CONTROL_MODULE;
            conf_module_pin_reg_t pad{};
            pad.b.mode = PINMODE_0; // USB1_DRVVBUS to the board's VBUS switch.
            pad.b.puden = PULL_DISABLED;
            control.conf_usb1_drvvbus.reg = pad.reg;

            // TRM 9.3.1.22 requires 0x3C in the top byte on every write.
            usb_ctrl1_reg_t phy{};
            phy.reg = (control.usb_ctrl1.reg & 0x00FFFFFFu) | 0x3C000000u;
            phy.b.cm_pwrdn = 0;
            phy.b.otg_pwrdn = 0;
            phy.b.gpiomode = 0;
            phy.b.otgvdet_en = 1;
            phy.b.otgsessenden = 1;
            control.usb_ctrl1.reg = phy.reg;
            delay_ms(2); // Allow the PHY clock to start before the wrapper reset.
            return reset_and_start_session();
        }

    private:
        bool reset_and_start_session() noexcept
        {
            USB_WRAP_CTRL_reg_t reset{};
            reset.b.SOFT_RESET_ISOLATION = 1;
            reset.b.SOFT_RESET = 1;
            wrapper.CTRL.reg = reset.reg;
            if (!wait_for(100, [&] {
                    USB_WRAP_CTRL_reg_t ctrl{};
                    ctrl.reg = wrapper.CTRL.reg;
                    return !ctrl.b.SOFT_RESET && !ctrl.b.SOFT_RESET_ISOLATION;
                }))
            {
                LOG_E(tag, "USB1 wrapper reset timeout (CTRL=%08lX)",
                      static_cast<unsigned long>(wrapper.CTRL.reg));
                return false;
            }

            USB_WRAP_MODE_reg_t mode{};
            mode.b.IDDIG_MUX = 1;
            mode.b.IDDIG = 0; // Force the A-role before starting the session.
            wrapper.MODE.reg = mode.reg;
            USB_WRAP_UTMI_reg_t utmi{};
            utmi.reg = wrapper.UTMI.reg;
            utmi.b.OTGDISABLE = 0; // Required by the AM335x MUSB integration in Host mode.
            utmi.b.VBUSVLDEXTSEL = 0; // Sample the BBB VBUS sense input.
            wrapper.UTMI.reg = utmi.reg;

            wrapper.IRQENABLECLR0.reg = irq0_sources;
            wrapper.IRQENABLECLR1.reg = irq1_sources;
            wrapper.IRQSTAT0.reg = irq0_sources;
            wrapper.IRQSTAT1.reg = irq1_sources;
            core.INTRTXE.reg = irq_ep0;
            core.INTRRXE.reg = 0;
            core.INTRUSBE.reg = port_events;
            wrapper.IRQENABLESET0.reg = irq_ep0;
            wrapper.IRQENABLESET1.reg = port_events;
            // AINTC keeps USBINT1 masked. Poll raw bus events during startup.
            MUSB_POWER_reg_t power{};
            power.b.HSENABLE = 1;
            core.POWER.reg = power.reg;
            core.TARGET0.TXFUNCADDR.reg = 0;
            core.TARGET0.TXHUBADDR.reg = 0;
            core.TARGET0.TXHUBPORT.reg = 0;
            core.EP0.NAKLIMIT0.reg = 0; // The software timeout applies at every speed.

            MUSB_DEVCTL_reg_t session{};
            session.b.SESSION = 1;
            core.DEVCTL.reg = session.reg;
            return true;
        }

        Connection wait_for_connection(Connection restart_cause) noexcept
        {
            LOG_I(tag, "USB1 Host session started (USBSS=%08lX WRAP=%08lX MODE=%03lX)",
                  static_cast<unsigned long>(AM335x_USBSS->REVREG.reg),
                  static_cast<unsigned long>(wrapper.REV.reg),
                  static_cast<unsigned long>(wrapper.MODE.reg));
            const bool vbus_responded = wait_for(vbus_rise_timeout_ms, [&] {
                return (wrapper.IRQSTATRAW1.reg & bus_errors) ||
                    (wrapper.STAT.b.DRVVBUS && core.DEVCTL.b.VBUS == vbus_valid);
            });
            const auto startup = check_startup_events(wrapper.IRQSTATRAW1.reg & bus_errors);
            if (startup != Connection::Ready)
                return startup;
            if (!vbus_responded)
            {
                fail("USB1 VBUS did not reach valid state");
                return Connection::Failed;
            }
            const auto vbus_valid_at = now_ms();
            LOG_I(tag, "VBUS valid, DRVVBUS=%u; waiting for attach (15 s)",
                  unsigned(wrapper.STAT.b.DRVVBUS));
            const auto attach = wait_attach(restart_cause, vbus_valid_at);
            if (attach != Connection::Ready)
                return attach;

            // CONNECT may be latched before the sampled role is ready for bus reset.
            constexpr uint32_t failure_events = bus_errors | irq_disconnect;
            wait_for(host_mode_timeout_ms, [&] {
                MUSB_DEVCTL_reg_t state{};
                state.reg = core.DEVCTL.reg;
                return state.b.HOSTMODE || !vbus_is_valid(state) ||
                    (wrapper.IRQSTATRAW1.reg & failure_events);
            });
            const auto host = check_startup_events(wrapper.IRQSTATRAW1.reg & failure_events);
            if (host != Connection::Ready)
                return host;
            MUSB_DEVCTL_reg_t state{};
            state.reg = core.DEVCTL.reg;
            if (!vbus_is_valid(state))
                return Connection::VbusFault;
            return state.b.HOSTMODE ? Connection::Ready : Connection::HostModeTimeout;
        }

        bool vbus_is_off() const noexcept
        {
            return !wrapper.STAT.b.DRVVBUS && core.DEVCTL.b.VBUS < vbus_a_valid;
        }

        bool restart_session(const char* reason, unsigned attempt, unsigned limit) noexcept
        {
            LOG_W(tag, "%s (DEVCTL=%02X IRQ1=%08lX DRVVBUS=%u), restarting session %u/%u",
                  reason, unsigned(core.DEVCTL.reg),
                  static_cast<unsigned long>(wrapper.IRQSTATRAW1.reg),
                  unsigned(wrapper.STAT.b.DRVVBUS), attempt, limit);
            stop();
            if (!wait_for(vbus_fall_timeout_ms, [&] { return vbus_is_off(); }))
                return fail("USB1 VBUS did not fall before session restart");
            delay_ms(vbus_off_delay_ms);
            if (!vbus_is_off())
                return fail("USB1 VBUS rose with the session stopped");
            return reset_and_start_session();
        }

        Connection reset_bus() noexcept
        {
            MUSB_POWER_reg_t power{};
            power.reg = core.POWER.reg;
            power.b.RESET = 1;
            core.POWER.reg = power.reg;
            const bool reset_complete = stable_bus(50);
            power.b.RESET = 0;
            core.POWER.reg = power.reg;
            if (!reset_complete || !stable_bus(20))
            {
                if (wrapper.IRQSTATRAW1.reg & irq_vbus_error)
                    return Connection::VbusFault;
                fail("USB1 bus event during reset/recovery");
                return Connection::Failed;
            }

            MUSB_DEVCTL_reg_t devctl{};
            devctl.reg = core.DEVCTL.reg;
            if (!vbus_is_valid(devctl))
                return Connection::VbusFault;
            if (!devctl.b.HOSTMODE)
            {
                fail("USB1 lost HOSTMODE during reset/recovery");
                return Connection::Failed;
            }
            const Speed speed = core.POWER.b.HSMODE ? Speed::High :
                devctl.b.LSDEV ? Speed::Low : devctl.b.FSDEV ? Speed::Full : Speed::Unknown;
            if (speed == Speed::Unknown)
            {
                fail("USB1 could not determine device speed");
                return Connection::Failed;
            }
            MUSB_TYPE0_reg_t type{};
            type.b.SPEED = static_cast<uint8_t>(speed);
            core.EP0.TYPE0.reg = type.reg;
            LOG_I(tag, "Device attached, reset complete, %s (DEVCTL=%02X POWER=%02X)",
                  speed_name(speed), unsigned(devctl.reg), unsigned(core.POWER.reg));
            return Connection::Ready;
        }

    public:
        void stop() noexcept
        {
            core.DEVCTL.reg = 0;
            wrapper.IRQENABLECLR0.reg = irq_ep0;
            wrapper.IRQENABLECLR1.reg = port_events;
        }

        bool connect() noexcept
        {
            auto restart_cause = Connection::Ready;
            unsigned vbus_restarts = 0;
            for (;;)
            {
                auto outcome = wait_for_connection(restart_cause);
                if (outcome == Connection::Ready)
                    outcome = reset_bus();
                if (outcome == Connection::Ready)
                    return true;
                if (outcome == Connection::Failed)
                    return false;
                if (outcome == Connection::VbusFault)
                {
                    if (vbus_restarts == max_vbus_restarts)
                        return fail("USB1 VBUS fault; recovery attempts exhausted");
                    ++vbus_restarts;
                    if (!restart_session("USB1 VBUS fault before EP0", vbus_restarts,
                                         max_vbus_restarts))
                        return false;
                }
                else
                {
                    if (restart_cause != Connection::Ready)
                        return fail("USB1 HOSTMODE timeout after session restart");
                    if (!restart_session("USB1 HOSTMODE timeout", 1, 1))
                        return false;
                }
                restart_cause = outcome;
            }
        }

        bool valid_max_packet(uint8_t size) const noexcept
        {
            switch (static_cast<Speed>(core.EP0.TYPE0.b.SPEED))
            {
            case Speed::High: return size == 64;
            case Speed::Low: return size == 8;
            case Speed::Full: return size == 8 || size == 16 || size == 32 || size == 64;
            default: return false;
            }
        }

        // A standard device-recipient GET_DESCRIPTOR request with an IN data stage.
        bool read_descriptor(uint8_t type, uint8_t index, uint8_t* data,
                             uint16_t length, uint8_t max_packet) noexcept
        {
            const Setup request{0x80, 0x06, uint16_t((unsigned(type) << 8) | index), 0, length};
            if (!send_setup(request))
                return false;

            size_t received = 0;
            while (received < length)
            {
                // The command clears RXPKTRDY for the previous packet after its FIFO is drained.
                if (!wait_ep0(Phase::DataIn, request_packet))
                    return false;
                const size_t count = core.EP0.COUNT0.b.COUNT;
                if (count > max_packet || count > length - received)
                    return phase_error(Phase::DataIn, "packet length exceeds request or EP0 limit");
                for (size_t i = 0; i < count; ++i)
                    data[received++] = core.FIFO[0].reg8;
                if (count < max_packet)
                    break;
            }

            if (!wait_ep0(Phase::StatusOut, status_packet | tx_ready | disable_ping))
                return false;
            core.EP0.CSR0.reg = 0;
            if (received != length)
            {
                LOG_E(tag, "GET_DESCRIPTOR(type=%02X index=%u): expected %u bytes, got %u",
                      unsigned(type), unsigned(index), unsigned(length), unsigned(received));
                return false;
            }
            return true;
        }

        bool set_address() noexcept
        {
            constexpr Setup request{0x00, 0x05, device_address, 0, 0};
            if (!send_setup(request) ||
                !wait_ep0(Phase::StatusIn, status_packet | request_packet | disable_ping))
                return false;
            if ((core.EP0.CSR0.reg & rx_ready) && core.EP0.COUNT0.b.COUNT != 0)
                return phase_error(Phase::StatusIn, "SET_ADDRESS status was not zero length");
            core.EP0.CSR0.reg = 0;
            if (!stable_bus(3)) // Address recovery before the next SETUP.
                return fail("USB1 bus event after SET_ADDRESS");
            core.TARGET0.TXFUNCADDR.reg = device_address; // EP0 uses this for both directions.
            return true;
        }
    };

    unsigned little_endian_word(const uint8_t* data) noexcept
    {
        return unsigned(data[0]) | (unsigned(data[1]) << 8);
    }

    void log_hid_interrupt_in(const Mpi7002::HidInterruptIn& endpoint) noexcept
    {
        LOG_I(tag, "MPI7002 HID bInterfaceNumber=%u bAlternateSetting=%u subclass=%02X protocol=%02X "
              "reportDescriptorLength=%u", unsigned(endpoint.interface_number),
              unsigned(endpoint.alternate_setting), unsigned(endpoint.subclass),
              unsigned(endpoint.protocol), unsigned(endpoint.report_descriptor_length));
        LOG_I(tag, "MPI7002 Interrupt IN bEndpointAddress=0x%02X wMaxPacketSize=0x%04X bInterval=%u",
              unsigned(endpoint.endpoint_address), unsigned(endpoint.max_packet_size),
              unsigned(endpoint.interval));
    }

    bool read_touch_configuration(HostPort& host, uint8_t max_packet) noexcept
    {
        constexpr uint8_t configuration_index = 0; // MPI7002 advertises one configuration.
        uint8_t header[configuration_header_size];
        LOG_I(tag, "GET_DESCRIPTOR(Configuration) index=%u length=%u",
              unsigned(configuration_index), unsigned(sizeof(header)));
        if (!host.read_descriptor(configuration_descriptor_type, configuration_index, header,
                                  sizeof(header), max_packet))
            return false;

        const auto total = little_endian_word(header + 2);
        if (header[0] != sizeof(header) || header[1] != configuration_descriptor_type ||
            total < sizeof(header) || total > configuration_buffer_size)
        {
            LOG_E(tag, "Invalid Configuration header (bLength=%u type=%02X wTotalLength=%u cap=%u)",
                  unsigned(header[0]), unsigned(header[1]), total, unsigned(configuration_buffer_size));
            return false;
        }

        uint8_t configuration[configuration_buffer_size];
        LOG_I(tag, "GET_DESCRIPTOR(Configuration) index=%u length=%u", unsigned(configuration_index), total);
        if (!host.read_descriptor(configuration_descriptor_type, configuration_index, configuration,
                                  static_cast<uint16_t>(total), max_packet))
            return false;
        for (size_t i = 0; i < sizeof(header); ++i)
        {
            if (configuration[i] != header[i])
            {
                LOG_E(tag, "Configuration header changed between reads at byte %u", unsigned(i));
                return false;
            }
        }
        LOG_I(tag, "Configuration Descriptor: wTotalLength=%u bNumInterfaces=%u bConfigurationValue=%u",
              total, unsigned(header[4]), unsigned(header[5]));
        switch (Mpi7002::scan_configuration(configuration, total, log_hid_interrupt_in))
        {
        case Mpi7002::ConfigurationStatus::Found:
            LOG_I(tag, "MPI7002 Configuration Descriptor OK");
            return true;
        case Mpi7002::ConfigurationStatus::NoHidInterruptIn:
            LOG_E(tag, "MPI7002 configuration has no HID Interrupt IN with a Report Descriptor");
            return false;
        case Mpi7002::ConfigurationStatus::Malformed:
            LOG_E(tag, "MPI7002 Configuration Descriptor is malformed");
            return false;
        }
        return false;
    }

    bool probe(HostPort& host) noexcept
    {
        if (!host.connect())
            return false;
        uint8_t prefix[8]{};
        LOG_I(tag, "GET_DESCRIPTOR(Device, 8) at address 0");
        if (!host.read_descriptor(device_descriptor_type, 0, prefix, sizeof(prefix), sizeof(prefix)))
            return false;
        if (prefix[0] != device_descriptor_size || prefix[1] != device_descriptor_type ||
            !host.valid_max_packet(prefix[7]))
        {
            LOG_E(tag, "Invalid device descriptor prefix (length=%u type=%u bMaxPacketSize0=%u)",
                  unsigned(prefix[0]), unsigned(prefix[1]), unsigned(prefix[7]));
            return false;
        }

        LOG_I(tag, "EP0 bMaxPacketSize0=%u; SET_ADDRESS(%u)", unsigned(prefix[7]),
              unsigned(device_address));
        if (!host.set_address())
            return false;
        uint8_t descriptor[device_descriptor_size]{};
        LOG_I(tag, "GET_DESCRIPTOR(Device, 18) at address %u", unsigned(device_address));
        if (!host.read_descriptor(device_descriptor_type, 0, descriptor, sizeof(descriptor), prefix[7]))
            return false;

        for (size_t i = 0; i < sizeof(prefix); ++i)
        {
            if (descriptor[i] != prefix[i])
            {
                LOG_E(tag, "Device descriptor changed after SET_ADDRESS at byte %u", unsigned(i));
                return false;
            }
        }
        const auto vid = little_endian_word(descriptor + 8);
        const auto pid = little_endian_word(descriptor + 10);
        LOG_I(tag, "Device descriptor: VID:PID=%04X:%04X bcdUSB=%04X bNumConfigurations=%u",
              vid, pid, little_endian_word(descriptor + 2), unsigned(descriptor[17]));

        constexpr char hex[] = "0123456789ABCDEF";
        char dump[3 * device_descriptor_size]{};
        for (size_t i = 0; i < sizeof(descriptor); ++i)
        {
            const auto byte = descriptor[i];
            dump[i * 3] = hex[byte >> 4];
            dump[i * 3 + 1] = hex[byte & 15u];
            if (i + 1 < sizeof(descriptor))
                dump[i * 3 + 2] = ' ';
        }
        LOG_I(tag, "Device descriptor raw: %s", dump);

        if (vid != Mpi7002::vendor_id || pid != Mpi7002::product_id)
        {
            LOG_W(tag, "EP0 works; expected MPI7002 touch 0483:5750");
            return false;
        }
        LOG_I(tag, "MPI7002 touch 0483:5750: EP0 probe OK");
        if (descriptor[17] == 0)
        {
            LOG_E(tag, "MPI7002 device advertises no configurations");
            return false;
        }
        return read_touch_configuration(host, prefix[7]);
    }
}

int main()
{
    if (!init_board())
        return 1;
    LOG_I(tag, "BBB USB1 Device Info (Host PIO, RTT + UART0)");
    HostPort host;
    if (!host.start())
        return 1;
    if (probe(host))
        return 0; // Leave the successful Host session powered.
    host.stop();
    return 1;
}
