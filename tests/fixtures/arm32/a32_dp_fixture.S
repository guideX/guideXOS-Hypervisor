/* ARM32-1 A32 instruction stream.  The harness seeds the input registers. */
    .syntax unified
    .arch armv7-a
    .arm
    .text
    .p2align 2
    .global arm32_fixture_start
    .type arm32_fixture_start, %function
arm32_fixture_start:
    movs    r0, #0
    adds    r1, r1, #1
    subs    r2, r2, #1
    adds    r3, r3, #1
    movs    r4, #0x80
    movs    r5, #0xff000000
    adds    r6, r6, r6
    movs    r4, #0x80
    cmp     r8, r8
    moveq   r7, #0x11
    movne   r9, #0x22
    ands    r10, r11, #0xf0
    orrs    r12, r12, r13
    eors    r14, r14, r14
    orr     r10, r10, #1
    eor     r10, r10, #0xf0
    mov     r0, r1
    add     r2, r3, r4
    sub     r5, r3, r2
    cmp     r3, r3
    add     r0, pc, r1
    .size arm32_fixture_start, .-arm32_fixture_start
