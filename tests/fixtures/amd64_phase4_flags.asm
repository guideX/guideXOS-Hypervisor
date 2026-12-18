bits 64
%ifdef AMD64_NATIVE
section .text
global amd64_phase4_flags_body
%endif
amd64_phase4_flags_body:
    mov eax, 0x7fffffff
    add eax, 1
    jno bad
    jns bad
    mov eax, -1
    add eax, 1
    jnc bad
    jne bad
    mov eax, 0x80000000
    cmp eax, 1
    jge bad
    jb bad
    mov eax, 1
    mov [rdi], rax
    ret
bad:
    xor eax, eax
    mov [rdi], rax
    ret
