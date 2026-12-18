bits 64
%ifdef AMD64_NATIVE
section .text
global amd64_phase3_nested_body
%endif
amd64_phase3_nested_body:
    mov eax, 7
    call nested_first
    mov edx, 42
    cmp rax, rdx
    jne nested_fail
    jmp nested_done
nested_fail:
    xor eax, eax
nested_done:
    ret
nested_first:
    push rbp
    mov rbp, rsp
    push rbx
    mov edx, 16
    sub rsp, rdx
    mov [rsp], rax
    mov ebx, 35
    lea r10, [rel nested_second]
    call r10
    mov rax, [rsp]
    mov [rdi], rax
    mov edx, 16
    add rsp, rdx
    pop rbx
    pop rbp
    ret
nested_second:
    push r12
    mov r12, [rsp + 16]
    add r12, rbx
    mov [rsp + 16], r12
    pop r12
    ret
