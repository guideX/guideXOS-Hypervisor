! Negative input path.
        or %g0, -3, %g1
        call leaf
        add %g1, 1, %g1
        or %g0, 1, %g6
        nop
leaf:
        subcc %g1, 0, %g0
        bl negative
        or %g0, 7, %g2
        or %g0, 11, %g3
        retl
        nop
negative:
        or %g0, 22, %g3
        retl
        nop
