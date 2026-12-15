    .include "memory-backed.S"

    .globl memory_backed_qemu_exit
memory_backed_qemu_exit:
    # QEMU Linux-user harness only. GDB stops at memory_backed_done before
    # these instructions; they are outside the guideXOS execution interval.
    addi.d  $r4, $r0, 0
    addi.d  $r11, $r0, 93
    syscall 0

    .data
    .p2align 12
    .globl memory_backed_array_data
memory_backed_array_data:
    .space 4096, 0
    .globl memory_backed_test_data
memory_backed_test_data:
    .space 4096, 0
    .globl memory_backed_stack_data
memory_backed_stack_data:
    .space 4096, 0
    .globl memory_backed_stack_top
    .set memory_backed_stack_top, memory_backed_stack_data + 4096
