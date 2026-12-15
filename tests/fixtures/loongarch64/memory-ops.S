    .text
    .align 2
    .globl memory_ops_fixture
    .type memory_ops_fixture, @function
memory_ops_fixture:
    ld.b    $r0,  $r0, 0
    ld.bu   $r31, $r31, 2047
    ld.h    $r1,  $r2, -2048
    ld.hu   $r30, $r29, 1
    ld.w    $r3,  $r4, -1
    ld.wu   $r28, $r27, 2047
    ld.d    $r5,  $r6, -2048
    st.b    $r0,  $r31, 0
    st.h    $r30, $r1, 2047
    st.w    $r2,  $r3, -2048
    st.d    $r29, $r28, -1
    ld.b    $r1, $r0, -2048
    ld.bu   $r2, $r1, 2047
    ld.h    $r3, $r2, 0
    ld.hu   $r4, $r3, -1
    ld.w    $r5, $r4, 2047
    ld.wu   $r6, $r5, -2048
    ld.d    $r7, $r6, 0
    st.b    $r8, $r7, -2048
    st.h    $r9, $r8, 2047
    st.w    $r10, $r9, 0
    st.d    $r11, $r10, -1

    # These are independent assembler-produced negative decoder controls.
    ldx.b   $r1, $r2, $r3
    stx.d   $r4, $r5, $r6
    ll.w    $r7, $r8, 0
    amadd.d $r9, $r10, $r11
    csrwr   $r12, 0x0
