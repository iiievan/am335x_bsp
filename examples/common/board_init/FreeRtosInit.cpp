#include <cstdio>

#include "BoardInit.hpp"
#include "DdrClocks.hpp"
#include "FreeRTOS.h"
#include "drivers/pmic/Tps65217.hpp"
#include "hal/I2C/I2C.hpp"
#include "hal/INTC.hpp"
#include "hal/MMU.hpp"
#include "hal/PERF.hpp"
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

            if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
                FreeRTOS_Tick_Handler();
            }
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

namespace {

uint32_t PreSchedulerNowMs() noexcept {
    static bool initialized = false;
    static uint32_t last_cycles = 0;
    static uint64_t total_cycles = 0;
    static uint32_t cycles_per_ms = 1'000'000u;

    const uint32_t now = HAL::PERF::get_cycle_count();
    if (!initialized) {
        const uint32_t hz = HAL::PERF::get_mpu_freq_hz();
        if (hz >= 1'000'000u) {
            cycles_per_ms = hz / 1000u;
        }
        last_cycles = now;
        total_cycles = 0;
        initialized = true;
        return 0u;
    }

    total_cycles += static_cast<uint32_t>(now - last_cycles);
    last_cycles = now;
    return static_cast<uint32_t>(total_cycles / cycles_per_ms);
}

#if defined(AM335X_CDC_GARLAND)
bool garlandPowerReady = false;
#endif
void ConfigureBeagleBonePmic() noexcept {
    using DRIVERS::PMIC::Tps65217;

    Board::configure_i2c0_pins();

    HAL::I2C::Master i2c0(REGS::I2C::AM335x_I2C_0_BASE);
    const auto init_st = i2c0.init(HAL::I2C::Speed::Standard);
    if (init_st != HAL::I2C::Status::Ok) {
        LOG_W(TAG, "PMIC I2C0 init failed: %s", HAL::I2C::status_name(init_st));
        return;
    }

    // HAL::I2C::Master uses I2C0INT; enable CPU IRQs only for this pre-scheduler step.
    HAL::INTC::master_IRQ_enable();
    Tps65217 pmic(i2c0, PreSchedulerNowMs);
    Tps65217::Config cfg{};
    cfg.vdd_mpu_code = Tps65217::kVddMpu1325mV;
#if defined(AM335X_CDC_GARLAND)
    cfg.usb_limit = Tps65217::UsbCurrentLimit::k500mA;
#else
    cfg.usb_limit = Tps65217::UsbCurrentLimit::k1800mA;
#endif
    cfg.disable_charger = true;
    const auto rep = pmic.ConfigureBeagleBoneBlack(cfg);
    HAL::INTC::master_IRQ_disable();

#if defined(AM335X_CDC_GARLAND)
    garlandPowerReady = rep.ok && (rep.ppath_after & 3u) == 1u;
#endif
    if (rep.ok) {
        LOG_I(TAG,
              "PMIC TPS65217 (id=%02X): STATUS=%02X PPATH=%02X->%02X(IUSB=%umA) "
              "CHG1=%02X->%02X DCDC2=%02X->%02X(%umV) PGOOD=%02X",
              unsigned(rep.chip_id),
              unsigned(rep.status),
              unsigned(rep.ppath_before),
              unsigned(rep.ppath_after),
              unsigned(Tps65217::UsbLimitMa(cfg.usb_limit)),
              unsigned(rep.chg1_before),
              unsigned(rep.chg1_after),
              unsigned(rep.dcdc2_before),
              unsigned(rep.dcdc2_after),
              unsigned(Tps65217::DecodeDcdcMv(rep.dcdc2_after)),
              unsigned(rep.pgood_after));
    } else {
        LOG_W(TAG,
              "PMIC TPS65217 config failed (%s, id=%02X, DCDC2=%02X->%02X, slew_to=%u)",
              HAL::I2C::status_name(rep.i2c_status),
              unsigned(rep.chip_id),
              unsigned(rep.dcdc2_before),
              unsigned(rep.dcdc2_after),
              unsigned(rep.slew_timed_out));
    }
}

}  // namespace

bool EXAMPLES::InitFreeRtosBoard() {
    copy_vector_table();

#if AM335X_FREERTOS_LOG_RTT
    rtt_cache_clean();
#endif
    if (!App::Logging::init()) return false;
    LOG_I(TAG, "=== AM335x FreeRTOS application starting ===");

    init_memory();

    // Bring up CORE/PER/interface clocks first (48 MHz for UART0 & I2C0, PER SD_DIV=4)
    // so PMIC can raise VDD_MPU to 1.325 V and set the target USB limit before locking MPU at 1 GHz.
    InitDdrPeripheralClocks();

    HAL::INTC::init();  // Initializing the ARM Interrupt Controller.

    Board::init_user_leds();

#if AM335X_FREERTOS_LOG_UART
    Board::get_uart0().init_polling();
#endif
    LOG_I(TAG,
          "Logging ready: RTT=%u UART=%u",
          unsigned(AM335X_FREERTOS_LOG_RTT),
          unsigned(AM335X_FREERTOS_LOG_UART));

    ConfigureBeagleBonePmic();
#if defined(AM335X_CDC_GARLAND)
    if (!garlandPowerReady) {
        LOG_E(TAG, "PMIC setup or IUSB=500 mA readback failed, stopping before MPU PLL");
        return false;
    }
#endif
    InitMpuPll();

    return true;
}
