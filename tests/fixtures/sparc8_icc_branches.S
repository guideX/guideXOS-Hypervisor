! Assembled with GNU Binutils 2.42, SPARC V8.
! Link with -e _start -Ttext=0x1000 and extract .text as a raw binary.
.section ".text"
.align 4
.global _start

_start:
    addcc %g1, %g2, %g3
    subcc %g1, %g2, %g4
    andcc %g1, %g2, %g5
    andncc %g1, %g2, %g6
    orcc %g1, %g2, %g7
    orncc %g1, %g2, %o0
    xorcc %g1, %g2, %o1
    xnorcc %g1, %g2, %o2
    addcc %g1, -4096, %g3
    subcc %g1, 4095, %g4
    andcc %g1, -1, %g5
    andncc %g1, 0, %g6
    orcc %g1, 4095, %g7
    orncc %g1, -1, %o0
    xorcc %g1, 4095, %o1
    xnorcc %g1, 0, %o2

branch_bicc:
    bn branch_target
    or %g5, 1, %g5
    be branch_target
    or %g5, 1, %g5
    ble branch_target
    or %g5, 1, %g5
    bl branch_target
    or %g5, 1, %g5
    bleu branch_target
    or %g5, 1, %g5
    bcs branch_target
    or %g5, 1, %g5
    bneg branch_target
    or %g5, 1, %g5
    bvs branch_target
    or %g5, 1, %g5
    ba branch_target
    or %g5, 1, %g5
    bne branch_target
    or %g5, 1, %g5
    bg branch_target
    or %g5, 1, %g5
    bge branch_target
    or %g5, 1, %g5
    bgu branch_target
    or %g5, 1, %g5
    bcc branch_target
    or %g5, 1, %g5
    bpos branch_target
    or %g5, 1, %g5
    bvc branch_target
    or %g5, 1, %g5

branch_bicc_annul:
    bn,a branch_target
    or %g5, 1, %g5
    be,a branch_target
    or %g5, 1, %g5
    ble,a branch_target
    or %g5, 1, %g5
    bl,a branch_target
    or %g5, 1, %g5
    bleu,a branch_target
    or %g5, 1, %g5
    bcs,a branch_target
    or %g5, 1, %g5
    bneg,a branch_target
    or %g5, 1, %g5
    bvs,a branch_target
    or %g5, 1, %g5
    ba,a branch_target
    or %g5, 1, %g5
    bne,a branch_target
    or %g5, 1, %g5
    bg,a branch_target
    or %g5, 1, %g5
    bge,a branch_target
    or %g5, 1, %g5
    bgu,a branch_target
    or %g5, 1, %g5
    bcc,a branch_target
    or %g5, 1, %g5
    bpos,a branch_target
    or %g5, 1, %g5
    bvc,a branch_target
    or %g5, 1, %g5

branch_target:
    nop
