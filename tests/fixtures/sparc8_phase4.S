! Assembled with GNU Binutils 2.42, SPARC V8.
! Link with -e _start -Ttext=0x2000 and extract .text as a raw binary.
.section ".text"
.align 4
.global _start
.global data_access_handler

_start:
    ld [%g1], %g2
    nop

    ! The V8 data-access trap vector is TBR + 0x90.
    .org 0x90
data_access_handler:
    ba,a handler_target
    or %g0, 1, %g1

    .org 0x98
handler_target:
    or %g0, 0x55, %g2
