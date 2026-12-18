# GNU Binutils decoder and QEMU probe fixture. Four encodings per operation.
    .text
    .global compare_probe_start
compare_probe_start:
# slt
    slt $r0, $r0, $r0
    slt $r31, $r30, $r29
    slt $r1, $r1, $r1
    slt $r4, $r5, $r6
# sltu
    sltu $r0, $r0, $r0
    sltu $r31, $r30, $r29
    sltu $r1, $r1, $r1
    sltu $r4, $r5, $r6
# slti
    slti $r0, $r0, 0
    slti $r31, $r30, -2048
    slti $r1, $r1, 2047
    slti $r4, $r5, -1
# sltui
    sltui $r0, $r0, 0
    sltui $r31, $r30, -2048
    sltui $r1, $r1, 2047
    sltui $r4, $r5, -1
# addu16i.d
    addu16i.d $r0, $r0, 0
    addu16i.d $r31, $r30, -32768
    addu16i.d $r1, $r1, 32767
    addu16i.d $r4, $r5, -1
# alsl.w
    alsl.w $r0, $r0, $r0, 1
    alsl.w $r31, $r30, $r29, 2
    alsl.w $r1, $r1, $r1, 3
    alsl.w $r4, $r5, $r6, 4
# alsl.wu
    alsl.wu $r0, $r0, $r0, 1
    alsl.wu $r31, $r30, $r29, 2
    alsl.wu $r1, $r1, $r1, 3
    alsl.wu $r4, $r5, $r6, 4
# alsl.d
    alsl.d $r0, $r0, $r0, 1
    alsl.d $r31, $r30, $r29, 2
    alsl.d $r1, $r1, $r1, 3
    alsl.d $r4, $r5, $r6, 4
# maskeqz
    maskeqz $r0, $r0, $r0
    maskeqz $r31, $r30, $r29
    maskeqz $r1, $r1, $r1
    maskeqz $r4, $r5, $r6
# masknez
    masknez $r0, $r0, $r0
    masknez $r31, $r30, $r29
    masknez $r1, $r1, $r1
    masknez $r4, $r5, $r6
    .global compare_probe_end
compare_probe_end:
# Unsupported neighbors
    mul.d $r1, $r2, $r3
    div.d $r1, $r2, $r3
    mulh.d $r1, $r2, $r3
    csrrd $r1, 0
