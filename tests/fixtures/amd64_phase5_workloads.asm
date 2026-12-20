bits 64
%if AMD64_CASE = 0
    %define body amd64_phase5_sum_body
%elif AMD64_CASE = 1
    %define body amd64_phase5_search_body
%elif AMD64_CASE = 2
    %define body amd64_phase5_multi_body
%elif AMD64_CASE = 3
    %define body amd64_phase5_counter_body
%elif AMD64_CASE = 4
    %define body amd64_phase5_bits_body
%elif AMD64_CASE = 5
    %define body amd64_phase5_memory_body
%else
    %error Unknown workload
%endif
%ifdef AMD64_NATIVE
section .text
global body
%endif
body:
%if AMD64_CASE = 0
    xor eax, eax
    xor ecx, ecx
.loop:
    mov rdx, [rdi+rcx*8]
    add rax, rdx
    inc rcx
    cmp rcx, 100
    jne .loop
%elif AMD64_CASE = 1
    xor ecx, ecx
    mov r8, [rdi+48]
.loop:
    mov rdx, [rdi+rcx*8]
    cmp rdx, r8
    je .found
    inc rcx
    cmp rcx, 5
    jne .loop
    mov rax, -1
    jmp .done
.found:
    mov rax, rcx
.done:
    cmp rax, rax
%elif AMD64_CASE = 2
    mov rax, -1
    mov rbx, -1
    mov rcx, 0
    mov rdx, 1
    add rax, rdx
    adc rbx, rcx
    adc rcx, rcx
    mov [rdi], rax
    mov [rdi+8], rbx
    mov [rdi+16], rcx
    sub rax, rdx
    sbb rbx, rdx
    sbb rcx, rcx
    mov [rdi+24], rax
    mov [rdi+32], rbx
    mov [rdi+40], rcx
    cmp rcx, rcx
%elif AMD64_CASE = 3
    mov rax, -1
    mov rdx, 1
    add rax, rdx
    mov ecx, 5
    mov r8, 0
.loop:
    inc r8
    dec ecx
    jne .loop
    adc rax, rdx
    cmp rax, rax
%elif AMD64_CASE = 4
    mov rax, 0x55
    mov rdx, 0x0f
    and rax, rdx
    or rax, rdx
    xor rax, rdx
    not rax
    test rax, rdx
    jz .zero
    mov ebx, 1
    jmp .done
.zero:
    mov ebx, 0
.done:
    cmp rax, rax
%elif AMD64_CASE = 5
    mov rax, 7
    add [rdi], rax
    mov rdx, [rdi]
    adc [rdi+8], rdx
    sub rax, [rdi+8]
    xor [rdi+16], rax
    neg qword [rdi+16]
    mov rax, [rdi+16]
    cmp rax, rax
%endif
    ret
