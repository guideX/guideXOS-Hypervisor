! SPARC V9 Format 3 JMPL forward-transfer fixture.
! Initial state: %g1 = 0x0000000c, %g2 = 0xfeedface,
!                %g4 = 0xcafebabedeadbeef, PC/nPC = 0/4.
! The instruction at 0x08 is deliberately skipped. It would overwrite %g4.
        .text
        .org    0x00
        jmpl    %g1 + %g0, %g2      ! target 0x0c, link gets original PC 0
        or      %g2, %g0, %g3       ! delay slot observes link 0
        sethi   0x3fffff, %g4       ! skipped side effect if JMPL is correct
target:
        add     %g3, 2, %g4
