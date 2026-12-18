bits 64
%ifdef AMD64_NATIVE
section .text
global amd64_phase4_stack_body
%endif
amd64_phase4_stack_body:
    push rbp
    mov rbp, rsp
    sub rsp, 32
    mov qword [rsp+8], 7
    call first
    add rsp, 32
    pop rbp
    cmp rax, 42
    mov [rdi], rax
    ret
first:
    sub rsp, 16
    mov [rsp], rax
    call second
    add rax, [rsp+32]
    add rsp, 16
    ret
second:
    mov rax, [rsp+8]
    add rax, 35
    ret
