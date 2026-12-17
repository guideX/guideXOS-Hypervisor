bits 64
extern amd64_phase2_body
global amd64_phase2_run
section .text
; Win64: RCX points to 17 result words, RDX points to the dedicated buffer.
amd64_phase2_run:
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
    mov rdi, rdx
    call amd64_phase2_body
    push rax
    mov rax, [rsp + 40]
    mov [rax + 8], rcx
    mov [rax + 16], rdx
    mov [rax + 24], rbx
    mov [rax + 32], rsp
    mov [rax + 40], rbp
    mov [rax + 48], rsi
    mov [rax + 56], rdi
    mov [rax + 64], r8
    mov [rax + 72], r9
    mov [rax + 80], r10
    mov [rax + 88], r11
    mov [rax + 96], r12
    mov [rax + 104], r13
    mov [rax + 112], r14
    mov [rax + 120], r15
    mov rdx, [rsp]
    mov [rax], rdx
    pushfq
    pop rdx
    mov [rax + 128], rdx
    add rsp, 48
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    ret
