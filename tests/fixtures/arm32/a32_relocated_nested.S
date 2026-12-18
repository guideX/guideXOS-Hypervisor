.syntax unified
.arm
.text
.global _start
_start:
    mov r0, #0x2000
    mcr p15, 0, r0, c12, c0, 0
    isb sy
    svc #1
    mrc p15, 0, r2, c4, c0, 0
    mov r7, #0x5a
.org 0x2004
    movs pc, lr
    /* The SVC handler takes a nested Undefined Instruction exception. */
    udf #1
    movs pc, lr
