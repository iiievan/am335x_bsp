#include <cstdio>

#include "BoardInit.hpp"
#include "DdrClocks.hpp"
#include "FreeRTOS.h"
#include "hal/INTC.hpp"
#include "hal/MMU.hpp"
#include "hal/boards/beaglebone_black.hpp"
#include "hal/sysTimer.hpp"
#include "log/log.h"
#include "logging.hpp"
#include "regs/REGS.hpp"
#include "startup/cp15.h"
#include "task.h"

#define TAG "brd_ini"

extern "C" {
void Entry(void);
void UndefInstHandler(void);
void FreeRTOS_SWI_Handler(void);
void PrefetchAbortHandler(void);
void DataAbortHandler(void);
void FreeRTOS_IRQ_Handler(void);
void FIQHandler(void);
}

static const uint32_t vec_tbl[15] = {
    0xE59FF018,                      /* 0x00 Reset           -> Index 8  (0x20) */
    0xE59FF018,                      /* 0x04 Undef           -> Index 9  (0x24) */
    0xE59FF018,                      /* 0x08 SWI             -> Index 10 (0x28) */
    0xE59FF018,                      /* 0x0C Prefetch Abort  -> Index 11 (0x2C) */
    0xE59FF018,                      /* 0x10 Data Abort      -> Index 12 (0x30) [ИСПРАВЛЕНО] */
    0xE24FF008,                      /* 0x14 Reserved        -> while(1) */
    0xE59FF014,                      /* 0x18 IRQ             -> Index 13 (0x34) [ИСПРАВЛЕНО] */
    0xE59FF014,                      /* 0x1C FIQ             -> Index 14 (0x38) [ИСПРАВЛЕНО] */
    (uint32_t)Entry,                 // [8]
    (uint32_t)UndefInstHandler,      // [9]
    (uint32_t)FreeRTOS_SWI_Handler,  // [10]
    (uint32_t)PrefetchAbortHandler,  // [11]
    (uint32_t)DataAbortHandler,      // [12]
    (uint32_t)FreeRTOS_IRQ_Handler,  // [13]
    (uint32_t)FIQHandler             // [14]
};

extern HAL::TIMERS::sysTimer<SYST_t> sys_time;

extern "C" void vSetupTickInterrupt(void) {
    HAL::TIMERS::sys_time.init();
}

/*
 * Обработчик тика FreeRTOS
 * Вызывается из IRQ обработчика когда срабатывает DMTIMER1ms
 */
extern "C" void vApplicationTickHook(void) {
    // Этот хук вызывается из timer ISR если configUSE_TICK_HOOK = 1
}

extern "C" void FreeRTOS_Tick_Handler(void);

extern "C" void vApplicationIRQHandler(void) {
    using namespace REGS::INTC;
    using namespace REGS::DMTIMER;
    // Получить номер активного IRQ из INTC
    volatile uint32_t* sir_irq = (volatile uint32_t*)0x48200040;
    const uint32_t sir = *sir_irq;
    if (sir & 0xFFFFFF80u) {
        // Spurious IRQ: no peripheral ISR to call. Assembly owns NEWIRQAGR.
        return;
    }
    const uint32_t irq_num = sir & 0x7Fu;

    switch (irq_num) {
        case TINT1_1MS:
            HAL::TIMERS::sys_time.IRQ_disable(IRQ_OVF);  // Disable the DMTimer interrupts
            HAL::TIMERS::sys_time.IRQ_clear(IRQ_OVF);

            HAL::TIMERS::sys_time.increment();

            FreeRTOS_Tick_Handler();
            HAL::TIMERS::sys_time.IRQ_enable(IRQ_OVF);  // Enable the DM_Timer interrupts
            HAL::TIMERS::sys_time.sys_interrupt_enable();
            break;
        default:
            const auto handler = HAL::INTC::interrupt_vectors[irq_num];
            if (handler) {
                handler(nullptr);
            }
            break;
    }
}

extern "C" void vApplicationStackOverflowHook(TaskHandle_t xTask, const char* pcTaskName) {
    (void)xTask;
    (void)pcTaskName;
    // Вход сюда означает, что стек задачи pcTaskName зажван!
    __asm volatile("bkpt #0");
    while (true) {}
}

struct alignas(8) FaultContext {
    uint32_t r0, r1, r2, r3, r4, r5, r6, r7, r8, r9, r10, r11, r12;
    uint32_t fault_pc;
    uint32_t spsr;
    uint32_t dfsr_ifsr;
    uint32_t dfar_ifar;
};

extern "C" __attribute__((noinline)) void c_data_abort_handler(const FaultContext* ctx) {
    uint32_t dfsr = ctx->dfsr_ifsr;
    uint32_t status_code = (dfsr & 0x0F) | ((dfsr >> 6) & 0x10);

    LOG_E("ABORT",
          "\n=== DATA ABORT DETECTED ===\n"
          "Faulting PC : 0x%08x\n"
          "DFAR (Addr) : 0x%08x\n"
          "DFSR        : 0x%08x (Status: 0x%02x)\n"
          "SPSR        : 0x%08x",
          (unsigned)ctx->fault_pc,
          (unsigned)ctx->dfar_ifar,
          (unsigned)dfsr,
          (unsigned)status_code,
          (unsigned)ctx->spsr);

    while (true) {
        __asm volatile("nop");
    }
}

extern "C" __attribute__((noinline)) void c_prefetch_abort_handler(const FaultContext* ctx) {
    uint32_t ifsr = ctx->dfsr_ifsr;
    uint32_t status_code = (ifsr & 0x0F) | ((ifsr >> 6) & 0x10);
    bool is_thumb = (ctx->spsr & (1u << 5)) != 0;

    char opcode_str[32];
    if (status_code != 0b00101 && status_code != 0b00111)  // Не Translation Fault
    {
        if (is_thumb) {
            uint16_t opcode = *reinterpret_cast<volatile uint16_t*>(ctx->fault_pc);
            snprintf(opcode_str, sizeof(opcode_str), "0x%04X (16-bit)", (unsigned)opcode);
        } else {
            uint32_t opcode = *reinterpret_cast<volatile uint32_t*>(ctx->fault_pc);
            snprintf(opcode_str, sizeof(opcode_str), "0x%08X (32-bit)", (unsigned)opcode);
        }
    } else {
        snprintf(opcode_str, sizeof(opcode_str), "[UNMAPPED MEMORY]");
    }

    LOG_E("ABORT",
          "\n=== PREFETCH ABORT DETECTED ===\n"
          "Faulting PC : 0x%08x\n"
          "IFAR        : 0x%08x\n"
          "IFSR        : 0x%08x (Status: 0x%02x)\n"
          "SPSR        : 0x%08x (Mode: %s)\n"
          "Opcode @ PC : %s",
          (unsigned)ctx->fault_pc,
          (unsigned)ctx->dfar_ifar,
          (unsigned)ifsr,
          (unsigned)status_code,
          (unsigned)ctx->spsr,
          is_thumb ? "Thumb" : "ARM",
          opcode_str);

    while (true) {
        __asm volatile("nop");
    }
}

static void copy_vector_table() {
    auto* dest = reinterpret_cast<uint32_t*>(AM335X_VECTOR_BASE);
    auto* src = const_cast<uint32_t*>(vec_tbl);

    cp15_vector_base_addr_set(AM335X_VECTOR_BASE);

    for (uint32_t count = 0; count < sizeof(vec_tbl) / sizeof(vec_tbl[0]); count++) {
        dest[count] = src[count];
    }
}

#if AM335X_FREERTOS_LOG_RTT
static void rtt_cache_clean() {
    // Очищаем и инвалидируем кэш для RTT области
    // RTT область: 0x40300000 - 0x40310000 (64KB)
    cp15_D_cache_clean_flush_buff(0x40300000, 0x10000);
    cp15_I_cache_flush_buff(0x40300000, 0x10000);
    cp15_DSB_ISB_sync_barrier();
}

#endif

bool EXAMPLES::InitFreeRtosBoard() {
    copy_vector_table();

#if AM335X_FREERTOS_LOG_RTT
    rtt_cache_clean();
#endif
    if (!App::Logging::init()) return false;
    LOG_I(TAG, "=== AM335x FreeRTOS application starting ===");

    init_memory();

    InitDdrApplicationClocks();

    HAL::INTC::init();  // Initializing the ARM Interrupt Controller.

    Board::init_user_leds();

#if AM335X_FREERTOS_LOG_UART
    Board::get_uart0().init_polling();
#endif
    LOG_I(TAG,
          "Logging ready: RTT=%u UART=%u",
          unsigned(AM335X_FREERTOS_LOG_RTT),
          unsigned(AM335X_FREERTOS_LOG_UART));

    return true;
}
