bits 64
%ifdef AMD64_NATIVE
section .text
global amd64_phase4_loop_body
%endif
amd64_phase4_loop_body:
    xor eax, eax
    mov ecx, 1
again:
    add eax, ecx
    add ecx, 1
    cmp ecx, 101
    jne again
    mov [rdi], rax
    ret
