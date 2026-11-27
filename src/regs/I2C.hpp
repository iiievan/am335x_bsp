#ifndef AM335X_REGS_I2C_HPP
#define AM335X_REGS_I2C_HPP

#include <cstddef>
#include <cstdint>

namespace REGS::I2C
{
    inline constexpr uintptr_t AM335x_I2C_0_BASE = 0x44E0B000u;
    inline constexpr uintptr_t AM335x_I2C_1_BASE = 0x4802A000u;
    inline constexpr uintptr_t AM335x_I2C_2_BASE = 0x4819C000u;

    // AM335x TRM (SPRUH73Q), Table 21-8. Use direct mask writes for W1C/W1S.
    struct AM335x_I2C_Type
    {
        const volatile uint32_t I2C_REVNB_LO;
        const volatile uint32_t I2C_REVNB_HI;
        const volatile uint32_t reserved_08[2];
        volatile uint32_t I2C_SYSC;
        const volatile uint32_t reserved_14[4];
        volatile uint32_t I2C_IRQSTATUS_RAW;
        volatile uint32_t I2C_IRQSTATUS;
        volatile uint32_t I2C_IRQENABLE_SET;
        volatile uint32_t I2C_IRQENABLE_CLR;
        volatile uint32_t I2C_WE;
        volatile uint32_t I2C_DMARXENABLE_SET;
        volatile uint32_t I2C_DMATXENABLE_SET;
        volatile uint32_t I2C_DMARXENABLE_CLR;
        volatile uint32_t I2C_DMATXENABLE_CLR;
        volatile uint32_t I2C_DMARXWAKE_EN;
        volatile uint32_t I2C_DMATXWAKE_EN;
        const volatile uint32_t reserved_50[16];
        const volatile uint32_t I2C_SYSS;
        volatile uint32_t I2C_BUF;
        volatile uint32_t I2C_CNT;
        volatile uint32_t I2C_DATA;
        const volatile uint32_t reserved_a0[1];
        volatile uint32_t I2C_CON;
        volatile uint32_t I2C_OA;
        volatile uint32_t I2C_SA;
        volatile uint32_t I2C_PSC;
        volatile uint32_t I2C_SCLL;
        volatile uint32_t I2C_SCLH;
        volatile uint32_t I2C_SYSTEST;
        const volatile uint32_t I2C_BUFSTAT;
        volatile uint32_t I2C_OA1;
        volatile uint32_t I2C_OA2;
        volatile uint32_t I2C_OA3;
        const volatile uint32_t I2C_ACTOA;
        volatile uint32_t I2C_SBLOCK;
    };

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
        inline constexpr uint32_t AL = 1u << 0;
        inline constexpr uint32_t NACK = 1u << 1;
        inline constexpr uint32_t ARDY = 1u << 2;
        inline constexpr uint32_t RRDY = 1u << 3;
        inline constexpr uint32_t XRDY = 1u << 4;
        inline constexpr uint32_t GC = 1u << 5;
        inline constexpr uint32_t STC = 1u << 6;
        inline constexpr uint32_t AERR = 1u << 7;
        inline constexpr uint32_t BF = 1u << 8;
        inline constexpr uint32_t AAS = 1u << 9;
        inline constexpr uint32_t XUDF = 1u << 10;
        inline constexpr uint32_t ROVR = 1u << 11;
        inline constexpr uint32_t BB = 1u << 12; // Read-only in IRQSTATUS_RAW.
        inline constexpr uint32_t RDR = 1u << 13;
        inline constexpr uint32_t XDR = 1u << 14;
        inline constexpr uint32_t EVENTS = AL | NACK | ARDY | RRDY | XRDY | GC | STC | AERR |
                                           BF | AAS | XUDF | ROVR | RDR | XDR;
    }

    namespace con
    {
        inline constexpr uint32_t STT = 1u << 0;
        inline constexpr uint32_t STP = 1u << 1;
        inline constexpr uint32_t TRX = 1u << 9;
        inline constexpr uint32_t MST = 1u << 10;
        inline constexpr uint32_t EN = 1u << 15;
    }

    inline constexpr uint32_t SYSC_SRST = 1u << 1;
    inline constexpr uint32_t SYSC_NOIDLE = 1u << 3;
    inline constexpr uint32_t SYSS_RDONE = 1u << 0;
    inline constexpr uint32_t BUF_TXFIFO_CLR = 1u << 6;
    inline constexpr uint32_t BUF_RXFIFO_CLR = 1u << 14;
    inline constexpr uint32_t SYSTEST_SDA_I_FUNC = 1u << 6;
    inline constexpr uint32_t SYSTEST_SCL_I_FUNC = 1u << 8;
}

#endif
