    .section .text.init,"ax",@progbits
    .option norvc
    .option norelax

    .equ kLauncherReadyLength, 34
    .equ kPromptLength, 10
    .equ kPongResponseLength, 5
    .equ kQuitResponseLength, 18
    .equ kUnknownResponseLength, 16
    .equ kChildResultLength, 17
    .equ kPreExecMarkerLength, 37

    .globl _start
    .type _start,@function
_start:
    li      a7, 172                 /* __NR_getpid */
    ecall
    li      t0, 1
    bne     a0, t0, .Lfailure
    mv      s0, a0

    li      a0, -100                /* AT_FDCWD */
    la      a1, serial_path
    li      a2, 2                   /* O_RDWR */
    li      a3, 0
    li      a7, 56                  /* __NR_openat */
    ecall
    blt     a0, zero, .Lfailure
    mv      s1, a0

    mv      a0, s1
    la      a1, launcher_ready
    li      a2, kLauncherReadyLength
    li      a7, 64                  /* __NR_write */
    ecall
    li      t0, kLauncherReadyLength
    bne     a0, t0, .Lfailure

    la      t0, cow_value
    li      t1, 0x11223344
    sd      t1, 0(t0)
    li      s3, 0                   /* completed run commands */

.Lcommand_loop:
    mv      a0, s1
    la      a1, prompt
    li      a2, kPromptLength
    li      a7, 64
    ecall

    mv      a0, s1
    la      a1, command_buffer
    li      a2, 64
    li      a7, 63                  /* __NR_read: canonical Linux TTY */
    .globl riscv32_read_ecall
riscv32_read_ecall:
    ecall
    .globl riscv32_read_resume
riscv32_read_resume:
    blez    a0, .Lcommand_loop
    mv      s4, a0
    la      a1, command_buffer
    add     t0, a1, s4
    addi    t0, t0, -1
    lbu     t1, 0(t0)
    li      t2, 10                 /* require LF in this read result */
    bne     t1, t2, .Lcommand_loop

    li      t0, 5
    bne     s4, t0, .Lcheck_run
    lbu     t1, 0(a1)
    li      t2, 'p'
    bne     t1, t2, .Lcheck_quit
    lbu     t1, 1(a1)
    li      t2, 'i'
    bne     t1, t2, .Lcheck_quit
    lbu     t1, 2(a1)
    li      t2, 'n'
    bne     t1, t2, .Lcheck_quit
    lbu     t1, 3(a1)
    li      t2, 'g'
    bne     t1, t2, .Lcheck_quit
    .globl riscv32_command_ping
riscv32_command_ping:
    li      s5, 0
    la      a1, pong_response
    li      a2, kPongResponseLength
    j       .Lwrite_response

.Lcheck_quit:
    li      t0, 5
    bne     s4, t0, .Lcommand_unknown
    lbu     t1, 0(a1)
    li      t2, 'q'
    bne     t1, t2, .Lcommand_unknown
    lbu     t1, 1(a1)
    li      t2, 'u'
    bne     t1, t2, .Lcommand_unknown
    lbu     t1, 2(a1)
    li      t2, 'i'
    bne     t1, t2, .Lcommand_unknown
    lbu     t1, 3(a1)
    li      t2, 't'
    bne     t1, t2, .Lcommand_unknown
    .globl riscv32_command_quit
riscv32_command_quit:
    li      s5, 1
    la      a1, quit_response
    li      a2, kQuitResponseLength
    j       .Lwrite_response

.Lcheck_run:
    li      t0, 4
    bne     s4, t0, .Lcommand_unknown
    lbu     t1, 0(a1)
    li      t2, 'r'
    bne     t1, t2, .Lcommand_unknown
    lbu     t1, 1(a1)
    li      t2, 'u'
    bne     t1, t2, .Lcommand_unknown
    lbu     t1, 2(a1)
    li      t2, 'n'
    bne     t1, t2, .Lcommand_unknown
    .globl riscv32_command_run
riscv32_command_run:
    beqz    s3, .Lfirst_run
    li      t0, 1
    beq     s3, t0, .Lsecond_run
    j       .Lcommand_unknown

.Lfirst_run:
    li      s3, 1
    li      a0, 17                  /* SIGCHLD, no CLONE_VM */
    li      a1, 0
    li      a2, 0
    li      a3, 0
    li      a4, 0
    li      a7, 220                 /* __NR_clone */
    .globl riscv28_clone_ecall
riscv28_clone_ecall:
    ecall
    .globl riscv28_clone_resume
riscv28_clone_resume:
    beqz    a0, .Lchild
    li      t0, 2
    bltu    a0, t0, .Lfailure
    mv      s2, a0
    li      a7, 172
    ecall
    bne     a0, s0, .Lfailure

    mv      a0, s2
    la      a1, wait_status
    li      a2, 0
    li      a3, 0
    li      a7, 260                 /* __NR_wait4 */
    .globl riscv28_wait4_ecall
riscv28_wait4_ecall:
    ecall
    .globl riscv28_wait4_resume
riscv28_wait4_resume:
    bne     a0, s2, .Lfailure
    .globl riscv28_parent_cow_check
riscv28_parent_cow_check:
    la      t0, cow_value
    ld      t1, 0(t0)
    li      t2, 0x11223344
    bne     t1, t2, .Lfailure
    la      t0, wait_status
    lw      t1, 0(t0)
    li      t2, (42 << 8)
    bne     t1, t2, .Lfailure
    .globl riscv32_first_wait_status_validated
riscv32_first_wait_status_validated:
    j       .Lwrite_child_result

.Lsecond_run:
    li      s3, 2
    li      a0, 17
    li      a1, 0
    li      a2, 0
    li      a3, 0
    li      a4, 0
    li      a7, 220
    .globl riscv32_clone_second_ecall
riscv32_clone_second_ecall:
    ecall
    .globl riscv32_clone_second_resume
riscv32_clone_second_resume:
    beqz    a0, .Lchild
    li      t0, 2
    bltu    a0, t0, .Lfailure
    mv      s2, a0
    li      a7, 172
    ecall
    bne     a0, s0, .Lfailure

    mv      a0, s2
    la      a1, wait_status_second
    li      a2, 0
    li      a3, 0
    li      a7, 260
    .globl riscv32_wait_second_ecall
riscv32_wait_second_ecall:
    ecall
    .globl riscv32_wait_second_resume
riscv32_wait_second_resume:
    bne     a0, s2, .Lfailure
    la      t0, wait_status_second
    lw      t1, 0(t0)
    li      t2, (42 << 8)
    bne     t1, t2, .Lfailure
    .globl riscv32_second_wait_status_validated
riscv32_second_wait_status_validated:

.Lwrite_child_result:
    mv      a0, s1
    la      a1, child_result
    li      a2, kChildResultLength
    li      a7, 64
    ecall
    li      t0, kChildResultLength
    bne     a0, t0, .Lfailure

    /* No child may remain after each completed run. */
    li      a0, -1
    la      a1, wait_status
    li      a2, 1                   /* WNOHANG */
    li      a3, 0
    li      a7, 260
    .globl riscv32_nochild_wait_ecall
riscv32_nochild_wait_ecall:
    ecall
    li      t0, -10                 /* -ECHILD */
    bne     a0, t0, .Lfailure
    j       .Lcommand_loop

.Lcommand_unknown:
    .globl riscv32_command_unknown
riscv32_command_unknown:
    li      s5, 0
    la      a1, unknown_response
    li      a2, kUnknownResponseLength
    j       .Lwrite_response

.Lwrite_response:
    mv      a0, s1
    li      a7, 64
    ecall
    beqz    s5, .Lcommand_loop
    /* quit is only acknowledged after both child runs have been reaped. */
    j       .Lpid1_alive

.Lchild:
    li      a7, 172
    ecall
    li      t0, 2
    bltu    a0, t0, .Lfailure
    mv      s2, a0
    li      a7, 173                 /* __NR_getppid */
    ecall
    li      t0, 1
    bne     a0, t0, .Lfailure

    la      t0, cow_value
    ld      t1, 0(t0)
    li      t2, 0x11223344
    bne     t1, t2, .Lfailure
    li      t1, 0x55667788
    .globl riscv28_child_cow_store
riscv28_child_cow_store:
    sd      t1, 0(t0)
    .globl riscv28_child_cow_verify
riscv28_child_cow_verify:
    ld      t1, 0(t0)
    li      t2, 0x55667788
    bne     t1, t2, .Lfailure

    mv      a0, s1
    la      a1, pre_exec_marker
    li      a2, kPreExecMarkerLength
    li      a7, 64
    ecall
    li      t0, kPreExecMarkerLength
    bne     a0, t0, .Lfailure

    la      a0, child_path
    la      a1, child_argv
    la      a2, child_envp
    li      t0, 1
    beq     s3, t0, .Lfirst_exec
    li      a7, 221                 /* __NR_execve */
    .globl riscv32_execve_second_ecall
riscv32_execve_second_ecall:
    ecall
    j       .Lfailure
.Lfirst_exec:
    li      a7, 221
    .globl riscv28_execve_ecall
riscv28_execve_ecall:
    ecall
    j       .Lfailure

.Lpid1_alive:
    li      a7, 172
    ecall
    li      t0, 1
    bne     a0, t0, .Lfailure
    li      a7, 124                 /* __NR_sched_yield */
    .globl riscv32_quit_yield_loop
riscv32_quit_yield_loop:
    ecall
    j       .Lpid1_alive

.Lfailure:
    li      a0, 97
    li      a7, 93
    ecall
    j       .Lfailure

    .section .rodata,"a",@progbits
    .balign 8
serial_path:
    .asciz "/dev/ttyS0"
prompt:
    .ascii "guideXOS> "
prompt_end:
launcher_ready:
    .ascii "guideXOS RISCV-32: launcher ready\n"
launcher_ready_end:
pong_response:
    .ascii "pong\n"
pong_response_end:
unknown_response:
    .ascii "unknown command\n"
unknown_response_end:
quit_response:
    .ascii "quit acknowledged\n"
quit_response_end:
child_result:
    .ascii "child exited: 42\n"
child_result_end:
pre_exec_marker:
    .ascii "guideXOS RISCV-32: child before exec\n"
pre_exec_marker_end:
child_path:
    .asciz "/bin/child"
child_argument:
    .asciz "execve-riscv29"
child_environment:
    .asciz "GUIDEXOS_RISCV29=present"
child_argv:
    .dword child_path
    .dword child_argument
    .dword 0
child_envp:
    .dword child_environment
    .dword 0

    .section .data,"aw",@progbits
    .balign 8
    .globl cow_value
cow_value:
    .dword 0
    .globl wait_status
wait_status:
    .word 0
    .balign 4
    .globl wait_status_second
wait_status_second:
    .word 0

    .section .bss,"aw",@nobits
    .balign 16
    .globl command_buffer
command_buffer:
    .zero 64
    .globl command_buffer_sentinel
command_buffer_sentinel:
    .zero 16
