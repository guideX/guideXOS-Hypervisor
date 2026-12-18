# GNU Binutils 2.42 decoder fixture. Three operand cases per instruction.
 .text
    .global probe_start
probe_start:
# and
    and $r0, $r0, $r0
    and $r31, $r30, $r29
    and $r1, $r1, $r1
# or
    or $r0, $r0, $r0
    or $r31, $r30, $r29
    or $r1, $r1, $r1
# xor
    xor $r0, $r0, $r0
    xor $r31, $r30, $r29
    xor $r1, $r1, $r1
# nor
    nor $r0, $r0, $r0
    nor $r31, $r30, $r29
    nor $r1, $r1, $r1
# andn
    andn $r0, $r0, $r0
    andn $r31, $r30, $r29
    andn $r1, $r1, $r1
# orn
    orn $r0, $r0, $r0
    orn $r31, $r30, $r29
    orn $r1, $r1, $r1
# andi
    andi $r0, $r0, 0
    andi $r31, $r30, 2048
    andi $r1, $r1, 4095
# ori
    ori $r0, $r0, 0
    ori $r31, $r30, 2048
    ori $r1, $r1, 4095
# xori
    xori $r0, $r0, 0
    xori $r31, $r30, 2048
    xori $r1, $r1, 4095
# sll.w
    sll.w $r0, $r0, $r0
    sll.w $r31, $r30, $r29
    sll.w $r1, $r1, $r1
# srl.w
    srl.w $r0, $r0, $r0
    srl.w $r31, $r30, $r29
    srl.w $r1, $r1, $r1
# sra.w
    sra.w $r0, $r0, $r0
    sra.w $r31, $r30, $r29
    sra.w $r1, $r1, $r1
# sll.d
    sll.d $r0, $r0, $r0
    sll.d $r31, $r30, $r29
    sll.d $r1, $r1, $r1
# srl.d
    srl.d $r0, $r0, $r0
    srl.d $r31, $r30, $r29
    srl.d $r1, $r1, $r1
# sra.d
    sra.d $r0, $r0, $r0
    sra.d $r31, $r30, $r29
    sra.d $r1, $r1, $r1
# rotr.w
    rotr.w $r0, $r0, $r0
    rotr.w $r31, $r30, $r29
    rotr.w $r1, $r1, $r1
# rotr.d
    rotr.d $r0, $r0, $r0
    rotr.d $r31, $r30, $r29
    rotr.d $r1, $r1, $r1
# slli.w
    slli.w $r0, $r0, 0
    slli.w $r31, $r30, 31
    slli.w $r1, $r1, 1
# srli.w
    srli.w $r0, $r0, 0
    srli.w $r31, $r30, 31
    srli.w $r1, $r1, 1
# srai.w
    srai.w $r0, $r0, 0
    srai.w $r31, $r30, 31
    srai.w $r1, $r1, 1
# rotri.w
    rotri.w $r0, $r0, 0
    rotri.w $r31, $r30, 31
    rotri.w $r1, $r1, 1
# slli.d
    slli.d $r0, $r0, 0
    slli.d $r31, $r30, 63
    slli.d $r1, $r1, 1
# srli.d
    srli.d $r0, $r0, 0
    srli.d $r31, $r30, 63
    srli.d $r1, $r1, 1
# srai.d
    srai.d $r0, $r0, 0
    srai.d $r31, $r30, 63
    srai.d $r1, $r1, 1
# rotri.d
    rotri.d $r0, $r0, 0
    rotri.d $r31, $r30, 63
    rotri.d $r1, $r1, 1
# lu12i.w
    lu12i.w $r0, 0
    lu12i.w $r31, -524288
    lu12i.w $r1, 524287
# lu32i.d
    lu32i.d $r0, 0
    lu32i.d $r31, -524288
    lu32i.d $r1, 524287
# pcaddi
    pcaddi $r0, 0
    pcaddi $r31, -524288
    pcaddi $r1, 524287
# pcaddu12i
    pcaddu12i $r0, 0
    pcaddu12i $r31, -524288
    pcaddu12i $r1, 524287
# pcaddu18i
    pcaddu18i $r0, 0
    pcaddu18i $r31, -524288
    pcaddu18i $r1, 524287
# pcalau12i
    pcalau12i $r0, 0
    pcalau12i $r31, -524288
    pcalau12i $r1, 524287
# lu52i.d
    lu52i.d $r0, $r0, 0
    lu52i.d $r31, $r30, -2048
    lu52i.d $r1, $r1, 2047
# Unsupported controls
    slt $r1, $r2, $r3
    sltu $r1, $r2, $r3
    slti $r1, $r2, 0
    sltui $r1, $r2, 0
    mul.d $r1, $r2, $r3
    maskeqz $r1, $r2, $r3
