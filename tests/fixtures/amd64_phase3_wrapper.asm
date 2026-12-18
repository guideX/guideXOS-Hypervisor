bits 64
section .text
global amd64_phase3_run
; Win64 arguments: results, data, aligned dedicated stack top, fixture entry.
; The caller reserves 32 bytes above the dedicated stack top.
amd64_phase3_run:
    push rbx
    push rbp
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    mov [r8], rsp
    mov [r8 + 8], rcx
    mov [r8 + 16], r9
    mov rsp, r8
    mov rdi, rdx
    mov eax, 0
    mov ecx, 1
    mov edx, 2
    mov ebx, 3
    mov ebp, 5
    mov esi, 6
    mov r8d, 8
    mov r9d, 9
    mov r10d, 10
    mov r11d, 11
    mov r12d, 12
    mov r13d, 13
    mov r14d, 14
    mov r15d, 15
    call qword [rsp + 16]
    mov [rsp + 24], rax
    mov rax, [rsp + 8]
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
    mov rdx, [rsp + 24]
    mov [rax], rdx
    mov rsp, [rsp]
    pushfq
    pop rdx
    mov [rax + 128], rdx
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    ret
