! SPARC V9 bounded sum. Stop after the sentinel at offset 24.
        or %g0, 0, %g1
        or %g0, 1, %g2
loop:
        add %g1, %g2, %g1
        subcc %g2, 100, %g0
        bne loop
        add %g2, 1, %g2
        or %g0, 1, %g3
