.syntax unified
.cpu cortex-a8
.fpu neon
.arm
.text

// Keep the caller's AAPCS state under the local pair {pattern, remaining}.
// Each pattern is 80 words: D0..D31, FPSCR, NZCV, R0..R12, LR.
.global bench_probe
.type bench_probe,%function
bench_probe:
    push {r4-r11,lr}
    vmrs r2, fpscr
    push {r2}
    vpush {d8-d15}
    push {r0,r1}
1:
    ldr lr, [sp]
    vldmia lr!, {d0-d15}
    vldmia lr!, {d16-d31}
    ldmia lr!, {r0,r1}
    vmsr fpscr, r0
    msr APSR_nzcvq, r1
    ldmia lr, {r0-r12,lr}
    svc #0
    // No flag-changing instruction allowed before the snapshot.
    push {r0-r12,lr}
    vmrs r2, fpscr
    mrs r3, cpsr
    and r3, r3, #0xf0000000
    push {r2,r3}
    vpush {d16-d31}
    vpush {d0-d15}
    mov r0, sp
    ldr r1, [sp,#320]
    bl bench_check
    add sp, sp, #320
    ldr r1, [sp,#4]
    subs r1, r1, #1
    str r1, [sp,#4]
    bne 1b
    pop {r0,r1}
    vpop {d8-d15}
    pop {r2}
    vmsr fpscr, r2
    pop {r4-r11,pc}

// No cooperative calls. Only a timer IRQ can resume the sleeping high task.
.global bench_idle
.type bench_idle,%function
bench_idle:
    ldr r0, =bench_work
2:
    ldr r1, [r0]
    add r1, r1, #1
    str r1, [r0]
    b 2b
