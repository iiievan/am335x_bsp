#include "hal/I2C/I2C.hpp"
#include "hal/INTC.hpp"
#include "hal/boards/beaglebone_black.hpp"
#include "hal/sysTimer.hpp"
#include "log/log.h"

bool init_board() noexcept;

namespace
{
    using HAL::I2C::Master;
    using HAL::I2C::Result;
    using HAL::I2C::Speed;
    using HAL::I2C::Status;

    constexpr char tag[] = "i2c_eeprom";
    constexpr Speed speeds[]{Speed::Standard, Speed::Fast};
    constexpr uint32_t pause_ms = 1000;
    constexpr uint8_t board_eeprom = 0x50;
    constexpr uint8_t pmic = 0x24;
    constexpr uint8_t hdmi = 0x70;
    constexpr uint8_t cec = 0x34;
    constexpr uint8_t board_magic[]{0xAA, 0x55, 0x33, 0xEE};

    uint32_t now_ms() noexcept
    {
        return static_cast<uint32_t>(HAL::TIMERS::sys_time.get_ms());
    }

    Result read_eeprom(Master& bus, uint8_t address, uint16_t offset,
                       uint8_t* data, size_t size) noexcept
    {
        const uint8_t index[]{static_cast<uint8_t>(offset >> 8), static_cast<uint8_t>(offset)};
        return bus.transfer(address, index, sizeof(index), data, size, now_ms);
    }

    Result read_reg(Master& bus, uint8_t address, uint8_t reg, uint8_t& value) noexcept
    {
        return bus.transfer(address, &reg, 1, &value, 1, now_ms);
    }

    void report_error(const char* device, uint8_t address, Result result) noexcept
    {
        LOG_W(tag, "%s @0x%02X: %s (IRQ_RAW=%04lX)", device, static_cast<unsigned>(address),
              HAL::I2C::status_name(result.status), static_cast<unsigned long>(result.irq_status));
    }

    void dump(const uint8_t* data, size_t size) noexcept
    {
        constexpr char hex[] = "0123456789ABCDEF";
        for (size_t offset = 0; offset < size; offset += 16)
        {
            char row[49]{};
            for (size_t col = 0; col < 16 && offset + col < size; ++col)
            {
                const auto byte = data[offset + col];
                row[col * 3] = hex[byte >> 4];
                row[col * 3 + 1] = hex[byte & 0x0F];
                row[col * 3 + 2] = ' ';
            }
            LOG_I(tag, "%04X  %s", static_cast<unsigned>(offset), row);
        }
    }

    bool print_board_eeprom(Master& bus, uint8_t (&data)[64]) noexcept
    {
        const auto result = read_eeprom(bus, board_eeprom, 0, data, sizeof(data));
        if (result.status != Status::Ok)
        {
            report_error("I2C0 board EEPROM", board_eeprom, result);
            return false;
        }

        LOG_I(tag, "I2C0 board EEPROM @0x50, first 64 bytes");
        dump(data, sizeof(data));
        for (size_t i = 0; i < sizeof(board_magic); ++i)
        {
            if (data[i] != board_magic[i])
            {
                LOG_W(tag, "Unexpected BeagleBone EEPROM header");
                return false;
            }
        }
        const bool counts_ok = result.tx_bytes == 2 && result.rx_bytes == sizeof(data) &&
                               result.fifo_events == (REGS::I2C::irq::XRDY | REGS::I2C::irq::RRDY);
        LOG_I(tag, "EEPROM IRQ bytes: TX=%u RX=%u signature=OK events=%04X %s",
              unsigned(result.tx_bytes), unsigned(result.rx_bytes), unsigned(result.fifo_events),
              counts_ok ? "PASS" : "FAIL");
        if (!counts_ok)
            return false;
        LOG_I(tag, "Board %.8s, revision %.4s, serial %.12s",
              reinterpret_cast<const char*>(data + 4),
              reinterpret_cast<const char*>(data + 12),
              reinterpret_cast<const char*>(data + 16));
        return true;
    }

    void print_register(Master& bus, const char* name, uint8_t address, uint8_t reg) noexcept
    {
        uint8_t value = 0;
        const auto result = read_reg(bus, address, reg, value);
        if (result.status == Status::Ok)
            LOG_I(tag, "%s = 0x%02X", name, static_cast<unsigned>(value));
        else
            report_error(name, address, result);
    }

    void print_hdmi_version(Master& bus) noexcept
    {
        // Select page 0 without waking or reconfiguring the transmitter.
        const uint8_t select_page[]{0xFF, 0};
        auto result = bus.transfer(hdmi, select_page, sizeof(select_page), nullptr, 0, now_ms);
        uint8_t low = 0;
        uint8_t high = 0;
        if (result.status == Status::Ok)
            result = read_reg(bus, hdmi, 0x00, low);
        if (result.status == Status::Ok)
            result = read_reg(bus, hdmi, 0x02, high);
        if (result.status == Status::Ok)
            LOG_I(tag, "TDA19988 version = 0x%04X", (static_cast<unsigned>(high) << 8) | low);
        else
            report_error("I2C0 TDA19988 (optional when asleep)", hdmi, result);
    }

    void print_cape_eeproms(Master& bus) noexcept
    {
        for (uint8_t address = 0x54; address <= 0x57; ++address)
        {
            uint8_t data[16]{};
            const auto result = read_eeprom(bus, address, 0, data, sizeof(data));
            if (result.status == Status::Ok)
            {
                LOG_I(tag, "I2C2 cape EEPROM @0x%02X, first 16 bytes", static_cast<unsigned>(address));
                dump(data, sizeof(data));
            }
            else if (result.status == Status::Nack)
            {
                LOG_I(tag, "I2C2 cape EEPROM @0x%02X: no ACK", static_cast<unsigned>(address));
            }
            else
            {
                report_error("I2C2 cape EEPROM", address, result);
            }
        }
    }

    void test_rx_underflow(Master& bus) noexcept
    {
        using namespace REGS::I2C;
        constexpr auto controller_irq = REGS::INTC::I2C0INT;
        constexpr uint32_t ready_wait_ms = 10;
        constexpr uint32_t errors = irq::NACK | irq::AL | irq::AERR | irq::ROVR;

        LOG_I(tag, "Forced I2C0 RX FIFO underflow on addr 0x%02X", static_cast<unsigned>(board_eeprom));
        auto& regs = *reinterpret_cast<AM335x_I2C_Type*>(AM335x_I2C_0_BASE);
        uint8_t byte{};
        bool injected = false;
        uint32_t setup_irq = 0;
        uint32_t setup_control = 0;
        I2C_BUFSTAT_reg_t setup_fifo{};
        HAL::INTC::mask_interrupt(controller_irq);
        const auto started_at = now_ms();
        Result result{bus.start(board_eeprom, nullptr, 0, &byte, 1, started_at)};
        if (result.status == Status::Pending)
        {
            do
            {
                setup_irq = regs.I2C_IRQSTATUS_RAW.reg;
                setup_control = regs.I2C_CON.reg;
                setup_fifo.reg = regs.I2C_BUFSTAT.reg;
                if (setup_irq & errors)
                    break;

                const bool bus_idle = (setup_irq & irq::BB) == 0 &&
                                      (setup_control & (con::STT | con::STP)) == 0;
                const bool byte_ready = (setup_irq & irq::RRDY) || setup_fifo.b.RXSTAT == 1;
                if (bus_idle && byte_ready)
                {
                    // Check STOP separately from FIFO readiness. With this one-byte
                    // read complete, the second DATA access targets an empty FIFO.
                    (void)regs.I2C_DATA.reg;
                    (void)regs.I2C_DATA.reg;
                    injected = true;
                    break;
                }
                __asm__ volatile("wfi");
            } while (now_ms() - started_at < ready_wait_ms);
        }
        HAL::INTC::unmask_interrupt(controller_irq);

        while (result.status == Status::Pending)
            result = bus.poll(now_ms());

        if (injected && result.status == Status::AccessError && (result.irq_status & irq::AERR))
            LOG_I(tag, "I2C0 RX underflow: PASS (ACCESS_ERROR, IRQ_RAW=%04lX)",
                  static_cast<unsigned long>(result.irq_status));
        else
            LOG_E(tag, "I2C0 RX underflow: FAIL (injected=%u, status=%s, IRQ_RAW=%04lX, "
                       "setup RAW=%04lX CON=%04lX BUFSTAT=%04lX)",
                  static_cast<unsigned>(injected), HAL::I2C::status_name(result.status),
                  static_cast<unsigned long>(result.irq_status), static_cast<unsigned long>(setup_irq),
                  static_cast<unsigned long>(setup_control), static_cast<unsigned long>(setup_fifo.reg));
    }

    void test_nack(Master& bus) noexcept
    {
        constexpr uint8_t address = 0x57;
        uint8_t byte{};
        LOG_I(tag, "I2C2 NACK self-test on addr 0x%02X", static_cast<unsigned>(address));
        const auto result = bus.transfer(address, nullptr, 0, &byte, 1, now_ms);
        if (result.status == Status::Nack)
            LOG_I(tag, "I2C2 NACK: PASS (IRQ_RAW=%04lX)", static_cast<unsigned long>(result.irq_status));
        else if (result.status == Status::Ok)
            LOG_I(tag, "I2C2 NACK: SKIP (device answered on addr 0x%02X)", static_cast<unsigned>(address));
        else
            report_error("I2C2 NACK: FAIL", address, result);
    }

    void test_fifo(Master& bus, Speed speed, const uint8_t (&reference)[64]) noexcept
    {
        using namespace REGS::I2C;
        const auto status = bus.init(speed, 4);
        if (status != Status::Ok)
        {
            LOG_E(tag, "FIFO4 init: %s", HAL::I2C::status_name(status));
            return;
        }
        const unsigned lengths[]{64, 7};
        for (const unsigned length : lengths)
        {
            uint8_t data[64]{};
            const auto r = read_eeprom(bus, board_eeprom, 0, data, length);
            const uint32_t expected = irq::XDR | irq::RRDY | (length == 7 ? irq::RDR : 0u);
            bool match = r.status == Status::Ok;
            for (unsigned i = 0; match && i < length; ++i)
                match = data[i] == reference[i];
            const bool ok = match && r.tx_bytes == 2 && r.rx_bytes == length && r.fifo_events == expected;
            LOG_I(tag, "FIFO4 len=%u TX=%u RX=%u XDR=%u RRDY=%u RDR=%u match=%u %s (%s RAW=%04X)",
                  length, unsigned(r.tx_bytes), unsigned(r.rx_bytes), unsigned(bool(r.fifo_events & irq::XDR)),
                  unsigned(bool(r.fifo_events & irq::RRDY)), unsigned(bool(r.fifo_events & irq::RDR)),
                  unsigned(match), ok ? "PASS" : "FAIL", HAL::I2C::status_name(r.status), unsigned(r.irq_status));
        }
    }

    volatile uint32_t forced_al_masked;
    volatile uint32_t forced_al_raw;

    void capture_al_irq(void*) noexcept
    {
        using namespace REGS::I2C;
        auto& regs = *reinterpret_cast<AM335x_I2C_Type*>(AM335x_I2C_2_BASE);
        forced_al_raw = regs.I2C_IRQSTATUS_RAW.reg;
        forced_al_masked = regs.I2C_IRQSTATUS.reg;
        regs.I2C_IRQENABLE_CLR.reg = irq::AL;
        regs.I2C_IRQSTATUS.reg = irq::AL;
    }

    // Return true once SSB was used and the controller needs reinitializing.
    bool test_forced_al() noexcept
    {
        using namespace REGS::I2C;
        constexpr auto line = REGS::INTC::I2C2INT;
        auto& regs = *reinterpret_cast<AM335x_I2C_Type*>(AM335x_I2C_2_BASE);
        if (regs.I2C_IRQSTATUS_RAW.b.BB || !regs.I2C_SYSTEST.b.SCL_I_FUNC || !regs.I2C_SYSTEST.b.SDA_I_FUNC)
        {
            LOG_W(tag, "I2C2 AL forced IRQ: SKIP (bus busy)");
            return false;
        }
        HAL::INTC::mask_interrupt(line);
        const auto saved_handler = HAL::INTC::interrupt_vectors[line];
        const auto saved_enable = regs.I2C_IRQENABLE_SET.reg;
        const auto saved_test = regs.I2C_SYSTEST.reg;
        regs.I2C_IRQENABLE_CLR.reg = irq::EVENTS;
        regs.I2C_IRQSTATUS.reg = irq::W1C;
        forced_al_masked = 0;
        forced_al_raw = 0;
        HAL::INTC::register_handler(line, capture_al_irq);
        regs.I2C_SYSTEST.b.ST_EN = 1;
        regs.I2C_SYSTEST.b.SSB = 1;
        const auto raised = regs.I2C_IRQSTATUS_RAW.reg;
        regs.I2C_SYSTEST.b.SSB = 0;
        regs.I2C_IRQENABLE_SET.reg = irq::AL;
        HAL::INTC::unmask_interrupt(line);
        const auto started = now_ms();
        while (!forced_al_masked && now_ms() - started < 10)
            __asm__ volatile("wfi");

        HAL::INTC::mask_interrupt(line);
        regs.I2C_IRQENABLE_CLR.reg = irq::EVENTS;
        regs.I2C_SYSTEST.reg = saved_test;
        regs.I2C_IRQSTATUS.reg = irq::W1C;
        HAL::INTC::register_handler(line, saved_handler);
        regs.I2C_IRQENABLE_SET.reg = saved_enable;
        HAL::INTC::unmask_interrupt(line);
        const bool ok = (raised & irq::AL) && forced_al_masked == irq::AL && (forced_al_raw & irq::AL);
        LOG_I(tag, "I2C2 AL forced IRQ: %s (raised=%04X RAW=%04X masked=%04X)",
              ok ? "PASS" : "FAIL", unsigned(raised), unsigned(forced_al_raw), unsigned(forced_al_masked));
        return true;
    }

#if AM335X_I2C_EEPROM_EXTERNAL_AL
    void test_external_al(Master& bus) noexcept
    {
        uint8_t before[16]{}, after[16]{}, byte{};
        const auto target = read_eeprom(bus, 0x54, 0, before, sizeof(before));
        const auto probe = [&] { return bus.transfer(0x3F, nullptr, 0, &byte, 1, now_ms); };
        const auto reference = probe();
        if (reference.status != Status::Nack)
        {
            report_error("I2C2 external AL: fixture expects free addr", 0x3F, reference);
            return;
        }
        LOG_I(tag, "I2C2 external AL: arm injector now (10 s)");
        const auto started = now_ms();
        do
        {
            const auto result = probe();
            if (result.status == Status::ArbitrationLost && (result.irq_status & REGS::I2C::irq::AL))
            {
                const auto lost_at = now_ms();
                Result retry{Status::BusBusy};
                do
                {
                    retry = probe();
                } while (retry.status == Status::BusBusy && now_ms() - lost_at < 250);
                LOG_I(tag, "I2C2 external AL: %s (RAW=%04X next=%s)",
                      retry.status == reference.status ? "PASS" : "FAIL", unsigned(result.irq_status),
                      HAL::I2C::status_name(retry.status));
                if (target.status == Status::Ok)
                {
                    const auto check = read_eeprom(bus, 0x54, 0, after, sizeof(after));
                    bool valid = check.status == Status::Ok;
                    for (unsigned i = 0; valid && i < sizeof(before); ++i)
                        valid = after[i] == before[i];
                    LOG_I(tag, "I2C2 EEPROM data after external AL: %s", valid ? "PASS" : "FAIL");
                }
                else
                    LOG_W(tag, "I2C2 EEPROM data after external AL: SKIP (no reference from 0x54)");
                return;
            }
            if (result.status != Status::BusBusy && result.status != Status::Nack)
            {
                report_error("I2C2 external AL: FAIL", 0x3F, result);
                return;
            }
            __asm__ volatile("wfi");
        } while (now_ms() - started < 10000);
        LOG_W(tag, "I2C2 external AL: NOT OBSERVED");
    }
#endif

    void run_pass(Speed speed, bool fault_demo) noexcept
    {
        const auto speed_khz = static_cast<unsigned>(speed) / 1000u;
        LOG_I(tag, "BeagleBone Black I2C IRQ example in DDR, %u kHz", speed_khz);

        Master onboard{REGS::I2C::AM335x_I2C_0_BASE};
        const auto onboard_status = onboard.init(speed);
        bool board_ok = false;
        if (onboard_status == Status::Ok)
        {
            if (fault_demo)
                test_rx_underflow(onboard);
            uint8_t reference[64]{};
            board_ok = print_board_eeprom(onboard, reference);
            if (fault_demo)
            {
                if (board_ok)
                    LOG_I(tag, "I2C0 EEPROM read after fault demo: PASS");
                else
                    LOG_E(tag, "I2C0 EEPROM read after fault demo: FAIL");
            }
            print_register(onboard, "TPS65217 CHIPID", pmic, 0x00);
            print_register(onboard, "TPS65217 STATUS", pmic, 0x0A);
            print_register(onboard, "TDA19988 CEC HPD/RXSENS", cec, 0xFE);
            print_hdmi_version(onboard);
            if (AM335X_I2C_EEPROM_FAULT_DEMO && board_ok)
                test_fifo(onboard, speed, reference);
            else if (AM335X_I2C_EEPROM_FAULT_DEMO)
                LOG_W(tag, "FIFO4: SKIP (no valid reference)");
        }
        else
        {
            LOG_E(tag, "I2C0 init: %s", HAL::I2C::status_name(onboard_status));
        }

        Master cape{REGS::I2C::AM335x_I2C_2_BASE};
        auto cape_status = cape.init(speed);
        if (cape_status == Status::Ok && fault_demo && test_forced_al())
        {
            // SSB can set ROVR/XUDF on AM335x. W1C does not clear those flags.
            cape_status = cape.init(speed);
            if (cape_status != Status::Ok)
                LOG_E(tag, "I2C2 reset after SSB: %s", HAL::I2C::status_name(cape_status));
        }
        if (cape_status == Status::Ok)
        {
            if (fault_demo)
                test_nack(cape);
#if AM335X_I2C_EEPROM_EXTERNAL_AL
            if (speed == Speed::Standard)
                test_external_al(cape);
#endif
            print_cape_eeproms(cape);
        }
        else
            LOG_E(tag, "I2C2 init: %s", HAL::I2C::status_name(cape_status));

        if (board_ok)
            LOG_I(tag, "Board EEPROM: PASS on %u kHz", speed_khz);
        else
            LOG_E(tag, "Board EEPROM: FAIL on %u kHz", speed_khz);
    }
}

int main()
{
    if (!init_board())
        return 1;

    Board::configure_i2c0_pins();
    Board::configure_i2c2_pins();

    bool fault_demo = AM335X_I2C_EEPROM_FAULT_DEMO != 0;
    for (;;)
    {
        for (const auto speed : speeds)
        {
            run_pass(speed, fault_demo);
            fault_demo = false;
            const auto started_at = now_ms();
            while (now_ms() - started_at < pause_ms)
                __asm__ volatile("wfi");
        }
    }
}
