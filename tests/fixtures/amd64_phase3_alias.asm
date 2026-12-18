bits 64
%ifdef AMD64_NATIVE
section .text
global amd64_phase3_alias_body
%endif
amd64_phase3_alias_body:
    mov rax, rsp
    push rsp
    pop rdx
    cmp rax, rdx
    jne alias_fail
    push rsp
    pop rsp
    cmp rsp, rax
    jne alias_fail
    push rbx
    push rsi
    push qword [rsp]
    pop qword [rsp + 8]
    pop rdx
    pop rcx
    mov [rdi], rdx
    mov [rdi + 8], rcx
    lea rax, [rel alias_sub]
    push rax
    call qword [rsp]
    pop rax
    cmp rdx, rsi
    jne alias_fail
    mov eax, 1
    ret
alias_fail:
    xor eax, eax
    ret
alias_sub:
    ret
