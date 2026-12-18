# Independently assemble each register index in each operand position.
    .text
    .macro register_three op
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    \op $r\n, $r30, $r29
    \op $r31, $r\n, $r29
    \op $r31, $r30, $r\n
    .endr
    .endm
    .macro register_scaled op
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    \op $r\n, $r30, $r29, 4
    \op $r31, $r\n, $r29, 4
    \op $r31, $r30, $r\n, 4
    .endr
    .endm
    .macro register_immediate op
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    \op $r\n, $r30, -1
    \op $r31, $r\n, -1
    .endr
    .endm
    register_three slt
    register_three sltu
    register_immediate slti
    register_immediate sltui
    register_immediate addu16i.d
    register_scaled alsl.w
    register_scaled alsl.wu
    register_scaled alsl.d
    register_three maskeqz
    register_three masknez
