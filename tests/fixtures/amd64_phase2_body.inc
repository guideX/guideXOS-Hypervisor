; Shared by the native wrapper and the guest fixture. RDI points to 128 bytes.
mov eax, 0
mov ecx, 1
mov edx, 2
mov ebx, 0
mov ebp, 5
mov esi, 6
mov r8d, 8
mov r9d, 9
mov r10d, 10
mov r11d, 11
mov r12d, 12
mov r13d, 13
mov r14d, 14
mov r15d, 15
mov r10, [rel phase2_constant]
mov r8, [rdi + rbx*8]
add r8, r10
mov [rdi + rbx*8 + 64], r8
mov ebx, 1
mov r9, [rdi + rbx*8]
sub r9, r10
mov [rdi + rbx*8 + 64], r9
mov ebx, 2
mov rax, [rdi + rbx*8]
xor rax, r10
mov [rdi + rbx*8 + 64], rax
add qword [rdi + 64], r10
sub qword [rdi + 72], r10
xor qword [rdi + 80], r10
lea r12, [rdi + rbx*8 + 64]
cmp rax, rbx
