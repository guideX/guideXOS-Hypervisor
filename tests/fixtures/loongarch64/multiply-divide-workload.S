    .text
    .global multiply_start, multiply_done
multiply_start:
    pcalau12i $r12, 18
    addu16i.d $r12, $r12, -1
    add.d $r8, $r12, $r0
    addi.d $r5, $r0, -4
    addi.d $r19, $r0, 5
    addi.d $r20, $r0, 7
    addi.d $r21, $r0, 100
    addi.d $r22, $r0, -1
    addi.d $r23, $r0, 2
    addi.d $r24, $r0, 4
    addi.d $r26, $r0, 3
    addi.d $r7, $r0, 0
loop:
    mul.w $r9, $r5, $r26
    st.d $r9, $r8, 0
    div.w $r10, $r9, $r19
    mod.w $r11, $r9, $r19
    add.d $r16, $r21, $r5
    div.du $r13, $r16, $r20
    mod.du $r14, $r16, $r20
    mulh.d $r17, $r22, $r23
    mulh.du $r18, $r22, $r23
    alsl.d $r7, $r7, $r7, 1
    add.d $r7, $r7, $r10
    add.d $r7, $r7, $r11
    add.d $r7, $r7, $r13
    add.d $r7, $r7, $r14
    add.d $r7, $r7, $r17
    add.d $r7, $r7, $r18
    blt $r5, $r0, next
    add.d $r7, $r7, $r9
next:
    addi.d $r8, $r8, 8
    addi.d $r5, $r5, 1
    blt $r5, $r24, loop
multiply_done:
