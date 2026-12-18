.syntax unified
.arm
.text
.org 0x04
    mrs r3, spsr
    add r4, r4, #9
    movs pc, lr
.org 0x1000
    msr cpsr_c, r6
    udf #0x1234
    add r7, r7, #3
    add r7, r7, #5
