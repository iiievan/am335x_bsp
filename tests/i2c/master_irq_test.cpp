// Linux/WSL host test for the real HAL with scripted MMIO and INTC.
#include "hal/I2C/I2C.hpp"
#include "hal/INTC.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

namespace
{
    using HAL::I2C::Master;
    using HAL::I2C::Speed;
    using HAL::I2C::Status;
    using namespace REGS::I2C;

    HAL::INTC::isr_handler_t handler = nullptr;
    REGS::PRCM::AM335x_CM_WKUP_Type clocks{};

    void interrupt(AM335x_I2C_Type& regs, uint32_t flags)
    {
        regs.I2C_IRQSTATUS_RAW.reg = flags | irq::BB;
        regs.I2C_IRQSTATUS.reg = flags & regs.I2C_IRQENABLE_SET.reg;
        if (regs.I2C_IRQSTATUS.reg)
            handler(nullptr);
    }

    void complete_stop(AM335x_I2C_Type& regs)
    {
        assert(regs.I2C_CON.reg & con::STP);
        regs.I2C_CON.reg &= ~con::STP;
        regs.I2C_IRQSTATUS_RAW.reg = 0;
    }

    void read_eeprom(Master& master, AM335x_I2C_Type& regs,
                     uint32_t second_tx_event = irq::XRDY, uint32_t tx_done_event = irq::ARDY)
    {
        const uint8_t offset[]{0x12, 0x34};
        uint8_t data[2]{};

        assert(master.start(0x50, offset, sizeof(offset), data, sizeof(data), 0) == Status::Pending);
        assert(regs.I2C_CNT.reg == 2 && !(regs.I2C_CON.reg & con::STP));
        assert((regs.I2C_IRQENABLE_SET.reg & irq::XUDF) == 0);

        interrupt(regs, irq::XRDY);
        assert(regs.I2C_DATA.reg == offset[0]);
        interrupt(regs, second_tx_event);
        assert(regs.I2C_DATA.reg == offset[1]);
        assert(regs.I2C_IRQSTATUS.reg == irq::XRDY);

        interrupt(regs, tx_done_event);
        assert(regs.I2C_CNT.reg == 2);
        assert(regs.I2C_CON.reg == (con::EN | con::MST | con::STT | con::STP));
        assert((regs.I2C_IRQENABLE_SET.reg & irq::XUDF) == 0);
        regs.I2C_DATA.reg = 0xAA;
        interrupt(regs, irq::RRDY | (tx_done_event & irq::XUDF));
        regs.I2C_DATA.reg = 0x55;
        interrupt(regs, irq::RRDY | irq::ARDY);
        complete_stop(regs);
        assert(master.poll(1).status == Status::Ok);
        assert(data[0] == 0xAA && data[1] == 0x55);
    }
}

namespace HAL::INTC
{
    void register_handler(REGS::INTC::e_INT_ID id, isr_handler_t callback) noexcept
    {
        assert(id == REGS::INTC::I2C0INT);
        handler = callback;
    }

    void unregister_handler(REGS::INTC::e_INT_ID) noexcept { handler = nullptr; }

    void mask_interrupt(REGS::INTC::e_INT_ID) noexcept {}
    void unmask_interrupt(REGS::INTC::e_INT_ID) noexcept {}
    void priority_set(REGS::INTC::e_INT_ID, uint32_t, uint32_t) noexcept {}
    uint32_t master_status_get() noexcept { return 0; }
    uint8_t sys_disable() noexcept { return 0; }
    void sys_enable(uint8_t) noexcept {}
}

int main()
{
    const auto page_size = sysconf(_SC_PAGESIZE);
    assert(page_size > 0);
    const auto page_base = AM335x_I2C_0_BASE - AM335x_I2C_0_BASE % page_size;
    const auto page_length = AM335x_I2C_0_BASE - page_base + sizeof(AM335x_I2C_Type);
    auto* const requested = reinterpret_cast<void*>(page_base);
    auto* const mapping = mmap(requested, page_length, PROT_READ | PROT_WRITE,
                               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping != requested)
    {
        if (mapping != MAP_FAILED)
            munmap(mapping, page_length);
        std::fputs("Cannot map the I2C0 test registers at the requested address.\n", stderr);
        return 1;
    }

    // Initialize the read-only hardware reset status in the mapped register image.
    unsigned char image[sizeof(AM335x_I2C_Type)]{};
    const uint32_t reset_done = SYSS_RDONE;
    std::memcpy(image + offsetof(AM335x_I2C_Type, I2C_SYSS), &reset_done, sizeof(reset_done));
    auto* const base = reinterpret_cast<void*>(AM335x_I2C_0_BASE);
    auto& regs = *static_cast<AM335x_I2C_Type*>(std::memcpy(base, image, sizeof(image)));
    REGS::PRCM::AM335x_CM_WKUP = &clocks;
    regs.I2C_SYSTEST.reg = SYSTEST_SDA_I_FUNC | SYSTEST_SCL_I_FUNC;

    {
        Master master{AM335x_I2C_0_BASE};
        assert(master.init(Speed::Standard) == Status::Ok);
        read_eeprom(master, regs);

        assert(master.init(Speed::Fast) == Status::Ok);
        static_assert((irq::BB | irq::XUDF | irq::XRDY) == 0x1410);
        static_assert((irq::BB | irq::XUDF | irq::ARDY) == 0x1404);
        read_eeprom(master, regs, irq::XUDF | irq::XRDY);
        read_eeprom(master, regs, irq::XUDF | irq::XRDY, irq::XUDF | irq::ARDY);

        const uint8_t byte = 0x44;
        assert(master.start(0x50, &byte, 1, nullptr, 0, 0) == Status::Pending);
        interrupt(regs, irq::XRDY);
        interrupt(regs, irq::XUDF | irq::ARDY);
        complete_stop(regs);
        assert(master.poll(1).status == Status::Ok);

        regs.I2C_DATA.reg = 0;
        assert(master.start(0x55, &byte, 1, nullptr, 0, 0) == Status::Pending);
        interrupt(regs, irq::NACK | irq::XUDF | irq::XRDY);
        assert(regs.I2C_DATA.reg == 0);
        complete_stop(regs);
        assert(master.poll(1).status == Status::Nack);

        assert(master.start(0x50, &byte, 1, nullptr, 0, 0) == Status::Pending);
        interrupt(regs, irq::XUDF);
        assert(master.poll(49).status == Status::Pending);
        const auto result = master.poll(50);
        assert(result.status == Status::TransmitUnderflow && result.irq_status == (irq::XUDF | irq::BB));
        assert(regs.I2C_CON.reg == con::EN);
        regs.I2C_IRQSTATUS_RAW.reg = 0; // Model the bus becoming free after reset.
        assert(master.start(0x50, &byte, 1, nullptr, 0, 0) == Status::Pending);
        interrupt(regs, irq::XUDF | irq::ARDY); // The caller still has one byte to submit.
        const auto incomplete = master.poll(1);
        assert(incomplete.status == Status::TransmitUnderflow && incomplete.irq_status == 0x1404);
        regs.I2C_IRQSTATUS_RAW.reg = 0;
        read_eeprom(master, regs);

        uint8_t data = 0xFF;
        assert(master.start(0x50, nullptr, 0, &data, 1, 0) == Status::Pending);
        complete_stop(regs);
        constexpr auto empty_read = irq::ARDY | irq::RRDY | irq::AERR;
        regs.I2C_IRQSTATUS_RAW.reg = empty_read;
        regs.I2C_IRQSTATUS.reg = empty_read;
        handler(nullptr);
        const auto access_error = master.poll(1);
        assert(access_error.status == Status::AccessError && access_error.irq_status == empty_read);
        assert(data == 0xFF && regs.I2C_CON.reg == con::EN);
        regs.I2C_IRQSTATUS_RAW.reg = 0;
        read_eeprom(master, regs);
    }

    munmap(mapping, page_length);
    std::puts("PASS: 0x1410 refill, 0x1404 completion, NACK priority, XUDF and AERR recovery");
}
