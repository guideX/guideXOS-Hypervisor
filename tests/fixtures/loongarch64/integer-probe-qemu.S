    .include "integer-ops.S"
    .global probe_exit
probe_exit:
    # Linux-user termination after the reference probe interval.
    addi.d $r11, $r0, 93
    addi.d $r4, $r0, 0
    syscall 0
