bits 64
%if AMD64_CASE = 0
    %define body amd64_phase8_membership
%elif AMD64_CASE = 1
    %define body amd64_phase8_allocate
%elif AMD64_CASE = 2
    %define body amd64_phase8_release
%elif AMD64_CASE = 3
    %define body amd64_phase8_toggle
%elif AMD64_CASE = 4
    %define body amd64_phase8_multiword
%elif AMD64_CASE = 5
    %define body amd64_phase8_registers
%elif AMD64_CASE = 6
    %define body amd64_phase8_search_loop
%else
    %error Unknown AMD64-8 workload
%endif

%ifdef AMD64_NATIVE
section .text
global body
%endif
body:
%if AMD64_CASE = 0
    mov ecx, 67
    bt qword [rdi], rcx
    jc .found
    xor ebx, ebx
    jmp .done
.found:
    mov ebx, 1
.done:
    mov [rdi+16], rbx
%elif AMD64_CASE = 1
    mov ecx, 65
    bts qword [rdi], rcx
    jc .already_set
    mov ebx, 1
    jmp .done
.already_set:
    xor ebx, ebx
.done:
    mov [rdi+16], rbx
%elif AMD64_CASE = 2
    btr qword [rdi+8], 7
    jc .was_set
    mov ebx, 0
    jmp .done
.was_set:
    mov ebx, 1
.done:
    mov [rdi+16], rbx
%elif AMD64_CASE = 3
    btc qword [rdi+16], 3
    btc qword [rdi+16], 3
    mov rax, [rdi+16]
    mov [rdi+24], rax
%elif AMD64_CASE = 4
    mov rcx, -65
    bt qword [rdi+16], rcx
    btr qword [rdi+16], rcx
    mov rcx, 65
    bts qword [rdi+16], rcx
    bt qword [rdi+16], rcx
    mov rax, [rdi]
%elif AMD64_CASE = 5
    mov rax, 2
    bts rax, rax
    mov r8, 3
    btc r8, r8
    btr r8, r8
    mov [rdi+16], rax
    mov [rdi+24], r8
%elif AMD64_CASE = 6
    xor ecx, ecx
.loop:
    bts qword [rdi], rcx
    jnc .found
    inc ecx
    cmp ecx, 8
    jb .loop
    mov ebx, 0xffffffff
    jmp .done
.found:
    mov ebx, ecx
.done:
    mov [rdi+16], rbx
%endif
    cmp rax, rax
    ret
