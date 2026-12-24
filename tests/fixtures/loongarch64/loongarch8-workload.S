    .text
    .align 2
    .globl loongarch8_workload_start
loongarch8_workload_start:
    pcaddi  $r12, 2048
    ld.d    $r4, $r12, 0
    ext.w.b $r5, $r4
    ext.w.h $r6, $r4
    bytepick.w $r7, $r4, $r6, 3
    bytepick.d $r8, $r4, $r6, 7
    add.d   $r9, $r5, $r6
    xor     $r9, $r9, $r7
    add.d   $r9, $r9, $r8
    st.d    $r9, $r12, 8
    ld.d    $r10, $r12, 8
    beqz    $r5, loongarch8_bad
    addi.d  $r11, $r10, 0
    bnez    $r10, loongarch8_done
loongarch8_bad:
    addi.d  $r11, $r0, -1
loongarch8_done:

    .section .data,"aw"
    .align 3
    .globl loongarch8_data
loongarch8_data:
    .byte 0x80, 0x80, 0x00, 0x80, 0x7f, 0xff, 0x01, 0x55
    .space 4088, 0xa5
