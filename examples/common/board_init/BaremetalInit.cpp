#include <cstdio>

#include "BoardInit.hpp"
#include "DdrClocks.hpp"
#include "log/log.h"
#include "regs/REGS.hpp"
#include "startup/cp15.h"
#if AM335X_CACHED_INIT_LOG_UART
#include <cstring>

#include "log/sinks/UartSink.hpp"
#else
#include "log/sinks/RttSink.hpp"
#endif
#include "hal/INTC.hpp"
#include "hal/MMU.hpp"
#include "hal/boards/beaglebone_black.hpp"

#define TAG "brd_ini"

extern "C" {
void Entry(void);
void UndefInstHandler(void);
void SVC_Handler(void);
void PrefetchAbortHandler(void);
void DataAbortHandler(void);
void IRQHandler(void);
void FIQHandler(void);
}

static const uint32_t vec_tbl[15] = {0xE59FF018,
                                     0xE59FF018,
                                     0xE59FF018,
                                     0xE59FF018,
                                     0xE59FF018,
                                     0xE24FF008,
                                     0xE59FF014,
                                     0xE59FF014,

                                     reinterpret_cast<uint32_t>(Entry),
                                     reinterpret_cast<uint32_t>(UndefInstHandler),
                                     reinterpret_cast<uint32_t>(SVC_Handler),
                                     reinterpret_cast<uint32_t>(PrefetchAbortHandler),
                                     reinterpret_cast<uint32_t>(DataAbortHandler),
                                     reinterpret_cast<uint32_t>(IRQHandler),
                                     reinterpret_cast<uint32_t>(FIQHandler)};

// The assembly frame is word-aligned. SP is aligned separately before the call.
struct FaultContext {
    uint32_t r0, r1, r2, r3, r4, r5, r6, r7, r8, r9, r10, r11, r12;
    uint32_t fault_pc;
    uint32_t spsr;
    uint32_t dfsr_ifsr;
    uint32_t dfar_ifar;
};

#if AM335X_CACHED_INIT_LOG_UART
static HAL::UART::uart0_t* abort_uart;

static constexpr uint32_t abort_tx_timeout = 5'000'000;

static bool write_abort_text(const char* text) noexcept {
    return abort_uart->put_data_bounded(text, std::strlen(text), abort_tx_timeout);
}

static bool write_abort_register(const char* label, uint32_t value) noexcept {
    static constexpr char digits[] = "0123456789ABCDEF";
    char line[] = "00000000\r\n";
    for (unsigned i = 0; i < 8; ++i)
        line[i] = digits[(value >> (28u - 4u * i)) & 0x0Fu];
    return write_abort_text(label) &&
           abort_uart->put_data_bounded(line, sizeof(line) - 1, abort_tx_timeout);
}

// The Abort stack is small. Use bounded polling and fixed-width hex here.
static void report_uart_abort(const FaultContext& ctx, bool prefetch) noexcept {
    if (abort_uart == nullptr) return;
    HAL::INTC::master_IRQ_disable();
    HAL::INTC::master_FIQ_disable();

    const char* heading = prefetch ? "\r\n[E][ABORT] === PREFETCH ABORT DETECTED ===\r\n"
                                   : "\r\n[E][ABORT] === DATA ABORT DETECTED ===\r\n";
    const uint32_t fsr = ctx.dfsr_ifsr;
    const uint32_t status = (fsr & 0x0Fu) | ((fsr >> 6) & 0x10u);
    if (!write_abort_text(heading) || !write_abort_register("Faulting PC : 0x", ctx.fault_pc) ||
        !write_abort_register(prefetch ? "IFAR (Addr) : 0x" : "DFAR (Addr) : 0x", ctx.dfar_ifar) ||
        !write_abort_register(prefetch ? "IFSR        : 0x" : "DFSR        : 0x", fsr) ||
        !write_abort_register("Status      : 0x", status))
        return;
    (void)write_abort_register("SPSR        : 0x", ctx.spsr);
}
#endif

extern "C" __attribute__((noinline)) void c_data_abort_handler(const FaultContext* ctx) {
#if AM335X_CACHED_INIT_LOG_UART
    report_uart_abort(*ctx, false);
#else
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
#endif

    while (true) {
        __asm volatile("nop");
    }
}

extern "C" __attribute__((noinline)) void c_prefetch_abort_handler(const FaultContext* ctx) {
#if AM335X_CACHED_INIT_LOG_UART
    report_uart_abort(*ctx, true);
#else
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
#endif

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

#if !AM335X_CACHED_INIT_LOG_UART
static void rtt_cache_clean() {
    // Очищаем и инвалидируем кэш для RTT области в OCMC.
    cp15_D_cache_clean_flush_buff(0x40300000, 0x10000);
    cp15_I_cache_flush_buff(0x40300000, 0x10000);
    cp15_DSB_ISB_sync_barrier();
}
#endif

static void echo_uart(char c) {
    Board::get_uart0().put_char(c);
}

bool EXAMPLES::InitBaremetalBoard(const char* banner, BaremetalPeripherals peripherals) {
    copy_vector_table();

#if AM335X_CACHED_INIT_LOG_UART
    // Stabilize the UART clock before registering the sink and logging MMU setup.
    InitDdrApplicationClocks();
    auto& uart = Board::get_uart0();
    if (!uart.set_baudrate(REGS::UART::KBPS_115_2)) return false;
    abort_uart = &uart;
    static HAL::LOG::UartSink<HAL::UART::uart0_t> sink{uart};
    if (!sink.registered()) return false;
#else
    if (!HAL::LOG::rtt_backend_init()) return false;
#endif
    LOG_I(TAG, "%s", banner);

#if !AM335X_CACHED_INIT_LOG_UART
    rtt_cache_clean();
#endif
    init_memory();
#if !AM335X_CACHED_INIT_LOG_UART
    InitDdrApplicationClocks();
#endif

    HAL::INTC::init();
    Board::init_user_leds();
    switch (peripherals) {
        case BaremetalPeripherals::kLeds:
            break;
        case BaremetalPeripherals::kUartAndEdma:
            Board::get_uart0().init_polling();
            HAL::EDMA::module_clock_config();
            HAL::EDMA::init(REGS::EDMA::EVENT_Q0);
            LOG_I(TAG, "UART0 initialized in polling mode");
            LOG_I(TAG, "EDMA initialized");
            break;
        case BaremetalPeripherals::kUartEcho: {
            auto& uart = Board::get_uart0();
            uart.init(echo_uart);
            char startup[] = "\r\n Application started... \r\nUART0 initialized... \r\n";
            uart.put_string(startup);
            break;
        }
    }
    HAL::INTC::master_IRQ_enable();
    return true;
}
