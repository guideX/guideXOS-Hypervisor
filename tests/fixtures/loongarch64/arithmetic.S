    .text
    .align 2
    .globl fixture_start
    .type fixture_start, @function
fixture_start:
    addi.d  $r1, $r0, 5
    addi.w  $r2, $r0, 7
    addi.w  $r6, $r0, -2
    addi.d  $r11, $r0, -10
    add.w   $r3, $r1, $r2
    add.d   $r4, $r1, $r2
    sub.w   $r7, $r2, $r1
    sub.d   $r5, $r1, $r2
    addi.w  $r9, $r0, 2047
    addi.w  $r10, $r0, -2048
    addi.d  $r0, $r2, 17
    add.w   $r8, $r3, $r3
    add.d   $r31, $r31, $r31
    addi.d  $r30, $r29, 2047
    addi.w  $r28, $r27, -2048
    .size fixture_start, .-fixture_start
