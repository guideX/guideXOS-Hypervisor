bits 64
%if AMD64_CASE = 0
    %define body amd64_phase7_left
%elif AMD64_CASE = 1
    %define body amd64_phase7_right
%elif AMD64_CASE = 2
    %define body amd64_phase7_packed
%elif AMD64_CASE = 3
    %define body amd64_phase7_loop
%elif AMD64_CASE = 4
    %define body amd64_phase7_memory
%elif AMD64_CASE = 5
    %define body amd64_phase7_alias
%elif AMD64_CASE = 6
    %define body amd64_phase7_flags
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
    mov rdx, [rdi+8]
    shld rdx, rax, 13
    shl rax, 13
    mov [rdi+16], rax
    mov [rdi+24], rdx
%elif AMD64_CASE = 1
    mov rax, [rdi]
    mov rdx, [rdi+8]
    shrd rax, rdx, 19
    shr rdx, 19
    mov [rdi+16], rax
    mov [rdi+24], rdx
%elif AMD64_CASE = 2
    mov rax, [rdi]
    mov rdx, [rdi+8]
    shrd rax, rdx, 12
    and eax, 65535
    shld rdx, rax, 7
    and edx, 1048575
    mov [rdi+16], rax
    mov [rdi+24], rdx
%elif AMD64_CASE = 3
    mov rax, [rdi]
    mov rdx, [rdi+8]
    mov ecx, 65
.loop:
    shld rax, rdx, cl
    shrd rdx, rax, cl
    sub ecx, 1
    cmp ecx, 61
    jne .loop
    mov [rdi+16], rax
    mov [rdi+24], rdx
%elif AMD64_CASE = 4
    mov rdx, [rdi]
    shld word [rdi+33], dx, 3
    shrd dword [rdi+41], edx, 9
    shld qword [rdi+49], rdx, 17
    mov rax, [rdi+49]
%elif AMD64_CASE = 5
    mov rax, [rdi]
    shld rax, rax, 7
    mov rcx, rax
    shrd rcx, rax, cl
    shld rax, rcx, cl
    mov rbx, rdi
    shld qword [rbx], rbx, 1
    mov rbx, 3
    mov rcx, rdi
    shld qword [rcx+8], rdx, 1
    mov ecx, 1
    mov [rdi+16], rax
%elif AMD64_CASE = 6
    mov rax, [rdi]
    mov rdx, [rdi+8]
    shld rax, rdx, 1
    jc .carry
    mov ebx, 0
    jmp .done
.carry:
    mov ebx, 1
.done:
    adc rbx, 0
    mov [rdi+16], rbx
%endif
    cmp rax, rax
    ret
