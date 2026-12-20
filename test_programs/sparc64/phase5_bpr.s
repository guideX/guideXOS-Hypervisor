! SPARC V9 BPr guest fixtures. Offsets are relative to the flat image.
        .text
        .align 4
loop:
        or %g0, 3, %g1
        or %g0, 0, %g2
loop_body:
        add %g2, %g1, %g2
        sub %g1, 1, %g1
        brgz,pt %g1, loop_body
        nop
        nop

        .org 0x80
signed:
        or %g0, 1, %g1
        sllx %g1, 32, %g1
        subcc %g1, 0, %g0
        brnz,pn %g1, positive
        nop
        illtrap 0
positive:
        or %g0, 1, %g3
        sllx %g3, 63, %g3
        brlz,pt %g3, negative
        nop
        illtrap 0
negative:
        be %icc, icc_taken
        nop
        illtrap 0
icc_taken:
        nop

        .org 0x100
done_case:
        brnz,a,pt %g1, done_target
        illtrap 0
        nop
        nop
done_target:
        nop

        .org 0x140
retry_case:
        brnz,pn %g1, retry_target
        illtrap 0
        nop
        nop
retry_target:
        nop

        .org 0x180
annul_case:
        brz,a,pn %g1, annul_target
        illtrap 0
        nop
        nop
annul_target:
        nop

        .org 0x1a0
couple_case:
        brnz %g1, couple_first
        brnz %g1, couple_second
        nop
        nop
couple_first:
        nop
        nop
couple_second:
        nop

        .org 0x1c0
couple_annul_case:
        brnz %g1, couple_annul_first
        brz,a %g1, couple_annul_second
        nop
        nop
couple_annul_first:
        nop
        nop
couple_annul_second:
        nop

        .org 0x200
trap_handler:
        .ifdef RETRY_HANDLER
        retry
        .else
        done
        .endif
