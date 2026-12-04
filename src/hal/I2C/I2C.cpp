#include "I2C.hpp"
#include "hal/INTC.hpp"

namespace HAL::I2C
{
    void i2c0_interrupt_handler(void*) noexcept;
    void i2c1_interrupt_handler(void*) noexcept;
    void i2c2_interrupt_handler(void*) noexcept;

    namespace
    {
        using namespace REGS::I2C;

        struct Controller
        {
            uintptr_t base;
            REGS::INTC::e_INT_ID irq;
            INTC::isr_handler_t handler;
        };

        constexpr Controller controllers[] = {
            {AM335x_I2C_0_BASE, REGS::INTC::I2C0INT, i2c0_interrupt_handler},
            {AM335x_I2C_1_BASE, REGS::INTC::I2C1INT, i2c1_interrupt_handler},
            {AM335x_I2C_2_BASE, REGS::INTC::I2C2INT, i2c2_interrupt_handler}
        };
        constexpr unsigned controller_count = sizeof(controllers) / sizeof(controllers[0]);
        Master* owners[controller_count]{};

        // XRDY and ARDY drive TX progress. XUDF is read-only and can remain
        // set at phase completion, so use it to diagnose failed transfers.
        constexpr uint32_t errors = irq::AL | irq::NACK | irq::AERR | irq::ROVR;
        constexpr uint32_t transfer_events = errors | irq::ARDY | irq::XRDY | irq::RRDY | irq::XDR | irq::RDR;
        constexpr uint32_t clear_fifos = BUF_TXFIFO_CLR | BUF_RXFIFO_CLR;
        constexpr uint32_t idle_lines = SYSTEST_SDA_I_FUNC | SYSTEST_SCL_I_FUNC;
        constexpr uint32_t wait_limit = 100'000;
        constexpr uint32_t irq_mask = 1u << 7;

        unsigned instance_for(uintptr_t base) noexcept
        {
            for (unsigned instance = 0; instance < controller_count; ++instance)
            {
                if (controllers[instance].base == base)
                    return instance;
            }
            return controller_count;
        }

        class IrqGuard
        {
        public:
            IrqGuard() noexcept : m_previous(INTC::sys_disable())
            {
                __asm__ volatile("" ::: "memory");
            }

            ~IrqGuard() noexcept
            {
                __asm__ volatile("" ::: "memory");
                INTC::sys_enable(m_previous);
            }

        private:
            uint8_t m_previous;
        };

        Status error_status(uint32_t flags) noexcept
        {
            if (flags & irq::AL)
                return Status::ArbitrationLost;
            if (flags & irq::NACK)
                return Status::Nack;
            if (flags & irq::AERR)
                return Status::AccessError;
            return Status::ReceiveOverrun;
        }
    }

    Master::Master(uintptr_t base) noexcept
        : m_regs(reinterpret_cast<REGS::I2C::AM335x_I2C_Type*>(base)),
          m_instance(instance_for(base))
    {
    }

    Master::~Master() noexcept
    {
        if (m_instance == controller_count || owners[m_instance] != this)
            return;

        const IrqGuard guard;
        INTC::mask_interrupt(controllers[m_instance].irq);
        m_regs->I2C_IRQENABLE_CLR.reg = REGS::I2C::irq::EVENTS;
        m_regs->I2C_CON.reg = 0;
        INTC::unregister_handler(controllers[m_instance].irq);
        owners[m_instance] = nullptr;
    }

    Status Master::init(Speed speed, unsigned fifo_threshold) noexcept
    {
        if (fifo_threshold == 0 || fifo_threshold > 4 || m_instance == controller_count || (speed != Speed::Standard && speed != Speed::Fast))
            return Status::InvalidArgument;

        {
            const IrqGuard guard;
            if ((owners[m_instance] && owners[m_instance] != this) || m_phase != Phase::Idle)
                return Status::InUse;
            owners[m_instance] = this;
            m_initialized = false;
            INTC::mask_interrupt(controllers[m_instance].irq);
        }

        using namespace REGS::PRCM;
        volatile CM_CLKCTRL_reg_t* const clocks[] = {&AM335x_CM_WKUP->I2C0_CLKCTRL, &AM335x_CM_PER->I2C1_CLKCTRL,
                          &AM335x_CM_PER->I2C2_CLKCTRL};
        auto& clock = *clocks[m_instance];
        clock.b.MODULEMODE = MODULEMODE_ENABLE;
        for (uint32_t retry = 0; clock.b.IDLEST != IDLEST_FUNC; ++retry)
        {
            if (retry == wait_limit)
            {
                owners[m_instance] = nullptr;
                return Status::ClockTimeout;
            }
        }

        m_speed = speed;
        m_threshold = fifo_threshold;
        if (!reset_controller())
        {
            owners[m_instance] = nullptr;
            return Status::ResetTimeout;
        }

        const auto& controller = controllers[m_instance];
        INTC::register_handler(controller.irq, controller.handler);
        INTC::priority_set(controller.irq, 32);
        m_result = {Status::Ok};
        m_initialized = true;
        INTC::unmask_interrupt(controller.irq);
        return Status::Ok;
    }

    bool Master::reset_controller() noexcept
    {
        using namespace REGS::I2C;
        auto& regs = *m_regs;
        regs.I2C_IRQENABLE_CLR.reg = irq::EVENTS;
        regs.I2C_CON.reg = 0;
        regs.I2C_SYSC.reg = SYSC_SRST;
        // The AM335x I2C module must be enabled for its soft reset to complete.
        regs.I2C_CON.reg = con::EN;
        for (uint32_t retry = 0; regs.I2C_SYSS.b.RDONE == 0; ++retry)
        {
            if (retry == wait_limit)
            {
                regs.I2C_CON.reg = 0;
                return false;
            }
        }

        regs.I2C_CON.reg = 0;
        regs.I2C_SYSC.reg = SYSC_NOIDLE;
        // 48 MHz / (PSC + 1) = 12 MHz, then tLOW=(SCLL+7)/12MHz,
        // tHIGH=(SCLH+5)/12MHz. Fast mode uses 17 low and 13 high ticks.
        regs.I2C_PSC.reg = 3;
        regs.I2C_SCLL.reg = (m_speed == Speed::Fast ? 17u : 60u) - 7u;
        regs.I2C_SCLH.reg = (m_speed == Speed::Fast ? 13u : 60u) - 5u;
        regs.I2C_CON.reg = con::EN;
        regs.I2C_IRQENABLE_CLR.reg = irq::EVENTS;
        regs.I2C_IRQSTATUS.reg = irq::W1C;
        return true;
    }

    Status Master::start(uint8_t address, const uint8_t* tx, size_t tx_len,
                         uint8_t* rx, size_t rx_len,
                         uint32_t now_ms, uint32_t timeout_ms) noexcept
    {
        if (address < 0x08 || address > 0x77 || (tx_len == 0 && rx_len == 0) ||
            (tx_len != 0 && tx == nullptr) || (rx_len != 0 && rx == nullptr) ||
            tx_len > 0xFFFFu || rx_len > 0xFFFFu || timeout_ms == 0)
            return Status::InvalidArgument;

        const IrqGuard guard;
        if (!m_initialized)
            return Status::NotInitialized;
        if (m_phase != Phase::Idle)
            return Status::InUse;
        using namespace REGS::I2C;
        const auto raw = m_regs->I2C_IRQSTATUS_RAW.reg;
        if ((raw & irq::BB) || (m_regs->I2C_SYSTEST.reg & idle_lines) != idle_lines)
            return Status::BusBusy;

        m_tx = tx;
        m_rx = rx;
        m_tx_remaining = tx_len;
        m_rx_remaining = rx_len;
        m_started_at = now_ms;
        m_timeout_ms = timeout_ms;
        m_result = {Status::Pending};
        m_regs->I2C_SA.reg = address;
        start_phase(tx_len != 0 ? Phase::Transmit : Phase::Receive);
        return Status::Pending;
    }

    void Master::start_phase(Phase phase) noexcept
    {
        using namespace REGS::I2C;
        auto& regs = *m_regs;
        const bool transmit = phase == Phase::Transmit;
        const bool with_stop = !transmit || m_rx_remaining == 0;
        m_phase = phase;
        regs.I2C_IRQENABLE_CLR.reg = transfer_events;
        m_rx_ardy = false;
        I2C_BUF_reg_t buffer{};
        buffer.reg = clear_fifos;
        buffer.b.TXTRSH = m_threshold - 1;
        buffer.b.RXTRSH = m_threshold - 1;
        regs.I2C_BUF.reg = buffer.reg;
        regs.I2C_IRQSTATUS.reg = irq::W1C;
        const auto length = transmit ? m_tx_remaining : m_rx_remaining;
        regs.I2C_CNT.reg = length;
        uint32_t enabled = errors | irq::ARDY | (transmit ? irq::XRDY : irq::RRDY);
        if (length % m_threshold)
            enabled |= transmit ? irq::XDR : irq::RDR;
        regs.I2C_IRQENABLE_SET.reg = enabled;
        regs.I2C_CON.reg = con::EN | con::MST | con::STT |
                       (transmit ? con::TRX : 0u) | (with_stop ? con::STP : 0u);
    }

    void Master::finish_phase(Status status, Phase phase) noexcept
    {
        using namespace REGS::I2C;
        m_regs->I2C_IRQENABLE_CLR.reg = transfer_events;
        m_regs->I2C_IRQSTATUS.reg = irq::W1C;
        m_result.status = status;
        m_phase = phase;
    }

    void Master::on_interrupt() noexcept
    {
        using namespace REGS::I2C;
        auto& regs = *m_regs;
        const uint32_t flags = regs.I2C_IRQSTATUS.reg & transfer_events;
        if (flags == 0 || (m_phase != Phase::Transmit && m_phase != Phase::Receive))
            return;

        if (flags & errors)
        {
            m_result.irq_status = regs.I2C_IRQSTATUS_RAW.reg | flags;
            const Status status = error_status(flags);
            if (status == Status::ArbitrationLost)
            {
                // The other master owns the bus. Do not request a STOP.
                finish_phase(status, Phase::Idle);
                return;
            }
            if (status == Status::Nack)
            {
                const uint32_t control = regs.I2C_CON.reg;
                if (control & con::MST)
                    regs.I2C_CON.reg = (control & ~con::STT) | con::STP;
                finish_phase(status, Phase::Stop);
                return;
            }
            finish_phase(status, Phase::Recover);
            return;
        }

        if (m_phase == Phase::Receive && (flags & (irq::RRDY | irq::RDR)))
        {
            const auto event = (flags & irq::RDR) ? irq::RDR : irq::RRDY;
            const unsigned count = event == irq::RDR ? regs.I2C_BUFSTAT.b.RXSTAT : m_threshold;
            if (count > m_rx_remaining)
            {
                m_result.irq_status = regs.I2C_IRQSTATUS_RAW.reg;
                finish_phase(Status::ReceiveOverrun, Phase::Recover);
                return;
            }
            // TRM table 21-12: acknowledge draining before accessing DATA.
            if (event == irq::RDR)
                regs.I2C_IRQSTATUS.reg = flags & (irq::RRDY | irq::RDR);
            // RDR can remain pending after its last bytes have been read.
            // Acknowledge an empty tail and allow ARDY to complete the request.
            if (count != 0)
            {
                for (unsigned i = 0; i < count; ++i)
                    *m_rx++ = static_cast<uint8_t>(regs.I2C_DATA.reg);
                m_rx_remaining -= count;
                m_result.rx_bytes += count;
                m_result.fifo_events |= event;
            }
            if (event == irq::RRDY)
                regs.I2C_IRQSTATUS.reg = event;
        }

        if (m_phase == Phase::Transmit && (flags & (irq::XRDY | irq::XDR)))
        {
            const auto event = (flags & irq::XDR) ? irq::XDR : irq::XRDY;
            if (m_tx_remaining && !(flags & irq::ARDY))
            {
                const unsigned count = event == irq::XDR ? regs.I2C_BUFSTAT.b.TXSTAT : m_threshold;
                if (count == 0 || count > m_tx_remaining)
                {
                    m_result.irq_status = regs.I2C_IRQSTATUS_RAW.reg;
                    finish_phase(Status::ShortTransfer, Phase::Recover);
                    return;
                }
                if (event == irq::XDR)
                    regs.I2C_IRQSTATUS.reg = flags & (irq::XRDY | irq::XDR);
                for (unsigned i = 0; i < count; ++i)
                    regs.I2C_DATA.reg = *m_tx++;
                m_tx_remaining -= count;
                m_result.tx_bytes += count;
                m_result.fifo_events |= event;
            }
            if (m_tx_remaining == 0)
                regs.I2C_IRQENABLE_CLR.reg = irq::XRDY | irq::XDR;
            if (event == irq::XRDY || (flags & irq::ARDY))
                regs.I2C_IRQSTATUS.reg = event;
        }

        // The bus may finish before the CPU has drained all buffered RX bytes.
        if (m_phase == Phase::Receive && m_threshold > 1 && (flags & irq::ARDY) && m_rx_remaining)
        {
            m_rx_ardy = true;
            regs.I2C_IRQENABLE_CLR.reg = irq::ARDY;
            regs.I2C_IRQSTATUS.reg = irq::ARDY;
            return;
        }
        if ((flags & irq::ARDY) || (m_rx_ardy && m_rx_remaining == 0))
        {
            if (m_phase == Phase::Transmit && m_tx_remaining == 0 && m_rx_remaining != 0)
            {
                start_phase(Phase::Receive);
                return;
            }

            if (m_tx_remaining != 0 || m_rx_remaining != 0)
            {
                m_result.irq_status = regs.I2C_IRQSTATUS_RAW.reg | flags;
                const bool tx_underflow = m_phase == Phase::Transmit && (m_result.irq_status & irq::XUDF);
                finish_phase(tx_underflow ? Status::TransmitUnderflow : Status::ShortTransfer,
                             Phase::Recover);
                return;
            }
            finish_phase(Status::Ok, Phase::Stop);
        }
    }

    Result Master::poll(uint32_t now_ms) noexcept
    {
        using namespace REGS::I2C;
        {
            const IrqGuard guard;
            if (m_phase == Phase::Idle)
                return m_result;
            if (m_phase == Phase::Stop && !m_regs->I2C_CON.b.STP && !m_regs->I2C_IRQSTATUS_RAW.b.BB)
            {
                m_phase = Phase::Idle;
                return m_result;
            }
            if (m_phase != Phase::Recover)
            {
                if (now_ms - m_started_at < m_timeout_ms)
                    return {Status::Pending};
                m_result.irq_status |= m_regs->I2C_IRQSTATUS_RAW.reg;
                Status status = m_result.status == Status::Nack ? Status::Nack : Status::Timeout;
                if (m_phase == Phase::Transmit && (m_result.irq_status & irq::XUDF))
                    status = Status::TransmitUnderflow;
                finish_phase(status, Phase::Recover);
            }
        }

        // Recovery runs in foreground with unrelated interrupts enabled.
        if (!reset_controller())
        {
            m_initialized = false;
            m_result.status = Status::ResetTimeout;
        }
        m_phase = Phase::Idle;
        return m_result;
    }

    Result Master::transfer(uint8_t address, const uint8_t* tx, size_t tx_len,
                            uint8_t* rx, size_t rx_len, Clock now_ms,
                            uint32_t timeout_ms) noexcept
    {
        if (now_ms == nullptr)
            return {Status::InvalidArgument};
        if (INTC::master_status_get() & irq_mask)
            return {Status::InterruptsDisabled};
        const Status status = start(address, tx, tx_len, rx, rx_len, now_ms(), timeout_ms);
        if (status != Status::Pending)
            return {status};

        Result result{Status::Pending};
        while (result.status == Status::Pending)
            result = poll(now_ms());
        return result;
    }

    void Master::dispatch(unsigned instance) noexcept
    {
        if (instance < controller_count && owners[instance])
            owners[instance]->on_interrupt();
    }

    const char* status_name(Status status) noexcept
    {
        switch (status)
        {
            case Status::Ok: return "OK";
            case Status::Pending: return "PENDING";
            case Status::InvalidArgument: return "INVALID_ARGUMENT";
            case Status::InUse: return "IN_USE";
            case Status::NotInitialized: return "NOT_INITIALIZED";
            case Status::InterruptsDisabled: return "INTERRUPTS_DISABLED";
            case Status::ClockTimeout: return "CLOCK_TIMEOUT";
            case Status::ResetTimeout: return "RESET_TIMEOUT";
            case Status::BusBusy: return "BUS_BUSY";
            case Status::Nack: return "NACK";
            case Status::ArbitrationLost: return "ARBITRATION_LOST";
            case Status::AccessError: return "ACCESS_ERROR";
            case Status::ReceiveOverrun: return "RECEIVE_OVERRUN";
            case Status::TransmitUnderflow: return "TRANSMIT_UNDERFLOW";
            case Status::ShortTransfer: return "SHORT_TRANSFER";
            case Status::Timeout: return "TIMEOUT";
        }
        return "UNKNOWN";
    }
}
