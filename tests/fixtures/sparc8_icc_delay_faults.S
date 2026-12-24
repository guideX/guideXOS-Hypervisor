! Assembled with GNU Binutils 2.42, SPARC V8.
! Link with -e _start -Ttext=0x1000 and extract .text as raw binary.
.section ".text"
.align 4
.global _start

_start:
    ba fault_target
    ld [%g1], %g2
    .org 0x20
fault_target:
    nop

    .org 0x30
annul_case:
    bne,a annul_target
    ld [%g1], %g2
    nop
    nop
annul_target:
    nop

    .org 0x1090
data_access_vector:
    nop
