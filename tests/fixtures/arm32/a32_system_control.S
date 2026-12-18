/* Flat A32 image. Start at zero in SVC. Vector tables are 32-byte aligned. */
.syntax unified
.arm
.text
.global _start
_start:
    mrc p15, 0, r4, c0, c0, 0
    mov r0, #0x2000
    mcr p15, 0, r0, c12, c0, 0
    isb sy
    mov r1, #0x2000
    svc #1
    msr cpsr_c, #0x10
    mrc p15, 0, r5, c1, c0, 0
    mov r1, #0x3000
    svc #2
    svc #3
    mcr p15, 0, r0, c7, c5, 4
    mov r7, #0x5a
    /* Completion at 0x34. */
.org 0x2004
    movs pc, lr
.org 0x2008
    mrc p15, 0, r6, c0, c0, 5
    mcr p15, 0, r1, c12, c0, 0
    isb sy
    movs pc, lr
.org 0x3004
    movs pc, lr
.org 0x3008
    movs pc, lr
