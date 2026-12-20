    .text
    .global multiply_probe_start, multiply_probe_end
multiply_probe_start:
    mul.w $r4, $r5, $r6
    mulh.w $r4, $r5, $r6
    mulh.wu $r4, $r5, $r6
    mul.d $r4, $r5, $r6
    mulh.d $r4, $r5, $r6
    mulh.du $r4, $r5, $r6
    div.w $r4, $r5, $r6
    mod.w $r4, $r5, $r6
    div.wu $r4, $r5, $r6
    mod.wu $r4, $r5, $r6
    div.d $r4, $r5, $r6
    mod.d $r4, $r5, $r6
    div.du $r4, $r5, $r6
    mod.du $r4, $r5, $r6
multiply_probe_end:
    addi.d $r11, $r0, 93
    addi.d $r4, $r0, 0
    syscall 0
