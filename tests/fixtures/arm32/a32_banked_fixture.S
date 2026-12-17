.syntax unified
.arch armv7-a
.arm
.text
.global arm32_banked_start
arm32_banked_start:
    mov r8, #0x18
    mov r9, #0x19
    mov r10, #0x1a
    mov r11, #0x1b
    mov r12, #0x1c
    mov sp, #0x1d
    mov lr, #0x1e
    mov r0, #0xd3
    orr r0, r0, #0x100
    orr r0, r0, #0x10000000
    msr spsr_fsxc, r0
    mrs r2, spsr
    msr cpsr_c, #0xd1
    mov r8, #0x28
    mov r9, #0x29
    mov r10, #0x2a
    mov r11, #0x2b
    mov r12, #0x2c
    mov sp, #0x2d
    mov lr, #0x2e
    mov r0, #0xd3
    orr r0, r0, #0x100
    orr r0, r0, #0x20000000
    msr spsr_fsxc, r0
    mrs r3, spsr
    msr cpsr_c, #0xd2
    mov sp, #0x3d
    mov lr, #0x3e
    mov r0, #0xd3
    orr r0, r0, #0x100
    orr r0, r0, #0x30000000
    msr spsr_fsxc, r0
    mrs r4, spsr
    msr cpsr_c, #0xd7
    mov sp, #0x4d
    mov lr, #0x4e
    mov r0, #0xd3
    orr r0, r0, #0x100
    orr r0, r0, #0x40000000
    msr spsr_fsxc, r0
    mrs r5, spsr
    msr cpsr_c, #0xdb
    mov sp, #0x5d
    mov lr, #0x5e
    mov r0, #0xd3
    orr r0, r0, #0x100
    orr r0, r0, #0x50000000
    msr spsr_fsxc, r0
    mrs r6, spsr
    msr cpsr_c, #0xdf
    mov sp, #0x6d
    mov lr, #0x6e
    msr cpsr_c, #0xd3
    mrs r7, spsr
    mov r0, sp
    mov r1, lr
    msr cpsr_c, #0xd1
    mrs r2, spsr
    mov r0, r8
    mov r1, sp
    msr cpsr_c, #0xd2
    mrs r3, spsr
    mov r0, sp
    mov r1, lr
    msr cpsr_c, #0xd7
    mrs r4, spsr
    msr cpsr_c, #0xdb
    mrs r5, spsr
    mov r0, #0xa0000
    msr cpsr_s, r0
    mrs r1, cpsr
    mov r0, #0xa8000000
    msr cpsr_f, r0
    msr cpsr_x, #0
    msr cpsr_x, #0x100
    msr cpsr_c, #0x53
    msr cpsr_c, #0xd3
    cmp r0, r0
    mrsne r6, cpsr
    msreq cpsr_f, #0xa0000000
    msr cpsr_c, #0xdf
    mov r0, sp
    msr cpsr_c, #0xd0
    mov r1, sp
    mrs r2, cpsr
    msr cpsr_c, #0xd3
    msr cpsr_f, #0x60000000
    mrs r3, cpsr
arm32_banked_end:
