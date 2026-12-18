bits 64
%ifdef AMD64_NATIVE
section .text
global amd64_phase4_multi_body
%endif
amd64_phase4_multi_body:
    mov rax, -1
    add rax, 1
    mov [rdi], rax
    mov rbx, -1
    adc rbx, 0
    mov [rdi+8], rbx
    mov rcx, 0
    adc rcx, 0
    mov [rdi+16], rcx
    sub rax, 1
    mov rdx, 0
    sbb rdx, 0
    mov [rdi+24], rdx
    mov r8, 7
    sbb r8, 0
    mov [rdi+32], r8
    ret
