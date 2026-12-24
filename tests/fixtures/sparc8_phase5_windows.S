! Word memory, overlapping window arguments, and privileged state stream.
! Link at 0x1000; the harness provides a 0x8000 data area.
        .text
        .global _start
_start:
        sethi   %hi(0x12345678), %g2
        or      %g2, %lo(0x12345678), %g2
        or      %g2, %g0, %o0
        st      %o0, [%g1]
        save    %g0, %g0, %g0
        or      %i0, %g0, %g4
        st      %i0, [%g1 + 4]
        sethi   %hi(0x55667788), %l0
        or      %l0, %lo(0x55667788), %l0
        st      %l0, [%g1 + 8]
        save    %g0, %g0, %g0
        ld      [%g1], %l1
        ld      [%g1 + 4], %l2
        ld      [%g1 + 8], %l3
        st      %l1, [%g1 + 12]
        st      %l2, [%g1 + 16]
        st      %l3, [%g1 + 20]
        restore %g0, %g0, %g0
        ld      [%g1 + 12], %l4
        ld      [%g1 + 16], %l5
        ld      [%g1 + 20], %l6
        restore %g0, %g0, %g0
        ld      [%g1 + 12], %g5
        ld      [%g1 + 16], %g6
        ld      [%g1 + 20], %g7

        rd      %psr, %o0
        rd      %wim, %o1
        rd      %tbr, %o2
        rd      %y, %o3
        sethi   %hi(0x13572468), %g2
        or      %g2, %lo(0x13572468), %g2
        wr      %g2, %g0, %y
        nop
        nop
        nop
        rd      %y, %o4
        wr      %g0, 0x80, %wim
        nop
        nop
        nop
        rd      %wim, %o5
        wr      %g0, 0, %wim
        nop
        nop
        nop
        sethi   %hi(0x3000), %o6
        wr      %o6, %g0, %tbr
        nop
        nop
        nop
        rd      %tbr, %o7
        sethi   %hi(0x2000), %o6
        wr      %o6, %g0, %tbr
        nop
        nop
        nop
        rd      %tbr, %l0
        xor     %o0, 1, %l1
        wr      %l1, %g0, %psr
        nop
        nop
        nop
        rd      %psr, %g2
        rd      %psr, %l2
        andn    %l2, 1, %l2
        wr      %l2, %g0, %psr
        nop
        nop
        nop
        rd      %psr, %l3
        rd      %psr, %g3
done:
        nop
