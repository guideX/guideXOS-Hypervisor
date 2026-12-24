! SPARC V9 alternate primary ASI and atomic instruction fixture.
! Instructions execute through VirtualMachine::step(); host setup seeds operands.
        .section ".text"

        .word   0xc4885000 ! lduba [%g1 + %g0] 0x80, %g2
        .word   0xc6905003 ! lduha [%g1 + %g3] 0x80, %g3
        .word   0xc8805004 ! lduwa [%g1 + %g4] 0x80, %g4
        .word   0xcad85005 ! ldxa [%g1 + %g5] 0x80, %g5
        .word   0xccc85006 ! ldsba [%g1 + %g6] 0x80, %g6
        .word   0xced05007 ! ldsha [%g1 + %g7] 0x80, %g7
        .word   0xd0c05008 ! ldswa [%g1 + %g8] 0x80, %g8
        .word   0xd2a86018 ! stba %g9, [%g1 + 24] %asi
        .word   0xd4b0601a ! stha %g10, [%g1 + 26] %asi
        .word   0xd6a0601c ! stwa %g11, [%g1 + 28] %asi
        .word   0xd8f06020 ! stxa %g12, [%g1 + 32] %asi
        .word   0xda806024 ! lduwa [%g1 + 36] %asi, %g13
        .word   0xdc80510e ! lduwa [%g1 + %g14] 0x88, %g14
        .word   0xdef85014 ! swapa [%g1 + %g20] 0x80, %g15
        .word   0xe0e85015 ! ldstuba [%g1 + %g21] 0x80, %g16
        .word   0xe2786030 ! swap [%g1 + 48], %g17
        .word   0xe4686034 ! ldstub [%g1 + 52], %g18
        .word   0xf1e59017 ! casa [%g22] 0x80, %g23, %g24
        .word   0xf5e59019 ! casa [%g22] 0x80, %g25, %g26
        .word   0xfbf6d01c ! casxa [%g27] 0x80, %g28, %g29
        .word   0xfff6d01e ! casxa [%g27] 0x80, %g30, %g31

        .org 0x500
        jmpl    %g1, %g0
         .word  0xe7e45012 ! casa [%l1] 0x80, %l2, %l3
        nop
        .org 0x540
        mov     77, %g7
        nop

        .org 0x680
        and     %l1, -4, %l1
        retry

        .org 0x700
.Llock_try:
        .word   0xe5e45010 ! casa [%l1] 0x80, %l0, %l2
        cmp     %l2, %l0
        bne     .Llock_contended
         nop
        mov     1, %l3
        ba      .Llock_done
         nop
.Llock_contended:
        mov     2, %l3
.Llock_done:
        nop
