    .text
    .macro registers op
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    \op $r\n, $r30, $r29
    \op $r31, $r\n, $r29
    \op $r31, $r30, $r\n
    .endr
    .endm
    registers mul.w
    registers mulh.w
    registers mulh.wu
    registers mul.d
    registers mulh.d
    registers mulh.du
    registers div.w
    registers mod.w
    registers div.wu
    registers mod.wu
    registers div.d
    registers mod.d
    registers div.du
    registers mod.du
