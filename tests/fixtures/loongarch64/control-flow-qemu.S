    .include "control-flow.S"

    .globl qemu_exit_boundary
    .set qemu_exit_boundary, control_flow_end
    # Host GDB stops at control_flow_end. These Linux user-mode termination
    # instructions are test harness only and are outside the qualified body.
    addi.d  $r4, $r0, 0
    addi.d  $r11, $r0, 93
    syscall 0
