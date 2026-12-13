! Assembled with GNU Binutils 2.42:
! sparc64-linux-gnu-as -32 -Av8 -o integer.o sparc8_integer.S
! sparc64-linux-gnu-ld -m elf32_sparc -e _start -Ttext=0x1000 -o integer.elf integer.o
! This source is SPARC V8 and contains no synthetic stop instruction.
.section ".text"
.align 4
.global _start
_start:
    sethi 0x12345, %g1
    or %g1, 0x678, %g1
    add %g1, -1, %g2
    sub %g2, %g1, %g3
    and %g1, %g2, %g4
    or %g4, %g2, %g5
    xor %g5, %g3, %g6
    andn %g6, %g1, %g7
    orn %g1, %g2, %o0
    xnor %g1, %g2, %o1
    nop
