# Relocatable ordinary-RAM workload. The harness supplies the stop boundary.
    .text
    .global compare_start, compare_done
compare_start:
    # Construct the data address with a signed, scaled 16-bit immediate.
    pcalau12i $r12, 18
    addu16i.d $r12, $r12, -1
    addi.d    $r5, $r0, -1
    addi.d    $r16, $r0, 8
    addi.d    $r24, $r0, 9
    addi.d    $r7, $r0, 0
loop:
    # Reject negative indices using a signed comparison.
    slti      $r11, $r5, 0
    bnez      $r11, next
    # Both register and immediate unsigned bounds checks.
    sltu      $r11, $r5, $r16
    beqz      $r11, next
    sltui     $r11, $r5, 8
    beqz      $r11, next
    slt       $r11, $r5, $r16
    beqz      $r11, next
    # Index an array of doublewords and construct a signed word value.
    alsl.d    $r8, $r5, $r12, 3
    addi.d    $r17, $r5, -4
    alsl.w    $r21, $r17, $r0, 1
    alsl.wu   $r22, $r17, $r0, 1
    st.d      $r21, $r8, 0
    ld.d      $r21, $r8, 0
    # Select the magnitude without a branch.
    slt       $r18, $r21, $r0
    sub.d     $r19, $r0, $r21
    maskeqz   $r19, $r19, $r18
    masknez   $r20, $r21, $r18
    or        $r20, $r19, $r20
    st.d      $r20, $r8, 0
    # Accumulate and mix the selected value into a rolling checksum.
    add.d     $r15, $r15, $r20
    alsl.d    $r7, $r7, $r7, 1
    add.d     $r7, $r7, $r20
next:
    addi.d    $r5, $r5, 1
    blt       $r5, $r24, loop
    # Exercise a final unsigned comparison of the zero-extended word.
    sltui     $r23, $r22, -1
compare_done:
