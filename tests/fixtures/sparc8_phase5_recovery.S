! Two overflow and two underflow recoveries, with circular WIM rotation.
! Link at 0x1000; handlers receive their addresses in %g7 and %g6.
        .text
        .global _start

        .org 0x500
_start:
        save    %g0, %g0, %g0
        save    %g0, %g0, %g0
        addcc   %g2, 1, %g2
        bne     after_arithmetic
        addcc   %g3, 1, %g3
        or      %g0, 0xee, %g3
after_arithmetic:
        or      %g0, 0, %g1
        wr      %g0, 0xa7, %psr
        nop
        nop
        nop
        wr      %g0, 1, %wim
        nop
        nop
        nop
        restore  %g0, %g0, %g0
        restore  %g0, %g0, %g0
done:
        nop

        .org 0x1050
overflow_vector:
        jmpl    %g7 + 0, %g0
        nop
        .org 0x1060
underflow_vector:
        jmpl    %g6 + 0, %g0
        nop

        .org 0x1200
overflow_handler:
        wr      %g0, 0, %wim
        nop
        nop
        nop
        save    %g0, %g0, %g0
        .irp n,0,1,2,3,4,5,6,7
        st      %l\n, [%sp + 4*\n]
        .endr
        .irp n,0,1,2,3,4,5,6,7
        st      %i\n, [%sp + 32 + 4*\n]
        .endr
        restore %g0, %g0, %g0
        addcc   %g1, 1, %g1
        subcc   %g1, 1, %g0
        be      overflow_first
        nop
        wr      %g0, 32, %wim
        nop
        nop
        nop
        ba      overflow_return
        nop
overflow_first:
        wr      %g0, 64, %wim
        nop
        nop
        nop
overflow_return:
        jmpl    %l1, %g0
        rett    %l2

        .org 0x1400
underflow_handler:
        wr      %g0, 0, %wim
        nop
        nop
        nop
        restore %g0, %g0, %g0
        restore %g0, %g0, %g0
        .irp n,0,1,2,3,4,5,6,7
        ld      [%sp + 4*\n], %l\n
        .endr
        .irp n,0,1,2,3,4,5,6,7
        ld      [%sp + 32 + 4*\n], %i\n
        .endr
        save    %g0, %g0, %g0
        save    %g0, %g0, %g0
        addcc   %g1, 1, %g1
        subcc   %g1, 1, %g0
        be      underflow_first
        nop
        wr      %g0, 4, %wim
        nop
        nop
        nop
        ba      underflow_return
        nop
underflow_first:
        wr      %g0, 2, %wim
        nop
        nop
        nop
underflow_return:
        jmpl    %l1, %g0
        rett    %l2
