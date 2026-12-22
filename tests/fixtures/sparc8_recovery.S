! Controlled eight-window recovery fixture. Link at 0x1000.
! g7 and g6 hold the overflow and underflow handler addresses.
! The harness initializes the victim's sp.
! WIM rotation is specialized to the two initial configurations.
        .text
        .global _start
_start:
        save %g0, %g0, %g0
        restore %g0, %g0, %g0
        .org 0x100
restore_test:
        restore %g0, %g0, %g0
        nop
        .org 0x500
        save %g0, %g0, %g0
        wr %g0, 1, %wim
        nop
        nop
        nop
        restore %g0, %g0, %g0
        nop
        .org 0x1050
overflow_vector:
        jmpl %g7 + 0, %g0
        nop
        .org 0x1060
underflow_vector:
        jmpl %g6 + 0, %g0
        nop
        .org 0x1200
overflow_handler:
        wr %g0, 0, %wim
        nop
        nop
        nop
        save %g0, %g0, %g0
        .irp n,0,1,2,3,4,5,6,7
        st %l\n, [%sp + 4*\n]
        .endr
        .irp n,0,1,2,3,4,5,6,7
        st %i\n, [%sp + 32 + 4*\n]
        .endr
        restore %g0, %g0, %g0
        wr %g0, 64, %wim
        nop
        nop
        nop
        jmpl %l1, %g0
        rett %l2
        .org 0x1400
underflow_handler:
        wr %g0, 0, %wim
        nop
        nop
        nop
        restore %g0, %g0, %g0
        restore %g0, %g0, %g0
        .irp n,0,1,2,3,4,5,6,7
        ld [%sp + 4*\n], %l\n
        .endr
        .irp n,0,1,2,3,4,5,6,7
        ld [%sp + 32 + 4*\n], %i\n
        .endr
        save %g0, %g0, %g0
        save %g0, %g0, %g0
        wr %g0, 2, %wim
        nop
        nop
        nop
        jmpl %l1, %g0
        rett %l2
        .org 0x1600
        .include "sparc8_privileged.S"
