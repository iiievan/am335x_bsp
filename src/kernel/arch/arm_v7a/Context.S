.syntax unified
.cpu cortex-a8
.fpu neon
.arm
.section .text.boobos,"ax",%progbits
.balign 32
.global boob_vectors
boob_vectors:
    b Entry
    b .Lundef
    b boob_svc
    b .Lprefetch
    b .Ldata
    b .Lreserved
    b boob_irq
    b .Lfiq

// VBAR points directly into the linked image. Use low vectors and A32 handlers.
.global boob_install
.type boob_install,%function
boob_install:
    cpsid if
    ldr r0, =boob_vectors
    dsb sy
    mcr p15, 0, r0, c12, c0, 0
    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #(1 << 13)
    bic r0, r0, #(1 << 30)
    mcr p15, 0, r0, c1, c0, 0
    isb
    bx lr

// Exceptions only from SYS. Save on the interrupted SYS stack, then run C++
// on the banked SVC stack. No C call before saving all FP/SIMD state.
.macro save_context reason
    cpsid if
    srsdb sp!, #0x1f
    cps #0x1f
    push {r0-r12,lr}
    vmrs r2, fpscr
    vmrs r3, fpexc
    push {r2,r3}
    vpush {d16-d31}
    vpush {d0-d15}
    mov r0, sp
    mov r1, #\reason
    cps #0x13
    clrex
    bl boob_dispatch
    b boob_restore
.endm

.global boob_irq
.type boob_irq,%function
boob_irq:
#ifdef BOOBOS_BENCH
    // Banked IRQ stack. Capture time before the full SYS context save.
    push {r0,r1}
    isb
    mrc p15, 0, r0, c9, c13, 0
    ldr r1, =bench_irq_entry
    str r0, [r1]
    pop {r0,r1}
#endif
    sub lr, lr, #4
    save_context 1
.global boob_svc
.type boob_svc,%function
boob_svc:
    save_context 0

.global boob_restore
.type boob_restore,%function
boob_restore:
    cpsid if, #0x1f
    mov sp, r0
    vpop {d0-d15}
    vpop {d16-d31}
    pop {r2,r3}
    vmsr fpscr, r2
    vmsr fpexc, r3
    pop {r0-r12,lr}
.global boob_rfe
boob_rfe:
    rfeia sp!

// r0 = call number, r1 = argument. Both survive in the interrupted frame.
.global boob_call
.type boob_call,%function
boob_call:
    svc #0
    bx lr

// Fault snapshot for Ozone. Avoid stack, heap, UART and C runtime.
.Lundef:    mov r0, #1
            sub lr, lr, #4
            b .Lfault
.Lprefetch: mov r0, #3
            sub lr, lr, #4
            b .Lfault
.Ldata:     mov r0, #4
            sub lr, lr, #8
            b .Lfault
.Lreserved: mov r0, #5
            b .Lfault
.Lfiq:      mov r0, #7
.Lfault:
    cpsid if
    ldr r1, =boob_fault
    str r0, [r1]
    str lr, [r1,#4]
    mrs r2, spsr
    str r2, [r1,#8]
    mrc p15, 0, r2, c5, c0, 0
    str r2, [r1,#12]
    mrc p15, 0, r2, c6, c0, 0
    str r2, [r1,#16]
    mrc p15, 0, r2, c5, c0, 1
    str r2, [r1,#20]
    mrc p15, 0, r2, c6, c0, 2
    str r2, [r1,#24]
    dsb sy
.global boob_fault_stop
boob_fault_stop:
    b boob_fault_stop
