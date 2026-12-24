! Isolated aligned, misaligned, and memory-edge word accesses.
! Link at 0x1000 and use a 16 KiB VM with TBR=0x2000.
        .text
        .global _start
_start:
        ld      [%g1], %g2
        st      %g2, [%g1]
        nop
        .org 0x1070
misaligned_vector:
        ba,a    misaligned_done
        or      %g0, 1, %g3
misaligned_done:
        nop
        .org 0x1090
data_access_vector:
        ba,a    data_access_done
        or      %g0, 1, %g4
data_access_done:
        nop
