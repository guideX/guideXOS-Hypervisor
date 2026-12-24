    .include "loongarch8-register-probes.S"
    .global loongarch8_register_probe_exit
loongarch8_register_probe_exit:
    addi.d $r11, $r0, 93
    addi.d $r4, $r0, 0
    syscall 0
