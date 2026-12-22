    # Position-independent freestanding workload. The host observes bit_done.
    pcaddi $r12, 2048
    addi.d $r4, $r0, 0x52
    addi.d $r5, $r0, 0
    addi.d $r6, $r0, 4
    addi.d $r7, $r0, 0
bit_loop:
    clo.w $r13, $r4
    add.d $r7, $r7, $r13
    clo.d $r13, $r4
    add.d $r7, $r7, $r13
    clz.w $r13, $r4
    add.d $r7, $r7, $r13
    clz.d $r13, $r4
    add.d $r7, $r7, $r13
    cto.w $r13, $r4
    add.d $r7, $r7, $r13
    cto.d $r13, $r4
    add.d $r7, $r7, $r13
    ctz.w $r8, $r4
    ctz.d $r13, $r4
    add.d $r7, $r7, $r8
    add.d $r7, $r7, $r13
    bstrpick.w $r10, $r4, 7, 4
    bstrins.w $r5, $r10, 7, 4
    bstrpick.d $r11, $r5, 7, 4
    bstrins.d $r5, $r8, 3, 0
    bstrins.d $r5, $r5, 15, 8
    add.d $r7, $r7, $r11
    add.d $r7, $r7, $r5
    st.d $r5, $r12, 0
    srli.d $r4, $r4, 1
    addi.d $r6, $r6, -1
    bnez $r6, bit_loop
bit_done:
