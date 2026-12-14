#include "hal/USB/Endpoint.hpp"

#include <cstring>

namespace HAL::USB {

using namespace REGS::USB;

bool Endpoint::ConfigureHostEp0(Speed speed,
                                uint8_t device_address,
                                uint8_t hub_address,
                                uint8_t hub_port,
                                bool multi_tt,
                                uint8_t nak_limit) noexcept {
    if (!is_bound() || !is_ep0() || device_address > 127u) {
        return false;
    }

    MUSB_TYPE0_reg_t type{};
    type.b.SPEED = static_cast<uint8_t>(speed);
    core_->EP0.TYPE0.reg = type.reg;
    core_->EP0.NAKLIMIT0.reg = nak_limit;
    SetHostEp0Target(device_address, hub_address, hub_port, multi_tt);

    direction_ = Direction::kIn;
    type_ = TransferType::kControl;
    max_packet_ = (speed == Speed::kLow) ? 8u : 64u;
    configured_ = true;
    DataSyncBarrier();
    return true;
}

void Endpoint::SetHostEp0Target(uint8_t device_address,
                                uint8_t hub_address,
                                uint8_t hub_port,
                                bool multi_tt) noexcept {
    if (!is_bound() || !is_ep0()) {
        return;
    }

    MUSB_FUNCADDR_reg_t faddr{};
    faddr.b.ADDR = device_address;
    core_->TARGET0.TXFUNCADDR.reg = faddr.reg;

    MUSB_HUBADDR_reg_t haddr{};
    haddr.b.ADDR = hub_address;
    haddr.b.MULTI_TT = multi_tt ? 1u : 0u;
    core_->TARGET0.TXHUBADDR.reg = haddr.reg;

    MUSB_HUBPORT_reg_t hport{};
    hport.b.PORT = hub_port;
    core_->TARGET0.TXHUBPORT.reg = hport.reg;
    DataSyncBarrier();
}

bool Endpoint::ConfigureHostPipe(FifoAllocator& allocator,
                                 const HostEndpointConfig& config) noexcept {
    if (!is_bound() || is_ep0() || configured_) {
        return false;
    }
    if (config.device_address == 0 || config.device_address > 127u || config.target_ep == 0 ||
        config.target_ep > 15u || config.max_packet == 0) {
        return false;
    }

    const FifoAllocation alloc = allocator.Allocate(config.max_packet, config.double_buffered);
    if (!alloc.valid()) {
        return false;
    }

    const unsigned ep_idx = static_cast<unsigned>(local_ep_ - 1u);
    auto& ep = core_->EP[ep_idx];
    auto& target = core_->TARGET[ep_idx];

    const uint8_t saved_index = core_->INDEX.reg;
    core_->INDEX.reg = local_ep_;
    if (config.direction == Direction::kIn) {
        core_->RXFIFOSZ.reg = alloc.EncodeSizeReg().reg;
        core_->RXFIFOADD.reg = alloc.EncodeAddrReg().reg;
    } else {
        core_->TXFIFOSZ.reg = alloc.EncodeSizeReg().reg;
        core_->TXFIFOADD.reg = alloc.EncodeAddrReg().reg;
    }
    core_->INDEX.reg = saved_index;

    MUSB_FUNCADDR_reg_t faddr{};
    faddr.b.ADDR = config.device_address;
    MUSB_HUBADDR_reg_t haddr{};
    haddr.b.ADDR = config.hub_address;
    haddr.b.MULTI_TT = config.multi_tt ? 1u : 0u;
    MUSB_HUBPORT_reg_t hport{};
    hport.b.PORT = config.hub_port;

    MUSB_TYPE_reg_t type{};
    type.b.TARGET_EP = config.target_ep;
    type.b.PROTOCOL = static_cast<uint8_t>(config.type);
    type.b.SPEED = static_cast<uint8_t>(config.speed);

    if (config.direction == Direction::kIn) {
        target.RXFUNCADDR.reg = faddr.reg;
        target.RXHUBADDR.reg = haddr.reg;
        target.RXHUBPORT.reg = hport.reg;
        ep.RXTYPE.reg = type.reg;
        ep.RXMAXP.reg = config.max_packet;
        ep.RXINTERVAL.reg = config.interval;
        ep.RXCSR.reg = static_cast<uint16_t>(
            HostRxCsr::kClearToggle |
            ((ep.RXCSR.reg & HostRxCsr::kPacketReady) ? HostRxCsr::kFlushFifo : 0u));
    } else {
        target.TXFUNCADDR.reg = faddr.reg;
        target.TXHUBADDR.reg = haddr.reg;
        target.TXHUBPORT.reg = hport.reg;
        ep.TXTYPE.reg = type.reg;
        ep.TXMAXP.reg = config.max_packet;
        ep.TXINTERVAL.reg = config.interval;
        ep.TXCSR.reg = static_cast<uint16_t>(
            HostTxCsr::kModeTx | HostTxCsr::kClearToggle |
            ((ep.TXCSR.reg & HostTxCsr::kFifoNotEmpty) ? HostTxCsr::kFlushFifo : 0u));
    }

    fifo_alloc_ = alloc;
    direction_ = config.direction;
    type_ = config.type;
    max_packet_ = config.max_packet;
    configured_ = true;
    DataSyncBarrier();
    return true;
}

void Endpoint::FlushHost() noexcept {
    if (!is_bound()) {
        return;
    }

    if (is_ep0()) {
        const uint16_t csr0 = core_->EP0.CSR0.reg;
        if (csr0 & (HostCsr0::kRxReady | HostCsr0::kTxReady)) {
            core_->EP0.CSR0.reg = HostCsr0::kFlushFifo;
            DataSyncBarrier();
        }
        return;
    }

    auto& ep = core_->EP[local_ep_ - 1u];
    if (direction_ == Direction::kIn) {
        if (ep.RXCSR.reg & HostRxCsr::kPacketReady) {
            ep.RXCSR.reg = HostRxCsr::kFlushFifo;
            if (fifo_alloc_.double_buffered) {
                ep.RXCSR.reg = HostRxCsr::kFlushFifo;
            }
        }
    } else {
        if (ep.TXCSR.reg & (HostTxCsr::kTxReady | HostTxCsr::kFifoNotEmpty)) {
            ep.TXCSR.reg = HostTxCsr::kFlushFifo;
            if (fifo_alloc_.double_buffered) {
                ep.TXCSR.reg = HostTxCsr::kFlushFifo;
            }
        }
    }
    DataSyncBarrier();
}

void Endpoint::ResetHost(FifoAllocator* allocator) noexcept {
    if (!is_bound()) {
        return;
    }

    FlushHost();
    if (is_ep0()) {
        core_->EP0.CSR0.reg = 0;
        core_->EP0.TYPE0.reg = 0;
        core_->EP0.NAKLIMIT0.reg = 0;
        core_->TARGET0.TXFUNCADDR.reg = 0;
        core_->TARGET0.TXHUBADDR.reg = 0;
        core_->TARGET0.TXHUBPORT.reg = 0;
    } else {
        auto& ep = core_->EP[local_ep_ - 1u];
        auto& target = core_->TARGET[local_ep_ - 1u];
        if (direction_ == Direction::kIn) {
            ep.RXCSR.reg = 0;
            ep.RXMAXP.reg = 0;
            ep.RXTYPE.reg = 0;
            ep.RXINTERVAL.reg = 0;
            target.RXFUNCADDR.reg = 0;
            target.RXHUBADDR.reg = 0;
            target.RXHUBPORT.reg = 0;
        } else {
            ep.TXCSR.reg = 0;
            ep.TXMAXP.reg = 0;
            ep.TXTYPE.reg = 0;
            ep.TXINTERVAL.reg = 0;
            target.TXFUNCADDR.reg = 0;
            target.TXHUBADDR.reg = 0;
            target.TXHUBPORT.reg = 0;
        }
        if (allocator != nullptr && fifo_alloc_.valid()) {
            (void)allocator->Free(fifo_alloc_);
        }
        fifo_alloc_ = {};
    }

    configured_ = false;
    max_packet_ = 0;
    DataSyncBarrier();
}

void Endpoint::WriteFifo(const uint8_t* data, size_t length) noexcept {
    if (!is_bound() || data == nullptr || length == 0) {
        return;
    }

    auto& fifo = core_->FIFO[local_ep_];
    size_t offset = 0;
    while ((length - offset) >= 4u) {
        uint32_t word = 0;
        std::memcpy(&word, data + offset, sizeof(word));
        fifo.reg = word;
        offset += 4u;
    }
    if ((length - offset) >= 2u) {
        uint16_t half = 0;
        std::memcpy(&half, data + offset, sizeof(half));
        fifo.reg16 = half;
        offset += 2u;
    }
    if (offset < length) {
        fifo.reg8 = data[offset];
    }

    if (is_ep0()) {
        DataSyncBarrier();
    } else {
        DataMemoryBarrier();
    }
}

void Endpoint::ReadFifo(uint8_t* data, size_t length) noexcept {
    if (!is_bound() || data == nullptr || length == 0) {
        return;
    }

    auto& fifo = core_->FIFO[local_ep_];
    size_t offset = 0;
    while ((length - offset) >= 4u) {
        const uint32_t word = fifo.reg;
        std::memcpy(data + offset, &word, sizeof(word));
        offset += 4u;
    }
    if ((length - offset) >= 2u) {
        const uint16_t half = fifo.reg16;
        std::memcpy(data + offset, &half, sizeof(half));
        offset += 2u;
    }
    if (offset < length) {
        data[offset] = fifo.reg8;
    }

    if (is_ep0()) {
        DataSyncBarrier();
    } else {
        DataMemoryBarrier();
    }
}

void Endpoint::WriteSetup(const SetupPacket& setup) noexcept {
    const auto bytes = setup.ToBytes();
    WriteFifo(bytes.data(), bytes.size());
}

uint16_t Endpoint::ReadCsr0() const noexcept {
    const uint16_t val = core_->EP0.CSR0.reg;
    DataMemoryBarrier();
    return val;
}

void Endpoint::WriteCsr0(uint16_t value) noexcept {
    DataMemoryBarrier();
    core_->EP0.CSR0.reg = value;
    DataSyncBarrier();
}

uint8_t Endpoint::ReadCount0() const noexcept {
    return core_->EP0.COUNT0.b.COUNT;
}

uint16_t Endpoint::ReadTxCsr() const noexcept {
    return core_->EP[local_ep_ - 1u].TXCSR.reg;
}

void Endpoint::WriteTxCsr(uint16_t value) noexcept {
    DataMemoryBarrier();
    core_->EP[local_ep_ - 1u].TXCSR.reg = value;
}

uint16_t Endpoint::ReadRxCsr() const noexcept {
    return core_->EP[local_ep_ - 1u].RXCSR.reg;
}

void Endpoint::WriteRxCsr(uint16_t value) noexcept {
    DataMemoryBarrier();
    core_->EP[local_ep_ - 1u].RXCSR.reg = value;
}

uint16_t Endpoint::ReadRxCount() const noexcept {
    return core_->EP[local_ep_ - 1u].RXCOUNT.b.COUNT;
}

}  // namespace HAL::USB
