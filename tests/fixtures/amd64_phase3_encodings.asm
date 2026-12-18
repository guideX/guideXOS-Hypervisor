bits 64
; Decode-only fixture. All targets are local labels.
start:
    push rax
    pop rax
    jmp rax
    call rax
    push rcx
    pop rcx
    jmp rcx
    call rcx
    push rdx
    pop rdx
    jmp rdx
    call rdx
    push rbx
    pop rbx
    jmp rbx
    call rbx
    push rsp
    pop rsp
    jmp rsp
    call rsp
    push rbp
    pop rbp
    jmp rbp
    call rbp
    push rsi
    pop rsi
    jmp rsi
    call rsi
    push rdi
    pop rdi
    jmp rdi
    call rdi
    push r8
    pop r8
    jmp r8
    call r8
    push r9
    pop r9
    jmp r9
    call r9
    push r10
    pop r10
    jmp r10
    call r10
    push r11
    pop r11
    jmp r11
    call r11
    push r12
    pop r12
    jmp r12
    call r12
    push r13
    pop r13
    jmp r13
    call r13
    push r14
    pop r14
    jmp r14
    call r14
    push r15
    pop r15
    jmp r15
    call r15
    push strict byte -128
    push strict byte 127
    push strict dword -2147483648
    push strict dword 2147483647
    push qword [rsp]
    pop qword [rsp + 8]
    push qword [r12 + r9*4 - 128]
    pop qword [rel start]
    jmp qword [rbx + rcx*8 + 128]
    call qword [rel start]
    jmp short $
    jmp near start
    call start
    jo short $
    jo near start
    jno short $
    jno near start
    jb short $
    jb near start
    jae short $
    jae near start
    je short $
    je near start
    jne short $
    jne near start
    jbe short $
    jbe near start
    ja short $
    ja near start
    js short $
    js near start
    jns short $
    jns near start
    jp short $
    jp near start
    jnp short $
    jnp near start
    jl short $
    jl near start
    jge short $
    jge near start
    jle short $
    jle near start
    jg short $
    jg near start
    ret
    ret 0
    ret 65535
