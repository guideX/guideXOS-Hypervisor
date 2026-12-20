.syntax unified
.arm
.text
.global _start
_start:
    mrc p15, 0, r8, c0, c0, 0
    mov r0, #0x2000
    mcr p15, 0, r0, c12, c0, 0
    isb
    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #2
    mcr p15, 0, r0, c1, c0, 0
    isb
    mov r1, #0x40000000
    add r1, r1, #0x1000
    mov r2, #0x5a
    str r2, [r1]
    ldr r3, [r1]
    strb r2, [r1, #4]
    ldrb r4, [r1, #4]
    strh r2, [r1, #6]
    ldrh r5, [r1, #6]
    ldr r6, [r1, #1]
    mrc p15, 0, r0, c1, c0, 0
    orr r0, r0, #2
    mcr p15, 0, r0, c1, c0, 0
    isb
    ldr r7, [r1, #1]
    cmp r3, #0x5a
    movne r7, #0
    cmp r4, #0x5a
    movne r7, #0
    cmp r5, #0x5a
    movne r7, #0
    cmp r6, #0x5a000000
    moveq r7, #0x5a
    mov r7, r7
.org 0x2010
    mrc p15, 0, r9, c5, c0, 0
    mrc p15, 0, r10, c6, c0, 0
    mrc p15, 0, r12, c1, c0, 0
    bic r12, r12, #2
    mcr p15, 0, r12, c1, c0, 0
    isb
    subs pc, lr, #8
