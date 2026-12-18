bits 64
%ifdef AMD64_NATIVE
section .text
global amd64_phase3_recursive_body
%endif
amd64_phase3_recursive_body:
    mov ecx, 10
    xor ebx, ebx
    call recursive_sum
    mov [rdi], rax
    mov edx, 55
    cmp rax, rdx
    jne recursive_fail
    jmp recursive_done
recursive_fail:
    xor eax, eax
recursive_done:
    ret
recursive_sum:
    cmp rcx, rbx
    je recursive_base
    push rcx
    mov edx, 1
    sub rcx, rdx
    call recursive_sum
    pop rcx
    add rax, rcx
    ret
recursive_base:
    xor eax, eax
    ret
