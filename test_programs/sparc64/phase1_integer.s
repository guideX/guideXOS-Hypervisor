! SPARC V9 assembly listing for the manually encoded phase1_integer.bin fixture.
! No SPARC assembler is installed on the host. Each word is independently
! decoded with Capstone SPARC V9 mode and checked against SPARC V9 R1.4.5.

        .text
        .align  4
        .global _start
_start:
        nop                             ! 01000000
        sethi   0x48d14, %g1            ! 03048d14
        or      %g1, 0x678, %g1         ! 82106678
        add     %g1, -1, %g2            ! 84007fff
        add     %g0, -1, %g0            ! 80003fff
        and     %g1, %g2, %g3           ! 86084002
        xor     %g3, %g2, %g4           ! 8818c002
        sub     %g1, %g2, %l0           ! a0204002
        sllx    %g2, 1, %g5             ! 8b28b001
        srlx    %g5, 1, %g6             ! 8d317001
        sethi   0x200000, %g7           ! 0f200000
        sllx    %g7, 32, %g7            ! 8f29f020
        srax    %g7, 63, %o0            ! 9139f03f
        srlx    %g7, 63, %o1            ! 9331f03f
        add     %o0, 1, %o2             ! 94022001
        sllx    %g7, 0, %g4             ! 8929f000
