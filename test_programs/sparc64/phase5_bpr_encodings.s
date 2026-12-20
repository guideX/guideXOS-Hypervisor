! Independently assembled BPr words. Targets are relative to each instruction.
        .text
        brz,pn %g0, . + 4
        brlez,a,pt %o0, . + 65536
        brlz,pn %l0, . - 131072
        brnz,a,pn %i0, . + 131068
        brgz,pt %g7, . - 65536
        brgez,a,pt %i7, . - 4
