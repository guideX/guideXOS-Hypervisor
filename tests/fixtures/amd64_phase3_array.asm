bits 64
%ifdef AMD64_NATIVE
section .text
global amd64_phase3_array_body
%endif
amd64_phase3_array_body:
    mov rsi, rdi
    mov ecx, 100
    xor eax, eax
    xor ebx, ebx
    mov r8d, 8
    mov r9d, 1
array_loop:
    add rax, [rsi]
    add rsi, r8
    sub rcx, r9
    cmp rcx, rbx
    jne array_loop
    mov [rdi + 800], rax
    cmp rcx, rbx
    ret
