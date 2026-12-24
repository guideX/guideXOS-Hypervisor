! Long arithmetic and Bicc integration stream. Link at 0x1000.
        .text
        .global _start
_start:
        or      %g0, 0, %g1
        or      %g0, 4, %g2
        or      %g0, 0, %g3
loop:
        addcc   %g1, 1, %g1
        subcc   %g2, 1, %g2
        bne     loop
        addcc   %g3, 1, %g3

        subcc   %g0, 1, %g4
        bl      signed_taken
        or      %g0, 0x11, %g5
        or      %g0, 0xee, %g5
signed_taken:
        andcc   %g1, %g0, %g6
        be      and_zero
        addcc   %g7, 1, %g7
        or      %g0, 0xee, %g7
and_zero:
        andncc  %g1, %g1, %g6
        be      andn_zero
        addcc   %g7, 1, %g7
        or      %g0, 0xee, %g7
andn_zero:
        orcc    %g1, %g0, %g6
        bne     or_nonzero
        or      %g0, 0x33, %g5
        or      %g0, 0xee, %g5
or_nonzero:
        orncc   %g0, %g1, %g6
        bneg    orn_negative
        addcc   %g7, 1, %g7
        or      %g0, 0xee, %g7
orn_negative:
        xorcc   %g1, %g1, %g6
        be      xor_zero
        addcc   %g3, 1, %g3
        or      %g0, 0xee, %g3
xor_zero:
        xnorcc  %g1, %g1, %g6
        bneg    xnor_negative
        addcc   %g3, 1, %g3
        or      %g0, 0xee, %g3
xnor_negative:
        subcc   %g1, %g2, %o4
        bge     signed_ge
        or      %g0, 0xee, %o4
        or      %g0, 0x48, %o4
signed_ge:
        bgu     unsigned_gt
        or      %g0, 0x49, %o5
        or      %g0, 0xee, %o5
unsigned_gt:
        subcc   %g0, 1, %o6
        bcs     borrow_set
        or      %g0, 0x51, %o7
        or      %g0, 0xee, %o7
borrow_set:
        bgu,a   unsigned_not_gt
        or      %g0, 0xee, %l0
        or      %g0, 0x52, %l0
unsigned_not_gt:
        bvc     overflow_clear
        or      %g0, 0x53, %l2
        or      %g0, 0xee, %l2
overflow_clear:
        sethi   %hi(0x7fffffff), %l3
        or      %l3, %lo(0x7fffffff), %l3
        addcc   %l3, 1, %l3
        bvs,a   overflow_set
        or      %g0, 0x55, %l4
        or      %g0, 0xee, %l4
overflow_set:
        subcc   %g0, %g0, %g0
        bne,a   annulled_not_taken
        or      %g0, 1, %o0
        or      %g0, 0x61, %o1
annulled_not_taken:
        be,a    annulled_taken
        or      %g0, 1, %o2
        or      %g0, 0xee, %o2
annulled_taken:
        ba,a    done
        or      %g0, 1, %o3
done:
        nop
