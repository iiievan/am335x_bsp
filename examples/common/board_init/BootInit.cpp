/*=======================================================================*/
/*  Includes                                                             */
/*=======================================================================*/
#include "BoardInit.hpp"
#include "log/log.h"
#include "regs/REGS.hpp"
#include "startup/cp15.h"
#if AM335X_BOOT_LOG_RTT
#include "log/sinks/RttSink.hpp"
#endif
#if AM335X_BOOT_DDR_LAB
#include "ddr_calibration.hpp"
#include "ddr_lab_profile.hpp"
#endif
#include "hal/BootControl.hpp"
#include "hal/INTC.hpp"
#include "hal/boards/beaglebone_black.hpp"
#include "hal/sysTimer.hpp"
// #include "hal/MMU.hpp"
#include <cstdio>

#include "hal/CACHE.hpp"

#define DDR_TEST_SIZE (32 * 1024 * 1024)
#define TAG "brd_ini"

#define DLY_100US (10160)  // 11830

extern "C" {
extern uint32_t am335x_rom_boot_params_ptr;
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

#if !AM335X_BOOT_DDR_LAB
static void mpu_pll_init();
#endif
static void core_pll_init();
static void per_pll_init();
static bool ddr_pll_init();
static void interface_clocks_init();
static bool ddr_init();
#if !AM335X_BOOT_DDR_LAB
static bool ddr_check();
#endif

#ifndef AM335X_BOOT_UART_BREAK_MS
#define AM335X_BOOT_UART_BREAK_MS 350u
#endif

static HAL::BootControl::RomBootInfo g_rom_boot_info{};

const HAL::BootControl::RomBootInfo& EXAMPLES::GetRomBootInfo() noexcept {
    return g_rom_boot_info;
}

[[maybe_unused]] static void boot_busy_wait_ms(uint32_t ms) noexcept {
#if defined(__arm__)
    // With I-Cache OFF in MLO at ~500 MHz (TI ROM default MPU PLL), 2-instruction loop ~20 ns/iter.
    while (ms-- > 0u) {
        uint32_t loops = 50000u;
        __asm volatile(
            "1:\n\t"
            "subs %0, %0, #1\n\t"
            "bne 1b\n\t"
            : "+r"(loops)
            :
            : "cc");
    }
#else
    (void)ms;
#endif
}

#if !AM335X_BOOT_DDR_LAB
[[noreturn]] static void enter_jtag_debug_park(const char* reason) noexcept {
    // Keep IRQs/FIQs masked, MMU/caches OFF, WDT1 OFF, and DDR3 untouched so J-Link / Ozone
    // (AM335x_DDR_Init.jlinkscript) can initialize PLL/DDR and load any ELF cleanly.
    (void)HAL::BootControl::DisableWatchdog1();

#if AM335X_BOOT_LOG_UART
    auto& uart0 = Board::get_uart0();
    uart0.put_string(const_cast<char*>("\r\n=== MLO JTAG DEBUG MODE (SRAM, WDT1 OFF, DDR untouched) ===\r\n"));
    uart0.put_string(const_cast<char*>("Trigger: "));
    uart0.put_string(const_cast<char*>(reason));
    uart0.put_string(const_cast<char*>("\r\nReady for J-Link / Ozone. Sending 'C' (press 'r' to reboot)...\r\n"));
#else
    (void)reason;
#endif

    Board::USR0.set();
    Board::USR1.clear();
    Board::USR2.set();
    Board::USR3.clear();

    uint32_t phase = 0u;
    for (;;) {
        if ((phase % 4u) == 0u) {
#if AM335X_BOOT_LOG_UART
            Board::get_uart0().put_char('C');
#endif
        }
        Board::USR0.toggle();
        Board::USR1.toggle();
        Board::USR2.toggle();
        Board::USR3.toggle();
        ++phase;

        for (uint32_t step = 0; step < 25u; ++step) {
            boot_busy_wait_ms(10u);
#if AM335X_BOOT_LOG_UART
            auto& uart0 = Board::get_uart0();
            while (uart0.rx_data_available()) {
                const char ch = uart0.get_char();
                if (ch == 'r' || ch == 'R') {
                    uart0.put_string(const_cast<char*>("\r\nRebooting via WARM reset...\r\n"));
                    boot_busy_wait_ms(20u);
                    HAL::BootControl::TriggerWarmReset();
                }
            }
#endif
        }
    }
}

static bool poll_uart_debug_break(uint32_t window_ms) noexcept {
#if AM335X_BOOT_LOG_UART && AM335X_BOOT_FROM_SD
    if (window_ms == 0u) {
        return false;
    }
    auto& uart0 = Board::get_uart0();
    auto is_break_key = [](char ch) noexcept -> bool {
        return ch == 0x03 || ch == 'd' || ch == 'D' || ch == 'c' || ch == 'C';
    };
    while (uart0.rx_data_available()) {
        if (is_break_key(uart0.get_char())) {
            return true;
        }
    }
    uart0.put_string(const_cast<char*>("\r\nMLO: press 'd' or Ctrl+C for JTAG debug...\r\n"));
    for (uint32_t elapsed = 0; elapsed < window_ms; elapsed += 10u) {
        boot_busy_wait_ms(10u);
        while (uart0.rx_data_available()) {
            if (is_break_key(uart0.get_char())) {
                return true;
            }
        }
    }
    return false;
#else
    (void)window_ms;
    return false;
#endif
}
#endif

extern HAL::TIMERS::sysTimer<SYST_t> sys_time;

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

#if AM335X_BOOT_LOG_RTT
static void rtt_cache_clean() {
    // Очищаем и инвалидируем кэш для RTT области
    // RTT область: 0x40300000 - 0x40310000 (64KB)
    cp15_D_cache_clean_flush_buff(0x40300000, 0x10000);
    cp15_I_cache_flush_buff(0x40300000, 0x10000);
    cp15_DSB_ISB_sync_barrier();
}

#endif

bool EXAMPLES::InitBootBoard() {
    // Capture TI ROM Booting Parameters (r0) before copy_vector_table() touches 0x4030FC00.
    g_rom_boot_info = HAL::BootControl::ParseRomBootParams(am335x_rom_boot_params_ptr);

    copy_vector_table();

#if AM335X_BOOT_LOG_RTT
    if (!HAL::LOG::rtt_backend_init()) return false;
#endif
    LOG_I(TAG, "=== AM335x Boot Loader Starting ===");
    cp15_MMU_disable();
    cp15_D_cache_disable();
    cp15_I_cache_disable();

    cp15_DSB_ISB_sync_barrier();

#if AM335X_BOOT_LOG_RTT
    rtt_cache_clean();
#endif

    core_pll_init();
    per_pll_init();
    interface_clocks_init();

    // Disable TI ROM's WDT1 cleanly (TRM §20.4.3.8) before any JTAG debug park or DDR bring-up.
    if (!HAL::BootControl::DisableWatchdog1()) {
        LOG_E(TAG, "WDT1 stop failed");
#if AM335X_BOOT_DDR_LAB
        return false;
#endif
    }

    Board::init_user_leds();

#if AM335X_BOOT_LOG_UART
    Board::get_uart0().init_polling();
#endif

#if !AM335X_BOOT_DDR_LAB
    // Early JTAG debug entry BEFORE touching MPU/DDR PLLs, EMIF0, VTP, or enabling IRQs.
    if (HAL::BootControl::ConsumeJtagDebugRequest()) {
        enter_jtag_debug_park("RTC_SCRATCH0 ('debug' CLI)");
    }
    if (poll_uart_debug_break(AM335X_BOOT_UART_BREAK_MS)) {
        enter_jtag_debug_park("UART0 break key");
    }
    mpu_pll_init();
#else
    LOG_I(TAG, "DDR lab: locking DDR DPLL");
#endif

    if (!ddr_pll_init()) return false;

#if AM335X_BOOT_LOG_RTT
    LOG_CHECK_MODULE_SIZE(REGS::INTC::AM335x_INTC_Type, 0x2FC);
    LOG_CHECK_MODULE_SIZE(REGS::DMTIMER::AM335x_DMTIMER_Type, 0x58);
    LOG_CHECK_MODULE_SIZE(REGS::DMTIMER1MS::AM335x_DMTIMER1MS_Type, 0x58);
    LOG_CHECK_MODULE_SIZE(REGS::RTC::AM335x_RTC_Type, 0x9C);
    LOG_CHECK_MODULE_SIZE(REGS::UART::AM335x_UART_Type, 0x84);
#endif
    HAL::INTC::init();             // Initializing the ARM Interrupt Controller.
    HAL::TIMERS::sys_time.init();  // setup system timer for 1ms interrupt

    HAL::INTC::master_IRQ_enable();

#if AM335X_BOOT_LOG_UART
    Board::get_uart0().put_string((char*)"\r\nbootloader started... \r\n");
    Board::get_uart0().put_string((char*)"UART0 initialized... \r\n");
#endif
    if (!ddr_init()) return false;

    using namespace REGS::EMIF;
    const auto& emif = *AM335x_EMIF0;

    if (!emif.is_phy_ready()) {
        LOG_E(TAG, "EMIF PHY initialization failed!");
        return false;
    }

#if AM335X_BOOT_DDR_LAB
    return ddr_run_calibration();
#else
    if (!ddr_check()) {
        LOG_E(TAG, "DDR check failed!");
        return false;
    }

    LOG_I(TAG, "DDR initialization successful!");

    return true;
#endif
}

#if !AM335X_BOOT_DDR_LAB
static void mpu_pll_init() {
    using namespace REGS::PRCM;
    auto& wkup = *AM335x_CM_WKUP;

    // Switch dpll mpu to bypass mode and  wait for bypass status
    wkup.CLKMODE_DPLL_MPU.reg = DPLL_MNBYPASS;
    while (wkup.IDLEST_DPLL_MPU.b.ST_MN_BYPASS == 0) {}

    // configure divider and multipler
    // DPLL_MULT = 1000, DPLL_DIV = 23 (actual division factor is N+1)
    // 24MHz*1000/24 = 1GHz
    wkup.CLKSEL_DPLL_MPU.reg = (1000 << 8) | (23);

    wkup.DIV_M2_DPLL_MPU.b.DPLL_CLKOUT_DIV = 1u;

    // Lock dpll mpu and  wait locking status
    wkup.CLKMODE_DPLL_MPU.reg = DPLL_LOCKMODE;
    while (wkup.IDLEST_DPLL_MPU.b.DPLL == 0) {}
}

#endif

// Core PLL Configuration based on AM335x TRM 8.1.6.7.1
// All values based on AM335x TRM Table 8-22 Core PLL Typical Frequencies OPP100
// clock source is 24MHz crystal on OSC0-IN (BBB schematic page 3)
static void core_pll_init() {
    using namespace REGS::PRCM;
    auto& wkup = *AM335x_CM_WKUP;

    // Switch dpll core to bypass mode and wait to baypass status
    wkup.CLKMODE_DPLL_CORE.b.DPLL_EN = DPLL_MNBYPASS;
    while (wkup.IDLEST_DPLL_CORE.b.ST_MN_BYPASS == 0) {}

    // AM335x TRM Table 8-22 (Core PLL OPP100, 24 MHz OSC0):
    // CLKOUTX2 = 2 * M / (N + 1) * 24 MHz = 2 * 1000 / 24 * 24 MHz = 2000 MHz
    // M4 = 10 -> 200 MHz (L3F = 200 MHz, L3S = 100 MHz), M5 = 8 -> 250 MHz, M6 = 4 -> 500 MHz
    wkup.CLKSEL_DPLL_CORE.reg = (1000u << 8) | 23u;

    wkup.DIV_M4_DPLL_CORE.b.HSDIVIDER_CLKOUT1_DIV = 10u;
    wkup.DIV_M5_DPLL_CORE.b.HSDIVIDER_CLKOUT2_DIV = 8u;
    wkup.DIV_M6_DPLL_CORE.b.HSDIVIDER_CLKOUT3_DIV = 4u;

    // Lock dpll core and wait locking status
    wkup.CLKMODE_DPLL_CORE.b.DPLL_EN = DPLL_LOCKMODE;
    while (wkup.IDLEST_DPLL_CORE.b.ST_DPLL_CLK == 0) {}
}

// PER PLL Configuration based on AM335x TRM 8.1.6.8.1
// All values based on AM335x TRM Table 8-24 PER PLL Typical Frequencies OPP100
// clock source is 24MHz crystal on OSC0-IN (BBB schematic page 3)
static void per_pll_init() {
    using namespace REGS::PRCM;
    auto& wkup = *AM335x_CM_WKUP;

    // Switch dpll per to bypas mode and wait bypass status
    wkup.CLKMODE_DPLL_PER.b.DPLL_EN = PER_MNBYPASS;
    while (wkup.IDLEST_DPLL_PER.b.ST_MN_BYPASS == 0) {}

    // AM335x TRM 8.1.6.8.1 (Table 8-24): DPLL_MULT = 960, DPLL_DIV = 23, DPLL_SD_DIV = ceil(960 / 250) = 4
    wkup.CLKSEL_DPLL_PERIPH.reg = (4u << 24) | (960u << 8) | 23u;
    wkup.DIV_M2_DPLL_PER.b.DPLL_CLKOUT_DIV = 5u;

    // Lock dpll per and wait locking status
    wkup.CLKMODE_DPLL_PER.b.DPLL_EN = PER_LOCKMODE;
    while (wkup.IDLEST_DPLL_PER.b.ST_DPLL_CLK == 0) {}
}

// DDR PLL Configuration based on AM335x TRM 8.1.6.11.1
// 400MHz based on Table 5-5 of AM335x datasheet DDR3L max frequency
// clock source is 24MHz crystal on OSC0-IN (BBB schematic page 3)
static bool ddr_pll_init() {
    using namespace REGS::PRCM;
    auto& wkup = *AM335x_CM_WKUP;

    // Switch dpll ddr to bypas mode and wait bypass status
    wkup.CLKMODE_DPLL_DDR.b.DPLL_EN = DPLL_MNBYPASS;
    for (unsigned retry = 0; wkup.IDLEST_DPLL_DDR.b.ST_MN_BYPASS == 0; ++retry) {
        if (retry == 1'000'000u) {
            LOG_E(TAG, "DDR DPLL did not enter bypass");
            return false;
        }
    }

    // configure divider and multipler
    // DPLL_MULT = 400, DPLL_DIV = 23 (actual division factor is N+1)
    // 24MHz*400/24 = 400MHz
    wkup.CLKSEL_DPLL_DDR.reg = (400 << 8) | (23);

    wkup.DIV_M2_DPLL_DDR.b.DPLL_CLKOUT_DIV = 0x0;
    wkup.DIV_M2_DPLL_DDR.b.DPLL_CLKOUT_DIV |= 0x1;

    // Lock dpll ddr and wait locking status
    wkup.CLKMODE_DPLL_DDR.b.DPLL_EN = DPLL_LOCKMODE;
    for (unsigned retry = 0; wkup.IDLEST_DPLL_DDR.b.ST_DPLL_CLK == 0; ++retry) {
        if (retry == 1'000'000u) {
            LOG_E(TAG, "DDR DPLL did not lock");
            return false;
        }
    }
    return true;
}

static void interface_clocks_init() {
    using namespace REGS::PRCM;
    auto& per = *AM335x_CM_PER;
    auto& wkup = *AM335x_CM_WKUP;

#if AM335X_BOOT_LOG_RTT
    LOG_CHECK_MODULE_SIZE(AM335x_CM_PER_Type, 0x150);
    LOG_CHECK_MODULE_SIZE(AM335x_CM_WKUP_Type, 0xD8);
#endif

    wkup.CONTROL_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
    per.L4LS_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
    per.L3_CLKCTRL.b.MODULEMODE = MODULEMODE_ENABLE;
    wkup.CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
    per.L4LS_CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
    per.L3S_CLKSTCTRL.b.CLKTRCTRL = SW_WKUP;
}



static bool ddr_init() {
    using namespace REGS::CONTROL_MODULE;
    using namespace REGS::EMIF;
    using namespace REGS::PRCM;
    auto& per = *AM335x_CM_PER;
    auto& cm = *AM335x_CONTROL_MODULE;
    auto& emif = *AM335x_EMIF0;
    auto& phy = *AM335x_DDR23mPHY;

#if AM335X_BOOT_LOG_RTT
    LOG_CHECK_MODULE_SIZE(AM335x_CTRL_MODULE_Type, 0x1444);
#endif
    per.EMIF_CLKCTRL.reg = MODULEMODE_ENABLE;
    per.EMIF_FW_CLKCTRL.reg = MODULEMODE_ENABLE;

    // EMIF is independent of MMC0. JTAG startup may leave MMC0 clocked off.
    for (unsigned retry = 0; per.L3_CLKSTCTRL.b.CLKACTIVITY_EMIF_GCLK != CLK_ACT; ++retry) {
        if (retry == 1'000'000u) {
            LOG_E(TAG, "EMIF clock did not become active");
            return false;
        }
    }

    // Note beaglebone black does not have VTT termination
    // initialize virtual temperature process compensation
    cm.vtp_ctrl.reg |= 0x40;
    cm.vtp_ctrl.reg &= ~0x1;
    cm.vtp_ctrl.reg |= 0x1;

    for (unsigned retry = 0; cm.vtp_ctrl.b.ready != 0x1; ++retry) {
        if (retry == 1'000'000u) {
            LOG_E(TAG, "DDR VTP did not become ready");
            return false;
        }
    }

    phy.CMD0_CTRL_SLAVE_RATIO_0.reg = DDR3_CMD_SLAVE_RATIO;
    phy.CMD0_INVERT_CLKOUT_0.reg = DDR3_CMD_INVERT_CLKOUT;  // Core clock not inverted
    phy.CMD1_CTRL_SLAVE_RATIO_0.reg = DDR3_CMD_SLAVE_RATIO;
    phy.CMD1_INVERT_CLKOUT_0.reg = DDR3_CMD_INVERT_CLKOUT;  // Core clock not inverted
    phy.CMD2_CTRL_SLAVE_RATIO_0.reg = DDR3_CMD_SLAVE_RATIO;
    phy.CMD2_INVERT_CLKOUT_0.reg = DDR3_CMD_INVERT_CLKOUT;  // Core clock not inverted

#if AM335X_BOOT_DDR_LAB
    const auto& lane0 = BootDdrLab::lanes[0];
    const auto& lane1 = BootDdrLab::lanes[1];
#else
    struct Lane {
        uint32_t rd_dqs, fifo_we, wr_dqs, wr_data;
    };
    constexpr Lane lane0{DDR3_DATA0_RD_DQS_SLAVE_RATIO,
                         DDR3_DATA0_FIFO_WE_SLAVE_RATIO,
                         DDR3_DATA0_WR_DQS_SLAVE_RATIO,
                         DDR3_DATA0_WR_DATA_SLAVE_RATIO};
    const auto& lane1 = lane0;
#endif

    phy.DATA0_RD_DQS_SLAVE_RATIO_0.reg = lane0.rd_dqs;
    phy.DATA0_WR_DQS_SLAVE_RATIO_0.reg = lane0.wr_dqs;
    phy.DATA0_FIFO_WE_SLAVE_RATIO_0.reg = lane0.fifo_we;
    phy.DATA0_WR_DATA_SLAVE_RATIO_0.reg = lane0.wr_data;
    phy.DATA1_RD_DQS_SLAVE_RATIO_0.reg = lane1.rd_dqs;
    phy.DATA1_WR_DQS_SLAVE_RATIO_0.reg = lane1.wr_dqs;
    phy.DATA1_FIFO_WE_SLAVE_RATIO_0.reg = lane1.fifo_we;
    phy.DATA1_WR_DATA_SLAVE_RATIO_0.reg = lane1.wr_data;

    cm.ddr_cmd0_ioctrl.reg = DDR3_IOCTRL_VALUE;
    cm.ddr_cmd1_ioctrl.reg = DDR3_IOCTRL_VALUE;
    cm.ddr_cmd2_ioctrl.reg = DDR3_IOCTRL_VALUE;
    cm.ddr_data0_ioctrl.reg = DDR3_IOCTRL_VALUE;
    cm.ddr_data1_ioctrl.reg = DDR3_IOCTRL_VALUE;

    cm.ddr_io_ctrl.reg &= ~0x10000000;
    cm.ddr_cke_ctrl.reg |= 0x1;

#if AM335X_BOOT_DDR_LAB
    // TI SPRZ360I Advisory 1.0.19: use software leveling.
    emif.RDWRLVL_RAMP_CTRL.reg = 0u;
#endif
    emif.DDR_PHY_CTRL_1.reg = DDR3_READ_LATENCY;
    emif.DDR_PHY_CTRL_1_SHDW.reg = DDR3_READ_LATENCY;
    emif.DDR_PHY_CTRL_2.reg = DDR3_READ_LATENCY;
    emif.SDRAM_TIM_1.reg = DDR3_SDRAM_TIMING1;
    emif.SDRAM_TIM_1_SHDW.reg = DDR3_SDRAM_TIMING1;
    emif.SDRAM_TIM_2.reg = DDR3_SDRAM_TIMING2;
    emif.SDRAM_TIM_2_SHDW.reg = DDR3_SDRAM_TIMING2;
    emif.SDRAM_TIM_3.reg = DDR3_SDRAM_TIMING3;
    emif.SDRAM_TIM_3_SHDW.reg = DDR3_SDRAM_TIMING3;
    emif.SDRAM_REF_CTRL.reg = DDR3_REF_CTRL;
    emif.SDRAM_REF_CTRL_SHDW.reg = DDR3_REF_CTRL;
    emif.ZQ_CONFIG.reg = DDR3_ZQ_CONFIG;
    emif.SDRAM_CONFIG.reg = DDR3_SDRAM_CONFIG;
    cp15_DSB_barrier();
    return true;
}

#if !AM335X_BOOT_DDR_LAB
// Read and write a sample of addresses in DDR.
static bool ddr_check() {
    using namespace REGS::EMIF;

    cp15_D_cache_disable();
    cp15_I_cache_disable();
    cp15_TLB_invalidate();

    cp15_DSB_ISB_sync_barrier();
    uint32_t i;
    volatile uint32_t* ddr = (uint32_t*)DDR_START;

    for (i = 0; i < DDR_TEST_SIZE / 4; i += 1024) {
        ddr[i] = 0x55555555;
    }

    cp15_DSB_barrier();
    for (i = 0; i < DDR_TEST_SIZE / 4; i += 1024) {
        if (ddr[i] != 0x55555555) return false;
    }

    for (i = 0; i < DDR_TEST_SIZE / 4; i += 1024) {
        ddr[i] = 0xAAAAAAAA;
    }

    cp15_DSB_barrier();
    for (i = 0; i < DDR_TEST_SIZE / 4; i += 1024) {
        if (ddr[i] != 0xAAAAAAAA) return false;
    }

    // Адресный тест
    for (i = 0; i < DDR_TEST_SIZE / 4; i += 1024) {
        ddr[i] = i;
    }

    cp15_DSB_barrier();
    for (i = 0; i < DDR_TEST_SIZE / 4; i += 1024) {
        if (ddr[i] != i) return false;
    }

    return true;
}
#endif
