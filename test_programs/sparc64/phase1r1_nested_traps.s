! SPARC V9 / UltraSPARC-IIi synchronous trap qualification fixture.
! TBA is initialized to zero by the test harness. Each vector entry is
! addressed using the architectural TL>0 and TT fields.

        .section ".text"
        .org    0x0000
start:
        nop
        illtrap 1

        .org    0x0200
tl1_handler:
        nop
        illtrap 2

        .org    0x4200
nested_handler:
        sethi   0x48d14, %g1
        illtrap 3
