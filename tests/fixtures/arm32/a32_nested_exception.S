.syntax unified
.arm
.text
.org 0x04
    mrs r3, spsr
    movseq pc, lr
    mrs r0, spsr
    add r1, r1, #7
    cmp r5, r5
    udf #0x5678
    add r2, r2, #11
    movs pc, lr
.org 0x1000
    msr cpsr_c, r6
    svc #0
    add r7, r7, #3
    add r7, r7, #5
