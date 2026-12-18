! Link .text at 0x1000. Window traps use TBR base 0x2000.
! The debugger supplies initial PSR, WIM, TBR, PC/nPC and registers.
.section ".text"
.global _start, nested_save, nested_restore, outer_restore
.global overflow_site, underflow_site, overflow_handler, underflow_handler
_start:
    save %o0, 1, %l0
nested_save:
    save %i0, 2, %l1
nested_restore:
    restore %l1, 3, %o0
outer_restore:
    restore %l0, 4, %o1
    ! Standard assembler aliases and immediate boundaries.
    save %sp, -96, %sp
    restore
    save %g1, -4096, %g2
    restore %g2, 4095, %g3
    save %g0, %g0, %g0
    restore %g0, %g0, %g0
.org 0x100
overflow_site:
    save %o0, 7, %l0
underflow_site:
    restore %o0, 7, %l0
.org 0x1050
overflow_handler:
    or %g0, 42, %g1
    or %l1, %g0, %g2
.org 0x1060
underflow_handler:
    or %g0, 43, %g1
    or %l2, %g0, %g2
