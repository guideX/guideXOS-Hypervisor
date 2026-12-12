    .text
    .align 2
    .globl _start
    .set _start, control_flow_start
    .globl control_flow_start
    .type control_flow_start, @function
control_flow_start:
    addi.d  $r4, $r0, 0
    addi.d  $r5, $r0, 1
    addi.d  $r6, $r0, 101

    .globl cf_loop
cf_loop:
    add.d   $r4, $r4, $r5
    addi.d  $r5, $r5, 1
    blt     $r5, $r6, cf_loop

    addi.d  $r8, $r0, 1
    beq     $r8, $r8, cf_beq_taken
    addi.d  $r22, $r0, 1
cf_beq_taken:
    bne     $r8, $r8, cf_bne_bad
    addi.d  $r20, $r0, 0
    .globl cf_before_conditional
cf_before_conditional:
    beqz    $r20, cf_beqz_taken
    addi.d  $r22, $r0, 2
cf_beqz_taken:
    bnez    $r20, cf_bnez_bad
    addi.d  $r21, $r0, 1
    bnez    $r21, cf_bnez_taken
    addi.d  $r22, $r0, 3
cf_bnez_taken:

    addi.d  $r11, $r0, -1
    addi.d  $r12, $r0, 1
    blt     $r11, $r12, cf_signed_lt_taken
    addi.d  $r22, $r0, 4
cf_signed_lt_taken:
    bge     $r11, $r12, cf_signed_ge_bad
    bltu    $r11, $r12, cf_unsigned_lt_bad
    bgeu    $r11, $r12, cf_unsigned_ge_taken
    addi.d  $r22, $r0, 5
cf_unsigned_ge_taken:

    b       cf_branch_over_poison
cf_poison:
    addi.d  $r23, $r0, 99
cf_branch_over_poison:
    bl      cf_direct_function
    .globl cf_after_direct_call
cf_after_direct_call:
    jirl    $r14, $r13, 0
    .globl cf_after_indirect_call
cf_after_indirect_call:
    addi.d  $r16, $r0, 1
    beq     $r15, $r16, cf_indirect_result_ok
    addi.d  $r22, $r0, 6
cf_indirect_result_ok:
    bne     $r15, $r0, cf_bne_taken
    addi.d  $r22, $r0, 7
cf_bne_taken:
    bge     $r12, $r11, cf_bge_taken
    addi.d  $r22, $r0, 8
cf_bge_taken:
    bltu    $r20, $r12, cf_bltu_taken
    addi.d  $r22, $r0, 9
cf_bltu_taken:
    bgeu    $r20, $r12, cf_bgeu_bad
    .globl cf_before_final
cf_before_final:
    b       cf_completion

cf_bne_bad:
    addi.d  $r24, $r0, 1
    b       cf_completion
cf_bnez_bad:
    addi.d  $r24, $r0, 2
    b       cf_completion
cf_signed_ge_bad:
    addi.d  $r24, $r0, 3
    b       cf_completion
cf_unsigned_lt_bad:
    addi.d  $r24, $r0, 4
    b       cf_completion
cf_bgeu_bad:
    addi.d  $r24, $r0, 5
    b       cf_completion

    .globl cf_direct_function
cf_direct_function:
    addi.d  $r9, $r9, 7
    .globl cf_before_return
cf_before_return:
    jirl    $r0, $r1, 0

    .globl cf_indirect_function
cf_indirect_function:
    addi.d  $r15, $r15, 1
    jirl    $r0, $r14, 0

    .globl cf_completion
cf_completion:
    .globl control_flow_end
control_flow_end:
    .size control_flow_start, .-control_flow_start
