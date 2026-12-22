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
    li      s3, 0
    li      s6, 0
    jal     ra, .Lnegative_controls


.Lcommand_loop:
    li      s5, 0
    mv      a0, s1
    la      a1, prompt
    li      a2, kPromptLength
    li      a7, 64
    ecall
    mv      a0, s1
    la      a1, command_buffer
    li      a2, 64
    li      a7, 63
    .globl riscv32_read_ecall
riscv32_read_ecall:
    ecall
    .globl riscv32_read_resume
riscv32_read_resume:
    blez    a0, .Lcommand_loop
    mv      s4, a0
    la      a1, command_buffer
    add     t0, a1, s4
    lbu     t1, -1(t0)
    li      t2, 10
    beq     t1, t2, .Lcomplete
    li      s6, 1                  /* discard through the next LF */
    j       .Lcommand_loop
.Lcomplete:
    bnez    s6, .Ldiscard
    la      a2, help_command
    jal     ra, .Lmatch
    bnez    a0, .Lhelp
    la      a2, ls_command
    jal     ra, .Lmatch
    bnez    a0, .Lls
    la      a2, cat_command
    jal     ra, .Lmatch
    bnez    a0, .Lcat
    la      a2, run_command
    jal     ra, .Lmatch
    bnez    a0, .Lcheck_run
    la      a2, quit_command
    jal     ra, .Lmatch
    bnez    a0, .Lquit
    j       .Lcommand_unknown
.Ldiscard:
    li      s6, 0
    j       .Lcommand_unknown
.Lmatch:                         /* exact bytes including LF, length bounded */
    la      t0, command_buffer
    mv      t1, s4
.Lmatch_loop:
    beqz    t1, .Lmatch_end
    lbu     t2, 0(t0)
    lbu     t3, 0(a2)
    bne     t2, t3, .Lnot_match
    addi    t0, t0, 1
    addi    a2, a2, 1
    addi    t1, t1, -1
    j       .Lmatch_loop
.Lmatch_end:
    lbu     t2, 0(a2)
    seqz    a0, t2
    ret
.Lnot_match:
    li      a0, 0
    ret
.Lhelp:
    .globl riscv32_command_ping
riscv32_command_ping:
    la      a1, help_response
    li      a2, 36
    j       .Lwrite_response
.Lquit:
    .globl riscv32_command_quit
riscv32_command_quit:
    li      s5, 1
    la      a1, quit_response
    li      a2, kQuitResponseLength
    j       .Lwrite_response
.Lls:
    .globl riscv33_command_ls
riscv33_command_ls:
    li      a0, -100
    la      a1, bin_path
    li      a2, 65536              /* O_DIRECTORY | O_RDONLY */
    li      a3, 0
    li      a7, 56
    .globl riscv33_dir_open
riscv33_dir_open:
    ecall
    bltz    a0, .Lfailure
    mv      s7, a0
    li      s8, 0                  /* output length */
    la      s9, listing
.Ldir_read:
    mv      a0, s7
    la      a1, dir_buffer
    li      a2, 256
    li      a7, 61
    .globl riscv33_getdents
riscv33_getdents:
    ecall
    bltz    a0, .Lfailure
    beqz    a0, .Ldir_done
    li      t0, 256
    bgtu    a0, t0, .Lfailure
    la      s10, dir_buffer
    add     s11, s10, a0
.Ldir_record:
    beq     s10, s11, .Ldir_read
    sub     t0, s11, s10
    li      t1, 20
    bltu    t0, t1, .Lfailure
    lhu     t1, 16(s10)            /* linux_dirent64 d_reclen */
    li      t2, 20
    bltu    t1, t2, .Lfailure
    bgtu    t1, t0, .Lfailure
    add     t4, s10, t1           /* record end */
    addi    t5, s10, 19           /* d_name */
    mv      t6, t5
.Lname_end:
    bgeu    t6, t4, .Lfailure
    lbu     t2, 0(t6)
    beqz    t2, .Lname_found
    addi    t6, t6, 1
    j       .Lname_end
.Lname_found:
    sub     t2, t6, t5
    beqz    t2, .Lfailure
    lbu     t3, 0(t5)
    li      t0, '.'
    bne     t3, t0, .Lcopy_name
    li      t0, 1
    beq     t2, t0, .Lnext_record
    li      t0, 2
    bne     t2, t0, .Lcopy_name
    lbu     t3, 1(t5)
    li      t0, '.'
    beq     t3, t0, .Lnext_record
.Lcopy_name:
    add     t0, s8, t2
    addi    t0, t0, 1
    li      t3, 128
    bgtu    t0, t3, .Lfailure
.Lcopy_byte:
    beq     t5, t6, .Lcopy_lf
    lbu     t3, 0(t5)
    add     t0, s9, s8
    sb      t3, 0(t0)
    addi    s8, s8, 1
    addi    t5, t5, 1
    j       .Lcopy_byte
.Lcopy_lf:
    add     t0, s9, s8
    li      t3, 10
    sb      t3, 0(t0)
    addi    s8, s8, 1
.Lnext_record:
    mv      s10, t4
    j       .Ldir_record
.Ldir_done:
    mv      a0, s7
    li      a7, 57
    ecall
    bnez    a0, .Lfailure
    la      a1, listing
    mv      a2, s8
    j       .Lwrite_response
.Lcat:
    .globl riscv33_command_cat
riscv33_command_cat:
    li      a0, -100
    la      a1, motd_path
    li      a2, 0
    li      a3, 0
    li      a7, 56
    .globl riscv33_file_open
riscv33_file_open:
    ecall
    bltz    a0, .Lfailure
    mv      s7, a0
    li      s8, 0
    la      s9, file_buffer
.Lfile_read:
    li      t0, 56                /* room for another 8 bytes */
    bgtu    s8, t0, .Lfailure
    mv      a0, s7
    add     a1, s9, s8
    li      a2, 8
    li      a7, 63
    .globl riscv33_file_read
riscv33_file_read:
    ecall
    bltz    a0, .Lfailure
    li      t0, 8
    bgtu    a0, t0, .Lfailure
    beqz    a0, .Lfile_done
    add     s8, s8, a0
    j       .Lfile_read
.Lfile_done:
    mv      a0, s7
    li      a7, 57
    ecall
    bnez    a0, .Lfailure
    la      a1, file_buffer
    mv      a2, s8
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
    jal     ra, .Lrw_prepare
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
    jal     ra, .Lrw_parent_verify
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
    li      t0, 1
    bne     s3, t0, .Lrw_child_done
    jal     ra, .Lrw_child
.Lrw_child_done:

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


.Lnegative_controls:
    li      a0, -100
    la      a1, missing_path
    li      a2, 0
    li      a3, 0
    li      a7, 56
    ecall
    li      t0, -2
    bne     a0, t0, .Lfailure
    li      a0, -100
    la      a1, bin_path
    li      a2, 0
    li      a3, 0
    li      a7, 56
    ecall
    bltz    a0, .Lfailure
    mv      s7, a0
    mv      a0, s7
    la      a1, file_buffer
    li      a2, 8
    li      a7, 63
    ecall
    li      t0, -21               /* EISDIR from read on directory */
    bne     a0, t0, .Lfailure
    mv      a0, s7
    li      a7, 57
    ecall
    bnez    a0, .Lfailure
    li      a0, -1
    la      a1, dir_buffer
    li      a2, 256
    li      a7, 61
    ecall
    li      t0, -9
    bne     a0, t0, .Lfailure
    li      a0, -100
    la      a1, empty_path
    li      a2, 0
    li      a3, 0
    li      a7, 56
    ecall
    bltz    a0, .Lfailure
    mv      s7, a0
    mv      a0, s7
    la      a1, file_buffer
    li      a2, 8
    li      a7, 63
    ecall
    bnez    a0, .Lfailure
    mv      a0, s7
    la      a1, file_buffer
    li      a2, 0
    li      a7, 63
    ecall
    bnez    a0, .Lfailure
    mv      a0, s7
    li      a7, 57
    ecall
    bnez    a0, .Lfailure
    ret


    /* All operations below are bounded and checked in the guest. */
    .macro rw_open path, flags
    li a0, -100
    la a1, \path
    li a2, \flags
    li a3, 384
    li a7, 56
    ecall
    bltz a0, .Lfailure
    mv s7, a0
    .endm
    .macro rw_write data, count
    mv a0, s7
    la a1, \data
    li a2, \count
    li a7, 64
    ecall
    li t0, \count
    bne a0, t0, .Lfailure
    .endm
    .macro rw_seek offset
    mv a0, s7
    li a1, \offset
    li a2, 0
    li a7, 62
    ecall
    li t0, \offset
    bne a0, t0, .Lfailure
    .endm
    .macro rw_read expected
    mv a0, s7
    la a1, rw_buffer
    li a2, 16
    li a7, 63
    ecall
    li t0, 16
    bne a0, t0, .Lfailure
    la t0, rw_buffer
    la t1, \expected
    li t2, 16
.Lrw_cmp\@:
    lbu t3, 0(t0)
    lbu t4, 0(t1)
    bne t3, t4, .Lfailure
    addi t0, t0, 1
    addi t1, t1, 1
    addi t2, t2, -1
    bnez t2, .Lrw_cmp\@
    .endm
    .macro rw_close
    mv a0, s7
    li a7, 57
    ecall
    bnez a0, .Lfailure
    .endm
    .macro rw_remove path
    li a0, -100
    la a1, \path
    li a2, 0
    li a7, 35
    ecall
    bnez a0, .Lfailure
    li a0, -100
    la a1, \path
    li a2, 2
    li a3, 0
    li a7, 56
    ecall
    li t0, -2
    bne a0, t0, .Lfailure
    .endm

    .globl riscv34_workload_begin
riscv34_workload_begin:
.Lrw_prepare:
    li a7, 173
    ecall
    bnez a0, .Lfailure
    /* O_CREAT | O_EXCL | O_RDWR */
    rw_open rw_local_path, 194
    rw_write rw_original, 16
    rw_seek 0
    rw_read rw_original
    rw_seek 4
    rw_write rw_edit, 4
    rw_seek 0
    rw_read rw_edited
    rw_close
    rw_open rw_local_path, 2
    rw_read rw_edited
    /* EOF */
    mv a0, s7
    la a1, rw_buffer
    li a2, 1
    li a7, 63
    ecall
    bnez a0, .Lfailure
    /* Exclusive create must leave the existing file unchanged. */
    li a0, -100
    la a1, rw_local_path
    li a2, 194
    li a3, 384
    li a7, 56
    ecall
    li t0, -17
    bne a0, t0, .Lfailure
    li a0, -100
    la a1, rw_missing_path
    li a2, 2
    li a3, 0
    li a7, 56
    ecall
    li t0, -2
    bne a0, t0, .Lfailure
    rw_seek 0
    rw_read rw_edited
    rw_close
    rw_remove rw_local_path
    rw_open rw_shared_path, 194
    rw_write rw_original, 16
    rw_close
    ret

.Lrw_child:
    rw_open rw_shared_path, 2
    rw_read rw_original
    rw_seek 8
    rw_write rw_child_edit, 4
    rw_seek 0
    rw_read rw_child_modified
    rw_close
    ret

.Lrw_parent_verify:
    rw_open rw_shared_path, 2
    rw_read rw_child_modified
    rw_close
    rw_remove rw_shared_path
    mv a0, s1
    la a1, rw_success
    li a2, 37
    li a7, 64
    ecall
    li t0, 37
    bne a0, t0, .Lfailure
    ret
    .globl riscv34_workload_end
riscv34_workload_end:

    .section .rodata,"a",@progbits
rw_success: .ascii "guideXOS RISCV-34: writable fs ready\n"
rw_local_path: .asciz "/etc/riscv34-local"
rw_shared_path: .asciz "/etc/riscv34-shared"
rw_missing_path: .asciz "/etc/riscv34-missing"
rw_original: .ascii "0123456789abcdef"
rw_edit: .ascii "EDIT"
rw_edited: .ascii "0123EDIT89abcdef"
rw_child_edit: .ascii "CHLD"
rw_child_modified: .ascii "01234567CHLDcdef"
    .balign 8
help_command:
    .asciz "help\n"
ls_command:
    .asciz "ls /bin\n"
cat_command:
    .asciz "cat /etc/motd\n"
run_command:
    .asciz "run\n"
quit_command:
    .asciz "quit\n"
help_response:
    .ascii "help\nls /bin\ncat /etc/motd\nrun\nquit\n"
help_response_end:
bin_path:
    .asciz "/bin"
motd_path:
    .asciz "/etc/motd"
missing_path:
    .asciz "/etc/missing"
empty_path:
    .asciz "/etc/empty"
serial_path:
    .asciz "/dev/ttyS0"
prompt:
    .ascii "guideXOS> "
prompt_end:
launcher_ready:
    .ascii "guideXOS RISCV-33: launcher ready\n"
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
    .ascii "guideXOS RISCV-33: child before exec\n"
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

    .balign 16
    .globl dir_buffer
dir_buffer:
    .zero 256
    .balign 16
    .globl listing
listing:
    .zero 128
    .balign 16
    .globl file_buffer
file_buffer:
    .zero 64
    .globl file_buffer_sentinel
file_buffer_sentinel:
    .zero 16

    .balign 16
rw_buffer: .zero 16
