@******************************************************************************
@ startup.s - Startup code for GCC
@******************************************************************************

.global Entry
.global __libc_init_array
.global main

.global __svc_stack_end
.global __abt_stack_end
.global __und_stack_end
.global __fiq_stack_end
.global __irq_stack_end
.global __stack_end

.global __bss_start
.global __bss_end

.equ MODE_MSK, 0x1F
.equ MODE_USR, 0x10
.equ MODE_FIQ, 0x11
.equ MODE_IRQ, 0x12
.equ MODE_SVC, 0x13
.equ MODE_ABT, 0x17
.equ MODE_UND, 0x1B
.equ MODE_SYS, 0x1F
.equ I_BIT, 0x80
.equ F_BIT, 0x40

.section .text.startup, "ax"
.code 32

Entry:
    MOV r10, r0                   @ Preserve TI ROM Booting Parameters pointer (r0)
    MRS r0, cpsr
    ORR r0, r0, #(I_BIT | F_BIT)
    MSR cpsr_c, r0

    @ Ozone can restart at Entry with the previous identity map still active.
    @ Use physical addresses before clearing BSS, which holds the table.
    MRC p15, 0, r1, c1, c0, #0
    BIC r1, r1, #0x5              @ SCTLR.M and SCTLR.C
    DSB
    MCR p15, 0, r1, c1, c0, #0
    ISB

    @ === Установка стеков для всех режимов ===

    @ SVC режим
    MRS r0, cpsr
    BIC r0, r0, #MODE_MSK
    ORR r0, r0, #(MODE_SVC | I_BIT | F_BIT)
    MSR cpsr_c, r0
    LDR sp, =__svc_stack_end

    @ ABT режим
    MRS r0, cpsr
    BIC r0, r0, #MODE_MSK
    ORR r0, r0, #(MODE_ABT | I_BIT | F_BIT)
    MSR cpsr_c, r0
    LDR sp, =__abt_stack_end

    @ UND режим
    MRS r0, cpsr
    BIC r0, r0, #MODE_MSK
    ORR r0, r0, #(MODE_UND | I_BIT | F_BIT)
    MSR cpsr_c, r0
    LDR sp, =__und_stack_end

    @ FIQ режим
    MRS r0, cpsr
    BIC r0, r0, #MODE_MSK
    ORR r0, r0, #(MODE_FIQ | I_BIT | F_BIT)
    MSR cpsr_c, r0
    LDR sp, =__fiq_stack_end

    @ IRQ режим
    MRS r0, cpsr
    BIC r0, r0, #MODE_MSK
    ORR r0, r0, #(MODE_IRQ | I_BIT | F_BIT)
    MSR cpsr_c, r0
    LDR sp, =__irq_stack_end

    @ System режим (для C кода)
    MRS r0, cpsr
    BIC r0, r0, #MODE_MSK
    ORR r0, r0, #(MODE_SYS | I_BIT | F_BIT)
    MSR cpsr_c, r0
    LDR sp, =__stack_end

    @ === Базовые настройки кэшей ===

    @ Invalidate Branch Prediction
    MOV r0, #0
    MCR p15, 0, r0, c7, c5, #6
    ISB

    @ Invalidate instruction cache
    MOV r0, #0
    MCR p15, 0, r0, c7, c5, #0

    @ Invalidate Data Cache
    BL BSP_DCacheInvalidateAll

    @ Set domain access
    LDR r0, =0x55555555
    MCR p15, 0, r0, c3, c0, #0

    @ === Enable VFP/NEON (как __iar_init_vfp) ===
    MRC p15, 0, r1, c1, c0, #2
    ORR r1, r1, #(0xF << 20)
    MCR p15, 0, r1, c1, c0, #2
    MOV r1, #0
    MCR p15, 0, r1, c7, c5, #4
    MOV r0, #0x40000000
    VMSR FPEXC, r0

    @ === Очистка BSS ===
    LDR r0, =__bss_start
    LDR r1, =__bss_end
    MOV r2, #0
clear_bss:
    STR r2, [r0], #4
    CMP r0, r1
    BLO clear_bss

    @ Save preserved TI ROM Booting Parameters pointer (r10) after BSS clear
    LDR r0, =am335x_rom_boot_params_ptr
    STR r10, [r0]

    @ === Вызов C++ конструкторов ===
    LDR r0, =__libc_init_array
    BLX r0

    @ === Вход в main ===
    BL main

    @ Бесконечный цикл
loop:
    WFI
    B loop

@******************************************************************************
@ BSP_DCacheInvalidateAll
@******************************************************************************
BSP_DCacheInvalidateAll:
    MOV r0, #0x1FF
dcache_loop1:
    MOV r1, #0x00000003
dcache_loop2:
    MOV r2, r1, LSL #30
    ADD r2, r2, r0, LSL #5
    MCR p15, 0, r2, c7, c6, #2
    SUBS r1, r1, #1
    BGE dcache_loop2
    SUBS r0, r0, #1
    BGE dcache_loop1
    DSB
    BX lr

.section .bss
.align 2
.global am335x_rom_boot_params_ptr
am335x_rom_boot_params_ptr:
    .word 0

.end
