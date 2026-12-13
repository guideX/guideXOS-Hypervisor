! SPARC V9 Format 3 JMPL leaf call/return fixture.
! Initial state: %g1 = 0x10 (leaf entry), PC/nPC = 0/4.
! The leaf returns with %o7 + 8 into %g0; no window rotation is involved.
        .text
        .org    0x00
        jmpl    %g1 + %g0, %o7      ! indirect call, link gets 0
        or      %o7, %g0, %g4       ! call delay slot reads the link
        add     %g0, 0x77, %g7      ! return continuation at 0x08
        nop
leaf:
        add     %g0, 1, %g5         ! leaf body at 0x10
        jmpl    %o7 + 8, %g0        ! leaf return to 0x08
        add     %g0, 0x66, %g6      ! return delay slot
