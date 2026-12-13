bits 64
default rel
extern amd64_reference_body
global amd64_reference_run
section .text
amd64_reference_run:
    push rbx
    push rbp
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 40
    mov [rsp + 32], rcx
    call amd64_reference_body
    mov r10, [rsp + 32]
    mov [r10 +   0], rax
    mov [r10 +   8], rcx
    mov [r10 +  16], rdx
    mov [r10 +  24], rbx
    mov [r10 +  32], rsp
    mov [r10 +  40], rbp
    mov [r10 +  48], rsi
    mov [r10 +  56], rdi
    mov [r10 +  64], r8
    mov [r10 +  72], r9
    mov qword [r10 +  80], 0      ; fixture leaves R10 as zero; R10 is wrapper scratch
    mov [r10 +  88], r11
    mov [r10 +  96], r12
    mov [r10 + 104], r13
    mov [r10 + 112], r14
    mov [r10 + 120], r15
    pushfq
    pop rax
    mov [r10 + 128], rax
    add rsp, 40
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    ret
