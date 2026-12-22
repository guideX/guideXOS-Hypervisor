! Flat image. Entry points are selected by the qualification harness.
! Handlers exercise accounting only. No stack memory transfers are present.
        .text
        .org 0x100
.Lmain:
        mov 10, %o0
        call .Louter
         nop
        add %o0, 1, %g1
        ba .Lend
         nop
.Louter:
        save %g0, 0, %g0
        add %i0, 2, %o0
        call .Linner
         nop
        add %o0, 3, %i0
        ret
         restore %g0, %g0, %g0
.Linner:
        save %g0, 0, %g0
        add %i0, 4, %i0
        ret
         restore %g0, %g0, %g0
.Lend:
        nop

        .org 0x200
        .rept 7
        save %g0, 0, %g0
        .endr
        mov 1, %g1
        .org 0x300
        .rept 6
        save %g0, 0, %g0
        .endr
        .rept 7
        restore %g0, 0, %g0
        .endr
        mov 2, %g1
        .org 0x400
        save %g0, 9, %l0
        mov 3, %g1
        .org 0x480
        ! clean_window: clear new window locals and outputs, then mark clean.
        .irp r, %l0,%l1,%l2,%l3,%l4,%l5,%l6,%l7,%o0,%o1,%o2,%o3,%o4,%o5,%o6,%o7
        mov %g0, \r
        .endr
        rdpr %cleanwin, %g1
        add %g1, 1, %g1
        wrpr %g1, 0, %cleanwin
        retry
        .org 0x500
        call .Ltarget
         save %g0, 7, %l0
        nop
.Ltarget:
        mov 4, %g1
        .org 0x600
        ! Rotate across window 7 to 0 and recover each local on return.
        .rept 6
        add %g2, 1, %g2
        save %g2, 0, %l0
        .endr
        .rept 6
        restore %g1, %l0, %g1
        .endr
        .org 0x1000
        saved
        retry
        .org 0x1400
        ! Other spill vector (unused by normal fixture).
        saved
        retry
        .org 0x1800
        restored
        retry
        .org 0x1c00
        ! Other fill vector.
        restored
        retry
