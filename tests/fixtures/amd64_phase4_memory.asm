bits 64
%ifdef AMD64_NATIVE
section .text
global amd64_phase4_memory_body
%endif
amd64_phase4_memory_body:
    mov qword [rdi], 15
    add qword [rdi], 5
    or qword [rdi], 0x40
    and qword [rdi], 0x7f
    xor qword [rdi], 3
    sub qword [rdi], 1
    cmp qword [rdi], 86
    jne bad
    mov eax, 1
    ret
bad:
    xor eax, eax
    ret
