// Linux/WSL host test for the real HAL with scripted MMIO and INTC.
#include <sys/mman.h>
#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <cstring>

#include "hal/I2C/I2C.hpp"
#include "hal/INTC.hpp"

namespace {
using HAL::I2C::Master;
using HAL::I2C::Speed;
using HAL::I2C::Status;
using namespace REGS::I2C;

HAL::INTC::isr_handler_t handler = nullptr;
REGS::PRCM::AM335x_CM_WKUP_Type clocks{};

void interrupt(AM335x_I2C_Type& regs, uint32_t flags) {
    regs.I2C_IRQSTATUS_RAW.reg = flags | irq::BB;
    regs.I2C_IRQSTATUS.reg = flags & regs.I2C_IRQENABLE_SET.reg;
    if (regs.I2C_IRQSTATUS.reg) handler(nullptr);
}

void complete_stop(AM335x_I2C_Type& regs) {
    assert(regs.I2C_CON.reg & con::STP);
    regs.I2C_CON.reg &= ~con::STP;
    regs.I2C_IRQSTATUS_RAW.reg = 0;
}

void read_eeprom(Master& master,
                 AM335x_I2C_Type& regs,
                 uint32_t second_tx_event = irq::XRDY,
                 uint32_t tx_done_event = irq::ARDY) {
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

void set_counts(AM335x_I2C_Type& regs, unsigned tx, unsigned rx) {
    uint32_t value = tx | (rx << 8);
    auto* image = reinterpret_cast<unsigned char*>(&regs);
    std::memcpy(image + offsetof(AM335x_I2C_Type, I2C_BUFSTAT), &value, sizeof(value));
}

void test_arbitration(Master& bus, AM335x_I2C_Type& regs, uint32_t flags) {
    const uint8_t offset = 0;
    uint8_t byte{};
    assert(bus.start(0x50, &offset, 1, &byte, 1, 0) == Status::Pending);
    const auto control = regs.I2C_CON.reg;
    assert(!(control & con::STP));
    interrupt(regs, flags);
    const auto lost = bus.poll(1);
    assert(lost.status == Status::ArbitrationLost && (lost.irq_status & irq::AL));
    assert(regs.I2C_CON.reg == control && lost.tx_bytes == 0);
    assert(bus.start(0x50, &offset, 1, &byte, 1, 2) == Status::BusBusy);
    regs.I2C_IRQSTATUS_RAW.reg = 0;
    read_eeprom(bus, regs);
}

void test_fifo(Master& bus,
               AM335x_I2C_Type& regs,
               unsigned threshold,
               unsigned tx_len,
               unsigned rx_len,
               bool early_ardy) {
    uint8_t tx[64]{}, rx[64]{};
    for (unsigned i = 0; i < tx_len; ++i)
        tx[i] = i + 1;
    assert(bus.start(0x50, tx, tx_len, rx, rx_len, 0) == Status::Pending);
    uint32_t events = 0;
    for (unsigned done = 0; done < tx_len;) {
        const bool tail = tx_len - done < threshold;
        const unsigned count = tail ? tx_len - done : threshold;
        const auto event = tail ? irq::XDR : irq::XRDY;
        assert(regs.I2C_BUF.b.TXTRSH + 1u == threshold);
        assert(regs.I2C_IRQENABLE_SET.reg & event);
        set_counts(regs, count, 0);
        interrupt(regs, event);
        done += count;
        assert(regs.I2C_DATA.reg == tx[done - 1]);
        events |= event;
    }
    if (tx_len) interrupt(regs, irq::ARDY);
    if (rx_len && early_ardy) {
        interrupt(regs, irq::ARDY);
        assert(bus.poll(1).status == Status::Pending);
    }
    for (unsigned done = 0; done < rx_len;) {
        const bool tail = rx_len - done < threshold;
        const unsigned count = tail ? rx_len - done : threshold;
        const auto event = tail ? irq::RDR : irq::RRDY;
        assert(regs.I2C_BUF.b.RXTRSH + 1u == threshold);
        assert(regs.I2C_IRQENABLE_SET.reg & event);
        set_counts(regs, 0, count);
        regs.I2C_DATA.reg = done + 0x30;
        interrupt(regs, event | (!early_ardy && done + count == rx_len ? irq::ARDY : 0u));
        for (unsigned i = 0; i < count; ++i)
            assert(rx[done + i] == done + 0x30);
        done += count;
        events |= event;
    }
    complete_stop(regs);
    const auto r = bus.poll(3);
    assert(r.status == Status::Ok && r.tx_bytes == tx_len && r.rx_bytes == rx_len);
    assert(r.fifo_events == events);
}

void test_repeated_rdr(Master& bus, AM335x_I2C_Type& regs) {
    uint8_t data[8]{};
    data[7] = 0xCC;
    assert(bus.start(0x50, nullptr, 0, data, 7, 0) == Status::Pending);
    set_counts(regs, 0, 4);
    regs.I2C_DATA.reg = 0xAA;
    interrupt(regs, irq::RRDY);
    set_counts(regs, 0, 3);
    regs.I2C_DATA.reg = 0x55;
    interrupt(regs, irq::RDR);
    assert(bus.poll(1).status == Status::Pending);

    // After STOP, AM335x can present RDR again when RXSTAT is already zero.
    set_counts(regs, 0, 0);
    complete_stop(regs);
    constexpr uint32_t raw = irq::RDR | irq::BF | irq::ARDY;
    static_assert(raw == 0x2104);
    regs.I2C_IRQSTATUS_RAW.reg = raw;
    regs.I2C_IRQSTATUS.reg = raw & regs.I2C_IRQENABLE_SET.reg;
    handler(nullptr);

    const auto result = bus.poll(2);
    assert(result.status == Status::Ok && result.rx_bytes == 7);
    assert(result.fifo_events == (irq::RRDY | irq::RDR));
    for (unsigned i = 0; i < 7; ++i)
        assert(data[i] == (i < 4 ? 0xAA : 0x55));
    assert(data[7] == 0xCC);
}

}  // namespace

namespace HAL::INTC {
void register_handler(REGS::INTC::e_INT_ID id, isr_handler_t callback) noexcept {
    assert(id == REGS::INTC::I2C0INT);
    handler = callback;
}

void unregister_handler(REGS::INTC::e_INT_ID) noexcept {
    handler = nullptr;
}

void mask_interrupt(REGS::INTC::e_INT_ID) noexcept {}
void unmask_interrupt(REGS::INTC::e_INT_ID) noexcept {}
void priority_set(REGS::INTC::e_INT_ID, uint32_t, uint32_t) noexcept {}
uint32_t master_status_get() noexcept {
    return 0;
}
uint8_t sys_disable() noexcept {
    return 0;
}
void sys_enable(uint8_t) noexcept {}
}  // namespace HAL::INTC

int main() {
    const auto page_size = sysconf(_SC_PAGESIZE);
    assert(page_size > 0);
    const auto page_base = AM335x_I2C_0_BASE - AM335x_I2C_0_BASE % page_size;
    const auto page_length = AM335x_I2C_0_BASE - page_base + sizeof(AM335x_I2C_Type);
    auto* const requested = reinterpret_cast<void*>(page_base);
    auto* const mapping =
        mmap(requested, page_length, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping != requested) {
        if (mapping != MAP_FAILED) munmap(mapping, page_length);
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
        using Policy = Master::AddressPolicy;
        assert(master.start(0x7F, &byte, 1, nullptr, 0, 0) == Status::InvalidArgument);
        assert(master.start(0, &byte, 1, nullptr, 0, 0, 50, Policy::GeneralCallReset) == Status::InvalidArgument);
        assert(master.start(0x7F, &byte, 1, nullptr, 0, 0, 50, Policy::Device7F) == Status::Pending);
        assert(regs.I2C_SA.reg == 0x7F);
        interrupt(regs, irq::XRDY);
        interrupt(regs, irq::XUDF | irq::ARDY);
        complete_stop(regs);
        assert(master.poll(1).status == Status::Ok);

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
        assert(result.status == Status::TransmitUnderflow &&
               result.irq_status == (irq::XUDF | irq::BB));
        assert(regs.I2C_CON.reg == con::EN);
        regs.I2C_IRQSTATUS_RAW.reg = 0;  // Model the bus becoming free after reset.
        assert(master.start(0x50, &byte, 1, nullptr, 0, 0) == Status::Pending);
        interrupt(regs, irq::XUDF | irq::ARDY);  // The caller still has one byte to submit.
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
        test_arbitration(master, regs, irq::AL);
        test_arbitration(master, regs, irq::AL | irq::NACK | irq::XRDY);
        assert(master.init(Speed::Fast, 0) == Status::InvalidArgument);
        assert(master.init(Speed::Fast, 5) == Status::InvalidArgument);
        const Speed speeds[]{Speed::Standard, Speed::Fast};
        for (const auto speed : speeds) {
            for (unsigned threshold = 2; threshold <= 4; ++threshold) {
                assert(master.init(speed, threshold) == Status::Ok);
                test_fifo(master, regs, threshold, 2, 64, false);
                test_fifo(master, regs, threshold, 7, 7, true);
                test_fifo(master, regs, threshold, 1, 1, false);
                test_fifo(master, regs, threshold, 7, 0, false);
                test_fifo(master, regs, threshold, 0, 7, false);
            }
        }
        test_repeated_rdr(master, regs);
        uint8_t guard[3]{0x11, 0x22, 0x33};
        assert(master.start(0x50, nullptr, 0, guard + 1, 1, 0) == Status::Pending);
        set_counts(regs, 0, 2);
        interrupt(regs, irq::RDR | irq::ARDY);
        assert(master.poll(1).status == Status::ReceiveOverrun);
        assert(guard[0] == 0x11 && guard[1] == 0x22 && guard[2] == 0x33);
        regs.I2C_IRQSTATUS_RAW.reg = 0;
        test_fifo(master, regs, 4, 2, 7, false);
    }

    munmap(mapping, page_length);
    std::puts(
        "PASS: 0x1410 refill, 0x1404 completion, NACK priority, XUDF and AERR recovery; AL, FIFO "
        "thresholds 2..4, and repeated RDR after the final byte");
}
