bits 64
%if AMD64_CASE = 0
    %define body amd64_phase6_extract
%elif AMD64_CASE = 1
    %define body amd64_phase6_construct
%elif AMD64_CASE = 2
    %define body amd64_phase6_signed
%elif AMD64_CASE = 3
    %define body amd64_phase6_rotate
%elif AMD64_CASE = 4
    %define body amd64_phase6_carry
%elif AMD64_CASE = 5
    %define body amd64_phase6_memory
%elif AMD64_CASE = 6
    %define body amd64_phase6_loop
%else
    %error Unknown workload
%endif
%ifdef AMD64_NATIVE
section .text
global body
%endif
body:
%if AMD64_CASE = 0
    mov rax, [rdi]
    mov rdx, rax
    shr rax, 8
    and eax, 255
    shr rdx, 24
    and edx, 255
    mov [rdi+8], rax
    mov [rdi+16], rdx
%elif AMD64_CASE = 1
    mov rax, [rdi]
    and eax, 255
    mov rdx, [rdi+8]
    and edx, 255
    shl rdx, 16
    or rax, rdx
    mov [rdi+16], rax
%elif AMD64_CASE = 2
    mov rax, [rdi]
    sar rax, 3
    mov [rdi+16], rax
    mov rdx, [rdi+8]
    sar rdx, 3
    mov [rdi+24], rdx
%elif AMD64_CASE = 3
    mov rax, [rdi]
    mov ecx, 13
    rol rax, cl
    ror rax, 13
    mov [rdi+8], rax
%elif AMD64_CASE = 4
    mov rax, [rdi]
    mov rdx, [rdi+8]
    shl rax, 1
    rcl rdx, 1
    mov [rdi+16], rax
    mov [rdi+24], rdx
    rcr rdx, 1
    rcr rax, 1
    adc rbx, 0
%elif AMD64_CASE = 5
    shl byte [rdi], 1
    rol word [rdi+2], 3
    shr dword [rdi+4], 1
    rcr qword [rdi+8], 1
    mov rax, [rdi+8]
%elif AMD64_CASE = 6
    mov rax, [rdi]
    mov ecx, 5
    xor edx, edx
.loop:
    shr rax, 1
    jnc .skip
    add rdx, 1
.skip:
    rol rbx, cl
    cmp rdx, 3
    je .done
    dec ecx
    cmp ecx, 0
    jne .loop
.done:
    mov [rdi+8], rdx
%endif
    cmp rax, rax
    ret
