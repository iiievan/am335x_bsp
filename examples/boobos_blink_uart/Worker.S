.syntax unified
.cpu cortex-a8
.fpu neon
.arm
.text
.global boob_worker
.type boob_worker,%function
boob_worker:
    ldr r0, =boob_work
    ldr r1, =0xb00b0501
    ldr r2, =0x55aa33cc
    vmov d0, r1, r2
    vmov d31, r2, r1
1:
    vmov r3, r4, d0
    cmp r3, r1
    cmpeq r4, r2
    bne 2f
    vmov r3, r4, d31
    cmp r3, r2
    cmpeq r4, r1
    bne 2f
    ldr r5, [r0]
    add r5, r5, #1
    str r5, [r0]
.global boob_worker_checkpoint
boob_worker_checkpoint:
    b 1b
2:
    mov r0, #17
    b boob_panic
