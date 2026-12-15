    .text
    .align 2
    .globl memory_backed_start
    .type memory_backed_start, @function
memory_backed_start:
    addi.d  $r5, $r0, 0
    addi.d  $r6, $r0, 1
    addi.d  $r7, $r0, 100

    .globl memory_backed_array_store_loop
memory_backed_array_store_loop:
    st.d    $r6, $r4, 0
    .globl memory_backed_after_array_store
memory_backed_after_array_store:
    addi.d  $r4, $r4, 8
    addi.d  $r6, $r6, 1
    addi.d  $r5, $r5, 1
    bne     $r5, $r7, memory_backed_array_store_loop
    addi.d  $r4, $r4, -800

    addi.d  $r5, $r0, 0
    addi.d  $r6, $r0, 0
    .globl memory_backed_array_load_loop
memory_backed_array_load_loop:
    ld.d    $r8, $r4, 0
    .globl memory_backed_after_array_load
memory_backed_after_array_load:
    add.d   $r5, $r5, $r8
    addi.d  $r4, $r4, 8
    addi.d  $r6, $r6, 1
    bne     $r6, $r7, memory_backed_array_load_loop
    addi.d  $r4, $r4, -800

    ld.b    $r10, $r9, 0
    ld.bu   $r11, $r9, 0
    ld.h    $r12, $r9, 2
    ld.hu   $r13, $r9, 2
    ld.w    $r14, $r9, 4
    ld.wu   $r15, $r9, 4
    ld.d    $r16, $r9, 8
    addi.d  $r17, $r0, -1
    st.b    $r17, $r9, 16
    st.h    $r17, $r9, 18
    st.w    $r17, $r9, 20
    st.d    $r17, $r9, 24

    bl      memory_backed_outer
    .globl memory_backed_after_outer_call
memory_backed_after_outer_call:
    b       memory_backed_done

    .globl memory_backed_outer
    .type memory_backed_outer, @function
memory_backed_outer:
    addi.d  $r3, $r3, -16
    .globl memory_backed_outer_frame_ready
memory_backed_outer_frame_ready:
    st.d    $r1, $r3, 8
    .globl memory_backed_outer_return_saved
memory_backed_outer_return_saved:
    bl      memory_backed_nested
    ld.d    $r1, $r3, 8
    .globl memory_backed_outer_before_restore
memory_backed_outer_before_restore:
    addi.d  $r3, $r3, 16
    jirl    $r0, $r1, 0

    .globl memory_backed_nested
    .type memory_backed_nested, @function
memory_backed_nested:
    addi.d  $r3, $r3, -16
    st.d    $r1, $r3, 8
    .globl memory_backed_nested_return_saved
memory_backed_nested_return_saved:
    addi.d  $r20, $r20, 1
    ld.d    $r1, $r3, 8
    addi.d  $r3, $r3, 16
    jirl    $r0, $r1, 0

    .globl memory_backed_done
memory_backed_done:
