.syntax unified
.arm
.text
    mrc p15, 0, r11, c5, c0, 0
    mrc p15, 0, r11, c6, c0, 0
    mrc p15, 0, r11, c5, c0, 1
    mrc p15, 0, r11, c6, c0, 2
    mrs r11, spsr
    mrc p15, 0, r11, c0, c0, 0
    mrc p15, 0, r11, c1, c0, 0
    mrc p15, 0, r11, c12, c0, 0
    mcr p15, 0, r11, c5, c0, 0
    mcr p15, 0, r11, c6, c0, 0
