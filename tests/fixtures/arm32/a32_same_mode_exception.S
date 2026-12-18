.syntax unified
.arm
.text
.org 0x08
    svc #1
.org 0x1000
    msr cpsr_c, r6
    svc #0
