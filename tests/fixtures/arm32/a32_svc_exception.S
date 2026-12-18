.syntax unified
.arm
.text
.org 0x08
    mrs r0, spsr
    add r1, r1, #7
    add lr, lr, #3
    movs pc, lr
.org 0x1000
    msr cpsr_c, r6
    svc #0xffffff
    add r7, r7, #3
    add r7, r7, #5
