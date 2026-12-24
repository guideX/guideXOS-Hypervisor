! SPARC V9 integer memory qualification image (flat, no relocations).
! Every instruction and handler below executes through VirtualMachine::step().
        .section ".text"

        .org 0x100
.Lscalar:
        set     0x300, %g1
        set     0x11223344, %g2
        stw     %g2, [%g1]
        lduw    [%g1], %g3
        mov     -128, %g4
        stb     %g4, [%g1 + 4]
        ldub    [%g1 + 4], %g5
        ldsb    [%g1 + 4], %g6
        set     -32768, %g4
        sth     %g4, [%g1 + 6]
        lduh    [%g1 + 6], %g7
        ldsh    [%g1 + 6], %o0
        set     0x80000000, %g4
        stw     %g4, [%g1 + 8]
        lduw    [%g1 + 8], %o1
        ldsw    [%g1 + 8], %o2
        set     0x11223344, %o4
        sllx    %o4, 32, %o4
        set     0x55667788, %o5
        or      %o4, %o5, %o4
        stx     %o4, [%g1 + 16]
        ldx     [%g1 + 16], %o3
        ba      .Lscalar_done
         nop

        .org 0x1f0
.Lscalar_done:
        nop

        .org 0x200
.Lspill_entry:
        save    %g0, 0, %g0

        .org 0x240
.Lfill_entry:
        restore %g0, 0, %g0

        .org 0x400
.Lrepairable_fault:
        lduw    [%l1], %l2
        nop

        .org 0x500
.Ldelayed_jump:
        jmpl    %g1, %g0
         lduw   [%l1], %l2
        nop
        .org 0x540
        mov     77, %g7
        nop

        .org 0x680
.Lalignment_handler:
        and     %l1, -4, %l1
        retry

        .org 0x800
.Lstack_entry:
        set     0x1800, %o6
        mov     10, %o0
        call    .Louter
         nop
        mov     %o0, %g2
        ba      .Lstack_done
         nop
.Louter:
        save    %sp, -96, %sp
        st      %i0, [%sp + 64]
        mov     %i0, %o0
        call    .Linner
         st     %i0, [%sp + 68]
        add     %o0, 3, %i0
        ld      [%sp + 64], %l0
        add     %l0, %i0, %i0
        jmpl    %i7 + 8, %g0
         restore %i0, %g0, %o0
.Linner:
        save    %sp, -96, %sp
        st      %i0, [%sp + 64]
        ld      [%i6 + 68], %l0
        add     %l0, 4, %i0
        jmpl    %i7 + 8, %g0
         restore %i0, %g0, %o0

        .org 0x900
.Lstack_done:
        nop

        .org 0x1000
.Lspill_handler:
        sethi   %hi(0x3000), %g1
        wrpr    %g0, 7, %cwp
        stx     %l0, [%g1 + 0]
        stx     %l1, [%g1 + 8]
        stx     %l2, [%g1 + 16]
        stx     %l3, [%g1 + 24]
        stx     %l4, [%g1 + 32]
        stx     %l5, [%g1 + 40]
        stx     %l6, [%g1 + 48]
        stx     %l7, [%g1 + 56]
        stx     %o0, [%g1 + 64]
        stx     %o1, [%g1 + 72]
        stx     %o2, [%g1 + 80]
        stx     %o3, [%g1 + 88]
        stx     %o4, [%g1 + 96]
        stx     %o5, [%g1 + 104]
        stx     %o6, [%g1 + 112]
        stx     %o7, [%g1 + 120]
        saved
        retry

        .org 0x1800
.Lfill_handler:
        sethi   %hi(0x3000), %g1
        ldx     [%g1 + 0], %l0
        ldx     [%g1 + 8], %l1
        ldx     [%g1 + 16], %l2
        ldx     [%g1 + 24], %l3
        ldx     [%g1 + 32], %l4
        ldx     [%g1 + 40], %l5
        ldx     [%g1 + 48], %l6
        ldx     [%g1 + 56], %l7
        ldx     [%g1 + 64], %o0
        ldx     [%g1 + 72], %o1
        ldx     [%g1 + 80], %o2
        ldx     [%g1 + 88], %o3
        ldx     [%g1 + 96], %o4
        ldx     [%g1 + 104], %o5
        ldx     [%g1 + 112], %o6
        ldx     [%g1 + 120], %o7
        restored
        retry
