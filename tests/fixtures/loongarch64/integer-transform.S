# Position-independent LA64 program. Code and two RAM pages move together.
# The host supplies r3 as the aligned stack top and stops at transform_done.
    .text
    .global transform_start, transform_done
transform_start:
    pcalau12i $r4, 2
    pcaddi    $r8, -1
    pcaddu12i $r9, 0
    pcaddu18i $r10, 0
    lu12i.w   $r13, -484676
    ori       $r13, $r13, 0xdef
    lu32i.d   $r13, 0x34567
    lu52i.d   $r13, $r13, 0x012
    addi.d    $r5, $r0, 0
    addi.d    $r6, $r0, 0
    addi.d    $r16, $r0, 8
    addi.d    $r14, $r0, 7
    addi.d    $r7, $r0, 0
init_loop:
    add.d     $r8, $r4, $r6
    add.d     $r9, $r13, $r5
    st.d      $r9, $r8, 8
    addi.d    $r6, $r6, 8
    addi.d    $r5, $r5, 1
    bne       $r5, $r16, init_loop
    addi.d    $r5, $r0, 0
    addi.d    $r6, $r0, 0
transform_loop:
    add.d     $r8, $r4, $r6
    ld.d      $r9, $r8, 8
    sll.w     $r17, $r9, $r14
    srl.w     $r18, $r9, $r14
    sra.w     $r19, $r9, $r14
    slli.w    $r20, $r9, 3
    srli.w    $r21, $r9, 5
    srai.w    $r22, $r9, 7
    sll.d     $r23, $r9, $r14
    srl.d     $r24, $r9, $r14
    sra.d     $r25, $r9, $r14
    slli.d    $r26, $r9, 11
    srli.d    $r27, $r9, 13
    srai.d    $r28, $r9, 17
    rotr.w    $r29, $r9, $r14
    rotr.d    $r30, $r9, $r14
    rotri.w   $r31, $r9, 9
    rotri.d   $r10, $r9, 23
    xor       $r11, $r17, $r18
    xor       $r11, $r11, $r19
    xor       $r11, $r11, $r20
    xor       $r11, $r11, $r21
    xor       $r11, $r11, $r22
    xor       $r11, $r11, $r23
    xor       $r11, $r11, $r24
    xor       $r11, $r11, $r25
    xor       $r11, $r11, $r26
    xor       $r11, $r11, $r27
    xor       $r11, $r11, $r28
    xor       $r11, $r11, $r29
    xor       $r11, $r11, $r30
    xor       $r11, $r11, $r31
    xor       $r11, $r11, $r10
    andi      $r12, $r9, 0x800
    ori       $r12, $r12, 0x135
    xori      $r12, $r12, 0xabc
    and       $r11, $r11, $r9
    or        $r11, $r11, $r12
    nor       $r15, $r9, $r12
    andn      $r11, $r11, $r15
    orn       $r15, $r9, $r12
    xor       $r11, $r11, $r15
    st.d      $r11, $r8, 8
    rotr.d    $r7, $r7, $r14
    xor       $r7, $r7, $r11
    addi.d    $r6, $r6, 8
    addi.d    $r5, $r5, 1
    bne       $r5, $r16, transform_loop
    bl        helper
    b         transform_done
helper:
    addi.d    $r3, $r3, -16
    st.d      $r1, $r3, 8
    xor       $r7, $r7, $r13
    rotri.d   $r7, $r7, 1
    ld.d      $r1, $r3, 8
    addi.d    $r3, $r3, 16
    jirl      $r0, $r1, 0
transform_done:
