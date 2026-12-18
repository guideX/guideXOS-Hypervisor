    .include "integer-transform.S"
    # Linux-user wrapper, outside the qualified interval.
    addi.d $r11, $r0, 93
    addi.d $r4, $r0, 0
    syscall 0
    .section .data,"aw"
    .space 4096
    .section .stack,"aw"
    .space 4096
