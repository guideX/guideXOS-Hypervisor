.syntax unified
.arm
.text
    mrc p15, 0, r12, c0, c0, 0
    mrc p15, 0, r12, c0, c0, 5
    mrc p15, 0, r12, c1, c0, 0
    mrc p15, 0, r12, c12, c0, 0
    mrs r12, spsr
