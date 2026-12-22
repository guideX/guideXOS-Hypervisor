! Independent encoding fixture, assembled with GNU as -Av8.
        .text
        .global privileged_fixture
privileged_fixture:
        rd %y, %g1
        rd %psr, %g2
        rd %wim, %g3
        rd %tbr, %g4
        wr %g1, %g2, %y
        wr %g1, -4096, %psr
        wr %g2, 4095, %wim
        wr %g3, %g4, %tbr
        jmpl %l1, %g0
        rett %l2
        jmpl %l2, %g0
        rett %l2 + 4
        ld [%g1 + %g2], %g3
        ld [%g1 - 4096], %g4
        st %g3, [%g1 + %g2]
        st %g4, [%g1 + 4095]
