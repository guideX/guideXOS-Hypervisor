    .include "arithmetic.S"

    .globl _start
    .set _start, fixture_start
    .globl qemu_result_boundary
qemu_result_boundary:
    # Host GDB stops at this boundary after the 15-instruction LA64 slice.
    # The following Linux exit sequence exists only to let QEMU user mode end
    # cleanly after the debugger detaches.
    addi.d  $r4, $r0, 0
    addi.d  $r11, $r0, 93
    syscall 0
